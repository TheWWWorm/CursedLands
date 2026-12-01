#pragma once
// game/script/camp_grants.gd: LiA's clerk (bz1h, scripts VCheck#0#2..7)
// initializes Kir and Kel once per character. In co-op every campaign hero
// shares Kir's choice; Kel stays the one named companion (merc2). A receipt on
// the character ("lia_camp_choice": the branch, the role and the effects
// given) keeps a grant from repeating across saves, reloads and joins, and a
// guest who joins later catches up with the choice made before.
#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace ei::campgrants {

enum class Role { None, Hero, Kel };
using Plan = std::vector<std::pair<std::string, int>>;

// HERO / KEL: the six branches' authored deltas, in the receipt's order.
inline const Plan& plan(Role role, int branch) {
	static const std::vector<Plan> Hero{
		{{"str", 5}, {"dex", -5}, {"science", 6}},
		{{"str", 5}, {"dex", -5}, {"science", 6}},
		{{"str", 5}, {"dex", -5}, {"science", 6}},
		{{"str", -4}, {"dex", 5}, {"science", 6}},
		{{"str", -5}, {"int", 5}, {"science", 6}},
		{{"str", -5}, {"int", 5}},
	};
	static const std::vector<Plan> Kel{
		{{"str", 5}, {"dex", -5}, {"science", 6}, {"melee", 3}},
		{{"str", -4}, {"dex", 5}, {"science", 2}, {"melee", 3}},
		{{"str", -5}, {"int", 5}, {"science", 2}, {"melee", 3}},
		{{"str", -4}, {"dex", 5}, {"archery", 3}},
		{{"str", -4}, {"dex", 5}, {"archery", 3}},
		{{"str", -5}, {"int", 5}, {"astral", 3}},
	};
	static const Plan None;
	if (branch < 0 || branch > 5 || role == Role::None) return None;
	return (role == Role::Hero ? Hero : Kel)[size_t(branch)];
}
inline int amount(Role role, int branch, const std::string& effect) {
	for (const auto& [e, n] : plan(role, branch))
		if (e == effect) return n;
	return 0;
}
inline bool inPlan(Role role, int branch, const std::string& effect) {
	for (const auto& [e, n] : plan(role, branch))
		if (e == effect) return true;
	return false;
}
inline bool attribute(const std::string& effect) { return effect == "str" || effect == "dex" || effect == "int"; }
// The script builtin that gives an effect (GiveSkill for the skills).
inline const char* builtin(const std::string& effect) {
	return effect == "str" ? "GiveStrength" : effect == "dex" ? "GiveDexterity" : effect == "int" ? "GiveIntelligence" : "GiveSkill";
}

// chosen: the branch (0..5 for a..f) of the one b.Clerk.brief_3<x> at 2 in
// Lost in Astral; -1 outside it, or for none or more than one.
inline int chosen(bool astral, const std::function<float(const std::string&)>& var) {
	if (!astral) return -1;
	int found = -1;
	for (int b = 0; b < 6; ++b) {
		if (var(std::string("b.Clerk.brief_3") + char('a' + b)) == 2.0f) {
			if (found >= 0) return -1;
			found = b;
		}
	}
	return found;
}

struct Receipt {
	int branch = -1;
	Role role = Role::None;
	std::vector<std::string> effects;  // given, in order
	std::vector<std::string> xp;       // skill effects whose price joined total experience
	bool empty() const { return branch < 0; }
	bool has(const std::string& e) const {
		for (const auto& x : effects)
			if (x == e) return true;
		return false;
	}
};

