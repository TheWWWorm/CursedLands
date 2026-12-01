#include "../EIFormats_astralpatch.h"
#include "ei_test.h"
#include <cstring>

namespace {
ei::Bytes AstralTestArchive(const std::vector<std::pair<std::string,ei::Bytes>>& files) {
    ei::Bytes out;
    auto u32=[&](uint32_t n){for(int i=0;i<4;++i)out.push_back(uint8_t(n>>(8*i)));};
    auto u16=[&](uint16_t n){out.push_back(uint8_t(n));out.push_back(uint8_t(n>>8));};
    u32(ei::ResArchive::MAGIC);u32(uint32_t(files.size()));u32(0);u32(0);
    std::vector<uint32_t> offsets;
    for(const auto& file:files){offsets.push_back(uint32_t(out.size()));out.insert(out.end(),file.second.begin(),file.second.end());}
    const auto table=uint32_t(out.size());std::string names;
    for(size_t i=0;i<files.size();++i){u32(0);u32(uint32_t(files[i].second.size()));u32(offsets[i]);u32(0);u16(uint16_t(files[i].first.size()));u32(uint32_t(names.size()));names+=files[i].first;}
    out.insert(out.end(),names.begin(),names.end());const auto nameBytes=uint32_t(names.size());
    std::memcpy(out.data()+8,&table,4);std::memcpy(out.data()+12,&nameBytes,4);return out;
}
}

EI_TEST_CASE(testAstralBinaryFailClosed,"official Astral byte patches preserve mods and reject invalid outputs") {
    using namespace ei;using namespace ei::astral;
    const Bytes input{'A','B','C','D','E','F'},want{'A','x','Y','F'};
    BinaryPatch patch{fingerprint(input),fingerprint(want),want.size(),{{1,2,{'x'}},{3,2,{'Y'}}}};
    Status status=Status::Rejected;
    CHECK(applyBytes(patch,input,&status)==want&&status==Status::Applied);
    CHECK(input==Bytes({'A','B','C','D','E','F'}));
    CHECK(applyBytes(patch,want,&status)==want&&status==Status::AlreadyCanonical);
    auto modified=input;modified[0]='z';
    CHECK(applyBytes(patch,modified,&status)==modified&&status==Status::Unrecognized);
    auto broken=patch;broken.edits[1].at=2;
    CHECK(applyBytes(broken,input,&status)==input&&status==Status::Rejected);
    broken=patch;broken.edits[1].remove=99;
    CHECK(applyBytes(broken,input,&status)==input&&status==Status::Rejected);
    broken=patch;broken.after=std::string(64,'0');
    CHECK(applyBytes(broken,input,&status)==input&&status==Status::Rejected);
    broken=patch;broken.outputBytes=1;
    CHECK(applyBytes(broken,input,&status)==input&&status==Status::Rejected);
    broken=patch;broken.outputBytes=128*1024*1024+1;
    CHECK(applyBytes(broken,input,&status)==input&&status==Status::Rejected);
    broken=patch;broken.outputBytes=want.size()+1;
    CHECK(applyBytes(broken,want,&status)==want&&status==Status::Rejected);
}

EI_TEST_CASE(testAstralTextCodepoints,"official Astral text uses Unicode positions and source-gated localization") {
    using namespace ei::astral;
    const std::string input="aЖ😀b",want="aZ😀b";
    TextPatch patch{fingerprint(want),{{fingerprint(input),{{1,1,"Z"}}}},{"en\n","ru\n","de\n"},{},{}};
    Status status=Status::Rejected;
    CHECK(applyText(patch,input,"en",{},&status)==want&&status==Status::Applied);
    CHECK(applyText(patch,want,"en",{},&status)==want&&status==Status::AlreadyCanonical);
    const std::string modified=input+" custom";
    CHECK(applyText(patch,modified,"ru",{},&status)==modified&&status==Status::Unrecognized);
    auto broken=patch;broken.variants[fingerprint(input)]={{1,1,"Z"},{1,0,"!"}};
    CHECK(applyText(broken,input,"en",{},&status)==input&&status==Status::Rejected);
    broken=patch;broken.variants[fingerprint(input)]={{99,0,"Z"}};
    CHECK(applyText(broken,input,"en",{},&status)==input&&status==Status::Rejected);
    broken=patch;broken.variants[fingerprint(input)]={{1,1,std::string(1,char(0xff))}};
    CHECK(applyText(broken,input,"en",{},&status)==input&&status==Status::Rejected);
    const std::string invalid="a\xc0\x80";
    broken=patch;broken.variants={{fingerprint(invalid),{{1,1,"Z"}}}};
    CHECK(applyText(broken,invalid,"en",{},&status)==invalid&&status==Status::Rejected);
    broken=patch;broken.canonical=std::string(64,'0');
    CHECK(applyText(broken,input,"en",{},&status)==input&&status==Status::Rejected);
    patch.remakeKey="localized key";patch.suffix="\n";
    CHECK(applyText(patch,input,"ru",{},&status)=="ru\n"&&status==Status::Applied);
    CHECK(applyText(patch,want,"de",{},&status)=="de\n"&&status==Status::AlreadyCanonical);
    CHECK(applyText(patch,input,"en",[](const std::string& key){return "translated "+key;})=="translated localized key\n");
    CHECK(applyText(patch,modified,"de",{},&status)==modified&&status==Status::Unrecognized);
}

