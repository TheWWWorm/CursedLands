#include "../EIFormats_coop_outbound.h"
#include "ei_test.h"

EI_TEST_CASE(testDurableCongestion, "stalled durable delivery retains latest state around transaction barriers without growing obsolete history") {
    using Q=ei::coop::OutboundQueue;
    Q q;ei::coop::DurableWindow w;ei::coop::OutboundReceive receiver;
    q.begin(1);w.begin(1);receiver.begin(1);
    const std::vector<uint8_t> first(Q::Chunk*20,42);
    CHECK(q.enqueue(1,1,first,true)==Q::Result::Queued);
    std::vector<uint8_t> published;uint64_t packet=0;bool acknowledge=false;
    auto send=[&](uint64_t epoch,uint8_t kind,uint64_t serial,size_t total,size_t offset,const uint8_t* data,size_t count) {
        packet=w.next();CHECK(w.sent());
        uint8_t resultKind=0;std::vector<uint8_t> complete;
        auto result=receiver.accept(epoch,kind,serial,total,offset,data,count,resultKind,complete);
        CHECK(result==ei::coop::OutboundReceive::Result::Pending || result==ei::coop::OutboundReceive::Result::Complete);
        if(result==ei::coop::OutboundReceive::Result::Complete)published.push_back(complete.back());
        if(acknowledge)CHECK(w.acknowledge(epoch,packet));
        return true;
    };
    for(int i=0;i<100;++i)q.step([&](size_t){return w.ready();},send);
    CHECK(packet==16 && published.empty());
    for(int i=0;i<10000;++i) {
        auto result=q.enqueue(1,1,{uint8_t(i%256)},true);
        CHECK(result==Q::Result::Queued || result==Q::Result::Replaced);
        CHECK(q.messages()==2 && q.bytes()==first.size()+1);
        CHECK(!q.step([&](size_t){return w.ready();},send));
    }
    CHECK(q.enqueue(2,0,{77},false)==Q::Result::Queued);
    for(int i=0;i<10000;++i)q.enqueue(1,1,{99},true);
    CHECK(q.messages()==4 && q.bytes()==first.size()+3);
    CHECK(w.acknowledge(1,packet));acknowledge=true;
    while(q.step([&](size_t){return w.ready();},send)){}
    CHECK((published==std::vector<uint8_t>{42,uint8_t(9999%256),77,99}));
    CHECK(q.messages()==0 && q.bytes()==0);
}

EI_TEST_CASE(testDurableWindow, "durable transport bounds unacknowledged packets across stalled connections and world changes") {
    ei::coop::DurableWindow w;
    CHECK(!w.ready());CHECK(!w.begin(0));CHECK(w.begin(4));
    for(uint64_t i=1;i<=w.Capacity;++i){CHECK(w.ready());CHECK(w.next()==i);CHECK(w.sent());}
    CHECK(!w.ready());CHECK(!w.sent());CHECK(w.next()==0);
    CHECK(!w.acknowledge(3,8));CHECK(!w.acknowledge(4,17));
    CHECK(w.acknowledge(4,8));CHECK(!w.acknowledge(4,7));
    for(int i=0;i<8;++i)CHECK(w.sent());
    CHECK(!w.ready());CHECK(w.begin(4));CHECK(!w.ready());
    CHECK(w.begin(5));CHECK(w.next()==1);CHECK(!w.acknowledge(4,24));
    CHECK(!w.begin(3));CHECK(!w.begin(UINT64_MAX));
}

EI_TEST_CASE(testOutboundBarrier, "durable transport coalesces state without crossing transaction barriers") {
    using Q=ei::coop::OutboundQueue;Q q;
    CHECK(!q.begin(0));CHECK(!q.begin(UINT64_MAX));CHECK(q.begin(7));
    CHECK(q.enqueue(1,1,{1},true)==Q::Result::Queued);
    CHECK(q.enqueue(1,1,{2},true)==Q::Result::Replaced);
    CHECK(q.enqueue(2,0,{3},false)==Q::Result::Queued);
    CHECK(q.enqueue(1,1,{4},true)==Q::Result::Queued);
    CHECK(q.enqueue(1,1,{5},true)==Q::Result::Replaced);
    CHECK(q.messages()==3 && q.bytes()==3);
    std::vector<int> seen;uint64_t previous=0;
    while(q.step([](size_t){return true;},[&](uint64_t epoch,uint8_t,uint64_t serial,size_t,size_t,const uint8_t* data,size_t){
        CHECK(epoch==7 && serial==previous+1);previous=serial;seen.push_back(*data);return true;
    })){}
    CHECK((seen==std::vector<int>{2,3,5}));CHECK(q.bytes()==0 && q.messages()==0);
}

