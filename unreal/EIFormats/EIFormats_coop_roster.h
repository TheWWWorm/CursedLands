#pragma once
// Phase A values only. No socket, UE object, save serializer, gameplay tick or
// production protocol change. Owner identity is not a six-player seat number.
#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ei::cooprost {
struct Owner {
    int64_t value=-1;
    constexpr Owner()=default;
    explicit constexpr Owner(int64_t id):value(id){}
    friend bool operator==(Owner a,Owner b){return a.value==b.value;}
    friend bool operator!=(Owner a,Owner b){return !(a==b);}
    friend bool operator<(Owner a,Owner b){return a.value<b.value;}
};
struct Connection {
    uint64_t value=0;
    constexpr Connection()=default;
    explicit constexpr Connection(uint64_t id):value(id){}
    friend bool operator==(Connection a,Connection b){return a.value==b.value;}
    friend bool operator!=(Connection a,Connection b){return !(a==b);}
    friend bool operator<(Connection a,Connection b){return a.value<b.value;}
};
struct Seat {
    int value=-1;
    constexpr Seat()=default;
    explicit constexpr Seat(int index):value(index){}
};
struct Scope {
    uint64_t value=0;
    constexpr Scope()=default;
    explicit constexpr Scope(uint64_t id):value(id){}
    friend bool operator==(Scope a,Scope b){return a.value==b.value;}
    friend bool operator!=(Scope a,Scope b){return !(a==b);}
};
constexpr size_t MaxConnected=6;
constexpr Owner Host{0},Uncontrolled{-1};
inline bool validOwner(Owner id){return id.value>=0;}
inline bool validSeat(Seat seat,size_t capacity){return capacity>=1 && capacity<=MaxConnected && seat.value>=0 && size_t(seat.value)<capacity;}

// The platform supplies Unicode-normalized source values. `lower` is exactly
// display.to_lower(); `key` is display.strip_edges().to_lower(). Do not replace
// Godot/UE Unicode normalization with C locale byte-wise std::tolower here.
struct Name {std::string display,lower,key;};
struct Character {
    Owner owner;
    Name name;
    std::string prototypeTitle;
    bool primaryPresent=false;
};
struct Binding {Owner owner;Seat seat;Name name;};
struct Tally {
    std::string key,sid,name;
    Owner owner;
    int64_t sequence=0;
    bool active=false;
};
using Receipts=std::map<std::string,int64_t>;
struct Document {
    uint32_t schema=1;
    // Preserve source Dictionary insertion order for same-name reservations.
    std::vector<Character> characters;
    std::vector<Tally> tallies;
};
inline Document durableSnapshot(const Document& live) {
    // CoopProgress.before_save copies the live tally and clears transient
    // peer/activity fields. This value projection has no serializer or path.
    Document saved=live;
    for(auto& row:saved.tallies)row.active=false;
    return saved;
}
inline const Character* character(const Document& doc,Owner owner) {
    const auto found=std::find_if(doc.characters.begin(),doc.characters.end(),[&](const Character& row){return row.owner==owner;});
    return found==doc.characters.end()?nullptr:&*found;
}
inline bool ownerConnected(const std::map<Connection,Binding>& peers,Owner owner) {
    return std::any_of(peers.begin(),peers.end(),[&](const auto& row){return row.second.owner==owner;});
}
inline bool namedOrphan(const Character& row) {
    // Unchanged Session._orphan_owner_named value rule. A default prototype
    // title is not a named reservation, even when it occupies a saved index.
    return row.primaryPresent && row.name.display!=row.prototypeTitle;
}
inline std::optional<Owner> sourceSlot(const Document& doc,const std::map<Connection,Binding>& peers,const std::string& requestedKey) {
    // Session._player_slot (campaign branch), not a connected-seat allocator.
    for(const auto& row:doc.characters)
        if(row.owner.value>0 && !ownerConnected(peers,row.owner) && row.primaryPresent && row.name.lower==requestedKey)
            return row.owner;
    for(int64_t id=1;;++id) {
        const Owner candidate{id};const auto saved=character(doc,candidate);
        if(!ownerConnected(peers,candidate) && !(saved && namedOrphan(*saved)))return candidate;
        if(id==std::numeric_limits<int64_t>::max())return {};
    }
}
enum class ReturnStatus { Match,NotRequested,NoEvidence,AmbiguousTally,StaleReceipt,ActiveOwner,MissingCharacter,ReplacedCharacter,AmbiguousOwner };
struct ReturnResolution {ReturnStatus status=ReturnStatus::NoEvidence;Owner owner=Uncontrolled;size_t tally=0;};
inline ReturnResolution resolveRenamed(const Document& doc,const std::map<Connection,Binding>& peers,const std::string& newKey,const Receipts& receipts,bool authority=true) {
    // Unchanged CoopProgress.renamed_slot predicates; detailed status is local
    // diagnostic data. Failure means no old-owner claim, not necessarily that
    // a source-compatible caller must refuse joining as a fresh character.
    if(!authority || newKey.empty() || std::any_of(doc.tallies.begin(),doc.tallies.end(),[&](const Tally& row){return row.key==newKey;}))
        return {ReturnStatus::NotRequested};
    std::optional<size_t> previous;
    for(size_t i=0;i<doc.tallies.size();++i) {
        const auto& row=doc.tallies[i];
        if(!row.sid.empty() && receipts.count(row.sid)) {
            if(previous)return {ReturnStatus::AmbiguousTally};
            previous=i;
        }
    }
    if(!previous)return {ReturnStatus::NoEvidence};
    const auto& row=doc.tallies[*previous];
    const auto proof=receipts.find(row.sid);
    if(row.owner.value<=0 || row.sequence<=0 || proof==receipts.end() || proof->second!=row.sequence)
        return {ReturnStatus::StaleReceipt};
    if(row.active || ownerConnected(peers,row.owner))return {ReturnStatus::ActiveOwner};
    const auto hero=character(doc,row.owner);
    if(!hero || !hero->primaryPresent)return {ReturnStatus::MissingCharacter};
    if(hero->name.key!=row.key)return {ReturnStatus::ReplacedCharacter};
    for(size_t i=0;i<doc.tallies.size();++i)
        if(i!=*previous && doc.tallies[i].owner==row.owner)return {ReturnStatus::AmbiguousOwner};
    return {ReturnStatus::Match,row.owner,*previous};
}
inline bool validDocument(const Document& doc) {
    if(doc.schema!=1 || doc.characters.size()>4096 || doc.tallies.size()>4096)return false;
    std::set<Owner> owners;std::set<std::string> keys;
    for(const auto& row:doc.characters)
        if(!validOwner(row.owner) || !owners.insert(row.owner).second || row.name.display.size()>256 || row.name.key.size()>256 || row.prototypeTitle.size()>256)return false;
    for(const auto& row:doc.tallies)
        if(row.owner.value<=0 || !character(doc,row.owner) || row.key.empty() || row.key.size()>256 || row.sid.size()>128 || row.sequence<0 || !keys.insert(row.key).second)return false;
    // Ambiguous sid/owner tallies are deliberately retained as old data;
    // resolveRenamed refuses those claims without rewriting the save.
    return owners.count(Host)!=0;
}

