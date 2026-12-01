#include "../EIFormats_coop_snapshots.h"
#include "ei_test.h"
#include <limits>
#include <map>

EI_TEST_CASE(coopMotionByteBudget,"Coop motion bytes depend on elapsed wall time, not FPS or simulation speed") {
    for(int fps:{30,60,144})for(double speed:{0.,1.,2.,4.}) {
        ei::coop::MotionBudget budget;size_t bytes=0;
        for(int frame=0;frame<10*fps;++frame) {
            const double wall=double(frame)/fps;
            const double simulation=wall*speed;(void)simulation;
            // Saturated offered traffic, independent of how many calls fit a frame.
            while(budget.ready(wall,1200,100000)){budget.sent(1200);bytes+=1200;}
            CHECK(bytes<=size_t(1200+wall*60000+1));
        }
        CHECK(bytes>=597600);CHECK(bytes<=601200);
        // Ten seconds of backpressure retain at most one bounded burst: 125 ms of the 60 KB/s lane (7500 bytes).
        size_t resumed=0;
        while(budget.ready(20,1200,100000)){budget.sent(1200);resumed+=1200;}
        CHECK(resumed==7200);
        CHECK(!budget.ready(19,100,100000));
        CHECK(!budget.ready(20,4097,100000));
        CHECK(!budget.ready(std::numeric_limits<double>::quiet_NaN(),100,100000));
    }
}

EI_TEST_CASE(coopMotionCadence,"Coop idle and distant snapshots yield capacity without suppressing state changes") {
    for(int fps:{30,60,144}) {
        double idle=-1,far=-1,hero=-1;int idleCount=0,farCount=0,heroCount=0;
        for(int frame=0;frame<fps*10;++frame) {
            const double now=double(frame)/fps;
            if(ei::coop::motionDue(now,idle,false,true,false)){idle=now;++idleCount;}
            if(ei::coop::motionDue(now,far,false,false,true)){far=now;++farCount;}
            if(ei::coop::motionDue(now,hero,true,true,false)){hero=now;++heroCount;}
        }
        CHECK(idleCount==20);CHECK(farCount>=48 && farCount<=50);
        CHECK(heroCount>=240 && heroCount<=300);
    }
    CHECK(!ei::coop::motionDue(.1,0,false,true,false));
    CHECK(ei::coop::motionDue(.1,0,false,true,true));
    CHECK(!ei::coop::motionDue(.1,0,false,false,true));
    CHECK(ei::coop::motionDue(.2,0,false,false,true));
    CHECK(ei::coop::motionDue(2,0,false,false,false)); // lost stop packet recovery
    CHECK(!ei::coop::motionDue(-1,0,true,true,true));
}

EI_TEST_CASE(coopMotionPartialGroups,"Coop variable byte packets retain the unsent group tail under backpressure") {
    ei::coop::SnapshotPump pump;std::vector<uint64_t> sent;bool blocked=false;
    auto roster=[](std::vector<uint64_t>& ids){for(uint64_t id=1;id<=49;++id)ids.push_back(id);};
    auto send=[&](const uint64_t* ids,size_t count)->size_t {
        if(blocked)return 0;
        // Actual byte admission can fit five of the proposed eight rows.
        const size_t used=std::min(count,size_t(5));
        sent.insert(sent.end(),ids,ids+used);return used;
    };
    pump.drain(1,0,roster,[]{return true;},send,.1,8,1);
    CHECK(sent.size()==5);CHECK(pump.pending()==44);
    blocked=true;pump.drain(1,.01,roster,[]{return true;},send);
    CHECK(pump.pending()==44);
    blocked=false;
    for(int frame=2;frame<7;++frame)pump.drain(1,frame*.01,roster,[]{return true;},send);
    CHECK(sent.size()==49);CHECK(pump.pending()==0);
    for(size_t i=0;i<sent.size();++i)CHECK(sent[i]==i+1);
}

EI_TEST_CASE(coopLatestStateBackpressure,"Coop periodic state coalesces before capture under slow acceptance") {
    ei::coop::LatestStateWindow stream;
    CHECK(!stream.canPublish());CHECK(stream.begin(7));
    int captures=0,current=0,lastSent=-1;
    const auto publish=[&](bool transaction=false) {
        if (!stream.canPublish(transaction)) return uint64_t(0);
        ++captures;lastSent=current;return stream.published();
    };
    const auto first=publish();CHECK(first==1);
    for(current=1;current<=1000;++current)CHECK(publish()==0);
    CHECK(captures==1);CHECK(lastSent==0);CHECK(stream.waiting()==first);
    CHECK(!stream.acknowledge(6,first));CHECK(!stream.acknowledge(7,first+1));
    CHECK(stream.acknowledge(7,first));
    CHECK(publish()==2);CHECK(captures==2);CHECK(lastSent==1001);
    // No frozen intermediate document is queued or serialized.
    const auto transaction=publish(true);CHECK(transaction==3);
    CHECK(!stream.acknowledge(7,2));CHECK(!stream.canPublish());
    CHECK(stream.acknowledge(7,transaction));CHECK(stream.canPublish());
    CHECK(stream.begin(8));CHECK(!stream.begin(7));CHECK(publish()==1);
    CHECK(!stream.acknowledge(7,1));CHECK(stream.acknowledge(8,1));
    stream.reset();CHECK(stream.begin(1));CHECK(stream.canPublish());
}

