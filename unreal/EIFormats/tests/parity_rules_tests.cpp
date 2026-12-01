// Faults the parity scenarios (tools/parity/unreal_side.py) found in the rules
// library. Every expected value is the original executable's, from the retained
// capture of 2026-10-21 (tools/parity/native.py under Unicorn), named by scenario.
#include "../EIFormats.h"
#include "../EIFormats_fog.h"
#include "../EIFormats_nav.h"
#include "../EIFormats_script_queries.h"
#include "../EIFormats_spells.h"
#include "../EIFormats_talk.h"
#include "../EIScript.h"
#include "ei_test.h"

#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace ei;

namespace {
float fromBits(uint32_t u) { float f; std::memcpy(&f, &u, 4); return f; }
uint32_t toBits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }

script::Node numberNode(float v) { script::Node n; n.num = v; return n; }
script::Node stringNode(const std::string& s) { script::Node n; n.kind = script::Node::Str; n.text = s; return n; }
script::Node callNode(const std::string& name, std::vector<script::Node> args) {
	script::Node n;
	n.kind = script::Node::Call;
	n.text = name;
	n.args = std::move(args);
	return n;
}
void setVar(script::VM& vm, const std::string& key, float value) {
	script::VM::Instance scratch;
	vm.eval(callNode("GSSetVar", {numberNode(0), stringNode(key), numberNode(value)}), scratch);
}
}  // namespace

// body_health/varied_body_000, step 9 to 10: the part's new maximum is rounded to
// float32 only when stored; the current value's ratio uses the unrounded one.
EI_TEST_CASE(testBodyRescaleRatio, "parity: body rescale ratio rounds once") {
	play::Body b;
	b.empty = false;
	b.maxHp = fromBits(1130800111);
	const uint32_t cur[6] = {1125496754, 3271528211, 1110890661, 3269187920, 1107532789, 3262890117};
	const uint32_t max[6] = {1129241592, 1126606032, 1117639183, 1132579893, 1116405300, 1130001571};
	const int state[6] = {3, 1, 0, 3, 1, 3};
	const double size[6] = {0.49643060850160375, 0.5649020053106824, 0.45911899309722126, 0.898541003009849, 0.6716050494945154, 1.8011596430123078};
	for (size_t i = 0; i < 6; ++i) {
		b.parts[i].state = state[i];
		b.parts[i].cur = fromBits(cur[i]);
		b.parts[i].max = fromBits(max[i]);
		b.parts[i].size = float(size[i]);
	}
	play::setBodyMaxHp(b, float(327.2913838302875));
	CHECK(toBits(b.maxHp) == 1134798156u);
	const uint32_t wantCur[6] = {1129327481, 3279615498, 1110890661, 3277615476, 1127757963, 3281408869};
	const uint32_t wantMax[6] = {1133498224, 1134798156, 1117639183, 1140991495, 1136823917, 1149399457};
	for (size_t i = 0; i < 6; ++i) {
		CHECK(toBits(b.parts[i].cur) == wantCur[i]);
		CHECK(toBits(b.parts[i].max) == wantMax[i]);
	}
}

// 0x525800: factor x max + cur keeps the x87 sum and rounds once. A float32 product
// first gives 71.28863525 here; the once-rounded value is 71.28864288.
EI_TEST_CASE(testHealRoundsOnce, "parity: heal rounds the sum once") {
	play::Body b;
	b.empty = false;
	b.maxHp = 1.0f;
	b.parts[0].state = 3;
	b.parts[0].lethal = 1.0f;
	b.parts[0].cur = 19.67900848388672f;
	b.parts[0].max = 94.52342224121094f;
	play::healBody(b, 0.5459983348846436f);
	CHECK(toBits(b.parts[0].cur) == 1116640201u);
}

// sight_factor/seeded_010.
EI_TEST_CASE(testSightFactorRoundsOnce, "parity: sight factor rounds once") {
	const float factor = fog::sightFactor(float(0.17852338747791752), float(45.66023484444705), float(0.761074877787859));
	CHECK(toBits(factor) == 1060106035u);
}

