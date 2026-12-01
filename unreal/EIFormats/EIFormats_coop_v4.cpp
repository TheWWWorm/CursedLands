#include "EIFormats_coop_v4.h"
#include <algorithm>
#include <cmath>

namespace ei::coopv4 {
namespace {
constexpr uint32_t Magic=0x344f4945; // bytes E I O 4
bool ownerValue(Owner value){return value.value>=-1;}
bool roleValue(Role value){return uint8_t(value)<=uint8_t(Role::Pet);}
struct Writer {
    std::vector<uint8_t> bytes;
    void number(uint64_t value,size_t count){for(size_t i=0;i<count;++i)bytes.push_back(uint8_t(value>>(i*8)));}
    void owner(Owner value){number(uint64_t(value.value),8);}
    void text(const std::string& value){number(value.size(),2);bytes.insert(bytes.end(),value.begin(),value.end());}
};
struct Reader {
    const std::vector<uint8_t>& bytes;size_t at=0;Error error=Error::None;
    size_t left()const{return bytes.size()-at;}
    uint64_t number(size_t count){
        if(error!=Error::None)return 0;
        if(count>left()){error=Error::Truncated;return 0;}
        uint64_t result=0;for(size_t i=0;i<count;++i)result|=uint64_t(bytes[at++])<<(i*8);return result;
    }
    Owner owner(){const auto raw=number(8);if(raw==UINT64_MAX)return Owner{-1};if(raw>uint64_t(INT64_MAX)){error=Error::InvalidOwner;return {}; }return Owner{int64_t(raw)};}
    void reserved(size_t count){if(number(count)!=0 && error==Error::None)error=Error::ReservedBits;}
    std::string text(){
        const auto size=number(2);if(error!=Error::None)return {};
        if(size>256){error=Error::InvalidText;return {};}
        if(size>left()){error=Error::Truncated;return {};}
        std::string result(bytes.begin()+at,bytes.begin()+at+size);at+=size;
        if(!validText(result))error=Error::InvalidText;
        return result;
    }
};
Error shape(const Frame& frame){
    if(frame.kind!=Kind::Baseline && frame.kind!=Kind::Delta)return Error::UnknownKind;
    if(!frame.epoch || !frame.revision || frame.localOwner.value<0 || (frame.kind==Kind::Baseline && (frame.baseRevision || !frame.removes.empty())))return Error::InvalidValue;
    if(frame.owners.empty() || frame.owners.size()>MaxOwners || frame.players.empty() || frame.players.size()>6 || frame.upserts.size()>MaxBodies || frame.removes.size()>MaxBodies)return Error::InvalidCount;
    for(const auto& row:frame.owners)if(row.owner.value<0 || !validText(row.label))return Error::InvalidValue;
    for(const auto& row:frame.players)if(row.owner.value<0 || !cooprost::validSeat(row.seat,6) || row.colour>5 || !validText(row.label))return Error::InvalidValue;
    for(const auto& row:frame.upserts)if(!row.entity || !row.metadata || !ownerValue(row.durable) || !ownerValue(row.command) || !ownerValue(row.orphan) || !ownerValue(row.lent) || !roleValue(row.role) || (row.flags&~uint8_t(7)))return Error::InvalidValue;
    for(const auto id:frame.removes)if(!id)return Error::InvalidValue;
    return Error::None;
}
bool validProjection(const std::vector<OwnerRecord>& owners,const std::vector<Player>& players,const std::map<uint64_t,Body>& bodies,Owner local){
    std::set<int64_t> known,connected;std::set<int> seats,colours;
    for(const auto& row:owners)if(!known.insert(row.owner.value).second)return false;
    if(!known.count(0))return false;
    bool host=false;
    for(const auto& row:players){
        if(!known.count(row.owner.value) || !connected.insert(row.owner.value).second || !seats.insert(row.seat.value).second || !colours.insert(row.colour).second)return false;
        if(row.owner.value==0){if(row.seat.value!=0)return false;host=true;}
        else if(row.seat.value==0)return false;
    }
    if(!host || !connected.count(local.value))return false;
    auto reference=[&](Owner value){return value.value==-1 || known.count(value.value);};
    for(const auto& pair:bodies){
        const auto& row=pair.second;
        if(!reference(row.durable) || !reference(row.orphan) || !reference(row.lent) || (row.command.value>=0 && !connected.count(row.command.value)))return false;
        if((row.flags&InRoster) && row.durable.value<0)return false;
        if(row.lent.value>=0 && (row.durable!=row.lent || (row.role!=Role::Mercenary && row.role!=Role::Pet) || connected.count(row.lent.value)))return false;
    }
    return true;
}
} // namespace
bool validText(const std::string& value,size_t maximum){
    if(value.size()>maximum)return false;
    for(size_t i=0;i<value.size();){
        const auto first=uint8_t(value[i++]);if(!first)return false;
        if(first<0x80)continue;
        uint32_t scalar=0;size_t continuation=0;uint32_t minimum=0;
        if(first>=0xc2 && first<=0xdf){scalar=first&31;continuation=1;minimum=0x80;}
        else if(first>=0xe0 && first<=0xef){scalar=first&15;continuation=2;minimum=0x800;}
        else if(first>=0xf0 && first<=0xf4){scalar=first&7;continuation=3;minimum=0x10000;}
        else return false;
        if(continuation>value.size()-i)return false;
        for(size_t n=0;n<continuation;++n){const auto next=uint8_t(value[i++]);if((next&0xc0)!=0x80)return false;scalar=(scalar<<6)|(next&63);}
        if(scalar<minimum || scalar>0x10ffff || (scalar>=0xd800 && scalar<=0xdfff))return false;
    }
    return true;
}
Error encode(const Frame& frame,std::vector<uint8_t>& output){
    const auto checked=shape(frame);if(checked!=Error::None)return checked;
    Writer body;body.number(frame.epoch,8);body.number(frame.baseRevision,8);body.number(frame.revision,8);body.owner(frame.localOwner);
    body.number(frame.owners.size(),2);body.number(frame.players.size(),1);body.number(0,1);body.number(frame.upserts.size(),2);body.number(frame.removes.size(),2);
    for(const auto& row:frame.owners){body.owner(row.owner);body.number(row.reserved?1:0,1);body.number(0,1);body.text(row.label);}
    for(const auto& row:frame.players){body.owner(row.owner);body.number(uint8_t(row.seat.value),1);body.number(row.colour,1);body.number(0,2);body.text(row.label);}
    for(const auto& row:frame.upserts){body.number(row.entity,8);body.number(row.metadata,8);body.owner(row.durable);body.owner(row.command);body.owner(row.orphan);body.owner(row.lent);body.number(uint8_t(row.role),1);body.number(row.flags,1);body.number(0,2);body.number(row.ordinal,4);}
    for(auto id:frame.removes)body.number(id,8);
    if(body.bytes.size()>MaxFrame-12)return Error::TooLarge;
    Writer envelope;envelope.number(Protocol,1);envelope.number(uint8_t(frame.kind),1);envelope.number(0,2);envelope.number(Magic,4);envelope.number(body.bytes.size(),4);envelope.bytes.insert(envelope.bytes.end(),body.bytes.begin(),body.bytes.end());
    output=std::move(envelope.bytes);return Error::None;
}
Error decode(const std::vector<uint8_t>& bytes,Frame& output){
    // The version gate is intentionally before size/header/count/payload work.
    if(bytes.empty())return Error::Truncated;
    if(bytes[0]!=Protocol)return Error::UnsupportedVersion;
    if(bytes.size()>MaxFrame)return Error::TooLarge;
    Reader in{bytes};in.number(1);const auto kind=in.number(1);in.reserved(2);const auto magic=in.number(4);const auto size=in.number(4);
    if(in.error!=Error::None)return in.error;
    if(kind<1 || kind>2)return Error::UnknownKind;
    if(magic!=Magic)return Error::BadHeader;
    if(size!=in.left())return size>in.left()?Error::Truncated:Error::TrailingBytes;
    Frame next;next.kind=Kind(kind);next.epoch=in.number(8);next.baseRevision=in.number(8);next.revision=in.number(8);next.localOwner=in.owner();
    const auto owners=in.number(2),players=in.number(1);in.reserved(1);const auto upserts=in.number(2),removes=in.number(2);
    if(in.error!=Error::None)return in.error;
    if(!owners || owners>MaxOwners || !players || players>6 || upserts>MaxBodies || removes>MaxBodies)return Error::InvalidCount;
    if(owners*12+players*14+upserts*56+removes*8>in.left())return Error::Truncated;
    next.owners.reserve(size_t(owners));next.players.reserve(size_t(players));next.upserts.reserve(size_t(upserts));next.removes.reserve(size_t(removes));
    for(size_t i=0;i<owners && in.error==Error::None;++i){OwnerRecord row;row.owner=in.owner();const auto flags=in.number(1);if(flags&~uint64_t(1))in.error=Error::ReservedBits;row.reserved=(flags&1)!=0;in.reserved(1);row.label=in.text();next.owners.push_back(std::move(row));}
    for(size_t i=0;i<players && in.error==Error::None;++i){Player row;row.owner=in.owner();row.seat=Seat{int(in.number(1))};row.colour=uint8_t(in.number(1));in.reserved(2);row.label=in.text();next.players.push_back(std::move(row));}
    for(size_t i=0;i<upserts && in.error==Error::None;++i){Body row;row.entity=in.number(8);row.metadata=in.number(8);row.durable=in.owner();row.command=in.owner();row.orphan=in.owner();row.lent=in.owner();row.role=Role(in.number(1));row.flags=uint8_t(in.number(1));in.reserved(2);row.ordinal=uint32_t(in.number(4));next.upserts.push_back(row);}
    for(size_t i=0;i<removes && in.error==Error::None;++i)next.removes.push_back(in.number(8));
    if(in.error!=Error::None)return in.error;
    if(in.left())return Error::TrailingBytes;
    const auto checked=shape(next);if(checked!=Error::None)return checked;
    output=std::move(next);return Error::None;
}
Apply State::apply(const Frame& frame){
    if(shape(frame)!=Error::None)return Apply::Invalid;
    if(frame.kind==Kind::Baseline){if(ready_ && frame.epoch<=epoch_)return Apply::WrongEpoch;}
    else {
        if(!ready_)return Apply::NotReady;
        if(frame.epoch!=epoch_)return Apply::WrongEpoch;
        if(frame.baseRevision!=revision_ || revision_==UINT64_MAX || frame.revision!=revision_+1)return Apply::StaleRevision;
        if(frame.localOwner!=local_)return Apply::WrongLocalOwner;
    }
    // A roster transaction cannot silently delete durable history. Starting
    // a different campaign needs a different native session/state instance.
    if(ready_)for(const auto& previous:owners_)
        if(std::none_of(frame.owners.begin(),frame.owners.end(),[&](const OwnerRecord& row){return row.owner==previous.owner;}))return Apply::Invalid;
    auto nextBodies=frame.kind==Kind::Baseline?std::map<uint64_t,Body>{}:bodies_;
    auto nextRetired=frame.kind==Kind::Baseline?std::set<uint64_t>{}:retired_;
    std::set<uint64_t> touched;
    for(const auto id:frame.removes){
        if(!touched.insert(id).second)return Apply::DuplicateEntity;
        if(!nextBodies.erase(id))return Apply::UnknownRemoval;
        nextRetired.insert(id);
    }
    for(const auto& row:frame.upserts){
        if(!touched.insert(row.entity).second)return Apply::DuplicateEntity;
        if(nextRetired.count(row.entity))return Apply::RetiredEntity;
        const auto old=nextBodies.find(row.entity);if(old!=nextBodies.end() && row.metadata<=old->second.metadata)return Apply::StaleMetadata;
        nextBodies[row.entity]=row;
    }
    if(nextBodies.size()>MaxBodies || nextRetired.size()>MaxRetired || !validProjection(frame.owners,frame.players,nextBodies,frame.localOwner))return Apply::Invalid;
    // Commit all identity/ownership/connection references together. The native
    // adapter must separately stage full metadata/actor presentation readiness.
    epoch_=frame.epoch;revision_=frame.revision;local_=frame.localOwner;owners_=frame.owners;players_=frame.players;bodies_=std::move(nextBodies);retired_=std::move(nextRetired);ready_=true;return Apply::Accepted;
}
bool PeerFence::target(uint64_t epoch,uint64_t revision){
    if(!epoch || !revision || epoch<epoch_ || (epoch==epoch_ && revision<=revision_))return false;
    epoch_=epoch;revision_=revision;acknowledged_=false;cursor_=0;return true;
}
bool PeerFence::acknowledge(uint64_t epoch,uint64_t revision){if(epoch!=epoch_ || revision!=revision_ || !epoch_)return false;acknowledged_=true;return true;}
bool PeerFence::canPose(uint64_t epoch,uint64_t revision)const{return acknowledged_ && epoch==epoch_ && revision==revision_;}
bool PeerFence::reserveNormalCall(uint64_t frame){
    if(!canReserveNormalCall(frame))return false;
    if(frame!=frame_){frame_=frame;normalCalls_=0;motionCalls_=0;}
    ++normalCalls_;return true;
}
uint8_t PeerFence::motionCallsFor(double frameSeconds){
    if(!std::isfinite(frameSeconds) || frameSeconds<=1./60)return MotionCallsPerFrame;
    const double calls=std::ceil(frameSeconds*60.-1e-6)*MotionCallsPerFrame;
    return uint8_t(std::min(calls,12.));
}
bool PeerFence::reserveMotionCall(uint64_t frame,uint8_t allowed){
    if(!acknowledged_ || !frame || frame<frame_)return false;
    if(frame!=frame_){frame_=frame;normalCalls_=0;motionCalls_=0;}
    if(motionCalls_>=std::min<uint8_t>(allowed,12))return false;
    ++motionCalls_;return true;
}
bool PeerFence::advance(size_t amount,size_t rosterCount){if(!acknowledged_ || !rosterCount || cursor_>=rosterCount || amount>rosterCount-cursor_)return false;cursor_=(cursor_+amount)%rosterCount;return true;}
} // namespace ei::coopv4
