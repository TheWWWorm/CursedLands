#include "../EIFormats.h"
#include "../EIFormats_astralscript.h"
#include "ei_test.h"
#include <limits>

namespace {
using namespace ei::script;
namespace astral=ei::astralscript;
using D=astral::Data;
const char* const AstralBefore=R"(GlobalVars(g:float)
DeclareScript W(this:object)
Script W(if(IsEqual(1,1)) then(Trace("old")))
WorldScript(g=0.1 Trace("unused") W(NULL)))";
const char* const AstralAfter=R"(DeclareScript W(this:object)
DeclareScript Added(this:object)
Script W(if(IsEqual(1,1)) then(Trace("old")))
WorldScript(g=0.1 W(NULL)))";
astral::Catalog AstralTestCatalog() {
 auto before=Program::parse(AstralBefore),after=Program::parse(AstralAfter);
 astral::Variant v;v.edits={
  {"set",{D::s("declares"),D::s("Added")},D::a({D::s("this")})},
  {"erase",{D::s("globals"),D::s("g")},{}},
  {"splice",{D::s("world")},D::a({}),1,1}};
 astral::Recipe r;r.canonical=*astral::fingerprint(after);r.variants.emplace(*astral::fingerprint(before),v);
 astral::Catalog out;out.scripts.emplace("test",r);return out;
}
struct AstralRecoveryHost : Host {
 std::string party="Jigran1";
 std::map<int64_t,bool> levers;
 std::vector<std::string> calls;
 std::string currentParty() const override{return party;}
 bool valid(int64_t id) const override{return id>0;}
 bool leverEnabled(int64_t id,bool& enabled) const override {auto found=levers.find(id);if(found==levers.end())return false;enabled=found->second;return true;}
 Value call(const std::string& name,const std::vector<Value>& args,bool& known) override {
  if(name=="EnableLever"){levers.at(args[0].obj)=VM::num(args[1])!=0;return {};}
  if(name=="Trace"){calls.push_back(VM::text(args[0]));return {};}
  known=false;return {};
 }
};
Program AstralMarked(const std::string& zone,const std::string& source="") {
 Program out;const auto& recipe=astral::official().scripts.at(zone);
 out.officialPatch={true,astral::official().revision,zone,source.empty()?recipe.canonical:source,recipe.canonical};return out;
}
}

EI_TEST_CASE(testPortalCellarContract,"portal cellar return passages open only for the authored contract") {
 using ei::daylight::Zone;using ei::daylight::ZoneExit;
 const auto exitOf=[](const char* to,int entrance,float x,float y,float w,float h){ZoneExit e;e.to=to;e.toExit=entrance;e.hasArea=e.hasRemove=e.hasDeployRect=true;
  e.x0=x;e.y0=y;e.x1=x+w;e.y1=y+h;const float r[4]={x,y,x+w,y+h};for(int i=0;i<4;++i){e.removeRect[i]=r[i];e.deployRect[i]=r[i];}return e;};
 Zone cellar;cellar.id="gz1d1";cellar.mob="zone1dun1";cellar.type="game";
 cellar.exits={exitOf("gz1h",6,16.5f,18.5f,5.f,3.5f),exitOf("gz1h",7,23.f,82.f,3.7f,4.f)};
 Zone portal;portal.id="gz1h";portal.mob="zone1";portal.exits.resize(7);
 portal.exits[5]=exitOf("gz1d1",1,87.f,77.5f,2.5f,4.5f);portal.exits[6]=exitOf("gz1d1",2,108.f,108.f,5.f,5.f);
 CHECK(ei::daylight::portalCellarLinks(cellar,portal));
 Zone other=cellar;other.id="gz1d2";CHECK(!ei::daylight::portalCellarLinks(other,portal));
 Zone moved=cellar;moved.exits[1].removeRect[0]+=1.f;CHECK(!ei::daylight::portalCellarLinks(moved,portal));
 Zone gate=cellar;gate.exits[0].toExit=5;CHECK(!ei::daylight::portalCellarLinks(gate,portal));
 Zone third=cellar;third.exits.push_back(exitOf("gz1h",8,1.f,1.f,1.f,1.f));CHECK(!ei::daylight::portalCellarLinks(third,portal));
 Zone wall=portal;wall.exits[6].to="none";CHECK(!ei::daylight::portalCellarLinks(cellar,wall));
 CHECK(!astral::portalCellarSources("WorldScript()","WorldScript()"));
}
EI_TEST_CASE(testAstralScriptPrecision,"astral script exact metadata and JSON precision") {
 const auto program=Program::parse(AstralBefore);
 CHECK(program.errors.empty());CHECK(sizeof(program.world[0].expr.num)==4);
 CHECK(program.world[0].expr.num==0.1f);
 CHECK(program.world[0].expr.hasAstNumber);
 CHECK(program.world[0].expr.astNumber==astral::parseNumber("0.1"));
 CHECK(astral::json(*astral::snapshot(program)).find("[0,0.1]")!=std::string::npos);
 CHECK(astral::json(D::f(0.0))=="0.0");CHECK(astral::json(D::f(-0.0))=="0.0");
 CHECK(astral::json(D::f(1.0))=="1.0");CHECK(astral::json(D::f(1e-7))=="1e-07");
 CHECK(astral::json(D::f(astral::parseNumber("2.2250738585072014e-308")))=="0.0");
 CHECK(std::isinf(astral::parseNumber("1e999999999999999999999999999999999999")));
 CHECK(astral::json(D::f(std::numeric_limits<double>::infinity()))=="1e99999");
 CHECK(astral::json(D::f(std::numeric_limits<double>::quiet_NaN()))=="null");
 CHECK(astral::json(D::s("\b\f\n\r\t\v\"\\"))=="\"\\b\\f\\n\\r\\t\\v\\\"\\\\\"");
 auto roundTrip=Program{};CHECK(astral::restoreProgram(*astral::snapshot(program),roundTrip));
 CHECK(astral::fingerprint(roundTrip)==astral::fingerprint(program));
 auto stale=program;stale.world[0].expr.num=9;
 CHECK(!astral::snapshot(stale));
}

