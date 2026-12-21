#pragma once
// Authority command boundary for the first native LAN slice. Transport and
// real UE world/simulation binding are intentionally outside this portable core.
// Source: Session._receive_cmd/_dispatch_cmd + NetInput.receive. In particular,
// consume sequence BEFORE rejecting stale/load-fenced commands.
#include "EIFormats_direct.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ei::coop {
using Connection = uint64_t;
// Durable human owner, not a connected seat, colour or transport handle.
using Player = int64_t;
using Entity = uint64_t;
constexpr uint64_t InputWindow = 128;
constexpr std::size_t MaxPlayers = 6; // includes host, matching Session.MAX_PLAYERS

enum class Compatibility { Match, Protocol, Campaign, Content, Rules };
enum class Admission { Accepted, InvalidConnection, InvalidPlayer, Capacity, DuplicateConnection, Protocol, Campaign, Content, Rules, DuplicatePlayer };
inline const char* admissionName(Admission status) {
    switch(status) {
    case Admission::Accepted:return "accepted";case Admission::InvalidConnection:return "invalid_connection";
    case Admission::InvalidPlayer:return "invalid_player";case Admission::Capacity:return "capacity";
    case Admission::DuplicateConnection:return "duplicate_connection";case Admission::Protocol:return "protocol";
    case Admission::Campaign:return "campaign";case Admission::Content:return "content";case Admission::Rules:return "rules";
    case Admission::DuplicatePlayer:return "duplicate_player";
    } return "unknown";
}
struct Manifest {
    uint32_t protocol = 1;
    std::string campaign, content, rules;
};
inline Compatibility compatible(const Manifest& host, const Manifest& guest) {
    if (host.protocol != guest.protocol) return Compatibility::Protocol;
    if (host.campaign.empty() || guest.campaign != host.campaign) return Compatibility::Campaign;
    if (host.content.empty() || guest.content != host.content) return Compatibility::Content;
    if (host.rules.empty() || guest.rules != host.rules) return Compatibility::Rules;
    return Compatibility::Match;
}

template<class T> class OrderedInput {
    uint64_t last_ = 0;
    std::map<uint64_t,T> waiting_;
public:
    uint64_t last() const { return last_; }
    std::size_t pending() const { return waiting_.size(); }
    // A transfer keeps the occupied sequence numbers. No delayed payload may run on a later visit.
    void retirePending() { for (auto& row:waiting_) row.second=T{}; }
    std::vector<T> receive(uint64_t seq, const T& command) {
        std::vector<T> ready;
        if (!seq || seq <= last_ || seq-last_ > InputWindow) return ready;
        waiting_.try_emplace(seq,command); // duplicate reliable/fast copy never replaces original
        while (last_ != std::numeric_limits<uint64_t>::max()) {
            auto next = waiting_.find(last_+1);
            if (next == waiting_.end()) break;
            ++last_; ready.push_back(std::move(next->second)); waiting_.erase(next);
        }
        return ready;
    }
};

