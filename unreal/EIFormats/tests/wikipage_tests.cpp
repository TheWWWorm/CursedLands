#include "../EIFormats_wikipage.h"
#include "ei_test.h"

namespace {
ei::DbValue wikiPageTestText(const std::string& value){ei::DbValue out;out.kind=ei::DbValue::Kind::String;out.s=value;return out;}
ei::DbValue wikiPageTestNumber(float value){ei::DbValue out;out.kind=ei::DbValue::Kind::Number;out.n=value;return out;}
void wikiPageTestGame(ei::GameData& game){
 game.db=std::make_shared<ei::Database>();
 game.db->appendMissing("weapons",{{{"name",wikiPageTestText("axe")},{"type_id",wikiPageTestNumber(1)},{"min_damage",wikiPageTestNumber(10)},{"max_damage",wikiPageTestNumber(5)}}});
 game.db->appendMissing("monster_prototypes",{{{"name",wikiPageTestText("toad")},{"hp",wikiPageTestNumber(38)}}});
}
}

EI_TEST_CASE(testWikiPageReadsArticleHtml,"wiki page: paragraphs, headings, links, bold heads and table rows from WikiCatalog's html") {
 using namespace ei::wiki::page;
 const auto blocks=parseHtml("<figure><object data=\"x\"/><figcaption>3D preview</figcaption></figure><p>Line one<br/>E+</p><h2>Head &amp; more</h2>"
  "<p><a href=\"wiki://map/gz1g\">Ruins</a>, then</p><table data-columns=\"2\"><tr><th>Property</th><th>Value</th></tr><tr><td>Island</td><td><a href=\"wiki://allod/gipat\">Gipath</a></td></tr></table>");
 CHECK(blocks.size()==4);
 // The figure is the preview's; a <br/> is a line of its own: the old reader lost the "E+" line.
 CHECK(blocks[0].kind==Block::Kind::Paragraph && blocks[0].runs.size()==3 && blocks[0].runs[1].text=="\n" && blocks[0].runs[2].text=="E+");
 CHECK(blocks[1].kind==Block::Kind::Heading && blocks[1].runs[0].text=="Head & more");
 CHECK(blocks[2].runs[0].link=="wiki://map/gz1g" && blocks[2].runs[1].text==", then");
 CHECK(blocks[3].kind==Block::Kind::Table && blocks[3].columns==2 && blocks[3].rows.size()==2);
 CHECK(blocks[3].rows[0][0][0].bold && !blocks[3].rows[1][0][0].bold);
 CHECK(blocks[3].rows[1][1][0].link=="wiki://allod/gipat");
}

EI_TEST_CASE(testWikiPageNaturalOrderIsGodots,"wiki page: naturalnocasecmp_to compares upper cases, so Cyrillic yo sorts before a") {
 using namespace ei::wiki::page;
 CHECK(naturalCompare("item 2","item 10")<0);
 CHECK(naturalCompare("ITEM 2","item 02")==0);
 CHECK(naturalCompare("axe","Bow")<0);
 // RU catalog: Godot lists "Тёмно-синий ящер" before "Тайник" (U+0401 < U+0410); a lower-casing compare did not.
 CHECK(naturalCompare("Т\xd1\x91мно-синий ящер","Тайник")<0);
}

EI_TEST_CASE(testWikiPageEqualTitlesKeepGodotsUnstableOrder,"wiki page: SortArray's introsort places equal titles as Godot does") {
 using namespace ei::wiki::page;
 // Twenty equal keys and others: the order Array.sort_custom gives them in Godot 4.7, recorded from the engine.
 std::vector<std::string> keys;
 for(int i=0;i<20;++i)keys.push_back((i%3==0?"b":i%3==1?"a":"c")+std::to_string(i));
 sortLikeGodot(keys,[](const std::string& x,const std::string& y){return x[0]<y[0];});
 const std::vector<std::string> expected={"a19","a16","a13","a10","a7","a4","a1","b6","b9","b3","b12","b15","b18","b0","c5","c8","c11","c2","c14","c17"};
 CHECK(keys==expected);
 std::vector<std::string> more;
 for(int i=0;i<40;++i)more.push_back((i%3==0?"b":i%3==1?"a":"c")+std::to_string(i));
 sortLikeGodot(more,[](const std::string& x,const std::string& y){return x[0]<y[0];});
 const std::vector<std::string> expectedMore={"a19","a22","a16","a25","a13","a28","a10","a31","a7","a34","a4","a37","a1","b30","b33","b27","b36","b24","b21","b39","b0","b3","b6","b9","b12","b15","b18","c14","c26","c11","c29","c23","c8","c32","c17","c5","c35","c2","c38","c20"};
 CHECK(more==expectedMore);
}

