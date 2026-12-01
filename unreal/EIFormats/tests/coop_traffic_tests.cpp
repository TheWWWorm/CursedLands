#include "../EIFormats_coop_snapshots.h"
#include "../EIFormats_coop_outbound.h"
#include "ei_test.h"

EI_TEST_CASE(coopCompleteTrafficBudget,"all recurring traffic shares a wall-time connection allocation with a reserved bulk lane") {
    for(int fps:{30,60,144})for(double speed:{0.,1.,2.,4.}) {
        ei::coop::TransientBudget transient;ei::coop::ReliableBudget reliable;
        size_t bytes[4]={};constexpr size_t packet=1088;
        for(int frame=0;frame<fps*10;++frame) {
            const double now=double(frame)/fps;const double simulation=now*speed;(void)simulation;
            while(transient.motionReady(now,packet,100000)){transient.motionSent(packet);bytes[0]+=packet;}
            while(transient.visualReady(now,packet,100000)){transient.visualSent(packet);bytes[1]+=packet;}
            for(int lane=0;lane<2;++lane)while(reliable.ready(lane!=0,now,packet,100000)) {
                reliable.sent(lane!=0,packet);bytes[lane+2]+=packet;
            }
            CHECK(bytes[0]+bytes[1]+bytes[2]+bytes[3]<=size_t(4800+now*100000+1));
        }
        CHECK(bytes[0]>397000 && bytes[0]<402000);
        CHECK(bytes[1]>197000 && bytes[1]<202000);
        CHECK(bytes[2]>317000 && bytes[2]<322000);
        CHECK(bytes[3]>77000 && bytes[3]<82000);
    }
}

EI_TEST_CASE(coopBulkIsolation,"an unacknowledged bulk transfer cannot block an interactive transaction") {
    ei::coop::OutboundQueue bulk,interactive;ei::coop::OutboundReceive receiver;
    ei::coop::DurableWindow bulkCredit,interactiveCredit;ei::coop::ReliableBudget budget;
    bulk.begin(1);interactive.begin(1);receiver.begin(1);bulkCredit.begin(1);interactiveCredit.begin(1);
    bulk.enqueue(8,0,std::vector<uint8_t>(32768,8),false);
    interactive.enqueue(1,1,std::vector<uint8_t>(3000,1),true);
    interactive.enqueue(2,0,{2},false);
    size_t bulkPackets=0,completed=0;double finished=-1;
    for(int frame=0;frame<600;++frame) {
        const double now=frame/60.;
        bulk.step([&](size_t n){return bulkCredit.ready() && budget.ready(true,now,n+128,100000);},
            [&](uint64_t,uint8_t,uint64_t,size_t,size_t,const uint8_t*,size_t n){bulkCredit.sent();budget.sent(true,n+128);++bulkPackets;return true;});
        interactive.step([&](size_t n){return interactiveCredit.ready() && budget.ready(false,now,n+128,100000);},
            [&](uint64_t epoch,uint8_t kind,uint64_t serial,size_t total,size_t offset,const uint8_t* data,size_t n){
                const auto packet=interactiveCredit.next();interactiveCredit.sent();budget.sent(false,n+128);
                uint8_t resultKind=0;std::vector<uint8_t> result;
                auto status=receiver.accept(epoch,kind,serial,total,offset,data,n,resultKind,result);
                interactiveCredit.acknowledge(epoch,packet);
                if(status==ei::coop::OutboundReceive::Result::Complete){++completed;CHECK(resultKind==completed);finished=now;}
                return true;
            });
    }
    CHECK(bulkPackets==16 && bulk.messages()==1);
    CHECK(completed==2 && finished<.2 && interactive.messages()==0);
}
