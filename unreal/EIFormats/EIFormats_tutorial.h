#pragma once
// The tutorial hints (ui/tutorial_panel.gd TutorialPanel, game/tutorial_guide.gd
// TutorialGuide, game/tutorial_progress.gd TutorialProgress): the topics, the
// mouse and keyboard prompts, the original "tutorial <id>" pages, the hint
// card's timing and the local learning history. Header only.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace ei {
namespace tutorial {

// TutorialGuide.TOPICS: id, title, brief, detail (English; RemakeText translates).
struct Topic {
	const char* id;
	const char* title;
	const char* brief;
	const char* detail;
};
inline const std::vector<Topic>& topics() {
	static const std::vector<Topic> t = {
		{"zt1", "Moving", "Select your hero, then choose a destination.", "Move, run or sneak using the movement control. Select portraits to change the active character."},
		{"zt2", "Camera", "Look around to find a clear view of your path.", "Camera controls depend on your view mode. Centre the camera to return to your selected hero."},
		{"zt3", "Objectives", "Open your objectives to review the next step.", "The journal keeps conversations. The message log keeps recent notices."},
		{"zt4", "Tactical pause", "Pause when you need time to plan your orders.", "Orders can be given while paused. In co-op, shared pause and speed depend on the host settings."},
		{"zt5", "Attacking", "Choose a visible enemy to attack.", "Attack-move engages enemies along the route. Forced commands can target otherwise friendly units."},
		{"zt6", "Loot", "Collect trophies from defeated enemies.", "Collected items go into the inventory. Check their value and weight before your next trip."},
		{"zt7", "Healing", "Wounded? Choose Healing, then your hero.", "Spells need stamina and time to cast. Your target must be in range; an interrupted cast may not heal."},
		{"zt8", "Saving", "Save at a quiet moment before moving on.", "Use the game menu for saves and loads. Quick save and autosave keep separate recovery points."},
		{"zt9", "Combat stance", "Choose defensive or aggressive behaviour on the movement control.", "Aggressive characters engage nearby enemies. Defensive behaviour gives you more control over engagement."},
		{"zt10", "Minimap", "Use the minimap to orient yourself and choose a route.", "Zoom changes the visible area. Map symbols mark known units, objectives and exits."},
		{"zt11", "Message log", "Review missed messages in the log.", "Switch between messages and collected items to find what just happened."},
		{"zt12", "Character status", "Inspect your hero to check wounds and active effects.", "The character panel has views for health, attributes, equipment and effects."},
		{"zt13", "Stealth", "Sneak or crawl to become harder to notice.", "Movement changes speed, stamina, noise and visibility. Watch enemy awareness before approaching."},
		{"zt14", "Use and steal", "Choose Use/Steal, then the object or character.", "Stealing can fail and alert the victim. Mechanisms also use this action."},
		{"zt15", "Aimed strikes", "Choose an aimed strike to target a body part.", "Small targets are harder to hit. Wounds to different body parts have different effects."},
		{"zt16", "Leaving an area", "Lead your party to an available exit.", "Check the travel map for destinations and routes back to camp. Some exits require quest progress."},
		{"zt17", "Weapon slots", "Switch weapons using your equipped weapon slots.", "Assign weapons in the equipment screen before using their quick slots in the field."},
		{"zt18", "Quick items", "Choose a belt item, then its target.", "Potions and wands may have limited uses. Assign them to the belt in the equipment screen."},
		{"zt19", "Quest completion", "Review your objectives before returning for a reward.", "Some tasks finish immediately; others require returning to the person who gave them."},
		{"zt20", "Party selection", "Select portraits to command individual companions.", "Select the whole party for shared orders, or command one character for a precise task."},
		{"zt21", "Backstab", "Approach an unaware enemy from behind.", "Stealth and awareness matter. An enemy who notices you can turn before the strike."},
		{"zt22", "Pickpocketing", "Get close without being noticed before trying to steal.", "Use/Steal attempts a theft from a character. A failed attempt may provoke a fight."},
		{"zt23", "Water and terrain", "Look for a shallow route across the water.", "Depth and terrain height can prevent passage. Try a different route if a movement order fails."},
		{"zt24", "Taking quests", "Talk to characters to discover new tasks.", "Read the available conversation topics, then check your objectives after accepting a task."},
		{"base", "In the village", "Talk to villagers for quests, services and companions.", "Conversation topics change with events. Shops offer equipment, training and construction."},
		{"global_map", "Travel", "Choose an available destination on the travel map.", "Routes and destinations open as you explore and complete quests. You can return to camp between trips."},
		{"quest_global_map", "Choosing a quest", "Select a quest to review its destination.", "Read its objectives before choosing where to travel."},
		{"quest_mission", "Quest map", "Select an objective to see its details and location.", "Main objectives and smaller steps appear separately. Use the area map to plan your route."},
		{"camp_weapons", "Equipment", "Choose a character, then place gear in a matching slot.", "Weapon slots and belt slots become quick actions during play. Compare protection, damage and weight."},
		{"camp_skills", "Training", "Spend experience on the skills your character needs.", "Check attributes, skills and abilities, then assign usable spells to the spell slots."},
		{"camp_item_trade", "Item trading", "Choose items, review the total, then confirm the trade.", "Buying and selling use different prices. Check the character and your money before confirming."},
		{"camp_spell_trade", "Spell trading", "Choose spells, review the total, then confirm the trade.", "Check the required school knowledge and stamina before buying a spell."},
		{"camp_item_constr", "Item construction", "Choose a blueprint, add materials, then review the result.", "Construction and dismantling have costs. Enchantments must fit the item energy and complexity limits."},
		{"camp_spell_constr", "Spell construction", "Choose a base spell, add compatible runes, then review it.", "Runes change power, duration, complexity and stamina cost. Check the limits before assembling."},
		{"camp_repair", "Repair", "Choose damaged equipment and check its repair price.", "Durability falls with use. Repair damaged equipment before it becomes unusable."},
		{"options", "Controls and options", "Select a setting to read what it changes.", "Keyboard and gamepad bindings can be changed here. Contextual hints can be disabled; the guide stays available."},
	};
	return t;
}
inline const Topic* topic(const std::string& id) {
	for (const Topic& t : topics())
		if (id == t.id) return &t;
	return nullptr;
}
// TutorialGuide.canonical: global_map_nocamp is global_map.
inline std::string canonical(const std::string& id) { return id == "global_map_nocamp" ? "global_map" : id; }
// TutorialGuide.available: a topic, or an id whose "tutorial <id>" has pages; never lmp.
inline bool available(const std::string& id, bool hasPages) { return id != "lmp" && (topic(id) || hasPages); }
// TutorialGuide.prompt's inputs, read when the card or the guide is shown (AUD-69bc865): the device in use
// (PadInput.active, TouchInput.enabled, direct control), the labels of the pad's sticks and bound buttons, the
// direct-movement keys and the healing spell the context found (zt7). The default is the mouse and keyboard.
struct Device {
	bool pad = false, touch = false, direct = false;
	std::string stickLeft = "LS", stickRight = "RS", dpadUp = "UP";
	std::string interact, system, actions, gait, context, items, mod;
	std::string directKeys;  // "W / A / S / D"
	std::string spell;       // the usable healing spell's title, empty when none
};
// A line to translate: its English key and the values for its %s in order; a value marked true is a key itself.
struct Line {
	std::string key;
	std::vector<std::pair<std::string, bool>> args;
};
// TutorialGuide.game_wheel_binding: the game wheel's button, Mod+ first under direct control.
inline std::string gameWheel(const Device& d) { return (d.direct ? d.mod + "+" : std::string()) + d.system; }
// TutorialGuide.prompt.
inline Line prompt(const std::string& id, const Device& d) {
	const auto with = [](const char* key, std::vector<std::pair<std::string, bool>> args) { return Line{key, std::move(args)}; };
	const auto value = [](const std::string& v) { return std::pair<std::string, bool>{v, false}; };
	if (id == "zt1") {
		if (d.pad) return with("Move with %s.", {value(d.stickLeft)});
		if (d.touch) return {"Tap the ground to move your selected hero.", {}};
		if (d.direct) return with("Move with %s.", {value(d.directKeys)});
		return {"Click the ground to move; double-click to run.", {}};
	}
	if (id == "zt2") {
		if (d.pad) return with("Move the camera with %s.", {value(d.stickRight)});
		if (d.direct) return {"Move the mouse to look around.", {}};
		if (!d.touch) return {"Drag with the right mouse button to turn the camera.", {}};
	}
	if (id == "zt5" && d.pad) return with("Aim at the enemy and press %s.", {value(d.direct ? d.system : d.interact)});
	if (id == "zt7") {
		const Topic* t = topic(id);
		const std::pair<std::string, bool> name = d.spell.empty() ? std::pair<std::string, bool>{t ? t->title : "", true} : value(d.spell);
		if (d.pad) return with("Use %s \u2192 %s, then target your wounded hero.", {value(d.actions), name});
		if (!d.spell.empty()) return with("Choose %s, then your wounded hero.", {name});
	}
	if (d.pad) {
		if (id == "zt13") return with("Use %s to choose a movement mode.", {value(d.gait)});
		if (id == "zt14" || id == "zt22") return with("Open the actions wheel with %s to choose Use/Steal.", {value(d.actions)});
		if (id == "zt15") return with("Aim at a body part with %s before attacking.", {value(d.context)});
		if (id == "zt17" || id == "zt18") return with("Use %s to choose a weapon or belt item.", {value(d.items)});
		if (id == "zt20") return with("Use %s to select a companion; hold it to select everyone.", {value(d.dpadUp)});
	}
	const Topic* t = topic(id);
	return {t ? t->brief : "Tips stay available in the guide after they disappear.", {}};
}
// The mouse and keyboard prompt's key.
inline std::string prompt(const std::string& id) { return prompt(id, Device{}).key; }
// TutorialGuide.tips (the expanded card's bullet lines).
inline std::vector<Line> tips(const std::string& id, const Device& d) {
	std::vector<Line> out;
	if (id == "zt7")
		out.push_back(d.pad ? Line{"Select a spell in the actions wheel. Aim at your hero and confirm with %s.", {{d.interact, false}}}
			: Line{"Select a spell slot, then your hero or portrait. Select the same slot again to cancel.", {}});
	if (const Topic* t = topic(id)) out.push_back({t->detail, {}});
	return out;
}
inline std::vector<std::string> tips(const std::string& id) {
	std::vector<std::string> out;
	for (const Line& l : tips(id, Device{})) out.push_back(l.key);
	return out;
}

// TutorialGuide.pages: "tutorial <id>"'s #screen pages (#text: a "tutor" key);
// the first plain line before any page is the title's "tutor" key.
struct Page {
	std::string headKey, textKey;
};
inline std::vector<Page> pages(const std::string& doc, std::string& titleKey) {
	std::vector<Page> out;
	std::istringstream in(doc);
	std::string raw, want;
	bool inPage = false;
	Page page;
	titleKey.clear();
	while (std::getline(in, raw)) {
		std::string l = raw;
		l.erase(0, l.find_first_not_of(" \t\r"));
		l.erase(l.find_last_not_of(" \t\r") + 1);
		if (l.empty()) continue;
		if (l == "#screen") {
			if (inPage) out.push_back(page);
			page = {};
			inPage = true;
			want = "head";
		} else if (l == "#text") {
			want = "text";
		} else if (l[0] == '#') {
			continue;
		} else if (!want.empty()) {
			(want == "head" ? page.headKey : page.textKey) = l;
			want.clear();
		} else if (!inPage && titleKey.empty()) {
			titleKey = l;
		}
	}
	if (inPage) out.push_back(page);
	out.erase(std::remove_if(out.begin(), out.end(), [](const Page& p) { return p.textKey.empty(); }), out.end());
	return out;
}

// TutorialPanel's timing (seconds).
constexpr float Dwell = 9.0f, Fade = 0.45f, Quiet = 8.0f, Stale = 24.0f;

// TutorialProgress: per topic the flags it reached (encountered, shown, read,
// dismissed, acted); kept as "<id>=<flag>,<flag>" lines.
using Progress = std::map<std::string, std::set<std::string>>;
inline bool has(const Progress& p, const std::string& id, const std::string& flag = "encountered") {
	const auto it = p.find(id);
	return it != p.end() && it->second.count(flag) > 0;
}
// The order topics were first met (TutorialProgress's "encountered" time):
// the "~order" record's "<n>:<id>" entries, kept beside the topics.
constexpr const char* OrderKey = "~order";
inline int encounterOrder(const Progress& p, const std::string& id) {
	const auto it = p.find(OrderKey);
	if (it == p.end()) return 0;
	for (const std::string& f : it->second) {
		const size_t c = f.find(':');
		if (c != std::string::npos && f.compare(c + 1, std::string::npos, id) == 0) return std::atoi(f.substr(0, c).c_str());
	}
	return 0;
}
inline void record(Progress& p, const std::string& id, const std::string& flag = "encountered") {
	if (!p.count(id) && id != OrderKey) {
		int n = 0;
		if (const auto it = p.find(OrderKey); it != p.end())
			for (const std::string& f : it->second) n = std::max(n, std::atoi(f.c_str()));
		p[OrderKey].insert(std::to_string(n + 1) + ":" + id);
	}
	p[id].insert("encountered");
	p[id].insert(flag);
}
// TutorialProgress.recent: the topics met, the latest first (a history from
// before the order was kept: those last, by id).
inline std::vector<std::string> recent(const Progress& p) {
	std::vector<std::string> ids;
	for (const auto& [id, _] : p)
		if (id != OrderKey) ids.push_back(id);
	std::stable_sort(ids.begin(), ids.end(), [&p](const std::string& a, const std::string& b) { return encounterOrder(p, a) > encounterOrder(p, b); });
	return ids;
}
// TutorialGuide.CONTEXT_ONLY: in the guide only once met.
inline bool contextOnly(const std::string& id) { return id == "zt19" || id == "zt21" || id == "zt22" || id == "zt24"; }
// WikiCatalog.refresh_guides' "Getting started": "recent" (the recent hints)
// first, then every topic in order and the met ids beyond them; a
// context-only topic not yet met and one the edition lacks are left out.
inline std::vector<std::string> guideEntries(const Progress& p, const std::function<bool(const std::string&)>& isAvailable) {
	std::vector<std::string> ids, out = {"recent"};
	for (const Topic& t : topics()) ids.push_back(t.id);
	for (const std::string& id : recent(p))
		if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
	for (const std::string& id : ids) {
		if (contextOnly(id) && !p.count(id)) continue;
		if (!isAvailable(id)) continue;
		out.push_back(id);
	}
	return out;
}
inline Progress parseProgress(const std::string& text) {
	Progress out;
	std::istringstream in(text);
	std::string line;
	while (std::getline(in, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		const size_t eq = line.find('=');
		if (eq == std::string::npos || eq == 0) continue;
		std::set<std::string>& flags = out[line.substr(0, eq)];
		std::istringstream list(line.substr(eq + 1));
		std::string f;
		while (std::getline(list, f, ','))
			if (!f.empty()) flags.insert(f);
		if (line.compare(0, eq, OrderKey) != 0) flags.insert("encountered");
	}
	return out;
}
inline std::string serializeProgress(const Progress& p) {
	std::string out;
	for (const auto& [id, flags] : p) {
		out += id + "=";
		bool first = true;
		for (const std::string& f : flags) {
			out += (first ? "" : ",") + f;
			first = false;
		}
		out += "\n";
	}
	return out;
}

// TutorialContext (game/tutorial_context.gd): what the player's units did,
// sampled every 0.25 s of the field. A sample: whether a unit of the party
// fights an enemy or is an enemy's target, the opponents' state, each party
// character (hero or mercenary) and the camera's yaw / pitch (radians) and
// distance (m).
struct HeroSample {
	int64_t uid = 0;
	float x = 0, y = 0, hp = 0, maxHp = 0;
	int gait = 0;
	bool aggressive = true, orderFailed = false;
	int actions = 0;            // _action_serial: attacks begun so far
	std::string healSpell;      // a healing spell this (first selected, able) unit can cast now
};
struct Sample {
	bool combat = false;
	std::vector<int64_t> opponents;     // the enemies in those fights this sample
	std::map<int64_t, int> opponentState;  // 0 alive, 1 dead, 2 gone (for every tracked opponent)
	std::vector<HeroSample> heroes;
	float yaw = 0, pitch = 0, distance = 0;
	float dt = 0.25f;
};
struct Observed {
	bool combat = false, recovered = false, healingReady = false, needsHealing = false, battleDamage = false;
	std::vector<std::string> acted;  // zt1 moved, zt2 camera, zt5 attack, zt9 aggressive, zt13 gait
	std::string spell;
	int64_t healer = -1, wounded = -1;
};
class Context {
public:
	void reset() { *this = Context(); }
	// The opponents to report the state of in the next sample.
	std::vector<int64_t> tracked() const {
		std::vector<int64_t> out;
		for (const auto& [id, _] : opponents_) out.push_back(id);
		return out;
	}
	Observed sample(const Sample& s) {
		Observed o;
		o.combat = s.combat;
		if (s.combat && !wasCombat_) {
			victory_ = false;
			battleDamage_.clear();
			opponents_.clear();
		}
		for (auto& [id, active] : opponents_) active = false;
		for (int64_t id : s.opponents) opponents_[id] = true;
		bool moved = false;
		const HeroSample* wounded = nullptr;
		const HeroSample* healer = nullptr;
		for (const HeroSample& h : s.heroes) {
			const auto it = previous_.find(h.uid);
			if (it != previous_.end()) {
				const HeroSample& old = it->second;
				const float dx = h.x - old.x, dy = h.y - old.y;
				if (std::sqrt(dx * dx + dy * dy) > 0.2f && !h.orderFailed) moved = true;
				if (h.gait != old.gait) o.acted.push_back("zt13");
				if (h.aggressive != old.aggressive) o.acted.push_back("zt9");
				if (h.uid == lastWounded_ && h.hp > old.hp + 0.1f) o.recovered = true;
				if (h.hp < old.hp - 0.1f && (s.combat || wasCombat_)) battleDamage_[h.uid] = true;
				if (h.actions != old.actions) o.acted.push_back("zt5");
			}
			previous_[h.uid] = h;
			if (h.hp < h.maxHp - 0.5f && battleDamage_.count(h.uid)) wounded = &h;
			if (!healer && !h.healSpell.empty()) {
				healer = &h;
				o.spell = h.healSpell;
			}
		}
		if (moved) o.acted.push_back("zt1");
		wasCombat_ = s.combat;
		for (auto it = opponents_.begin(); it != opponents_.end();) {
			const auto st = s.opponentState.find(it->first);
			// A currently reported opponent is live until the adapter reports a terminal state.
			const int state = st != s.opponentState.end() ? st->second : (it->second ? 0 : 2);
			if (state == 1) victory_ = true;
			it = state == 0 ? std::next(it) : opponents_.erase(it);
		}
		calm_ = s.combat ? 0.0f : calm_ + s.dt;
		if (cameraKnown_) {
			const float a = s.yaw - yaw_, b = s.pitch - pitch_, c = s.distance - distance_;
			if (std::sqrt(a * a + b * b + c * c) > 0.02f) o.acted.push_back("zt2");
		}
		cameraKnown_ = true;
		yaw_ = s.yaw;
		pitch_ = s.pitch;
		distance_ = s.distance;
		o.needsHealing = wounded && healer;
		o.healingReady = victory_ && calm_ >= 2.5f && o.needsHealing;
		o.battleDamage = !battleDamage_.empty();
		o.healer = healer ? healer->uid : -1;
		o.wounded = wounded ? wounded->uid : -1;
		lastWounded_ = o.wounded;
		return o;
	}

private:
	std::map<int64_t, HeroSample> previous_;
	std::map<int64_t, bool> opponents_, battleDamage_;
	float calm_ = 0, yaw_ = 0, pitch_ = 0, distance_ = 0;
	bool victory_ = false, wasCombat_ = false, cameraKnown_ = false;
	int64_t lastWounded_ = -1;
};

// TutorialGuide.article (mouse and keyboard): the prompt and the tips, the
// help key's line, then the original's pages under "Classic edition
// reference". English kinds are translated by the caller (RemakeText); the
// pages' texts are the edition's own. Help: "Open help: %s" with the key.
struct Block {
	enum Kind { Text, Heading, Help, PageHeading, PageText } kind = Text;
	std::string text;
	std::vector<std::pair<std::string, bool>> args;  // a Text line's %s values (Line.args)
};
struct ResolvedPage {
	std::string head, text;  // the "tutor" texts
};
inline std::vector<Block> article(const std::string& id, const std::vector<ResolvedPage>& source, const Device& d = Device{}) {
	const Line first = prompt(id, d);
	std::vector<Block> out = {{Block::Text, first.key, first.args}};
	for (const Line& t : tips(id, d)) out.push_back({Block::Text, t.key, t.args});
	// With the pad: the game wheel's Help and Guide; else the help key.
	if (d.pad) out.push_back({Block::Text, "Open the game wheel with %s. Choose Help for the last hint or Guide to browse all lessons.", {{gameWheel(d), false}}});
	else out.push_back({Block::Help, "Open help: %s"});
	if (!source.empty()) {
		out.push_back({Block::Heading, "Classic edition reference"});
		out.push_back({Block::Text, "These original pages describe classic mouse and keyboard controls. Use the guidance above for current settings and gamepad controls."});
		for (const ResolvedPage& page : source) {
			out.push_back({Block::PageHeading, page.head});
			// String(page.text).split("\n\n", false), each stripped.
			size_t at = 0;
			while (at <= page.text.size()) {
				size_t end = page.text.find("\n\n", at);
				if (end == std::string::npos) end = page.text.size();
				std::string para = page.text.substr(at, end - at);
				para.erase(0, para.find_first_not_of(" \t\r\n"));
				const size_t last = para.find_last_not_of(" \t\r\n");
				para.erase(last == std::string::npos ? 0 : last + 1);
				if (!para.empty()) out.push_back({Block::PageText, para});
				at = end + 2;
			}
		}
	}
	return out;
}

// The hint card's state (TutorialPanel show_tutorial / _process / show_last / close).
struct Hints {
	std::string current, last, pending;
	float pendingAge = 0, remaining = 0, quiet = 0;
	bool visible = false, expanded = false, manual = false;
	int presented = 0;
	// The last context sample (TutorialPanel._context): a fight closes an
	// automatic card and holds the pending one; zt7 waits for healing_ready.
	bool combat = false, healingReady = false;
	// _process's sampling: the topics done close their card and are not shown
	// again; after a won fight a wounded party with a healer gets zt7, closed
	// again once healed or no longer needed.
	void observe(const Observed& o, bool zt7Available, bool enabled, Progress& p) {
		combat = o.combat;
		healingReady = o.healingReady;
		for (const std::string& id : o.acted) {
			record(p, id, "acted");
			if (current == id && !manual) close(false, p);
		}
		if (o.healingReady && !has(p, "zt7", "shown")) request("zt7", zt7Available, enabled, p);
		if (current == "zt7" && !manual && (o.recovered || !o.needsHealing)) close(false, p);
	}
	// show_tutorial: the latest eligible request waits for a quiet moment.
	void request(const std::string& rawId, bool isAvailable, bool enabled, Progress& p) {
		const std::string id = canonical(rawId);
		if (!isAvailable) return;
		record(p, id);
		last = id;
		if (!enabled || has(p, id, "shown") || has(p, id, "acted")) return;
		pending = id;
		pendingAge = 0;
	}
	void present(const std::string& id, bool byHand, Progress& p) {
		current = last = id;
		expanded = manual = byHand;
		remaining = Dwell;
		visible = true;
		++presented;
		if (pending == id) pending.clear();  // AUD-d9f1f9c: read by hand, not shown again automatically
		record(p, id, "shown");
		if (byHand) record(p, id, "read");
	}
	void close(bool dismissed, Progress& p) {
		if (dismissed && !current.empty()) record(p, current, "dismissed");
		visible = expanded = manual = false;
		remaining = 0;
		quiet = Quiet;
		current.clear();
	}
	// show_last (the tutorial key): the open card expanded closes; else the
	// current or last topic, expanded and kept until closed.
	void showLast(Progress& p) {
		if (visible && expanded) {
			close(false, p);
			return;
		}
		const std::string id = visible && !current.empty() ? current : last;
		if (!id.empty()) present(id, true, p);
	}
	// _process: real seconds; usable = the field shows (no menu, conversation,
	// movie or village); returns true when a card was just presented (its cue sound).
	bool tick(float dt, bool usable, bool enabled, Progress& p) {
		if (!pending.empty()) {
			pendingAge += dt;
			if (pendingAge > Stale) pending.clear();
		}
		if (!usable) return false;
		quiet = std::max(0.0f, quiet - dt);
		bool shown = false;
		if (visible && !manual && combat) close(false, p);
		if (!pending.empty()) {
			if (has(p, pending, "acted")) {
				pending.clear();
			} else if (enabled && !visible && quiet <= 0.0f && !combat && (pending != "zt7" || healingReady)) {
				// AUD-d9f1f9c: with hints off a queued lesson waits (and goes stale) instead of being marked shown, its
				// cue played and the card closed at once.
				const std::string id = pending;
				pending.clear();
				present(id, false, p);
				shown = true;
			}
		}
		if (!visible) return shown;
		if (!enabled && !manual) {
			close(false, p);
			return shown;
		}
		if (!manual && !shown) {
			remaining -= dt;
			if (remaining <= 0.0f) close(false, p);
		}
		return shown;
	}
	float alpha() const { return manual ? 1.0f : std::clamp(remaining / Fade, 0.0f, 1.0f); }
};

// The guide's two columns inside its panel (AUD-3b9ca73): the topic list (listWidth wide) beside the article, or,
// when the article would be narrower than minArticle, the list above the article across the whole width (wiki_panel.gd
// switches to its stacked layout by the available width). Units are the caller's; every box has a positive size.
struct GuideColumns {
	float listX0 = 0, listY0 = 0, listX1 = 0, listY1 = 0;
	float articleX0 = 0, articleY0 = 0, articleX1 = 0, articleY1 = 0;
	bool stacked = false;
};
// The guide list's scroll that shows row index whole (AUD-ee99d5e: keyboard selection and a late topic opened
// directly were clipped below the list; wiki_results.gd scrolls the selected row into view). Rows are entryH tall
// after a top pad; the list is listH tall and scrolls in [0, count * entryH + 2 * pad - listH]. A row already in view
// keeps the scroll; one above moves to its top, one below to its bottom.
inline float guideListScroll(int index, float scroll, float entryH, float pad, float listH, int count) {
	const float maxScroll = std::max(0.0f, float(count) * entryH + 2.0f * pad - listH);
	if (index >= 0 && index < count) {
		const float top = pad + float(index) * entryH, bottom = top + entryH;
		if (top < scroll) scroll = top - pad;
		else if (bottom > scroll + listH) scroll = bottom + pad - listH;
	}
	return std::clamp(scroll, 0.0f, maxScroll);
}

inline GuideColumns guideColumns(float x0, float y0, float x1, float y1, float pad, float listWidth, float minArticle) {
	GuideColumns c;
	const float w = std::max(x1 - x0, 1.0f), h = std::max(y1 - y0, 1.0f);
	x1 = x0 + w;
	y1 = y0 + h;
	if (w - listWidth - pad >= minArticle) {
		c.listX0 = x0; c.listY0 = y0; c.listX1 = x0 + listWidth; c.listY1 = y1;
		c.articleX0 = c.listX1 + pad; c.articleY0 = y0; c.articleX1 = x1; c.articleY1 = y1;
		return c;
	}
	// Stacked: the list takes a third of the height (it scrolls), the article the rest.
	c.stacked = true;
	const float listH = std::max((h - pad) / 3.0f, 1.0f);
	c.listX0 = x0; c.listY0 = y0; c.listX1 = x1; c.listY1 = y0 + listH;
	c.articleX0 = x0; c.articleY0 = std::min(c.listY1 + pad, y1 - 1.0f); c.articleX1 = x1; c.articleY1 = y1;
	return c;
}

}  // namespace tutorial
}  // namespace ei
