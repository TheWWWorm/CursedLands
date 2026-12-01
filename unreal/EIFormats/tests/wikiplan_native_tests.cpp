#include "../EIFormats_wikiplan.h"
#include "../EIFormats_wikireferencesource.h"
#include "../EIFormats_wikireference.h"
#include "../EIFormats_astralpatch.h"
#include "ei_test.h"
#include "wikiplan_reference_text.h"
#include "wikiplan_native_golden.h"
#include <cstdlib>
#include <cctype>

namespace {
bool planNativeNumber(double actual,double expected,double tolerance=1e-10){return std::isfinite(actual)&&std::abs(actual-expected)<=std::max(tolerance,std::abs(expected)*tolerance);}
}
EI_TEST_CASE(testWikiPlanActualArticleHooks,"wiki planner all60actual article-hook loadout workflows preserve source links totals and immutable data") {
 namespace p=ei::wiki::plan;size_t states=0,contexts=0;
 for(const auto& [name,capture]:wikiPlanNativeGolden::Contexts){const std::string context=name;const auto colon=context.find(':');const auto campaign=context.substr(0,colon),language=context.substr(colon+1);
  for(const auto& state:capture.get("states").array()){const auto model=p::validate(state.get("plan"));CHECK(model);if(!model)continue;CHECK(p::document(*model)==state.get("plan"));CHECK(p::encode(*model)==state.get("encoded").text());CHECK(p::url(*model,language)==state.get("url").text());++states;}
  if(!std::getenv("EI_WIKI_PLAN_ORIGINAL"))continue;
  std::string locale=language;for(char& c:locale)c=char(std::toupper(static_cast<unsigned char>(c)));const auto variable=campaign=="lost_in_astral"?std::string("EI_WIKI_VARIANTS_ASTRAL_ROOT"):"EI_WIKI_VARIANTS_BASE_"+locale;const char* root=std::getenv(variable.c_str());CHECK(root&&*root);if(!root)continue;
  ei::GameData owner;owner.root=root;owner.language=language;owner.texts=ei::ResArchive::open(owner.findFile("res/texts.res"));owner.database=ei::ResArchive::open(owner.findFile("res/database.res"));CHECK(owner.texts&&owner.database);if(!owner.texts||!owner.database)continue;
  owner.codePage=ei::text::detectCodePage(*owner.texts);owner.officialAstral=campaign=="lost_in_astral";if(owner.officialAstral)owner.database->entryFilter=[](const std::string& key,const ei::Bytes& bytes){return ei::astral::databaseEntry(key,bytes);};
  owner.remakeText=[language](const std::string& key){return key=="Page unavailable"?std::string(wikiPlanReference::Unavailable[language=="ru"?1:language=="de"?2:0]):key;};const auto policy=std::make_shared<ei::wiki::ReferenceTexts>();for(const auto& row:wikiPlanReference::Records)policy->references.emplace(row.key,ei::wiki::ReferenceTexts::Astral{row.sha,row.en,row.de});
  owner.db=std::make_shared<ei::Database>(ei::Database::load(*owner.database));owner.ai=ei::reg::parse(owner.readFile("config/ai.reg"));const auto database=owner.db;const auto quests=database->table("quest_items").size();const auto tuning=ei::play::tuning();auto game=ei::wiki::referenceSource(owner,[policy,campaign,language](const std::string& key,const std::string& raw){return policy->resolve(key,raw,campaign,language);});const auto pages=ei::wiki::build(*game,{});
  for(const auto& state:capture.get("states").array()){const auto model=p::validate(state.get("plan"));if(!model)continue;int before=g_failures;const auto actual=p::totals(*game,pages,*model);const auto& expected=state.get("totals");
   CHECK(planNativeNumber(actual.health,expected.get("health").number()));CHECK(planNativeNumber(actual.stamina,expected.get("stamina").number()));CHECK(planNativeNumber(actual.weight,expected.get("weight").number(),3e-7));
   CHECK(actual.value==expected.get("value").integer());CHECK(actual.construction==expected.get("construction").integer());CHECK(actual.training==expected.get("training").integer());CHECK(actual.capacity==expected.get("capacity").integer());
   CHECK(actual.rows.size()==expected.get("rows").array().size());for(size_t i=0;i<actual.rows.size()&&i<expected.get("rows").array().size();++i){const auto& row=actual.rows[i];const auto& wanted=expected.get("rows").array()[i];CHECK(row.key==wanted.get("key").text()&&row.title==wanted.get("title").text()&&row.count==wanted.get("count").integer()&&row.valid==wanted.get("valid").boolean()&&row.ready==wanted.get("ready").boolean());}
   CHECK(actual.materials.size()==expected.get("materials").object().size());for(const auto& material:actual.materials){const auto& wanted=expected.get("materials").get(material.key);CHECK(!wanted.empty()&&material.title==wanted.get("title").text()&&material.count==wanted.get("count").integer());}
   if(before!=g_failures)std::printf("  Native planner source mismatch %s %s\n",name,state.get("name").text().c_str());
  }
  CHECK(owner.db==database&&database->table("quest_items").size()==quests&&ei::play::tuning().hpVal==tuning.hpVal&&ei::play::tuning().mpVal==tuning.mpVal);++contexts;
 }
 CHECK(wikiPlanNativeGolden::Contexts.size()==6&&states==60);if(std::getenv("EI_WIKI_PLAN_ORIGINAL"))CHECK(contexts==6);
}
