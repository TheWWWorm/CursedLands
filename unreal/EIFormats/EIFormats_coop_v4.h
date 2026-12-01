#pragma once
// Independent proposal: not the active UE protocol, RPC or save format.
#include "EIFormats_coop_roster.h"

namespace ei::coopv4 {
using cooprost::Owner;
using cooprost::Seat;
constexpr uint8_t Protocol=4;
constexpr size_t MaxOwners=4096,MaxBodies=4096,MaxRetired=8192,MaxFrame=1024*1024;
enum class Kind:uint8_t {Baseline=1,Delta=2};
enum class Role:uint8_t {Npc,Story,Hero,Mercenary,Pet};
enum BodyFlags:uint8_t {Alive=1,InRoster=2,HeroTagged=4};
struct OwnerRecord {Owner owner;bool reserved=false;std::string label;};
struct Player {Owner owner;Seat seat;uint8_t colour=0;std::string label;};
struct Body {
    uint64_t entity=0,metadata=0;
    Owner durable,command,orphan,lent;
    Role role=Role::Npc;
    uint8_t flags=0;
    uint32_t ordinal=0;
};
struct Frame {
    Kind kind=Kind::Baseline;
    uint64_t epoch=0,baseRevision=0,revision=0;
    Owner localOwner;
    // Both tables are complete projections, even in a delta. They contain no
    // transport handle, checkpoint secret, purse or save archive data.
    std::vector<OwnerRecord> owners;
    std::vector<Player> players;
    std::vector<Body> upserts;
    std::vector<uint64_t> removes;
};
enum class Error {None,UnsupportedVersion,Truncated,TooLarge,BadHeader,ReservedBits,UnknownKind,InvalidCount,InvalidOwner,InvalidText,InvalidValue,TrailingBytes};
bool validText(const std::string& value,size_t maximum=256);
Error encode(const Frame& frame,std::vector<uint8_t>& output);
Error decode(const std::vector<uint8_t>& bytes,Frame& output);
enum class Apply {Accepted,Invalid,NotReady,WrongEpoch,StaleRevision,WrongLocalOwner,DuplicateEntity,RetiredEntity,StaleMetadata,UnknownRemoval};
class State {
    bool ready_=false;
    uint64_t epoch_=0,revision_=0;
    Owner local_;
    std::vector<OwnerRecord> owners_;
    std::vector<Player> players_;
    std::map<uint64_t,Body> bodies_;
    std::set<uint64_t> retired_;
public:
    Apply apply(const Frame& frame);
    bool ready()const{return ready_;}
    uint64_t epoch()const{return epoch_;}
    uint64_t revision()const{return revision_;}
    Owner localOwner()const{return local_;}
    const auto& owners()const{return owners_;}
    const auto& players()const{return players_;}
    const auto& bodies()const{return bodies_;}
    const auto& retired()const{return retired_;}
};
// Trusted server-side delivery state only. Not serializable/authenticatable by
// a client. Native transport must bind one instance to its actual connection.
class PeerFence {
    cooprost::Connection connection_;
    uint64_t epoch_=0,revision_=0,frame_=0;
    uint8_t normalCalls_=0,motionCalls_=0;
    bool acknowledged_=false;
    size_t cursor_=0;
public:
    explicit PeerFence(cooprost::Connection authenticated):connection_(authenticated){}
    bool target(uint64_t epoch,uint64_t revision);
    bool acknowledge(uint64_t epoch,uint64_t revision);
    bool canPose(uint64_t epoch,uint64_t revision)const;
    bool canReserveNormalCall(uint64_t frame) const {return acknowledged_ && frame && frame>=frame_ && (frame!=frame_ || normalCalls_<2);}
    bool reserveNormalCall(uint64_t monotonicFrame);
    // Unreliable pose packets have their own per-frame allowance beside the two normal calls: they never
    // queue reliable state, and the motion byte credit and the connection's own readiness still bound them.
    // In a big fight the normal calls alone left most rows waiting for the next frame (2026-11-19 battle check).
    static constexpr uint8_t MotionCallsPerFrame=4;
    // The allowance follows the host's real frame time: four calls per 1/60 s, at most twelve a frame. A big
    // fight at 2x slows the host to about 30 fps, and a fixed four a frame then halved the pose packets a second
    // just when a crowd needed them most (2026-11-20 battle_big: 202 call stalls in 25 s, 64 KB/s of 200 used).
    static uint8_t motionCallsFor(double frameSeconds);
    bool reserveMotionCall(uint64_t monotonicFrame,uint8_t allowed=MotionCallsPerFrame);
    bool advance(size_t amount,size_t rosterCount);
    size_t cursor()const{return cursor_;}
    cooprost::Connection connection()const{return connection_;}
};
} // namespace ei::coopv4
