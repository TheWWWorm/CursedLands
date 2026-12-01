#pragma once
// The read-only object builtins of the level scripts (vm.gd _call): what each
// answers for an object, a missing reference or a corpse. The Host's world is
// reached only through QueryFacts, so the rules can run in the parity adapter
// (tools/eiparity.cpp) with supplied records as well as in the Unreal port.
#include "EIFormats_navheight.h"
#include "EIScript.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace ei::script {

// What the world knows about one object id; nothing is derived here.
struct ObjectFacts {
	bool exists = false;       // a live reference: a unit, a retained corpse or a map object
	bool unit = false;         // a unit (AEIUnit, GameUnit)
	bool tomb = false;         // a corpse kept after its unit went (FTomb)
	bool object = false;       // a map object
	bool alive = false, looted = false, blocked = false;
	double x = 0, y = 0;
	float hp = 0, maxHp = 0;
	float objectZ = 0;         // stored relative z of a unit or a map object
	// AUD-a38f097: a unit's stat record (mana +0x34, max +0x38), its player (+0x250) and AI class (+0x324).
	float mana = 0, maxMana = 0;
	int player = 0, aiClass = 0;
};

class QueryFacts {
public:
	virtual ~QueryFacts() = default;
	virtual ObjectFacts object(int64_t id) const = 0;
	virtual bool hasMap() const { return true; }
	virtual float groundHeight(float x, float y) const = 0;          // terrain fallback for a retained tomb
	virtual double unitGroundHeight(float x, float y) const { return groundHeight(x, y); }
	virtual double quantizedHeight(float x, float y) const = 0;      // the AI cell's height, not yet float32
	virtual int leverState(int64_t id) const = 0;                    // 0 for no such lever
	virtual float money() const = 0;                                 // player zero's purse
	virtual bool hasQuestItem(const Value& item) const = 0;          // in player zero's bag
	virtual float worldHour() const = 0;
	// IsNight (0xaa) reads the world's night value (0x7affd4) as it is; GetLootItemsCount (0xe1) a player's
	// record +0xec (0 when no such player). AUD-a38f097.
	virtual float nightValue() const { return 0.0f; }
	virtual int lootItems(int player) const { (void)player; return 0; }
	virtual int partyCount() const = 0;
	virtual int64_t partyMember(int k) const = 0;                    // 0 for none
	virtual bool partyMemberAlive(int k) const = 0;
	virtual bool rosterAway() const = 0;                             // between SetCurrentParty and deployment
	// A player whose records are the shared story party: the protagonist's 0 alone in a single-player world; in
	// a co-op session every seated player (vm.gd _story_records outside LMP; AUD-d1295da).
	virtual bool storyPlayer(int player) const { return player == 0; }
	// Story seats share one authored roster. LMP supplies the requested seat's roster.
	virtual int64_t playerMember(int, int slot) const { return partyMember(slot); }
	virtual int livingMembers(int) const {
		int living = 0;
		for (int k = 0; k < partyCount(); ++k) living += partyMemberAlive(k) ? 1 : 0;
		return living;
	}
};

// vm.gd _script_distance: the difference and sum in double, the result float32.
inline float scriptDistance(double ax, double ay, double bx, double by) {
	return float(std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by)));
}

// SetDiplomacy's argument (below 0 hostile, above 0 friend, 0 neutral) and GetDiplomacy's
// answer, against the diplomacy matrix's 2 hostile, 0 friend, 1 neutral.
// SetDiplomacy tests the float's sign: 0.5 allies and -0.5 is hostile (original-parity-npc-commands, AUD-818a5a1).
inline int diplomacyFromScript(float v) { return v < 0 ? 2 : (v > 0 ? 0 : 1); }
// IsAlarm, AlarmTime, AlarmPosX/Y (0x67, 0x8b..0x8d) round the alarm index half to even; InvokeAlarm truncates.
inline int alarmQueryIndex(float v) { return roundEven(v); }
inline int diplomacyToScript(int v) { return v == 2 ? -1 : (v == 0 ? 1 : 0); }