EI_TEST_CASE(testWikiPageKeysAreGodotsAndBack,"wiki page: the port's keys map to Godot's and back") {
 using namespace ei::wiki::page;
 CHECK(godotKey("material/iron")=="item/material.iron");
 CHECK(portKey("item/material.iron")=="material/iron");
 CHECK(godotKey("item/battle axe")=="item/battle%20axe");
 CHECK(portKey("item/battle%20axe")=="item/battle axe");
 CHECK(godotKey("spell/arrow%7Be1%7D")=="spell/arrow%7Be1%7D");
 CHECK(portKey("spell/arrow%7Be1%7D")=="spell/arrow%7Be1%7D");
}

EI_TEST_CASE(testWikiPageStringsHaveEveryLanguage,"wiki page: the table holds the page's strings in Russian and German") {
 using namespace ei::wiki::page;
 for(const char* key:{"Copy link","Quest hints","Open constructor","Exits","Quest areas","Creatures","Filter creatures by name…","View location","Load the original scenery for this location.","Map overview","Original location scene","3D preview","Material / version","Connected locations","Authored rewards"}){
  CHECK(text(key,"en")==key);
  CHECK(text(key,"ru")!=key);
  CHECK(text(key,"de")!=key);
 }
}

EI_TEST_CASE(testWikiPageCatalogHasEveryPage,"wiki page: the planning page, recent hints and the catalog's own pages exist") {
 using namespace ei::wiki::page;
 ei::GameData game;wikiPageTestGame(game);
 ei::wiki::cut::Data cut;
 Options options;
 Model model;
 model.rebuild(game,cut,options);
 // The port's old catalog had none of these three pages: its lists came to 1124 against Godot's 1145.
 CHECK(model.has("mechanics/planning"));
 CHECK(model.has("guide/recent"));
 CHECK(model.has("cut/overview"));
 CHECK(model.has("item/axe"));
 CHECK(model.has("creature/toad"));
 const auto page=model.page("creature/toad");
 CHECK(page.html.rfind("<article><h1>",0)==0);
 CHECK(page.html.find("<h2>Difficulty comparison</h2>")!=std::string::npos);
 CHECK(page.preview.kind=="creature");
 CHECK(page.subtitle.find("Health 38")!=std::string::npos);
 const auto mechanics=model.page("mechanics/melee");
 CHECK(mechanics.html.find("Why do my attacks miss?")!=std::string::npos);
 CHECK(mechanics.html.find("<table data-columns=\"2\">")!=std::string::npos);
 const auto blocks=parseHtml(mechanics.html);
 CHECK(plainText(blocks).find("Why do my attacks miss?")!=std::string::npos);
}

EI_TEST_CASE(testWikiPageQuickItemChargeOnce,"wiki page: a quick item's table lists Charge capacity once (PAR-59dfcbd)") {
 using namespace ei::wiki::page;
 ei::GameData game;wikiPageTestGame(game);
 game.db->appendMissing("quick_items",{{{"name",wikiPageTestText("potion")},{"item_id",wikiPageTestNumber(1)}}});
 ei::wiki::cut::Data cut;Options options;Model model;model.rebuild(game,cut,options);
 CHECK(model.has("item/potion"));
 if(!model.has("item/potion"))return;
 const std::string html=model.page("item/potion").html;
 size_t count=0;
 for(auto at=html.find("Charge capacity");at!=std::string::npos;at=html.find("Charge capacity",at+1))++count;
 CHECK(count==1);  // before: 2
}

EI_TEST_CASE(testWikiGuideTeachesTheDevice,"wiki page: a Getting started page teaches the device in use (PAR-4125143)") {
 using namespace ei::wiki::page;
 ei::GameData game;wikiPageTestGame(game);
 ei::wiki::cut::Data cut;
 Options mouse;
 Model byMouse;byMouse.rebuild(game,cut,mouse);
 CHECK(byMouse.has("guide/zt1"));
 if(!byMouse.has("guide/zt1"))return;
 CHECK(byMouse.page("guide/zt1").html.find("Click the ground to move")!=std::string::npos);
 Options pad;pad.device.pad=true;pad.device.stickLeft="LSTICK";pad.device.system="START";
 Model byPad;byPad.rebuild(game,cut,pad);
 const std::string html=byPad.page("guide/zt1").html;
 CHECK(html.find("Move with LSTICK.")!=std::string::npos);  // before: the mouse line
 CHECK(html.find("Click the ground to move")==std::string::npos);
 CHECK(html.find("Open the game wheel with START.")!=std::string::npos);
 Options direct;direct.device.direct=true;direct.device.directKeys="W / A / S / D";
 Model byDirect;byDirect.rebuild(game,cut,direct);
 CHECK(byDirect.page("guide/zt1").html.find("Move with W / A / S / D.")!=std::string::npos);
}
