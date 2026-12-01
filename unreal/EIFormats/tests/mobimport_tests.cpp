// A .mob record's own stats (EIFormats_mobimport.h, Combat.mob_import):
// when a block applies and which prototype / race values it replaces.
#include "../EIFormats_mobimport.h"
#include "ei_test.h"

#include <cstring>

using namespace ei;

namespace {
int32_t bits(float v) {
	int32_t i;
	std::memcpy(&i, &v, sizeof i);
	return i;
}
}  // namespace

EI_TEST_CASE(testMobImport, "mob import") {
	std::vector<int32_t> s(43, 0);
	CHECK(!play::mobImports(s, 1));                // an empty block (tuning, max HP, actions 0)
	s[1] = 120;
	CHECK(play::mobImports(s, 1));
	CHECK(!play::mobImports(s, 0));                // need_import clear
	CHECK(!play::mobImports(std::vector<int32_t>(41, 1), 1));  // too short
	s[0] = 90; s[2] = 40; s[3] = 30;
	s[4] = bits(1.25f);
	for (int i = 0; i < 4; ++i) s[size_t(6 + i)] = bits(0.1f * float(i + 1));
	s[10] = bits(0.5f);                            // cos(60 deg): a 120 degree arc
	s[11] = bits(3.0f);
	s[13] = bits(2.5f);
	s[14] = 0x0203;                                // ai_stay 3, ai_lie 2
	for (int i = 0; i < 6; ++i) s[size_t(15 + i)] = bits(float(10 + i));
	for (int i = 0; i < 7; ++i) s[size_t(21 + i)] = bits(float(i) * 0.5f);
	s[28] = 0x1207;                                // absorption: the low byte
	for (int i = 0; i < 6; ++i) {
		s[size_t(29 + i)] = bits(float(20 + i));
		s[size_t(35 + i)] = bits(float(i) * 0.25f);
	}
	s[41] = 0x00630007;                            // steal 7, tame 0x63 (99)
	DbRow proto, race;
	proto["hp"].kind = DbValue::Kind::Number;
	proto["hp"].n = 20;
	proto["name"].kind = DbValue::Kind::String;
	proto["name"].s = "Human Gipath Runner Male F1";
	play::mobImport(s, proto, race);
	CHECK(Database::number(proto, "hp") == 120.0f);
	CHECK(Database::number(proto, "mana") == 30.0f);
	CHECK(Database::number(proto, "absorption") == 7.0f);
	CHECK(Database::number(proto, "tuning_move") == 1.25f);
	CHECK(Database::number(proto, "peripheral_skills") == 3.0f);
	CHECK(Database::number(proto, "attack_range") == 10.0f && Database::number(proto, "damage_max") == 15.0f);
	CHECK(Database::number(proto, "steal_skills") == 7.0f && Database::number(proto, "tame_skills") == 99.0f);
	CHECK(Database::floats(proto, "senses").size() == 6 && Database::floats(proto, "senses")[5] == 25.0f);
	CHECK(Database::floats(proto, "detection")[2] == 0.5f);
	CHECK(Database::text(proto, "name") == "Human Gipath Runner Male F1");  // the rest stays
	CHECK(Database::floats(race, "speeds").size() == 4 && near(Database::floats(race, "speeds")[3], 0.4f));
	CHECK(near(Database::number(race, "vision_arc"), 120.0f, 1e-3f));
	CHECK(Database::number(race, "attack_distance") == 2.5f);
	CHECK(Database::number(race, "ai_stay") == 3.0f && Database::number(race, "ai_lie") == 2.0f);
	CHECK(Database::floats(race, "attack").size() == 7 && Database::floats(race, "attack")[6] == 3.0f);
	float hp = 0, mana = 0;
	play::mobPools(s, 120.0f, 30.0f, hp, mana);
	CHECK(hp == 90.0f && mana == 30.0f);           // stamina 40 capped at the maximum 30
}
