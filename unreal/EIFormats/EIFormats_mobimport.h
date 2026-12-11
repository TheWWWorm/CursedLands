#pragma once
// A .mob unit record's own stats (Combat.mob_import / mob_imports, the
// original for every placed unit after the prototype set-up): the record's
// UNIT_STATS chunk (43 ints) replaces the prototype's and its race's values
// when UNIT_NEED_IMPORT is set and the block is not empty (tuning move 0.0,
// max HP 0 and actions 0.0 together); 85 of the campaign's 7953 map units
// have it. Layout (s = the ints, f() = the int's bits as a float):
//   s0 / s1 HP / max HP, s2 / s3 stamina / max, s4 f tuning move, s5 f
//   actions (not applied: monster actions stay 15, as in the remake),
//   s6..s9 f race speeds, s10 f cos(vision arc / 2), s11 f peripheral skill,
//   s13 f race attack distance, s14 bytes race ai_stay / ai_lie, s15..s20 f
//   attack range, to-hit, parry, weapon weight, damage min, damage max,
//   s21..s27 f race attack (damage type factors), s28 low byte absorption,
//   s29..s34 f senses, s35..s40 f detection, s41 bytes steal (low) and tame
//   (third byte) skills.
#include "EIFormats.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace ei {
namespace play {
inline float mobBitsFloat(int32_t v) {
	float f;
	std::memcpy(&f, &v, sizeof f);
	return f;
}

inline bool mobImports(const std::vector<int32_t>& s, int needImport) {
	if (needImport == 0 || s.size() < 42) return false;
	return !(mobBitsFloat(s[4]) == 0.0f && s[1] == 0 && mobBitsFloat(s[5]) == 0.0f);
}

// The prototype and race rows with the record's values (copies the caller
// owns); the current pools are s0 / s2 (mobPools).
inline void mobImport(const std::vector<int32_t>& s, DbRow& proto, DbRow& race) {
	auto number = [](DbRow& row, const char* col, double v) {
		DbValue& d = row[col];
		d = DbValue();
		d.kind = DbValue::Kind::Number;
		d.n = v;
	};
	auto floats = [](DbRow& row, const char* col, std::vector<float> v) {
		DbValue& d = row[col];
		d = DbValue();
		d.kind = DbValue::Kind::Floats;
		d.floats = std::move(v);
	};
	auto f = [&s](size_t i) { return mobBitsFloat(s[i]); };
	number(proto, "hp", double(s[1]));
	number(proto, "mana", double(s[3]));
	number(proto, "absorption", double(s[28] & 0xff));
	number(proto, "tuning_move", f(4));
	number(proto, "peripheral_skills", f(11));
	number(proto, "attack_range", f(15));
	number(proto, "to_hit", f(16));
	number(proto, "parry", f(17));
	number(proto, "weapon_weight", f(18));
	number(proto, "damage_min", f(19));
	number(proto, "damage_max", f(20));
	std::vector<float> senses, detection, attack;
	for (size_t i = 0; i < 6; ++i) {
		senses.push_back(f(29 + i));
		detection.push_back(f(35 + i));
	}
	// PAR-be8bb69: 477b00 copies the record's damage-type factors with memmove(stats + 0x90, record + 0x15, 7): 7
	// BYTES over the race's 7 floats (5136d0). Factor 0 is the record's float, factor 1 takes the record's low 3 bytes
	// under the race's top byte, factors 2-6 stay the race's. The race's own factors are the base (no "attack": the
	// strike record's crushing 1.0, as unitStats reads it).
	attack = Database::floats(race, "attack");
	if (attack.empty()) attack = {0.0f, 0.0f, 1.0f};
	attack.resize(7, 0.0f);
	std::memcpy(attack.data(), s.data() + 21, 7);
	floats(proto, "senses", senses);
	floats(proto, "detection", detection);
	number(proto, "steal_skills", double(s[41] & 0xff));
	number(proto, "tame_skills", double((s[41] >> 16) & 0xff));
	floats(race, "speeds", {f(6), f(7), f(8), f(9)});
	const float c = std::fmax(-1.0f, std::fmin(1.0f, f(10)));
	number(race, "vision_arc", double(std::acos(c)) * 180.0 / 3.14159265358979323846 * 2.0);
	number(race, "attack_distance", f(13));
	number(race, "ai_stay", double(s[14] & 0xff));
	number(race, "ai_lie", double((s[14] >> 8) & 0xff));
	floats(race, "attack", attack);
}

// The imported record's current HP / stamina (s0 / s2), at most the maxima.
inline void mobPools(const std::vector<int32_t>& s, float maxHp, float maxMana, float& hp, float& mana) {
	hp = std::fmin(float(s[0]), maxHp);
	mana = std::fmin(float(s[2]), maxMana);
}
}  // namespace play
}  // namespace ei
