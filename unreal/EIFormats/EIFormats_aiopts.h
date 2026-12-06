#pragma once

// The AI's attack options (game/ai.gd options / _score / choose): what an AI
// unit can do to an enemy (its weapon, damage spells, debuffs: list A) or for
// itself and its friends (protective and other buffs, heals: list B), each
// option scored against each candidate, and the best reachable choice.

#include <array>
#include <functional>
#include <string>
#include <vector>

#include "EIFormats.h"

namespace ei {
namespace aiopts {

// ai.gd OPTION_TYPE by spell_prototypes index: 1 single-target damage, 2
// instant area damage, 3 lasting area damage, 4 debuff (list A), 5 protective
// buff, 6 other buff, 7 heal (list B); 8 for every other spell (never chosen).
int optionType(int spellIndex);

struct Option {
	int type = 0;  // 0 the weapon, else optionType
	std::string slot;  // the spell as listed ("" for the weapon)
	int idx = -1;
	std::array<int, 7> v{};  // damage per type
	float range = 0.0f, radius = 0.0f, effect = 0.0f;  // metres
	int n1 = 0, dur = 0;  // extra targets, duration (ticks)
	bool point = false;
	std::string key;  // the effect it puts on ("invisible" for invisibility)
};

struct Options {
	std::vector<Option> a, b;
	float power = 0.0f;  // the highest of list A: a weapon's top damage, 1.3 x a damage spell's, 1 a debuff
	// What the list was built for besides the spells and the weapon's damage (refreshWeapon's key).
	bool hero = false, scripted = false;
	int weaponTypeId = -1;
};

// The unit's options: the weapon (unless weapon type 16, the spell-only
// monsters, on a non-hero), then for an AI unit that is neither a hero nor a
// scripted character its prototype's spells by type (list A types 1-4, B 5-7).
// weaponDamage = max(1, dmg_max x the damage factor), split by damageTypes.
struct UnitInfo {
	bool hero = false, scripted = false;
	int weaponTypeId = 0;
	float weaponDamage = 1.0f, attackRange = 0.0f;
	std::array<float, 7> damageTypes{0, 0, 1, 0, 0, 0, 0};
	std::vector<std::string> spells;
};
Options options(const Database& db, const UnitInfo& u);
// options(db, u) from a list options() built for the same unit's spells: only the weapon option (its damage follows
// the damage factor of the moment) and the power are made again, without parsing the spells (AUD-c872bfe). A list
// built for another weapon type, hero or scripted flag is built again in full.
Options refreshWeapon(const Database& db, const Options& built, const UnitInfo& u);

// A unit an option is scored against.
struct Candidate {
	int id = -1;
	Vec2 pos;
	float hp = 0.0f;
	int healMax = 0;  // _healing_max: the maximum health less the severed parts' shares
	std::array<int, 7> armour{};  // _armour: natural + torso per type, rounded
	bool walking = false;  // on a path (a lasting spell is not aimed at it)
	std::vector<std::string> effects;
	float power = 0.0f;  // its own options' power (a heal for a badly hurt friend)
	float weaponReach = 0.0f;  // effective caster-to-candidate weapon reach, metres (trials only)
};
// _healing_max: fistp(max) less fistp(max) x lethal for each severed part, fistp again.
int healingMax(float maxHp, const std::vector<float>& severedLethal);
// _damage: the sum over the types of max(0, damage - armour), as 16 bits.
int damage(const Option& o, const std::array<int, 7>& armour);

struct Caster {
	Vec2 pos;
	float hp = 0.0f, maxHp = 0.0f;
	bool trialsBudget = false;  // remake arena: score only approach beyond damage-option reach
	bool cannotCast = false;    // a buff (Feeblemind, the Berserker charm) refuses every cast
	// Trials only (AUD-7dde3af): the caster's own candidate id, and the elemental damage types (bit 3 fire, 4 acid,
	// 5 lightning) any opponent can deal, by weapon or spell: a protection nobody needs is not cast.
	int selfId = -1;
	uint8_t enemySchools = 0;
};
// ai.gd Spells.PROTECTS: the damage type a protection buff guards (3 fire, 4 acid, 5 lightning), -1 for others.
int protectedType(const std::string& key);
constexpr float NoScore = -1e30f;
// _score: option o of the caster against candidate c of `list` (enemies for
// list A, friends for B); isCurrent adds 10. Scores under thr are returned
// before the distance terms.
float score(const Caster& u, const Candidate& c, const Option& o, const std::vector<Candidate>& list, bool isCurrent, float thr, float targetBonus = 0);

struct Choice {
	bool valid = false, friendly = false;  // friendly: a list B option (the target a friend)
	Option option;
	int target = -1;  // the candidate's id
};
// The current AI action: its slot ("" the weapon) and target (current.id < 0: none).
struct Current {
	std::string slot;
	Candidate target;
};
// choose: the current action scored first and kept when nothing beats it;
// every enemy x list A option (unless friendlyOnly) and friend x list B
// option (type 6 left out when friendlyOnly) that scores higher, from the
// highest down: the first `accept` passes (area safety, the post for
// friendlyOnly, reach) is taken; a target that fails and comes no more is
// passed to `ignore`. `areaSafe` also vets the current action, which is
// returned when nothing better passes (not valid when there is none).
Choice choose(const Options& os, const Caster& u, const std::vector<Candidate>& foes, const std::vector<Candidate>& friends,
	const Current& current, bool friendlyOnly,
	const std::function<bool(const Option&, const Candidate&)>& areaSafe,
	const std::function<bool(const Option&, const Candidate&)>& accept,
	const std::function<void(const Candidate&)>& ignore,
	const std::function<float(const Option&,const Candidate&)>& targetBonus = {});

}  // namespace aiopts
}  // namespace ei
