// Spell, item and progression rules (EIFormats_progression.h) and the camp's
// charge-keeping item strings (Session "equip" / "unequip", Items.with_wear).
#include "../EIFormats_camp.h"
#include "../EIFormats_progression.h"
#include "../EIFormats_shops.h"
#include "ei_test.h"

using namespace ei;
namespace pr = ei::progression;

EI_TEST_CASE(testProgressionCamp, "progression camp available") {
	CHECK(pr::campAvailable(true, false));   // a village
	CHECK(pr::campAvailable(false, true));   // the global map's camp, from a field zone
	CHECK(!pr::campAvailable(false, false)); // the field: belt only
}

EI_TEST_CASE(testProgressionCharges, "progression charge stays on the item") {
	// The bag's string goes on with its charge; wear rides apart on the hero.
	CHECK(shops::repaired("sw.iron|weak{it}@2.5~4.0") == "sw.iron|weak{it}@0~4.0");
	CHECK(camp::wearOf("sw.iron|weak{it}@2.5~4.0") == 2.5f);
	// A worn piece's entry comes off with both.
	CHECK(camp::withWear("sw@0~4.0", 2.5f) == "sw@2.5~4.0");
	CHECK(camp::withWear("sw@0~4.0", 0.0f) == "sw@0~4.0");
	CHECK(camp::withWear("sw@1.0~4.0", 2.0f) == "sw@2.0~4.0");
	CHECK(camp::withWear("sw", 0.0f) == "sw");
	CHECK(camp::withWear("sw", 2.0f) == "sw@2.0");
	CHECK(camp::wearOf(camp::withWear("sw@0~4.0", 2.5f)) == 2.5f);
	// Discharged gear is the same piece: the exact string, else the plain item.
	const std::vector<std::string> worn = {"axe", "sw@0~4.0", "SW", "cap@0~1.5"};
	CHECK(camp::findEntry(worn, "sw@0~4.0") == 1);
	CHECK(camp::findEntry(worn, "sw") == 2);       // exact (case-insensitive) first
	CHECK(camp::findEntry(worn, "cap") == 3);      // a discharged piece does not stick
	CHECK(camp::findEntry(worn, "cap@2.0") == 3);
	CHECK(camp::findEntry(worn, "bow") == -1);
}

EI_TEST_CASE(testProgressionExperience, "progression experience members") {
	// Living party units share; a dead hero or mercenary while revival is on.
	CHECK(pr::sharesExperience(true, false, false, true));
	CHECK(pr::sharesExperience(true, true, true, true));
	CHECK(!pr::sharesExperience(true, true, false, true));  // revival off
	CHECK(!pr::sharesExperience(true, true, true, false));  // a dead pet or script unit
	CHECK(pr::sharesExperience(true, false, true, false));  // a living pet
	CHECK(!pr::sharesExperience(false, false, true, true)); // not in the party
}

EI_TEST_CASE(testProgressionNetworkShares, "network experience weighted by sqrt of experience after debt") {
	// AUD-33f4615: 120 XP between heroes at 100 and 900 total gives 30 / 90 (0x5911c0), not 60 / 60.
	const auto even = pr::networkShares(120.0f, {pr::networkWeight(100.0f, 0.0f), pr::networkWeight(900.0f, 0.0f)});
	CHECK(even.size() == 2 && std::fabs(even[0] - 30.0f) < 1e-3f && std::fabs(even[1] - 90.0f) < 1e-3f);
	// A debt lowers the weight: 1000 - 100 weighs as 900; a debt above the total weighs 0.
	CHECK(pr::networkWeight(1000.0f, 100.0f) == 30.0f && pr::networkWeight(50.0f, 80.0f) == 0.0f);
	// Two fresh heroes: the 0.01 floor, nothing paid (as the original).
	const auto fresh = pr::networkShares(120.0f, {0.0f, 0.0f});
	CHECK(fresh[0] == 0.0f && fresh[1] == 0.0f);
}

