#include "../EIFormats_gipatarrival.h"
#include "../EIFormats_coop.h"
#include "ei_test.h"
#include <limits>

namespace {
struct GipatFixtureHost : ei::script::Host {
    struct Guest {int64_t entity,owner;uint64_t connection;ei::gipatarrival::Participant flags;};
    struct Effect {int id;float x,y,z,size;std::string type;};
    ei::coop::Manifest manifest{4,"astral","content","rules"};
    ei::coop::Authority core{manifest};
    std::vector<Guest> guests;
    std::vector<Effect> effects;
    std::vector<std::string> events;
    bool qualified=false;
    int autoId=-1,finished=0;
    GipatFixtureHost(){CHECK(core.begin_world(7,"gz7g",{0,0,500,500}));core.allow_world_commands();}
    bool valid(int64_t id) const override{return id!=0;}
    ei::script::Value call(const std::string& name,const std::vector<ei::script::Value>& args,bool& known) override {
        using ei::script::Value;
        if(name=="GetUnitOfPlayer")return Value::object(args[1].num==0?1:2);
        if(name=="GetX")return Value::number(args[0].obj==1?14:14.4f);
        if(name=="GetY")return Value::number(208);
        if(name=="CreateParticleSource") {
            effects.push_back({int(args[0].num),args[1].num,args[2].num,args[3].num,args[4].num,args[5].str});
            events.push_back("fx:"+std::to_string(int(args[0].num)));return {};
        }
        if(name=="VCheck#0#2"){++finished;return {};}
        if(name=="SetCP")return {};
        known=false;return {};
    }
    void gipatArrivalParticles() override {
        events.push_back("guest-hook");if(!qualified)return;
        for(const auto& row:guests) {
            auto flags=row.flags;ei::coop::Player owner=-1;
            flags.controlled=core.controlledOwner(uint64_t(row.entity),row.connection,row.owner,7,owner);
            flags.owner=owner;
            if(!ei::gipatarrival::eligible(flags))continue;
            bool known=true;
            call("CreateParticleSource",{ei::script::Value::number(float(autoId--)),ei::script::Value::number(float(row.entity)),
                ei::script::Value::number(209),ei::script::Value::number(8),ei::script::Value::number(1),ei::script::Value::string("teleport")},known);
        }
    }
};
}
EI_TEST_CASE(gipatSourceGuard,"Gipat arrival exact authored AST registration and indices") {
    using namespace ei;
    auto original=script::Program::parse(gipatarrival::sourceFixture());
    auto adapted=original;
    CHECK(!gipatarrival::apply(adapted,"gz7g",false));CHECK(!gipatarrival::apply(adapted,"gz1g",true));
    CHECK(gipatarrival::apply(adapted,"gz7g",true));CHECK(adapted.gipatArrival);
    const auto& old=original.scripts.at("VCheck#0#1").blocks[0].body;
    auto current=adapted.scripts.at("VCheck#0#1").blocks[0].body;
    CHECK(current.size()==9 && current.size()==old.size());
    CHECK(current[4].name=="CreateParticleSource" && current[5].name=="RemakeGipatArrivalParticles");
    current[5].name="CreateParticleSource";
    for(size_t i=0;i<old.size();++i)CHECK(gipatarrival::sameStatement(current[i],old[i]));
    CHECK(!gipatarrival::apply(adapted,"gz7g",true));
    for(int mutation=0;mutation<7;++mutation) {
        auto changed=original;auto& def=changed.scripts.at("VCheck#0#1");
        if(mutation==0)def.blocks[0].body[5].args[3].num=7.6f,def.blocks[0].body[5].args[3].hasAstNumber=false;
        if(mutation==1)def.blocks[0].body[6].args[0].num=21,def.blocks[0].body[6].args[0].hasAstNumber=false;
        if(mutation==2)changed.world.push_back(changed.world[0]);
        if(mutation==3)changed.world[0].args.clear();
        if(mutation==4)def.params.push_back("extra");
        if(mutation==5)def.blocks[0].conds.clear();
        if(mutation==6)def.blocks[0].body[5].args[3].num=7.6f; // stale AST source metadata must not conceal changed gameplay
        CHECK(!gipatarrival::apply(changed,"gz7g",true));CHECK(!changed.gipatArrival);
    }
}
EI_TEST_CASE(gipatParticipantEligibility,"Gipat guest eligibility keeps signed64 owners and excludes authored roles") {
    using namespace ei::gipatarrival;
    Participant p{std::numeric_limits<int64_t>::max(),true,true,false,false,false,true,true};
    CHECK(eligible(p));p.owner=0;CHECK(!eligible(p));p.owner=-1;CHECK(!eligible(p));p.owner=9000000000LL;
    for(int bit=0;bit<7;++bit) {
        auto bad=p;
        if(bit==0)bad.controlled=false;if(bit==1)bad.humanHero=false;if(bit==2)bad.mercenary=true;
        if(bit==3)bad.pet=true;if(bit==4)bad.covered=true;if(bit==5)bad.alive=false;if(bit==6)bad.shown=false;
        CHECK(!eligible(bad));
    }
}
EI_TEST_CASE(gipatActualVmDispatch,"Gipat original Kel effect precedes qualified guest effects and continuation survives save") {
    using namespace ei::script;GipatFixtureHost host;
    const int64_t huge=std::numeric_limits<int64_t>::max();
    CHECK(host.core.admit(42,huge,host.manifest));host.core.grant(49,huge);
    host.guests.push_back({49,huge,42,{huge,true,true,false,false,false,true,true}});
    auto program=Program::parse(ei::gipatarrival::sourceFixture());CHECK(ei::gipatarrival::apply(program,"gz7g",true));
    VM vm(program,&host);vm.vars["q.gz7g.q1g"]=1;host.qualified=true;vm.start();
    for(int i=0;i<6;++i)vm.tick(Poll);
    CHECK(host.effects.size()==3);
    if(host.effects.size()==3) {
        CHECK(host.effects[0].id==1 && host.effects[0].z==8);
        CHECK(host.effects[1].id==2 && host.effects[1].z==7.5f);
        CHECK(host.effects[2].id==-1 && host.effects[2].x==49 && host.effects[2].z==8 && host.effects[2].size==1 && host.effects[2].type=="teleport");
    }
    CHECK(host.events.size()==4 && host.events[0]=="fx:1" && host.events[1]=="fx:2" && host.events[2]=="guest-hook");
    CHECK(host.finished==0 && vm.vars["q.gz7g.q1g.1"]==0);
    const auto saved=vm.saveState();VM restored(program,&host);CHECK(restored.restoreState(saved)==0);
    for(int i=0;i<40;++i)restored.tick(Poll);
    CHECK(host.effects.size()==3 && host.finished==1 && restored.vars["q.gz7g.q1g.1"]==1);
}
EI_TEST_CASE(gipatDefaultAndCaller,"Gipat disabled guest capability and foreign caller preserve original particles only") {
    using namespace ei::script;GipatFixtureHost host;
    auto program=Program::parse(ei::gipatarrival::sourceFixture());CHECK(ei::gipatarrival::apply(program,"gz7g",true));
    VM vm(program,&host);vm.vars["q.gz7g.q1g"]=1;vm.start();for(int i=0;i<6;++i)vm.tick(Poll);
    CHECK(host.effects.size()==2 && host.effects[0].id==1 && host.effects[1].id==2);
    VM::Instance foreign;foreign.name="Unrelated";const size_t events=host.events.size();host.qualified=true;
    Node call{Node::Call,0,"RemakeGipatArrivalParticles",{{Node::Num,123},{Node::Num,10},{Node::Num,20},{Node::Num,7.5f},{Node::Num,1},{Node::Str,0,"teleport"}}};
    vm.eval(call,foreign);CHECK(host.effects.size()==3 && host.effects.back().id==123 && host.events.size()==events+1);
}
