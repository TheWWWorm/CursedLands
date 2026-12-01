#pragma once
#include "EIFormats.h"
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
};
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