enum class Admission { Accepted,Capacity,DuplicateConnection,InvalidConnection,DuplicateOwner,InvalidPlan,InvalidCapacity,InvalidDocument,ExhaustedOwner };
enum class JoinKind { Fresh,SameNameReservation,CheckpointRename };
struct JoinResult {Admission status=Admission::InvalidPlan;Owner owner=Uncontrolled;Seat seat{};JoinKind kind=JoinKind::Fresh;ReturnStatus returnStatus=ReturnStatus::NoEvidence;};
enum class Role { Hero,Mercenary,Pet,Story,Npc };
enum class Control { Player,Follow };
struct Unit {
    uint64_t entity=0,epoch=0;
    Owner durable,command,orphan,lent;
    Role role=Role::Npc;
    uint32_t ordinal=0;
    uint64_t birthOrder=0;
    bool inRoster=false,heroTagged=false;
    bool alive=true;
    Control control=Control::Player;
};

class Kernel {
public:
    // An opaque server-created plan. No owner, seat or local-controller field
    // comes from a prospective client's request. Revision fences stale plans.
    class Plan {
        friend class Kernel;
        uint64_t revision_=0;
        Scope scope_;
        Owner owner_;
        Name name_;
        JoinKind kind_=JoinKind::Fresh;
        ReturnResolution returned_;
        bool valid_=false;
    public:
        Plan()=default;
        Owner owner()const{return owner_;}
        bool valid()const{return valid_;}
        ReturnStatus returnStatus()const{return returned_.status;}
    };
private:
    Document document_;
    std::map<Connection,Binding> peers_;
    std::map<uint64_t,Unit> units_;
    uint64_t revision_=1,epoch_=0;
    uint64_t births_=0;
    Scope scope_;
    size_t capacity_=0;
    bool valid_=false;
public:
    Kernel(Document document,Connection authenticatedHost,size_t capacity,Scope scope):document_(std::move(document)),scope_(scope),capacity_(capacity) {
        valid_=scope.value && validDocument(document_) && capacity>=1 && capacity<=MaxConnected;
        if(valid_)peers_.emplace(authenticatedHost,Binding{Host,Seat{0},character(document_,Host)->name});
    }
    bool valid()const{return valid_;}
    const Document& document()const{return document_;}
    const auto& peers()const{return peers_;}
    const auto& units()const{return units_;}
    uint64_t revision()const{return revision_;}
    uint64_t epoch()const{return epoch_;}
    bool captureCharacter(Character value) {
        // Trusted authority projection of a real character record. A lobby
        // connection alone does not invent a hero or reserve an empty body.
        if(!valid_ || !validOwner(value.owner) || (!character(document_,value.owner) && !ownerConnected(peers_,value.owner)))return false;
        auto next=document_;
        const auto found=std::find_if(next.characters.begin(),next.characters.end(),[&](const Character& row){return row.owner==value.owner;});
        if(found==next.characters.end())next.characters.push_back(std::move(value));else *found=std::move(value);
        if(!validDocument(next))return false;
        document_=std::move(next);++revision_;return true;
    }
    std::optional<Owner> authenticatedOwner(Connection connection)const {
        const auto found=peers_.find(connection);return found==peers_.end()?std::optional<Owner>{}:found->second.owner;
    }
    Plan plan(const Name& name,const Receipts& receipts={})const {
        Plan result;
        if(!valid_ || name.display.empty() || name.display.size()>256 || name.key.empty() || name.key.size()>256)return result;
        result.revision_=revision_;result.scope_=scope_;result.name_=name;
        result.returned_=resolveRenamed(document_,peers_,name.key,receipts);
        if(result.returned_.status==ReturnStatus::Match) {
            result.owner_=result.returned_.owner;result.kind_=JoinKind::CheckpointRename;
        } else {
            const auto owner=sourceSlot(document_,peers_,name.key);if(!owner)return result;
            result.owner_=*owner;const auto previous=character(document_,*owner);
            result.kind_=previous && previous->primaryPresent && previous->name.lower==name.key?JoinKind::SameNameReservation:JoinKind::Fresh;
        }
        result.valid_=result.owner_.value>0;return result;
    }
    JoinResult admit(Connection authenticated,const Plan& plan) {
        if(!valid_)return {Admission::InvalidDocument};
        if(peers_.count(authenticated))return {Admission::DuplicateConnection};
        if(!authenticated.value)return {Admission::InvalidConnection};
        if(peers_.size()>=capacity_)return {Admission::Capacity};
        if(!plan.valid_ || plan.scope_!=scope_ || plan.revision_!=revision_ || plan.owner_.value<=0)return {Admission::InvalidPlan};
        if(ownerConnected(peers_,plan.owner_))return {Admission::DuplicateOwner};
        Seat seat;
        for(size_t i=1;i<capacity_;++i)
            if(std::none_of(peers_.begin(),peers_.end(),[&](const auto& row){return row.second.seat.value==int(i);})) {seat=Seat{int(i)};break;}
        if(!validSeat(seat,capacity_))return {Admission::Capacity};
        peers_.emplace(authenticated,Binding{plan.owner_,seat,plan.name_});
        if(plan.kind_==JoinKind::CheckpointRename) {
            auto& tally=document_.tallies[plan.returned_.tally];tally.key=plan.name_.key;tally.name=plan.name_.display;
            // Full source on_hello commits the proven alias to its character.
            // This value kernel changes no stats, personal purse or save bytes.
            for(auto& row:document_.characters)if(row.owner==plan.owner_)row.name=plan.name_;
        }
        for(auto& row:document_.tallies)if(row.owner==plan.owner_)row.active=true;
        // Reclaim existing records only; no actor/body construction occurs.
        for(auto& row:units_) {
            if(row.second.lent==plan.owner_) {row.second.command=plan.owner_;row.second.lent=Uncontrolled;}
            if(row.second.orphan==plan.owner_ && row.second.command==Uncontrolled) {
                row.second.command=plan.owner_;row.second.orphan=Uncontrolled;row.second.control=Control::Player;
            }
        }
        ++revision_;return {Admission::Accepted,plan.owner_,seat,plan.kind_,plan.returned_.status};
    }
    // The server has authenticated the replacement. Preserve the binding and
    // ownership of every unit, while fencing plans and commands from the old transport.
    bool replaceTransport(Connection oldTransport,Connection newTransport) {
        const auto old=peers_.find(oldTransport);
        if(old==peers_.end() || old->second.owner==Host || !newTransport.value || peers_.count(newTransport))return false;
        auto binding=peers_.extract(old);
        binding.key()=newTransport;
        peers_.insert(std::move(binding));
        ++revision_;
        return true;
    }
    bool disconnect(Connection authenticated) {
        const auto found=peers_.find(authenticated);if(found==peers_.end() || found->second.owner==Host)return false;
        const Owner owner=found->second.owner;peers_.erase(found);
        for(auto& row:units_)if(row.second.command==owner) {
            row.second.command=Uncontrolled;row.second.orphan=owner;row.second.control=Control::Follow;
        }
        for(auto& row:document_.tallies)if(row.owner==owner)row.active=false;
        ++revision_;return true;
    }
    bool beginWorld(uint64_t epoch) {
        if(!valid_ || !epoch || epoch<=epoch_)return false;
        epoch_=epoch;units_.clear();births_=0;++revision_;return true;
    }
    bool attach(Unit unit) {
        if(!valid_ || !epoch_ || unit.epoch!=epoch_ || !unit.entity || !validOwner(unit.durable) || units_.count(unit.entity))return false;
        if(!character(document_,unit.durable) && !ownerConnected(peers_,unit.durable))return false;
        if(unit.lent!=Uncontrolled) {
            // Source _spawn_merc/_spawn_pet may give a present player command
            // while the absent character's record remains the durable owner.
            if(unit.lent!=unit.durable || ownerConnected(peers_,unit.durable) ||
                (unit.role!=Role::Mercenary && unit.role!=Role::Pet) || !validOwner(unit.command) || !ownerConnected(peers_,unit.command))return false;
            unit.orphan=Uncontrolled;
        } else {
            unit.command=ownerConnected(peers_,unit.durable)?unit.durable:Uncontrolled;
            unit.orphan=unit.command==Uncontrolled?unit.durable:Uncontrolled;
        }
        unit.control=unit.command==Uncontrolled?Control::Follow:Control::Player;
        unit.birthOrder=++births_;
        units_.emplace(unit.entity,std::move(unit));++revision_;return true;
    }
    bool setAlive(uint64_t entity,uint64_t epoch,bool alive) {
        const auto found=units_.find(entity);if(epoch!=epoch_ || found==units_.end())return false;
        found->second.alive=alive;return true; // Death never changes ownership.
    }
    // Identity/body availability only. The existing authority's baseline,
    // ordered-input, script, payment and range gates remain separately required.
    bool ownsLivingUnit(Connection authenticated,uint64_t entity,uint64_t epoch)const {
        const auto owner=authenticatedOwner(authenticated);const auto unit=units_.find(entity);
        return owner && epoch==epoch_ && unit!=units_.end() && unit->second.epoch==epoch && unit->second.alive && unit->second.command==*owner;
    }
    std::vector<uint64_t> faces(Owner local,bool multiplayer=true)const {
        std::vector<const Unit*> own,foreign;
        for(const auto& row:units_) {
            const auto& unit=row.second;if(!unit.alive || !validOwner(unit.command))continue;
            if(unit.command==local)own.push_back(&unit);
            else if(multiplayer && unit.heroTagged)foreign.push_back(&unit);
        }
        std::stable_sort(own.begin(),own.end(),[](const Unit* a,const Unit* b){
            if(a->inRoster!=b->inRoster)return a->inRoster;
            if(a->inRoster && a->ordinal!=b->ordinal)return a->ordinal<b->ordinal;
            return a->birthOrder<b->birthOrder;
        });
        std::sort(foreign.begin(),foreign.end(),[](const Unit* a,const Unit* b){return a->birthOrder<b->birthOrder;});
        std::vector<uint64_t> result;for(const auto row:own)result.push_back(row->entity);for(const auto row:foreign)result.push_back(row->entity);return result;
    }
};

