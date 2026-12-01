#include "../EIFormats_coop_v4.h"
#include "ei_test.h"

namespace {
using namespace ei::coopv4;
Frame wireBaseline(){
    Frame frame;frame.epoch=7;frame.revision=10;frame.localOwner=Owner{9};
    frame.owners={{Owner{0},false,"Host"},{Owner{9},true,"Гость üЖ"},{Owner{9000000000LL},true,"Reserved"}};
    frame.players={{Owner{0},Seat{0},0,"Host"},{Owner{9},Seat{1},1,"Гость üЖ"}};
    Body host;host.entity=48;host.metadata=3;host.durable=host.command=Owner{0};host.role=Role::Hero;host.flags=Alive|InRoster|HeroTagged;
    Body guest=host;guest.entity=49;guest.durable=guest.command=Owner{9};
    frame.upserts={host,guest};return frame;
}
Frame wireDelta(const State& state){
    Frame frame;frame.kind=Kind::Delta;frame.epoch=state.epoch();frame.baseRevision=state.revision();frame.revision=state.revision()+1;frame.localOwner=state.localOwner();frame.owners=state.owners();frame.players=state.players();return frame;
}
std::vector<uint8_t> wireFingerprint(const State& state){
    Frame frame;frame.epoch=state.epoch();frame.revision=state.revision();frame.localOwner=state.localOwner();frame.owners=state.owners();frame.players=state.players();
    for(const auto& row:state.bodies())frame.upserts.push_back(row.second);
    std::vector<uint8_t> result;CHECK(encode(frame,result)==Error::None);
    for(const auto id:state.retired())for(size_t i=0;i<8;++i)result.push_back(uint8_t(id>>(i*8)));
    return result;
}
void wireSet(std::vector<uint8_t>& bytes,size_t offset,uint64_t value,size_t count){for(size_t i=0;i<count;++i)bytes.at(offset+i)=uint8_t(value>>(i*8));}
}
EI_TEST_CASE(coopV4RoundTrip,"Coop v4 real codec preserves signed64 explicit owners Unicode and independent seats"){
    const auto original=wireBaseline();std::vector<uint8_t> bytes;CHECK(encode(original,bytes)==Error::None);
    CHECK(bytes[0]==4 && bytes[1]==1 && bytes[2]==0 && bytes[3]==0 && bytes[4]=='E' && bytes[5]=='I' && bytes[6]=='O' && bytes[7]=='4');
    Frame decoded;CHECK(decode(bytes,decoded)==Error::None);std::vector<uint8_t> again;CHECK(encode(decoded,again)==Error::None && again==bytes);
    CHECK(decoded.owners.at(2).owner.value==9000000000LL && decoded.players.at(1).owner.value==9 && decoded.players.at(1).seat.value==1 && decoded.players.at(1).colour==1);
    CHECK(decoded.players.at(1).label=="Гость üЖ" && decoded.upserts.at(1).orphan.value==-1);
    State state;CHECK(state.apply(decoded)==Apply::Accepted && state.localOwner().value==9 && state.bodies().at(49).command.value==9);
}
EI_TEST_CASE(coopV4Golden,"Coop v4 byte layout is explicit little endian without native padding"){
    Frame minimal;minimal.epoch=1;minimal.revision=2;minimal.localOwner=Owner{0};minimal.owners={{Owner{0},false,""}};minimal.players={{Owner{0},Seat{0},0,""}};
    std::vector<uint8_t> bytes;CHECK(encode(minimal,bytes)==Error::None);
    // 12-byte header, 40-byte fixed payload, 12-byte owner, 14-byte player.
    const std::vector<uint8_t> golden={4,1,0,0,69,73,79,52,66,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    CHECK(bytes==golden);Frame decoded;CHECK(decode(golden,decoded)==Error::None && decoded.revision==2);
}
EI_TEST_CASE(coopV4VersionGate,"Coop v4 rejects old v3 before decoding malformed or oversized payload"){
    Frame output=wireBaseline();const auto epoch=output.epoch;
    CHECK(decode({3},output)==Error::UnsupportedVersion && output.epoch==epoch);
    CHECK(decode({3,255,255,255},output)==Error::UnsupportedVersion);
    std::vector<uint8_t> huge(MaxFrame+1,255);huge[0]=3;CHECK(decode(huge,output)==Error::UnsupportedVersion);
    huge[0]=4;CHECK(decode(huge,output)==Error::TooLarge);
    CHECK(decode({},output)==Error::Truncated);
    CHECK(output.epoch==epoch && output.owners.size()==3);
}
EI_TEST_CASE(coopV4Malformed,"Coop v4 truncated counts lengths reserved bits and trailing bytes never publish partial frames"){
    std::vector<uint8_t> bytes;CHECK(encode(wireBaseline(),bytes)==Error::None);
    for(size_t size=1;size<bytes.size();++size){Frame output=wireBaseline();output.revision=888;const std::vector<uint8_t> cut(bytes.begin(),bytes.begin()+size);CHECK(decode(cut,output)!=Error::None && output.revision==888);}
    auto changed=bytes;changed[2]=1;Frame output;CHECK(decode(changed,output)==Error::ReservedBits);
    changed=bytes;changed[1]=9;CHECK(decode(changed,output)==Error::UnknownKind);
    changed=bytes;changed[4]=0;CHECK(decode(changed,output)==Error::BadHeader);
    changed=bytes;wireSet(changed,44,4097,2);CHECK(decode(changed,output)==Error::InvalidCount);
    changed=bytes;changed[47]=1;CHECK(decode(changed,output)==Error::ReservedBits);
    changed=bytes;changed[60]=2;CHECK(decode(changed,output)==Error::ReservedBits); // first owner's flags
    changed=bytes;changed.push_back(0);CHECK(decode(changed,output)==Error::TrailingBytes);
    wireSet(changed,8,changed.size()-12,4);CHECK(decode(changed,output)==Error::TrailingBytes);
    changed=bytes;wireSet(changed,62,257,2);CHECK(decode(changed,output)==Error::InvalidText);
    changed=bytes;changed[64]=255;CHECK(decode(changed,output)==Error::InvalidText);
    changed=bytes;wireSet(changed,8,UINT32_MAX,4);CHECK(decode(changed,output)==Error::Truncated);
}
EI_TEST_CASE(coopV4HostileBytes,"Coop v4 deterministic hostile byte corpus stays bounded and failure leaves prior output intact"){
    std::vector<uint8_t> bytes;CHECK(encode(wireBaseline(),bytes)==Error::None);uint32_t random=0x94c31a2f;
    for(size_t n=0;n<768;++n){
        auto changed=bytes;random=random*1664525u+1013904223u;const auto index=size_t(random)%changed.size();random=random*1664525u+1013904223u;changed[index]^=uint8_t(1u<<(random%8));
        Frame decoded=wireBaseline();decoded.revision=999;const auto error=decode(changed,decoded);
        if(error==Error::None){std::vector<uint8_t> canonical;CHECK(encode(decoded,canonical)==Error::None && canonical==changed);}
        else CHECK(decoded.revision==999 && decoded.owners.size()==3 && decoded.players.at(1).owner.value==9);
    }
}
EI_TEST_CASE(coopV4Overflow,"Coop v4 owner sentinel encoding rejects negative and overflowing identities without truncation"){
    std::vector<uint8_t> bytes;auto frame=wireBaseline();frame.owners[2].owner=Owner{INT64_MAX};CHECK(encode(frame,bytes)==Error::None);Frame decoded;CHECK(decode(bytes,decoded)==Error::None && decoded.owners.at(2).owner.value==INT64_MAX);
    frame.upserts[1].command=Owner{-2};std::vector<uint8_t> output{42};CHECK(encode(frame,output)==Error::InvalidValue && output==std::vector<uint8_t>{42});
    frame=wireBaseline();CHECK(encode(frame,bytes)==Error::None);wireSet(bytes,36,uint64_t(1)<<63,8);CHECK(decode(bytes,decoded)==Error::InvalidOwner);
    CHECK(!validText(std::string("\xc0\x80",2)) && !validText(std::string("\xed\xa0\x80",3)) && !validText(std::string("\xf4\x90\x80\x80",4)));
    CHECK(!validText(std::string("a\0b",3)) && !validText(std::string(257,'x')));
    frame=wireBaseline();frame.players[1].seat=Seat{256};CHECK(encode(frame,output)==Error::InvalidValue);
    frame=wireBaseline();frame.players[1].colour=6;CHECK(encode(frame,output)==Error::InvalidValue);
}
EI_TEST_CASE(coopV4Atomic,"Coop v4 late invalid reference cannot leak spawn remove player or ownership changes"){
    State state;CHECK(state.apply(wireBaseline())==Apply::Accepted);const auto before=wireFingerprint(state);
    auto delta=wireDelta(state);delta.removes={48};Body added=state.bodies().at(49);added.entity=80;delta.upserts.push_back(added);added.entity=81;added.command=Owner{123};delta.upserts.push_back(added);
    CHECK(state.apply(delta)==Apply::Invalid && wireFingerprint(state)==before);
    delta=wireDelta(state);delta.upserts={state.bodies().at(49)};delta.upserts[0].metadata++;delta.upserts.push_back(delta.upserts[0]);CHECK(state.apply(delta)==Apply::DuplicateEntity && wireFingerprint(state)==before);
    delta=wireDelta(state);delta.removes={48,999};CHECK(state.apply(delta)==Apply::UnknownRemoval && wireFingerprint(state)==before);
    delta=wireDelta(state);delta.owners.pop_back();CHECK(state.apply(delta)==Apply::Invalid && wireFingerprint(state)==before); // reserved history remains
    delta=wireDelta(state);delta.players[1].seat=Seat{0};CHECK(state.apply(delta)==Apply::Invalid && wireFingerprint(state)==before);
    delta=wireDelta(state);delta.players[1].colour=0;CHECK(state.apply(delta)==Apply::Invalid && wireFingerprint(state)==before);
    auto brokenWorld=wireBaseline();brokenWorld.epoch++;brokenWorld.upserts.back().command=Owner{123};
    CHECK(state.apply(brokenWorld)==Apply::Invalid && wireFingerprint(state)==before);
}
EI_TEST_CASE(coopV4WorldFence,"Coop v4 exact revision world fence rejects stale future gap and local owner replacement"){
    State empty;auto frame=wireBaseline();frame.kind=Kind::Delta;frame.baseRevision=9;CHECK(empty.apply(frame)==Apply::NotReady);
    State state;CHECK(state.apply(wireBaseline())==Apply::Accepted);const auto before=wireFingerprint(state);
    auto delta=wireDelta(state);delta.epoch--;CHECK(state.apply(delta)==Apply::WrongEpoch && wireFingerprint(state)==before);
    delta=wireDelta(state);delta.epoch++;CHECK(state.apply(delta)==Apply::WrongEpoch);
    delta=wireDelta(state);delta.revision++;CHECK(state.apply(delta)==Apply::StaleRevision);
    delta=wireDelta(state);delta.baseRevision--;CHECK(state.apply(delta)==Apply::StaleRevision);
    delta=wireDelta(state);delta.localOwner=Owner{0};CHECK(state.apply(delta)==Apply::WrongLocalOwner);
    CHECK(state.apply(wireBaseline())==Apply::WrongEpoch && wireFingerprint(state)==before);
    delta=wireDelta(state);CHECK(state.apply(delta)==Apply::Accepted);CHECK(state.apply(delta)==Apply::StaleRevision);
    frame=wireBaseline();frame.epoch=8;frame.revision=400;CHECK(state.apply(frame)==Apply::Accepted && state.revision()==400);
    delta=wireDelta(state);delta.revision=UINT64_MAX;CHECK(state.apply(delta)==Apply::StaleRevision);
    frame.epoch=9;frame.revision=UINT64_MAX;CHECK(state.apply(frame)==Apply::Accepted);delta=wireDelta(state);CHECK(state.apply(delta)==Apply::Invalid);
}
EI_TEST_CASE(coopV4SameEpochRoster,"Coop v4 same epoch spawn remove regrant versions and tombstones are atomic"){
    State state;CHECK(state.apply(wireBaseline())==Apply::Accepted);
    auto delta=wireDelta(state);Body spawn=state.bodies().at(49);spawn.entity=80;spawn.metadata=1;spawn.role=Role::Pet;spawn.ordinal=1;delta.upserts={spawn};
    CHECK(state.apply(delta)==Apply::Accepted && state.bodies().size()==3);
    delta=wireDelta(state);spawn.command=Owner{0};delta.upserts={spawn};const auto before=wireFingerprint(state);CHECK(state.apply(delta)==Apply::StaleMetadata && wireFingerprint(state)==before);
    delta.upserts[0].metadata++;CHECK(state.apply(delta)==Apply::Accepted && state.bodies().at(80).command.value==0);
    delta=wireDelta(state);delta.removes={80};CHECK(state.apply(delta)==Apply::Accepted && state.retired().count(80));
    delta=wireDelta(state);spawn.metadata=3;delta.upserts={spawn};CHECK(state.apply(delta)==Apply::RetiredEntity);
    delta=wireDelta(state);delta.removes={49};delta.upserts={state.bodies().at(49)};CHECK(state.apply(delta)==Apply::DuplicateEntity);
    auto newer=wireBaseline();newer.epoch=8;newer.upserts.push_back(spawn);CHECK(state.apply(newer)==Apply::Accepted && state.retired().empty() && state.bodies().count(80));
}
EI_TEST_CASE(coopV4Lending,"Coop v4 disconnect lending dead-body reclaim preserve durable owner9 and known history"){
    auto baseline=wireBaseline();baseline.localOwner=Owner{0};State state;CHECK(state.apply(baseline)==Apply::Accepted);
    auto delta=wireDelta(state);delta.players.pop_back();Body hero=state.bodies().at(49);hero.command=Owner{-1};hero.orphan=Owner{9};hero.metadata++;hero.flags&=~Alive;delta.upserts={hero};
    Body merc=hero;merc.entity=80;merc.role=Role::Mercenary;merc.metadata=1;merc.command=Owner{0};merc.orphan=Owner{-1};merc.lent=Owner{9};merc.flags|=Alive;delta.upserts.push_back(merc);
    CHECK(state.apply(delta)==Apply::Accepted && state.bodies().at(80).durable.value==9 && state.bodies().at(80).command.value==0);
    delta=wireDelta(state);delta.players.push_back({Owner{9},Seat{1},1,"Guest"});CHECK(state.apply(delta)==Apply::Invalid); // all grants must change atomically
    hero.metadata++;hero.command=Owner{9};hero.orphan=Owner{-1};merc.metadata++;merc.command=Owner{9};merc.lent=Owner{-1};delta.upserts={hero,merc};
    CHECK(state.apply(delta)==Apply::Accepted && state.bodies().at(80).command.value==9 && state.bodies().at(80).durable.value==9 && !(state.bodies().at(49).flags&Alive));
    CHECK(state.bodies().size()==3 && state.owners().size()==3);
}
EI_TEST_CASE(coopV4ReferenceValidation,"Coop v4 sixth seat reserved owner history and role flags never infer authority"){
    auto baseline=wireBaseline();for(int i=2;i<6;++i){baseline.owners.push_back({Owner{int64_t(20+i)},false,"Guest"});baseline.players.push_back({Owner{int64_t(20+i)},Seat{i},uint8_t(i),"Guest"});}
    std::vector<uint8_t> bytes;CHECK(encode(baseline,bytes)==Error::None);State state;CHECK(state.apply(baseline)==Apply::Accepted && state.players().size()==6);
    baseline.owners.push_back({Owner{99},false,"Seventh"});baseline.players.push_back({Owner{99},Seat{5},5,"Seventh"});CHECK(encode(baseline,bytes)==Error::InvalidCount);
    baseline=wireBaseline();baseline.upserts[1].durable=Owner{-1};CHECK(encode(baseline,bytes)==Error::None);State bad;CHECK(bad.apply(baseline)==Apply::Invalid);
    baseline=wireBaseline();baseline.owners.push_back(baseline.owners[0]);CHECK(bad.apply(baseline)==Apply::Invalid);
    baseline=wireBaseline();baseline.upserts[1].flags=128;CHECK(encode(baseline,bytes)==Error::InvalidValue);
}
EI_TEST_CASE(coopV4PeerFence,"Coop v4 authenticated per-peer roster ack cursor and two-call budget stay independent"){
    PeerFence first(ei::cooprost::Connection{42}),second(ei::cooprost::Connection{77});
    CHECK(first.connection().value==42 && second.connection().value==77);
    CHECK(first.target(7,10) && second.target(7,10));CHECK(!first.canPose(7,10) && !first.reserveNormalCall(1));
    CHECK(!first.acknowledge(6,10) && !first.acknowledge(7,9));CHECK(first.acknowledge(7,10));
    CHECK(first.canPose(7,10) && !second.canPose(7,10));CHECK(first.advance(8,49) && first.cursor()==8 && second.cursor()==0);
    CHECK(first.canReserveNormalCall(1));CHECK(first.canReserveNormalCall(1)); // inspection does not spend admission
    CHECK(first.reserveNormalCall(1));CHECK(first.canReserveNormalCall(1));
    CHECK(first.reserveNormalCall(1));CHECK(!first.canReserveNormalCall(1));CHECK(!first.reserveNormalCall(1));
    CHECK(!first.canReserveNormalCall(0));CHECK(first.canReserveNormalCall(2));CHECK(first.reserveNormalCall(2));
    CHECK(first.target(7,11) && first.cursor()==0 && !first.canPose(7,10) && !first.canPose(7,11));CHECK(!first.acknowledge(7,10));
    CHECK(first.acknowledge(7,11));CHECK(first.reserveNormalCall(2) && !first.reserveNormalCall(2)); // roster change cannot reset per-frame budget
    // Pose packets: their own four a frame, not taken from the normal calls, none before acknowledgement or
    // for an earlier frame.
    for(int i=0;i<4;++i)CHECK(first.reserveMotionCall(3));
    CHECK(!first.reserveMotionCall(3));CHECK(first.reserveNormalCall(3) && first.reserveNormalCall(3) && !first.reserveNormalCall(3));
    CHECK(!first.reserveMotionCall(2));CHECK(first.reserveMotionCall(4));
    // A slow host frame earns more pose calls (four per 1/60 s, at most twelve): 30 fps gives eight.
    CHECK(ei::coopv4::PeerFence::motionCallsFor(1./120)==4 && ei::coopv4::PeerFence::motionCallsFor(1./60)==4);
    CHECK(ei::coopv4::PeerFence::motionCallsFor(1./30)==8 && ei::coopv4::PeerFence::motionCallsFor(.05)==12);
    CHECK(ei::coopv4::PeerFence::motionCallsFor(.5)==12 && ei::coopv4::PeerFence::motionCallsFor(-1)==4);
    {
        const uint8_t slow=ei::coopv4::PeerFence::motionCallsFor(1./30);
        for(int i=0;i<8;++i)CHECK(first.reserveMotionCall(5,slow));
        CHECK(!first.reserveMotionCall(5,slow));
        CHECK(first.reserveMotionCall(6,200));for(int i=1;i<12;++i)CHECK(first.reserveMotionCall(6,200));
        CHECK(!first.reserveMotionCall(6,200));  // never past twelve
    }
    CHECK(second.acknowledge(7,10) && second.advance(49,49) && second.cursor()==0 && second.reserveNormalCall(1));
    CHECK(!first.target(7,11) && !first.target(6,20));CHECK(first.target(8,1) && !first.acknowledge(7,11));
    CHECK(first.acknowledge(8,1) && !first.advance(SIZE_MAX,49) && !first.reserveNormalCall(1));
}
