#pragma once
#include "EIFormats_arena.h"
#include "EIFormats_spells.h"
#include <memory>

namespace ei::arena {

struct ItemRule {
    std::string kind, name, effect;
    int tier = 0;
    std::map<std::string,double> values;
    double get(const std::string& key, double fallback = 0) const;
};
const std::vector<ItemRule>& itemRules();
const ItemRule* itemRule(const std::string& kind);
struct AllianceRule {
    std::string key, name;
    std::vector<int> families, thresholds;
};
const std::vector<AllianceRule>& allianceRules();
std::vector<std::string> traits(int family);
std::map<std::string,int> allianceCounts(const std::vector<Entry>& army);
int allianceRank(const std::string& key,int count);
int allianceTarget(const std::string& key,int count);
using AllianceLevels = std::map<std::string,int>;
AllianceLevels allianceLevels(const std::vector<Entry>& army);
int memberLevel(const AllianceLevels& levels,int family,const std::string& key);

// An immutable original-data view. Namespaced LiA rows are copied to this
// view only; mounting never overwrites a base-game database, archive or row.
class ContentView {
public:
    explicit ContentView(const Database& base);
    const Database& base;
    const DbRow* find(const std::string& table,const std::string& id) const;
    bool mountExpansion(const Database& astral);
    bool expansionMounted() const { return mounted; }
    Content stateContent() const;
    Database databaseCopy() const;
    static std::string expansionTexture(const std::string& id);
    static std::string expansionTitleKey(const std::string& id);
    static std::string commanderPrototype(const std::string& id);
private:
    bool mounted = false;
    std::map<std::string,std::map<std::string,DbRow>> overlay;
};

// GameInstance-owned DB activation. World overlap/restart must retain the true
// original and ignore a retiring world's release after a newer activation.
class DatabaseLease {
public:
    using Pointer = std::shared_ptr<Database>;
    Pointer base(const Pointer& live) const { return original ? original : live; }
    uint64_t activate(const void* world,Pointer& live,Pointer merged);
    bool release(const void* world,uint64_t token,Pointer& live);
    bool active() const { return owner != nullptr; }
private:
    Pointer original;
    const void* owner = nullptr;
    uint64_t serial = 0;
};

struct TunedPrototype {
    DbRow row;
    std::vector<std::string> spells;
    double castRate = 1;
    std::string cacheKey;
};
struct BudgetStats {
    double hp = 0, maxHp = 0, attack = 0, defense = 0, minimum = 0, maximum = 0;
    double actions = 15, healthRegen = 0, regeneration = 0;
    std::array<float,7> armor{}, types{};
    bool trialsBudget = false, castingDisabled = false;
};
struct SpellPreview { std::string code, school; double damage = 0; bool pulsed = false; };
class ContentRules {
public:
    explicit ContentRules(const ContentView& content);
    const ContentView& content;
    bool bowUser(const DbRow& row) const;
    std::string role(int family,int rank) const;
    double recruitHealth(int family,int rank,double nativeHealth) const;
    TunedPrototype recruitPrototype(int family,int rank,const DbRow& row) const;
    double spellTargetBudget(const spells::Spell& spell) const;
    void recruitStats(int family,int rank,BudgetStats& stats) const;
    void creepStats(int wave,BudgetStats& stats) const;
    BudgetStats preview(const std::string& id,int family = -1,int rank = 0) const;
    BudgetStats preview(int family,int rank) const;
    BudgetStats combatStats(const BudgetStats& base,const AllianceLevels& levels,int family,const std::string& item) const;
    std::vector<SpellPreview> damagingSpells(const TunedPrototype& row,double multiplier = 1,double bonus = 0) const;
    std::array<BudgetStats,3> rankValues(int family,const std::vector<Entry>& army,const std::string& item) const;
    // CL-584: arena_unit_info.gd rank_values' stats.spells: each rank's damaging spells, the Mages alliance's x0.15 a
    // level and the item's "spell" bonus included. previewSpells: summary's own row for a unit outside the families.
    std::array<std::vector<SpellPreview>,3> rankSpells(int family,const std::vector<Entry>& army,const std::string& item) const;
    std::vector<SpellPreview> previewSpells(const std::string& id) const;
    // Copy only the tuned fields into the already constructed native unit;
    // body, cadence, locomotion, damage types and campaign data are retained.
    void applyRecruit(int family,int rank,play::UnitStats& stats) const;
};

struct EvolutionValue { double score = 0; bool completes = false; };
struct FormationBody { double radius = 2; int movementClass = 3; };
class BotPlanner {
public:
    explicit BotPlanner(const ContentRules& rules);
    const ContentRules& rules;
    // Real boards supply fitted bodies and nav cell openness. Without a
    // constructed body, Godot deliberately uses its conservative 2m radius.
    std::function<std::map<int,FormationBody>(const Run&)> formationBodies;
    // AUD-5893a77: the company whose board the formation is for, the cell and the body's movement class. The point
    // was projected onto board zero for every company, so a bot could stand where its own board is blocked and
    // its fighters stalled there.
    std::function<bool(const Run&,Point,int)> cellOpen;
    double power(int family,int rank) const;
    double entryPower(const Entry& entry) const;
    int strategy(int player) const;
    int reserve(const Run& bot,int player,int round,int hp) const;
    EvolutionValue evolutionValue(const Run& bot,int family,int rank,double weakest) const;
    void step(Run& bot,int player,int round,int hp,BotPlan& plan) const;
    void shopFor(Run& bot,int player,int round,int hp) const;
    void arrange(Run& bot,const std::string& style) const;
    void equip(Run& bot) const;
    double itemValue(const std::string& item,const Entry& entry) const;
    mutable int itemValueCalls=0;  // AUD-9677d1e: scored item and unit pairs (tests)
    // Caller owns both planner and tournament lifetime; the adapter performs
    // the exact policy rather than providing extra gold or hidden shop rolls.
    void bind(Tournament& tournament) const;
private:
    mutable std::map<std::pair<int,int>,double> powers;
    std::optional<Point> formationPoint(const Run& bot,const std::map<int,FormationBody>& bodies,
        const std::vector<std::pair<Point,double>>& occupied,const Entry& entry,bool ranged,bool compact) const;
};
} // namespace ei::arena