// dialogue_topics/many_topics and its reversal: the native table's order, whatever
// order the script set them in, not the names' order.
EI_TEST_CASE(testTopicsInNativeHashOrder, "parity: topics in the native GS hash order") {
	const char* ids[] = {"hello", "work", "quest", "rumours", "s1", "s2", "s10", "z9", "a0"};
	const std::vector<std::string> want = {"a0", "s1", "s2", "quest", "z9", "hello", "rumours", "work", "s10"};
	for (int reversed = 0; reversed < 2; ++reversed) {
		script::VM vm(script::Program{}, nullptr);
		for (int k = 0; k < 9; ++k) setVar(vm, std::string("b.smith.") + ids[reversed ? 8 - k : k], 1.0f);
		const auto topics = talk::pending(vm.gsVarList("b.", true), "Smith", script::nameId("Smith"));
		CHECK(topics.size() == want.size());
		for (size_t k = 0; k < want.size() && k < topics.size(); ++k) CHECK(topics[k].id == want[k]);
	}
}

// dialogue_zone/many_b_keys: more than 193 keys grow the table, but the zone's check
// copies only its own b.<zone> keys into a fresh 193-bucket table: "first" plays,
// where every b.* key's copy (389 buckets) would have started "second".
EI_TEST_CASE(testGsTableGrowsAndClears, "parity: GS table growth and clearing") {
	script::VM vm(script::Program{}, nullptr);
	for (int i = 0; i < 100; ++i) setVar(vm, "b.npc" + std::to_string(i) + ".t" + std::to_string(i), 2.0f);
	setVar(vm, "b.zone1.first", 1.0f);
	for (int i = 100; i < 200; ++i) setVar(vm, "b.npc" + std::to_string(i) + ".t" + std::to_string(i), 2.0f);
	setVar(vm, "b.zone1.second", 1.0f);
	CHECK(vm.gsTable.capacity == 389u && vm.gsTable.count == 202);
	CHECK(talk::zoneBriefing(vm.gsVarList("b.zone1", true), "zone1") == "b.zone1.first");
	CHECK(talk::zoneBriefing(vm.gsVarList("b.", true), "zone1") == "b.zone1.second");
	// A zero leaves the table, and a read is +0 whatever the sign written (quest_cmd_gsvar/fuzz_2).
	setVar(vm, "b.zone1.first", -0.0f);
	CHECK(vm.gsTable.count == 201);
	script::VM::Instance scratch;
	const script::Value read = vm.eval(callNode("GSGetVar", {numberNode(0), stringNode("b.zone1.first")}), scratch);
	CHECK(toBits(script::VM::num(read)) == 0u);
	CHECK(talk::zoneBriefing(vm.gsVarList("b.zone1", true), "zone1") == "b.zone1.second");
	// A write that went straight to the store (a load) joins on the next read.
	vm.vars["b.loaded.x"] = 1.0f;
	bool found = false;
	for (const auto& entry : vm.gsVarList("b.", false)) found = found || entry.first == "b.loaded.x";
	CHECK(found);
}

// npc_ai_suspicion/help_radius_7_d7: a friend exactly at the help radius is not called.
EI_TEST_CASE(testHelpRadiusStrict, "parity: the help radius is strict") {
	std::vector<play::Listener> units(2);
	units[0].side = units[1].side = 1;
	units[1].pos = {7.0f, 0.0f, 0.0f};
	const auto friends = [](int, int) { return 0; };
	std::vector<play::DelayedSound> sounds;
	play::callForHelp(sounds, units, 0, {3.0f, 4.0f}, -1, 7.0f, friends);
	CHECK(sounds.empty());
	units[1].pos = {6.9f, 0.0f, 0.0f};
	play::callForHelp(sounds, units, 0, {3.0f, 4.0f}, -1, 7.0f, friends);
	CHECK(sounds.size() == 1 && sounds[0].unit == 1);
}

// script_random/maximum_-2 (Lost in Astral): its helper adds a lower bound of 0.
EI_TEST_CASE(testAstralRandomZero, "parity: Lost in Astral Random has no negative zero") {
	CHECK(toBits(script::randomValue(-2.0f, 0u, true)) == 0u);
	CHECK(toBits(script::randomValue(-2.0f, 0u, false)) == 0x80000000u);
	// Its divisor is 2^32 - 1: the top word reaches the maximum itself.
	CHECK(script::randomValue(1000.0f, 0xffffffffu, true) == 1000.0f);
}

