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
	// PAR-be8bb69: only the record's first 7 bytes replace the race's factors (477b00's memmove of 7 bytes). With no
	// race factors the base is the strike record's crushing 1.0: factor 0 the record's 0.0, factor 1 the record's
	// low 3 bytes of 0.5 (0x3F000000 -> 0) under the base's top byte (0), crushing 1.0 kept, the rest 0.
	{
		const std::vector<float> a = Database::floats(race, "attack");
		CHECK(a.size() == 7 && a[0] == 0.0f && a[1] == 0.0f && a[2] == 1.0f && a[3] == 0.0f && a[6] == 0.0f);
	}
	{
		// The dragons (zone4 DragonBlueM14): record bytes 00000000 e1ff7f00 over the race's [0, 1, 0...]:
		// slashing 0x3F7FFFE1 (about 1.0), not the record's 1.2e-38.
		std::vector<int32_t> d = s;
		d[21] = 0;
		d[22] = 0x007FFFE1;
		for (int i = 23; i < 28; ++i) d[size_t(i)] = 0;
		DbRow dp, dr;
		dr["attack"].kind = DbValue::Kind::Floats;
		dr["attack"].floats = {0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
		play::mobImport(d, dp, dr);
		const std::vector<float> a = Database::floats(dr, "attack");
		uint32_t slash = 0;
		std::memcpy(&slash, &a[1], 4);
		CHECK(a.size() == 7 && a[0] == 0.0f && slash == 0x3F7FFFE1u && near(a[1], 0.9999981f, 1e-6f));
		// A wolf (zone3obr WolfWhiteF4): record [1, 0.5, ...] over race [1, 0, ...] keeps [1, 0, ...].
		d[21] = bits(1.0f);
		d[22] = bits(0.5f);
		DbRow wp, wr;
		wr["attack"].kind = DbValue::Kind::Floats;
		wr["attack"].floats = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
		play::mobImport(d, wp, wr);
		const std::vector<float> w = Database::floats(wr, "attack");
		CHECK(w[0] == 1.0f && w[1] == 0.0f);
	}
	float hp = 0, mana = 0;
	play::mobPools(s, 120.0f, 30.0f, hp, mana);
	CHECK(hp == 90.0f && mana == 30.0f);           // stamina 40 capped at the maximum 30
}

// PAR-426428a: a byte field of zero length at the end of the file (a modded or broken .mob) read one byte past the
// buffer; it reads 0 now. The byte past the end holds 7, so the old read shows it as the object's side.
EI_TEST_CASE(testMobZeroLengthByteRecord, "a zero-length byte record at the end of a .mob stays inside the buffer") {
	Bytes d;
	const auto put = [&](uint32_t v) { for (int i = 0; i < 4; ++i) d.push_back(uint8_t(v >> (8 * i))); };
	put(0xB001u); put(16u);  // OBJECT, holding one record
	put(0xB011u); put(8u);   // OBJ_PLAYER with no body, ending exactly at the end
	d.push_back(7);
	d.pop_back();            // the capacity keeps the 7 just past the end
	const Mob mob = Mob::load(d);
	CHECK(mob.objects.size() == 1);
	CHECK(!mob.objects.empty() && mob.objects[0].player == 0);
}
