// Rules corrected by the accuracy audit against ei-rebuild
// (unreal/handoff/records/rebuild-accuracy-audit-2026-11-23.md). Each case cites the
// original's rule as ei-rebuild writes it and fails against the remake's earlier rule.
#include "../EIFormats.h"
#include "../EIFormats_nav.h"
#include "../EIFormats_shops.h"
#include "../EIFormats_spells.h"
#include "../EIFormats_timedspells.h"
#include "ei_test.h"

#include <algorithm>

using namespace ei;

// ACC-d895faa: ItemStock DrawMaterial (rebuild items/item_stock.cpp:52-72). For a prototype priced 700 the
// best unit price is 100 and the window is [60, 140]. The best material is always taken (110 %), the edges
// 10 %, outside the window 10 %. The remake's old rule gave 0 at the best price and 100 at the edges.
EI_TEST_CASE(testTraderMaterialChance, "trader material chance") {
	// 100 is just under the float best price 700 x 0.14285715 = 100.000005: 109.99999 truncates to 109, as in the
	// original; the old rule gave 0 here.
	CHECK(shops::materialChance(700.0f, 100.0f) == 109 && shops::materialChance(700.0f, 700.0f * 0.14285715f) == 110);
	CHECK(shops::materialChance(700.0f, 140.0f) == 10);
	CHECK(shops::materialChance(700.0f, 60.0f) == 10);
	// Halfway to an edge: 60, or 59 where the float best price (700 x 0.14285715) truncates down, as in the original.
	const int mid = shops::materialChance(700.0f, 120.0f);
	CHECK(mid >= 59 && mid <= 60 && shops::materialChance(700.0f, 80.0f) >= 59);
	CHECK(shops::materialChance(700.0f, 141.0f) == 10 && shops::materialChance(700.0f, 59.0f) == 10);
	CHECK(shops::materialChance(700.0f, 0.0f) == 10);
}

// ACC-3b3fc42: MapObject::AddEffect + RemoveOutdatedEffects (rebuild objects/map_object.cpp:38-56, :110-123).
// Each cast keeps its own copy; the kind acts with its strongest; each copy runs out on its own.
EI_TEST_CASE(testEffectCopiesStack, "effect copies stack") {
	spells::Buffs b;
	std::string name;
	spells::Buff strong, weak;
	CHECK(spells::buffOf("prot_fire", 30.0f, 10, false, name, strong) && name == "prot_fire" && strong.value == 30.0f);
	CHECK(spells::buffOf("prot_fire", 10.0f, 40, false, name, weak));
	spells::addBuff(b, name, strong);
	spells::addBuff(b, name, weak);  // weaker and longer: the old rule threw the 30 away
	CHECK(b.size() == 1 && spells::buffProtection(b, "fire") == 30.0f && b[name].held.size() == 1);
	for (int i = 0; i < 9; ++i) spells::tickBuffs(b);
	CHECK(spells::buffProtection(b, "fire") == 30.0f);
	bool changed = false;
	const std::vector<std::string> ended = spells::tickBuffs(b, &changed);  // the strong copy's 10 ticks are up
	CHECK(ended.empty() && changed && spells::buffProtection(b, "fire") == 10.0f && b[name].ticks == 30);
	// A recast of equal or greater value that lasts at least as long renews (drops) the older copy.
	spells::Buff same = weak;
	same.ticks = 50;
	spells::addBuff(b, name, same);
	CHECK(b[name].held.empty() && b[name].ticks == 50);
	// A shorter strong cast over a long weak one: the weak copy is left when it ends.
	spells::Buffs c;
	spells::addBuff(c, name, weak);
	spells::Buff brief = strong;
	brief.ticks = 2;
	spells::addBuff(c, name, brief);
	CHECK(spells::buffProtection(c, "fire") == 30.0f);
	spells::tickBuffs(c);
	spells::tickBuffs(c);
	CHECK(c.count(name) == 1 && spells::buffProtection(c, "fire") == 10.0f);
	// A different radius (MapEffect::strength) is not renewed.
	spells::Buff wide = same;
	wide.strength = 5.0f;
	spells::Buffs d;
	spells::addBuff(d, name, same);
	spells::addBuff(d, name, wide);
	CHECK(d[name].held.size() == 1 && spells::buffCopies(d[name]).size() == 2);
	// PAR-040ab49: the end flag (MapEffect::ending) must match too: a longer cast of the same power keeps an item's
	// constant "ic" copy, and a new constant copy keeps the cast (before: the older copy was dropped).
	{
		spells::Buff item = same;
		item.ending = true;
		spells::Buff cast = same;
		cast.ticks = 80;
		spells::Buffs e;
		spells::addBuff(e, name, item);
		spells::addBuff(e, name, cast);
		CHECK(spells::buffCopies(e[name]).size() == 2);
		spells::Buffs f;
		spells::addBuff(f, name, same);
		spells::Buff item2 = cast;
		item2.ending = true;
		spells::addBuff(f, name, item2);
		CHECK(spells::buffCopies(f[name]).size() == 2);
		spells::Buff item3 = item2;
		item3.ticks = 90;
		spells::addBuff(f, name, item3);  // a later constant copy still renews the earlier one
		CHECK(spells::buffCopies(f[name]).size() == 2);
	}
	// Every copy gone: the kind ends.
	spells::Buffs e;
	spells::Buff one = weak;
	one.ticks = 1;
	spells::addBuff(e, name, one);
	CHECK(spells::tickBuffs(e) == std::vector<std::string>{name} && e.empty());
}

