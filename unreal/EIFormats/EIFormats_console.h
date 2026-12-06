#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

// The developer console's pure parts (ui/console_catalog.gd, game/console_tools.gd,
// game/console_commands.gd): its catalog, word splitting, the allowed script calls.
namespace ei::console {

struct Row {
	const char* syntax;
	const char* help;
	const char* example;
};
inline const std::vector<Row>& rows() {
	static const std::vector<Row> r = {
		{"help [filter]", "Search commands and examples.", "help teleport"},
		{"thingamabob", "Unlock console commands.", "thingamabob"},
		{"status", "Show build, campaign, scene clock and party diagnostics.", "status"},
		{"party", "List party names, IDs, health, energy and coordinates.", "party"},
		{"inspect [target]", "Inspect selected units, hero, party, an ID or a script name.", "inspect selected"},
		{"heal [target]", "Restore attached body parts and energy of living targets. Default: party.", "heal party"},
		{"god [on|off]", "Show or change basic host-party invulnerability.", "god on"},
		{"teleport x y [target]", "Place one living target on nearby walkable ground. Default: hero.", "teleport 100 100 hero"},
		{"zones [filter]", "Find installed destinations by name or zone ID.", "zones"},
		{"travel zone [entrance]", "Travel directly without completing quest requirements. Default entrance: 1.", "travel gz1g 1"},
		{"time [hour] [run|freeze]", "Read, set or freeze scene time; the hour must be below 24.", "time 12 freeze"},
		{"give 0 money|exp amount", "Give money or experience to the host party.", "give 0 money 1000"},
		{"getvar 0 name", "Read a campaign variable.", "getvar 0 gtime"},
		{"setvar 0 name value", "Change a campaign variable.", "setvar 0 console_probe 1"},
		{"listvar 0 [file]", "Show or save campaign variables.", "listvar 0 variables.txt"},
		{"loadvar 0 file", "Import campaign variables from a text file.", "loadvar 0 variables.txt"},
		{"exec file", "Run console commands from a text file.", "exec commands.txt"},
		{"report [file]", "Save build, renderer, campaign diagnostics and console output for a bug report.", "report report.txt"},
		{"log [file]", "Save console output as plain text.", "log console.txt"},
		{"copy", "Copy console output.", "copy"},
		{"clear", "Clear console output.", "clear"},
		{"lastfps", "Print rendered frames per second.", "lastfps"},
		{"reload_textures", "Reload mod textures: save, decode every texture again from the mod files and load the game back. Single-player only.", "reload_textures"},
		{"cursor [on [0.05..10]|off]", "Show map coordinates and a teleport command for ground under the cursor; otherwise show screen pixels. Use on to log continuously, even with the console closed; off stops. Default interval: 0.1 s (0.05-10 s).", "cursor on 0.5"},
		{"console t|b|c|l|r|f", "Place the console at the top, bottom, centre, left, right or fullscreen.", "console f"},
		{"history N", "Set the number of retained output lines.", "history 500"},
		{"quit", "Exit the game.", "quit"},
		{"exit", "Exit the game.", "exit"},
	};
	return r;
}

inline std::string lower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	return s;
}

inline std::string commandOf(const Row& r) {
	const std::string s = r.syntax;
	return s.substr(0, s.find(' '));
}

inline const std::map<std::string, std::string>& reads();
inline const std::map<std::string, std::string>& writes();

// A text through the game's translation table, and a lower case that knows its letters.
using Translate = std::function<std::string(const std::string&)>;
using Lower = std::function<std::string(const std::string&)>;

struct HelpRow {
	std::string name, syntax, description, example;
};
// ConsoleCatalog.help_rows: the commands and the script calls, those whose name or
// text hold the filter ("@" and "#" before it ignored). Texts in the player's language.
inline std::vector<HelpRow> helpRows(const std::string& filter = "", const Translate& t = nullptr, const Lower& low = nullptr) {
	const auto tr = [&](const std::string& s) { return t ? t(s) : s; };
	const auto small = [&](const std::string& s) { return low ? low(s) : lower(s); };
	std::vector<HelpRow> all;
	for (const Row& r : rows()) all.push_back({commandOf(r), r.syntax, tr(r.help), r.example});
	const auto calls = [&](const std::map<std::string, std::string>& table, const char* prefix, const char* help) {
		for (const auto& [name, sig] : table) {
			std::string example = prefix + name + "(";
			for (size_t i = 0; i < sig.size(); ++i) {
				if (i) example += ", ";
				example += tr(sig[i] == 'u' ? "unit" : sig[i] == 's' ? "text" : "number");
			}
			example += ")";
			all.push_back({name, example, tr(help), example});
		}
	};
	calls(writes(), "@", "Run a supported original script command.");
	calls(reads(), "#", "Read an original script expression.");
	if (filter.empty()) return all;
	std::string needle = small(filter);
	if (!needle.empty() && needle[0] == '@') needle.erase(0, 1);
	if (!needle.empty() && needle[0] == '#') needle.erase(0, 1);
	std::vector<HelpRow> out;
	for (HelpRow& r : all) {
		if (small(r.name + " " + r.description).find(needle) != std::string::npos) out.push_back(std::move(r));
	}
	return out;
}

