#include "EIFormats_training.h"
#include <set>
#include <atomic>
#include <functional>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>

namespace ei {
namespace training {

namespace {
std::atomic<int> SkillLimit{100};
constexpr double MaxPrice = 9007199254740991.0;  // the largest exactly represented integer XP
}

int skillLimit() { return SkillLimit.load(); }
void setSkillLimit(int limit) { SkillLimit.store(std::clamp(limit, 1, HighestTrainable)); }

double curve(double level) {
	const play::Tuning& t = play::tuning();
	return double(t.skillVal1) * std::pow(1.61, level / double(t.skillVal2));
}

int spanCost(double from, double to) {
	const double delta = curve(to) - curve(from);
	return std::isfinite(delta) ? int(std::clamp(delta, double(INT32_MIN), double(INT32_MAX))) : INT32_MAX;
}

int skillCost(const play::Training& t, int skill) {
	if (skill < 0 || skill >= play::SkillCount) return 0;
	const int n = t.skills[size_t(skill)];
	return n >= skillLimit() ? 0 : std::max(1, spanCost(n, n + 1));
}

play::Training scriptBase(const Database& db, const std::string& prototype, ScriptProgress& progress) {
	// SetAttributesAndSkills uses the NPC bytes when available. Otherwise
	// the monster prototype supplies the general, interaction and magic levels.
	progress.hidden = {};
	if (const auto* npc = db.find("npcs", prototype)) {
		if (auto p = npc->find("skills2"); p != npc->end()) {
			constexpr size_t slots[] = {2, 6, 7};
			for (size_t i = 0; i < progress.hidden.size(); ++i)
				if (slots[i] < p->second.bytes.size()) progress.hidden[i] = p->second.bytes[slots[i]];
		}
		return play::heroTraining(db, prototype);
	}
	play::Training t;
	if (const auto* proto = db.find("monster_prototypes", prototype)) {
		auto byte = [](float v) { return std::isfinite(v) ? int(std::clamp(v, 0.f, 255.f)) : 0; };
		const int general = byte(std::nearbyint(Database::number(*proto, "general_skills", 0)));
		progress.hidden.fill(general);
		t.skills[0] = t.skills[1] = general;
		t.skills[2] = byte(std::nearbyint(Database::number(*proto, "steal_skills", 0)));
		const auto schools = Database::floats(*proto, "skills");
		for (size_t i = 0; i < 3 && i < schools.size(); ++i) t.skills[3+i] = byte(schools[i]);
	}
	return t;
}

bool scriptTrain(play::Training& t, float& total, const std::string& skill, int n, ScriptProgress* progress) {
	std::string name = skill;
	for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
	const int k = skillIndex(name);
	int* level = k >= 0 ? &t.skills[size_t(k)] : nullptr;
	if (!level && progress) {
		constexpr const char* names[] = {"backstab", "stealth", "awareness"};
		for (size_t i = 0; i < progress->hidden.size(); ++i)
			if (name == names[i]) level = &progress->hidden[i];
	}
	if (!level) return false;
	const int after = int(std::clamp<int64_t>(int64_t(*level) + n, 0, 255));
	// RaiseLevel truncates the difference of two float32 prices, taking
	// the low 32 bits of the signed 64-bit conversion (including at 255).
	const auto& cfg = play::tuning();
	auto worth = [&](int v) {
		return float(std::pow(double(1.61f), double(float(v) / cfg.skillVal2))) * cfg.skillVal1;
	};
	const float delta = worth(after) - worth(*level);
	const int32_t cost = delta >= -0x1p63f && delta < 0x1p63f ? int32_t(int64_t(delta)) : 0;
	const float balance = float(cost) - (progress ? progress->debt : 0.f);
	*level = after;
	if (balance > 0) total += balance;
	if (progress) progress->debt = balance < 0 ? -balance : 0.f;
	return true;
}

bool scriptAttribute(play::Training& t, Vec3& complexion, const std::string& builtin, int n) {
	if (builtin == "GiveStrength") {
		t.str += n;
		complexion.y += 0.2f;
	} else if (builtin == "GiveDexterity") {
		t.dex += n;
		complexion.x = std::max(complexion.x - 0.2f, 0.0f);
	} else if (builtin == "GiveIntelligence") {
		t.intel += n;
	} else {
		return false;
	}
	return true;
}

int mercOfVar(const std::string& key) {
	static const std::string prefix = "apartyn";
	if (key.size() <= prefix.size() || key.compare(0, prefix.size(), prefix) != 0) return -1;
	int n = 0;
	for (size_t i = prefix.size(); i < key.size(); ++i) {
		if (!std::isdigit(static_cast<unsigned char>(key[i])) || n > 100000) return -1;
		n = n * 10 + (key[i] - '0');
	}
	return n;
}

PartyRef partyRef(const std::string& ref) {
	const size_t at = ref.find("::");
	if (at == std::string::npos) return {"", ref};
	return {ref.substr(0, at), ref.substr(at + 2)};
}

std::string mercHome(int i) {
	static const char* Home[11] = {"", "bz1g", "bz1g", "bz2g", "bz6g", "bz8k", "bz8k", "bz14h", "bz14h", "bz9k", "bz14h"};
	return i >= 1 && i <= 10 ? Home[i] : "";
}

std::vector<std::pair<std::string, float>> mercBriefings(const std::string& zone, const std::function<float(const std::string&)>& get,
		const std::array<MercRoster, 11>& mercs, int hired) {
	std::vector<std::pair<std::string, float>> out;
	std::map<std::string, float> now;
	auto getv = [&](const std::string& k) { const auto it = now.find(k); return it != now.end() ? it->second : get(k); };
	auto setv = [&](const std::string& k, float v) { now[k] = v; out.emplace_back(k, v); };
	std::string lowZone = zone;
	for (char& c : lowZone) c = char(std::tolower(static_cast<unsigned char>(c)));
	for (int i = 1; i <= 10; ++i) {
		auto b = [i](int k) { return "b.merc" + std::to_string(i) + ".n" + std::to_string(k) + "_" + std::to_string(i); };
		const std::string amerc = "amerc_" + std::to_string(i);
		const MercRoster& m = mercs[size_t(i)];
		setv(b(11), 0.0f);
		if (m.known && !m.here) {
			for (int k : {8, 1, 2, 3, 9, 10}) setv(b(k), 0.0f);
		} else if (m.here || m.named) {
			setv(b(8), 0.0f);
			setv(b(1), 0.0f);
			setv(b(3), 0.0f);
			if (getv(b(10)) == 0.0f) {
				setv(b(9), 0.0f);
				setv(b(2), lowZone == mercHome(i) ? 1.0f : 0.0f);
			} else {
				setv(b(2), 0.0f);
				setv(b(9), 0.0f);
			}
		} else if (getv(b(10)) != 0.0f) {
			for (int k : {8, 1, 2, 3, 9, 10}) setv(b(k), 0.0f);
			setv(amerc, 0.0f);
		} else if (getv(amerc) != 0.0f) {
			if (getv(b(8)) == 1.0f) {
				for (int k : {1, 2, 3, 9, 10}) setv(b(k), 0.0f);
			} else if (hired < 2) {
				const bool first = getv(amerc) == 1.0f;
				setv(b(1), first ? 1.0f : 0.0f);
				setv(b(3), first ? 0.0f : 1.0f);
				setv(b(8), 0.0f);
				setv(b(2), 0.0f);
				setv(b(9), 0.0f);
			} else {
				for (int k : {1, 3, 8, 2}) setv(b(k), 0.0f);
				setv(b(9), 1.0f);
			}
		} else if (getv(b(8)) != 1.0f) {
			setv(b(11), 1.0f);
		}
	}
	return out;
}

std::pair<int, int> mercTopic(const std::string& key) {
	std::string k = key;
	for (char& c : k) c = char(std::tolower(static_cast<unsigned char>(c)));
	int i = 0, n = 0, j = 0;
	char tail = 0;
	if (std::sscanf(k.c_str(), "b.merc%d.n%d_%d%c", &i, &n, &j, &tail) != 3 || i != j || k.rfind("b.merc", 0) != 0)
		return {0, 0};
	// The digits only (sscanf would take signs and spaces).
	for (char c : k.substr(6))
		if (!(std::isdigit(static_cast<unsigned char>(c)) || c == '.' || c == 'n' || c == '_')) return {0, 0};
	return {i, n};
}

int mercFarewell(const std::string& key) {
	const std::pair<int, int> t = mercTopic(key);
	if (t.first > 0 && t.second == 10) return t.first;
	// b.merc<i>.n<i>_10: mercTopic wants the same number at both ends.
	std::string k = key;
	for (char& c : k) c = char(std::tolower(static_cast<unsigned char>(c)));
	int i = 0, n = 0, j = 0;
	char tail = 0;
	if (k.rfind("b.merc", 0) != 0 || std::sscanf(k.c_str(), "b.merc%d.n%d_%d%c", &i, &n, &j, &tail) != 3 || i != n || j != 10 || i <= 0)
		return 0;
	for (char c : k.substr(6))
		if (!(std::isdigit(static_cast<unsigned char>(c)) || c == '.' || c == 'n' || c == '_')) return 0;
	return i;
}

bool partyRecordArrives(bool arrival, bool merc, bool pet, bool dead) {
	return !(arrival && merc && !pet && dead);
}

bool mercLeftWithParty(const std::string& npcName, bool npcHired, bool npcPet, const std::vector<int>& arrivingMercs) {
	if (npcHired || npcPet || npcName.empty()) return false;
	std::string low = npcName;
	for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
	for (const int n : arrivingMercs) {
		if (n >= 1 && low == mercName(n)) return true;
	}
	return false;
}

bool mercTravelDeploys(bool waiting, const std::string& waitingZone, const std::string& zone) {
	if (!waiting) return true;
	std::string a = waitingZone, b = zone;
	for (char& c : a) c = char(std::tolower(static_cast<unsigned char>(c)));
	for (char& c : b) c = char(std::tolower(static_cast<unsigned char>(c)));
	return a != b;
}

bool petPartyActive(bool pet, const std::string& petParty, const std::string& currentParty) {
	return !pet || petParty == currentParty;
}

bool partyRecordOnField(bool waiting, const std::string& waitingZone, const std::string& zone, bool pet,
	const std::string& petParty, const std::string& currentParty) {
	return mercTravelDeploys(waiting, waitingZone, zone) && petPartyActive(pet, petParty, currentParty);
}

std::string partyName(const std::string& party, const std::string& current, const std::vector<std::string>& existing) {
	if (party == current) return party;
	for (const std::string& e : existing)
		if (e == party) return party;
	return std::string();
}

bool memberIs(const std::string& unitName, int index, const std::string& name) {
	const std::string member = unitName.empty() && index == 0 ? std::string("Hero") : unitName;
	if (member.size() != name.size()) return false;
	for (size_t i = 0; i < name.size(); ++i)
		if (std::tolower(static_cast<unsigned char>(member[i])) != std::tolower(static_cast<unsigned char>(name[i]))) return false;
	return true;
}

std::array<int, 3> copiedGrants(const Database& db, const std::string& fromProto, const std::array<int, 3>& fromGrants,
		const std::string& toProto) {
	static const char* Cols[3] = {"str", "dex", "int"};
	static const float Base[3] = {25.0f, 25.0f, 20.0f};
	const DbRow* a = db.find("npcs", fromProto);
	const DbRow* b = db.find("npcs", toProto);
	std::array<int, 3> out{};
	for (int k = 0; k < 3; ++k) {
		const float sum = (a ? Database::number(*a, Cols[k], Base[k]) : Base[k]) + float(fromGrants[size_t(k)]);
		out[size_t(k)] = int(std::lround(sum - (b ? Database::number(*b, Cols[k], Base[k]) : Base[k])));
	}
	return out;
}

void storeQuestBags(QuestBags& bags, std::map<std::string, int>& live) {
	for (const auto& [item, n] : live) bags.held[item] += n;
	live.clear();
	bags.stored[bags.owner] = bags.held;
	bags.held.clear();
}

bool questItemsStoredOnLeaving(const std::string& zoneType) {
	return zoneType != "edge";
}

std::vector<int> zoneKeyIds(const std::vector<std::vector<int32_t>>& leverSciences) {
	std::vector<int> out;
	for (const std::vector<int32_t>& lock : leverSciences) {
		if (lock.empty() || lock[0] == 0) continue;  // Lever::NeedsKey: no lock, not usable
		const int id = (lock[0] & 8) && lock.size() > 1 ? int(lock[1]) : 0;
		if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
	}
	return out;
}

bool questItemReturns(const QuestItemZone& zone, const std::vector<std::string>& itemZones, int scriptId) {
	if (zone.type == "edge") return false;
	if (zone.type != "game" || zone.multiplayer) return true;
	auto lowered = [](std::string t) {
		for (char& ch : t) ch = char(std::tolower(static_cast<unsigned char>(ch)));
		return t;
	};
	const std::string here = lowered(zone.zone);
	for (const std::string& z : itemZones)
		if (lowered(z) == here) return true;
	return std::find(zone.keyIds.begin(), zone.keyIds.end(), scriptId) != zone.keyIds.end();
}

bool questItemReturns(const Database& db, const QuestItemZone& zone, const std::string& item) {
	const DbRow* row = db.find("quest_items", item);
	std::vector<std::string> zones;
	if (row)
		if (const auto it = row->find("zones"); it != row->end()) zones = it->second.strings;
	return questItemReturns(zone, zones, row ? int(Database::number(*row, "script_id", -1.0f)) : -1);
}

void restoreQuestBags(QuestBags& bags, std::map<std::string, int>& live, const std::string& current,
	const std::function<bool(const std::string&)>& returns) {
	bags.owner = current;
	bags.held.clear();
	const auto it = bags.stored.find(current);
	if (it == bags.stored.end()) return;
	for (const auto& [item, n] : it->second) {
		const auto there = live.find(item);
		const int left = n - (there != live.end() ? there->second : 0);
		if (left <= 0) continue;
		if (returns(item)) live[item] += left;
		else bags.held[item] = left;
	}
}

static int addLootCount(int a, int b) {
	// Mod scripts can repeatedly double a record. Keep the saved counts
	// representable without overflowing signed arithmetic.
	return int(std::clamp<int64_t>(int64_t(a) + b, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

void moveQuestLoot(QuestBags& bags, const std::string& from, const std::string& to, bool copy, bool addCounts) {
	std::map<std::string, int>& target = bags.stored[to];
	if (copy) target.clear();
	const auto it = bags.stored.find(from);
	const std::map<std::string, int> source = it != bags.stored.end() ? it->second : std::map<std::string, int>();
	for (const auto& [item, n] : source) {
		int& count = target[item];
		count = addCounts ? addLootCount(count, n) : n;
	}
}

void moveLoot(std::map<std::string, int>& from, int& fromMoney, std::map<std::string, int>& to, int& toMoney, bool copy, bool same) {
	const std::map<std::string, int> got = copy && same ? std::map<std::string, int>() : from;
	const int cash = fromMoney;
	if (copy) {
		to.clear();
		toMoney = 0;
	}
	for (const auto& [item, n] : got)
		to[item] = addLootCount(to[item], n);
	toMoney = addLootCount(toMoney, cash);
}

std::string mercName(int n) {
	return "merc" + std::to_string(n);
}

bool raiseSkill(play::Training& t, float& exp, int skill) {
	const int c = skillCost(t, skill);
	if (c <= 0 || exp < float(c)) return false;
	exp -= float(c);
	++t.skills[size_t(skill)];
	return true;
}

int skillIndex(const std::string& name) {
	for (int i = 0; i < play::SkillCount; ++i)
		if (name == play::SkillList[i]) return i;
	return -1;
}

std::string family(const std::string& code) {
	const size_t end = code.find_last_not_of("0123456789");
	return end == std::string::npos ? std::string() : code.substr(0, end + 1);
}

double roundedPrice(double p) {
	if (p <= 0.0) return 0.0;
	// As the remake: log(p) / log(10), not log10 (1000 gives 2.999...).
	double step = std::pow(10.0, std::floor(std::log(p) / std::log(10.0)));
	if (p / step < 4.0) {
		// UnitStats::SkillPrice (rebuild units/unit_stats.cpp:420): a price whose first digit is below 4 and whose
		// power of ten is at most 10 (under 40) is rounded up, not down (ACC-d0de66d).
		if (step <= 10.0) return std::ceil(p);
		step *= 0.1;
	}
	return std::floor(p / step + 0.5) * step;
}

std::string costText(int64_t c) {
	char buf[32];
	if (c < 0) std::snprintf(buf, sizeof buf, "%.1fg", 2147483647 * 1e-9);
	else if (c < 1000) std::snprintf(buf, sizeof buf, "%lld", (long long)c);
	else if (c < 10000) std::snprintf(buf, sizeof buf, "%.1fk", double(c) * 0.001);
	else if (c < 1000000) std::snprintf(buf, sizeof buf, "%lldk", (long long)(c / 1000));
	else if (c < 10000000) std::snprintf(buf, sizeof buf, "%.1fm", double(c) * 1e-6);
	else if (c < 1000000000) std::snprintf(buf, sizeof buf, "%lldm", (long long)(c / 1000000));
	else std::snprintf(buf, sizeof buf, "%.1fg", double(c) * 1e-9);
	return buf;
}

Perks::Perks(const Database& db) {
	for (const DbRow& r : db.table("perks")) {
		const std::string code = lower(Database::text(r, "code"));
		index_.emplace(code, rows_.size());
		codes_.push_back(code);
		rows_.push_back(&r);
	}
	// _rank_price: the curve between the rank's cost and its prerequisite's.
	for (size_t i = 0; i < rows_.size(); ++i) {
		const DbRow* prev = row(required(codes_[i]));
		const double before = prev ? Database::number(*prev, "cost", 0) : 0.0;
		// SkillPrice truncates the rank's worth difference before the power-base factor (rebuild
		// units/unit_stats.cpp:408; ACC-d0de66d).
		rankPrice_[codes_[i]] = std::max(0.0, std::trunc(curve(Database::number(*rows_[i], "cost", 0)) - curve(before)));
	}
}

const DbRow* Perks::row(const std::string& code) const {
	auto it = index_.find(code);
	return it == index_.end() ? nullptr : rows_[it->second];
}

std::string Perks::required(const std::string& code) const {
	const DbRow* r = row(code);
	return r ? lower(Database::text(*r, "required_perk")) : std::string("none");
}

std::array<float, 3> heroAttributes(const Database& db, const std::string& prototype, const play::Training& t) {
	const play::UnitStats s = play::heroStats(db, prototype, nullptr, nullptr, &t);
	return {s.str, s.dex, s.intel};
}

std::vector<std::string> Perks::available(const play::Training& t, const std::array<float, 3>* attributes) const {
	std::vector<std::string> out;
	auto known = [&t](const std::string& c) { return std::find(t.perks.begin(), t.perks.end(), c) != t.perks.end(); };
	static const char* Floors[3] = {"str", "dex", "int"};
	auto meets = [attributes](const DbRow& r) {
		if (!attributes) return true;
		for (size_t k = 0; k < 3; ++k)
			if (Database::number(r, Floors[k], 0.0f) > (*attributes)[k]) return false;
		return true;
	};
	for (size_t i = 0; i < rows_.size(); ++i) {
		const std::string& code = codes_[i];
		if (known(code) || Database::number(*rows_[i], "active", 1) == 0 || !meets(*rows_[i])) continue;
		const std::string req = required(code);
		if (req == "none" || req.empty() || known(req)) out.push_back(code);
	}
	return out;
}

double Perks::bound(const std::vector<int>& state) {
	if (auto it = bounds_.find(state); it != bounds_.end()) return it->second;
	std::vector<double> rates;
	for (int id : state) rates.insert(rates.end(), shapes_[size_t(id)].ranks.begin(), shapes_[size_t(id)].ranks.end());
	std::sort(rates.begin(), rates.end());
	const double m = play::tuning().perkPowerBase;
	if (m >= 1.0) std::reverse(rates.begin(), rates.end());
	double raw = 0.0;
	for (size_t i = 0; i < rates.size(); ++i) raw += rates[i] * std::pow(m, double(i));
	const double b = std::max(0.0, raw * (8.0 / 9.0) - double(rates.size()) - std::fabs(raw) * 1.0e-12);
	bounds_[state] = b;
	return b;
}

int Perks::shapeOf(double price, std::vector<int> children) {
	std::sort(children.begin(), children.end());
	const auto key = std::make_pair(price, children);
	if (auto it = shapeIds_.find(key); it != shapeIds_.end()) return it->second;
	Shape s;
	s.price = price;
	s.ranks.push_back(price);
	for (int c : children) s.ranks.insert(s.ranks.end(), shapes_[size_t(c)].ranks.begin(), shapes_[size_t(c)].ranks.end());
	s.children = std::move(children);
	const int id = int(shapes_.size());
	shapes_.push_back(std::move(s));
	shapeIds_.emplace(key, id);
	return id;
}

const std::vector<std::pair<double, int>>& Perks::removals(int id) {
	if (auto it = removals_.find(id); it != removals_.end()) return it->second;
	std::vector<std::pair<double, int>> out;
	const double price = shapes_[size_t(id)].price;
	const std::vector<int> children = shapes_[size_t(id)].children;
	if (children.empty()) out.push_back({price, -1});
	for (size_t i = 0; i < children.size(); ++i) {
		if (i > 0 && children[i - 1] == children[i]) continue;
		const std::vector<std::pair<double, int>> lost = removals(children[i]);
		for (const auto& [leaf, left] : lost) {
			std::vector<int> rest = children;
			rest.erase(rest.begin() + std::ptrdiff_t(i));
			if (left >= 0) rest.push_back(left);
			out.push_back({leaf, shapeOf(price, std::move(rest))});
		}
	}
	return removals_[id] = std::move(out);
}

double Perks::minimum(const std::vector<int>& state) {
	if (state.empty()) return 0.0;
	if (auto it = totals_.find(state); it != totals_.end()) return it->second;
	size_t count = 0;
	for (int id : state) count += shapes_[size_t(id)].ranks.size();
	struct Choice {
		std::vector<int> rest;
		double last, bound;
	};
	std::vector<Choice> choices;
	const double m = play::tuning().perkPowerBase;
	for (size_t i = 0; i < state.size(); ++i) {
		const int id = state[i];
		if (i > 0 && state[i - 1] == id) continue;
		// The last rank bought is a leaf of one of the owned trees.
		const std::vector<std::pair<double, int>> lost = removals(id);
		for (const auto& [leaf, left] : lost) {
			std::vector<int> rest = state;
			rest.erase(rest.begin() + std::ptrdiff_t(i));
			if (left >= 0) rest.push_back(left);
			std::sort(rest.begin(), rest.end());
			const double last = roundedPrice(leaf * std::pow(m, double(count - 1)));
			choices.push_back({rest, last, last + bound(rest)});
		}
	}
	std::sort(choices.begin(), choices.end(), [](const Choice& a, const Choice& b) { return a.bound < b.bound; });
	double best = std::numeric_limits<double>::infinity();
	for (const Choice& c : choices) {
		if (c.bound >= best) continue;
		best = std::min(best, c.last + minimum(c.rest));
	}
	totals_[state] = best;
	return best;
}

double Perks::legacyTotal(const std::vector<std::string>& known) const {
	std::vector<std::string> seen;
	double total = 0;
	const double m = play::tuning().perkPowerBase;
	for (const std::string& value : known) {
		const std::string code = lower(value);
		if (!index_.count(code) || std::find(seen.begin(), seen.end(), code) != seen.end()) continue;
		total += roundedPrice(rankPrice_.at(code) * std::pow(m, double(seen.size())));
		seen.push_back(code);
	}
	return total;
}

double legacyCredit(Perks& p, const std::vector<std::string>& known, const double* stored) {
	if (stored && std::isfinite(*stored) && *stored >= 0.0) return std::min(*stored, 1.0e9);
	return std::min(1.0e9, std::max(0.0, p.legacyTotal(known) - p.total(known)));
}

double Perks::total(const std::vector<std::string>& known) {
	std::vector<std::string> have;
	for (const std::string& value : known) {
		const std::string code = lower(value);
		if (index_.count(code) && std::find(have.begin(), have.end(), code) == have.end()) have.push_back(code);
	}
	std::vector<std::string> allocation = have;
	std::sort(allocation.begin(), allocation.end());
	if (auto it = allocations_.find(allocation); it != allocations_.end()) return it->second;
	auto owned = [&have](const std::string& c) { return std::find(have.begin(), have.end(), c) != have.end(); };
	// The owned ranks as a forest: each under its owned prerequisite, every rank once. A rank in a prerequisite
	// loop (only an edited table has one) is a root where the walk first meets it.
	std::map<std::string, std::vector<std::string>> under;
	std::vector<std::string> roots;
	for (const std::string& code : have) {
		const std::string req = required(code);
		if (req != code && owned(req)) under[req].push_back(code);
		else roots.push_back(code);
	}
	std::set<std::string> placed;
	std::function<int(const std::string&)> shape = [&](const std::string& code) {
		placed.insert(code);
		std::vector<int> children;
		for (const std::string& child : under[code])
			if (!placed.count(child)) children.push_back(shape(child));
		return shapeOf(rankPrice_[code], std::move(children));
	};
	std::vector<int> state;
	for (const std::string& code : roots) state.push_back(shape(code));
	for (const std::string& code : have)
		if (!placed.count(code)) state.push_back(shape(code));
	std::sort(state.begin(), state.end());
	const double price = minimum(state);
	allocations_[allocation] = price;
	return price;
}

int64_t Perks::cost(const std::vector<std::string>& known, const std::string& code) {
	if (std::find(known.begin(), known.end(), code) != known.end() || !index_.count(code)) return 0;
	const double before = total(known);
	std::vector<std::string> after = known;
	after.push_back(code);
	return std::max<int64_t>(1, int64_t(std::min(MaxPrice, total(after) - before)));
}

bool Perks::learn(play::Training& t, float& exp, const std::string& code, const std::array<float, 3>* attributes) {
	const std::vector<std::string> open = available(t, attributes);
	if (std::find(open.begin(), open.end(), code) == open.end()) return false;
	const int64_t c = cost(t.perks, code);
	if (double(exp) < double(c)) return false;
	exp = float(double(exp) - double(c));
	t.perks.push_back(code);
	return true;
}

std::vector<Perks::Rank> Perks::ranks(const std::string& fam) const {
	std::vector<Rank> out;
	auto it = index_.find(fam + "1");
	if (it == index_.end()) return out;
	const size_t first = it->second;
	for (size_t i = 0; i < 3 && first + i < rows_.size(); ++i)
		out.push_back({codes_[first + i], int(first / 3), int(Database::number(*rows_[first + i], "modifier", 0))});
	return out;
}

Effect perkEffect(int group, int modifier) {
	Effect e;
	e.value = modifier;
	if (group < 7) {
		e.key = 10;
	} else if (group < 15) {
		e.key = 11;
	} else if (group <= 22) {
		static const int Keys[8] = {12, 14, 15, 16, 17, 3, 1, 22};
		e.key = Keys[group - 15];
		e.value = group == 15 ? (modifier + 100) >> 1 : modifier + (group == 22 ? 300 : 100);
		e.percent = true;
	} else if (group < 26) {
		e.key = 23;
	}
	return e;
}

std::vector<std::pair<int, int>> skillNumbers(int skill, int level, float dex) {
	std::vector<std::pair<int, int>> out{{5, level}};
	if (skill >= 0 && skill <= 2) out.push_back({skill == 2 ? 9 : 6, int(float(level) + dex - 25.0f)});
	return out;
}

double skillValue(const play::Training& t) {
	double total = 0;
	for (int s : t.skills) {
		const int level = std::clamp(s, 0, HighestTrainable);
		for (int n = 0; n < level; ++n) total += double(std::max(1, spanCost(n, n + 1)));
	}
	return total;
}

double refundAmount(Perks& p, const play::Training& t, const play::Training& baseline, bool full) {
	double value = skillValue(t) + p.total(t.perks) + t.refundCredit;
	if (!full) value -= skillValue(baseline) + p.total(baseline.perks);
	return value;
}

std::string refundReason(Perks& p, const play::Training& t, float exp, const play::Training* baseline, bool full) {
	if (full) return refundAmount(p, t, t, true) <= 0.0 ? "No allocated points to refund." : "";
	if (!baseline) return "Starting skills are unavailable for this character.";
	const double value = refundAmount(p, t, *baseline, false);
	if (double(exp) + value < 0.0) return "Not enough points to restore starting skills.";
	const bool same = t.perks == baseline->perks && t.skills == baseline->skills;
	return same && std::fabs(value) < 1.0e-5 ? "Starting skills are already restored." : "";
}

bool refund(Perks& p, play::Training& t, float& exp, const play::Training* baseline, bool full) {
	if (!refundReason(p, t, exp, baseline, full).empty()) return false;
	const double value = refundAmount(p, t, full ? t : *baseline, full);
	// training_refund.gd: skills and perks only; the script's attribute grants stay.
	const int str = t.str, dex = t.dex, intel = t.intel;
	t = full ? play::Training() : *baseline;
	t.refundCredit = 0;  // the old pricing credit is consumed exactly once
	t.str = str;
	t.dex = dex;
	t.intel = intel;
	exp = float(double(exp) + value);
	return true;
}

double rankValue(Perks& p, const play::Training& t, bool perk, const std::string& code) {
	if (!perk) {
		const int k = skillIndex(code);
		if (k < 0) return 0.0;
		const int level = t.skills[size_t(k)];
		return level > 0 && level <= HighestTrainable ? double(std::max(1, spanCost(level - 1, level))) : 0.0;
	}
	if (!p.row(code) || std::find(t.perks.begin(), t.perks.end(), code) == t.perks.end()) return 0.0;
	for (const std::string& child : t.perks)
		if (p.required(child) == code) return 0.0;
	std::vector<std::string> remaining = t.perks;
	remaining.erase(std::find(remaining.begin(), remaining.end(), code));
	return std::max(0.0, p.total(t.perks) - p.total(remaining));
}

bool unlearnRank(Perks& p, play::Training& t, float& exp, bool perk, const std::string& code) {
	const double value = rankValue(p, t, perk, code);
	if (value <= 0.0) return false;
	if (perk)
		t.perks.erase(std::find(t.perks.begin(), t.perks.end(), code));
	else
		--t.skills[size_t(skillIndex(code))];
	exp = float(double(exp) + value);
	return true;
}

std::string highestRank(const play::Training& t, const std::string& fam) {
	std::string best;
	for (const std::string& code : t.perks)
		if (family(code) == fam && (best.empty() || code > best)) best = code;
	return best;
}

}  // namespace training
}  // namespace ei