// Direct control (session.gd "direct_control" / "direct_look" / "direct_move" / "direct_attack"):
// DirectMove steers the owned actor for 500 ms by (x, y), a world (EI) direction of length <= 1 (zero stops),
// its heading in aim (tenths of a degree, -1 none) and run; DirectAttack strikes along (x, y) (length 0.5..1)
// at the aimed part aim (-1..5); DirectRelease gives the actor back to its orders.
// Swarm: Game.forced_on "ctrl" on the ground, the move that searches round the point; Follow: Game.cast_on FOLLOW,
// the units walk after a living unit (both protocol 1010).
enum class Action : uint8_t { Move = 1, Stop = 2, Attack = 3, Cast = 4, DirectMove = 5, DirectAttack = 6, DirectRelease = 7, Swarm = 8, Follow = 9, DirectCancelAttack = 10, PadWalk = 11, PadRelease = 12, DirectLook = 13, FormationFollow = 14, Count };
inline bool isFollow(Action a) { return a == Action::Follow || a == Action::FormationFollow; }
inline bool isDirect(Action a) { return a == Action::DirectMove || a == Action::DirectLook || a == Action::DirectAttack || a == Action::DirectRelease || a == Action::DirectCancelAttack; }
// The direct payload's own bounds (Reject::Position for the vector, Reject::Aim for the heading or part).
inline bool unitDirection(double x, double y) {
    const double lengthSquared = x*x + y*y;
    return std::isfinite(lengthSquared) && std::abs(lengthSquared - 1.0) <= 0.0001;
}
inline bool directVector(Action a, double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y)) return false;
    if (a == Action::DirectLook) return x == 0 && y == 0;
    const double l = x * x + y * y;
    return (a == Action::DirectRelease || a == Action::DirectCancelAttack) || (a == Action::DirectMove ? l <= 1.0001 : l >= 0.25 && l <= 1.0001);
}
inline bool directAim(Action a, int32_t aim) {
    if (a == Action::DirectLook) return aim >= 0 && aim < 3600;
    return (a == Action::DirectRelease || a == Action::DirectCancelAttack) || (a == Action::DirectMove ? aim >= -1 && aim < 3600 : aim >= -1 && aim <= 5);
}
constexpr std::size_t MaxMoveMembers = 64;
struct Command {
    // Move aim: -1 ordinary ground order, >=0 deliberate authored exit index.
    // The authority validates the exit and suppresses a new path if already inside.
    Action action = Action::Move; Entity actor = 0; double x = 0, y = 0; bool run = false;
    Entity target = 0; std::string spell{}; int32_t aim = -1; bool inPlace = false;
    bool hasView = false; ei::direct::RayPoint viewOffset{}, viewDirection{}; // metres, UE axes
    std::vector<Entity> additionalActors{}; // ground order members following actor in selection order
    int formationSlot = 0; // assigned after authority admission, never sent on the wire
    std::vector<Entity> moveMembers{}; // the admitted ordinary-move selection, in formation order
};
struct Envelope { uint64_t sequence = 0, epoch = 0; std::string zone; Command command; };
struct Bounds {
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    bool contains(double x, double y) const {
        return std::isfinite(x) && std::isfinite(y) && x>=minX && x<=maxX && y>=minY && y<=maxY;
    }
};
enum class Reject { Loading, World, Actor, Ownership, Unsupported, Position, Gameplay, Target, Spell, Aim };
struct Receipt { uint64_t acknowledged = 0; std::size_t applied = 0; std::vector<Reject> rejected; bool authenticated = false, malformed = false; };

