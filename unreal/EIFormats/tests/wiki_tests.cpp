#include "../EIFormats_wiki.h"
#include "../EIFormats_wikireference.h"
#include "ei_test.h"
#include <cstring>

namespace {
void wikiTest32(ei::Bytes& B, uint32_t N) { for (int I=0;I<4;++I) B.push_back(uint8_t(N>>(I*8))); }
ei::Bytes wikiTestArchive(const std::vector<std::pair<std::string,std::string>>& Files) {
 ei::Bytes B; wikiTest32(B,ei::ResArchive::MAGIC); wikiTest32(B,uint32_t(Files.size())); wikiTest32(B,0); wikiTest32(B,0);
 std::vector<uint32_t> Offsets;
 for (const auto& F:Files) { Offsets.push_back(uint32_t(B.size())); B.insert(B.end(),F.second.begin(),F.second.end()); }
 const uint32_t Table=uint32_t(B.size()); std::string Names;
 for (size_t I=0;I<Files.size();++I) {
  wikiTest32(B,0); wikiTest32(B,uint32_t(Files[I].second.size())); wikiTest32(B,Offsets[I]); wikiTest32(B,0);
  B.push_back(uint8_t(Files[I].first.size())); B.push_back(uint8_t(Files[I].first.size()>>8)); wikiTest32(B,uint32_t(Names.size())); Names+=Files[I].first;
 }
 B.insert(B.end(),Names.begin(),Names.end()); const uint32_t N=uint32_t(Names.size());
 std::memcpy(B.data()+8,&Table,4); std::memcpy(B.data()+12,&N,4); return B;
}
}

EI_TEST_CASE(testWikiArchiveCatalog,"wiki local archive articles and related quests") {
 ei::GameData G;
 CHECK(ei::wiki::build(G,{}).empty());
 G.db=std::make_shared<ei::Database>(); G.codePage=1252;
 G.texts=ei::ResArchive::fromBytes(wikiTestArchive({
  {"pers elder","The elder\r\nThe village leader."},
  {"allod gipat","Gipath\nAn island in the Astral."},
  {"quest q1","Lost ring\nRecover the ring."},
  {"pers unnamed",""},
  {"pers internal","Gipat_High_Prototype"},
  {"pers placeholder","[Must be, but need no translation]"},
  {"zone gz1g","The ruins\nAn abandoned settlement."},
  {"map.txt","#zones\ngz1g zone1\n#res\nzone1 zone1\n"}
 }));
 const auto Pages=ei::wiki::build(G,{});
 // Characters are authored lore records; pers also holds editor prototypes.
 CHECK(!Pages.count("character/elder"));
 CHECK(Pages.at("allod/gipat").title=="Gipath" && Pages.at("allod/gipat").body=="An island in the Astral.");
 CHECK(Pages.at("allod/gipat").category=="Allods");
 CHECK(Pages.at("quest/q1").title=="Lost ring");
 CHECK(!Pages.count("character/unnamed"));
 CHECK(!Pages.count("character/internal") && !Pages.count("character/placeholder"));
 // A changed edition or mod owns the prose; no bundled base-game fallback.
 G.texts=ei::ResArchive::fromBytes(wikiTestArchive({{"allod gipat","The_Custom_Island\nMod biography."}}));
 const auto Mod=ei::wiki::build(G,{});
 CHECK(Mod.size()==1 && Mod.at("allod/gipat").title=="The_Custom_Island" && Mod.at("allod/gipat").body=="Mod biography.");
}

