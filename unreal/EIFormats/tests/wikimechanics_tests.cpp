#include "../EIFormats_wikimechanics.h"
#include "../EIFormats_growth.h"
#include "ei_test.h"
#include <cstring>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace {
#include "wikimechanics_growth_golden.h"
ei::Bytes wikiMechanicsField(int id,const ei::Bytes& body) {
 ei::Bytes out{uint8_t(id)};const uint32_t size=uint32_t(body.size()*2);
 if(size<256) out.push_back(uint8_t(size));
 else for(int i=0;i<4;++i) out.push_back(uint8_t((size+1)>>(8*i)));
 out.insert(out.end(),body.begin(),body.end());return out;
}
ei::Bytes wikiMechanicsFloat(float value) {
 uint32_t raw;std::memcpy(&raw,&value,4);ei::Bytes out;
 for(int i=0;i<4;++i) out.push_back(uint8_t(raw>>(8*i)));return out;
}
std::shared_ptr<ei::Database> wikiMechanicsDatabase(float power=42) {
 const auto text=[](const std::string& value){return ei::Bytes(value.begin(),value.end());};
 ei::Bytes rows;
 for(const auto& code:{"arrow","healing","fireball","acid_ray","ARROW","campfire","rick_magic","curse_magic"}) {
  ei::Bytes row;
  const std::array<ei::Bytes,5> fields={text("Authored name"),text(code),wikiMechanicsFloat(power),
   wikiMechanicsFloat(7),wikiMechanicsFloat(float(4*3.141592653589793))};
  for(size_t i=0;i<fields.size();++i) {
   const auto field=wikiMechanicsField(int(i),fields[i]);row.insert(row.end(),field.begin(),field.end());
  }
  const auto entry=wikiMechanicsField(0,row);rows.insert(rows.end(),entry.begin(),entry.end());
 }
 auto db=std::make_shared<ei::Database>();
 db->parseFile(wikiMechanicsField(0,wikiMechanicsField(0,rows)),
  {{"spell_prototypes","SSFFF","name,code,effect,mana,area"}});
 return db;
}
ei::wiki::Catalog wikiMechanicsPages() {
 ei::wiki::Catalog pages;
 pages["spell/arrow"]={"spell/arrow","Spells","Authored fire spell","",{}};
 pages["spell/healing"]={"spell/healing","Spells","Authored healing spell","",{}};
 pages["spell/fireball"]={"spell/fireball","Spells","Custom_Fire [Original]","",{},false};
 // Missing captions use Godot's exact reviewed aliases/generic Spell label;
 // unlisted status does not imply an authored caption is unreadable.
 return pages;
}
}