EI_TEST_CASE(testAstralScriptTransactional,"astral script transactional gates and custom map preservation") {
 auto program=Program::parse(AstralBefore);const auto catalog=AstralTestCatalog();
 const auto before=astral::fingerprint(program);
 CHECK(astral::apply(program,"test",catalog)==astral::Status::Applied);
 CHECK(program.officialPatch.recognized);CHECK(program.officialPatch.source==before);
 CHECK(program.officialPatch.canonical==astral::fingerprint(program));
 CHECK(astral::fingerprint(program)==astral::fingerprint(Program::parse(AstralAfter)));
 CHECK(astral::apply(program,"test",catalog)==astral::Status::AlreadyCanonical);
 auto mod=Program::parse(std::string(AstralBefore)+"\nWorldScript(Trace(\"custom\"))");
 const auto modified=astral::fingerprint(mod);
 CHECK(astral::apply(mod,"test",catalog)==astral::Status::Unrecognized);
 CHECK(astral::fingerprint(mod)==modified);CHECK(!mod.officialPatch.recognized);
 for(int failure=0;failure<3;++failure){
  auto rejected=Program::parse(AstralBefore);auto bad=catalog;
  if(failure==0)bad.scripts.at("test").canonical=std::string(64,'0');
  if(failure==1)bad.scripts.at("test").variants.begin()->second.edits.back().remove=9999;
  if(failure==2)bad.scripts.at("test").variants.begin()->second.edits[0].path[0]=D::s("not there");
  CHECK(astral::apply(rejected,"test",bad)==astral::Status::Rejected);
  CHECK(astral::fingerprint(rejected)==before);CHECK(!rejected.officialPatch.recognized);
 }
 auto base=Program::parse(AstralBefore,"gz7g");CHECK(!base.officialPatch.recognized);
}

EI_TEST_CASE(testAstralScriptMigration,"astral script nested continuation state and gate preservation") {
 astral::Catalog catalog;astral::Variant variant;
 astral::BodyMap nested;nested.positions={0,2,3};
 astral::BodyMap root;root.positions={0,1,1,2};root.loops[1]={0,nested};
 variant.continuations["W"][1]={3,root};variant.continuations["Removed"][0]={-1,{}};
 catalog.scripts["z"].variants.emplace("old",variant);
 Program program;program.officialPatch={true,1,"z","old","new"};
 VM::SavedState saved;VM::SavedInstance inst;inst.name="W";inst.blockIndex=1;inst.owner=1;
 inst.sleeping=true;inst.waiting=true;inst.sleepTicks=8;inst.waitLeft=0.3;inst.pollLeft=0.02;inst.waitUnit=7;
 inst.locals["retained"]=Value::object(45);
 inst.frames={{2,false,"outer",{3,4},1},{1,true,"inner",{6,7},1}};saved.instances.push_back(inst);
 VM::SavedInstance removed;removed.name="Removed";removed.blockIndex=0;removed.frames={{2}};removed.sleeping=true;saved.instances.push_back(removed);
 auto migrated=astral::migrate(program,saved,catalog);CHECK(migrated.has_value());
 CHECK(migrated->instances[0].blockIndex==3);CHECK(migrated->instances[0].frames.size()==2);
 CHECK(migrated->instances[0].frames[0].i==1);CHECK(migrated->instances[0].frames[1].i==2);
 CHECK(migrated->instances[0].frames[1].items==inst.frames[1].items);
 CHECK(migrated->instances[0].frames[1].k==1);CHECK(migrated->instances[0].frames[1].forVar=="inner");
 CHECK(migrated->instances[0].locals.at("retained").obj==45);CHECK(migrated->instances[0].owner==1);
 CHECK(migrated->instances[0].sleeping&&migrated->instances[0].waiting);
 CHECK(migrated->instances[0].waitLeft==0.3&&migrated->instances[0].pollLeft==0.02);
 CHECK(migrated->instances[0].waitUnit==7&&migrated->instances[0].sleepTicks==8);
 CHECK(migrated->instances[1].killed&&migrated->instances[1].frames.empty()&&migrated->instances[1].blockIndex==-1);
 saved.hasLiaPatch=true;CHECK(!astral::migrate(program,saved,catalog));
 saved.hasLiaPatch=false;program.officialPatch.source="modified";CHECK(!astral::migrate(program,saved,catalog));
 program.officialPatch.recognized=false;CHECK(!astral::migrate(program,saved,catalog));
}

