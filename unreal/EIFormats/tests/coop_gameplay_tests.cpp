#include "../EIFormats_coop_gameplay.h"
#include "../EIFormats_coop.h"
#include "ei_test.h"
namespace {
ei::coopgame::Header gameHeader(uint64_t baseline=1) {return {2,baseline,7,100,49,1,9000000000LL,49,"gz1g","zone1","zone1"};}
ei::coopgame::Row gameRow(uint64_t id) {
    ei::coopgame::Row row;auto& m=row.metadata;auto& p=row.motion;
    m.entity=p.entity=id;m.epoch=p.epoch=2;m.version=p.metadata=1;p.serial=100;
    m.owner=id==1?0:id==49?9000000000LL:-1;m.party=id==1 || id==49;m.maxHealth=40;m.maxStamina=50;m.enabledActions=15;
    m.name={ei::unitview::NameKind::Literal,"Guest üЖ"};m.spells={{"healing",true}};m.appearance.prototype="Human Mercenary Shaivar";m.appearance.ownArmors=true;
    p.health=30;p.stamina=25;p.alive=p.visible=true;p.feet={double(id),12,13};return row;
}
}
EI_TEST_CASE(coopGameplayAtomic49,"Session gameplay waits for every real baseline row before committing full B0 values") {
    ei::coopgame::Baseline world;CHECK(world.begin(gameHeader()));
    for(uint64_t i=1;i<49;++i)CHECK(world.append(gameRow(i)));
    CHECK(!world.seal());CHECK(!world.commit());CHECK(!world.ready());CHECK(world.views().empty());
    CHECK(world.append(gameRow(49)));CHECK(!world.append(gameRow(49)));CHECK(world.seal());CHECK(world.commit());CHECK(world.ready());CHECK(world.views().size()==49);
    if(!world.ready() || world.views().size()!=49)return;
    const auto view=world.views().at(49).read();CHECK(view && view->identity.owner==9000000000LL && view->maxHealth==40 && view->maxStamina==50 && view->spells.size()==1 && view->name.value=="Guest üЖ" && view->appearance.ownArmors);
    CHECK(!world.begin(gameHeader()));CHECK(!world.commit());CHECK(world.views().at(49).motionSerial()==100);
}
EI_TEST_CASE(coopGameplayInvalidTail,"Session malformed duplicate foreign-owner and old-world baseline tails cannot publish partial worlds") {
    auto header=gameHeader();ei::coopgame::Baseline world;CHECK(world.begin(header));
    auto bad=gameRow(49);bad.metadata.epoch=1;CHECK(!world.append(bad));
    bad=gameRow(49);bad.motion.metadata=2;CHECK(!world.append(bad));
    bad=gameRow(49);bad.metadata.maxHealth=-1;CHECK(!world.append(bad));
    bad=gameRow(49);bad.metadata.version=uint64_t(INT64_MAX)+1;CHECK(!world.append(bad));
    for(uint64_t i=1;i<=49;++i){auto row=gameRow(i);if(i==49)row.metadata.owner=9;CHECK(world.append(row));}
    CHECK(!world.seal());CHECK(!world.commit());CHECK(!world.ready());world.abort();CHECK(world.views().empty());
    header.local=-1;CHECK(!world.begin(header));header=gameHeader();header.count=ei::coopgame::MaxRows+1;CHECK(!world.begin(header));
}
EI_TEST_CASE(coopGameplayHeldZoneWithoutHost,"An LMP zone held for a guest party alone has no host hero; a named host must still be in it") {
    // AUD-039769e: the guest's party went into the quest alone, the host stays in the base.
    auto header=gameHeader();header.host=0;ei::coopgame::Baseline world;CHECK(world.begin(header));
    for(uint64_t i=1;i<=49;++i){auto row=gameRow(i);if(i==1){row.metadata.owner=-1;row.metadata.party=false;}CHECK(world.append(row));}
    CHECK(world.seal());CHECK(world.commit());CHECK(world.ready());
    ei::coopgame::Permit permit;CHECK(permit.target(header));
    // A header that names a host still needs its party row owned by the host.
    header=gameHeader();ei::coopgame::Baseline named;CHECK(named.begin(header));
    for(uint64_t i=1;i<=49;++i){auto row=gameRow(i);if(i==1){row.metadata.owner=-1;row.metadata.party=false;}CHECK(named.append(row));}
    CHECK(!named.seal());
}
EI_TEST_CASE(coopGameplayLargeZone,"A populous LMP quest zone (more than 256 figures) stages, seals and commits whole") {
    auto header=gameHeader();header.count=300;ei::coopgame::Baseline world;CHECK(world.begin(header));
    for(uint64_t i=1;i<=300;++i)CHECK(world.append(gameRow(i)));
    CHECK(world.seal());CHECK(world.commit());CHECK(world.ready());CHECK(world.views().size()==300);
}
EI_TEST_CASE(coopGameplayAckExact,"Session roster notice and stale baseline ACK cannot grant gameplay or cross rebaseline") {
    ei::coopgame::Permit permit;auto header=gameHeader();CHECK(permit.target(header));CHECK(!permit.ready(2,1,7));
    CHECK(!permit.acknowledge(2,1,7,0));CHECK(!permit.acknowledge(2,2,7,100));CHECK(!permit.acknowledge(2,1,6,100));CHECK(!permit.acknowledge(1,1,7,100));
    CHECK(permit.acknowledge(2,1,7,100));CHECK(permit.ready(2,1,7));permit.revoke();CHECK(!permit.ready(2,1,7));
    header.baseline=2;CHECK(permit.target(header));CHECK(!permit.acknowledge(2,1,7,100));CHECK(permit.acknowledge(2,2,7,100));CHECK(permit.ready(2,2,7));
}
EI_TEST_CASE(coopGameplayInputRebaseline,"Session pending baseline consumes input sequence but never mutates authority") {
    using namespace ei::coop;Manifest manifest{4,"campaign","content","gameplay"};Authority core(manifest);
    CHECK(core.admit(42,9000000000LL,manifest));CHECK(core.begin_world(2,"gz1g",{0,0,100,100}));core.grant(49,9000000000LL);core.allow_world_commands();
    int calls=0;auto can=[](Player,const Command&){return true;};auto apply=[&](Player,const Command&){++calls;};Envelope input{1,2,"gz1g",{Action::Stop,49}};
    auto receipt=core.receive(42,input,can,apply);CHECK(receipt.acknowledged==1 && receipt.applied==0 && calls==0);
    CHECK(core.baseline_ready(42,2));input.sequence=2;CHECK(core.receive(42,input,can,apply).applied==1);CHECK(calls==1);
    CHECK(core.baseline_wait(42));input.sequence=3;CHECK(core.receive(42,input,can,apply).applied==0);CHECK(calls==1);
    CHECK(core.baseline_ready(42,2));CHECK(core.receive(42,input,can,apply).applied==0);input.sequence=4;CHECK(core.receive(42,input,can,apply).applied==1);CHECK(calls==2);
}