// AUD-a9542e1: the Silence effect marks the unit silenced while it lasts, and only Silence does.
EI_TEST_CASE(testSilenceMarksSteps, "silence marks the unit's steps silent") {
	spells::Buffs b;
	std::string name;
	spells::Buff s;
	CHECK(spells::buffOf("stench", 5.0f, 2, false, name, s));
	spells::addBuff(b, name, s);
	CHECK(!spells::buffSilenced(b));
	CHECK(spells::buffOf("silence", 5.0f, 2, false, name, s) && name == "silence");
	spells::addBuff(b, name, s);
	CHECK(spells::buffSilenced(b));
	spells::tickBuffs(b);
	CHECK(spells::buffSilenced(b));
	spells::tickBuffs(b);
	CHECK(!spells::buffSilenced(b));
}

// ACC-99c04d2: Unit::SetStunned (rebuild objects/map_object.cpp:115-119, units/unit.cpp:171): the Stun spell
// and the teleport's arrival freeze the unit; the old rule only showed the stun.
EI_TEST_CASE(testStunFreezes, "stun freezes") {
	spells::Buffs b;
	std::string name;
	spells::Buff s;
	CHECK(spells::buffOf("stun", 5.0f, 3, false, name, s) && s.stun);
	CHECK(!spells::buffStunned(b));
	spells::addBuff(b, name, s);
	CHECK(spells::buffStunned(b));
	spells::tickBuffs(b);
	spells::tickBuffs(b);
	CHECK(spells::buffStunned(b));
	spells::tickBuffs(b);
	CHECK(!spells::buffStunned(b));
	// Teleport.lua: stunned for the cast's duration, at least 1 tick, power 16.
	const spells::Buff t = spells::teleportArrivalStun(0);
	CHECK(t.stun && t.ticks == 1 && t.value == 16.0f && spells::teleportArrivalStun(12).ticks == 12);
	spells::Buff en;
	CHECK(spells::buffOf("enlarge", 1.0f, 3, false, name, en) && !en.stun);
}

// ACC-4694014: UnitStats::Recompute's protect() and ApplyHit (rebuild units/unit_vitals.cpp:352-370,
// units/unit_hits.cpp:158-161): the effects' fire / acid / lightning protection joins the damage type's natural
// protection for every hit.
EI_TEST_CASE(testTypeProtection, "elemental protection per damage type") {
	spells::Buffs b;
	std::string name;
	spells::Buff fire, anti;
	CHECK(spells::buffOf("prot_fire", 12.0f, 10, false, name, fire));
	spells::addBuff(b, name, fire);
	CHECK(spells::buffTypeProtection(b, 3) == 12.0f && spells::buffTypeProtection(b, 4) == 0.0f && spells::buffTypeProtection(b, 5) == 0.0f);
	CHECK(spells::buffTypeProtection(b, 0) == 0.0f && spells::buffTypeProtection(b, 1) == 0.0f && spells::buffTypeProtection(b, 6) == 0.0f);
	CHECK(spells::buffOf("antimagic", 20.0f, 10, false, name, anti));
	spells::addBuff(b, name, anti);
	CHECK(spells::buffTypeProtection(b, 3) == 20.0f && spells::buffTypeProtection(b, 4) == 20.0f && spells::buffTypeProtection(b, 5) == 20.0f);
}