EI_TEST_CASE(testAstralScriptResume,"astral script suspended thread resumes with stamp and no replay") {
 auto program=Program::parse("DeclareScript VCheck#2#1() Script VCheck#2#1(if(IsEqual(1,1)) then(Sleep(10) Trace(\"resumed\") KillScript())) WorldScript()");
 const auto& recipe=astral::official().scripts.at("gz7g");
 program.officialPatch={true,1,"gz7g",recipe.variants.begin()->first,recipe.canonical};
 VM::SavedState saved;VM::SavedInstance inst;inst.name="VCheck#2#1";inst.blockIndex=0;inst.frames={{3}};
 inst.sleeping=true;inst.sleepTicks=8;inst.locals["keep"]=Value::number(19);saved.instances.push_back(inst);
 AstralRecoveryHost host;VM vm(program,&host);CHECK(vm.restoreState(saved)==0);
 CHECK(vm.instancesNow().size()==1);if(vm.instancesNow().size()!=1)return;
 CHECK(vm.instancesNow()[0]->frames[0].i==1);
 vm.tick(0.055f);CHECK(host.calls.empty());vm.tick(0.055f);
 CHECK(host.calls==std::vector<std::string>{"resumed"});
 const auto current=vm.saveState();CHECK(current.hasLiaPatch&&current.liaScript==recipe.canonical);
 VM next(program,&host);CHECK(next.restoreState(current)==0);for(int i=0;i<3;++i)next.tick(0.055f);
 CHECK(host.calls==std::vector<std::string>{"resumed"});
}

EI_TEST_CASE(testAstralScriptRecovery,"astral script watcher recovery preserves pending work and paid progress") {
 const std::string source="DeclareScript VCheck#3#1(this:object) Script VCheck#3#1(if(IsEqual(1,0)) then(Trace(\"reward\"))) WorldScript(VCheck#3#1(NULL))";
 auto program=Program::parse(source);program.officialPatch=AstralMarked("gz16g").officialPatch;
 AstralRecoveryHost host;host.levers={{4955,false}};VM vm(program,&host);
 vm.vars={{"b.shava.fq10",2},{"q.gz16g.fq10",1}};
 VM::SavedState old;astral::recover(vm,&host,old);
 CHECK(vm.instancesNow().size()==1);CHECK(vm.instancesNow()[0]->name=="VCheck#3#1");
 astral::recover(vm,&host,old);CHECK(vm.instancesNow().size()==1);
 CHECK(!host.levers.at(4955));CHECK(host.calls.empty());CHECK(vm.vars.at("b.shava.fq10")==2);
 VM pending(program,&host);pending.vars=vm.vars;pending.start();astral::recover(pending,&host,old);
 CHECK(pending.instancesNow().size()==1&&pending.instancesNow()[0]->name=="WorldScript");
 VM paid(program,&host);paid.vars={{"b.shava.fq10",2},{"q.gz16g.fq10",2}};astral::recover(paid,&host,old);CHECK(paid.instancesNow().empty());
 old.hasLiaPatch=true;VM stamped(program,&host);stamped.vars=vm.vars;astral::recover(stamped,&host,old);CHECK(stamped.instancesNow().empty());
 auto jigran=AstralMarked("gz32j");VM destination(jigran,&host);destination.vars["b.BSon.brief_318"]=2;
 destination.start();CHECK(destination.vars.at("b.BSon.brief_318")==3);
}
