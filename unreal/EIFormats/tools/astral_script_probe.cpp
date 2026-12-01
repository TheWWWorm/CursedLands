#include "EIFormats_astralscript.h"
#include "EIFormats.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <cstdlib>
#include <algorithm>
using D=ei::astralscript::Data;
using VM=ei::script::VM;
const std::vector<std::string> RecoveryKeys={"start_zone13","q.gz13g.q17g.1","q.gz13g.q17g","q.gz16g.q22g.1","q.gz16g.q22g.2","q.gz16g.q22g","b.shava.fq10","q.gz16g.fq10","b.shava.fq12","q.gz16g.fq12","b.Haburu.fq16","q.gz21k.fq16","b.Haburu.fq15","q.gz23k.fq15","q.gz31j.q8j.1","q.gz31j.q8j.2","q.gz31j.q8j","b.merc2.brief_317","q.gz31j.q6j","b.BSon.brief_318"};
const std::vector<std::string> RecoveryWatchers={"VCheck#0#3","VCheck#0#4","VCheck#0#5","VCheck#0#6","Barell#4","VCheck#1#3","VCheck#3#1","VCheck#4#1","VCheck#8#1","VCheck#5#1","VCheck#3#3","VCheck#0#9","VCheck#2#4"};
const std::vector<int64_t> RecoveryLevers={7001,7002,4948,4955,3398867,2139693,2016001,4216};
struct RecoveryHost:ei::script::Host {
 std::map<int64_t,bool> levers;
 std::string currentParty() const override{return "Jigran1";}
 bool valid(int64_t id) const override{return levers.count(id)!=0;}
 bool leverEnabled(int64_t id,bool& enabled) const override{auto found=levers.find(id);if(found==levers.end())return false;enabled=found->second;return true;}
 ei::script::Value call(const std::string& name,const std::vector<ei::script::Value>& args,bool& known) override {
  if(name=="EnableLever"){levers.at(args[0].obj)=VM::num(args[1])!=0;return {};}
  known=false;return {};
 }
};
void recoveryCases(const ei::script::Program& program,const std::string& zone,std::ofstream& file) {
 for(int mode=0;mode<7;++mode){
  RecoveryHost host;for(auto id:RecoveryLevers)host.levers[id]=id==7001||id==7002;
  VM vm(program,&host);
  for(const auto& key:RecoveryKeys){float value=mode==0?0.f:mode==2?2.f:1.f;if(mode!=0&&mode!=2&&key.substr(0,2)=="b.")value=2;vm.vars[key]=value;}
  if(mode!=0&&mode!=2){vm.vars["start_zone13"]=0;vm.vars["q.gz13g.q17g"]=1;vm.vars["q.gz16g.q22g.2"]=0;vm.vars["q.gz16g.q22g"]=1;vm.vars["q.gz31j.q8j.2"]=0;vm.vars["q.gz31j.q8j"]=1;vm.vars["b.BSon.brief_318"]=0;}
  if(mode==3){vm.vars["b.merc2.brief_317"]=1;vm.vars["b.BSon.brief_318"]=2;}
  vm.globals["LeverL"]=ei::script::Value::object(7001);vm.globals["LeverF"]=ei::script::Value::object(7002);
  if(mode==5)vm.start();
  if(mode==6)for(const auto& name:RecoveryWatchers)vm.spawn(name,{ei::script::Value()});
  VM::SavedState saved;saved.hasLiaPatch=mode==4;
  ei::astralscript::recover(vm,&host,saved);ei::astralscript::recover(vm,&host,saved);
  std::map<std::string,D> flags,levers;for(const auto& pair:vm.vars)flags.emplace(pair.first,D::f(pair.second));for(const auto& pair:host.levers)levers.emplace(std::to_string(pair.first),D::i(pair.second));
  std::vector<std::string> names;for(const auto& instance:vm.instancesNow())names.push_back(instance->name);std::sort(names.begin(),names.end());
  std::vector<D> instances;for(const auto& name:names)instances.push_back(D::s(name));
  file<<ei::astralscript::json(D::o({{"key",D::s(zone+"/"+std::to_string(mode))},{"flags",D::o(std::move(flags))},{"levers",D::o(std::move(levers))},{"instances",D::a(std::move(instances))}}))<<'\n';
 }
}
D stateData(const VM::SavedState& state) {
 std::vector<D> instances;
 for(const auto& item:state.instances){
  std::vector<D> frames;for(const auto& frame:item.frames){
   std::vector<D> ids;for(auto id:frame.items)ids.push_back(D::i(id));
   frames.push_back(D::o({{"i",D::i(frame.i)},{"loop",D::i(frame.loop)},{"for_var",D::s(frame.forVar)},{"items",D::a(std::move(ids))},{"k",D::i(frame.k)}}));
  }
  std::map<std::string,D> row{{"s",D::s(item.name)},{"b",D::i(item.blockIndex)},{"i",D::i(item.legacyIndex.value_or(0))},
   {"k",D::i(item.killed)},{"sl",D::i(item.sleeping)},{"w",D::i(item.waiting)},{"ticks",D::i(item.sleepTicks)},
   {"wait",D::f(item.waitLeft)},{"poll",D::f(item.pollLeft)},{"unit",D::i(item.waitUnit)},{"owner",D::i(item.owner)},
   {"keep",D::f(item.locals.at("keep").num)},{"f",D::a(std::move(frames))}};
  if(item.sourcePresent)row.emplace("src",D::s(item.source));
  instances.push_back(D::o(std::move(row)));
 }
 return D::o({{"instances",D::a(std::move(instances))},{"stamp",D::i(state.hasLiaPatch)}});
}
void migrateCases(const std::string& out) {
 std::ofstream file(out+"/migrations.jsonl",std::ios::binary);
 for(const auto& recipe:ei::astralscript::official().scripts)for(const auto& variant:recipe.second.variants){
  ei::script::Program program;program.officialPatch={true,1,recipe.first,variant.first,recipe.second.canonical};
  for(const auto& script:variant.second.continuations)for(const auto& mapping:script.second){
   std::function<void(const ei::astralscript::BodyMap&,std::vector<VM::SavedFrame>,std::string)> cases;
   cases=[&](const ei::astralscript::BodyMap& body,std::vector<VM::SavedFrame> prefix,std::string path){
    for(size_t position=0;position<body.positions.size()+2;++position)for(int mode=0;mode<3;++mode){
     VM::SavedState state;state.hasLiaPatch=mode==2;
     VM::SavedInstance item;item.name=script.first;item.blockIndex=mapping.first;item.legacyIndex=7;
     item.locals["keep"]=ei::script::Value::number(4.5f);item.sleeping=true;item.waiting=true;item.sleepTicks=9;
     item.waitLeft=0.123456789;item.pollLeft=0.0123;item.waitUnit=104;item.owner=0;
     item.frames=prefix;
     if(mode!=1){VM::SavedFrame frame;frame.i=position;frame.loop=!prefix.empty();frame.forVar="kept loop";frame.items={8,9,10};frame.k=1;item.frames.push_back(frame);}
     else item.legacyIndex=position;
     state.instances.push_back(item);
     const auto result=ei::astralscript::migrate(program,state);
     const std::string key=recipe.first+"/"+variant.first+"/"+script.first+"/"+std::to_string(mapping.first)+"/"+path+"/"+std::to_string(position)+"/"+std::to_string(mode);
     file<<ei::astralscript::json(D::o({{"key",D::s(key)},{"state",stateData(result?*result:state)}}))<<'\n';
    }
    for(const auto& loop:body.loops){VM::SavedFrame frame;frame.i=loop.first+1;frame.forVar="kept loop";frame.items={8,9,10};frame.k=1;auto nested=prefix;nested.push_back(frame);cases(loop.second.second,std::move(nested),path+"L"+std::to_string(loop.first));}
   };
   cases(mapping.second.body,{},"");
  }
 }
}
int main(int argc,char** argv) {
 if(argc!=3)return 2;
 const std::string root=argv[1],out=argv[2];
 migrateCases(out);
 std::ofstream recoveries(out+"/recoveries.jsonl",std::ios::binary);
 std::ifstream inputs(out+"/numbers.txt");std::ofstream numbers(out+"/numbers.log",std::ios::binary);
 for(std::string line;std::getline(inputs,line);)numbers<<line<<'\t'<<ei::astralscript::json(ei::astralscript::Data::f(ei::astralscript::parseNumber(line)))<<'\n';
 for(const auto& row:ei::astralscript::official().scripts){
  const auto& zone=row.first;
  std::string map=zone;
  if(zone=="gz11d2")map="zone11dun2";
  else if(zone=="gz1d2")map="zone1dun2";
  else if(zone.size()>3&&zone.substr(0,2)=="gz")map="zone"+zone.substr(2,zone.size()-3);
  std::ifstream file(root+"/maps/"+map+".mob",std::ios::binary);
  ei::Bytes bytes{std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
  if(bytes.empty())return 3;
  const auto mob=ei::Mob::load(bytes);
  auto program=ei::script::Program::parse(mob.scriptText);
  auto snapshot=ei::astralscript::snapshot(program);
  if(!snapshot){for(const auto& error:program.errors)std::fprintf(stderr,"%s: %s\n",zone.c_str(),error.c_str());return 4;}
  std::ofstream(out+"/"+zone+".json",std::ios::binary)<<ei::astralscript::json(*snapshot);
  const auto status=ei::astralscript::apply(program,zone);
  const auto hash=ei::astralscript::fingerprint(program);
  recoveryCases(program,zone,recoveries);
  std::printf("AST\t%s\t%s\t%s\t%d\t%d\n",zone.c_str(),ei::astralscript::digest(ei::astralscript::json(*snapshot)).c_str(),hash?hash->c_str():"invalid",int(status),int(program.officialPatch.recognized));
 }
}
