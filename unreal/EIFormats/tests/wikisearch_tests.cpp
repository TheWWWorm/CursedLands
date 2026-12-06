#include "../EIFormats_wikisearch.h"
#include "ei_test.h"
#include "wikiplansearch_golden.h"
#include <cstdlib>

using ei::wiki::search::Profile;
namespace {
#include "wikisearch_golden.h"
}

EI_TEST_CASE(testWikiSearchUnicode,"wiki search Unicode normalization and codepoint typo distance") {
 using namespace ei::wiki::search;
 CHECK(normalize("GR\303\234N\t Stra\303\237e\r\nCaf\303\251")=="grun strasse cafe");
 CHECK(normalize("\320\247\321\221\321\200\320\275\320\260\321\217")=="\321\207\320\265\321\200\320\275\320\260\321\217");
 CHECK(normalize("a\314\210",Profile::Web)=="a");
 CHECK(normalize("a\314\210",Profile::Godot)=="a\314\210");
 CHECK(normalize("\320\271",Profile::Godot)=="\320\271"); // Cyrillic short i
 CHECK(normalize("\320\271",Profile::Web)=="\320\270");
 CHECK(distance("swrod","sword")==1 && distance("kitten","sitting")==3);
 CHECK(distance("abc","abcdef")==99);
 CHECK(distance("\360\237\230\200x","x",Profile::Godot)==1);
 CHECK(distance("\360\237\230\200x","x",Profile::Web)==2);
 CHECK(normalize(std::string("\xFF",1))=="\357\277\275");
}

EI_TEST_CASE(testWikiSearchRanks,"wiki search exact prefix substring fuzzy and short-word ranking") {
 using namespace ei::wiki::search;
 CHECK(score("sword","Sword")==1000);
 CHECK(score("sword","Sword of stone")==800);
 CHECK(score("sword","Bronze sword")==600);
 CHECK(score("sword","Equipment","a sword is equipped")==100);
 CHECK(score("swrod","Long sword")==70);
 CHECK(score("brnoze swrod","Bronze sword")==40);
 CHECK(score("axe","Axle")==-1 && score("zz","Long sword")==-1);
 CHECK(score("fire\t arrow","Fire arrow")==1000);
 CHECK(score(" ","Anything")==0);
 CHECK(naturalCompare("Rune 2","Rune 10")<0);
}

EI_TEST_CASE(testWikiSearchRanksEqualScore,"wiki search index ranks equal one-row scores for every row (AUD-933d55b)") {
 using namespace ei::wiki::search;
 // The planner's item picker: title and its base-name alias (score's text), one row per catalogue choice, in order.
 const std::vector<std::pair<std::string,std::string>> rows={
  {"Sword","Sword"},{"Sword of stone","Sword"},{"Bronze sword","Sword"},{"Long sword",""},{"Axle",""},
  {"Fire arrow","Fire arrow"},{"Equipment","a sword is equipped"},{"Rune 2",""},{"Rune 10",""},
  {"GR\303\234N Stra\303\237e",""},{"\320\247\321\221\321\200\320\275\320\260\321\217 sword",""},{"Hero",""},{"",""}};
 std::vector<Document> documents;
 for(size_t i=0;i<rows.size();++i)documents.push_back({std::to_string(i),rows[i].first,rows[i].second,"","","",{},true});
 Index index;index.rebuild(documents);
 CHECK(index.size()==rows.size());
 const unsigned long long before=scoreCalls();
 size_t matched=0;
 for(const char* query:{"","s","sw","swo","sword","swrod","brnoze swrod","sword of","fire\t arrow","axe","zz","rune 1","grun","\321\207\320\265\321\200","hero"," "}) {
  const auto ranked=index.ranks(query);
  CHECK(ranked.size()==rows.size());
  for(size_t i=0;i<rows.size();++i){const int expected=score(query,rows[i].first,rows[i].second);CHECK(ranked[i]==expected);matched+=expected>=0;}
 }
 CHECK(matched>20);
 CHECK(scoreCalls()-before==16*rows.size());  // the references above; ranks() itself calls none
}