// attack_chance: the exact ratio (a float32 is 1e-8 away, past the contract's 1e-12).
EI_TEST_CASE(testHitProbabilityExact, "parity: hit probability is an exact ratio") {
	const Vec2 adjust = play::hitAdjustment(1.0f, 0.5f, 15.0f, 15.0f);
	CHECK(play::hitProbability(41, 40, 40.0f, adjust) == 20.0 / 41.0);
	CHECK(play::hitChance(41, 40, 40.0f, adjust) == float(20.0 / 41.0));
	CHECK(play::hitProbability(0, 0, 40.0f, adjust) == 1.0);
}

// faction_relation: the first change makes the default matrix explicit.
EI_TEST_CASE(testSetRelation, "parity: relation rows change one way") {
	Mob mob;
	CHECK(mob.relation(3, 3) == 0 && mob.relation(3, 4) == 1);
	mob.setRelation(3, 4, 2);
	CHECK(mob.relation(3, 4) == 2 && mob.relation(4, 3) == 1 && mob.relation(3, 3) == 0 && mob.relation(31, 31) == 0);
	mob.setRelation(32, 0, 2);  // out of range: nothing
	CHECK(mob.relation(0, 0) == 0);
}

// cast_rank/dead_nodes: the walk reports the dead candidates it passed.
EI_TEST_CASE(testCastPickPassedDead, "parity: cast pick reports the dead it passed") {
	std::vector<spells::CastCandidate> pool(4);
	pool[0] = {0, 0, 0, true, false};
	pool[1] = {8, 0, 0, false, false};
	pool[2] = {2, 0, 0, false, true};
	pool[3] = {1, 0, 0, true, false};
	std::vector<int> passed;
	CHECK(spells::castPick(pool, 0, 0, 0, &passed) == 2);  // the target ends the walk
	CHECK(passed.size() == 1 && passed[0] == 0);
	CHECK(spells::castPick(pool, 0, 0, 0) == 2);
}

// path_refine with supplied arrays: a plain straight route costs its steps and stays.
EI_TEST_CASE(testRefineSupplied, "parity: turn refinement over supplied arrays") {
	nav::TurnFixture f;
	f.width = f.height = 32;
	f.cls = 3;
	f.threshold = 24;
	f.land.assign(1024, 0);
	f.cost.assign(1024, nav::StepCostTable[14]);
	f.heightSteps.assign(1024, 0);
	f.stamps.assign(1024, 0);
	f.slope.assign(2049, 1024);
	const std::vector<int32_t> cells = {15 * 32 + 15, 15 * 32 + 16, 15 * 32 + 17};
	std::vector<int32_t> out;
	int cost = 0;
	CHECK(nav::Grid::refineSupplied(f, cells, 0.0, {8.75f, 7.75f}, false, &out, &cost));
	CHECK(out == cells);
	CHECK(cost > 0 && cost < nav::NoRoute);
}

// The object builtins' answers for a missing reference and a corpse (vm.gd _call).
namespace {
class TwoObjects : public script::QueryFacts {
public:
	script::ObjectFacts object(int64_t id) const override {
		script::ObjectFacts f;
		if (id == 7) {
			f.exists = f.unit = f.alive = true;
			f.x = 3;
			f.y = 4;
			f.hp = 6;
			f.maxHp = 9;
		} else if (id == 8) {
			f.exists = f.tomb = f.looted = true;
		}
		return f;
	}
	float groundHeight(float, float) const override { return 2.5f; }
	double quantizedHeight(float, float) const override { return 2.5; }
	int leverState(int64_t id) const override { return id == 7 ? 2 : 0; }
	float money() const override { return 50; }
	bool hasQuestItem(const script::Value&) const override { return true; }
	float worldHour() const override { return 25.5f; }
	int partyCount() const override { return 2; }
	int64_t partyMember(int k) const override { return k == 0 ? 7 : k == 1 ? 8 : 0; }
	bool partyMemberAlive(int k) const override { return k == 0; }
	bool rosterAway() const override { return false; }
};
float queryNumber(const char* name, std::vector<script::Value> args) {
	TwoObjects w;
	script::Value out;
	const bool known = script::objectQuery(name, args, w, out);
	CHECK(known);
	return script::VM::num(out);
}
}  // namespace