enum class ArchiveKind { LegacySolo,LegacyUnknown,VersionedRoster };
enum class LoadIntent { Solo,ResumeCoop };
enum class Migration { PreserveSolo,NeedsExplicitNewSession,ReadyRoster,UnsupportedSchema,InvalidRoster };
struct MigrationResult {Migration decision=Migration::UnsupportedSchema;std::optional<Document> roster;bool writesSource=false;std::vector<uint8_t> soloPayload;};
inline MigrationResult migration(ArchiveKind kind,LoadIntent intent,const std::optional<Document>& document={}) {
    // Classification is supplied by the trusted archive reader, never a peer.
    // This planner owns no bytes/path and never rewrites an old archive.
    if(kind!=ArchiveKind::VersionedRoster)
        return {intent==LoadIntent::Solo?Migration::PreserveSolo:Migration::NeedsExplicitNewSession,{},false,{}};
    if(!document || document->schema!=1)return {Migration::UnsupportedSchema,{},false,{}};
    if(!validDocument(*document))return {Migration::InvalidRoster,{},false,{}};
    return {Migration::ReadyRoster,*document,false,{}};
}
struct ArchiveInput {ArchiveKind kind=ArchiveKind::LegacyUnknown;std::vector<uint8_t> bytes;std::optional<Document> roster;};
inline MigrationResult migration(const ArchiveInput& archive,LoadIntent intent) {
    auto result=migration(archive.kind,intent,archive.roster);
    if(result.decision==Migration::PreserveSolo)result.soloPayload=archive.bytes;
    return result;
}
} // namespace ei::cooprost