EI_TEST_CASE(testAstralArchiveAndViewIsolation,"official Astral archive filtering and text views remain owned") {
    using namespace ei;using namespace ei::astral;
    const Bytes input{'A','B','C'},want{'A','x','C'};
    const BinaryPatch patch{fingerprint(input),fingerprint(want),want.size(),{{1,1,{'x'}}}};
    const auto bytes=AstralTestArchive({{"units.udb",input}});
    auto first=ResArchive::fromBytes(bytes),second=ResArchive::fromBytes(bytes);
    CHECK(first&&second);if(!first||!second)return;
    first->entryFilter=[patch](const std::string& key,const Bytes& raw){CHECK(key=="units.udb");return applyBytes(patch,raw);};
    CHECK(first->read("UNITS.UDB")==want&&second->read("units.udb")==input);
    CHECK(first->read("missing").empty());
    CHECK(first->entries()==second->entries());
    first->entryFilter={};CHECK(first->read("units.udb")==input);
    GameData source;source.codePage=1251;source.language="de";
    source.texts=ResArchive::fromBytes(AstralTestArchive({{"unit zone3_human_citizen_f",{}}}));
    source.db=std::make_shared<Database>();const auto db=source.db;
    auto baseView=source.textView();
    source.officialAstral=true;
    auto astralView=source.textView([](const std::string&,const std::string& value){return value+"!";});
    CHECK(source.text("unit zone3_human_citizen_f")=="Arme Stadtbewohnerin\n");
    CHECK(astralView->text("unit zone3_human_citizen_f")=="Arme Stadtbewohnerin\n!");
    CHECK(baseView->text("unit zone3_human_citizen_f").empty());
    CHECK(source.texts->read("unit zone3_human_citizen_f").empty());
    CHECK(source.db==db&&astralView->db==db&&baseView->db==db);
    source.remakeText=[](const std::string& key){CHECK(key=="Poor townswoman");return "UI override";};
    CHECK(source.text("unit zone3_human_citizen_f")=="UI override\n");
}

EI_TEST_CASE(testCampaignTextFallsBackToMultiplayerTexts,"campaign text falls back to textslmp.res for a missing or empty entry") {
    // AUD-3b90e99 (game_data.gd archive_text): the English base install has 375 entries, among them 171 unit
    // titles such as lmp_banshee_gipath_fighter_2, that only textslmp.res fills; Unreal read them only in LMP.
    using namespace ei;
    GameData game;game.codePage=1251;game.language="en";
    const Bytes primary{'P'},shared{'M'},only{'W','e','a','k'};
    game.texts=ResArchive::fromBytes(AstralTestArchive({{"unit both",primary},{"unit blank",{}}}));
    game.textsLmp=ResArchive::fromBytes(AstralTestArchive({{"unit both",shared},{"unit blank",shared},{"unit lmp_only",only}}));
    CHECK(game.texts&&game.textsLmp);if(!game.texts||!game.textsLmp)return;
    CHECK(game.text("unit both")=="P");
    CHECK(game.text("UNIT LMP_ONLY")=="Weak");
    CHECK(game.text("unit blank")=="M");
    CHECK(game.text("unit missing").empty());
    const auto view=game.textView();
    CHECK(view->text("unit lmp_only")=="Weak");
    GameData shared_;shared_.share(game);
    CHECK(shared_.text("unit lmp_only")=="Weak");
    game.textsLmp.reset();
    CHECK(game.text("unit lmp_only").empty());
}

EI_TEST_CASE(testAstralCatalogShape,"official Astral generated catalog retains all expected recipes") {
    using namespace ei::astral;
    const auto& data=official();
    CHECK(data.revision==1&&data.database.size()==3&&data.files.size()==1&&data.texts.size()==16);
    CHECK(data.database.count("units.udb")&&data.database.count("acks.db")&&data.database.count("items.idb"));
    CHECK(data.files.count("maps/zone25.mob"));
    size_t edits=0;for(const auto& row:data.database)edits+=row.second.edits.size();
    CHECK(edits==1902);
    CHECK(data.files.at("maps/zone25.mob").edits.size()==68);
    CHECK(data.texts.at("unit zone3_human_citizen_f").localized[1]=="Бедная горожанка\n");
    CHECK(data.texts.at("unit zone3_human_citizen_m").localized[2]=="Mittelloser Stadtbewohner\n");
}