EI_TEST_CASE(testProgressionStrikes, "progression lasting strike attribution") {
	// The caster stays the killer on a later strike but is no attacker.
	const pr::StrikeAttribution later = pr::strikeAttribution(true, true);
	CHECK(later.killerIsCaster && !later.namesAttacker);
	const pr::StrikeAttribution first = pr::strikeAttribution(true, false);
	CHECK(first.killerIsCaster && first.namesAttacker);
	const pr::StrikeAttribution none = pr::strikeAttribution(false, true);
	CHECK(!none.killerIsCaster && !none.namesAttacker);
	CHECK(pr::ownerOnlyCallsForHelp(true) && !pr::ownerOnlyCallsForHelp(false));
}

EI_TEST_CASE(testProgressionProvoking, "progression provoking effects") {
	for (const char* code : {"stench", "stun", "weak", "feeblemind", "slow", "shrink"}) CHECK(pr::provokingEffect(code));
	for (const char* code : {"speed", "strength", "healing", "enlarge", "invisibility", "charm", "vision_fog", "arrow"}) CHECK(!pr::provokingEffect(code));
}

EI_TEST_CASE(testProgressionTheft, "progression failed theft and robbed corpses") {
	CHECK(pr::theftHates(2, 0, 1));   // neutral: marked
	CHECK(!pr::theftHates(2, 0, 0));  // PAR-2fd638e: allied by diplomacy: spared (before: marked)
	CHECK(pr::theftHates(2, 0, 2));   // already enemies: marked again, harmless (game.exe OnAttack)
	CHECK(!pr::theftHates(0, 0, 0));  // the same side
	// A robbed corpse stays lootable, gives nothing, and is removed by the click.
	CHECK(pr::lootable(true, false));
	CHECK(!pr::lootable(false, false) && !pr::lootable(true, true));
	CHECK(pr::lootGives(false) && !pr::lootGives(true));
}

EI_TEST_CASE(testProgressionActivity, "progression trap wake pass") {
	CHECK(pr::activityApplies("game") && !pr::activityApplies("brief") && !pr::activityApplies("edge") && !pr::activityApplies(""));
	CHECK(near(pr::wakeRadius(15.0f, 0.0f), 50.0f) && near(pr::wakeRadius(10.0f, 40.0f), 100.0f));
	// ACC-53f4846 (58d3d0): 16 m sectors. r = 50 m: r x 0.03125 = 1.5625 sectors, so offsets up to |d| = 2 on an
	// axis (e = 1), and (2, 2) as sqrt(2) < 1.5625; (3, 0) has e = 2, too far.
	const float r = 50.0f;
	CHECK(pr::wakesCell(10, 10, r, 10, 10));
	CHECK(pr::wakesCell(10, 10, r, 40, 10));    // sector +2
	CHECK(pr::wakesCell(10, 10, r, 40, 40));    // sectors +2, +2
	CHECK(!pr::wakesCell(10, 10, r, 56, 10));   // sector +3
	CHECK(!pr::wakesCell(10, 10, r, 40, 56));   // sectors +2, +3: sqrt(1 + 4) > 1.5625
	CHECK(!pr::wakesCell(10, 10, r, 70, 10));   // 60 m: sector +4 (32 m cells woke it)
	CHECK(pr::wakesCell(100, 100, r, 70, 100)); // sector -2
	// By sector, not by distance: a corner of the next sector's neighbour, 47 m away.
	CHECK(pr::wakesCell(0.5f, 0.5f, r, 47.5f, 0.5f));
	// Never beyond ten sectors, whatever the radius.
	CHECK(!pr::wakesCell(0, 0, 1000.0f, 180.0f, 0));
	CHECK(pr::wakesCell(0, 0, 1000.0f, 165.0f, 0));  // sector 10
}

