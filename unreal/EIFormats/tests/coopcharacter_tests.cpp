#include "../EIFormats_coopcharacter.h"
#include "ei_test.h"
namespace {
ei::DbValue stringValue(const std::string& s) {ei::DbValue v;v.kind=ei::DbValue::Kind::String;v.s=s;return v;}
ei::DbValue stringsValue(std::vector<std::string> s) {ei::DbValue v;v.kind=ei::DbValue::Kind::Strings;v.strings=std::move(s);return v;}
ei::DbValue numberValue(double n) {ei::DbValue v;v.kind=ei::DbValue::Kind::Number;v.n=n;return v;}
ei::DbValue bytesValue(ei::Bytes b) {ei::DbValue v;v.kind=ei::DbValue::Kind::Bytes;v.bytes=std::move(b);return v;}
std::pair<ei::DbRow,ei::DbRow> rows() {
    return {{{"name",stringValue("Human Mercenary Shaivar")},{"wears",stringsValue({"Shirt.WOOL"," Gloves.Leather "})},
        {"weapon",stringValue(" Dagger.BRONZE ")},{"second_weapon",stringValue("none")},
        {"spells",stringsValue({"fireball{e1}"})},{"complexion_x",numberValue(.2)},
        {"complexion_y",numberValue(.8)},{"complexion_z",numberValue(.7)}},
        {{"name",stringValue("Human Mercenary Shaivar")},{"spells",stringsValue({" Healing ","arrow"})},
        {"experience",numberValue(777)},{"skills2",bytesValue({4,0,99,23,8,20,7,6})},
        {"skills",bytesValue({17,50,30})},{"perks",stringsValue({"Fire1"})},
        {"weapons",stringsValue({"Club.BONE","Bow.ROCK"})},
        {"quest_items",stringsValue({" Potion One ","<null>","","Potion Two"})}}};
}
}
EI_TEST_CASE(testCoopGuestNpcSource,"coop guest selects NPC spells training belt but prototype gear") {
    auto [p,n]=rows();ei::coopcharacter::Draft d;std::string error;
    CHECK(ei::coopcharacter::build("Human Mercenary Shaivar","  Guest üЖ  ","Shaivar",&p,&n,d,error));
    CHECK(error.empty()&&d.name=="Guest üЖ"&&d.literalName);
    CHECK((d.spells==std::vector<std::string>{"healing","arrow"})); // NOT prototype fireball
    CHECK((d.weapons==std::vector<std::string>{"dagger.bronze"})); // NOT NPC club/bow
    CHECK((d.armors==std::vector<std::string>{"shirt.wool","gloves.leather"}));
    CHECK((d.quick==std::vector<std::string>{"potion one","potion two"}));
    CHECK((d.training.skills==std::array<int,6>{4,0,17,23,8,20}));
    CHECK((d.training.perks==std::vector<std::string>{"fire1"}));
    CHECK(near(d.complexion.x,.8f)&&near(d.complexion.y,.2f)&&near(d.complexion.z,.7f));
    CHECK(d.totalExperience==777&&d.training.str==0&&d.training.dex==0&&d.training.intel==0);
}
EI_TEST_CASE(testCoopGuestCampaignHeroKit,"a fresh co-op campaign hero takes the prototype kit, not the NPC's (AUD-743698a)") {
    auto [p,n]=rows();ei::coopcharacter::Draft d;std::string error;
    CHECK(ei::coopcharacter::build("Human Mercenary Shaivar","Guest","Shaivar",&p,&n,d,error,true,true,true));
    // Before: the NPC row's spells and three potions (healing, arrow; potion one, potion two).
    CHECK((d.spells==std::vector<std::string>{"fireball{e1}"}));
    CHECK(d.quick.empty());
    CHECK((d.weapons==std::vector<std::string>{"dagger.bronze"}));
    CHECK((d.training.skills==std::array<int,6>{4,0,17,23,8,20}) && d.totalExperience==777);
    p["weapon"]=stringValue("");
    CHECK(ei::coopcharacter::build("Human Mercenary Shaivar","Guest","Shaivar",&p,&n,d,error,true,true,true));
    CHECK(d.weapons.empty());  // the campaign hero has no NPC weapon fallback
}
EI_TEST_CASE(testCoopGuestNamesAndFallback,"coop guest title provenance and empty prototype weapon fallback") {
    auto [p,n]=rows();ei::coopcharacter::Draft d;std::string error;
    p["weapon"]=stringValue("");
    CHECK(ei::coopcharacter::build("Human Mercenary Shaivar","Player","Шайвар",&p,&n,d,error));
    CHECK(d.name=="Шайвар"&&!d.literalName);
    CHECK((d.weapons==std::vector<std::string>{"club.bone","bow.rock"}));
    CHECK(ei::coopcharacter::build("Human Mercenary Shaivar","  ","Söldner",&p,&n,d,error));
    CHECK(d.name=="Söldner"&&!d.literalName);
    CHECK(ei::coopcharacter::build("Human Mercenary Shaivar","Custom Zak","",&p,&n,d,error));
    CHECK(d.name=="Custom Zak"&&d.literalName); // no campaign host-name substitution
}
EI_TEST_CASE(testCoopGuestRefusalAtomic,"coop guest refuses invalid missing and overflow without partial record") {
    auto [p,n]=rows();ei::coopcharacter::Draft d;d.name="sentinel";std::string error;
    CHECK(!ei::coopcharacter::build("Human Mercenary Wizard","name","title",&p,&n,d,error));
    CHECK(error=="character_class_invalid"&&d.name=="sentinel");
    CHECK(!ei::coopcharacter::build("Human Mercenary Shaivar","name","title",nullptr,&n,d,error));
    CHECK(error=="character_data_missing"&&d.name=="sentinel");
    CHECK(!ei::coopcharacter::build("Human Mercenary Shaivar","Player","",&p,&n,d,error));
    CHECK(error=="character_title_missing"&&d.name=="sentinel");
    n["quest_items"]=stringsValue({"a","b","c","d","e"});
    CHECK(!ei::coopcharacter::build("Human Mercenary Shaivar","name","title",&p,&n,d,error));
    CHECK(error=="character_overflow_unsupported"&&d.name=="sentinel");
    n["quest_items"]=stringsValue({});p["weapon"]=stringValue("");
    n["weapons"]=stringsValue({"a","b","c","d","e"});
    CHECK(!ei::coopcharacter::build("Human Mercenary Shaivar","name","title",&p,&n,d,error));
    CHECK(error=="character_overflow_unsupported"&&d.name=="sentinel");
    CHECK(ei::coopcharacter::classes().size()==10&&!ei::coopcharacter::allowed("Human Hero"));
}