// ACC-a658b46: SplitHit's callers (rebuild assets/spells/*.lua): only the fireball, light strike, acid column,
// walls, poison cloud and campfire share their damage by the duration.
EI_TEST_CASE(testSplitByDuration, "damage split by duration") {
	for (const char* c : {"fireball", "inv_lit", "acid_column", "firewall", "litnwall", "acid_fog", "campfire"})
		CHECK(spells::splitsByDuration(c) && spells::splitDuration(c, 8) == 8);
	for (const char* c : {"lightning", "arrow", "acid_ray", "curse_magic", "rick_magic"})
		CHECK(!spells::splitsByDuration(c) && spells::splitDuration(c, 8) == 1);
	// A lightning with duration 8 strikes whole: power 20, armour 4 -> 16 (the old rule: 20 x 4/8 = 10 - 2 = 8).
	CHECK(spells::spellHit(20, spells::splitDuration("lightning", 8), 4, 0, 1).damage == 16.0f);
	CHECK(spells::spellHit(20, spells::splitDuration("fireball", 8), 4, 0, 1).damage == 8.0f);
}

// ACC-7fcc3b4: AIMap::StandsOnCheapCell and UnitServer::UpdateSneak (rebuild ai/ai_movement.cpp:109-123,
// combat/combat_motion.cpp:217-262): running only on cells cheaper than 12000; a runner on costly ground walks
// after 5 ticks and runs again on cheap ground.
EI_TEST_CASE(testTerrainGait, "terrain gait") {
	CHECK(!nav::runsOnCell(0));
	for (int v = 1; v <= 6; ++v) CHECK(!nav::runsOnCell(v));
	for (int v = 7; v <= 15; ++v) CHECK(nav::runsOnCell(v));
	nav::TerrainGait g;
	CHECK(!nav::terrainGaitStep(g, true, false));  // a walker on swamp does not start running
	CHECK(nav::terrainGaitStep(g, true, true) && g.running);
	for (int i = 0; i < 5; ++i) CHECK(nav::terrainGaitStep(g, true, false));  // 5 ticks of grace
	CHECK(!nav::terrainGaitStep(g, true, false) && !g.running);
	CHECK(nav::terrainGaitStep(g, true, true));  // back on cheap ground
	CHECK(!nav::terrainGaitStep(g, false, true) || g.wait > 0);
}

// ACC-288ae84: AggressionMode::Leave (rebuild ai/unit_ai_modes.cpp:326-329).
EI_TEST_CASE(testFightEndForgets, "fight end forgets the noticed point") {
	CHECK(play::forgetsNoticedAfterFight(true, true));
	CHECK(!play::forgetsNoticedAfterFight(true, false) && !play::forgetsNoticedAfterFight(false, true));
	// The reset suspicion no longer holds the hit's 1000 / -2 point: a new, weaker notice takes it.
	play::Suspicion s;
	CHECK(play::suspect(s, {10, 10}, 1000, -2, 0));
	CHECK(!play::suspect(s, {20, 20}, 900, -3, 1));
	s = play::Suspicion{};
	CHECK(play::suspect(s, {20, 20}, 900, -3, 1));
}

// ACC-4e79f64: StoreRecord -> UnitStats::RestoreSlots (rebuild world/world_quests.cpp:301, units/unit_vitals.cpp:265-274).
EI_TEST_CASE(testZoneExitRestoresSlots, "zone exit restores body slots") {
	std::array<play::SavedPart, 6> in{};
	in[0] = {0.5f, 3};
	in[1] = {0.1f, 3};
	in[2] = {0.0f, 1};  // severed
	in[3] = {1.0f, 3};
	in[4] = {0.3f, 2};
	in[5] = {1.0f, 0};  // no such part
	const auto out = play::restoredSlots(in);
	for (int i = 0; i < 5; ++i) CHECK(out[size_t(i)].state == 3 && out[size_t(i)].fraction == 1.0f);
	CHECK(out[5].state == 0);
}

