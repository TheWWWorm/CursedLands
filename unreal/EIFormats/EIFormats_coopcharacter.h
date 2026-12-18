#pragma once
#include "EIFormats.h"
#include "EIFormats_training.h"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace ei::coopcharacter {
// CampaignState.ensure_hero guest policy. HumanOwner never enters this source
// record: authenticated durable identity is owned by the session ledger.
inline const std::array<const char*,10>& classes() {
    static const std::array<const char*,10> value{{"Human Mercenary Warrior","Human Mercenary Thief",
        "Human Mercenary Bodyguard","Human Mercenary Shaivar","Human Mercenary Kania Archer",
        "Human Mercenary Kania Thief","Human Mercenary Kania Paladin","Human Mercenary Hadagan Warrior",
        "Human Mercenary Hadagan Thief","Human Mercenary Hadagan Rogue"}};
    return value;
}
inline bool allowed(const std::string& prototype) {
    return std::any_of(classes().begin(),classes().end(),[&](const char* p){return prototype==p;});
}
// Session.coop_classes: "Human Hero" is the fallback only where the open database
// has none of the classes (Lost in Astral, whose native hero is Kir).
inline bool allowedIn(const std::string& prototype,bool anyClassInDatabase) {
    return allowed(prototype) || (!anyClassInDatabase && prototype=="Human Hero");
}
inline std::string trim(std::string value) {
    const auto space=[](unsigned char c){return std::isspace(c)!=0;};
    value.erase(value.begin(),std::find_if_not(value.begin(),value.end(),space));
    value.erase(std::find_if_not(value.rbegin(),value.rend(),space).base(),value.end());
    return value;
}
inline std::string lower(std::string value) {
    for(char& c:value) c=char(std::tolower(static_cast<unsigned char>(c)));
    return value;
}
inline const DbValue* field(const DbRow& row,const char* key) {
    const auto i=row.find(key);return i==row.end()?nullptr:&i->second;
}
inline std::string text(const DbRow& row,const char* key) {
    const auto* v=field(row,key);return v&&v->kind==DbValue::Kind::String?v->s:std::string{};
}
inline float number(const DbRow& row,const char* key,float fallback) {
    const auto* v=field(row,key);return v&&v->kind==DbValue::Kind::Number?float(v->n):fallback;
}
// Items.split_list: trim entries and discard empty / <null>, then caller
// lowercases specifications. Array entries are not split at semicolons.
inline std::vector<std::string> list(const DbRow& row,const char* key) {
    const auto* v=field(row,key);std::vector<std::string> parts,out;
    if(v&&v->kind==DbValue::Kind::Strings) parts=v->strings;
    else if(v&&v->kind==DbValue::Kind::String) {
        size_t start=0,end=0;
        do {end=v->s.find(';',start);parts.push_back(v->s.substr(start,end-start));start=end+1;}while(end!=std::string::npos);
    }
    for(auto& p:parts) {auto t=trim(p);if(!t.empty()&&t!="<null>") out.push_back(lower(t));}
    return out;
}
struct Draft {
    std::string prototype,name;
    bool literalName=false;
    Vec3 complexion{.5f,.5f,.5f};
    std::vector<std::string> armors,weapons,quick,spells;
    play::Training training;
    float totalExperience=0;
    float experience=0;  // unspent (GH-310: what the starting preset could not buy)
};

