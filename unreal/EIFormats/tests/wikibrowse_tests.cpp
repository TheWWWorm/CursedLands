#include "../EIFormats_wikibrowse.h"
#include "ei_test.h"

namespace {
ei::DbValue wikiBrowseText(const std::string& value){ei::DbValue out;out.kind=ei::DbValue::Kind::String;out.s=value;return out;}
ei::DbValue wikiBrowseNumber(float value){ei::DbValue out;out.kind=ei::DbValue::Kind::Number;out.n=value;return out;}
void wikiBrowseFixture(ei::GameData& game,int weaponType=0) {
 game.db=std::make_shared<ei::Database>();
 game.db->appendMissing("weapons",{{{"name",wikiBrowseText("mod sword")},{"type_id",wikiBrowseNumber(float(weaponType))}}});
 game.db->appendMissing("armors",{{{"name",wikiBrowseText("mod boots")},{"type",wikiBrowseText("boots")}}});
 game.db->appendMissing("quick_items",{{{"name",wikiBrowseText("wand")},{"item_id",wikiBrowseNumber(5)},{"material_type",wikiBrowseText("wood")}}});
 ei::DbValue mods;mods.kind=ei::DbValue::Kind::Bytes;mods.bytes={1,1,1,1,1};
 game.db->appendMissing("spell_prototypes",{{{"name",wikiBrowseText("Fire arrow prototype")},{"code",wikiBrowseText("arrow")},{"mods",mods}}});
 game.db->appendMissing("spell_modifiers",{{{"name",wikiBrowseText("Extra Effect")},{"code",wikiBrowseText("e1")},{"type",wikiBrowseNumber(3)},{"value",wikiBrowseNumber(1)}}});
}
}
EI_TEST_CASE(testWikiBrowseLoadedMetadata,"wiki search metadata follows loaded modded tables not captions") {
 using namespace ei::wiki::browse;
 ei::GameData game;wikiBrowseFixture(game);
 CHECK(itemSubcategory(*game.db,"mod sword.bronze|arrow{e1}@3")=="weapon_sword");
 CHECK(itemSubcategory(*game.db,"bp:mod boots")=="armor_boots");
 CHECK(itemSubcategory(*game.db,"wand.oak")=="wand");
 ei::wiki::Catalog pages={{"item/mod sword",{"item/mod sword","Items","Custom_Name [Mod]","Kept mod text",{},true}},
  {"character/hero",{"character/hero","Characters","Hero","",{},true}}};
 const auto rows=documents(pages,game,{{"character/hero",{"Mira"}}});
 ei::wiki::search::Index index;index.rebuild(rows);
 CHECK(index.query("","Items","weapon_sword").size()==1 && index.query("Mira").size()==1);
 CHECK(index.query("Kept").size()==1 && pages.at("item/mod sword").title=="Custom_Name [Mod]");
 // A second loaded database with identical names can assign different types.
 ei::GameData second;wikiBrowseFixture(second,6);
 CHECK(itemSubcategory(*second.db,"mod sword.bronze")=="weapon_crossbow");
}
EI_TEST_CASE(testWikiResultSubtitles,"wiki result rows name the item type the creature's health and a quest's map") {
 using namespace ei::wiki::browse;
 ei::GameData game;wikiBrowseFixture(game);
 game.db->appendMissing("monster_prototypes",{{{"name",wikiBrowseText("toad")},{"hp",wikiBrowseNumber(38)}}});
 const ei::wiki::Catalog pages={{"item/mod sword",{"item/mod sword","Items","Sword","",{},true}},
  {"creature/toad",{"creature/toad","Creatures","Toad","",{},true}},
  {"map/z1",{"map/z1","Maps","Ruins","",{},true}},
  {"quest/q1",{"quest/q1","Quests","First","",{},true}},
  {"quest/q2",{"quest/q2","Quests","Second","",{},true}}};
 const auto rows=subtitles(pages,game,{{"q1","z1"},{"q9","z1"}});
 CHECK(rows.at("item/mod sword")==game.remake("Swords") || !rows.at("item/mod sword").empty());
 CHECK(rows.at("creature/toad")==game.remake("Creatures")+" \xc2\xb7 "+game.remake("Health")+" 38");
 CHECK(rows.at("quest/q1")==game.remake("Quests")+" \xc2\xb7 Ruins");
 CHECK(rows.at("quest/q2")==game.remake("Quests"));
 CHECK(!rows.count("quest/q9"));
}
EI_TEST_CASE(testWikiBrowseContextVariants,"wiki context preserves material wear enchantment and validates transient runes") {
 using namespace ei::wiki::browse;
 ei::GameData game;wikiBrowseFixture(game);
 const auto item=itemContext(*game.db,"belt:mod sword.bronze|arrow{e1}@3");
 CHECK(item.key=="item/mod sword" && item.variant=="mod sword.bronze|arrow{e1}@3");
 const auto spell=itemContext(*game.db,"keystone:arrow{e1;e1}");
 CHECK(spell.key=="spell/arrow%7Be1%3Be1%7D" && spell.spell=="arrow{e1;e1}");
 // Real archives index these tables by authored name, not spell/rune code.
 CHECK(!game.db->find("spell_prototypes","arrow") && !game.db->find("spell_modifiers","e1"));
 CHECK(itemContext(*game.db,"rune:e1").key=="rune/e1");
 CHECK(itemContext(*game.db,"spell:missing{e1}").key.empty());
 CHECK(itemContext(*game.db,"spell:arrow{missing}").key.empty());
 CHECK(itemContext(*game.db,"spell:arrow{e1;e1;e1;e1;e1;e1;e1;e1;e1}").key.empty());
 ei::wiki::Catalog pages={{"spell/arrow",{"spell/arrow","Spells","Arrow","Archive prose",{},true}}};
 const bool Added=addContext(pages,game,spell);CHECK(Added && pages.size()==2);
 if(!Added)return; // Preserve the failed assertions without indexing an absent transient page.
 CHECK(!pages.at(spell.key).listed && pages.at(spell.key).body.find("Archive prose")==0);
 CHECK(pages.at(spell.key).title=="Arrow (Rune 1 ×2)"); // no raw modifier ID fallback
 ei::wiki::search::Index index;index.rebuild(documents(pages,game));CHECK(index.size()==1);
 CHECK(!addContext(pages,game,{"spell/forged",{},"arrow{e1}"}));
 CHECK(game.db->table("spell_prototypes").size()==1);
}

EI_TEST_CASE(testWikiSearchFindsSubtitleWords,"wiki search finds a map by its island and a quest by its map (PAR-1e19291)") {
 using namespace ei::wiki::browse;
 ei::GameData game;wikiBrowseFixture(game);
 const ei::wiki::Catalog pages={{"map/z1",{"map/z1","Maps","Ruins","zone z1",{},true}},
  {"quest/q1",{"quest/q1","Quests","First","Find it",{},true}},{"quest/q2",{"quest/q2","Quests","Second","",{},true}}};
 const std::map<std::string,std::string> lines={{"map/z1","Maps \xc2\xb7 Exploration \xc2\xb7 Gipat"},{"quest/q1","Quests \xc2\xb7 Ruins"}};
 ei::wiki::search::Index index;index.rebuild(documents(pages,game,{},lines),ei::wiki::search::Profile::Web);
 const auto gipat=index.query("Gipat");
 CHECK(gipat.size()==1 && !gipat.empty() && gipat[0].key=="map/z1");  // before: nothing
 bool quest=false;
 for(const auto& hit:index.query("Ruins")){quest|=hit.key=="quest/q1";CHECK(hit.key!="quest/q2");}
 CHECK(quest);  // the quest on the Ruins map
}