// ACC-92a542a: AIMap's kind-3 occluder (rebuild ai/ai_refresh.cpp:55-57, :237-241). A cell under a lasting spell
// area costs double after the impassable test: still passable, but costlier, and back once the area ends.
EI_TEST_CASE(testSpellAreaCellCost, "spell area doubles cell cost") {
	nav::CellSource s;
	s.quadsX = s.quadsY = 32;
	s.vertexWidth = 33;
	s.maxAltitude = 51.1;
	s.heights.assign(size_t(33 * 33), 0.0f);
	s.costOf.fill(2);
	s.ground.assign(size_t(32 * 32), 0);
	nav::Grid grid;
	CHECK(grid.build(s, {}));
	play::Danger d;
	d.at = {8.0f, 8.0f};
	d.radius = 1.5f;
	const auto cells = play::dangerCells(d, grid.width(), grid.height());
	CHECK(!cells.empty());
	for (const auto& c : cells) CHECK(play::dangerCell(d, c[0], c[1]));
	CHECK(!play::dangerCell(d, 16 + 8, 16));  // far cells are not listed
	std::vector<int> index;
	for (const auto& c : cells) index.push_back(grid.indexOf({c[0], c[1]}));
	const int centre = grid.indexOf(nav::cellOf({8.0f, 8.0f}));
	const int before = grid.cellValue(centre, nav::WalkClass);
	grid.markSpellArea(index, +1);
	CHECK(grid.spellAreaAt(centre) && grid.special()[size_t(centre)]);
	const int during = grid.cellValue(centre, nav::WalkClass);
	CHECK(during != 0 && during != before);
	CHECK(nav::StepCostTable[during] > nav::StepCostTable[before]);
	grid.markSpellArea(index, +1);  // an overlapping second area
	grid.markSpellArea(index, -1);
	CHECK(grid.spellAreaAt(centre));
	grid.markSpellArea(index, -1);
	CHECK(!grid.spellAreaAt(centre) && grid.cellValue(centre, nav::WalkClass) == before);
}

// ACC-89377d0: UnitServer::LiftNearby (rebuild combat/combat_motion.cpp:356-386).
EI_TEST_CASE(testLiftNearby, "move order lifts units at the goal") {
	std::vector<nav::LiftCandidate> others(5);
	others[0] = {1, {10.0f, 10.0f}, false, false, false};  // an NPC at the goal
	others[1] = {2, {13.0f, 10.0f}, false, false, false};  // an NPC 3 m from it
	others[2] = {3, {20.0f, 10.0f}, false, false, false};  // an NPC 10 m away
	others[3] = {4, {0.0f, 1.0f}, true, true, false};      // a party member walking a move order
	others[4] = {5, {0.0f, 2.0f}, true, false, true};      // a party member following the mover
	std::vector<int> got = nav::liftNearby({0.0f, 0.0f}, {10.0f, 10.0f}, true, others);
	std::sort(got.begin(), got.end());
	CHECK((got == std::vector<int>{1, 2, 4, 5}));
	// A goal within 4 m lifts no one near it; the party rule still applies.
	got = nav::liftNearby({9.0f, 9.0f}, {10.0f, 10.0f}, false, others);
	CHECK((got == std::vector<int>{5}));
}

// ACC-2457ef6: UnitServer::RunTick's step noise on (world tick & speedClass) == 0 (rebuild combat/combat_update.cpp:105-107,
// combat/combat.cpp:563-572). Godot read the mask as a constant 15 (every 16th tick).
EI_TEST_CASE(testStepNoiseMask, "step noise follows the speed class") {
	CHECK(play::stepNoiseMask(true, 2.0f) == 15);  // acting
	CHECK(play::stepNoiseMask(false, 1.3f) == 0);
	CHECK(play::stepNoiseMask(false, 1.2f) == 1 && play::stepNoiseMask(false, 0.7f) == 1);
	CHECK(play::stepNoiseMask(false, 0.6f) == 3 && play::stepNoiseMask(false, 0.31f) == 3);
	CHECK(play::stepNoiseMask(false, 0.3f) == 7 && play::stepNoiseMask(false, 0.16f) == 7);
	CHECK(play::stepNoiseMask(false, 0.15f) == 15 && play::stepNoiseMask(false, 0.0f) == 15);
	int noises = 0;
	for (int tick = 1; tick <= 64; ++tick) noises += (tick & play::stepNoiseMask(false, 0.4f)) == 0 ? 1 : 0;
	CHECK(noises == 16);  // a runner at 0.4 every 4th tick, not every 16th
}

// ACC-edd7267: the hit roll's speed term (555bd0 AttackParams.speed) is a weapon weight, not the attack rate.
EI_TEST_CASE(testHitSpeedTerm, "hit roll speed is a weapon weight") {
	CHECK(play::hitSpeed(true, true, 6.0f, 2.0f) == 6.0f);    // a named unit holding a weapon item: its weight
	CHECK(play::hitSpeed(false, true, 6.0f, 2.0f) == 2.0f);   // anyone else: the prototype's weapon_weight
	CHECK(play::hitSpeed(true, false, 6.0f, 2.0f) == 2.0f);
	const Vec2 a = play::hitAdjustment(1.5f, 0.5f, play::hitSpeed(true, true, 6.0f, 2.0f), 8.0f);
	CHECK(near(a.y, 6.0f / 160.0f));
}

