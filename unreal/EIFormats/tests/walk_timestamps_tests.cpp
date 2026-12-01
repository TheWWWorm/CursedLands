#include "../EIFormats_walk_timestamps.h"
#include "../EIScript.h"
#include "ei_test.h"
#include <functional>
struct WalkTimestampHost:ei::script::Host {
    ei::script::Value call(const std::string&,const std::vector<ei::script::Value>&,bool& known) override {known=false;return {};}
    bool valid(int64_t) const override {return false;}
};

EI_TEST_CASE(testWalkTimestampKeys,"walk timestamp observer accepts only exact coordinate samples") {
    for(int n=0;n<19;++n) for(char axis:std::string("xy")) {
        const auto sample=ei::walk_timestamps::sampleKey("t.walk."+std::string(1,axis)+std::to_string(n));
        CHECK(sample.index==n && sample.axis==axis);
    }
}
EI_TEST_CASE(testWalkTimestampUnrelatedKeys,"walk timestamp observer rejects aliases and campaign variables") {
    for(const char* key:{"q.walk.y0","t.walk.started","t.walk.x19","t.walk.y-1","t.walk.y00","t.walk.y1x","t.walk.y","t.walk.yy0","t.walk.x999"})
        CHECK(ei::walk_timestamps::sampleKey(key).index==-1);
}
EI_TEST_CASE(testWalkTimestampActualVmCallback,"walk samples observe actual assigned VM values without stealing production notification") {
    struct ObserverHost:WalkTimestampHost {
        ei::script::VM* vm=nullptr;
        std::vector<std::pair<std::string,float>> observed;
        int productionCalls=0;
        void varChanged(const std::string& key) override {
            (void)key;
            ++productionCalls;
        }
    } host;
    auto program=ei::script::Program::parse("WorldScript\n(\nGSSetVar(0,\"t.walk.x0\",52.5)\nGSSetVar(0,\"t.walk.x0\",52.5)\nGSSetVar(0,\"t.walk.y0\",138)\nGSSetVar(0,\"q.other\",1)\n)\n");
    ei::script::VM vm(program,&host);host.vm=&vm;
    host.variableAssigned=[&](const std::string& key,float value){CHECK(host.vm->campaign().at(key)==value);if(ei::walk_timestamps::sampleKey(key).index>=0)host.observed.emplace_back(key,value);};
    vm.start();vm.tick(0.055f);
    CHECK(host.productionCalls==3 && host.observed.size()==3);
    if(host.observed.size()!=3) return;
    CHECK(host.observed[0].first=="t.walk.x0" && host.observed[0].second==52.5f);
    CHECK(host.observed[1].first=="t.walk.x0" && host.observed[1].second==52.5f);
    CHECK(host.observed[2].first=="t.walk.y0" && host.observed[2].second==138.0f);
    host.variableAssigned={};
    ei::script::VM next(ei::script::Program::parse("WorldScript\n(\nGSSetVar(0,\"t.walk.x0\",1)\n)\n"),&host);host.vm=&next;next.start();next.tick(0.055f);
    CHECK(host.productionCalls==4 && host.observed.size()==3);
}
EI_TEST_CASE(testWalkTimestampObserverRemoval,"walk assignment observer can unsubscribe safely during notification") {
    WalkTimestampHost host;int calls=0;
    host.variableAssigned=[&](const std::string&,float){++calls;host.variableAssigned={};};
    ei::script::VM vm(ei::script::Program::parse("WorldScript\n(\nGSSetVar(0,\"a\",1)\nGSSetVar(0,\"a\",2)\n)\n"),&host);vm.start();vm.tick(0.055f);
    CHECK(calls==1 && vm.campaign().at("a")==2.0f);
}