EI_TEST_CASE(testOutboundAdmission, "durable chunk admission preserves partial documents and refuses unbounded backlog") {
    using Q=ei::coop::OutboundQueue;Q q;q.begin(1);
    std::vector<uint8_t> first(Q::Chunk+1,7);
    CHECK(q.enqueue(1,1,first,true)==Q::Result::Queued);
    int calls=0;
    CHECK(!q.step([](size_t){return false;},[&](auto...){++calls;return true;}));
    CHECK(calls==0 && q.bytes()==first.size());
    CHECK(!q.step([](size_t){return true;},[&](auto...){++calls;return false;}));
    CHECK(q.step([](size_t){return true;},[](uint64_t,uint8_t,uint64_t serial,size_t total,size_t at,const uint8_t* data,size_t count){
        CHECK(serial==1 && total==Q::Chunk+1 && at==0 && count==Q::Chunk && *data==7);return true;
    }));
    CHECK(q.enqueue(1,1,{9},true)==Q::Result::Queued);
    CHECK(q.messages()==2); // Do not mutate an in-flight document's tail.
    CHECK(q.step([](size_t){return true;},[](uint64_t,uint8_t,uint64_t serial,size_t,size_t at,const uint8_t* data,size_t count){
        CHECK(serial==1 && at==Q::Chunk && count==1 && *data==7);return true;
    }));
    CHECK(q.bytes()==1);
    CHECK(!q.begin(0));CHECK(q.begin(2));CHECK(q.messages()==0 && q.bytes()==0);
    CHECK(q.enqueue(1,1,{},true)==Q::Result::Invalid);
    CHECK(q.enqueue(1,1,std::vector<uint8_t>(Q::MaxDocument+1),true)==Q::Result::Invalid);
    for(size_t i=0;i<Q::MaxMessages;++i)CHECK(q.enqueue(2,0,{1},false)==Q::Result::Queued);
    CHECK(q.enqueue(2,0,{1},false)==Q::Result::Full);
    CHECK(q.begin(3));
    CHECK(q.enqueue(1,1,std::vector<uint8_t>(Q::MaxDocument),true)==Q::Result::Queued);
    CHECK(q.enqueue(1,2,std::vector<uint8_t>(Q::MaxDocument),true)==Q::Result::Queued);
    CHECK(q.enqueue(2,0,{1},false)==Q::Result::Full);
    CHECK(q.enqueue(1,1,{1},true)==Q::Result::Replaced);
    CHECK(q.bytes()==Q::MaxDocument+1);
}

EI_TEST_CASE(testOutboundAtomicReceive, "durable receiver rejects gaps mixed documents and stale worlds without partial publication") {
    using R=ei::coop::OutboundReceive;using Q=ei::coop::OutboundQueue;
    R receive;uint8_t kind=99;std::vector<uint8_t> output{42},data(Q::Chunk+3,7);
    CHECK(receive.accept(1,2,1,data.size(),0,data.data(),Q::Chunk,kind,output)==R::Result::Refused);
    CHECK(receive.begin(1));
    CHECK(receive.accept(2,2,1,data.size(),0,data.data(),Q::Chunk,kind,output)==R::Result::Refused);
    CHECK(receive.accept(1,2,2,data.size(),0,data.data(),Q::Chunk,kind,output)==R::Result::Refused);
    CHECK(receive.accept(1,2,1,Q::MaxDocument+1,0,data.data(),Q::Chunk,kind,output)==R::Result::Refused);
    CHECK(receive.retained()==0 && output==std::vector<uint8_t>{42} && kind==99);
    CHECK(receive.accept(1,2,1,data.size(),0,data.data(),Q::Chunk,kind,output)==R::Result::Pending);
    CHECK(receive.retained()==Q::Chunk && output==std::vector<uint8_t>{42});
    CHECK(receive.accept(1,2,1,data.size(),0,data.data(),Q::Chunk,kind,output)==R::Result::Stale);
    CHECK(receive.accept(1,3,1,data.size(),Q::Chunk,data.data(),3,kind,output)==R::Result::Refused);
    CHECK(receive.accept(1,2,1,data.size()+1,Q::Chunk,data.data(),4,kind,output)==R::Result::Refused);
    CHECK(receive.accept(1,2,1,data.size(),Q::Chunk,data.data(),2,kind,output)==R::Result::Refused);
    CHECK(receive.accept(1,2,1,data.size(),Q::Chunk,data.data(),3,kind,output)==R::Result::Complete);
    CHECK(kind==2 && output==data && receive.retained()==0);
    CHECK(receive.accept(1,2,1,data.size(),0,data.data(),Q::Chunk,kind,output)==R::Result::Stale);
    CHECK(receive.begin(2));
    CHECK(receive.accept(1,2,2,1,0,data.data(),1,kind,output)==R::Result::Stale);
    CHECK(receive.accept(2,4,1,1,0,data.data(),1,kind,output)==R::Result::Complete);
    CHECK(kind==4 && output==std::vector<uint8_t>{7});
}

EI_TEST_CASE(testOutboundQueueReceiver, "durable queue and receiver preserve state before transaction after denied emission") {
    using Q=ei::coop::OutboundQueue;using R=ei::coop::OutboundReceive;
    Q q;R r;q.begin(4);r.begin(4);
    q.enqueue(1,0,std::vector<uint8_t>(Q::Chunk+20,1),true);
    q.enqueue(1,0,std::vector<uint8_t>(Q::Chunk+20,2),true);
    q.enqueue(2,0,{3},false);q.enqueue(1,0,{4},true);
    int frame=0;std::vector<int> completed;
    while(q.messages() && ++frame<100)q.step([&](size_t){return frame%3==0;},
        [&](uint64_t epoch,uint8_t kind,uint64_t serial,size_t total,size_t offset,const uint8_t* data,size_t count){
            std::vector<uint8_t> output;uint8_t outputKind=0;
            const auto result=r.accept(epoch,kind,serial,total,offset,data,count,outputKind,output);
            CHECK(result==R::Result::Pending || result==R::Result::Complete);
            if(result==R::Result::Complete)completed.push_back(output[0]);
            return true;
        });
    CHECK((completed==std::vector<int>{2,3,4}));CHECK(q.messages()==0 && q.bytes()==0);
}