// Player identity arrives from the authenticated UE connection adapter, never
// from an envelope. This core owns no socket and cannot open a LAN/public port.
class Authority {
    struct Peer { Player player; OrderedInput<Envelope> input; uint64_t readyEpoch = 0; };
    Manifest manifest_;
    std::map<Connection,Peer> peers_;
    std::map<Entity,Player> owners_;
    uint64_t epoch_ = 0;
    std::string zone_;
    bool loading_ = true;
    Bounds bounds_;
public:
    explicit Authority(Manifest manifest): manifest_(std::move(manifest)) { peers_.emplace(0,Peer{0,{}}); }
    const Manifest& expected_manifest() const { return manifest_; }
    Admission admission_status(Connection connection, Player assignedPlayer, const Manifest& manifest) const {
        if (!connection) return Admission::InvalidConnection;
        if (assignedPlayer<=0) return Admission::InvalidPlayer;
        if (peers_.size()>=MaxPlayers) return Admission::Capacity;
        if (peers_.count(connection)) return Admission::DuplicateConnection;
        switch (compatible(manifest_,manifest)) {
        case Compatibility::Protocol:return Admission::Protocol;
        case Compatibility::Campaign:return Admission::Campaign;
        case Compatibility::Content:return Admission::Content;
        case Compatibility::Rules:return Admission::Rules;
        case Compatibility::Match:break;
        }
        for (const auto& row:peers_) if (row.second.player==assignedPlayer) return Admission::DuplicatePlayer;
        return Admission::Accepted;
    }
    // Independent travel changes world authorities while the same connection keeps sending.
    // Carry only the input window, never a grant or readiness for the destination.
    class TravelInput {
        friend class Authority;
        Connection connection_ = 0;
        Player player_ = -1;
        OrderedInput<Envelope> input_;
    public:
        // Commands still in the source world's tick queue are consumed without executing there or here.
        void retire(uint64_t sequence) { input_.receive(sequence,{}); }
    };
    bool admit(Connection connection, Player assignedPlayer, const Manifest& manifest, TravelInput* travel=nullptr) {
        if (admission_status(connection,assignedPlayer,manifest)!=Admission::Accepted) return false;
        if (travel && travel->connection_ && (travel->connection_!=connection || travel->player_!=assignedPlayer)) return false;
        auto& peer=peers_.emplace(connection,Peer{assignedPlayer,{}}).first->second;
        if (travel && travel->connection_) {
            peer.input=std::move(travel->input_);
            *travel={};
        }
        return true;
    }
    void disconnect(Connection connection, TravelInput* travel=nullptr) {
        if (!connection) return;
        auto peer=peers_.find(connection);
        if (peer==peers_.end()) return;
        if (travel) {
            travel->connection_=connection;
            travel->player_=peer->second.player;
            travel->input_=std::move(peer->second.input);
            travel->input_.retirePending();
        }
        peers_.erase(peer);
    }
    bool begin_world(uint64_t epoch, std::string zone, Bounds bounds) {
        if (!epoch || epoch<=epoch_ || zone.empty() || zone.size()>128
            || !std::isfinite(bounds.minX) || !std::isfinite(bounds.maxX)
            || !std::isfinite(bounds.minY) || !std::isfinite(bounds.maxY)
            || bounds.minX>bounds.maxX || bounds.minY>bounds.maxY) return false;
        epoch_=epoch; zone_=std::move(zone); bounds_=bounds; loading_=true; owners_.clear();
        for (auto& row:peers_) row.second.readyEpoch=0;
        // Connection input sequence survives travel/load. Never clear it here.
        return true;
    }
    void allow_world_commands() { if (epoch_) { loading_=false; peers_.at(0).readyEpoch=epoch_; } }
    bool baseline_ready(Connection connection,uint64_t epoch) {
        auto peer=peers_.find(connection);
        if (peer==peers_.end() || !epoch || epoch!=epoch_) return false;
        peer->second.readyEpoch=epoch; return true;
    }
    bool baseline_wait(Connection connection) {
        auto peer=peers_.find(connection);if(peer==peers_.end())return false;
        peer->second.readyEpoch=0;return true; // ordered input sequence survives rebaseline.
    }
    void grant(Entity entity, Player player) { if (entity && player>=0) owners_[entity]=player; }
    void revoke(Entity entity) { owners_.erase(entity); }
    // Read only the authoritative current-world grant, never a presentation
    // flag or a transport peer ID. Missing is distinct from host player0.
    bool owner(Entity entity, Player& player) const {
        const auto found=owners_.find(entity);
        if(found==owners_.end()) return false;
        player=found->second; return true;
    }
    // Connected authenticated control is independent of the B0 input fence.
    bool currentPeer(Connection connection, Player authenticatedPlayer) const {
        const auto found=peers_.find(connection);
        return authenticatedPlayer>=0 && found!=peers_.end() && found->second.player==authenticatedPlayer;
    }
    bool controlledOwner(Entity entity, Connection connection, Player authenticatedPlayer, uint64_t worldEpoch, Player& out) const {
        out=-1;Player granted=-1;
        if(!worldEpoch || worldEpoch!=epoch_ || !owner(entity,granted) || granted!=authenticatedPlayer ||
            !currentPeer(connection,authenticatedPlayer))return false;
        out=granted;return true;
    }
    uint64_t epoch() const { return epoch_; }
    std::size_t peers() const { return peers_.size(); }
    std::size_t pending(Connection c) const { auto p=peers_.find(c); return p==peers_.end()?0:p->second.input.pending(); }

