#include "../EIFormats_wikinavigation.h"
#include "ei_test.h"
#include <limits>

EI_TEST_CASE(testWikiNavigationFilters,"wiki category links reset query and real item subfilters") {
 using namespace ei::wiki::browse;
 CHECK(categories().size()==13 && itemTypes().size()==20);
 Filter state;state.query="sword";
 CHECK(!state.selectSubcategory("weapon_sword"));
 CHECK(state.selectCategory("Items") && state.query=="sword");
 CHECK(state.selectSubcategory("weapon_sword"));
 CHECK(!state.selectSubcategory("invented") && state.subcategory=="weapon_sword");
 CHECK(state.follow(route("wiki://category/Game%20mechanics")));
 CHECK(state.category=="Game mechanics" && state.subcategory.empty() && state.query.empty());
 CHECK(!state.selectCategory("invented") && state.category=="Game mechanics");
 CHECK(subcategory({"armors","leggings"})=="armor_leggins");
 CHECK(subcategory({"armors","gloves"})=="armor_gloves");
 for(int type=0;type<7;++type)CHECK(subcategory({"weapons","",type})==itemTypes()[size_t(type)+1].id);
 CHECK(subcategory({"weapons","",7})=="other");
 CHECK(subcategory({"quest_items"})=="quest" && subcategory({"loot_items"})=="loot");
 CHECK(subcategory({"quick_items","",-1,true})=="wand");
 CHECK(subcategory({"quick_items"})=="potion" && subcategory({})=="other");
}

EI_TEST_CASE(testWikiNavigationRoutes,"wiki safe internal routes and one-time variant decoding") {
 using namespace ei::wiki::browse;
 const auto item=route("wiki://item/stone%20axe?version=stone%20axe.rock%7Cfire%7Be1%7D");
 CHECK(item.key=="item/stone%20axe" && item.variant=="stone axe.rock|fire{e1}");
 CHECK(route("mechanics/armor").key=="mechanics/armor");
 for(const char* unsafe:{"https://example.com","wiki://a/../b","wiki://item/a[b]","wiki://a\\b","wiki://a b","wiki://a?version=x&other=y","wiki://a?oops=x"})CHECK(route(unsafe).key.empty());
 CHECK(route("item/test?version=%2520").variant=="%20");
 CHECK(uriDecode(uriEncode("a b|fire{e1};+%"))=="a b|fire{e1};+%");
 CHECK(uriDecode("%xx%2")=="%xx%2");
}

EI_TEST_CASE(testWikiNavigationHistory,"wiki history preserves scroll variants bounded branches and reload") {
 using namespace ei::wiki::browse;
 History history;
 CHECK(!history.current() && !history.back() && !history.forward());
 CHECK(history.navigate("home","",0)->key=="home");
 history.navigate("item/axe","axe.rock",120);
 history.navigate("mechanics/armor","",640);
 CHECK(history.step(-1,31)->variant=="axe.rock" && history.current()->scroll==640);
 CHECK(history.step(-1,650)->key=="home" && history.current()->scroll==120);
 CHECK(history.step(1,140)->key=="item/axe" && history.current()->scroll==650);
 // Same-page reload/variant selection preserves its scroll and forward branch.
 history.navigate("item/axe","axe.bronze",675);
 CHECK(history.size()==3 && history.forward() && history.current()->scroll==675);
 history.navigate("spell/fire","fire{e1}",680);
 CHECK(history.size()==3 && !history.forward());
 CHECK(history.step(-1,15)->variant=="axe.bronze");
 CHECK(!history.step(5,0));
 for(int i=0;i<140;++i)history.navigate("quest/"+std::to_string(i),"",i);
 CHECK(history.size()==100 && history.current()->key=="quest/139");
 int count=0;while(history.step(-1,0))++count;CHECK(count==99);
 history.navigate("home","",std::numeric_limits<double>::quiet_NaN());
 CHECK(history.size()==2 && history.step(-1,0)->scroll==0);
 history.clear();CHECK(!history.current() && history.size()==0);
}

EI_TEST_CASE(testWikiHistoryKeepsEachVisitsMark,"wiki history keeps a map mark with its own visit (PAR-6515777)") {
 using namespace ei::wiki::browse;
 History history;
 history.navigate("creature/a","",0);
 history.navigate("map/m","",0);history.mark("a");
 history.navigate("item/x","",0);history.mark("");
 history.navigate("map/m","",0);history.mark("");
 CHECK(history.current()->highlight.empty());
 history.step(-1,0);
 const Visit* first=history.step(-1,0);
 CHECK(first && first->key=="map/m" && first->highlight=="a");
}