EI_TEST_CASE(testProgressionDrawbridge, "progression drawbridge fast drop") {
	CHECK(pr::fastDrop(0, 2, "stbr9"));
	CHECK(!pr::fastDrop(1, 2, "stbr9"));    // Original timing
	CHECK(!pr::fastDrop(0, 3, "stbr9"));    // three states
	CHECK(!pr::fastDrop(0, 2, "door1"));    // only the moving Orc drawbridge
	CHECK(pr::fastDropTime(10.0f) == 6.0f && pr::fastDropTime(4.0f) == 4.0f && pr::fastDropTime(0.0f) == 0.0f);
	CHECK(pr::fastDropTotal(10.0f) == 6 && pr::fastDropTotal(3.5f) == 4 && pr::fastDropTotal(0.0f) == 0);
	// Lowering (to 0) and raising (to 1) both hold the raised shape while moving.
	CHECK(pr::fastDropPhysical(1.0f, 0.0f, 6) == 1.0f);
	CHECK(pr::fastDropPhysical(0.0f, 1.0f, 6) == 1.0f);
	CHECK(pr::fastDropPhysical(0.4f, 0.0f, 6) == 1.0f);  // interrupted: still raised
	CHECK(pr::fastDropPhysical(1.0f, 0.0f, 0) == 0.0f);  // at once
	CHECK(pr::fastDropPhysical(0.0f, 0.0f, 6) == 0.0f);  // already there
}

EI_TEST_CASE(testProgressionVision, "progression vision fog cells") {
	pr::VisionParams p;
	p.x = 10.0f;
	p.y = 10.0f;
	p.forwardX = 1.0f;
	p.forwardY = 0.0f;
	p.sight = 3.0f;
	p.visionArcDegrees = 180.0f;
	p.gridX = 100;
	p.gridY = 100;
	auto clear = [](float, float, float) { return 1.0f; };
	const auto has = [](const std::vector<std::pair<float, float>>& cells, float x, float y) {
		for (const auto& c : cells) if (near(c.first, x) && near(c.second, y)) return true;
		return false;
	};
	const auto front = pr::visionCells(p, clear);
	CHECK(!front.empty());
	CHECK(has(front, 12.0f, 10.0f) && has(front, 13.0f, 10.0f));
	CHECK(!has(front, 13.5f, 10.0f));          // beyond the radius
	CHECK(!has(front, 8.0f, 10.0f));           // behind the 180 degree arc
	// Sorted by y, then x.
	for (size_t i = 1; i < front.size(); ++i)
		CHECK(front[i - 1].second < front[i].second || (front[i - 1].second == front[i].second && front[i - 1].first < front[i].first));
	// The terrain cuts a sample when ray x radius < its distance.
	auto halfway = [](float x, float, float) { return x >= 12.0f ? 0.1f : 1.0f; };
	const auto cut = pr::visionCells(p, halfway);
	CHECK(has(cut, 11.5f, 10.0f) && !has(cut, 12.0f, 10.0f));
	// Life sense reaches all round and through the terrain.
	p.lifeSense = 2.0f;
	const auto life = pr::visionCells(p, [](float, float, float) { return 0.0f; });
	CHECK(has(life, 8.5f, 10.0f) && has(life, 11.5f, 10.0f) && !has(life, 12.5f, 10.0f));
	p.lifeSense = 0.0f;
	// Peripheral: the forward half circle, a narrow sight arc notwithstanding.
	p.sight = 0.0f;
	p.visionArcDegrees = 30.0f;
	p.peripheral = 2.0f;
	const auto side = pr::visionCells(p, clear);
	CHECK(has(side, 10.0f, 11.5f) && !has(side, 8.5f, 10.0f));
	// The grid's edges bound the samples.
	p.peripheral = 0.0f;
	p.sight = 5.0f;
	p.visionArcDegrees = 360.0f;
	p.x = 1.0f;
	p.y = 1.0f;
	p.gridX = 4;
	p.gridY = 4;
	for (const auto& c : pr::visionCells(p, clear)) CHECK(c.first >= 0.0f && c.first < 2.0f && c.second >= 0.0f && c.second < 2.0f);
}