EI_TEST_CASE(testWikiQuestItemPlaceholders,"wiki exact original quest item placeholders") {
 ei::GameData G; G.db=std::make_shared<ei::Database>(); G.codePage=1252;
 auto Node=[](const ei::Bytes& Body) { ei::Bytes B{0,uint8_t(Body.size()*2)}; B.insert(B.end(),Body.begin(),Body.end());return B; };
 auto Row=[&](const std::string& Name) {ei::Bytes B(Name.begin(),Name.end());B.push_back(0);return Node(Node(B));};
 ei::Bytes Rows=Row("voodoowand"), Horn=Row("dragonwand"); Rows.insert(Rows.end(),Horn.begin(),Horn.end());
 const auto Unnamed=Row("gipat high prototype"); Rows.insert(Rows.end(),Unnamed.begin(),Unnamed.end());
 G.db->parseFile(Node(Node(Rows)),{{"quest_items","S","name"}});
 CHECK(G.db->table("quest_items").size()==3);
 G.remakeText=[](const std::string& Key){return "Localized "+Key;};
 G.texts=ei::ResArchive::fromBytes(wikiTestArchive({
  {"questitem voodoowand","[Must be, but need no translation]\nOriginal doll description."},
  {"questitem dragonwand","The_Custom_Horn\nModded horn."},
  {"instr gipat_high_prototype","Gipat_High_Prototype\nGipat_High_Prototype"},
  {"string item_quest","Quest object"}
 }));
 auto Pages=ei::wiki::build(G,{});
 CHECK(Pages.at("item/voodoowand").title=="Localized Doll");
 CHECK(Pages.at("item/voodoowand").body=="Original doll description.");
 CHECK(Pages.at("item/dragonwand").title=="The_Custom_Horn" && Pages.at("item/dragonwand").listed);
 CHECK(Pages.at("item/gipat high prototype").title=="Localized Quest object (variant 1)");
 CHECK(!Pages.at("item/gipat high prototype").listed);
 G.texts=ei::ResArchive::fromBytes(wikiTestArchive({
  {"questitem voodoowand","[Custom doll]"},
  {"questitem dragonwand","[Must be, but needs no translation]"},
  {"questitem gipat_high_prototype","The_Mod_Armour"},
  {"instr gipat_high_prototype","Gipat_High_Prototype"}
 }));
 Pages=ei::wiki::build(G,{});
 CHECK(Pages.at("item/voodoowand").title=="[Custom doll]");
 CHECK(Pages.at("item/dragonwand").title=="Localized Horn");
 CHECK(Pages.at("item/gipat high prototype").title=="The_Mod_Armour" && Pages.at("item/gipat high prototype").listed);
}

EI_TEST_CASE(testWikiContextKeys,"wiki canonical inventory context keys") {
 CHECK(ei::wiki::itemKey("bp:sword.iron")=="item/sword");
 CHECK(ei::wiki::itemKey("sword.iron@20")=="item/sword");
 CHECK(ei::wiki::itemKey("spell:heal{effect=2}")=="spell/heal");
 CHECK(ei::wiki::itemKey("keystone:fireball")=="spell/fireball");
 CHECK(ei::wiki::itemKey("rune:effect2")=="rune/effect2");
 CHECK(ei::wiki::itemKey("material.iron")=="material/iron");
}