EI_TEST_CASE(coopSnapshotFairness,"Coop snapshot 49 entity tail survives constrained unreliable send budget") {
    ei::coop::SnapshotPump pump;
    std::map<uint64_t,int> delivered;
    int budget=0, dropped=0, rosterCalls=0;
    auto roster=[&](std::vector<uint64_t>& ids){++rosterCalls; for(uint64_t id=1;id<=49;++id)ids.push_back(id);};
    auto ready=[&](){return budget>0;};
    // Unreal's unreliable RPC returns void, even when it drops on saturation.
    // Model that exact failure: calling unready consumes the chunk without delivery.
    auto send=[&](const uint64_t* ids,size_t count){
        if(budget<=0){++dropped;return true;}
        --budget; for(size_t i=0;i<count;++i)++delivered[ids[i]]; return true;
    };
    for(int frame=0;frame<7;++frame){budget=1;pump.step(1,frame*.01,roster,ready,send);}
    CHECK(dropped==0); CHECK(delivered.size()==49); CHECK(delivered[49]==1);
    CHECK(rosterCalls==1); CHECK(pump.pending()==0);
    for(const auto& row:delivered) CHECK(row.second==1);
}

EI_TEST_CASE(coopSnapshotCadence,"Coop snapshot drains two chunks per frame within 100ms target cycle") {
    ei::coop::SnapshotPump pump;
    size_t calls=0, rows=0; double pose=0; std::vector<double> sentPose;
    auto roster=[](std::vector<uint64_t>& ids){for(uint64_t id=1;id<=49;++id)ids.push_back(id);};
    auto send=[&](const uint64_t*,size_t count){++calls;rows+=count;sentPose.push_back(pose);return true;};
    auto ready=[](){return true;};
    for(int frame=0;frame<4;++frame){pose=frame;const size_t previous=calls;
        pump.step(2,frame/60.,roster,ready,send);CHECK(calls-previous<=2);}
    CHECK(calls==7); CHECK(rows==49); CHECK(pump.pending()==0);
    CHECK(sentPose.front()==0); CHECK(sentPose.back()==3); // current state at send, not cycle-start state
    pump.step(2,.09,roster,ready,send); CHECK(calls==7);
    pump.step(2,.1,roster,ready,send); CHECK(calls==9); CHECK(rows==65);
}

EI_TEST_CASE(coopSnapshotDeferral,"Coop snapshot deferral preserves cursor and roster membership until next cycle") {
    ei::coop::SnapshotPump pump; bool blocked=false, failSend=true;
    std::vector<uint64_t> actual, rosterIds{1,2,3};
    auto roster=[&](std::vector<uint64_t>& ids){ids=rosterIds;};
    auto ready=[&](){return !blocked;};
    auto send=[&](const uint64_t* ids,size_t count){if(failSend)return false;
        actual.insert(actual.end(),ids,ids+count);return true;};
    pump.step(1,0,roster,ready,send,.1,1,2); CHECK(pump.pending()==3); CHECK(actual.empty());
    failSend=false;pump.step(1,.01,roster,ready,send,.1,1,2);CHECK(actual==std::vector<uint64_t>({1,2}));
    blocked=true;rosterIds={2,4};pump.step(1,.2,roster,ready,send,.1,1,2);
    CHECK(pump.pending()==1); // roster churn never restarts and starves the pending tail
    blocked=false;pump.step(1,.21,roster,ready,send,.1,1,2);CHECK(actual.back()==3);
    pump.step(1,.22,roster,ready,send,.1,1,2);CHECK(actual==std::vector<uint64_t>({1,2,3,2,4}));
}