// ACC-71015af: UnitServer::RefreshVitals rescales a pending strike by old / new rate, rounded half to even.
EI_TEST_CASE(testStrikeRescale, "pending strike rescales with the rate") {
	CHECK(play::rescaledStrikeTicks(40.0f, 15.0f, 30.0f) == 20.0f);
	CHECK(play::rescaledStrikeTicks(5.0f, 15.0f, 30.0f) == 2.0f);
	CHECK(play::rescaledStrikeTicks(10.0f, 20.0f, 10.0f) == 20.0f);
	CHECK(play::rescaledStrikeTicks(7.0f, 15.0f, 0.0f) == 7.0f);
}

// ACC-53f4846: PlaceInLine puts the i-th party unit i x 1.2 m behind the deploy rotation (angle + pi); Redeploy's
// angle is #deployangle, else atan2(start - map centre) - pi / 2.
EI_TEST_CASE(testDeployLine, "party deploys in a line behind the entrance") {
	const Vec2 a = play::deployLine({10.0f, 20.0f}, 0, 0.0f);
	CHECK(near(a.x, 10.0f) && near(a.y, 20.0f));
	const Vec2 b = play::deployLine({10.0f, 20.0f}, 2, 0.0f);  // angle 0: the line runs along -x
	CHECK(near(b.x, 7.6f) && near(b.y, 20.0f));
	const Vec2 c = play::deployLine({10.0f, 20.0f}, 1, 1.5707964f);  // angle pi / 2: along -y
	CHECK(near(c.x, 10.0f) && near(c.y, 18.8f));
	daylight::Zone z;
	z.exits.emplace_back();
	CHECK(near(daylight::deployLineRadians(z, 1, {100.0f, 50.0f}, 100.0f, 100.0f), -1.5707964f));  // east of centre
	z.exits[0].hasDeployAngle = true;
	z.exits[0].deployAngle = 90.0f;
	CHECK(near(daylight::deployLineRadians(z, 1, {100.0f, 50.0f}, 100.0f, 100.0f), 1.5707964f));
}

// ACC-53f4846: the chase leads round(gap metres / (cells a tick)) ticks, 2..64, half the real time to close.
EI_TEST_CASE(testChaseLead, "chase leads by the original's cell-speed ticks") {
	CHECK(nav::chaseLeadTicks(4.0f, 0.08f) == 25);   // 4 m at 0.08 m a tick takes 50 ticks; the original leads 25
	CHECK(nav::chaseLeadTicks(0.05f, 0.08f) == 2);   // at least 2
	CHECK(nav::chaseLeadTicks(40.0f, 0.08f) == 64);  // at most 64
	CHECK(nav::chaseLeadTicks(1.0f, 0.0f) == 10);    // closing at least 0.1 cells a tick
}

EI_TEST_CASE(testBuffEndsThisTick, "buffEndsThisTick: any copy whose counter runs out on this tick (AUD-5b1480d)") {
	ei::spells::Buffs b;
	ei::spells::Buff s; s.ticks = 5; s.value = 1;
	ei::spells::addBuff(b, "speed", s);
	CHECK(!ei::spells::buffEndsThisTick(b));
	ei::spells::Buff w; w.ticks = 1; w.value = 0.5f;
	ei::spells::addBuff(b, "speed", w);  // a weaker, shorter copy held beside the strong one
	CHECK(ei::spells::buffEndsThisTick(b));
	ei::spells::tickBuffs(b);
	CHECK(!ei::spells::buffEndsThisTick(b) && b.count("speed") == 1);
	CHECK(!ei::spells::buffEndsThisTick({}));
}

// PAR-add4717: RedeployParty put the second member on the first one's spot ((1 % 3 - 1, 1 / 3) = (0, 0)).
EI_TEST_CASE(testRedeploySlotsApart, "redeployed members stand on separate spots") {
	std::vector<Vec2> spots;
	for (int s = 0; s < 9; ++s) spots.push_back(daylight::redeploySlotOffset(s));
	CHECK(spots[0].x == 0.0f && spots[0].y == 0.0f);
	CHECK(spots[1].x == -1.5f && spots[1].y == 0.0f);  // the left-hand cell (before: the centre again)
	CHECK(spots[2].x == 1.5f && spots[2].y == 0.0f);
	for (size_t i = 0; i < spots.size(); ++i)
		for (size_t j = i + 1; j < spots.size(); ++j) CHECK(spots[i].x != spots[j].x || spots[i].y != spots[j].y);
}
