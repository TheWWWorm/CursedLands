#pragma once
#include "EIFormats_coop_views.h"
#include <map>
#include <set>

namespace ei::coopgame {
// A sanity bound on a world's figures, not a gameplay limit: Godot's session has none, and LMP quest
// zones hold several hundred (z9q3 more than 256). Rows still travel RowsPerChunk to a reliable chunk.
constexpr size_t MaxRows=4096,RowsPerChunk=8;
// Start after the last successful stream, not after the last attempted stream.
// Empty streams cost no capacity; a blocked connection preserves fairness.
struct DeliveryRotation {
    static constexpr int Lanes=10;
    int next=0;
    int lane(int first,int offset)const{return (first+offset)%Lanes;}
    void sent(int lane){next=(lane+1)%Lanes;}
};
inline bool needsBodyMetadata(bool cachedHasBody,bool liveHasBody){return cachedHasBody!=liveHasBody;}
struct Header {
    uint64_t epoch=0,baseline=0,roster=0,serial=0,owned=0,host=0;
    int64_t local=-1;
    size_t count=0;
    std::string zone,map,mob;
};
// host 0: no host hero in this zone (an LMP zone held for a guest party alone, AUD-039769e).
inline bool valid(const Header& h) {
    const auto maximum=uint64_t(INT64_MAX);
    return h.epoch && h.epoch<=maximum && h.baseline && h.baseline<=maximum && h.roster && h.roster<=maximum &&
        h.serial && h.serial<=maximum && h.owned && h.owned<=maximum && h.host<=maximum && h.local>=0 &&
        h.count && h.count<=MaxRows && !h.zone.empty() && h.zone.size()<=128 && !h.map.empty() && h.map.size()<=128 && !h.mob.empty() && h.mob.size()<=128;
}
struct Row {coopview::Metadata metadata;coopview::Motion motion;};
// Reliable chunks stage a whole value world. Native code must build every real
// figure/map successfully before commit(), and ACK only that committed header.
class Baseline {
    Header active_,pending_;
    std::map<uint64_t,Row> staged_;
    std::map<uint64_t,coopview::Stream> views_;
    bool pending=false,sealed=false,ready_=false;
public:
    bool begin(Header h) {
        if(!valid(h) || h.epoch<active_.epoch || (h.epoch==active_.epoch && h.baseline<=active_.baseline) ||
            (pending && (h.epoch<pending_.epoch || (h.epoch==pending_.epoch && h.baseline<=pending_.baseline))))return false;
        pending_=std::move(h);staged_.clear();pending=true;sealed=false;ready_=false;return true;
    }
    bool append(const Row& row) {
        if(!pending || sealed || staged_.size()>=pending_.count || row.metadata.epoch!=pending_.epoch ||
            row.motion.epoch!=pending_.epoch || row.motion.serial!=pending_.serial ||
            row.metadata.entity!=row.motion.entity || row.metadata.version!=row.motion.metadata ||
            row.metadata.entity>uint64_t(INT64_MAX) || row.metadata.version>uint64_t(INT64_MAX) ||
            !coopview::valid(row.metadata) || !coopview::valid(row.motion) || row.metadata.hasBody!=row.motion.hasBody || staged_.count(row.metadata.entity))return false;
        staged_.emplace(row.metadata.entity,row);return true;
    }
    bool seal() {
        if(!pending || sealed || staged_.size()!=pending_.count)return false;
        const auto own=staged_.find(pending_.owned),host=staged_.find(pending_.host);
        const bool hostOk=pending_.host==0 || (host!=staged_.end() && host->second.metadata.owner==0 && host->second.metadata.party);
        if(own==staged_.end() || own->second.metadata.owner!=pending_.local || !own->second.metadata.party || !hostOk)return false;
        sealed=true;return true;
    }
    bool commit() {
        if(!pending || !sealed)return false;
        std::map<uint64_t,coopview::Stream> next;
        for(const auto& [id,row]:staged_) {
            coopview::Stream stream;
            if(!stream.prepare(pending_.epoch) || !stream.baseline(row.metadata,row.motion))return false;
            next.emplace(id,std::move(stream));
        }
        views_=std::move(next);active_=pending_;staged_.clear();pending=false;sealed=false;ready_=true;return true;
    }
    void abort(){pending=false;sealed=false;ready_=false;staged_.clear();}
    bool validDelta(uint64_t epoch,uint64_t baseline,const std::vector<Row>& added,const std::vector<uint64_t>& removed)const {
        if(!ready_ || pending || epoch!=active_.epoch || baseline!=active_.baseline ||
            added.size()+removed.size()>RowsPerChunk || added.size()+removed.size()==0 ||
            removed.size()>views_.size() || views_.size()-removed.size()+added.size()>MaxRows)return false;
        std::set<uint64_t> seen;
        for(uint64_t id:removed)
            if(id==active_.owned || id==active_.host || !views_.count(id) || !seen.insert(id).second)return false;
        for(const auto& row:added) {
            const auto& m=row.metadata;const auto& p=row.motion;
            if(m.epoch!=epoch || p.epoch!=epoch || m.entity!=p.entity || m.version!=p.metadata ||
                m.hasBody!=p.hasBody || views_.count(m.entity) || !seen.insert(m.entity).second ||
                !coopview::valid(m) || !coopview::valid(p))return false;
        }
        return true;
    }
    bool delta(uint64_t epoch,uint64_t baseline,const std::vector<Row>& added,const std::vector<uint64_t>& removed) {
        if(!validDelta(epoch,baseline,added,removed))return false;
        std::map<uint64_t,coopview::Stream> prepared;
        for(const auto& row:added) {
            coopview::Stream stream;
            if(!stream.prepare(epoch) || !stream.baseline(row.metadata,row.motion))return false;
            prepared.emplace(row.metadata.entity,std::move(stream));
        }
        for(uint64_t id:removed)views_.erase(id);
        views_.merge(prepared);
        return true;
    }
    bool ready()const{return ready_;}
    const Header& header()const{return active_;}
    const Header& target()const{return pending_;}
    const auto& staged()const{return staged_;}
    const auto& views()const{return views_;}
};
// Coalesce one reliable receipt without losing rejection reasons or silently
// wrapping counters. On overflow the caller closes that authenticated peer.
struct Receipt {
    uint64_t acknowledged=0;
    int32_t applied=0;
    std::vector<uint8_t> rejected;
    bool append(uint64_t ack,uint64_t count,const uint8_t* reasons,size_t size) {
        if(ack>uint64_t(INT64_MAX) || count>uint64_t(INT32_MAX-applied) ||
            size>256-rejected.size() || (size && !reasons))return false;
        acknowledged=std::max(acknowledged,ack);applied+=int32_t(count);
        if(size)rejected.insert(rejected.end(),reasons,reasons+size);return true;
    }
    template<class Close> bool appendOrClose(uint64_t ack,uint64_t count,const uint8_t* reasons,size_t size,Close close) {
        if(append(ack,count,reasons,size))return true;
        close();return false;
    }
};
// CL-691: on a shared arrival wait for every admitted seat's gameplay ACK before
// confirming the first one. A late join or expiry of the host hold has no barrier.
template<class Peers, class Acknowledged>
bool arrivalReady(bool holding, const Peers& peers, Acknowledged acknowledged) {
    if (holding) for (const auto& peer : peers)
        if (peer->Admitted && !peer->Closing && !acknowledged(*peer)) return false;
    return true;
}

// An ACK schedules one confirmation. Authority/input/pose readiness must wait
// until the normal peer pump actually queues it within its existing budget.
class Activation {
    bool pending_=false,active_=false;
public:
    bool acknowledge(){if(pending_ || active_)return false;pending_=true;return true;}
    template<class Reserve,class Send> bool flush(Reserve reserve,Send send){
        if(!pending_ || !reserve())return false;
        send();pending_=false;active_=true;return true;
    }
    void reset(){pending_=false;active_=false;}
    bool pending()const{return pending_;}
    bool active()const{return active_;}
};
// Server-owned ACK gate: a roster ACK never substitutes for a gameplay ACK.
class Permit {
    Header wanted_;
    bool acknowledged_=false;
public:
    bool target(Header h){if(!valid(h))return false;wanted_=std::move(h);acknowledged_=false;return true;}
    bool acknowledge(uint64_t epoch,uint64_t baseline,uint64_t roster,uint64_t serial) {
        if(epoch!=wanted_.epoch || baseline!=wanted_.baseline || roster!=wanted_.roster || serial!=wanted_.serial || !valid(wanted_))return false;
        acknowledged_=true;return true;
    }
    void revoke(){acknowledged_=false;}
    bool ready(uint64_t epoch,uint64_t baseline,uint64_t roster)const {
        return acknowledged_ && epoch==wanted_.epoch && baseline==wanted_.baseline && roster==wanted_.roster;
    }
    const Header& header()const{return wanted_;}
};
}
