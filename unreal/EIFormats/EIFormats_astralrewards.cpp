#include "EIFormats_astralrewards.h"
#include <algorithm>
#include <cctype>

namespace ei::astralrewards {
namespace {
std::string lowered(std::string text) {
	std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	return text;
}
const char* const NumberColumns[] = {"hp", "mana", "absorption", "to_hit", "parry", "damage_min", "damage_max", "tuning_actions", "base_level", "experience"};
}  // namespace

const std::vector<Row>& rows() {
	static const std::vector<Row> table = {
#include "EIFormats_astralrewards_data.inl"
	};
	return table;
}

const Row* find(const std::string& zone, const std::string& prototype) {
	const std::string name = lowered(prototype);
	for (const Row& row : rows()) {
		if (zone == row.zone && name == row.name) return &row;
	}
	return nullptr;
}

bool placed(const Row& row, long long id) {
	return std::find(row.ids.begin(), row.ids.end(), id) != row.ids.end();
}

bool sourceMatches(const Row& row, const DbRow& prototype) {
	for (size_t i = 0; i < row.numbers.size(); ++i) {
		if (Database::number(prototype, NumberColumns[i]) != row.numbers[i]) return false;
	}
	// The installed database stores a loot column as a record of four numbers.
	const auto rates = [&](const char* column) {
		std::vector<float> out;
		if (const auto it = prototype.find(column); it != prototype.end()) {
			for (const DbValue& value : it->second.record) out.push_back(float(value.n));
		}
		return out;
	};
	if (rates("loot") != row.loot || rates("rare_loot") != row.rareLoot) return false;
	if (Database::text(prototype, "weapon") != row.weapon) return false;
	// A mod's added item or spell breaks the match.
	const auto listed = [&](const char* column) {
		const auto it = prototype.find(column);
		if (it == prototype.end()) return std::vector<std::string>();
		if (it->second.kind == DbValue::Kind::Strings) return it->second.strings;
		return it->second.kind == DbValue::Kind::String && !it->second.s.empty() ? std::vector<std::string>{it->second.s} : std::vector<std::string>();
	};
	return listed("items") == row.items && listed("spells") == row.spells;
}

std::string claimVar(const std::string& zone, long long id) {
	return "remake.challenge_reward." + zone + "." + std::to_string(id);
}

const Row* payable(const std::string& zone, const std::string& prototype, const DbRow* installed, const Victim& victim) {
	if (!victim.astral || victim.lmp || !victim.killerInParty || victim.victimInParty || !victim.dead || !installed) return nullptr;
	const Row* row = find(zone, prototype);
	return row && placed(*row, victim.id) && sourceMatches(*row, *installed) ? row : nullptr;
}
}  // namespace ei::astralrewards