EI_TEST_CASE(coopGameplayConfirmationBudget,"Full normal frame defers ACK confirmation; duplicate ACK cannot flood or grant early input") {
    using namespace ei::coop;Manifest manifest{4,"campaign","content","gameplay"};Authority core(manifest);
    CHECK(core.admit(42,9000000000LL,manifest));CHECK(core.begin_world(2,"gz1g",{0,0,100,100}));core.grant(49,9000000000LL);core.allow_world_commands();
    ei::coopgame::Activation activation;int calls=2,sends=0,mutations=0;uint64_t sequence=0;
    auto reserve=[&]{if(calls>=2)return false;++calls;return true;};auto send=[&]{++sends;};
    auto input=[&]{return core.receive(42,{++sequence,2,"gz1g",{Action::Stop,49}},[](Player,const Command&){return true;},[&](Player,const Command&){++mutations;});};
    CHECK(activation.acknowledge());CHECK(!activation.acknowledge());CHECK(!activation.flush(reserve,send));
    CHECK(calls==2 && sends==0 && activation.pending() && !activation.active());CHECK(input().applied==0 && mutations==0);
    calls=0;CHECK(activation.flush(reserve,send));CHECK(core.baseline_ready(42,2));CHECK(calls==1 && sends==1 && activation.active());CHECK(input().applied==1 && mutations==1);
    for(int i=0;i<10;++i){CHECK(!activation.acknowledge());CHECK(!activation.flush(reserve,send));}
    CHECK(calls==1 && sends==1);CHECK(reserve());CHECK(!reserve());CHECK(calls==2);
    activation.reset();CHECK(!activation.active());CHECK(core.baseline_wait(42));CHECK(activation.acknowledge());CHECK(!activation.flush(reserve,send));CHECK(input().applied==0 && mutations==1);
}