// Saved as "<branch letter>|hero|kel|<effects , separated>|<xp>".
inline std::string encode(const Receipt& r) {
	if (r.empty()) return {};
	std::string s(1, char('a' + r.branch));
	s += r.role == Role::Hero ? "|hero|" : "|kel|";
	for (size_t i = 0; i < r.effects.size(); ++i) s += (i ? "," : "") + r.effects[i];
	s += "|";
	for (size_t i = 0; i < r.xp.size(); ++i) s += (i ? "," : "") + r.xp[i];
	return s;
}
// sanitize: an unknown branch or role is no receipt; effects outside the
// plan and repeats are dropped; xp keeps only the given skill effects.
inline Receipt sanitize(const std::string& s) {
	std::vector<std::string> parts{""};
	for (char c : s) {
		if (c == '|') parts.emplace_back();
		else parts.back() += c;
	}
	Receipt r;
	if (parts.size() < 3 || parts.size() > 4 || parts[0].size() != 1 || parts[0][0] < 'a' || parts[0][0] > 'f') return {};
	const Role role = parts[1] == "hero" ? Role::Hero : parts[1] == "kel" ? Role::Kel : Role::None;
	if (role == Role::None) return {};
	r.branch = parts[0][0] - 'a';
	r.role = role;
	const auto split = [](const std::string& list) {
		std::vector<std::string> out{""};
		for (char c : list) {
			if (c == ',') out.emplace_back();
			else out.back() += c;
		}
		return out;
	};
	for (const std::string& e : split(parts[2]))
		if (inPlan(role, r.branch, e) && !r.has(e)) r.effects.push_back(e);
	if (parts.size() == 4)
		for (const std::string& e : split(parts[3]))
			if (!attribute(e) && r.has(e) && std::find(r.xp.begin(), r.xp.end(), e) == r.xp.end()) r.xp.push_back(e);
	return r;
}

// grant: whether the effect is due on this character; when it is, the receipt records it.
inline bool grant(Receipt& r, int branch, Role role, const std::string& effect) {
	if (!inPlan(role, branch, effect)) return false;
	if (!r.empty() && (r.branch != branch || r.role != role || r.has(effect))) return false;
	if (r.empty()) r = {branch, role, {}, {}};
	if (!attribute(effect)) r.xp.push_back(effect);
	r.effects.push_back(effect);
	return true;
}

// apply's guard: one of the six proven initialization scripts with its exact
// authored delta. `effect` the plan's name for the call, "" when it is not one.
struct Call {
	bool astral = false, lmp = false;
	std::string zone, script, builtin, skill;  // skill: GiveSkill's second argument
	int args = 0;
	float last = 0;  // the last argument, the amount
};
inline std::string intercept(const Call& c, int chosenBranch, Role role) {
	const std::string prefix = "VCheck#0#";
	if (!c.astral || c.lmp || c.zone != "bz1h" || role == Role::None || c.script.size() != prefix.size() + 1 || c.script.compare(0, prefix.size(), prefix) != 0) return {};
	const char n = c.script.back();
	if (n < '2' || n > '7') return {};
	const int branch = n - '2';
	if (chosenBranch != branch) return {};
	std::string effect;
	if (c.builtin == "GiveSkill" && c.args == 3) {
		for (char ch : c.skill) effect += char(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch);
	} else if (c.builtin == "GiveStrength") effect = "str";
	else if (c.builtin == "GiveDexterity") effect = "dex";
	else if (c.builtin == "GiveIntelligence") effect = "int";
	if (c.args < 2 || !inPlan(role, branch, effect) || c.last != float(amount(role, branch, effect))) return {};
	return effect;
}

// catch_up: the effects a guest's hero (player index > 0) still lacks of the
// chosen branch. Without a receipt only an untouched Human Hero (its
// attributes still the npcs row's) catches up; another record is left alone.
inline std::vector<std::string> catchUp(int playerIndex, int chosenBranch, Receipt& r, bool untouchedHumanHero) {
	std::vector<std::string> out;
	if (playerIndex <= 0 || chosenBranch < 0) return out;
	if (r.empty() && !untouchedHumanHero) return out;
	for (const auto& [e, n] : plan(Role::Hero, chosenBranch))
		if (grant(r, chosenBranch, Role::Hero, e)) out.push_back(e);
	return out;
}

}  // namespace ei::campgrants
