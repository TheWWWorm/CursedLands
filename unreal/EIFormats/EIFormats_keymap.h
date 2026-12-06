#pragma once
// ei/keymap.gd: the installed game's config/keyboard.ini as the Classic key map when the player has none, and the
// WASD map derived from it (AUD-3e488cb: the port used compiled defaults, so a customized installation started with
// other controls than Godot). Key names are keyboard.ini's; a platform turns them into its keys. Header only.
#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ei::keymap {
// keymap.gd KEYS: keyboard.ini's key names in scan-code order (the order a map is walked and spare keys are taken).
inline constexpr std::array<const char*, 91> KeyNames = {
	"CTRL", "ALT", "SHIFT", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "+", "TAB",
	"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "[", "]", "A", "S",
	"D", "F", "G", "H", "J", "K", "L", ";", "'", "\\", "Z", "X", "C", "V",
	"B", "N", "M", ",", ".", "/", "KP_STAR", "SPACE", "CAPSLOCK", "F1", "F2", "F3", "F4",
	"F5", "F6", "F7", "F8", "F9", "F10", "PAUSE", "KP_HOME", "KP_UP", "KP_PGUP", "KP_MINUS",
	"KP_LEFT", "KP_CENTER", "KP_RIGHT", "KP_PLUS", "KP_END", "KP_DOWN", "KP_PGDN", "KP_INS", "KP_DEL", "F11",
	"F12", "KP_SLASH", "KP_NUMLOCK", "HOME", "UP", "PGUP", "LEFT", "RIGHT", "END", "DOWN",
	"PGDN", "INS", "DEL"};
// keymap.gd ACTIONS: the original's key actions (ids 1-59) and the remake's camera turn and wiki key.
inline constexpr std::array<const char*, 61> OriginalActions = {
	"pause", "decel", "accel", "obj", "camera_up", "camera_down", "camera_left", "camera_right", "camera_zoom_in",
	"camera_zoom_out", "camera_track", "camera_norm", "camera1", "camera2", "camera3", "camera4", "cs_head", "cs_body",
	"cs_rleg", "cs_lleg", "cs_rhand", "cs_lhand", "crawl", "sneak", "walk", "run", "swarm", "follow", "use_science",
	"spell1", "spell2", "spell3", "spell4", "spell5", "spell6", "spell7", "spell8", "weapon1", "weapon2", "weapon3",
	"weapon4", "item1", "item2", "item3", "item4", "w_info1", "w_info2", "w_info3", "w_info4", "w_text1", "w_text2",
	"w_minimap", "quicksave", "quickload", "select1", "select2", "select3", "select_all", "tutorial_script",
	"camera_rotate_left", "camera_rotate_right"};

// A key map: the index of a key in KeyNames -> its action (one action per key, ordered as keymap.gd's _sorted).
using Map = std::map<int, std::string>;

inline int keyIndex(std::string_view name) {
	std::string upper(name);
	for (char& c : upper) c = char(std::toupper(static_cast<unsigned char>(c)));
	for (size_t i = 0; i < KeyNames.size(); ++i)
		if (upper == KeyNames[i]) return int(i);
	return -1;
}
inline bool originalAction(std::string_view action) {
	return std::any_of(OriginalActions.begin(), OriginalActions.end(), [&](const char* a) { return action == a; });
}

// keymap.gd _read_map: "KEY action" per line; unknown keys and actions are skipped, case is ignored.
inline Map read(std::string_view text) {
	Map map;
	size_t at = 0;
	while (at <= text.size()) {
		const size_t end = std::min(text.find('\n', at), text.size());
		std::string_view line = text.substr(at, end - at);
		at = end + 1;
		std::vector<std::string> parts;
		for (size_t i = 0; i < line.size();) {
			while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) ++i;
			size_t j = i;
			while (j < line.size() && !std::isspace(static_cast<unsigned char>(line[j]))) ++j;
			if (j > i) parts.emplace_back(line.substr(i, j - i));
			i = j;
		}
		if (parts.size() < 2) continue;
		std::string action = parts[1];
		for (char& c : action) c = char(std::tolower(static_cast<unsigned char>(c)));
		const int key = keyIndex(parts[0]);
		if (key >= 0 && (originalAction(action) || action == "wiki_context")) map[key] = action;
	}
	return map;
}

inline bool binds(const Map& map, std::string_view action) {
	return std::any_of(map.begin(), map.end(), [&](const auto& p) { return p.second == action; });
}

// keymap.gd _remake_defaults: the remake's actions on their keys when the map leaves both free.
inline void remakeDefaults(Map& map) {
	static constexpr std::array<std::pair<const char*, const char*>, 3> Defaults = {
		{{"camera_rotate_left", "DEL"}, {"camera_rotate_right", "END"}, {"wiki_context", "F7"}}};
	for (const auto& [action, key] : Defaults) {
		const int at = keyIndex(key);
		if (at >= 0 && !map.count(at) && !binds(map, action)) map[at] = action;
	}
}

// keymap.gd wasd_defaults: the WASD preset over the Classic map; an action the preset displaced takes the first
// spare key (not B, J, G or a modifier: the remake's inventory, journal and quests).
inline Map wasd(const Map& base) {
	static constexpr std::array<std::pair<const char*, const char*>, 12> Preset = {
		{{"W", "camera_up"}, {"S", "camera_down"}, {"A", "camera_left"}, {"D", "camera_right"},
		 {"Q", "camera_rotate_left"}, {"E", "camera_rotate_right"}, {"9", "weapon1"}, {"0", "weapon2"},
		 {"-", "weapon3"}, {"+", "weapon4"}, {"R", "swarm"}, {"T", "use_science"}}};
	Map out;
	for (const auto& [key, action] : base)
		if (action != "weapon1" && action != "weapon2" && action != "weapon3" && action != "weapon4" && action != "swarm" &&
			action != "use_science")
			out[key] = action;
	for (const auto& [key, action] : Preset) out[keyIndex(key)] = action;
	for (const auto& [key, action] : base) {
		if (binds(out, action)) continue;
		for (int i = 0; i < int(KeyNames.size()); ++i) {
			const std::string_view name = KeyNames[i];
			if (out.count(i) || name == "B" || name == "J" || name == "G" || name == "CTRL" || name == "ALT" || name == "SHIFT") continue;
			out[i] = action;
			break;
		}
	}
	return out;
}

// The key names bound to an action, in map order.
inline std::vector<std::string> keysFor(const Map& map, std::string_view action) {
	std::vector<std::string> out;
	for (const auto& [key, a] : map)
		if (a == action) out.push_back(KeyNames[key]);
	return out;
}

// The installed file's keys for one layout: Classic is the file with the remake's defaults, WASD derives from it.
inline Map layout(std::string_view installed, bool classic) {
	Map map = read(installed);
	remakeDefaults(map);
	return classic ? map : wasd(map);
}
}  // namespace ei::keymap