// GH-310 (owner, 2026-12-03): a newly created co-op class hero starts balanced instead of with its story NPC's
// later-game level and gear (mithril, adamantine): the campaign hero's own starting experience (100 %), spent on
// the class's six skills in the proportions of its NPC row (its specialization), and cheap gear of its allod
// (Gipat: thin leather; Ingos and Suslanger: the campaign hero's wool) for its main skill. Its prototype, figure,
// complexion and attributes stay its own. Saved, carried and brought heroes, story roles and NPCs are untouched.
inline int culture(const std::string& prototype) {
    const auto& c=classes();
    for(size_t i=0;i<c.size();++i) if(prototype==c[i]) return i<4?0:i<7?1:2;  // Gipat, Ingos (Kania), Suslanger (Hadagan)
    return -1;
}
// The skill a class is made for: its NPC row's largest (the first on a tie).
inline int mainSkill(const std::array<int,play::SkillCount>& shape) {
    return int(std::max_element(shape.begin(),shape.end())-shape.begin());
}
struct StartingGear {std::vector<std::string> armors,weapons,spells;};
// CL-591 (owner, Q-124, 2026-12-03): each class has a deliberate preset instead of gear derived from its largest
// skill (which left Naya, the Gipat Thief whose largest skill is a magic school, without a weapon). Every class holds
// a cheap weapon of its allod in the kind of its own kit; the casters also know the fire arrow. Nullptr when the
// prototype is not a class.
inline const StartingGear* startingGear(const std::string& prototype) {
    static const std::vector<std::string> gipat{"gipat low plate.thin","gipat low leggins.thin"};
    static const std::vector<std::string> wool{"hadagan low shirt.wool","hadagan low pants.wool","hadagan low boots.wool","hadagan low gloves.wool"};
    static const std::array<StartingGear,10> presets{{
        {gipat,{"stone axe.rock"},{}},                  // Warrior
        {gipat,{"stone short bow.rock"},{"arrow"}},     // Thief (Naya): a fire mage with a bow
        {gipat,{"stone short bow.rock"},{}},            // Bodyguard
        {gipat,{"stone dagger.rock"},{"arrow"}},        // Shaivar
        {wool,{"short bow.bronze"},{}},                 // Kania Archer
        {wool,{"dagger.bronze"},{"arrow"}},             // Kania Thief
        {wool,{"long sword.bronze"},{}},                // Kania Paladin
        {wool,{"spear.bronze"},{}},                     // Hadagan Warrior
        {wool,{"dagger.bronze"},{"arrow"}},             // Hadagan Thief
        {wool,{"curved dagger.bronze"},{}},             // Hadagan Rogue
    }};
    const auto& c=classes();
    for(size_t i=0;i<c.size();++i) if(prototype==c[i]) return &presets[i];
    return nullptr;
}
// Spends budget on the skills from zero in the shape's proportions: each point goes to the skill furthest below its
// share of what has been spent. Returns what is left (no affordable point).
inline float spendStartingBudget(play::Training& t,float budget,const std::array<int,play::SkillCount>& shape) {
    t.skills.fill(0);
    int weight=0;for(int s:shape) weight+=std::max(0,s);
    float left=std::max(0.0f,budget);
    if(weight<=0) return left;
    std::array<double,play::SkillCount> spent{};
    for(;;) {
        int best=-1;double bestScore=0;
        for(int i=0;i<play::SkillCount;++i) {
            if(shape[size_t(i)]<=0||t.skills[size_t(i)]>=training::skillLimit()) continue;
            const int cost=training::skillCost(t,i);
            if(float(cost)>left) continue;
            const double score=(spent[size_t(i)]+cost)/double(shape[size_t(i)]);
            if(best<0||score<bestScore) {best=i;bestScore=score;}
        }
        if(best<0) return left;
        const int cost=training::skillCost(t,best);
        left-=float(cost);spent[size_t(best)]+=cost;++t.skills[size_t(best)];
    }
}
// CL-592: the starting preset's skills for a class (its npcs row's shape, the campaign hero's experience), the
// baseline "Reset skills" returns that hero to; recomputed by the host for a brought record (never trusted).
inline bool presetSkills(const Database& db,const std::string& prototype,std::array<int,play::SkillCount>& out) {
    const DbRow* hero=db.find("npcs","Human Hero");
    if(culture(prototype)<0||!hero||!db.find("npcs",prototype)) return false;
    play::Training t;
    spendStartingBudget(t,number(*hero,"experience",0),play::heroTraining(db,prototype).skills);
    out=t.skills;
    return true;
}
inline bool applyStartingPreset(Draft& d,float budget,const StartingGear* custom=nullptr) {
    const StartingGear* g=custom?custom:startingGear(d.prototype);
    if(!g||!std::isfinite(budget)||budget<0) return false;
    const std::array<int,play::SkillCount> shape=d.training.skills;
    d.armors=g->armors;d.weapons=g->weapons;d.spells=g->spells;d.quick.clear();
    d.training.perks.clear();
    d.experience=spendStartingBudget(d.training,budget,shape);
    d.totalExperience=budget;
    return true;
}
// No partial output and no silent overflow discard. The current original ten
// classes fit the original 4 weapon / 4 belt slots. A modified oversized kit
// needs an explicit transactional bag channel before this NEW path supports it.
inline bool build(const std::string& prototype,const std::string& playerName,
    const std::string& localizedTitle,const DbRow* proto,const DbRow* npc,Draft& output,std::string& error,bool anyClassInDatabase=true,bool anyPrototype=false,
    bool campaignKit=false) {
    error.clear();
    auto refuse=[&](const char* why){error=why;return false;};
    if(!anyPrototype&&!allowedIn(prototype,anyClassInDatabase)) return refuse("character_class_invalid");
    if(!proto||!npc||text(*proto,"name")!=prototype||text(*npc,"name")!=prototype)
        return refuse("character_data_missing");
    Draft d;d.prototype=prototype;d.name=trim(playerName);
    d.literalName=!d.name.empty()&&d.name!="Player";
    if(!d.literalName) d.name=localizedTitle;
    if(d.name.empty()) return refuse("character_title_missing");
    d.complexion={number(*proto,"complexion_y",.5f),number(*proto,"complexion_x",.5f),number(*proto,"complexion_z",.5f)};
    d.totalExperience=number(*npc,"experience",0);
    if(!std::isfinite(d.totalExperience)||d.totalExperience<0||!std::isfinite(d.complexion.x)||
       !std::isfinite(d.complexion.y)||!std::isfinite(d.complexion.z)) return refuse("character_data_invalid");
    d.armors=list(*proto,"wears");
    for(const char* key:{"weapon","second_weapon"}) {
        auto value=trim(text(*proto,key));if(!value.empty()&&value!="none") d.weapons.push_back(lower(value));
    }
    // AUD-743698a: a fresh campaign hero is the original new game's (0x4a5bd0 -> the prototype kit 0x6621b0;
    // CampaignState.ensure_hero for player 0): the prototype's spells, an empty belt and no NPC weapon fallback. The
    // NPC row of the same name describes a later-game character; a class hero keeps the remake co-op NPC kit.
    if(campaignKit) d.spells=list(*proto,"spells");
    else {
        if(d.weapons.empty()) d.weapons=list(*npc,"weapons");
        d.quick=list(*npc,"quest_items");d.spells=list(*npc,"spells");
    }
    if(d.weapons.size()>4||d.quick.size()>4) return refuse("character_overflow_unsupported");
    if(const auto* v=field(*npc,"skills2")) {
        constexpr int slots[play::SkillCount]={0,1,-1,3,4,5};
        for(int i=0;i<play::SkillCount;++i) if(slots[i]>=0&&size_t(slots[i])<v->bytes.size())
            d.training.skills[size_t(i)]=v->bytes[size_t(slots[i])];
    }
    if(const auto* v=field(*npc,"skills");v&&!v->bytes.empty()) d.training.skills[2]=v->bytes[0];
    d.training.perks=list(*npc,"perks");
    output=std::move(d);return true;
}
} // namespace ei::coopcharacter