EI_TEST_CASE(coopGameplayArrivalBarrier,"CL-691: fast guest waits for the other baseline before activation") {
    struct Seat { bool Admitted=true, Closing=false; ei::coopgame::Permit permit; };
    Seat fast,slow,joining;
    joining.Admitted=false;
    Seat* peers[]={&fast,&slow,&joining};
    auto ready=[&](bool held){return ei::coopgame::arrivalReady(held,peers,
        [](const Seat& seat){return seat.permit.ready(2,1,7);});};
    CHECK(fast.permit.target(gameHeader()) && slow.permit.target(gameHeader()));
    CHECK(fast.permit.acknowledge(2,1,7,100));
    ei::coopgame::Activation active;
    CHECK(active.acknowledge());
    int sent=0;
    auto pump=[&]{return ready(true) && active.flush([]{return true;},[&]{++sent;});};
    CHECK(!pump() && sent==0 && active.pending());
    CHECK(ready(false));  // timeout
    slow.Closing=true;
    CHECK(ready(true));   // disconnect
    slow.Closing=false;
    CHECK(!slow.permit.acknowledge(2,1,6,100) && !pump());
    CHECK(slow.permit.acknowledge(2,1,7,100) && pump());
    CHECK(!pump() && sent==1 && active.active());
}

EI_TEST_CASE(coopGameplayReceiptBound,"Deferred receipt coalesces exact reasons and applied counts or refuses atomically at bounds") {
    ei::coopgame::Receipt receipt;const uint8_t first[]={1,4,1},next[]={2,8};
    CHECK(receipt.append(2,3,first,3));CHECK(receipt.append(5,2,next,2));CHECK(receipt.append(3,0,nullptr,0));
    CHECK(receipt.acknowledged==5 && receipt.applied==5 && receipt.rejected==std::vector<uint8_t>({1,4,1,2,8}));
    std::vector<uint8_t> fill(251,7);CHECK(receipt.append(6,0,fill.data(),fill.size()));CHECK(receipt.rejected.size()==256);
    CHECK(!receipt.append(7,1,first,1));CHECK(receipt.acknowledged==6 && receipt.applied==5 && receipt.rejected.size()==256);
    CHECK(!receipt.append(uint64_t(INT64_MAX)+1,0,nullptr,0));CHECK(!receipt.append(8,1,nullptr,1));
    ei::coopgame::Receipt overflow;CHECK(overflow.append(1,INT32_MAX,nullptr,0));CHECK(!overflow.append(2,1,nullptr,0));CHECK(overflow.acknowledged==1 && overflow.applied==INT32_MAX);
}

EI_TEST_CASE(coopGameplayRevokeEscort,"Releasing an escort rejects subsequent orders without revoking the guest hero") {
    using namespace ei::coop;
    Manifest manifest{4,"campaign","content","gameplay"};
    Authority core(manifest);
    CHECK(core.admit(42,9,manifest));
    CHECK(core.begin_world(2,"gz1g",{0,0,100,100}));
    core.grant(49,9);
    core.grant(50,9);
    core.allow_world_commands();
    CHECK(core.baseline_ready(42,2));
    int mutations=0;
    auto can=[](Player,const Command&){return true;};
    auto execute=[&](Player,const Command&){++mutations;};
    CHECK(core.receive(42,{1,2,"gz1g",{Action::Stop,49}},can,execute).applied==1);
    core.revoke(49);
    Player owner=0;
    CHECK(!core.owner(49,owner));
    CHECK(core.receive(42,{2,2,"gz1g",{Action::Move,49,25,25,true}},can,execute).applied==0);
    CHECK(core.receive(42,{3,2,"gz1g",{Action::Stop,50}},can,execute).applied==1);
    CHECK(mutations==2);
}

EI_TEST_CASE(coopGameplayReceiptRevokesAuthority,"Overflow immediately revokes actual authority before the next queued valid Move") {
    using namespace ei::coop;Manifest manifest{4,"campaign","content","gameplay"};Authority core(manifest);
    CHECK(core.admit(42,9,manifest));CHECK(core.begin_world(2,"gz1g",{0,0,100,100}));core.grant(49,9);core.allow_world_commands();CHECK(core.baseline_ready(42,2));
    int mutations=0;auto can=[](Player,const Command&){return true;};auto execute=[&](Player,const Command&){++mutations;};
    CHECK(core.receive(42,{1,2,"gz1g",{Action::Stop,49}},can,execute).applied==1);CHECK(mutations==1);
    ei::coopgame::Receipt receipt;std::vector<uint8_t> full(256,1);CHECK(receipt.append(1,1,full.data(),full.size()));bool closing=false;const uint8_t reason=2;
    CHECK(!receipt.appendOrClose(2,0,&reason,1,[&]{closing=true;core.disconnect(42);}));CHECK(closing);
    const auto queuedMove=core.receive(42,{2,2,"gz1g",{Action::Move,49,25,25,true}},can,execute);CHECK(queuedMove.applied==0 && mutations==1);
    CHECK(receipt.acknowledged==1 && receipt.applied==1 && receipt.rejected.size()==256);
}