EI_TEST_CASE(testWikiSourceFingerprint,"wiki source SHA256 without platform crypto") {
 CHECK(ei::wiki::fingerprint("")=="e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
 CHECK(ei::wiki::fingerprint("abc")=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
 CHECK(ei::wiki::fingerprint("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")=="248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
 CHECK(ei::wiki::fingerprint(std::string(1000000,'a'))=="cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
 CHECK(ei::wiki::fingerprint(std::string("a\0b",3))=="59b271ae1bbcb1d31d41929817f4b16fb439eb4f31520b5ad1d5ce98920a7138");
}


EI_TEST_CASE(testWikiReferenceTextView,"wiki text views leave the live archive and peers unchanged") {
 ei::GameData Original;
 Original.root="reference root with spaces"; Original.codePage=1252; Original.language="de";
 Original.db=std::make_shared<ei::Database>(); Original.ai["RPG"]["Value"].numbers={17};
 Original.remakeText=[](const std::string& S){return "translated "+S;};
 Original.texts=ei::ResArchive::fromBytes(wikiTestArchive({{"allod gipat","Original\r\n body \n"},{"pers hero","Original hero"}}));
 const auto* Archive=Original.texts.get();
 const std::string Raw=Original.text("allod gipat");
 auto First=Original.textView([](const std::string& Key,const std::string& Source){return Key=="allod gipat"?"Localized\nReference body.":Source;});
 auto Second=Original.textView([](const std::string& Key,const std::string& Source){return Key=="allod gipat"?"Other language\nOther body.":Source;});
 CHECK(!First->texts && First->textArchive()==Archive && Original.texts.get()==Archive);
 CHECK(First->root==Original.root && First->db==Original.db && First->codePage==1252 && First->language=="de");
 CHECK(First->aiValue("RPG","Value",0)==17 && First->remake("Item")=="translated Item");
 CHECK(First->text("ALLOD GIPAT")=="Localized\nReference body.");
 CHECK(Second->text("allod gipat")=="Other language\nOther body.");
 CHECK(Original.text("allod gipat")==Raw && Raw=="Original\n body \n");
 auto Nested=First->textView([](const std::string&,const std::string& Text){return Text+" nested";});
 CHECK(Nested->text("allod gipat")=="Localized\nReference body. nested");
 CHECK(Original.text("allod gipat")==Raw);
 Nested.reset();
 const auto Pages=ei::wiki::build(*First,{});
 CHECK(Pages.at("allod/gipat").title=="Localized" && Pages.at("allod/gipat").body=="Reference body.");
 CHECK(Original.text("allod gipat")==Raw && First->text("pers hero")=="Original hero");
 First.reset(); Second.reset();
 CHECK(Original.texts.get()==Archive && Original.text("allod gipat")==Raw);
}

EI_TEST_CASE(testWikiReferenceSourcePolicies,"wiki reference exact fingerprints, editions and MQ fallback") {
 ei::wiki::ReferenceTexts Texts;
 const std::string Raw="Original quest\n body \n";
 Texts.quests["quest sample"]={{{"en","English quest"},{"ru","Russian quest"},{"de","German quest"}},{ei::wiki::fingerprint(Raw)}};
 int Fallbacks=0;
 auto Fallback=[&](const std::string& Key){++Fallbacks;return Key=="quest sample"?Raw:std::string();};
 for(const auto& Language:{"en","ru","de"}) {
  const auto Expected=Texts.quests["quest sample"].languages[Language];
  CHECK(Texts.resolve("QUEST SAMPLE",Raw,"cursed_lands",Language,Fallback)==Expected);
  CHECK(Texts.resolve("quest sample","","cursed_lands",Language,Fallback)==Expected);
 }
 CHECK(Fallbacks==3);
 CHECK(Texts.resolve("quest sample",Raw+" ","cursed_lands","ru",Fallback)==Raw+" ");
 CHECK(Texts.resolve("quest sample","Original quest\n body\n","cursed_lands","ru",Fallback)=="Original quest\n body\n");
 CHECK(Texts.resolve("quest sample",Raw,"other edition","ru",Fallback)==Raw);
 CHECK(Texts.resolve("quest unknown","","cursed_lands","ru",Fallback).empty() && Fallbacks==3);
 Texts.references["unit sample"]={ei::wiki::fingerprint(Raw),"English reference","German reference"};
 CHECK(Texts.resolve("unit sample",Raw,"lost_in_astral","en")=="English reference");
 CHECK(Texts.resolve("unit sample",Raw,"lost_in_astral","de")=="German reference");
 CHECK(Texts.resolve("unit sample",Raw,"lost_in_astral","ru")==Raw);
 CHECK(Texts.resolve("unit sample",Raw+" ","lost_in_astral","de")==Raw+" ");
 CHECK(Texts.resolve("unit sample",Raw,"cursed_lands","de")==Raw);
 Texts.worlds["zone sample"]={{{"en","English world"},{"ru",Raw},{"de","German world"}},Raw};
 CHECK(Texts.resolve("zone sample",Raw,"lost_in_astral","de")=="German world");
 CHECK(Texts.resolve("zone sample",Raw+" ","lost_in_astral","de")==Raw+" ");
 // Reference cache translations precede the world lookup, as WikiSource.read.
 Texts.references["zone sample"]={ei::wiki::fingerprint(Raw),"Reference first","Referenz zuerst"};
 CHECK(Texts.resolve("zone sample",Raw,"lost_in_astral","en")=="Reference first");
}