EI_TEST_CASE(testObjectQueries, "parity: object builtins on missing and dead objects") {
	using script::Value;
	const Value unit = Value::object(7), corpse = Value::object(8), gone = Value::object(9), none;
	CHECK(queryNumber("DistanceUnitPoint", {unit, Value::number(0), Value::number(0)}) == 5.0f);
	CHECK(queryNumber("DistanceUnitPoint", {gone, Value::number(0), Value::number(0)}) == 1e30f);
	CHECK(queryNumber("DistanceUnitUnit", {unit, none}) == 1e30f);
	CHECK(queryNumber("WasLooted", {gone}) == 1.0f && queryNumber("WasLooted", {none}) == 1.0f && queryNumber("WasLooted", {corpse}) == 1.0f && queryNumber("WasLooted", {unit}) == 0.0f);
	CHECK(queryNumber("IsDead", {corpse}) == 1.0f && queryNumber("IsDead", {gone}) == 0.0f && queryNumber("IsAlive", {corpse}) == 0.0f);
	CHECK(queryNumber("HP", {corpse}) == 0.0f && queryNumber("HP", {unit}) == 6.0f && queryNumber("MaxHP", {unit}) == 9.0f);
	CHECK(queryNumber("GetObjectID", {gone}) == 0.0f && queryNumber("GetObjectID", {unit}) == 7.0f);
	CHECK(queryNumber("GetLeverState", {none}) == 0.0f && queryNumber("GetLeverState", {unit}) == 2.0f);
	CHECK(queryNumber("UnitInSquare", {unit, Value::number(3), Value::number(4), Value::number(3), Value::number(4)}) == 1.0f);
	CHECK(queryNumber("UnitInSquare", {none, Value::number(0), Value::number(0), Value::number(9), Value::number(9)}) == 0.0f);
	CHECK(queryNumber("GetMoney", {Value::number(1)}) == 0.0f && queryNumber("GetMoney", {Value::number(0)}) == 50.0f);
	CHECK(queryNumber("GetWorldTime", {}) == 1.5f);
	CHECK(queryNumber("GetMercsNumber", {Value::number(0)}) == 0.0f);
	TwoObjects w;
	Value out;
	CHECK(!script::objectQuery("NoSuchBuiltin", {}, w, out));
	// AUD-d1295da: outside a session another player has no story party, as before.
	CHECK(script::objectQuery("GetUnitOfPlayer", {Value::number(2), Value::number(0)}, w, out) && out.kind != Value::Obj);
	CHECK(queryNumber("GetMercsNumber", {Value::number(2)}) == 0.0f);
}

namespace {
// A co-op session whose seat 2 is a player: its records are the shared story party (vm.gd _story_records).
class SeatedSession : public TwoObjects {
public:
	bool storyPlayer(int player) const override { return player == 0 || player == 2; }
};
}  // namespace

EI_TEST_CASE(testStoryPlayerQueries, "parity: a seated co-op player's story party") {
	using script::Value;
	SeatedSession w;
	Value out;
	CHECK(script::objectQuery("GetUnitOfPlayer", {Value::number(2), Value::number(0)}, w, out) && out.kind == Value::Obj && out.obj == 7);
	CHECK(script::objectQuery("GetUnitOfPlayer", {Value::number(3), Value::number(0)}, w, out) && out.kind != Value::Obj);
	Value two, zero;
	CHECK(script::objectQuery("GetMercsNumber", {Value::number(2)}, w, two) && script::objectQuery("GetMercsNumber", {Value::number(0)}, w, zero));
	CHECK(script::VM::num(two) == script::VM::num(zero));
}

