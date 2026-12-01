#include "../EIFormats_wikiplan.h"
#include "../EIFormats_wikireferencesource.h"
#include "../EIFormats_astralpatch.h"
#include "../EIFormats_wikivariants.h"
#include "../EIFormats_wikireference.h"
#include "ei_test.h"
#include "wikiplan_golden.h"
#include "wikiplan_reference_text.h"
#include <cstdlib>
#include <limits>
#include <cctype>

namespace {
bool planTestNumber(double actual,double expected,double tolerance=1e-10){return std::isfinite(actual)&&std::abs(actual-expected)<=std::max(tolerance,std::abs(expected)*tolerance);}
}
EI_TEST_CASE(testWikiPlanBoundsAndSafeRejection,"wiki plan bounded typed imports reject malformed source crash cases") {
 namespace p=ei::wiki::plan;using V=p::Value;
 auto value=p::document(p::blank("cursed_lands"));CHECK(p::validate(value).has_value());
 value["v"]=true;CHECK(!p::validate(value));value["v"]=1;
 value["strength"]=std::numeric_limits<double>::infinity();CHECK(!p::validate(value));
 value["strength"]=std::numeric_limits<double>::quiet_NaN();CHECK(!p::validate(value));
 value["strength"]=25;value["skills"]["melee"]=false;CHECK(!p::validate(value));
 bool called=false;auto parser=[&](std::string_view)->std::optional<V>{called=true;return {};};
 for(const std::string& input:std::vector<std::string>{"a"," ","abc=","abc+","abc/",std::string(24001,'a')}){called=false;CHECK(!p::decode(input,parser)&&!called);}
 CHECK(p::slotType("weapon128")=="weapon"&&p::slotType("123").empty()&&p::slotType("helm")=="helm");
 auto plan=p::blank("lost_in_astral");plan.entries.resize(33);CHECK(p::encode(plan).empty());
 ei::GameData game;ei::wiki::Catalog pages;CHECK(!p::assignSlot(game,pages,plan,-1,"weapon1"));
 auto original=p::document(plan);CHECK(!p::assignSlot(game,pages,plan,0,"spell1")&&p::document(plan)==original);
 // Imported URLs and native page keys coexist; source documents stay intact.
 pages["item/stone axe"]={};pages["material/bronze"]={};CHECK(p::articleKey(pages,"item/stone%20axe")=="item/stone axe");CHECK(p::articleKey(pages,"item/material.bronze")=="material/bronze");
 pages["spell/arrow"]={};auto loadout=p::blank("cursed_lands");
 for(int index=0;index<9;++index){p::Entry row;row.key="spell/arrow";p::autoSlot(game,pages,loadout,row);CHECK(row.slot&&*row.slot==(index<8?"spell"+std::to_string(index+1):std::string()));loadout.entries.push_back(row);}
}
EI_TEST_CASE(testWikiPlanOriginalCapture,"wiki plan replays every actual six-context codec slot and total case") {
 namespace p=ei::wiki::plan;using V=p::Value;size_t validationCount=0,decodeCount=0,assignmentCount=0,totalCount=0;
 for(const auto& [name,capture]:wikiPlanGolden::Contexts){const std::string context=name;int before=g_failures;
  for(const auto& test:capture.get("validation").array()){
   const auto actual=p::validate(test.get("input"));const auto& expected=test.get("clean");CHECK(bool(actual)==!expected.empty());
   if(actual){CHECK(p::document(*actual)==expected);CHECK(p::encode(*actual)==test.get("encoded").text());if(test.has("url"))CHECK(p::url(*actual,context.substr(context.find(':')+1))==test.get("url").text());}
   ++validationCount;if(before!=g_failures){std::printf("  Plan validation mismatch %s %s\n",name,test.get("name").text().c_str());before=g_failures;}
  }
  const auto reader=[&](std::string_view text)->std::optional<V>{const auto& mapping=capture.get("json_reader");auto found=mapping.object().find(std::string(text));return found==mapping.object().end()?std::optional<V>():std::optional<V>(found->second);};
  for(const auto& test:capture.get("decode").array()){auto decoded=p::decode(test.get("text").text(),reader);CHECK(bool(decoded)==!test.get("clean").empty());if(decoded)CHECK(p::document(*decoded)==test.get("clean"));++decodeCount;}
  for(const auto& test:capture.get("slots").array())CHECK(p::slotType(test.get("slot").text())==test.get("type").text());
  if(!std::getenv("EI_WIKI_PLAN_ORIGINAL"))continue;
  const auto at=context.find(':');const auto campaign=context.substr(0,at),language=context.substr(at+1);std::string locale=language;for(char& c:locale)c=char(std::toupper(static_cast<unsigned char>(c)));
  const auto variable=campaign=="lost_in_astral"?std::string("EI_WIKI_VARIANTS_ASTRAL_ROOT"):"EI_WIKI_VARIANTS_BASE_"+locale;const char* root=std::getenv(variable.c_str());CHECK(root&&*root);if(!root)continue;
  ei::GameData owner;owner.root=root;owner.language=language;owner.texts=ei::ResArchive::open(owner.findFile("res/texts.res"));owner.database=ei::ResArchive::open(owner.findFile("res/database.res"));CHECK(owner.texts&&owner.database);if(!owner.texts||!owner.database)continue;
  owner.codePage=ei::text::detectCodePage(*owner.texts);owner.officialAstral=campaign=="lost_in_astral";if(owner.officialAstral)owner.database->entryFilter=[](const std::string& name,const ei::Bytes& bytes){return ei::astral::databaseEntry(name,bytes);};
  owner.remakeText=[language](const std::string& key){return key=="Page unavailable"?std::string(wikiPlanReference::Unavailable[language=="ru"?1:language=="de"?2:0]):key;};
  const auto policy=std::make_shared<ei::wiki::ReferenceTexts>();for(const auto& row:wikiPlanReference::Records)policy->references.emplace(row.key,ei::wiki::ReferenceTexts::Astral{row.sha,row.en,row.de});
  owner.db=std::make_shared<ei::Database>(ei::Database::load(*owner.database));owner.ai=ei::reg::parse(owner.readFile("config/ai.reg"));const auto live=owner.db;const auto quests=live->table("quest_items").size();const auto tuning=ei::play::tuning();auto game=ei::wiki::referenceSource(owner,[policy,campaign,language](const std::string& key,const std::string& raw){return policy->resolve(key,raw,campaign,language);});auto pages=ei::wiki::build(*game,{});
  auto initial=p::validate(capture.get("assignments").array()[0].get("before"));CHECK(initial);auto automatic=p::blank(campaign);
  if(initial)for(const auto& expected:initial->entries){auto row=expected;p::autoSlot(*game,pages,automatic,row);CHECK(row.slot==expected.slot);automatic.entries.push_back(std::move(row));}
  for(const auto& test:capture.get("assignments").array()){
   auto plan=p::validate(test.get("before"));CHECK(plan);if(!plan)continue;CHECK(p::assignSlot(*game,pages,*plan,int(test.get("index").integer()),test.get("slot").text())==test.get("accepted").boolean());CHECK(p::document(*plan)==test.get("after"));++assignmentCount;
  }
  for(const auto& test:capture.get("totals").array()){
   auto plan=p::validate(test.get("plan"));CHECK(plan);if(!plan)continue;const auto actual=p::totals(*game,pages,*plan);const auto& expected=test.get("totals");
   CHECK(planTestNumber(actual.weight,expected.get("weight").number(),3e-7));CHECK(planTestNumber(actual.health,expected.get("health").number()));CHECK(planTestNumber(actual.stamina,expected.get("stamina").number()));
   CHECK(actual.value==expected.get("value").integer()&&actual.construction==expected.get("construction").integer()&&actual.training==expected.get("training").integer()&&actual.capacity==expected.get("capacity").integer());
   CHECK(actual.rows.size()==expected.get("rows").array().size());for(size_t i=0;i<actual.rows.size()&&i<expected.get("rows").array().size();++i){const auto& row=actual.rows[i];const auto& want=expected.get("rows").array()[i];CHECK(row.key==want.get("key").text()&&row.count==want.get("count").integer()&&row.valid==want.get("valid").boolean()&&row.ready==want.get("ready").boolean());if(row.title!=want.get("title").text())std::printf("  Caption %s %s: [%s] versus [%s]\n",name,row.key.c_str(),row.title.c_str(),want.get("title").text().c_str());CHECK(row.title==want.get("title").text());}
   CHECK(actual.materials.size()==expected.get("materials").object().size());for(const auto& material:actual.materials){const auto& want=expected.get("materials").get(material.key);CHECK(!want.empty()&&material.count==want.get("count").integer()&&material.title==want.get("title").text());}
   ++totalCount;if(before!=g_failures){std::printf("  Plan totals mismatch %s %s\n",name,test.get("name").text().c_str());before=g_failures;}
  }
  CHECK(owner.db==live&&live->table("quest_items").size()==quests&&ei::play::tuning().hpVal==tuning.hpVal&&ei::play::tuning().mpVal==tuning.mpVal);
 }
 CHECK(wikiPlanGolden::Contexts.size()==6&&validationCount==204&&decodeCount==72);
 if(std::getenv("EI_WIKI_PLAN_ORIGINAL"))CHECK(assignmentCount==42&&totalCount==18);
}

EI_TEST_CASE(testWikiPlanOversizedLinkIsRefused,"AUD-6bd9588: a plan past the link budget has no link, not one with an empty build") {
 namespace p=ei::wiki::plan;
 auto plan=p::blank("cursed_lands");
 p::Entry row;row.key="item/"+std::string(400,'a');row.variant=std::string(400,'b');row.count=1;
 plan.entries.push_back(row);
 // One long entry fits: its link carries the build.
 const auto one=p::url(plan,"en");
 CHECK(!p::encode(plan).empty());
 CHECK(one.size()>one.find("#build=")+7);
 // Thirty-two of them pass the entry limit but not the payload budget: the encoder gives nothing, so no link.
 for(int i=1;i<p::Limit;++i){row.key="item/"+std::string(400,char('a'+i%26));plan.entries.push_back(row);}
 CHECK(p::encode(plan).empty());
 CHECK(p::url(plan,"en").empty());  // before: ".../#build=" with nothing after it, copied as a success
}
