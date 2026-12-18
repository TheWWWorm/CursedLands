#pragma once
// game/src/native/mod_lua (ModLuaKernel) and game/mod_formula.gd (ModFormula)
// without godot-cpp: explicit, stateless formulas in a bounded Lua 5.1.5.
// Each invocation owns a fresh Lua state: source text only (no bytecode),
// only the base, math, string and table libraries (no I/O, os, load, dump,
// coroutines, collectgarbage, print or random), declared modules through
// require, 32 MiB of memory, 2,000,000 instructions and 200 ms per call,
// bounded plain data in and out. There is no bridge back into the game.
//
// Lua itself is compiled as C++ by EIFormats_lua.cpp (the vendored sources
// in ThirdParty/lua-5.1.5 (Godot's mod_lua vendor), their execution meter kept).
#include "EIFormats_modjson.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#ifndef EI_MODLUA_API
#ifdef EILUA_API
// In an Unreal module EILUA_API is DLLEXPORT / DLLIMPORT (or empty): the engine's
// platform header defines those even where this header comes first.
#include "HAL/Platform.h"
#define EI_MODLUA_API EILUA_API
#else
#define EI_MODLUA_API
#endif
#endif

namespace ei::modlua {

using Value = ei::modjson::Value;

struct Result {
	bool ok = false;
	std::string error;
	Value value;  // the call's first result (Null when it returned none)
};

class Kernel {  // module-internal; EIMods uses transform and activate
public:
	Kernel();
	~Kernel();
	Kernel(const Kernel&) = delete;
	Kernel& operator=(const Kernel&) = delete;
	// configure: the named module sources and the entry module, run once.
	Result configure(const std::map<std::string, std::string>& sources, const std::string& entry);
	// invoke: a global function with plain arguments (at most 32).
	Result invoke(const std::string& name, const std::vector<Value>& arguments, bool arrays = false);
	bool hasFunction(const std::string& name);
	size_t memoryUsed() const;
	struct Impl;  // opaque; public for lstrlib.c's budget hook

private:
	std::unique_ptr<Impl> impl_;
};

// ModSchema.FORMULA_HOOKS: the hooks and their result ranges.
struct Hook {
	const char* name;
	double min, max;
	bool structured = false;
	bool integral = false;
};
inline const std::vector<Hook>& hooks() {
	static const std::vector<Hook> h{{"experience_reward", 0.0, 1000000000.0}, {"revival_seconds", 1.0, 30.0}, {"revival_health", 1.0, 1000000.0},
		{"max_skill_level", 1, 150, false, true}, {"coop_starting_experience", 0, 1000000000},
		{"coop_starting_skill_weights", 0, 0, true}, {"coop_starting_gear", 0, 0, true},
		{"coop_starting_perks", 0, 0, true}, {"coop_starting_quick_items", 0, 0, true}, {"coop_classes", 0, 0, true},
		{"unit_actions", 1, 1000}, {"armor_minimum_fraction", 0, 1}, {"friendly_fire_allowed", 0, 1, false, true},
		{"friendly_fire_damage_multiplier", 0, 100}, {"coop_health_multiplier", 0.01, 100}, {"coop_damage_multiplier", 0, 100},
		{"experience_share", 0, 1000000000}, {"companion_experience", 0, 1000000000}, {"lmp_quests_per_location", 1, 1000000, false, true}, {"lmp_base_config", 0, 0, true},
		{"game_speed_multiplier", 0.1, 5.0}, {"lmp_character_attributes", 0, 0, true}};
	return h;
}
inline const Hook* hook(const std::string& name) {
	for (const Hook& h : hooks())
		if (name == h.name) return &h;
	return nullptr;
}

// String.utf8 round trip (ModFormula.mount): well-formed UTF-8, no overlong
// forms or surrogates.
inline bool validUtf8(const std::string& s) {
	for (size_t i = 0; i < s.size();) {
		const unsigned char c = (unsigned char)s[i++];
		if (c < 0x80) continue;
		int n = 0;
		unsigned cp = 0;
		if (c >= 0xc2 && c <= 0xdf) { n = 1; cp = c & 31; }
		else if (c >= 0xe0 && c <= 0xef) { n = 2; cp = c & 15; }
		else if (c >= 0xf0 && c <= 0xf4) { n = 3; cp = c & 7; }
		else return false;
		if (i + size_t(n) > s.size()) return false;
		for (int j = 0; j < n; ++j) {
			const unsigned char d = (unsigned char)s[i++];
			if ((d & 0xc0) != 0x80) return false;
			cp = (cp << 6) | (d & 63);
		}
		if ((n == 2 && cp < 0x800) || (n == 3 && (cp < 0x10000 || cp > 0x10ffff)) || (cp >= 0xd800 && cp <= 0xdfff)) return false;
	}
	return true;
}

// One mounted formula package (ModFormula._bundles).
struct Bundle {
	std::string id;
	std::string entry;
	std::vector<std::string> hooks;
	std::map<std::string, std::string> sources;  // module -> UTF-8 source
	std::map<std::string, double> options;       // option id -> value
};

// ModFormula.transform: every bundle declaring the hook in order, each in a
// fresh kernel: f(value, context, options) must return a finite number in the
// hook's range. The context carries `campaign` and `mode` as the original.
// On failure `error` names the package, the hook and the reason and no value
// is returned; the caller stops the formula run.
struct Transform {
	bool ok = true;
	double value = 0;
	std::string error;
	int invocations = 0;
};
// A loaded save's own option values, package id -> option id -> value: they win over the bundle's mounted options for
// the bundles that run. The mounted bundles are read in place; nothing of a package that does not declare the hook is
// copied (AUD-e382fbb).
using OptionOverrides = std::map<std::string, std::map<std::string, double>>;
// Validate each package before passing its result on. Empty Lua tables are
// ambiguous; the schema may normalize them to arrays at known list fields.
using Validate = std::function<bool(Value&)>;
struct DataTransform {
	bool ok = true;
	Value value;
	std::string error;
	int invocations = 0;
};
EI_MODLUA_API DataTransform transformData(const std::vector<Bundle>& bundles, const std::string& hookName,
	const Value& value, Value context, const std::string& campaign, const std::string& mode,
	const Validate& validate, const OptionOverrides* overrides = nullptr);
EI_MODLUA_API Transform transform(const std::vector<Bundle>& bundles, const std::string& hookName, double value, Value context,
	const std::string& campaign, const std::string& mode, const OptionOverrides* overrides = nullptr);
// ModFormula._kernel: the bundle configures and declares every hook it names.
EI_MODLUA_API Result activate(const Bundle& bundle);  // not "check": an Unreal macro

}  // namespace ei::modlua