EI_TEST_CASE(coopGameplayFreshBodyGeneration,"Live body-presence change requires a fresh metadata generation before hot motion") {
    auto old=gameRow(49);old.metadata.hasBody=old.motion.hasBody=true;
    ei::coopview::Stream stream;CHECK(stream.prepare(2));CHECK(stream.baseline(old.metadata,old.motion));
    auto next=old.motion;next.serial=101;next.hasBody=false;
    CHECK(stream.motion(next)==ei::coopview::Decision::Invalid); // Actual old producer labels changed shape with old generation.
    auto fresh=old.metadata;fresh.hasBody=false;
    if(ei::coopgame::needsBodyMetadata(old.metadata.hasBody,next.hasBody))++fresh.version;
    next.metadata=fresh.version;
    CHECK(stream.motion(next)==ei::coopview::Decision::QueuedFutureMetadata);CHECK(stream.pending()==1);
    CHECK(stream.metadata(fresh)==ei::coopview::Decision::Accepted);CHECK(stream.read()&&!stream.read()->hasBody&&stream.motionSerial()==101);
    CHECK(!ei::coopgame::needsBodyMetadata(false,false));CHECK(ei::coopgame::needsBodyMetadata(false,true));
    auto restored=fresh;restored.hasBody=true;if(ei::coopgame::needsBodyMetadata(fresh.hasBody,restored.hasBody))++restored.version;
    next.serial=102;next.hasBody=true;next.metadata=restored.version;
    CHECK(stream.motion(next)==ei::coopview::Decision::QueuedFutureMetadata);CHECK(stream.metadata(restored)==ei::coopview::Decision::Accepted);CHECK(stream.read()->hasBody);
}

EI_TEST_CASE(coopGameplayChurn, "Session loot and spawn churn keeps the baseline and command lease live") {
    ei::coopgame::Baseline world; CHECK(world.begin(gameHeader()));
    for(uint64_t i=1;i<=49;++i)CHECK(world.append(gameRow(i)));
    CHECK(world.seal());CHECK(world.commit());
    ei::coopgame::Permit permit;CHECK(permit.target(gameHeader()));CHECK(permit.acknowledge(2,1,7,100));
    // The previous transport restarted B0 on this same event and revoked input.
    auto oldWorld=world;auto oldPermit=permit;
    CHECK(oldWorld.begin(gameHeader(2)));oldPermit.revoke();
    CHECK(!oldWorld.ready());CHECK(!oldPermit.ready(2,1,7));
    uint64_t previous=2;
    // At 2x, hundreds of ordinary mutations must not repeatedly enter loading.
    for(uint64_t id=50;id<1050;++id) {
        auto row=gameRow(id);row.motion.serial=id+100;
        CHECK(world.delta(2,1,{row},{previous}));previous=id;
        CHECK(world.ready());CHECK(world.header().baseline==1);CHECK(world.views().size()==49);
        CHECK(world.views().at(49).read()->identity.owner==9000000000LL);
        CHECK(permit.ready(2,1,7));
    }
    CHECK(!world.delta(1,1,{}, {previous}));CHECK(!world.delta(2,2,{}, {previous}));
    CHECK(!world.delta(2,1,{}, {49}));CHECK(!world.delta(2,1,{}, {1}));
    CHECK(!world.delta(2,1,{}, {previous,previous}));
    auto bad=gameRow(2000);bad.motion.metadata=2;
    CHECK(!world.delta(2,1,{bad},{previous}));
    CHECK(world.views().count(previous)==1);CHECK(world.ready());
}
EI_TEST_CASE(coopGameplayFairDelivery, "Session sustained effects cannot starve entity updates or world motion") {
    ei::coopgame::DeliveryRotation rotation;
    int last[10]={},maxGap[10]={},count[10]={};
    // One call remains after the hero packet, at a slow 20 fps host.
    for(int frame=1;frame<=400;++frame) {
        int capacity=frame%13==0?0:1; // congestion, no unbounded catch-up burst
        const int first=rotation.next;
        for(int offset=0;offset<10;++offset) {
            const int lane=rotation.lane(first,offset);
            if(!capacity)continue;
            --capacity;rotation.sent(lane);
            maxGap[lane]=std::max(maxGap[lane],frame-last[lane]);last[lane]=frame;++count[lane];
        }
    }
    for(int lane=0;lane<10;++lane){CHECK(count[lane]>30);CHECK(maxGap[lane]<=12);}
    // Fixed priority, with the same permanently dirty streams and capacity,
    // never reaches membership or the sweep: this is the old failure.
    int oldCount[10]={};
    for(int frame=1;frame<=400;++frame) {
        int capacity=frame%13==0?0:1;
        for(int lane=0;lane<10 && capacity;++lane){--capacity;++oldCount[lane];}
    }
    CHECK(oldCount[8]==0);CHECK(oldCount[9]==0);
}