EI_TEST_CASE(testWikiMechanicsGeneratedPages,"wiki mechanics translated formulas, real examples and live armor rule") {
 ei::GameData source;source.db=wikiMechanicsDatabase();
 CHECK(source.db->table("spell_prototypes").size()==8); // repeated mod code is real input
 ei::wiki::Catalog empty;ei::GameData missing;
 ei::wiki::appendMechanics(empty,missing);CHECK(empty.empty());
 for(const std::string language:{"en","ru","de"}) {
  auto pages=wikiMechanicsPages();
  ei::wiki::appendMechanics(pages,source,{0,language});
  CHECK(pages.size()==12 && !pages.count("mechanics/planning"));
  for(const auto& title:std::array<std::array<const char*,2>,5>{{{"melee","Melee and ranged damage"},
   {"armor","Armor and damage types"},{"magic","Magic and spell construction"},
   {"crafting","Materials and crafting"},{"attributes","Attributes and skills"}}}) {
   const auto& page=pages.at(std::string("mechanics/")+title[0]);
   CHECK(page.category=="Game mechanics" && !page.title.empty() && page.body.size()>300);
   CHECK(page.title==ei::wiki::mechanicsText(title[1],language));
   if(language!="en") CHECK(page.title!=title[1]);
   for(const auto& related:page.related) CHECK(pages.count(related));
  }
  const auto& magic=pages.at("mechanics/magic");
  CHECK(magic.body.find("Authored fire spell")!=std::string::npos);
  CHECK(magic.body.find("Custom_Fire [Original]")!=std::string::npos);
  CHECK(magic.body.find("acid_ray")==std::string::npos && magic.body.find("Authored healing spell")==std::string::npos);
  for(const auto& alias:std::array<std::array<const char*,2>,3>{{{"campfire","Campfire"},{"rick_magic","Destruction"},{"curse_magic","Astral Rift"}}}) {
   const auto& fallback=pages.at(std::string("spell/")+alias[0]);
   CHECK(!fallback.listed && fallback.title==ei::wiki::mechanicsText(alias[1],language));
   CHECK(magic.body.find(fallback.title)!=std::string::npos);
  }
  CHECK(!pages.at("spell/acid_ray").listed && pages.at("spell/acid_ray").title==ei::wiki::mechanicsText("Spell",language));
  CHECK(magic.body.find(ei::wiki::mechanicsText("Power",language)+": 42")!=std::string::npos);
  CHECK(magic.body.find(ei::wiki::mechanicsText("Radius",language)+": 2")!=std::string::npos);
  const auto originalArmor=pages.at("mechanics/armor").body;
  CHECK(originalArmor.find(ei::wiki::mechanicsText("Armor can absorb damage completely.",language))!=std::string::npos);
  ei::wiki::appendMechanics(pages,source,{1,language});
  CHECK(pages.at("mechanics/armor").body!=originalArmor);
  CHECK(pages.at("mechanics/armor").body.find(ei::wiki::mechanicsText("At least 20% of each incoming damage type passes through armor.",language))!=std::string::npos);
  CHECK(pages.at("mechanics/magic").related.size()==6); // rebuild does not duplicate links
 }
 CHECK(ei::wiki::mechanicsText("Attributes and skills","ru")!="Attributes and skills");
 CHECK(ei::wiki::mechanicsText("Armor and damage types","de")!="Armor and damage types");
}

EI_TEST_CASE(testWikiMechanicsCampaignTuning,"wiki examples isolate loaded campaign tuning and changed databases") {
 ei::GameData source;source.db=wikiMechanicsDatabase();source.language="ru";
 const auto live=ei::play::tuning();const auto pages=wikiMechanicsPages();
 const std::array<double,5> hp={25,100,1,2,2},mp={20,50,1,3,3};
 for(size_t i=0;i<5;++i) {
  source.ai["RPG"]["HP Val "+std::to_string(i+1)].numbers={hp[i]};
  source.ai["RPG"]["MP Val "+std::to_string(i+1)].numbers={mp[i]};
 }
 source.ai["RPG"]["BackstabAdd"].numbers={5.5};
 const auto examples=ei::wiki::mechanicsExamples(source,pages);
 CHECK(examples.aim[0]==25 && examples.aim[1]==0 && examples.aim[2]==10);
 CHECK(examples.backstab==5.5f && examples.spells.size()==6);
 CHECK(examples.spells[0].power==42 && examples.spells[0].stamina==7 && near(float(examples.spells[0].radius),2));
 CHECK(examples.pools[0].attribute==15 && examples.pools[0].health==60 && examples.pools[0].stamina==37.5f);
 CHECK(examples.pools[1].attribute==25 && examples.pools[1].health==100 && examples.pools[1].stamina==62.5f);
 CHECK(examples.pools[2].attribute==40 && examples.pools[2].health==160 && examples.pools[2].stamina==100);
 auto peer=source.textView();peer->db=wikiMechanicsDatabase(84);
 peer->ai["RPG"]["HP Val 2"].numbers={200};peer->ai["RPG"]["BackstabAdd"].numbers={2};
 const auto other=ei::wiki::mechanicsExamples(*peer,pages);
 CHECK(other.backstab==2 && other.pools[1].health==200 && other.spells[0].power==84);
 CHECK(ei::wiki::mechanicsExamples(source,pages).pools[1].health==100);
 CHECK(ei::play::tuning().hpVal==live.hpVal && ei::play::tuning().mpVal==live.mpVal && ei::play::tuning().backstabAdd==live.backstabAdd);
}

