#include "../EIFormats_script_identity.h"
#include "../EIScript.h"
#include "ei_test.h"
namespace {
struct IdentityVmHost:ei::script::Host {
 std::map<int64_t,ei::scriptidentity::Actor> actors;
 bool valid(int64_t id)const override{return actors.count(id)!=0;}
 ei::script::Value call(const std::string& name,const std::vector<ei::script::Value>& args,bool& known)override {
  using ei::script::Value;
  if(name=="GetUnitOfPlayer")return Value::object(ei::scriptidentity::DynamicBase);
  if(name=="GetX")return Value::number(args.size()&&actors.count(args[0].obj)?float(actors.at(args[0].obj)):0);
  known=false;return {};
 }
};
}
EI_TEST_CASE(scriptIdentityActualVmResume,"actual VM saved object resumes against restored dynamic actor identity") {
 using namespace ei::script;using namespace ei::scriptidentity;
 auto program=Program::parse("WorldScript(subject=GetUnitOfPlayer(0,0) Sleep(5) GSSetVar(0,\"identity.x\",GetX(subject)))");
 CHECK(program.errors.empty());IdentityVmHost host;host.actors[DynamicBase]=17;VM before(program,&host);before.start();before.tick(Poll);
 const auto state=before.saveState();CHECK(!state.instances.empty());
 Plan planned;CHECK(plan({{17,DynamicBase,0,true,false}},{{PartyBase,17}},DynamicBase,false,planned));
 host.actors.clear();for(const auto& row:planned.assignments)host.actors[row.id]=row.actor;
 VM after(program,&host);CHECK(after.restoreState(state)==0);for(int i=0;i<20;++i)after.tick(Poll);
 CHECK(after.vars["identity.x"]==17); // current UE fallback base+slot alone would resolve this to0
}
