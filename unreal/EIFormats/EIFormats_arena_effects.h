#pragma once
// windef.h's old `near` macro, when a unity group brings it in before this header.
#ifdef near
#undef near
#endif
#include "EIFormats_arena_content.h"

namespace ei::arena {
struct EffectPart { double current=0,maximum=0,lethal=0; int state=2; };
// The board adapter keeps these live views synchronized with its native actors.
// The policy never advances actors, rolls hits or substitutes a battle model.
struct EffectActor {
    int uid=0,team=1,family=-1,rank=0,controller=-1;
    std::string item;
    Point point;
    double radius=0,reach=0,range=0;
    bool valid=true,dead=false,hidden=false,ranged=false,arenaBerserker=false;
    BudgetStats stats;
    TunedPrototype prototype;
    std::optional<BudgetStats> combatBase;
    std::vector<EffectPart> parts;
};
// CombatEffects::spawnEcho: a willowisp recruited at family 21 rank 0 with the given health (a fifth of the fallen's).
// The host's echo and every guest's copy of it take their stats and spells from this one rule (ONE-echo).
inline constexpr int EchoFamily = 21;
inline void echoLook(const ContentRules& rules, double maxHp, BudgetStats& stats, TunedPrototype& prototype) {
    rules.recruitStats(EchoFamily, 0, stats);
    prototype = rules.recruitPrototype(EchoFamily, 0, prototype.row);
    stats.hp = stats.maxHp = std::max(1., maxHp);
}
struct EffectNotice { std::string effect; int uid=0,source=0; double amount=0; bool broken=false; };
struct EffectPacket { int source=0,target=0,school=0,flags=0; double amount=0; bool proc=true; std::string kind="effect"; };
struct EffectWorld {
    double time=0;
    std::vector<EffectActor*> actors; // native insertion order
    std::function<bool(const EffectActor&,const EffectActor&)> hostile;
    // Delegate to Combat.absorb / armor_minimum / difficulty / protection buffs.
    // Existing native play::absorbWear and spells::buffProtection implement them.
    std::function<double(const EffectActor&,double,const std::array<float,7>&)> absorb;
    std::function<double(const EffectActor&,double)> armorMinimum;
    std::function<double(const EffectActor&)> absorptionDifficulty;
    std::function<double(const EffectActor&,int)> protection;
    // Native take_damage must dispatch beforeDamage/afterDamage/onDeath once;
    // generated packets carry proc=true to prevent item recursion.
    std::function<void(const EffectPacket&)> damage;
    std::function<void(EffectActor&,double)> heal;
    std::function<void(EffectActor&)> die;
    // Same recruit factory: willowispm1, family-1/rank0, echo flag, no item;
    // fitted body/nav, aggression/post and opening visibility remain host work.
    std::function<EffectActor*(const Placement&,bool)> spawn;
    std::function<void(const EffectNotice&)> notice;
    EffectActor* actor(int uid) const;
    bool enemy(const EffectActor& a,const EffectActor& b) const;
};
struct DamageContext { std::string kind; bool proc=false,ranged=false; };
struct ShieldVisual { int uid; double seconds; };
class CombatEffects {
public:
    // AUD-735abed: a Hunter mark still running at board time Now; targetBonus is 0 for every pair without one.
    bool anyLiveMark(double now) const;
    // AUD-9990909: afterDamage acts on this damage at all; a proc packet (Storm, Thorn, Echo, Popper) or no damage
    // reacts to nothing, so the board's state need not be copied for it.
    bool reactsToDamage(double actual,const DamageContext& context) const;
    CombatEffects(EffectWorld&,const ContentRules&,const std::vector<Entry>& army,const std::vector<Entry>& opponents,bool preview=false);
    bool active=true;
    std::array<AllianceLevels,2> levels;
    std::map<std::string,int> totals;
    static bool alive(const EffectActor*);
    int member(const EffectActor&,const std::string&) const;
    double spellDamageMultiplier(const EffectActor*) const;
    double spellDamageBonus(const EffectActor*) const;
    void stop();
    void tick();
    EffectActor* redirectStrike(const EffectActor&) const;
    double beforeDamage(EffectActor&,double amount,int part=-1);
    double healingMultiplier(const EffectActor&) const;
    void afterDamage(EffectActor& target,EffectActor* source,double actual,const DamageContext&);
    void onCast(EffectActor&,const std::string& spell,EffectActor* target,Point point);
    double targetBonus(const EffectActor&,const EffectActor&,int optionType,double optionRange) const;
    void onDeath(EffectActor&);
    std::vector<ShieldVisual> shieldVisualState() const;
private:
    struct Row { int team=1,family=-1,hits=0,casts=0;std::string item;bool used=false,exploded=false;double thornAt=0;std::optional<double> fuse; };
    struct Shield { double amount=0,until=0; };
    struct Mark { int uid=0;double until=0; };
    EffectWorld& world;
    const ContentRules& rules;
    std::map<int,Row> rows;
    std::vector<int> rowOrder,shieldOrder;
    std::map<int,Shield> shields;
    std::map<int,std::map<double,double>> venom;
    std::map<int,Mark> marks;
    std::array<bool,2> spiritUsed{};
    std::map<int,double> echoes;
    std::map<std::string,double> notices;
    int team(const EffectActor&) const;
    const ItemRule* gear(const EffectActor&) const;
    std::string effect(const EffectActor&) const;
    std::vector<EffectActor*> near(const EffectActor&,bool allies,double radius,const EffectActor* except=nullptr) const;
    std::vector<EffectActor*> nearBodies(const EffectActor&,double radius) const;
    void notice(const std::string&,const EffectActor&,double amount=0,const EffectActor* source=nullptr);
    void shield(EffectActor&,double,const std::string&);
    void endShield(int uid,bool broken=false);
    double shieldLeft(const EffectActor&) const;
    void packet(EffectActor&,EffectActor*,double,int,const std::string&,bool deathEffect=false);
    void spawnEcho(EffectActor&);
};
} // namespace ei::arena
