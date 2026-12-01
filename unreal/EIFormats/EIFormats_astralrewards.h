#pragma once
// AstralChallengeRewards.gd: Lost in Astral's reviewed additional rewards. Authored placement
// ids and the prototype's source values keep new and modded enemies unchanged; the claim is a
// campaign variable, so it survives saves, travel, resurrection and population resets.
#include "EIFormats.h"
#include <string>
#include <vector>

namespace ei::astralrewards {
struct Row {
	const char* zone;
	const char* name;
	std::vector<float> numbers;  // hp, mana, absorption, to_hit, parry, damage_min, damage_max, tuning_actions, base_level, experience
	std::vector<float> loot, rareLoot;
	std::vector<std::string> items, spells;
	std::string weapon;
	std::vector<long long> ids;
	float xp;
	std::vector<std::string> reward;
};
const std::vector<Row>& rows();
// The reviewed row of a zone's prototype; null when it has none.
const Row* find(const std::string& zone, const std::string& prototype);
bool placed(const Row& row, long long id);
// The installed prototype still has the reviewed values (data mods keep theirs).
bool sourceMatches(const Row& row, const DbRow& prototype);
std::string claimVar(const std::string& zone, long long id);

struct Victim {
	bool astral = false;      // CampaignProfile.ASTRAL
	bool lmp = false;         // the original multiplayer game
	bool killerInParty = false;  // XpRules.party_of(killer) >= 0
	bool victimInParty = false;  // XpRules.party_of(victim) >= 0, or a hero
	bool dead = false;
	long long id = 0;
};
// claim: the row to pay, before the campaign variable's check; null when none.
const Row* payable(const std::string& zone, const std::string& prototype, const DbRow* installed, const Victim& victim);
}  // namespace ei::astralrewards