EI_TEST_CASE(testWikiSearchFiltersAliases,"wiki search real category subfilters aliases and character priority") {
 using namespace ei::wiki::search;
 Index index;index.rebuild({
  {"item/hero","Hero","","Items","weapon_sword","item",{},true},
  {"character/hero","Hero","","Characters","","character",{"Mira","Mercy"},true},
  {"item/sword10","Sword 10","","Items","weapon_sword","item",{},true},
  {"item/sword2","Sword 2","","Items","weapon_sword","item",{},true},
  {"item/boot","Boots","","Items","armor_boots","item",{},true},
  {"item/hidden","Secret sword","","Items","weapon_sword","item",{},false},
  {"spell/arrow{e1}","Fire arrow variant","","Spells","","spell",{},true}
 });
 const auto hero=index.query("hero");CHECK(hero.size()==2 && hero[0].key=="character/hero");
 const auto alias=index.query("Mira");CHECK(alias.size()==1 && alias[0].key=="character/hero" && alias[0].rank==1000);
 const auto swords=index.query("","Items","weapon_sword");
 CHECK(swords.size()==3 && swords[1].key=="item/sword2" && swords[2].key=="item/sword10");
 CHECK(index.query("","Items","armor_boots").size()==1);
 CHECK(index.query("","Spells").empty() && index.query("Secret").empty());
 CHECK(index.subcategories()==std::vector<std::string>({"armor_boots","weapon_sword"}));
 const auto exact=index.query("sword");CHECK(exact.size()==2);
 const auto fuzzy=index.query("swrod");CHECK(fuzzy.size()==2 && fuzzy[0].rank==70);
 index.rebuild({{"item/exact","swrod","","Items","weapon_sword","item",{},true},
  {"item/fuzzy","Sword","","Items","weapon_sword","item",{},true}});
 CHECK(index.query("swrod").size()==1 && index.query("swrod")[0].key=="item/exact");
}

EI_TEST_CASE(testWikiSearchCacheIsolation,"wiki search cached corpus isolation and bounded long-token fuzziness") {
 using namespace ei::wiki::search;
 std::vector<Document> source={{"item/one","Original","Body word","Items","other","item",{},true}};
 Index first,second;first.rebuild(source);second.rebuild(source);
 source[0].title="Modified";first.rebuild(source);
 CHECK(first.query("Modified").size()==1 && second.query("Modified").empty());
 CHECK(first.query("Body").size()==1 && second.query("Original").size()==1);
 std::string title(20000,'a'),query=title;title[10000]='b';query[10001]='b';
 CHECK(score(query,title)==70); // one transposition, without a quadratic fuzzy matrix
 CHECK(first.size()==1 && second.size()==1);
}

EI_TEST_CASE(testWikiSearchActualOracles,"wiki search actual Godot and browser normalization ranking filter oracles") {
 using namespace ei::wiki::search;
 for(const auto& row:WikiNormalizeValues) {
  CHECK(normalize(row.input,Profile::Godot)==row.godot);
  CHECK(normalize(row.input,Profile::Web)==row.web);
 }
 for(const auto& row:WikiScoreValues) {
  CHECK(score(row.query,row.title,row.text,Profile::Godot)==row.godot);
  CHECK(score(row.query,row.title,row.text,Profile::Web)==row.web);
 }
 for(const auto& row:WikiDistanceValues) {
  CHECK(distance(row.left,row.right,Profile::Godot)==row.godot);
  CHECK(distance(row.left,row.right,Profile::Web)==row.web);
 }
 for(const auto& row:WikiNaturalValues)CHECK(naturalCompare(row.left,row.right)==row.comparison);
 Index index;index.rebuild(wikiSearchOracleDocuments());
 for(const auto& row:WikiQueryValues) {
  const auto hits=index.query(row.query,row.category,row.subcategory);
  std::vector<std::string> keys;for(const auto& hit:hits)keys.push_back(hit.key);
  CHECK(keys==row.keys);
 }
}

EI_TEST_CASE(testWikiPlannerBaseNameSearch,"wiki planner original base-name aliases preserve selected captions in all six source contexts") {
 using namespace ei::wiki::search;int lost=0;
 for(const auto& row:WikiPlanSearchVectors) {
  CHECK(score(row.base,row.caption)==row.before);
  CHECK(score(row.base,row.caption,row.base)==row.after);
  // The negative control is the actual old caption-only filter; the native
  // German routed regression independently exposes the missing picker row.
  const char* alias=std::getenv("EI_WIKI_PLANNER_SEARCH_NEGATIVE_CONTROL")?"":row.base;
  CHECK(score(row.base,row.caption,alias)>=0);
  CHECK(score(row.caption,row.caption,alias)==1000);
  CHECK(score("zzzzzzzzzzzzzzzzzzzz",row.caption,alias)<0);
  if(row.before<0)++lost;
 }
 CHECK(lost==1);
}