EI_TEST_CASE(coopSnapshotEpoch,"Coop snapshot new epoch discards pending IDs and rejects old world ticks") {
    ei::coop::SnapshotPump pump; uint64_t id=10;std::vector<uint64_t> actual;
    auto roster=[&](std::vector<uint64_t>& ids){ids={id,id+1,id+2};};
    auto send=[&](const uint64_t* ids,size_t count){actual.insert(actual.end(),ids,ids+count);return true;};
    auto ready=[](){return true;};
    pump.step(1,0,roster,ready,send,.1,1,1);CHECK(pump.pending()==2);
    id=20;pump.step(2,.01,roster,ready,send,.1,1,1);CHECK(actual==std::vector<uint64_t>({10,20}));
    CHECK(pump.step(1,.02,roster,ready,send)==0);CHECK(pump.pending()==2);
    CHECK(pump.step(0,.02,roster,ready,send)==0);
    CHECK(pump.step(2,std::numeric_limits<double>::quiet_NaN(),roster,ready,send)==0);
    pump.step(2,.03,roster,ready,send);CHECK(actual==std::vector<uint64_t>({10,20,21,22}));
    pump.reset();id=30;pump.step(1,0,roster,ready,send);CHECK(actual.back()==32);
}


EI_TEST_CASE(coopSnapshotProbeBudget,"Coop stale negative control retains backpressure within shared two-call frame budget") {
    ei::coop::SnapshotPump normal,probe;bool pending=true;int budget=0,dropped=0,probes=0;
    std::map<uint64_t,int> delivered;
    auto ready=[&](){return budget>0;};
    auto probeRoster=[](std::vector<uint64_t>& ids){ids.push_back(49);};
    auto normalRoster=[](std::vector<uint64_t>& ids){for(uint64_t id=1;id<=49;++id)ids.push_back(id);};
    auto sendProbe=[&](const uint64_t*,size_t count){if(budget<=0){++dropped;return true;}--budget;CHECK(count==1);++probes;return true;};
    auto sendNormal=[&](const uint64_t* ids,size_t count){if(budget<=0){++dropped;return true;}--budget;for(size_t i=0;i<count;++i)++delivered[ids[i]];return true;};
    for(int frame=0;frame<8;++frame){
        budget=frame<2?0:2;const int before=budget;size_t used=0;
        if(pending){used=probe.step(2,frame/60.,probeRoster,ready,sendProbe,.1,1,1);if(used)pending=false;}
        normal.step(2,frame/60.,normalRoster,ready,sendNormal,.1,8,2-used);
        CHECK(before-budget<=2);
        if(frame<2){CHECK(pending);CHECK(probes==0);CHECK(delivered.empty());}
    }
    CHECK(!pending);CHECK(probes==1);CHECK(dropped==0);CHECK(delivered.size()==49);CHECK(delivered[49]==1);
}

EI_TEST_CASE(coopVisualSnapshotRecovery,"Coop unreliable visual documents recover lost chunks without partial application") {
    using namespace ei::coop;
    VisualSnapshotSend sender;VisualSnapshotReceive receiver;
    struct Packet {uint64_t serial;size_t total,offset;std::vector<uint8_t> bytes;};
    std::vector<Packet> packets;std::vector<uint8_t> output;
    bool ready=false;int captures=0;int64_t revision=0;
    auto capture=[&]{++captures;return std::vector<uint8_t>(2100,uint8_t(revision));};
    auto send=[&](uint64_t serial,size_t total,size_t offset,const uint8_t* data,size_t count) {
        CHECK(count<=VisualSnapshotSend::Chunk);packets.push_back({serial,total,offset,{data,data+count}});return true;
    };
    for(revision=0;revision<10000;++revision)sender.step(0,revision,capture,[&](size_t){return ready;},send);
    CHECK(captures==0);CHECK(sender.pending()==0);
    ready=true;revision=7;
    for(int i=0;i<3;++i)CHECK(sender.step(.01*i,revision,capture,[&](size_t){return ready;},send));
    CHECK(captures==1);CHECK(packets.size()==3);CHECK(sender.pending()==0);
    auto apply=[&](const Packet& p){return receiver.accept(4,9,p.serial,p.total,p.offset,p.bytes.data(),p.bytes.size(),output);};
    CHECK(!apply(packets[2]));CHECK(!apply(packets[0]));CHECK(output.empty()); // middle lost
    CHECK(!sender.step(.49,revision,capture,[&](size_t){return ready;},send));
    for(int i=0;i<3;++i)CHECK(sender.step(.6+.01*i,revision,capture,[&](size_t){return ready;},send));
    CHECK(captures==2);CHECK(packets.size()==6);
    CHECK(!apply(packets[5]));CHECK(!apply(packets[3]));CHECK(apply(packets[4]));
    CHECK(output==std::vector<uint8_t>(2100,7));CHECK(receiver.pendingBytes()==0);
    CHECK(!apply(packets[1]));CHECK(!apply(packets[4])); // old and duplicate cannot roll back
    revision=8;
    CHECK(sender.step(.7,revision,[&]{++captures;return std::vector<uint8_t>{0};},[&](size_t){return ready;},send));
    CHECK(apply(packets.back()));CHECK(output==std::vector<uint8_t>{0}); // final empty-set document
    CHECK(!receiver.accept(3,9,99,1,0,packets.back().bytes.data(),1,output));
    CHECK(!receiver.accept(4,8,99,1,0,packets.back().bytes.data(),1,output));
    CHECK(!receiver.accept(4,9,99,VisualSnapshotSend::MaxDocument+1,0,packets.back().bytes.data(),1,output));
    CHECK(receiver.pendingBytes()==0);
}

