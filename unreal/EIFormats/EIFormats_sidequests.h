#pragma once
// Side quests (game/side_quests.gd SideQuests, a remake feature on the
// original's quest maps): each maps/<q>.mq holds the quest's text ("quest
// <q>": its title line, then its description), its briefings (<q>_1 the
// offer, _2 the reject, _3 the reward), quest.reg (the "briefing receive" /
// "briefing complete" sections: exp, money, give quests, give items) and
// map.txt naming the zone map it plays on ("#res" + the map). A village
// offers, one at a time, the quests that play in a visited zone of its
// allod; state per quest: active, done, rewarded (CampaignState.side_quests).
#include <algorithm>
#include <cctype>
#include <charconv>
#include <locale>
#include <sstream>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "EIFormats.h"
#include "EIFormats_talk.h"

namespace ei::sidequests {

struct Quest {
	std::string id, mpr, title, desc;
	play::QuestDoc document;
	std::vector<Vec2> places;
	float objectiveExp = 0.0f, objectiveMoney = 0.0f;  // quest.reg [quest], separate from the briefing payout
	float exp = 0.0f;
	int money = 0;
	std::vector<std::string> receiveQuests, receiveItems;  // "briefing receive": give quests / give items
	std::vector<std::string> completeGive, completeTake;   // "briefing complete": give items / remove items, when lists (WikiKnowledge)
	// SideQuests.briefing_row: the rewards of its <q>_1 / _2 / _3 briefings ("briefing receive" / "reject" /
	// "complete"), as a briefings.db row would give them; not found where quest.reg has no such section.
	std::array<talk::Reward, 3> briefings;
};

inline std::string lowerOf(std::string s) {
	for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

inline std::string trimOf(const std::string& s) {
	const size_t a = s.find_first_not_of(" \t\r\n");
	if (a == std::string::npos) return {};
	return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

// A quest.reg section's key, any case (EIRegFile keys as written).
inline const reg::Value* regValue(const reg::File& f, const std::string& section, const std::string& key) {
	for (const auto& [name, sec] : f) {
		if (lowerOf(name) != section) continue;
		for (const auto& [k, v] : sec)
			if (lowerOf(k) == key) return &v;
	}
	return nullptr;
}

// SideQuests._list: a reg value's strings (a list or one), trimmed, the empty dropped.
inline std::vector<std::string> listOf(const reg::Value* v) {
	std::vector<std::string> out;
	if (!v) return out;
	for (const std::string& s : v->strings)
		if (!trimOf(s).empty()) out.push_back(trimOf(s));
	return out;
}

// Each questplaces string is one EI-space point, e.g. "{121;239.75}".
// from_chars is locale independent and must consume the entire coordinate.
inline bool placeCoordinate(const std::string& input, float& value) {
	const std::string s = trimOf(input);
	if (s.empty()) return false;
	const char* begin = s.data();
	const char* end = begin + s.size();
	if (*begin == '+') {
		++begin;
		if (begin == end || *begin == '-') return false;
	}
#if defined(_LIBCPP_VERSION)
	// Android's libc++ has no floating-point from_chars: the classic locale reads the same digits.
	// libc++ reads "0xff" as 255 where from_chars rejects it; a hex or a binary exponent is not a coordinate.
	if (std::string(begin, end).find_first_of("xXpP") != std::string::npos) return false;
	std::istringstream in(std::string(begin, end));
	in.imbue(std::locale::classic());
	in >> value;
	return !in.fail() && in.peek() == std::char_traits<char>::eof() && std::isfinite(value);
#else
	const auto result = std::from_chars(begin, end, value);
	return result.ec == std::errc{} && result.ptr == end && std::isfinite(value);
#endif
}

// SideQuests.briefing_row: one quest.reg briefing section in the dialog's reward terms (exp, money, give items,
// remove items, give quests, complete quests).
inline talk::Reward briefingReward(const reg::File& questReg, const std::string& section) {
	talk::Reward r;
	bool any = false;
	for (const auto& [name, sec] : questReg) any = any || (lowerOf(name) == section && !sec.empty());
	if (!any) return r;
	r.found = true;
	if (const reg::Value* v = regValue(questReg, section, "exp"); v && !v->numbers.empty()) r.experience = float(v->numbers[0]);
	if (const reg::Value* v = regValue(questReg, section, "money"); v && !v->numbers.empty()) r.money = int(v->numbers[0]);
	r.giveItems = listOf(regValue(questReg, section, "give items"));
	r.takeItems = listOf(regValue(questReg, section, "remove items"));
	r.giveQuests = listOf(regValue(questReg, section, "give quests"));
	r.completeQuests = listOf(regValue(questReg, section, "complete quests"));
	return r;
}

// DialogPanel._reward_lines' fallback: a quest map's briefing "<q>_<n>" (n 1 to 3) by its quest record.
inline talk::Reward questBriefingReward(const Quest& q, const std::string& brief) {
	const size_t cut = brief.rfind('_');
	if (cut == std::string::npos || cut + 2 != brief.size() || lowerOf(brief.substr(0, cut)) != q.id) return {};
	const int n = brief[cut + 1] - '0';
	return n >= 1 && n <= 3 ? q.briefings[size_t(n - 1)] : talk::Reward();
}

// SideQuests.all's record: the id (the file's name, lower case), the decoded
// "quest <q>" text and map.txt, and the parsed quest.reg.
inline Quest makeQuest(const std::string& id, const std::string& questText, const std::string& mapTxt, const reg::File& questReg) {
	Quest q;
	q.id = lowerOf(id);
	q.mpr = play::sideQuestMap(mapTxt);
	std::string text = questText;
	text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
	q.document = play::parseQuestDoc(text);
	const size_t nl = text.find('\n');
	q.title = trimOf(text.substr(0, nl));
	if (nl != std::string::npos) {
		const std::string rest = text.substr(nl + 1);
		q.desc = trimOf(rest.substr(0, rest.find('\n')));
	}
	for (const std::string& s : listOf(regValue(questReg, "quest", "questplaces"))) {
		const size_t sep = s.find(';');
		if (s.front() != '{' || s.back() != '}' || sep == std::string::npos) continue;
		Vec2 p;
		if (placeCoordinate(s.substr(1, sep - 1), p.x) && placeCoordinate(s.substr(sep + 1, s.size() - sep - 2), p.y))
			q.places.push_back(p);
	}
	if (const reg::Value* v = regValue(questReg, "quest", "exp"); v && !v->numbers.empty()) q.objectiveExp = float(v->numbers[0]);
	if (const reg::Value* v = regValue(questReg, "quest", "money"); v && !v->numbers.empty()) q.objectiveMoney = float(v->numbers[0]);
	if (const reg::Value* v = regValue(questReg, "briefing complete", "exp"); v && !v->numbers.empty()) q.exp = float(v->numbers[0]);
	if (const reg::Value* v = regValue(questReg, "briefing complete", "money"); v && !v->numbers.empty()) q.money = int(v->numbers[0]);
	q.receiveQuests = listOf(regValue(questReg, "briefing receive", "give quests"));
	q.receiveItems = listOf(regValue(questReg, "briefing receive", "give items"));
	if (const reg::Value* v = regValue(questReg, "briefing complete", "give items"); v && v->list) q.completeGive = listOf(v);
	if (const reg::Value* v = regValue(questReg, "briefing complete", "remove items"); v && v->list) q.completeTake = listOf(v);
	q.briefings = {briefingReward(questReg, "briefing receive"), briefingReward(questReg, "briefing reject"), briefingReward(questReg, "briefing complete")};
	return q;
}

// SideQuests.offers: none while a quest is active or done (one at a time);
// else, in file order, those not yet taken whose zone (zoneOfMap: the
// campaign zone whose map is the quest's, "" none) was visited and lies in
// the village's allod.
inline std::vector<const Quest*> offers(const std::vector<Quest>& all, const std::map<std::string, std::string>& states,
		const std::function<std::string(const std::string&)>& zoneOfMap, const std::function<bool(const std::string&)>& visited,
		const std::function<std::string(const std::string&)>& allodOf, const std::string& villageAllod) {
	std::vector<const Quest*> out;
	for (const auto& [id, state] : states)
		if (state == "active" || state == "done") return out;
	for (const Quest& q : all) {
		if (states.count(q.id)) continue;
		const std::string z = zoneOfMap(q.mpr);
		if (z.empty() || !visited(z) || allodOf(z) != villageAllod) continue;
		out.push_back(&q);
	}
	return out;
}

// SideQuests.active_in: the active quest that plays in this zone ("" none).
inline std::string activeIn(const std::vector<Quest>& all, const std::map<std::string, std::string>& states, const std::string& zone,
		const std::function<std::string(const std::string&)>& zoneOfMap) {
	for (const Quest& q : all) {
		const auto it = states.find(q.id);
		if (it != states.end() && it->second == "active" && zoneOfMap(q.mpr) == zone) return q.id;
	}
	return {};
}

// SideQuests.check_rewards: in a village, the first done quest whose zone
// lies in the village's allod (its <q>_3 reward conversation plays).
inline std::string rewardDue(const std::vector<Quest>& all, const std::map<std::string, std::string>& states,
		const std::function<std::string(const std::string&)>& zoneOfMap, const std::function<std::string(const std::string&)>& allodOf,
		const std::string& villageAllod) {
	for (const auto& [id, state] : states) {
		if (state != "done") continue;
		for (const Quest& q : all)
			if (q.id == id && allodOf(zoneOfMap(q.mpr)) == villageAllod) return id;
	}
	return {};
}

// The briefing id's quest: "z12q1_3" -> "z12q1" (SideQuests.briefing_row's get_slice).
inline std::string questOfBriefing(const std::string& brief) { return lowerOf(brief.substr(0, brief.find('_'))); }
// SideQuests.active_in: the active quest (states: id -> "active", ...) that plays on a zone whose terrain is `terrain`
// (its #res .mpr). AUD-66cd140: a quest's #res names its terrain, so a zone whose object map has another name
// (#res terrain objects) is matched by its terrain, not its .mob. "" none.
inline std::string activeOnTerrain(const std::vector<Quest>& quests, const std::map<std::string, std::string>& states,
	const std::string& terrain) {
	const std::string want = lowerOf(terrain);
	for (const Quest& q : quests) {
		const auto it = states.find(q.id);
		if (it != states.end() && it->second == "active" && !want.empty() && lowerOf(q.mpr) == want) return q.id;
	}
	return {};
}

}  // namespace ei::sidequests
