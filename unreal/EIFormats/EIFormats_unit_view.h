#pragma once
// Read-only presentation values shared by native units and network replicas.
// These UI availability checks never replace authoritative command validation.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ei::unitview {
// A figure's half height (cm) from its height factor: a unit's capsule and figure offset, and the replica's head
// anchor, hit feedback and map use (CL-345: one formula for both seats).
inline float halfHeight(float heightK) { return std::clamp(90.0f * heightK, 30.0f, 160.0f); }
// Spells quick cast's target: the nearest candidate by ground distance, the first of equals (CL-344: the host's
// NearestEnemy over its visible enemies and a guest's over the host's list). Returns its index, -1 for none.
struct Spot { double x = 0, y = 0; };
inline int nearest(const Spot& origin, const std::vector<Spot>& candidates) {
    int best = -1;
    double bestDistance = 0;
    for (size_t i = 0; i < candidates.size(); ++i) {
        const double dx = candidates[i].x - origin.x, dy = candidates[i].y - origin.y, d = dx * dx + dy * dy;
        if (best < 0 || d < bestDistance) { best = int(i); bestDistance = d; }
    }
    return best;
}
enum class Action : uint8_t { Move, Stop, Attack, Cast };
// An action clip on a replica can be a scripted gesture. Only the authority knows when the cast is actually waiting.
enum class CastStage : uint8_t { Idle, Queued, Playing };
constexpr bool valid(CastStage stage) { return stage <= CastStage::Playing; }
constexpr uint8_t bit(Action action) { return uint8_t(1u<<unsigned(action)); }
// Target facts, not permission grants. Viewer-specific talk/revive/loot rules
// remain in the session context and all commands are validated on authority.
enum class TargetTrait : uint8_t { Lootable=1, PartyHero=2 };
constexpr uint8_t trait(TargetTrait value){return uint8_t(value);}
constexpr bool hasTrait(uint8_t traits, TargetTrait flag){return (traits & trait(flag)) != 0;}
enum class NameKind { PrototypeTitle, TextKey, Literal };
struct Name { NameKind kind=NameKind::PrototypeTitle; std::string value; };
// Nonnegative signed64 durable owner; -1 is explicitly uncontrolled.
using HumanOwner = int64_t;
struct Identity { uint64_t entity=0,epoch=0,revision=0; HumanOwner owner=-1; };
struct Part { float current=0,maximum=0,lethal=0; int state=0,type=-1; uint32_t sever=0; };
// Spells.unmet: what a party unit's training lacks for a spell (skill code; empty for stamina).
struct SpellNeed { std::string skill; int have=0,need=0; };
struct KnownSpell { std::string code; bool usable=false; std::vector<SpellNeed> needs; };
struct Appearance {
    std::string prototype,model,texture,portraitModel,portraitTexture;
    // A network character's chosen voice (MpCharacter's voice prototype, AUD-5a0db2b); empty: the prototype's own.
    std::string voice;
    bool ownArmors=false,ownWeapons=false; // false means prototype fallback; true+empty means explicitly bare.
    bool peaceful=false; // unit.gd peaceful_gear: drawn without helmet and weapon (the host's figure decides)
    bool preserveFace=false; // DetailedHead.attach preserve_face: the portrait face keeps its aspect (the host's figure decides, CL-394)
    int skin=-1; // gear::Unit::skin: the host's unit's skin choice, a story NPC's plain face (GitHub #311)
    std::array<float,3> complexion{.5f,.5f,.5f},portraitComplexion{.5f,.5f,.5f};
    std::vector<std::string> parts,armors,weapons;
};
// unit_sounds.gd _voice_source: the prototype whose voice folders a unit's acknowledgements and animation voices
// use (the original's deployed voice index, 5308d0 / 5309e0); the face keeps its own race for steps.
inline const std::string& voicePrototype(const Appearance& look) { return look.voice.empty() ? look.prototype : look.voice; }
struct GroundStyle {
    int legSegment=0,footprintType=-1;
    bool firstStepRight=false;
    float detonation=0;
};
inline bool valid(const GroundStyle& value) {
    return value.legSegment>=0 && value.legSegment<=8 && value.footprintType>=-1
        && std::isfinite(value.detonation);
}
struct Combat {
    float range=0,reach=0; // centimetres, matching native computed weapon stats
    bool ranged=false,ready=false;
    uint32_t contacts=0;
};
inline bool valid(const Combat& value){return std::isfinite(value.range) && std::isfinite(value.reach);}
struct Record {
    Identity identity;
    Name name;
    bool party=false,alive=false,visible=false,hasBody=false;
    float health=0,maxHealth=0,stamina=0,maxStamina=0,radius=0;
    bool hasPanelScale=false;
    float infoScale=1,altitude=0;
    std::array<double,3> feet{};
    float yaw=0;
    uint8_t stance=0;
    CastStage castStage=CastStage::Idle;
    // The unit's own gait run and Aggressive/Defensive mode (unit.gd snapshot bits 23 and 13): the dials, posture
    // keys, pad gait and acks read them here on every seat, never from a saved-hero copy (CL-36).
    bool run=false,aggressive=true;
    GroundStyle ground;
    Combat combat;
    uint8_t enabledActions=0;
    uint8_t targetTraits=0;
    // An LMP body's player (-1: not a player's body). Every seat asks ei::lmp::bodyLootable of it for its own player
    // before offering Loot (AUD-2f31b03).
    HumanOwner bodyOwner=-1;
    // Game.unit_level: a hero's level, else its prototype's base level (the pad's level-up pulse, PAR-740417a).
    int32_t level=0;
    // A party unit's vision range by the light, in metres (the fog's sight reach; 0 for the others): every seat's
    // eyes for the hidden footprints (ei::marks::printRevealed, CL-660).
    float sight=0;
    std::array<Part,6> body{};
    std::vector<KnownSpell> spells;
    std::vector<std::string> belt;
    Appearance appearance;
};
inline bool valid(const Record& view) {
    if (!view.identity.entity || !view.identity.epoch || !view.identity.revision
        || view.identity.owner < -1
        || !std::isfinite(view.health) || !std::isfinite(view.maxHealth)
        || !std::isfinite(view.stamina) || !std::isfinite(view.maxStamina)
        || !std::isfinite(view.radius) || !std::isfinite(view.yaw)
        || view.health<0 || view.maxHealth<=0 || view.stamina<0 || view.maxStamina<0 || view.radius<0
        || view.stance>2 || !valid(view.castStage) || view.targetTraits>3 || view.bodyOwner < -1 || view.level < 0 || !std::isfinite(view.sight) || view.sight < 0 || !valid(view.ground) || !valid(view.combat)
        || view.spells.size()>8 || view.belt.size()>8) return false;
    if(view.hasPanelScale && (!std::isfinite(view.infoScale) || view.infoScale<=0 || !std::isfinite(view.altitude)))return false;
    for (double coordinate:view.feet) if(!std::isfinite(coordinate))return false;
    for (float value:view.appearance.complexion) if(!std::isfinite(value))return false;
    for (float value:view.appearance.portraitComplexion) if(!std::isfinite(value))return false;
    if(view.hasBody)for(const auto& part:view.body)
        if(!std::isfinite(part.current) || !std::isfinite(part.maximum) || !std::isfinite(part.lethal)
            // A disabled/severed original body part has signed negative health.
            || part.maximum<0 || part.state<0 || part.state>3)return false;
    return true;
}
// GameUnit.gait(): 0 crawl, 1 sneak, 2 walk, 3 run (ei::play::gaitOf: a stance drops the run).
inline int gait(const Record& view) { return view.stance==2 ? 0 : view.stance==1 ? 1 : view.run ? 3 : 2; }
inline float fraction(float current,float maximum) {
    return std::isfinite(current) && std::isfinite(maximum) && maximum>0
        ? std::clamp(current/maximum,0.f,1.f):0.f;
}
inline bool canInspect(const Record& view,uint64_t epoch) {
    return valid(view) && view.identity.epoch==epoch && view.visible;
}
// Only active players can share control. In particular two unowned NPCs do not form a party.
constexpr bool controlledBy(HumanOwner commander, HumanOwner player) {
    return player>=0 && commander==player;
}
// Game._keep_selection keeps a living member while a script hides it. Picking
// a new member or ordering one additionally requires current visibility.
inline bool canKeepSelected(const Record& view,HumanOwner localPlayer,uint64_t epoch) {
    return valid(view) && view.identity.epoch==epoch && view.party && view.alive && controlledBy(view.identity.owner,localPlayer);
}
inline bool canSelectOwned(const Record& view,HumanOwner localPlayer,uint64_t epoch) {
    return view.visible && canKeepSelected(view,localPlayer,epoch);
}
inline bool canRequest(const Record& view,HumanOwner localPlayer,uint64_t epoch,Action action) {
    return canSelectOwned(view,localPlayer,epoch) && (view.enabledActions&bit(action))!=0;
}
template<class TextLookup,class PrototypeLookup>
std::string localizedName(const Record& view,TextLookup&& text,PrototypeLookup&& prototype,const std::string& unknown) {
    std::string result;
    if(view.name.kind==NameKind::Literal)result=view.name.value;
    else if(view.name.kind==NameKind::TextKey)result=text(view.name.value);
    else result=prototype(view.name.value.empty()?view.appearance.prototype:view.name.value);
    // Missing localized data must not reveal an internal prototype/key.
    return result.empty()?unknown:result;
}

// One atomic entity view. Selection/camera state belongs to the local controller.
// Publishing data here never spawns a unit or runs movement, AI, damage or spells.
class Store {
    uint64_t epoch_=0;
    bool ready_=false;
    Record value_;
public:
    bool prepare(uint64_t epoch) {
        if(!epoch || epoch<=epoch_)return false;
        epoch_=epoch;ready_=false;return true;
    }
    bool baseline(Record value) {
        if(ready_ || value.identity.epoch!=epoch_ || !valid(value))return false;
        value_=std::move(value);ready_=true;return true;
    }
    bool snapshot(Record value) {
        if(!ready_ || value.identity.entity!=value_.identity.entity || value.identity.epoch!=epoch_
            || value.identity.revision<=value_.identity.revision || !valid(value))return false;
        value_=std::move(value);return true;
    }
    const Record* read() const { return ready_?&value_:nullptr; }
};
}