EI_TEST_CASE(coopVisualSnapshotCoalescing,"Coop visual capture coalesces before transmission and shares bounded byte credit") {
    using namespace ei::coop;
    for(int fps:{30,60,144}) {
        MotionBudget budget;VisualSnapshotSend stream;size_t sent=0;int captureCount=0;
        for(int frame=0;frame<fps*3;++frame) {
            const double now=double(frame)/fps;
            auto ready=[&](size_t bytes){return budget.ready(now,bytes,10000);};
            for(int lane=0;lane<4;++lane)stream.step(now,frame,[&]{++captureCount;return std::vector<uint8_t>(2000,uint8_t(frame));},ready,
                [&](uint64_t,size_t,size_t,const uint8_t*,size_t count){budget.sent(count+MotionBudget::Header);sent+=count+MotionBudget::Header;return true;});
            CHECK(sent<=size_t(1200+now*6000+1));CHECK(stream.pending()<=2000);
        }
        CHECK(sent>14000);CHECK(captureCount<50);
    }
    VisualSnapshotSend stream;int captured=0;std::vector<uint8_t> last;
    auto denied=[](uint64_t,size_t,size_t,const uint8_t*,size_t){return false;};
    CHECK(!stream.step(0,1,[&]{++captured;return std::vector<uint8_t>{1};},[](size_t){return true;},denied));
    CHECK(stream.step(.1,2,[&]{++captured;return std::vector<uint8_t>{2};},[](size_t){return true;},
        [&](uint64_t,size_t,size_t,const uint8_t* p,size_t n){last.assign(p,p+n);return true;}));
    CHECK(captured==2);CHECK(last==std::vector<uint8_t>{2});CHECK(stream.pending()==0);
}

EI_TEST_CASE(coopMotionPacketsLookPastIdleRows,"Coop motion packets fill with due rows past units not yet due") {
    // Two of every three units are not due this pass. Offered eight IDs a send, each packet carried
    // three rows; offered the whole pass, each send fills eight rows and the frame's calls carry more.
    std::vector<uint64_t> all;for(uint64_t id=1;id<=96;++id)all.push_back(id);
    const auto roster=[&](std::vector<uint64_t>& ids){ids=all;};
    for(const size_t offered:{size_t(0),size_t(96)}) {
        ei::coop::SnapshotPump pump;size_t sentRows=0,packets=0;
        const auto send=[&](const uint64_t* ids,size_t count)->size_t {
            size_t used=0,rows=0;
            for(;used<count;++used){if(ids[used]%3==0 && ++rows==8){++used;break;}}
            if(rows){++packets;sentRows+=rows;}
            return used;
        };
        pump.drain(1,0,roster,[]{return true;},send,.1,8,4,offered);
        CHECK(packets==4);
        if(offered)CHECK(sentRows==32); else CHECK(sentRows<=12);
    }
}

EI_TEST_CASE(coopMotionCreditCoversASlowFrame,"Coop motion credit keeps the share a slow host frame earned") {
    // The motion lane at 200 KB/s per guest is 80 KB/s. A 120 ms host frame (a 120-unit fight at 2x) earns 9.6 KB;
    // the old 4 KB cap kept three packets of it and the rest waited as byte stalls.
    ei::coop::MotionBudget budget;
    const double rate=200000.*2/3;
    CHECK(budget.ready(0,1200,rate));budget.sent(1200);
    size_t sent=0;
    while(budget.ready(.12,1200,rate)){budget.sent(1200);sent+=1200;}
    CHECK(sent>=8400);
    // A long stall still earns no more than 125 ms of the lane.
    size_t later=0;
    while(budget.ready(2.12,1200,rate)){budget.sent(1200);later+=1200;}
    CHECK(later<=size_t(80000*.125));
}

EI_TEST_CASE(coopTransientLaneProgress,"Coop visual documents cannot be starved by motion on slow links") {
    for(int fps:{30,60,144})for(double rate:{10000.,100000.}) {
        ei::coop::TransientBudget budget;size_t motion=0,visual=0;
        for(int frame=0;frame<fps*10;++frame) {
            const double now=double(frame)/fps;
            while(budget.motionReady(now,418,rate)){budget.motionSent(418);motion+=418;}
            while(budget.visualReady(now,1088,rate)){budget.visualSent(1088);visual+=1088;}
            CHECK(motion+visual<=size_t(2400+now*rate*.6+1));
        }
        CHECK(motion>size_t(rate*3.9));CHECK(visual>size_t(rate*1.8));
    }
}
