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

EI_TEST_CASE(testCoopStartingPreset, "GH-310: a new co-op class hero starts at the campaign hero's experience with cheap gear") {
    auto [p,n]=rows();ei::coopcharacter::Draft d;std::string error;
    CHECK(ei::coopcharacter::build("Human Mercenary Shaivar","Guest","Shaivar",&p,&n,d,error));
    const auto npcSkills=d.training.skills;
    const float budget=600.0f;
    CHECK(ei::coopcharacter::applyStartingPreset(d,budget));
    // The same total as the campaign hero; what was spent plus what is left is the budget.
    CHECK(d.totalExperience==budget&&d.experience>=0.0f);
    double spent=0;ei::play::Training zero;
    for(int i=0;i<ei::play::SkillCount;++i) for(int k=0;k<d.training.skills[size_t(i)];++k) {zero.skills[size_t(i)]=k;spent+=ei::training::skillCost(zero,i);}
    CHECK(std::fabs(spent+d.experience-budget)<0.01);
    // Its specialization: only the skills its NPC row has, the main one highest.
    for(int i=0;i<ei::play::SkillCount;++i) if(npcSkills[size_t(i)]==0) CHECK(d.training.skills[size_t(i)]==0);
    const int main=ei::coopcharacter::mainSkill(npcSkills);
    for(int i=0;i<ei::play::SkillCount;++i) CHECK(d.training.skills[size_t(i)]<=d.training.skills[size_t(main)]);
    // A Gipat mage: thin leather, a stone dagger and the fire arrow, no potions, no perks (before: the NPC's kit).
    CHECK((d.armors==std::vector<std::string>{"gipat low plate.thin","gipat low leggins.thin"}));
    CHECK((d.weapons==std::vector<std::string>{"stone dagger.rock"})&&(d.spells==std::vector<std::string>{"arrow"})&&d.quick.empty()&&d.training.perks.empty());
    // CL-591 (Q-124): a deliberate preset per class. Naya, the Gipat Thief whose largest skill is a magic school, keeps
    // the fire arrow and holds a stone short bow (before: the fire arrow and no weapon); every class holds a weapon.
    using ei::coopcharacter::startingGear;
    const auto* naya=startingGear("Human Mercenary Thief");
    CHECK(naya&&(naya->weapons==std::vector<std::string>{"stone short bow.rock"})&&(naya->spells==std::vector<std::string>{"arrow"}));
    for(const char* c:ei::coopcharacter::classes()) {const auto* g=startingGear(c);CHECK(g&&g->weapons.size()==1&&!g->armors.empty());}
    CHECK((startingGear("Human Mercenary Warrior")->weapons==std::vector<std::string>{"stone axe.rock"}));
    CHECK((startingGear("Human Mercenary Kania Paladin")->weapons==std::vector<std::string>{"long sword.bronze"}));
    CHECK(startingGear("Human Mercenary Hadagan Rogue")->armors.size()==4&&startingGear("Human Hero")==nullptr);
    CHECK(ei::coopcharacter::culture("Human Mercenary Kania Paladin")==1&&ei::coopcharacter::culture("Human Mercenary Hadagan Rogue")==2);
    CHECK(ei::coopcharacter::culture("Human Hero")==-1);
}
