// AstralChallengeRewards.claim: the reviewed rows and their guards.
#include "../EIFormats_astralrewards.h"
#include "ei_test.h"

using namespace ei;

namespace {
DbRow cyclopRow() {
	DbRow row;
	const auto number = [&](const char* key, double v) { DbValue d; d.kind = DbValue::Kind::Number; d.n = v; row[key] = d; };
	number("hp", 579); number("mana", 27); number("absorption", 80); number("to_hit", 98); number("parry", 79);
	number("damage_min", 93); number("damage_max", 28); number("tuning_actions", 130); number("base_level", 24); number("experience", 0);
	// A loot column is a record of four numbers in the installed database.
	const auto rates = [&](const char* key, std::initializer_list<double> values) {
		DbValue column; column.kind = DbValue::Kind::Record;
		for (double v : values) { DbValue d; d.kind = DbValue::Kind::Number; d.n = v; column.record.push_back(d); }
		row[key] = column;
	};
	rates("loot", {100, 0, 0, 0});
	rates("rare_loot", {0, 0, 0, 0});
	return row;
}
astralrewards::Victim cyclop() {
	astralrewards::Victim v;
	v.astral = v.killerInParty = v.dead = true;
	v.id = 1009706;
	return v;
}
}  // namespace

EI_TEST_CASE(testAstralRewardRow, "challenge reward pays the reviewed placement") {
	const DbRow row = cyclopRow();
	const auto* found = astralrewards::payable("gz11g", "Zone11 Cyclop", &row, cyclop());
	CHECK(found != nullptr);
	if (found) {
		CHECK(near(found->xp, 300.0f));
		CHECK(found->reward.size() == 1 && found->reward[0] == "money [1000]");
	}
	CHECK(astralrewards::claimVar("gz11g", 1009706) == "remake.challenge_reward.gz11g.1009706");
	CHECK(astralrewards::rows().size() == 46);
}

EI_TEST_CASE(testAstralRewardGuards, "challenge reward leaves other deaths and modded prototypes alone") {
	DbRow row = cyclopRow();
	auto v = cyclop();
	CHECK(astralrewards::payable("gz12g", "zone11 cyclop", &row, v) == nullptr);  // another zone
	v.id = 1900000000;
	CHECK(astralrewards::payable("gz11g", "zone11 cyclop", &row, v) == nullptr);  // a summoned copy
	v = cyclop(); v.astral = false;
	CHECK(astralrewards::payable("gz11g", "zone11 cyclop", &row, v) == nullptr);  // the base campaign
	v = cyclop(); v.lmp = true;
	CHECK(astralrewards::payable("gz11g", "zone11 cyclop", &row, v) == nullptr);  // the original multiplayer game
	v = cyclop(); v.killerInParty = false;
	CHECK(astralrewards::payable("gz11g", "zone11 cyclop", &row, v) == nullptr);  // a script or NPC death
	v = cyclop(); v.dead = false;
	CHECK(astralrewards::payable("gz11g", "zone11 cyclop", &row, v) == nullptr);
	row["hp"].n = 589;
	CHECK(astralrewards::payable("gz11g", "zone11 cyclop", &row, cyclop()) == nullptr);  // a data mod's change
	row = cyclopRow();
	DbValue spells; spells.kind = DbValue::Kind::Strings; spells.strings = {"arrow"}; row["spells"] = spells;
	CHECK(astralrewards::payable("gz11g", "zone11 cyclop", &row, cyclop()) == nullptr);
}
