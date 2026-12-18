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
#include <set>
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
	int codePage = 0;  // the archive's prose, including short replies in its briefings
};

inline std::string lowerOf(std::string s) {
	for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

// CL-740: a legacy installer can rename a terrain while keeping its #maps minimap.
// Use only an unambiguous match for the journal. This must not redirect travel or quest state.
inline std::string journalMapZone(const daylight::Campaign& campaign, const daylight::Zone& quest) {
	if (quest.minimap.empty() || quest.sectorsX <= 0 || quest.sectorsY <= 0 || quest.allod.empty()) return {};
	const std::string minimap = lowerOf(quest.minimap), allod = lowerOf(quest.allod);
	std::string result;
	for (const auto& zone : campaign.zones) {
		if (zone.type != "game" || zone.sectorsX != quest.sectorsX || zone.sectorsY != quest.sectorsY ||
			lowerOf(zone.allod) != allod || lowerOf(zone.minimap) != minimap) continue;
		if (!result.empty()) return {};
		result = lowerOf(zone.id);
	}
	return result;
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

// CL-741: a Russian .mq can be mounted over a Western edition. Use the same
// letter majority as detectCodePage, but require a word and enough evidence
// in this single document. Keep the edition for short or ambiguous samples.
inline int questCodePage(const Bytes& raw, int edition) {
	if (edition == 1251) return edition;
	size_t high = 0, ascii = 0, run = 0, longest = 0;
	for (uint8_t b : raw) {
		if (b >= 0xc0 || b == 0xa8 || b == 0xb8) {
			++high;
			longest = std::max(longest, ++run);
		} else {
			run = 0;
			if ((b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z')) ++ascii;
		}
	}
	return high >= 8 && high > ascii && longest >= 4 ? 1251 : edition;
}

inline Quest readQuest(const ResArchive& archive, const std::string& id, int edition) {
	const Bytes raw = archive.read("quest " + id);
	const int page = questCodePage(raw, edition);
	Quest q = makeQuest(id, text::toUtf8(raw, page), text::toUtf8(archive.read(id + "/map.txt"), edition),
		reg::parse(archive.read(id + "/quest.reg")));
	q.codePage = page;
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
// Whether a quest map's zone name (its map.txt / #res, Quest::mpr) names the zone whose terrain (#res .mpr) is
// `terrain` and object map is `mob`. Godot (side_quests.gd zone_of -> campaign_map.gd zone_by_map) matches the
// campaign table's listed map name, which is the terrain of a zone listed "#res terrain objects" (AUD-66cd140) and the
// object map of one whose .mob names another terrain: gz6g lists zone6, and zone6.mob's terrain is zone6_2 (CL-733).
inline bool questPlaysOn(const std::string& questMap, const std::string& terrain, const std::string& mob) {
	const std::string want = lowerOf(questMap);
	return !want.empty() && (want == lowerOf(terrain) || want == lowerOf(mob));
}

// SideQuests.active_in: the active quest (states: id -> "active", ...) that plays on the zone whose terrain is
// `terrain` and object map `mob` (questPlaysOn). "" none.
inline std::string activeOnZone(const std::vector<Quest>& quests, const std::map<std::string, std::string>& states,
	const std::string& terrain, const std::string& mob) {
	for (const Quest& q : quests) {
		const auto it = states.find(q.id);
		if (it != states.end() && it->second == "active" && questPlaysOn(q.mpr, terrain, mob)) return q.id;
	}
	return {};
}

// CL-729: the quest maps were made for the multiplayer maps, which have none of the campaign's AddMob files, so a
// quest object can share a NID with a unit a zone script adds (gz7g's ambush Zone7Zasada.mob holds 1000084, z7q1's
// GoGo). Merged into the campaign zone, the quest's object then lost to the zone's (missing, or dead after the
// story's fight). The quest's clashing NIDs move to a fresh range instead, the same on every seat and every visit,
// and its script's references follow.
//
// The .mob names a zone script adds: AddMob( "Name.mob" ), as written, in order, each once (ignoring case).
inline std::vector<std::string> addMobFiles(const std::string& script) {
	std::vector<std::string> out;
	const std::string low = lowerOf(script);
	for (size_t at = low.find("addmob"); at != std::string::npos; at = low.find("addmob", at + 6)) {
		size_t open = low.find('"', at + 6);
		const size_t paren = low.find('(', at + 6);
		if (paren == std::string::npos || open == std::string::npos || open < paren) continue;
		bool plain = true;  // only blanks between "AddMob", its "(" and the opening quote
		for (size_t i = at + 6; i < open; ++i)
			if (i != paren && !std::isspace(static_cast<unsigned char>(low[i]))) plain = false;
		const size_t close = low.find('"', open + 1);
		if (!plain || close == std::string::npos) continue;
		const std::string name = script.substr(open + 1, close - open - 1);
		const bool seen = std::any_of(out.begin(), out.end(), [&name](const std::string& o) { return lowerOf(o) == lowerOf(name); });
		if (!name.empty() && !seen) out.push_back(name);
	}
	return out;
}

// The first NID of the range the clashing quest objects move to: above the runtime ids (world.gd new_uid counts up
// from 1.5e9) and below 2^31.
constexpr uint32_t QuestIdBase = 2000000000u;

// Old NID -> new for each quest object NID in `taken` (the zone map's and its AddMob files'), in the quest file's
// order, each to the next free id from QuestIdBase.
inline std::map<uint32_t, uint32_t> questIdRemap(const std::vector<uint32_t>& questNids, const std::set<uint32_t>& taken) {
	std::map<uint32_t, uint32_t> out;
	std::set<uint32_t> used(taken.begin(), taken.end());
	for (uint32_t n : questNids) used.insert(n);
	uint32_t next = QuestIdBase;
	for (uint32_t n : questNids) {
		if (!taken.count(n) || out.count(n)) continue;
		while (used.count(next)) ++next;
		out[n] = next;
		used.insert(next++);
	}
	return out;
}

// The quest script with its references to a moved NID renumbered: a string literal that is exactly the number
// (GetObjectByID( "1000084" )) and GetObject / GetObjectByID applied to it, also inside a literal (the objective
// targets: QObjKillUnit( "GetObject(1000324)" )).
inline std::string remapObjectIds(const std::string& script, const std::map<uint32_t, uint32_t>& remap) {
	if (remap.empty()) return script;
	auto moved = [&remap](const std::string& digits) -> const uint32_t* {
		uint32_t n = 0;
		const auto [end, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), n);
		if (digits.empty() || ec != std::errc() || end != digits.data() + digits.size()) return nullptr;
		const auto it = remap.find(n);
		return it != remap.end() ? &it->second : nullptr;
	};
	auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
	auto isWord = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '#'; };
	std::string out;
	out.reserve(script.size());
	size_t i = 0;
	bool inText = false;
	size_t textStart = 0;
	while (i < script.size()) {
		const char c = script[i];
		if (c == '"') {
			if (!inText) {
				// A literal that is exactly a moved number.
				const size_t close = script.find('"', i + 1);
				if (close != std::string::npos) {
					if (const uint32_t* to = moved(script.substr(i + 1, close - i - 1))) {
						out += '"' + std::to_string(*to) + '"';
						i = close + 1;
						continue;
					}
				}
				textStart = i;
			}
			inText = !inText;
			(void)textStart;
			out += c;
			++i;
			continue;
		}
		// GetObject( N ) / GetObjectByID( N ), in code or inside a literal.
		if ((c == 'G' || c == 'g') && (i == 0 || !isWord(script[i - 1]))) {
			const std::string low = lowerOf(script.substr(i, 13));
			size_t name = low.rfind("getobjectbyid", 0) == 0 ? 13 : low.rfind("getobject", 0) == 0 ? 9 : 0;
			if (name && !(i + name < script.size() && isWord(script[i + name]))) {
				size_t j = i + name;
				while (j < script.size() && script[j] == ' ') ++j;
				if (j < script.size() && script[j] == '(') {
					size_t k = j + 1;
					while (k < script.size() && script[k] == ' ') ++k;
					size_t d = k;
					while (d < script.size() && isDigit(script[d])) ++d;
					if (const uint32_t* to = d > k ? moved(script.substr(k, d - k)) : nullptr) {
						out.append(script, i, k - i);
						out += std::to_string(*to);
						i = d;
						continue;
					}
				}
			}
		}
		out += c;
		++i;
	}
	return out;
}

}  // namespace ei::sidequests
