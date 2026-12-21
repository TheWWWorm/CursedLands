#include "EIFormats_missionlua.h"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <string_view>
#include <cmath>
#include <cstdio>
#include <cerrno>
#include <cstdlib>
#if defined(__APPLE__)
#include <xlocale.h>
#endif
#include <cstring>
#include <string>
#include <limits>
#include <stdexcept>
#include <set>
#define LUA_USE_C89
namespace ei::missionlua {
#include "../ThirdParty/lua-5.3.6/lua.h"
#include "../ThirdParty/lua-5.3.6/lauxlib.h"
#include "../ThirdParty/lua-5.3.6/lualib.h"

// Only the embedded VM uses this string library. Reuse its active hook on long C loops.
void missionPatternStep(lua_State *L) {
	auto hook = lua_gethook(L);
	if (!hook) return;
	static thread_local unsigned work = 0;
	if (++work % 512 == 0) hook(L, nullptr);
}

namespace {
// EI-Rebuild c3ea939bd lib/str.cpp ToFloat accepts a numeric prefix, with
// one optional sign and either decimal or 0x hexadecimal digits. Parse to
// float directly so both the precision and decimal point are deterministic.
int stringToFloat(lua_State* state) {
	luaL_checktype(state, 1, LUA_TSTRING);
	std::string_view input(lua_tostring(state, 1));
	const auto start = input.find_first_not_of(" \t\n\r\v\f");
	if (start == input.npos) { lua_pushnumber(state, 0); return 1; }
	input.remove_prefix(start);
	const bool negative = input.front() == '-';
	if (negative || input.front() == '+') input.remove_prefix(1);
	const bool hex = input.size() > 2 && input[0] == '0' && (input[1] == 'x' || input[1] == 'X')
		&& std::string_view("0123456789abcdefABCDEF.").find(input[2]) != input.npos;
	if (hex) input.remove_prefix(2);
	float value = 0;
	if (!input.empty() && input.front() != '-' && input.front() != '+') {
#if defined(__ANDROID__) || defined(__APPLE__)
		// Android's libc++ has no floating-point from_chars, and Apple's has it only from macOS 26, above the game's
		// deployment target. strtof reads the same digits straight to float (bionic's only locale is C; on Apple
		// strtof_l with a null locale reads in C) and reports the same three outcomes.
		struct { std::errc ec = std::errc(); } parsed;
		const std::string digits = (hex ? "0x" : "") + std::string(input);
		const char* begin = digits.c_str() + (hex ? 2 : 0);
		char* stop = nullptr;
		errno = 0;
#if defined(__APPLE__)
		const float read = strtof_l(digits.c_str(), &stop, nullptr);
#else
		const float read = std::strtof(digits.c_str(), &stop);
#endif
		if (!stop || stop <= begin)
			parsed.ec = std::errc::invalid_argument;
		else if (errno == ERANGE && (read == 0.0f || std::isinf(read))) parsed.ec = std::errc::result_out_of_range;
		else value = read;
#else
		const auto parsed = std::from_chars(input.data(), input.data() + input.size(), value,
			hex ? std::chars_format::hex : std::chars_format::general);
#endif
		if (parsed.ec == std::errc::result_out_of_range) {
			const auto exponent = input.find_first_of(hex ? "pP" : "eE");
			const bool tiny = exponent != input.npos && exponent + 1 < input.size() && input[exponent + 1] == '-';
			value = tiny ? 0.f : std::numeric_limits<float>::infinity();
		}
		if (negative && parsed.ec != std::errc::invalid_argument) value = -value;
	}
	lua_pushnumber(state, value);
	return 1;
}

const char *setup =
#include "mission_environment.inl"
	;
const char *scheduler =
#include "mission_scheduler.inl"
	;
const char *spellDriver =
#include "mission_spells.inl"
	;
const char *Spells = "EI.Spells";
constexpr size_t MemoryLimit = 32 * 1024 * 1024;
constexpr size_t RecordLimit = 16 * 1024 * 1024;
using Clock = std::chrono::steady_clock;
const char *Obj = "EI.Object";
const char *Group = "EI.Group";
const char *Env = "EI.Environment";
const char *Driver = "EI.Driver";

std::string checked(lua_State *L, int index) {
	size_t n = 0;
	const char *text = luaL_checklstring(L, index, &n);
	if (n > 1048576)
		luaL_error(L, "String too long");
	return std::string(text, n);
}
void pushText(lua_State *L, const std::string &value) { lua_pushlstring(L, value.data(), value.size()); }
void object(lua_State *L, int64_t id) {
	if (!id) {
		lua_pushnil(L);
		return;
	}
	*static_cast<int64_t *>(lua_newuserdata(L, sizeof(int64_t))) = id;
	luaL_setmetatable(L, Obj);
}
int64_t objectId(lua_State *L, int n) {
	if (lua_isnil(L, n))
		return 0;
	return *static_cast<int64_t *>(luaL_checkudata(L, n, Obj));
}
// EIM1 saves replay insertion order. The registry is shared by every coroutine.
bool legacyGroups(lua_State *L) {
	lua_getfield(L, LUA_REGISTRYINDEX, "EI.LegacyGroups");
	bool legacy = lua_toboolean(L, -1) != 0;
	lua_pop(L, 1);
	return legacy;
}
void normalizeGroup(Value &value) {
	if (value.kind != Value::Group) return;
	auto &ids = value.group;
	std::sort(ids.begin(), ids.end());
	ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
}
int group(lua_State *L) {
	lua_newuserdata(L, 1);
	luaL_setmetatable(L, Group);
	lua_newtable(L);
	lua_setuservalue(L, -2);
	return 1;
}
void members(lua_State *L, int n) {
	luaL_checkudata(L, n, Group);
	lua_getuservalue(L, n);
}
int sizeOf(lua_State *L) {
	members(L, 1);
	lua_pushinteger(L, lua_Integer(lua_rawlen(L, -1)));
	return 1;
}
int member(lua_State *L) {
	members(L, 1);
	int integer = 0;
	auto index = lua_tointegerx(L, 2, &integer);
	if (!integer || index < 1 || size_t(index) > lua_rawlen(L, -1)) lua_pushnil(L);
	else {
		lua_rawgeti(L, -1, index);
		if (!legacyGroups(L)) object(L, objectId(L, -1));
	}
	return 1;
}
void push(lua_State *L, const Value &value) {
	switch (value.kind) {
	case Value::Num:
		lua_pushnumber(L, value.num);
		break;
	case Value::Str:
		pushText(L, value.str);
		break;
	case Value::Obj:
		object(L, value.obj);
		break;
	case Value::Group: {
		group(L);
		lua_getuservalue(L, -1);
		int i = 0;
		for (auto id : value.group)
			if (id) {
				object(L, id);
				lua_rawseti(L, -2, ++i);
			}
		lua_pop(L, 1);
		break;
	}
	default:
		lua_pushnil(L);
	}
}
Value read(lua_State *L, int n) {
	switch (lua_type(L, n)) {
	case LUA_TNIL:
		return {};
	case LUA_TBOOLEAN:
		return Value::number(float(lua_toboolean(L, n)));
	case LUA_TNUMBER: {
		float v = float(lua_tonumber(L, n));
		if (!std::isfinite(v))
			luaL_error(L, "Expected a finite number");
		return Value::number(v);
	}
	case LUA_TSTRING:
		return Value::string(checked(L, n));
	case LUA_TUSERDATA:
		if (luaL_testudata(L, n, Obj))
			return Value::object(objectId(L, n));
		if (luaL_testudata(L, n, Group)) {
			members(L, n);
			const size_t count = lua_rawlen(L, -1);
			if (count > 65536)
				luaL_error(L, "Group too large");
			std::vector<int64_t> ids;
			for (size_t i = 1; i <= count; ++i) {
				lua_rawgeti(L, -1, i);
				ids.push_back(objectId(L, -1));
				lua_pop(L, 1);
			}
			lua_pop(L, 1);
			return Value::groupOf(std::move(ids));
		}
	}
	luaL_error(L, "Expected a mission value");
	return {};
}
int changeGroup(lua_State *L) {
	int op = int(lua_tointeger(L, lua_upvalueindex(1)));
	int64_t id = objectId(L, 2);
	members(L, 1);
	int count = int(lua_rawlen(L, -1));
	int at = count + 1;
	int first = 1;
	if (!legacyGroups(L)) {
		while (first < at) {
			int mid = first + (at - first) / 2;
			lua_rawgeti(L, -1, mid);
			if (objectId(L, -1) < id) first = mid + 1;
			else at = mid;
			lua_pop(L, 1);
		}
	}
	for (int i = first; i <= count && i <= at; ++i) {
		lua_rawgeti(L, -1, i);
		bool match = objectId(L, -1) == id;
		lua_pop(L, 1);
		if (!match)
			continue;
		if (op == 0) {
			lua_pushnumber(L, 1);
			return 1;
		}
		if (op < 0) {
			for (int j = i; j < count; ++j) {
				lua_rawgeti(L, -1, j + 1);
				lua_rawseti(L, -2, j);
			}
			lua_pushnil(L);
			lua_rawseti(L, -2, count);
		}
		return 0;
	}
	if (op == 0) {
		lua_pushnumber(L, 0);
		return 1;
	}
	if (op > 0 && id) {
		if (count >= 65536)
			return luaL_error(L, "Group too large");
		for (int i = count; i >= at; --i) {
			lua_rawgeti(L, -1, i);
			lua_rawseti(L, -2, i + 1);
		}
		lua_pushvalue(L, 2);
		lua_rawseti(L, -2, at);
	}
	return 0;
}
int copy(lua_State *L) {
	if (luaL_testudata(L, 1, Group))
		push(L, read(L, 1));
	else
		lua_pushvalue(L, 1);
	return 1;
}
} // namespace
struct Runtime::State {
	lua_State *L = nullptr;
	Dispatch dispatch;
	Diagnostic report;
	size_t bytes = 0;
	int fuel = 0;
	bool stopped = false, busy = false;
	bool loadingSpell = false, buildingStats = false;
	std::set<std::string> loadedSpells;
	Clock::time_point deadline;
	State(Dispatch call, Diagnostic log) : dispatch(std::move(call)), report(std::move(log)) {
		L = lua_newstate(allocate, this);
		if (!L) {
			stopped = true;
			return;
		}
		*static_cast<State **>(lua_getextraspace(L)) = this;
		lua_pushcfunction(L, open);
		protect(0);
	}
	~State() {
		if (L)
			lua_close(L);
	}
	static State &self(lua_State *s) { return **static_cast<State **>(lua_getextraspace(s)); }
	static void *allocate(void *data, void *old, size_t was, size_t now) {
		auto &m = *static_cast<State *>(data);
		if (!old)
			was = 0;
		if (!now) {
			m.bytes -= was;
			std::free(old);
			return nullptr;
		}
		size_t limit = MemoryLimit - (m.busy ? 1048576 : 0);
		if (now > was && (m.bytes >= limit || now - was > limit - m.bytes))
			return nullptr;
		void *result = std::realloc(old, now);
		if (result)
			m.bytes = m.bytes - was + now;
		return result;
	}
	static void budget(lua_State *s, lua_Debug *) {
		auto &m = self(s);
		if (--m.fuel < 0 || Clock::now() > m.deadline) {
			m.stopped = true;
			luaL_error(s, "Mission execution budget exceeded");
		}
	}
	bool protect(int nargs) {
		deadline = Clock::now() + std::chrono::milliseconds(200);
		fuel = 2000;
		busy = true;
		lua_sethook(L, budget, LUA_MASKCOUNT, 1000);
		int result = lua_pcall(L, nargs, 0, 0);
		lua_sethook(L, nullptr, 0, 0);
		busy = false;
		if (result != LUA_OK) {
			const char *text = lua_tostring(L, -1);
			report(text ? text : "Mission execution failed");
			lua_pop(L, 1);
		}
		if (result == LUA_ERRMEM)
			stopped = true;
		return result == LUA_OK && !stopped;
	}
	// Only public keyword calls use the upstream signature grammar. The scheduler
	// replaces waits and loops, and private host operations have their own payloads.
	static bool validate(lua_State *s, const char *key, const char *params, int count) {
		const bool returns = *params && std::strchr("FGOS", *params);
		if (returns) ++params;
		const bool console = !std::strcmp(key, "ConsoleString");
		// Cap the joined line before copying repeated arguments into the host and RPC.
		const bool chat = !std::strcmp(key, "Say");
		size_t remaining = chat ? 2048 : 1048576;
		bool optional = false;
		for (int i = 1; i <= count; ++i) {
			if (*params == '?') {
				optional = true;
				++params;
			}
			if (!*params) luaL_error(s, "%s: too many arguments", key);
			const char kind = *params == '+' ? params[-1] : *params++;
			switch (kind) {
			case 'f': luaL_checktype(s, i, LUA_TNUMBER); break;
			case 'o': objectId(s, i); break;
			case 'g': luaL_checkudata(s, i, Group); break;
			case 's':
				luaL_checktype(s, i, LUA_TSTRING);
				if (console || chat) {
					const size_t length = lua_rawlen(s, i);
					if (length > remaining) luaL_error(s, chat ? "Say line too long" : "Console line too long");
					remaining -= length;
				}
				break;
			default: luaL_error(s, "%s: invalid signature", key);
			}
		}
		if (!optional && *params && *params != '?' && *params != '+')
			luaL_error(s, "%s: too few arguments", key);
		return returns;
	}
	static int invoke(lua_State *s) {
		auto &state = self(s);
		if (state.stopped)
			return luaL_error(s, "Mission stopped");
		if (state.loadingSpell || (state.buildingStats && std::strcmp(lua_tostring(s, lua_upvalueindex(1)), "~spell.Stat")))
			return luaL_error(s, "World access disabled in this spell hook");
		const int n = lua_gettop(s);
		if (n > 64)
			return luaL_error(s, "Too many mission arguments");
		const char *key = lua_tostring(s, lua_upvalueindex(1));
		const char *signature = lua_tostring(s, lua_upvalueindex(2));
		const bool returns = !signature || validate(s, key, signature, n);
		std::string name(key);
		std::vector<Value> args;
		for (int i = 1; i <= n; ++i)
			args.push_back(read(s, i));
		auto result = state.call(name, args);
		if (!returns) return 0;
		// FindUnits uses a group only for transport. The spell consumes the search order.
		if (result.kind == Value::Group && name != "~spell.FindUnits" && !legacyGroups(s))
			normalizeGroup(result);
		push(s, result);
		return 1;
	}
	static void bind(lua_State *s, const char *key, const char *target, const char *signature = nullptr) {
		lua_pushstring(s, target);
		lua_pushstring(s, signature);
		lua_pushcclosure(s, invoke, 2);
		lua_setfield(s, -2, key);
	}
	// EI-Rebuild c3ea939bd ScriptSpellHost::Flight and Across, with float
	// intermediate results as in spell_effect_internal.h. No world observations.
	static int geometry(lua_State *s) {
		const bool flight=lua_toboolean(s,lua_upvalueindex(1))!=0;
		float x=float(luaL_checknumber(s,3))-float(luaL_checknumber(s,1));
		const float y=float(luaL_checknumber(s,4))-float(luaL_checknumber(s,2));
		const float value=float(luaL_checknumber(s,5));
		if (!flight && x==0 && y==0) x=1;
		const float distance=std::sqrt(y*y+x*x);
		if (!flight) {
			const float scale=value/distance;
			lua_pushnumber(s,-y*scale);
			lua_pushnumber(s,x*scale);
			lua_pushnumber(s,0);
			return 3;
		}
		const float speed=value>0 ? value : 5.f;
		const float ticks=std::nearbyint(distance/speed*15.f);
		lua_pushinteger(s,ticks<2147483648.f ? int(ticks) : std::numeric_limits<int>::min());
		lua_pushnumber(s,distance);
		lua_pushnumber(s,speed);
		// The reference normalizes a zero vector to NaNs. Avoid dividing
		// by zero while preserving those Lua results.
		const float scale=distance>0 ? speed*.06666667f/distance : std::numeric_limits<float>::quiet_NaN();
		lua_pushnumber(s,x*scale);
		lua_pushnumber(s,y*scale);
		lua_pushnumber(s,0.f*scale);
		return 6;
	}
	static int open(lua_State *s) {
		for (auto lib : std::initializer_list<std::pair<const char *, lua_CFunction>>{{"_G", luaopen_base},
																					  {"string", luaopen_string},
																					  {"math", luaopen_math},
																					  {"coroutine", luaopen_coroutine},
																					  {"table", luaopen_table},
																					  {"utf8", luaopen_utf8}}) {
			luaL_requiref(s, lib.first, lib.second, 1);
			lua_pop(s, 1);
		}
		luaL_newmetatable(s, Obj);
		lua_pushcfunction(s, [](lua_State *t) {
			lua_pushboolean(t, objectId(t, 1) == objectId(t, 2));
			return 1;
		});
		lua_setfield(s, -2, "__eq");
		lua_pop(s, 1);
		luaL_newmetatable(s, Group);
		lua_pushcfunction(s, sizeOf);
		lua_setfield(s, -2, "__len");
		lua_pushcfunction(s, member);
		lua_setfield(s, -2, "__index");
		lua_pop(s, 1);
		lua_newtable(s);
		const luaL_Reg helpers[] = {{"group", group},
									{"copy", copy},
									{"at", member},
									{"size", sizeOf},
									{"check",
									 [](lua_State *t) {
										 if (self(t).stopped)
											 return luaL_error(t, "Mission stopped");
										 return 0;
									 }},
									{"meter",
									 [](lua_State *t) {
										 lua_sethook(lua_tothread(t, 1), budget, LUA_MASKCOUNT, 1000);
										 return 0;
									 }},
									{"report",
									 [](lua_State *t) {
										 self(t).report(lua_type(t, 1) == LUA_TSTRING ? checked(t, 1)
																					  : "Mission rule failed");
										 return 0;
									 }},
									{"print",
									 [](lua_State *t) {
										 if (!self(t).replaying)
											 self(t).report(checked(t, 1));
										 return 0;
									 }},
									{"describe",
									 [](lua_State *t) {
										 if (luaL_testudata(t, 1, Obj))
											 pushText(t, "object " + std::to_string(objectId(t, 1)));
										 else if (!legacyGroups(t) && luaL_testudata(t, 1, Group)) {
											 members(t, 1);
											 lua_pushfstring(t, "group of %d", int(lua_rawlen(t, -1)));
										 } else
											 lua_pushliteral(t, "group");
										 return 1;
									 }},
									{nullptr, nullptr}};
		luaL_setfuncs(s, helpers, 0);
		bind(s, "busy", "~busy");
		bind(s, "heroes", "~heroes");
		if (luaL_loadstring(s, setup) != LUA_OK)
			return lua_error(s);
		lua_pushvalue(s, 1);
		lua_newtable(s);
#define MISSION_BIND(keyword, name, signature) bind(s, #name, #keyword, signature);
#include "mission_bindings.inl"
#undef MISSION_BIND
		lua_pushcfunction(s, stringToFloat);
		lua_setfield(s, -2, "StringToFloat");
		lua_pushcfunction(s, group);
		lua_setfield(s, -2, "NewGroup");
		lua_pushcfunction(s, [](lua_State *t) {
			if (!legacyGroups(t)) luaL_checkudata(t, 1, Group);
			return copy(t);
		});
		lua_setfield(s, -2, "CopyGroup");
		lua_pushcfunction(s, sizeOf);
		lua_setfield(s, -2, "GroupSize");
		for (int op = -1; op <= 1; ++op) {
			lua_pushinteger(s, op);
			lua_pushcclosure(s, changeGroup, 1);
			lua_setfield(s, -2, op < 0 ? "RemoveObject" : op > 0 ? "AddObject" : "GroupHas");
		}
		// Share the sandbox factory and its bindings, never the mutable mission globals.
		if (luaL_loadstring(s, spellDriver) != LUA_OK)
			return lua_error(s);
		lua_pushvalue(s, 2);
		lua_pushvalue(s, 1);
		lua_pushvalue(s, 4);
		lua_newtable(s);
		for (bool flight : {false,true}) {
			lua_pushboolean(s,flight);
			lua_pushcclosure(s,geometry,1);
			lua_setfield(s,-2,flight ? "Flight" : "Across");
		}
		for (auto name : {"Shout", "Move", "Block", "Unblock", "Noise", "Wake", "Vision", "Reveal", "Notice", "IsUnit", "IsDead", "IsHurt", "Coordinate", "Ground",
			"Missile", "Release", "SetInput", "Fire", "SetVelocity", "Damage", "Heal", "Apply", "Remove", "Has", "CanAffect", "FindUnits",
						  "Bolt", "Light", "Effect", "Sound", "SoundLoop", "End", "EffectDamage", "EffectRemove", "Stat", "CastRef", "CastSignal"})
			bind(s, name, (std::string("~spell.") + name).c_str());
		lua_call(s, 4, 1);
		lua_setfield(s, LUA_REGISTRYINDEX, Spells);
		lua_call(s, 2, 1);
		lua_pushvalue(s, -1);
		lua_setfield(s, LUA_REGISTRYINDEX, Env);
		if (luaL_loadstring(s, scheduler) != LUA_OK)
			return lua_error(s);
		lua_pushvalue(s, 2);
		lua_pushvalue(s, 1);
		lua_call(s, 2, 1);
		lua_setfield(s, LUA_REGISTRYINDEX, Driver);
		return 0;
	}
	// Persist text and host observations, never arbitrary Lua bytecode or process pointers.
	// Rebuild coroutine stacks by resuming the same operations without touching the world twice.
	std::string log = "EIM2";
	bool replaying = false, broken = false;
	size_t cursor = 4;
	void append(const void *ptr, size_t n) {
		if (log.size() + n > RecordLimit) {
			broken = true;
			return;
		}
		log.append(static_cast<const char *>(ptr), n);
	}
	template <class T> void write(T n) { append(&n, sizeof n); }
	void writeText(const std::string &str) {
		write(uint32_t(str.size()));
		append(str.data(), str.size());
	}
	template <class T> T take() {
		T n{};
		if (cursor > log.size() || log.size() - cursor < sizeof n) {
			broken = true;
			return n;
		}
		std::memcpy(&n, log.data() + cursor, sizeof n);
		cursor += sizeof n;
		return n;
	}
	std::string takeText() {
		unsigned n = take<uint32_t>();
		if (n > 1048576 || cursor > log.size() || n > log.size() - cursor) {
			broken = true;
			return {};
		}
		cursor += n;
		return log.substr(cursor - n, n);
	}
	void saveValue(const Value &v) {
		write(uint8_t(v.kind));
		switch (v.kind) {
		case Value::Num:
			write(v.num);
			break;
		case Value::Obj:
			write(v.obj);
			break;
		case Value::Str:
			writeText(v.str);
			break;
		case Value::Group:
			write(uint32_t(v.group.size()));
			for (auto id : v.group)
				write(id);
			break;
		default:
			break;
		}
	}
	Value loadValue() {
		switch (take<uint8_t>()) {
		case Value::Null:
			return {};
		case Value::Num:
			return Value::number(take<float>());
		case Value::Obj:
			return Value::object(take<int64_t>());
		case Value::Str:
			return Value::string(takeText());
		case Value::Group: {
			unsigned n = take<uint32_t>();
			if (n > 65536)
				break;
			std::vector<int64_t> ids;
			while (n-- && !broken)
				ids.push_back(take<int64_t>());
			return Value::groupOf(std::move(ids));
		}
		}
		broken = true;
		return {};
	}
	Value call(const std::string &name, const std::vector<Value> &args) {
		if (replaying) {
			if (take<char>() != 'C' || takeText() != name) {
				broken = true;
				return {};
			}
			return loadValue();
		}
		Value v;
		// Keep the existing observation in the transcript. Older saves recorded the
		// host fallback, and replay must consume that result without printing again.
		if (name == "DistancePointPoint") {
			// Rebirth declares only two arguments. EI-Rebuild zeros the second point.
			const float x = args[0].num, y = args[1].num;
			v = Value::number(std::sqrt(x*x + y*y));
		} else if (name == "IsInSquare") {
			const float x = args[0].num, y = args[1].num;
			v = Value::number(x >= args[2].num && y >= args[3].num && x <= args[4].num && y <= args[5].num);
		} else if (name == "GetObjectStringID") {
			v = Value::string(args[0].obj ? std::to_string(args[0].obj) : "");
		} else if (name == "ConsoleFloat") {
			char text[64];
			std::snprintf(text, sizeof text, "%.6g", double(args[0].num));
			report(text);
		} else if (name == "ConsoleString") {
			std::string text;
			for (const auto &arg : args) text += arg.str;
			report(text);
		} else {
			v = dispatch(name, args);
		}
		write('C');
		writeText(name);
		saveValue(v);
		return v;
	}
	struct Operation {
		char kind;
		std::string name, source;
		std::vector<Value> args;
		bool accepted = true;
	};
	static int perform(lua_State *s) {
		auto &op = *static_cast<Operation *>(lua_touserdata(s, 1));
		if (op.kind == 'S' || op.kind == 'H') {
			luaL_checkstack(s, int(op.args.size() + 6), "spell");
			lua_getfield(s, LUA_REGISTRYINDEX, Spells);
			if (op.kind == 'S') {
				lua_getfield(s, -1, "load");
				pushText(s, op.name);
				pushText(s, op.source);
				lua_call(s, 2, 0);
			} else {
				lua_getfield(s, -1, op.name.c_str());
				for (const auto &v : op.args)
					push(s, v);
				const bool signal = op.name == "signal";
				lua_call(s, int(op.args.size()), signal ? 1 : 0);
				if (signal) op.accepted = lua_toboolean(s, -1) != 0;
			}
			return 0;
		}
		if (op.kind == 'L') {
			if (luaL_loadbufferx(s, op.source.data(), op.source.size(), op.name.c_str(), "t") != LUA_OK)
				return lua_error(s);
			lua_getfield(s, LUA_REGISTRYINDEX, Env);
			lua_setupvalue(s, -2, 1);
			lua_call(s, 0, 0);
		}
		lua_getfield(s, LUA_REGISTRYINDEX, Driver);
		lua_getfield(s, -1, op.kind == 'L' ? "world" : op.kind == 'T' ? "tick" : op.kind == 'R' ? "reset" : "event");
		if (op.kind == 'E') {
			luaL_checkstack(s, int(op.args.size() + 6), "event");
			pushText(s, op.name);
			for (const auto &v : op.args)
				push(s, v);
			lua_call(s, int(op.args.size() + 1), 0);
		} else
			lua_call(s, 0, 0);
		return 0;
	}
	// Consecutive polls often observe exactly the same world data. Keep one
	// transcript plus its repeat count, still executing every coroutine tick.
	size_t lastTick = 0;
	uint32_t repeats = 0;
	void finishTick(size_t at) {
		constexpr size_t header = 1 + sizeof(uint32_t);
		if (lastTick && repeats < 1000000 && at-lastTick == log.size()-at &&
			log.compare(lastTick+header, at-lastTick-header, log, at+header, log.size()-at-header) == 0) {
			log.resize(at);
			++repeats;
			std::memcpy(log.data()+lastTick+1, &repeats, sizeof repeats);
		} else {
			lastTick = at;
			repeats = 1;
		}
	}
	bool run(Operation op) {
		if (stopped || busy || broken || op.source.size() > 1048576 || op.name.size() > 512 || op.args.size() > 64)
			return false;
		if (op.kind == 'H' && op.name != "cast" && op.name != "begin" && op.name != "advance" &&
			op.name != "step" && op.name != "hit" && op.name != "effect" && op.name != "invoke" &&
			op.name != "link" && op.name != "signal")
			return false;
		if (log[3] == '2')
			for (auto &arg : op.args) normalizeGroup(arg);
		const size_t at = log.size();
		if (!replaying) {
			write(op.kind);
			if (op.kind == 'T') write(uint32_t(1));
			else lastTick = 0;
			if (op.kind == 'L' || op.kind == 'S') {
				writeText(op.name);
				writeText(op.source);
			}
			if (op.kind == 'E' || op.kind == 'H') {
				writeText(op.name);
				write(uint8_t(op.args.size()));
				for (auto &v : op.args)
					saveValue(v);
			}
		}
		lua_pushcfunction(L, perform);
		lua_pushlightuserdata(L, &op);
		loadingSpell = op.kind == 'S';
		buildingStats = op.kind == 'H' && (op.name == "effect" || op.name == "invoke") && !op.args.empty() && op.args.front().str == "OnStats";
		bool ok = protect(1);
		loadingSpell = buildingStats = false;
		// A stale reference or a full timer list is the sender's failure. The
		// recipient did nothing and its previously valid history stays intact.
		if (!op.accepted && ok && !broken && !replaying) {
			log.resize(at);
			return false;
		}
		if (ok && !broken && op.kind == 'S') loadedSpells.insert(op.name);
		if (ok && !broken && !replaying && op.kind == 'T') finishTick(at);
		if (!ok || broken)
			stopped = true;
		return ok && !broken;
	}
	bool replay(const std::string &bytesIn) {
		const bool legacy = bytesIn.compare(0, 4, "EIM1") == 0;
		if (stopped || bytesIn.size() > RecordLimit || (!legacy && bytesIn.compare(0, 4, "EIM2")))
			return false;
		if (legacy) {
			lua_pushboolean(L, 1);
			lua_setfield(L, LUA_REGISTRYINDEX, "EI.LegacyGroups");
		}
		log = bytesIn;
		replaying = true;
		auto until = Clock::now() + std::chrono::seconds(5);
		while (cursor < log.size() && !broken) {
			if (Clock::now() > until)
				return false;
			Operation op{take<char>(), {}, {}, {}};
			switch (op.kind) {
			case 'S':
			case 'L':
				op.name = takeText();
				op.source = takeText();
				break;
			case 'T': {
				uint32_t n = take<uint32_t>();
				if (!n || n > 1000000) return false;
				const size_t start = cursor;
				size_t end = start;
				for (uint32_t i=0; i<n; ++i) {
					cursor = start;
					if (Clock::now() > until || !run(op) || (i && cursor != end)) return false;
					end = cursor;
				}
				continue;
			}
			case 'R':
				break;
			case 'H':
			case 'E': {
				op.name = takeText();
				unsigned n = take<uint8_t>();
				if (n > 64)
					return false;
				while (n-- && !broken)
					op.args.push_back(loadValue());
				break;
			}
			default:
				return false;
			}
			if (!run(std::move(op)))
				return false;
		}
		replaying = false;
		return !broken && !stopped && cursor == log.size();
	}
};
Runtime::Runtime(Dispatch call, Diagnostic report)
	: state(std::make_unique<State>(std::move(call), std::move(report))) {}
Runtime::~Runtime() = default;
bool Runtime::load(const std::string &name, const std::string &code) { return state->run({'L', name, code, {}}); }
bool Runtime::loadSpell(const std::string &code, const std::string &source) {
	return state->run({'S', code, source, {}});
}
bool Runtime::ensureSpell(const std::string &code, const std::string &source) {
	return state->loadedSpells.count(code) || loadSpell(code, source);
}
bool Runtime::spell(const std::string &operation, const std::vector<Value> &args) {
	// Old checkpoints record "cast" and must replay the earlier timer
	// ordering to consume exactly their original host calls. New casts
	// record a different entry point, including after loading an old VM.
	return state->run({'H', operation == "cast" ? "begin" : operation == "effect" ? "invoke" : operation, {}, args});
}
bool Runtime::exportsCast(int id, const std::string &name) const {
	if (id <= 0 || name.empty() || name.size() > 256 || state->busy || state->stopped || state->broken)
		return false;
	// These fields are kept by the trusted driver. Look at the module's actual
	// variable by raw identity so a script cannot supply an id or run a metamethod.
	auto L = state->L;
	const int top = lua_gettop(L);
	lua_getfield(L, LUA_REGISTRYINDEX, Spells);
	lua_getfield(L, -1, "casts");
	lua_rawgeti(L, -1, id);
	bool matches = false;
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "view");
		lua_getfield(L, -2, "env");
		pushText(L, name);
		lua_rawget(L, -2);
		matches = lua_rawequal(L, -1, -3) != 0;
	}
	lua_settop(L, top);
	return matches;
}
bool Runtime::tick() { return state->run({'T', {}, {}, {}}); }
bool Runtime::reset() { return state->run({'R', {}, {}, {}}); }
bool Runtime::event(const std::string &key, const std::vector<Value> &args) { return state->run({'E', key, {}, args}); }
std::string Runtime::checkpoint() const {
	return state->broken || state->busy || state->stopped ? std::string() : state->log;
}
bool Runtime::restore(const std::string &data) {
	auto restored = std::make_unique<State>(state->dispatch, state->report);
	if (!restored->replay(data))
		return false;
	state = std::move(restored);
	return true;
}
Value Runtime::global(const std::string &name) const {
	if (state->stopped || state->busy)
		return {};
	auto L = state->L;
	lua_getfield(L, LUA_REGISTRYINDEX, Env);
	// This query runs outside protect(). Never enter a script's _G.__index here.
	pushText(L, name);
	lua_rawget(L, -2);
	Value value;
	int type = lua_type(L, -1);
	if (type == LUA_TNUMBER)
		value = Value::number(float(lua_tonumber(L, -1)));
	else if (type == LUA_TSTRING)
		value = Value::string(std::string(lua_tostring(L, -1), lua_rawlen(L, -1)));
	else if (type == LUA_TUSERDATA || type == LUA_TBOOLEAN)
		value = read(L, -1);
	lua_pop(L, 2);
	return value;
}
} // namespace ei::missionlua