EI_TEST_CASE(testLmpPlayerQueries, "parity: LMP queries select the requested player's roster") {
	class SeparateParties : public SeatedSession {
	public:
		int64_t playerMember(int player, int slot) const override {
			const std::vector<int64_t> members = player == 2 ? std::vector<int64_t>{201, 202, 203} : std::vector<int64_t>{100};
			return slot >= 0 && size_t(slot) < members.size() ? members[size_t(slot)] : 0;
		}
		int livingMembers(int player) const override { return player == 2 ? 2 : 1; }
	} world;
	using script::Value;
	auto query = [&](const char* name, int player, int slot = 0) {
		Value out;
		CHECK(script::objectQuery(name, {Value::number(float(player)), Value::number(float(slot))}, world, out));
		return out;
	};
	CHECK(query("GetUnitOfPlayer", 0).obj == 100);
	CHECK(query("GetUnitOfPlayer", 2).obj == 201);
	CHECK(query("GetUnitOfPlayer", 2, 2).obj == 203);
	CHECK(query("GetUnitOfPlayer", 2, 3).kind != Value::Obj);
	CHECK(query("GetUnitOfPlayer", 3).kind != Value::Obj);
	{
		// AUD-97785f7: the slot rounds half to even (before: 1.6 truncated to slot 1); the player truncates.
		Value out;
		CHECK(script::objectQuery("GetUnitOfPlayer", {Value::number(2.0f), Value::number(1.6f)}, world, out) && out.obj == 203);
		CHECK(script::objectQuery("GetUnitOfPlayer", {Value::number(2.0f), Value::number(0.5f)}, world, out) && out.obj == 201);
		CHECK(script::objectQuery("GetUnitOfPlayer", {Value::number(2.0f), Value::number(1.5f)}, world, out) && out.obj == 203);
		CHECK(script::objectQuery("GetUnitOfPlayer", {Value::number(2.0f), Value::number(2.6f)}, world, out) && out.kind != Value::Obj);
		CHECK(script::objectQuery("GetUnitOfPlayer", {Value::number(2.9f), Value::number(0.0f)}, world, out) && out.obj == 201);
	}
	// AUD-818a5a1: SetDiplomacy's sign; the alarm queries' index rounding.
	CHECK(script::diplomacyFromScript(0.5f) == 0 && script::diplomacyFromScript(-0.5f) == 2 && script::diplomacyFromScript(0.0f) == 1);
	CHECK(script::alarmQueryIndex(1.5f) == 2 && script::alarmQueryIndex(3.5f) == 4 && script::alarmQueryIndex(2.5f) == 2 && script::alarmQueryIndex(1.4f) == 1);
	CHECK(script::VM::num(query("GetMercsNumber", 0)) == 0);
	CHECK(script::VM::num(query("GetMercsNumber", 2)) == 1);
	CHECK(script::VM::num(query("GetMercsNumber", 3)) == 0);
}

namespace {
// A party of the given life states, slot 0 the protagonist.
class LivingParty : public TwoObjects {
public:
	explicit LivingParty(std::vector<bool> alive) : alive_(std::move(alive)) {}
	int partyCount() const override { return int(alive_.size()); }
	int64_t partyMember(int k) const override { return 100 + k; }
	bool partyMemberAlive(int k) const override { return alive_[size_t(k)]; }
private:
	std::vector<bool> alive_;
};
float mercs(std::vector<bool> alive, float player = 0) {
	LivingParty w(std::move(alive));
	script::Value out;
	CHECK(script::objectQuery("GetMercsNumber", {script::Value::number(player)}, w, out));
	return script::VM::num(out);
}
}  // namespace

EI_TEST_CASE(testMercsNumberOriginal, "parity: GetMercsNumber counts the living party less the player (AUD-94dd4e0)") {
	// docs/original-parity-quest-query.md, the original's executed cases.
	CHECK(mercs({true, true, true}) == 2.0f);
	CHECK(mercs({true}) == 0.0f);
	CHECK(mercs({false}) == -1.0f);                 // GetMercsNumber_solo_dead
	CHECK(mercs({false, true}) == 0.0f);            // GetMercsNumber_dead_hero
	CHECK(mercs({false, false, false}) == -1.0f);   // GetMercsNumber_all_dead
	CHECK(mercs({false, true, true}) == 1.0f);      // the audit's dead protagonist with two mercenaries
	CHECK(mercs({true, false, true}) == 1.0f);
	CHECK(mercs({true, true}, 1) == 0.0f);          // no such player
}