    // canExecute binds normal alive/blocked/path/gameplay checks. apply binds
    // actual AEIUnit/AEIUnitAI methods on the authority simulation tick. Tests
    // of this class do not simulate a duel, walking or a campaign.
    template<class CanExecute,class Apply> Receipt receive(Connection sender, const Envelope& envelope, CanExecute&& canExecute, Apply&& apply) {
        Receipt receipt;
        auto peer=peers_.find(sender);
        if (peer==peers_.end()) return receipt;
        receipt.authenticated=true;
        if (envelope.zone.size()>128 || envelope.command.spell.size()>128 || envelope.command.additionalActors.size()>=MaxMoveMembers) {
            // Invalid framing is a disconnect condition for the UE adapter,
            // not an order held in the bounded reliable/fast-copy window.
            receipt.malformed=true; receipt.acknowledged=peer->second.input.last(); return receipt;
        }
        for (Envelope& ready:peer->second.input.receive(envelope.sequence,envelope)) {
            Command& command=ready.command;
            auto reject=[&](Reject reason){receipt.rejected.push_back(reason);};
            if (loading_ || peer->second.readyEpoch!=epoch_) { reject(Reject::Loading); continue; }
            if (ready.epoch!=epoch_ || ready.zone!=zone_) { reject(Reject::World); continue; }
            if (!command.additionalActors.empty() && command.action!=Action::Move && command.action!=Action::Swarm) {
                reject(Reject::Unsupported); continue;
            }
            const auto members=std::move(command.additionalActors);
            command.moveMembers.clear();
            // PAR-db92669: a swarm's members are collected as a move's, so its formation has the click's group.
            const bool groupMove = (command.action == Action::Move || command.action == Action::Swarm) && !members.empty();
            const Entity leader=command.actor;
            command.formationSlot=0;
            auto applyMember=[&](Entity entity) {
                command.actor=entity;
                auto actor=owners_.find(entity);
                if (actor==owners_.end()) { reject(Reject::Actor); return; }
                if (actor->second!=peer->second.player) { reject(Reject::Ownership); return; }
                if (command.action!=Action::Move && command.action!=Action::Stop && command.action!=Action::Attack && command.action!=Action::Cast && command.action!=Action::Swarm && !isFollow(command.action) && command.action!=Action::PadWalk && command.action!=Action::PadRelease && !isDirect(command.action)) { reject(Reject::Unsupported); return; }
                if (command.action==Action::PadWalk && !unitDirection(command.x,command.y)) { reject(Reject::Position); return; }
                if (isDirect(command.action) && !directVector(command.action,command.x,command.y)) { reject(Reject::Position); return; }
                if (command.action==Action::DirectLook && !command.hasView) { reject(Reject::Position); return; }
                if (command.hasView && (!isDirect(command.action) || !ei::direct::validView(command.viewOffset,command.viewDirection))) { reject(Reject::Position); return; }
                if (isDirect(command.action) && !directAim(command.action,command.aim)) { reject(Reject::Aim); return; }
                // PAR-f32faf8: Follow on the unit itself is game.exe's leader release (0x5d3de0), sent for a clicked selected unit.
                if ((command.action==Action::Attack || isFollow(command.action)) && (!command.target || (command.target==command.actor && command.action!=Action::Follow))) { reject(Reject::Target); return; }
                if ((command.action==Action::Attack || command.action==Action::Swarm) && (command.aim < -1 || command.aim > 5)) { reject(Reject::Aim); return; }
                if (command.action==Action::Cast && command.spell.empty()) { reject(Reject::Spell); return; }
                if ((command.action==Action::Move || command.action==Action::Swarm || command.action==Action::Cast) && !bounds_.contains(command.x,command.y)) { reject(Reject::Position); return; }
                if (!canExecute(peer->second.player,command)) { reject(Reject::Gameplay); return; }
                if (groupMove) {
                    command.moveMembers.push_back(entity);
                    ++command.formationSlot;
                    return;
                }
                apply(peer->second.player,command);
                ++command.formationSlot;
                ++receipt.applied;
            };
            applyMember(leader);
            for (auto it=members.begin();it!=members.end();++it) {
                if (*it==leader || std::find(members.begin(),it,*it)!=it) { reject(Reject::Actor); continue; }
                applyMember(*it);
            }
            if (groupMove) {
                // A synchronous route failure on the first member needs the rest of this click.
                command.formationSlot = 0;
                for (Entity member : command.moveMembers) {
                    command.actor = member;
                    // An earlier synchronous order can remove or reassign the next member.
                    const auto owner = owners_.find(member);
                    if (owner == owners_.end()) { reject(Reject::Actor); continue; }
                    if (owner->second != peer->second.player) { reject(Reject::Ownership); continue; }
                    if (!canExecute(peer->second.player,command)) { reject(Reject::Gameplay); continue; }
                    apply(peer->second.player,command);
                    ++command.formationSlot;
                    ++receipt.applied;
                }
            }
        }
        receipt.acknowledged=peer->second.input.last();
        return receipt;
    }
};

// This fence is for atomic full snapshots, not individual delta chunks.
// Later delta replication needs per-entity revisions/fragment assembly.
// Replica presentation accepts only a host baseline for the current load and
// newer snapshots thereafter. No AI, scripts, damage or economy live here.
class ReplicaFence {
    uint64_t epoch_ = 0, serial_ = 0;
    bool ready_ = false;
public:
    bool prepare(uint64_t epoch) {
        if (!epoch || epoch<=epoch_) return false;
        epoch_=epoch; serial_=0; ready_=false; return true;
    }
    bool baseline(uint64_t epoch,uint64_t serial) {
        if (epoch!=epoch_ || !serial || ready_) return false;
        serial_=serial; ready_=true; return true;
    }
    bool snapshot(uint64_t epoch,uint64_t serial) {
        if (!ready_ || epoch!=epoch_ || serial<=serial_) return false;
        serial_=serial; return true;
    }
    bool ready() const { return ready_; }
    uint64_t serial() const { return serial_; }
};
} // namespace ei::coop