// The answer in `out` and true for a builtin named here; false for any other.
inline bool objectQuery(const std::string& name, const std::vector<Value>& a, const QueryFacts& w, Value& out) {
	static const Value none;
	const auto arg = [&](size_t k) -> const Value& { return k < a.size() ? a[k] : none; };
	const auto num = [&](size_t k) { return k < a.size() ? VM::num(a[k]) : 0.0f; };
	const auto facts = [&](size_t k) {
		return arg(k).kind == Value::Obj ? w.object(arg(k).obj) : ObjectFacts{};
	};
	const auto yes = [](bool b) { return Value::number(b ? 1.0f : 0.0f); };
	if (name == "GetObjectID") {
		out = Value::number(facts(0).exists ? float(arg(0).obj) : 0.0f);
	} else if (name == "GetX" || name == "GetY") {
		const ObjectFacts f = facts(0);
		out = Value::number(float(name == "GetX" ? f.x : f.y));
	} else if (name == "GetZ") {
		const ObjectFacts f = facts(0);
		if (!f.exists || !w.hasMap()) out = Value::number(0.0f);
		else if (f.object) out = Value::number(navheight::objectHeight(w.quantizedHeight(float(f.x), float(f.y)), f.objectZ));
		else if (f.unit) out = Value::number(navheight::objectHeight(w.unitGroundHeight(float(f.x), float(f.y)), f.objectZ));
		else out = Value::number(w.groundHeight(float(f.x), float(f.y)));
	} else if (name == "HP" || name == "MaxHP") {
		const ObjectFacts f = facts(0);
		out = Value::number(f.unit ? (name == "HP" ? f.hp : f.maxHp) : 0.0f);
	} else if (name == "DistanceUnitUnit") {
		const ObjectFacts p = facts(0), q = facts(1);
		out = Value::number(p.exists && q.exists ? scriptDistance(p.x, p.y, q.x, q.y) : 1e30f);
	} else if (name == "DistanceUnitPoint") {
		const ObjectFacts p = facts(0);
		out = Value::number(p.exists ? scriptDistance(p.x, p.y, num(1), num(2)) : 1e30f);
	} else if (name == "UnitInSquare") {
		const ObjectFacts p = facts(0);
		out = yes(p.exists && num(1) <= p.x && p.x <= num(3) && num(2) <= p.y && p.y <= num(4));
	} else if (name == "IsDead") {
		const ObjectFacts f = facts(0);
		out = yes((f.unit && !f.alive) || f.tomb);
	} else if (name == "IsAlive") {
		const ObjectFacts f = facts(0);
		out = yes(f.unit && f.alive);
	} else if (name == "WasLooted") {
		const ObjectFacts f = facts(0);
		out = yes(!f.exists || f.looted);  // an absent object or the looted flag
	} else if (name == "IsUnitBlocked") {
		const ObjectFacts f = facts(0);
		out = yes(f.unit && f.blocked);
	} else if (name == "GetLeverState") {
		out = Value::number(arg(0).kind == Value::Obj ? float(w.leverState(arg(0).obj)) : 0.0f);
	} else if (name == "GetMoney") {
		out = Value::number(int(num(0)) == 0 ? w.money() : 0.0f);
	} else if (name == "HaveItem") {
		out = yes(int(num(0)) == 0 && w.hasQuestItem(arg(1)));
	} else if (name == "GetWorldTime") {
		out = Value::number(std::fmod(w.worldHour(), 24.0f));
	} else if (name == "GetUnitOfPlayer") {
		// 0x4b56c0 case 0xb4: the player truncates (ftol), the slot rounds half to even (AUD-97785f7).
		out = w.storyPlayer(int(num(0))) && !w.rosterAway() ? Value::object(w.playerMember(int(num(0)), roundEven(num(1)))) : Value();
	} else if (name == "GetLeader") {
		out = w.rosterAway() ? Value() : Value::object(w.partyMember(0));
	} else if (name == "Mana" || name == "MaxMana") {
		// 0x4b41e0 0x51 / 0x52: the stat record's value, a dead unit's too; 0 without one (AUD-a38f097).
		const ObjectFacts f = facts(0);
		out = Value::number(f.unit ? (name == "Mana" ? f.mana : f.maxMana) : 0.0f);
	} else if (name == "GetPlayer") {
		const ObjectFacts f = facts(0);
		out = Value::number(f.unit ? float(f.player) : 0.0f);
	} else if (name == "GetAIClass") {
		const ObjectFacts f = facts(0);
		out = Value::number(f.unit ? float(f.aiClass) : -1.0f);
	} else if (name == "IsNight") {
		out = Value::number(w.nightValue());
	} else if (name == "IsInSquare") {
		// 0xbb: x, y, x1, y1, x2, y2; inclusive, corners as given (a reversed square holds nothing).
		const float x = num(0), y = num(1);
		out = yes(!(x < num(2) || num(4) < x || y < num(3) || num(5) < y));
	} else if (name == "GetLootItemsCount") {
		out = Value::number(float(w.lootItems(int(num(0)))));  // __ftol: the player truncates
	} else if (name == "GetMercsNumber") {
		// The original (591740): 0 for an absent player; else the living records from slot 0, less one for the
		// player, so a dead protagonist lowers the count (-1 when the whole party is dead). Port audit AUD-94dd4e0.
		out = Value::number(w.storyPlayer(int(num(0))) ? float(w.livingMembers(int(num(0))) - 1) : 0.0f);
	} else {
		return false;
	}
	return true;
}

}  // namespace ei::script