EI_TEST_CASE(testWikiMechanicsExplicitGrowth,"explicit campaign growth preserves existing live pool calculations") {
 const auto live=ei::play::tuning();
 const ei::play::Tuning defaults;
 for(const auto& golden:WikiMechanicsGrowthValues) {
  const double actual=ei::play::basePoolWithTuning(float(golden.experience),float(golden.attribute),defaults,golden.mana);
  CHECK(std::abs(actual-golden.value)<=1e-5*std::max(1.0,std::abs(golden.value)));
 }
 for(float experience:{-5.f,0.f,1.f,50.f,200.f,1200.f}) for(float attribute:{15.f,25.f,40.f}) for(bool mana:{false,true})
  CHECK(near(ei::play::basePoolWithTuning(experience,attribute,live,mana),ei::play::basePool(experience,attribute,mana)));
 auto other=live;other.hpVal={25,100,1,2,2};
 CHECK(ei::play::basePoolWithTuning(0,25,other)==100 && ei::play::basePoolWithTuning(2,25,other)==200);
 CHECK(ei::play::tuning().hpVal==live.hpVal && ei::play::tuning().mpVal==live.mpVal);
}

EI_TEST_CASE(testWikiMechanicsOriginalExamples,"wiki optional installed campaign mechanics example vectors") {
 // These optional vectors are compared with godot_wiki_mechanics.gd's live
 // oracle by the registered Python regression. No original tables enter Git.
 const char* base=std::getenv("EI_WIKI_MECHANICS_ROOT");
 const char* astral=std::getenv("EI_WIKI_MECHANICS_ASTRAL_ROOT");
 std::ostringstream vectors;vectors<<std::setprecision(12);
 struct WikiMechanicsRestoreTuning {
  ei::play::Tuning previous=ei::play::tuning();
  ~WikiMechanicsRestoreTuning(){ei::play::setTuning(previous);}
 } restore;
 for(const auto& root:std::array<std::pair<const char*,const char*>,2>{{{"cursed_lands",base},{"lost_in_astral",astral}}}) {
  if(!root.second || !*root.second) continue;
  ei::GameData source;std::string error;CHECK(source.open(root.second,&error));CHECK(source.db);
  if(!source.db) continue;
  const auto pages=ei::wiki::build(source,{});
  const auto examples=ei::wiki::mechanicsExamples(source,pages);
  vectors<<"WIKI_MECHANICS_AIM "<<root.first<<' '<<examples.aim[0]<<' '<<examples.aim[1]<<' '<<examples.aim[2]<<'\n';
  vectors<<"WIKI_MECHANICS_BACKSTAB "<<root.first<<' '<<examples.backstab<<'\n';
  for(const auto& pool:examples.pools)
   vectors<<"WIKI_MECHANICS_POOL "<<root.first<<' '<<pool.attribute<<' '<<pool.health<<' '<<pool.stamina<<'\n';
  for(const auto& spell:examples.spells)
   vectors<<"WIKI_MECHANICS_SPELL "<<root.first<<' '<<spell.key.substr(6)<<' '<<spell.power<<' '<<spell.stamina<<' '<<spell.radius<<'\n';
  const auto values=ei::play::tuningFrom(source.ai);
  for(float experience:{-5.f,0.f,1.f,50.f,200.f,1200.f}) for(float attribute:{15.f,25.f,40.f}) for(bool mana:{false,true})
   vectors<<"WIKI_MECHANICS_GROWTH "<<root.first<<' '<<experience<<','<<attribute<<','<<int(mana)<<' '
    <<ei::play::basePoolWithTuning(experience,attribute,values,mana)<<'\n';
 }
 std::printf("%s",vectors.str().c_str());
 if(const char* output=std::getenv("EI_WIKI_MECHANICS_NATIVE_OUTPUT");output && *output) {
  std::ofstream file(output);CHECK(file.is_open());file<<vectors.str();CHECK(file.good());
 }
}