// ConsoleCatalog.hint: the typed command's syntax and text, else the keys.
inline std::string hint(const std::string& line, const Translate& t = nullptr, const Lower& low = nullptr) {
	const size_t first = line.find_first_not_of(" \t");
	std::string token = first == std::string::npos ? std::string() : line.substr(first, line.find_first_of(" \t", first) - first);
	if (!token.empty() && (token[0] == '@' || token[0] == '#')) token = token.substr(1, token.find('(') == std::string::npos ? std::string::npos : token.find('(') - 1);
	for (const HelpRow& r : helpRows(token, t, low)) {
		if (lower(r.name) == lower(token)) return r.syntax + "  \xC2\xB7  " + r.description;
	}
	const std::string keys = "Tab: complete \xC2\xB7 Up/Down: suggestions or history \xC2\xB7 Enter: run \xC2\xB7 Ctrl+F: find output";
	return t ? t(keys) : keys;
}

// ConsoleTools.words: space separated, double quotes group, a backslash escapes in
// quotes. Unbalanced input yields nothing.
inline std::vector<std::string> words(const std::string& text) {
	std::vector<std::string> out;
	std::string token;
	bool quoted = false, escaped = false, started = false;
	for (char ch : text) {
		if (escaped) {
			token += ch;
			escaped = false;
			continue;
		}
		if (quoted && ch == '\\') {
			escaped = true;
			continue;
		}
		if (ch == '"') {
			quoted = !quoted;
			started = true;
			continue;
		}
		if ((ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') && !quoted) {
			if (started) {
				out.push_back(token);
				token.clear();
				started = false;
			}
		} else {
			token += ch;
			started = true;
		}
	}
	if (quoted || escaped) return {};
	if (started) out.push_back(token);
	return out;
}

// ConsoleCommands.READS / WRITES: each call's arguments, n number, s text, u unit.
inline const std::map<std::string, std::string>& reads() {
	static const std::map<std::string, std::string> s = {{"Add", "nn"}, {"Sub", "nn"}, {"Mul", "nn"}, {"Div", "nn"}, {"Not", "n"}, {"IsEqual", "nn"}, {"IsLess", "nn"}, {"IsGreater", "nn"},
		{"IsEqualString", "ss"}, {"GSGetVar", "ns"}, {"GetObjectByName", "s"}, {"GetObjectByID", "s"}, {"GetObject", "n"}, {"GetX", "u"}, {"GetY", "u"}, {"GetZ", "u"}, {"HP", "u"}, {"MaxHP", "u"},
		{"IsAlive", "u"}, {"IsDead", "u"}, {"GetObjectID", "u"}, {"GetWorldTime", ""}, {"GetMoney", "n"}, {"GetUnitOfPlayer", "nn"}, {"GetLeader", "n"}, {"GetMercsNumber", "n"},
		{"GetFutureX", "u"}, {"GetFutureY", "u"}, {"DistanceUnitUnit", "uu"}, {"DistanceUnitPoint", "unn"}, {"IsUnitBlocked", "u"}, {"WasLooted", "u"}, {"GetLeverState", "u"},
		{"IsInArea", "nnn"}, {"HaveItem", "ns"}, {"GetDiplomacy", "nn"}};
	return s;
}
inline const std::map<std::string, std::string>& writes() {
	static const std::map<std::string, std::string> s = {{"GSSetVar", "nsn"}, {"GSSetVarMax", "nsn"}, {"GSDelVar", "ns"}, {"GiveMoney", "nn"}, {"GiveItem", "ns"}, {"GiveQuestItem", "ns"},
		{"SetCP", "unnn"}, {"SetCPFast", "unnn"}, {"BlockUnit", "un"}, {"Run", "u"}, {"Walk", "u"}, {"Idle", "u"}, {"PlayAnimation", "us"}, {"GodMode", "nn"}, {"Crawl", "u"}, {"Lie", "u"},
		{"Stand", "u"}, {"EnableLever", "un"}, {"SwitchLeverState", "un"}, {"SwitchLeverStateEx", "unn"}, {"ActivateTrap", "un"}, {"FixWorldTime", "n"}, {"RunWorldTime", "n"}};
	return s;
}
inline const std::string* signature(const std::string& name) {
	const auto r = reads().find(name);
	if (r != reads().end()) return &r->second;
	const auto w = writes().find(name);
	return w != writes().end() ? &w->second : nullptr;
}

// ConsoleCommands._valid: an expression holds balanced parentheses (16 deep at most),
// balanced quotes and only allowed calls with their number of arguments, and nothing
// after its one value; writes only at the root of "@".
inline bool validScript(const std::string& line, bool write) {
	if (line.size() > 65536 || line.empty()) return false;
	struct Open {
		size_t want = 0, given = 0;
		bool value = false;  // the current argument has its value
		bool any = false;    // a call without a console signature: any number of arguments (CL-210)
	};
	std::vector<Open> open;
	bool quoted = false, rootCall = true, rootDone = false;
	std::string name;
	// One value (a number, a text, a finished call) at the current place.
	const auto value = [&]() {
		if (open.empty()) {
			if (rootDone) return false;
			rootDone = true;
			return true;
		}
		if (open.back().value) return false;
		open.back().value = true;
		return true;
	};
	bool number = false;
	for (size_t i = 0; i < line.size(); ++i) {
		const char c = line[i];
		if (quoted) {
			if (c == '"') quoted = false;
			continue;
		}
		const bool digit = std::isdigit((unsigned char)c) || c == '.' || c == '-';
		if (number && !digit) number = false;
		if (c == '"') {
			if (!value()) return false;
			quoted = true;
			continue;
		}
		if (std::isalpha((unsigned char)c) || c == '_' || (!name.empty() && std::isdigit((unsigned char)c))) {
			name += c;
			continue;
		}
		if (c == '(') {
			if (name.empty()) return false;
			const bool isRead = reads().count(name) > 0, isWrite = writes().count(name) > 0;
			// The listed writes keep their place; any other builtin goes to the script machine, as in the
			// original, whose compiler checks it (CL-210).
			if (isWrite && !isRead && !(write && rootCall && open.empty())) return false;
			rootCall = false;
			if (open.size() >= 16) return false;
			Open call;
			call.any = !isRead && !isWrite;
			call.want = call.any ? 0 : signature(name)->size();
			open.push_back(call);
			name.clear();
			continue;
		}
		if (!name.empty()) return false;  // a bare name is no number, string or call
		if (c == ')') {
			if (open.empty()) return false;
			const Open call = open.back();
			if (!call.any && call.given + (call.value ? 1 : 0) != call.want) return false;
			if (call.any && call.given > 0 && !call.value) return false;  // no empty argument after a comma
			open.pop_back();
			if (!value()) return false;
		} else if (c == ',') {
			if (open.empty() || !open.back().value) return false;
			open.back().value = false;
			++open.back().given;
		} else if (digit) {
			if (!number) {
				if (!value()) return false;
				number = true;
			}
		} else if (c != ' ' && c != '\t') {
			return false;
		}
	}
	return open.empty() && !quoted && name.empty() && rootDone;
}

// _path's rule for console files: a plain name, no folders.
inline bool validFileName(const std::string& name) {
	return !name.empty() && name.size() <= 128 && name.find_first_of("/\\:") == std::string::npos && name.find("..") == std::string::npos;
}

// What the live game knows for ConsoleCatalog.candidates: the campaign variables
// with their shown values, the units, the destinations and the console's text files.
struct Choice {
	std::string name, help;
};
struct LiveData {
	std::vector<Choice> variables;  // help: the value as text
	std::vector<Choice> unitIds, unitNames;  // help: the shown name
	std::vector<Choice> zones;  // help: the title
	std::vector<std::string> files;
};
struct Candidate {
	std::string text, insert, help;
	int priority = 1;
	size_t start = 0, end = 0, offset = 0;  // bytes of the typed text, the caret after inserting
	bool hasOffset = false;
};

inline bool wordChar(char c) { return c == '_' || std::isdigit((unsigned char)c) || std::isalpha((unsigned char)c); }
// ConsoleCatalog._quote_start: the open quote before the caret, -1 none.
inline int quoteStart(const std::string& text, size_t caret) {
	int start = -1;
	bool escaped = false;
	for (size_t i = 0; i < caret; ++i) {
		if (escaped) {
			escaped = false;
			continue;
		}
		if (start >= 0 && text[i] == '\\') {
			escaped = true;
			continue;
		}
		if (text[i] == '"') start = start < 0 ? int(i) : -1;
	}
	return start;
}
// String.naturalnocasecmp_to's order for these names: digits by value, letters without case.
inline bool naturalLess(const std::string& a, const std::string& b) {
	size_t i = 0, j = 0;
	while (i < a.size() && j < b.size()) {
		if (std::isdigit((unsigned char)a[i]) && std::isdigit((unsigned char)b[j])) {
			size_t x = i, y = j;
			while (x < a.size() && std::isdigit((unsigned char)a[x])) ++x;
			while (y < b.size() && std::isdigit((unsigned char)b[y])) ++y;
			const std::string l = a.substr(i, x - i), r = b.substr(j, y - j);
			const size_t lz = std::min(l.find_first_not_of('0'), l.size()), rz = std::min(r.find_first_not_of('0'), r.size());
			if (l.size() - lz != r.size() - rz) return l.size() - lz < r.size() - rz;
			const int c = l.compare(lz, std::string::npos, r, rz, std::string::npos);
			if (c) return c < 0;
			i = x;
			j = y;
			continue;
		}
		const int l = std::tolower((unsigned char)a[i]), r = std::tolower((unsigned char)b[j]);
		if (l != r) return l < r;
		++i;
		++j;
	}
	return a.size() - i < b.size() - j;
}
// JSON.stringify for a suggestion with a space in it.
inline std::string quotedWord(const std::string& s) {
	std::string out = "\"";
	for (char c : s) {
		if (c == '"' || c == '\\') out += '\\';
		out += c;
	}
	return out + "\"";
}

// ConsoleCatalog.candidates: what fits at the caret, never more than 16. Choosing one
// only edits the line; it never runs anything.
inline std::vector<Candidate> candidates(const std::string& text, size_t caret, const LiveData& live = {}, const Translate& t = nullptr, const Lower& low = nullptr) {
	caret = std::min(caret, text.size());
	const auto tr = [&](const std::string& s) { return t ? t(s) : s; };
	const bool script = !text.empty() && (text[0] == '@' || text[0] == '#' || text[0] == '$');
	const int quote = quoteStart(text, caret);
	size_t start = caret, end = caret;
	const auto blank = [](char c) { return c == ' ' || c == '\t'; };
	if (quote >= 0) {
		start = size_t(quote) + 1;
		while (end < text.size() && text[end] != '"') ++end;
	} else {
		while (start > 0 && (script ? wordChar(text[start - 1]) : !blank(text[start - 1]))) --start;
		while (end < text.size() && (script ? wordChar(text[end]) : !blank(text[end]))) ++end;
	}
	const std::string needle = lower(text.substr(start, caret - start));
	std::vector<Candidate> rows;
	const auto choices = [&](std::initializer_list<const char*> values) {
		for (const char* v : values) {
			Candidate c;
			c.text = c.insert = v;
			c.priority = 0;
			rows.push_back(c);
		}
	};
	const auto variables = [&]() {
		for (const Choice& v : live.variables) {
			Candidate c;
			c.text = c.insert = v.name;
			std::string help = tr("Current value: %s");
			const size_t at = help.find("%s");
			if (at != std::string::npos) help.replace(at, 2, v.help);
			c.help = help;
			rows.push_back(c);
		}
	};
	const auto units = [&](const std::vector<Choice>& list) {
		for (const Choice& u : list) {
			Candidate c;
			c.text = c.insert = u.name;
			c.help = u.help;
			rows.push_back(c);
		}
	};
	if (script && quote < 0) {
		if (start == caret && caret > 1 && (text[caret - 1] == ')' || text[caret - 1] == ']' || text[caret - 1] == '}')) return {};
		const size_t after = text.find_first_not_of(" \t", end);
		const bool open = after != std::string::npos && text[after] == '(';
		for (const HelpRow& row : helpRows("", t, low)) {
			const bool isWrite = writes().count(row.name) > 0;
			if (!reads().count(row.name) && !isWrite) continue;
			// Write calls are valid only at the root of an @ expression.
			if (isWrite && (text[0] != '@' || start != 1)) continue;
			Candidate c;
			c.text = row.name;
			c.insert = row.name + (open ? "" : "()");
			c.offset = row.name.size() + (open ? 0 : 1);
			c.hasOffset = true;
			c.help = row.syntax + "  \xC2\xB7  " + row.description;
			rows.push_back(c);
		}
	} else if (script) {
		const std::string before = text.substr(0, size_t(quote));
		const size_t open = before.rfind('(');
		std::string caller;
		if (open != std::string::npos) {
			size_t from = open;
			while (from > 0 && wordChar(before[from - 1])) --from;
			caller = before.substr(from, open - from);
		}
		if (caller == "GSGetVar" || caller == "GSSetVar" || caller == "GSSetVarMax" || caller == "GSDelVar") variables();
		else if (caller == "GetObjectByName") units(live.unitNames);
	} else {
		const std::vector<std::string> tokens = words(text.substr(0, quote >= 0 ? size_t(quote) : start));
		const int index = int(tokens.size()) - 1;
		const std::string cmd = tokens.empty() ? std::string() : lower(tokens[0]);
		if (tokens.empty() || cmd == "help") {
			for (const HelpRow& row : helpRows("", t, low)) {
				if (tokens.empty() && (reads().count(row.name) || writes().count(row.name))) continue;
				Candidate c;
				c.text = row.name;
				c.insert = row.name + (tokens.empty() && row.syntax.find(' ') != std::string::npos ? " " : "");
				c.help = row.syntax + "  \xC2\xB7  " + row.description;
				rows.push_back(c);
			}
		} else if (cmd == "god") {
			choices({"on", "off"});
		} else if (cmd == "cursor" && index == 0) {
			choices({"on", "off"});
		} else if (cmd == "console") {
			choices({"t", "b", "c", "l", "r", "f"});
		} else if (cmd == "time" && index == 1) {
			choices({"run", "freeze"});
		} else if ((cmd == "give" || cmd == "getvar" || cmd == "setvar" || cmd == "listvar" || cmd == "loadvar") && index == 0) {
			choices({"0"});
		} else if (cmd == "give" && index == 1) {
			choices({"money", "exp"});
		} else if ((cmd == "getvar" || cmd == "setvar") && index == 1) {
			variables();
		} else if (cmd == "travel" && index == 0) {
			units(live.zones);
		} else if (((cmd == "heal" || cmd == "inspect") && index == 0) || (cmd == "teleport" && index == 2)) {
			choices({"hero", "selected"});
			if (cmd != "teleport") choices({"party"});
			units(live.unitIds);
		} else if (cmd == "exec" || cmd == "loadvar") {
			for (const std::string& f : live.files) {
				if (f.size() >= 4 && f.compare(f.size() - 4, 4, ".txt") == 0) choices({f.c_str()});
			}
		}
	}
	std::stable_sort(rows.begin(), rows.end(), [](const Candidate& a, const Candidate& b) {
		if (a.priority != b.priority) return a.priority < b.priority;
		return naturalLess(a.text, b.text);
	});
	const std::string lead = text.substr(0, start);
	const bool firstWord = lead.find_first_not_of(" \t") == std::string::npos;
	std::vector<Candidate> out;
	for (Candidate& c : rows) {
		if (lower(c.text).rfind(needle, 0) != 0) continue;
		c.start = start;
		c.end = end;
		if (quote < 0 && !script && c.insert.find(' ') != std::string::npos && !firstWord) c.insert = quotedWord(c.insert);
		if (!c.hasOffset) c.offset = c.insert.size();
		out.push_back(std::move(c));
		if (out.size() >= 16) break;
	}
	return out;
}

// game_console.gd cursor (AUD-637773f): the ground point in map metres, truncated to the printed thousandths, only
// inside the map that teleport takes (0 <= x < width, 0 <= y < height): a point at the far edge is none.
inline bool cursorMapPoint(double x, double y, double width, double height, double& outX, double& outY) {
	if (!(x >= 0.0) || !(y >= 0.0)) return false;
	const double tx = std::floor(x * 1000.0) / 1000.0, ty = std::floor(y * 1000.0) / 1000.0;
	if (!(tx < width) || !(ty < height)) return false;
	outX = tx;
	outY = ty;
	return true;
}

}  // namespace ei::console
