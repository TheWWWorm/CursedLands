// Actual immutable nine-script Lift family over the same portable VM/grid.
// World startup, UE physics and normal AI interaction are independently native
// qualified prerequisites, not emulated or accepted by this host adapter.
#include "EIFormats.h"
#include "EIScript.h"
#include "EIFormats_astralscript.h"
#include "EIFormats_catacomb.h"
#include "EIFormats_navheight.h"
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
using Value=ei::script::Value;
struct LiftHost:ei::script::Host {
 ei::GameData& game;ei::Terrain& terrain;ei::navheight::Grid grid;bool repaired;
 std::map<int64_t,ei::MobObject> objects;std::map<int64_t,ei::play::Lever> levers;
 std::vector<std::string> unknown;int calls=0,moves=0;float firstGetZ=0,firstSetZ=0;
 LiftHost(ei::GameData& g,ei::Terrain& t,const ei::Mob& mob,bool fix):game(g),terrain(t),repaired(fix){
  if(!grid.build(t))throw std::runtime_error("actual grid build failed");std::map<std::string,std::shared_ptr<const ei::FigModel>> models;
  for(const auto& o:mob.objects)if(o.kind!="UNIT"){
   objects[o.nid]=o;if(!o.templ.empty()){auto& model=models[o.templ];if(!model)model=std::make_shared<ei::FigModel>(g.model(o.templ));grid.addObject(o,model);}
   if(o.kind=="LEVER"){ei::play::Lever l;l.state=o.leverState;l.states=o.leverStates;l.cycled=o.leverCycled;l.science=o.leverScience;levers[o.nid]=l;}
  }
  levers.at(338779).enabled=false;levers.at(1357456).enabled=false;
 }
 bool valid(int64_t id) const override{return objects.count(id)!=0;}
 Value call(const std::string& name,const std::vector<Value>& a,bool& known) override {
  ++calls;auto arg=[&](size_t i)->Value{return i<a.size()?a[i]:Value();};const int64_t id=arg(0).obj;
  if(name=="GetObject")return Value::object(int64_t(ei::script::VM::num(arg(0))));
  if(name=="GetX")return Value::number(objects.at(id).position.x);
  if(name=="GetY")return Value::number(objects.at(id).position.y);
  if(name=="GetZ"){
   const auto p=objects.at(id).position;const float z=repaired?ei::navheight::objectHeight(grid.query(p.x,p.y),p.z):terrain.heightAt(p.x,p.y)+p.z;
   if(!moves && id==2240358)firstGetZ=z;return Value::number(z);
  }
  if(name=="SetCP" || name=="SetCPFast"){
   auto& o=objects.at(id);o.position={ei::script::VM::num(arg(1)),ei::script::VM::num(arg(2)),ei::script::VM::num(arg(3))};grid.moveObject(id,o.position);++moves;if(moves==1)firstSetZ=o.position.z;return {};
  }
  if(name=="GetLeverState")return Value::number(float(levers.at(id).state));
  if(name=="SwitchLeverState" || name=="SwitchLeverStateEx"){
   auto& l=levers.at(id);ei::play::leverSetState(l,int(ei::script::VM::num(arg(1))));grid.morphObject(id,ei::play::leverTarget(l));return {};
  }
  if(name=="EnableLever"){levers.at(id).enabled=ei::script::VM::truthy(arg(1),this);return {};}
  if(name=="CreateFX")return {}; // presentation outside this portable mechanism scope
  known=false;unknown.push_back(name);return {};
 }
 bool stopped(float z,int64_t next) const {return std::abs(objects.at(2240358).position.z-z)<.003f && levers.at(338779).state==0 && levers.at(1357456).state==0 && ei::play::leverUsable(levers.at(next));}
};
int LiftProbeMain(const std::string& root){
 ei::GameData game;std::string error;if(!game.open(root,&error)||!game.officialAstral){std::cerr<<error;return 3;}
 auto archive=ei::ResArchive::open(game.findFile("maps/zone1dun2.mpr"));if(!archive)return 4;auto terrain=ei::Terrain::load(*archive,"zone1dun2",false);if(!terrain)return 5;
 auto bytes=game.readFile("maps/zone1dun2.mob");auto mob=ei::Mob::load(bytes);if(ei::astralscript::digest(mob.scriptText)!="d5f3a9e451ed98205459da0ad781c13130d88fee0c140e5d5908df281439329b")return 6;
 const auto program=ei::script::Program::parse(mob.scriptText,"gz1d2",true);if(!program.officialPatch.recognized || ei::astralscript::fingerprint(program)!=std::optional<std::string>(program.officialPatch.canonical))return 7;
 if(ei::catacomb::apply(true,"zone1dun2","zone1dun2",mob,*terrain).size()!=2)return 8;
 std::cout<<std::setprecision(17);
 for(bool repaired:{false,true}){
  LiftHost host(game,*terrain,mob,repaired);ei::script::VM vm(program,&host);vm.spawn("Lift#01",{Value()});for(int i=0;i<30;++i)vm.tick(ei::play::LogicTick);
  const int64_t ids[]{1369841,1357456,338779};const float targets[]{28.654f,-.3f,28.654f};const int64_t next[]{1357456,338779,1357456};std::vector<int> ticks;
  for(int trip=0;trip<3;++trip){auto& l=host.levers.at(ids[trip]);ei::play::leverSetState(l,-1);l.enabled=false;int tick=0;for(;tick<1801;++tick){vm.tick(ei::play::LogicTick);if(host.stopped(targets[trip],next[trip])){++tick;break;}}ticks.push_back(tick);if(!host.stopped(targets[trip],next[trip]))break;}
  std::cout<<"{\"mode\":\""<<(repaired?"quantized":"legacy_terrain")<<"\",\"first_GetZ\":"<<host.firstGetZ<<",\"first_SetCP_z\":"<<host.firstSetZ<<",\"final_z\":"<<host.objects.at(2240358).position.z<<",\"moves\":"<<host.moves<<",\"unknown\":"<<host.unknown.size()<<",\"ticks\":[";for(size_t i=0;i<ticks.size();++i)std::cout<<(i?",":"")<<ticks[i];std::cout<<"],\"official_ast\":\""<<program.officialPatch.canonical<<"\"}\n";
  if(!host.unknown.empty())return 9;if(!repaired && (host.objects.at(2240358).position.z>-.3f || ticks.size()!=1))return 10;
  if(repaired && (ticks!=std::vector<int>{301,83,296} || !host.stopped(28.654f,1357456)))return 11;
 }
 return 0;
}

#ifdef _WIN32
int wmain(int argc,wchar_t** argv){if(argc!=2)return 2;const auto root=std::filesystem::path(argv[1]).u8string();return LiftProbeMain(std::string(root.begin(),root.end()));}
#else
int main(int argc,char** argv){if(argc!=2)return 2;return LiftProbeMain(argv[1]);}
#endif
