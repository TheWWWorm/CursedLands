// ModLuaKernel (game/src/native/mod_lua/mod_lua.cpp) on plain C++ values.
#include "EIFormats_modlua.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <set>

#include "../ThirdParty/lua-5.1.5/lua.h"
#include "../ThirdParty/lua-5.1.5/lauxlib.h"
#include "../ThirdParty/lua-5.1.5/lualib.h"

namespace ei::modlua {

namespace {
constexpr size_t MemoryLimit = 32 * 1024 * 1024;
constexpr int InstructionLimit = 2000000;
int SelfKey = 0;
}  // namespace

struct Kernel::Impl {
	lua_State* L = nullptr;
	std::map<std::string, std::string> sources;
	std::map<std::string, int> modules;
	std::set<std::string> loading;
	size_t allocated = 0;
	int instructions = 0;
	int nativeSteps = 0;
	bool exhausted = false, busy = false;
	std::chrono::steady_clock::time_point deadline;

	static Impl* self(lua_State* s) {
		lua_pushlightuserdata(s, &SelfKey);
		lua_rawget(s, LUA_REGISTRYINDEX);
		auto* p = static_cast<Impl*>(lua_touserdata(s, -1));
		lua_pop(s, 1);
		return p;
	}
	static void* allocate(void* ud, void* ptr, size_t oldSize, size_t size) {
		auto* p = static_cast<Impl*>(ud);
		if (!ptr) oldSize = 0;
		if (!size) {
			std::free(ptr);
			p->allocated -= oldSize;
			return nullptr;
		}
		const size_t cap = p->busy ? MemoryLimit - 4 * 1024 * 1024 : MemoryLimit;
		if (size > oldSize && (p->allocated > cap || size - oldSize > cap - p->allocated)) return nullptr;
		void* next = std::realloc(ptr, size);
		if (next) p->allocated = p->allocated - oldSize + size;
		return next;
	}
	static void meter(lua_State* s, lua_Debug*) {
		Impl* p = self(s);
		p->instructions += 1000;
		if (p->exhausted || p->instructions >= InstructionLimit || std::chrono::steady_clock::now() > p->deadline) {
			p->exhausted = true;
			luaL_error(s, "Lua execution budget exceeded");
		}
	}
	void begin() {
		instructions = 0;
		nativeSteps = 0;
		exhausted = false;
		busy = true;
		deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
		lua_sethook(L, meter, LUA_MASKCOUNT, 1000);
	}
	Result result(int code, int base) {
		Result out;
		out.ok = code == 0 && !exhausted;
		if (!out.ok) {
			const char* message = lua_tostring(L, -1);
			out.error = exhausted ? "Lua execution budget exceeded" : message ? message : "Lua failed";
		}
		if (out.ok && lua_gettop(L) > base) {
			bool valid = true;
			int count = 0;
			std::set<const void*> seen;
			out.value = read(-1, valid, seen, count, 0);
			if (!valid) {
				out.ok = false;
				out.error = "Lua result is not finite plain data";
				out.value = Value();
			}
		}
		lua_settop(L, base);
		lua_sethook(L, nullptr, 0, 0);
		busy = false;
		return out;
	}
	// API values exclude functions, userdata and threads.
	bool push(const Value& v, int depth) {
		if (depth > 32 || !lua_checkstack(L, 8)) return false;
		switch (v.type) {
		case Value::Type::Null: lua_pushnil(L); break;
		case Value::Type::Bool: lua_pushboolean(L, v.boolean); break;
		case Value::Type::Number:
			if (!std::isfinite(v.number)) return false;
			lua_pushnumber(L, v.number);
			break;
		case Value::Type::String: lua_pushlstring(L, v.string.data(), v.string.size()); break;
		case Value::Type::Array:
			if (v.array.size() > 16384) return false;
			lua_createtable(L, int(v.array.size()), 0);
			for (size_t i = 0; i < v.array.size(); ++i) {
				if (!push(v.array[i], depth + 1)) return false;
				lua_rawseti(L, -2, int(i + 1));
			}
			break;
		case Value::Type::Object:
			if (v.object.size() > 16384) return false;
			lua_createtable(L, 0, int(v.object.size()));
			for (const auto& [k, item] : v.object) {
				lua_pushlstring(L, k.data(), k.size());
				if (!push(item, depth + 1)) return false;
				lua_rawset(L, -3);
			}
			break;
		}
		return true;
	}
	bool arrays = false;

	static bool cleanText(const std::string& text) {
		for (unsigned char c : text) if (c < 32 || c == 127) return false;
		return validUtf8(text);
	}
	Value read(int index, bool& valid, std::set<const void*>& seen, int& count, int depth) {
		if (++count > 16384 || depth > 32 || !lua_checkstack(L, 8)) {
			valid = false;
			return {};
		}
		switch (lua_type(L, index)) {
		case LUA_TNIL: return {};
		case LUA_TBOOLEAN: return Value::makeBool(lua_toboolean(L, index) != 0);
		case LUA_TNUMBER: {
			const double n = lua_tonumber(L, index);
			if (!std::isfinite(n)) valid = false;
			return Value::makeNumber(n);
		}
		case LUA_TSTRING: {
			size_t size = 0;
			const char* s = lua_tolstring(L, index, &size);
			if (size > 1048576) {
				valid = false;
				return {};
			}
			// Repeated references to one string must not expand without bound.
			count += int((size + 127) / 128);
			if (count > 16384) {
				valid = false;
				return {};
			}
			std::string text(s, size);
			if (arrays && !cleanText(text)) valid = false;
			return Value::makeString(text);
		}
		case LUA_TTABLE: {
			const void* id = lua_topointer(L, index);
			if (!seen.insert(id).second) {
				valid = false;
				return {};
			}
			const int at = index > 0 ? index : lua_gettop(L) + index + 1;
			Value d = Value::makeObject();
			bool indexed = false;
			lua_pushnil(L);
			while (lua_next(L, at)) {
				// A number key is written as Lua prints it (the Godot table's float key).
				std::string key;
				if (lua_type(L, -2) == LUA_TSTRING) {
					if (arrays && indexed) valid = false;
					size_t n = 0;
					const char* k = lua_tolstring(L, -2, &n);
					// A key is converted like a string value: the same 1 MiB cap and the same conversion budget
					// (mod_lua.cpp's checked reader; Port audit AUD-66de2e3).
					count += int((n + 127) / 128);
					if (n > 1048576 || count > 16384) valid = false;
					else key.assign(k, n);
					if (arrays && !cleanText(key)) valid = false;
				} else if (lua_type(L, -2) == LUA_TNUMBER && std::isfinite(lua_tonumber(L, -2))) {
					if (arrays) {
						if (!indexed && !d.object.empty()) valid = false;
						const double i = lua_tonumber(L, -2);
						if (i < 1 || i > 16384 || i != std::floor(i)) valid = false;
						indexed = true;
					}
					char buffer[64];
					std::snprintf(buffer, sizeof buffer, "%.14g", lua_tonumber(L, -2));
					key = buffer;
				} else {
					valid = false;
				}
				Value v = read(-1, valid, seen, count, depth + 1);
				lua_pop(L, 1);
				if (!valid) {
					lua_pop(L, 1);
					break;
				}
				if (!d.object.count(key)) d.order.push_back(key);
				d.object[key] = std::move(v);
			}
			seen.erase(id);
			if (indexed && valid) {
				Value list = Value::makeArray();
				for (size_t i = 1; i <= d.object.size(); ++i) {
					auto it = d.object.find(std::to_string(i));
					if (it == d.object.end()) { valid = false; return {}; }
					list.array.push_back(std::move(it->second));
				}
				return list;
			}
			return d;
		}
		default: valid = false; return {};
		}
	}
	int compile(std::string code, const std::string& label) {
		if (code.size() >= 3 && (unsigned char)code[0] == 0xef && (unsigned char)code[1] == 0xbb && (unsigned char)code[2] == 0xbf) code.erase(0, 3);
		if (code.size() > 1048576 || (!code.empty() && (unsigned char)code[0] == 27)) {
			lua_pushliteral(L, "Only bounded Lua source text is supported");
			return LUA_ERRSYNTAX;
		}
		return luaL_loadbuffer(L, code.data(), code.size(), label.c_str());
	}
	static int requireModule(lua_State* s) {
		Impl* p = self(s);
		const char* name = luaL_checkstring(s, 1);
		int status = 0;
		{
			const std::string key(name);
			const auto found = p->modules.find(key);
			if (found != p->modules.end()) {
				lua_rawgeti(s, LUA_REGISTRYINDEX, found->second);
				return 1;
			}
			const auto source = p->sources.find(key);
			if (source == p->sources.end() || p->loading.count(key)) {
				lua_pushliteral(s, "Unknown or cyclic declared Lua module");
				status = LUA_ERRRUN;
			} else {
				p->loading.insert(key);
				status = p->compile(source->second, "@" + key + ".lua");
				if (!status) status = lua_pcall(s, 0, 1, 0);
				p->loading.erase(key);
				if (!status) {
					if (lua_isnil(s, -1)) {
						lua_pop(s, 1);
						lua_pushboolean(s, 1);
					}
					lua_pushvalue(s, -1);
					p->modules[key] = luaL_ref(s, LUA_REGISTRYINDEX);
				}
			}
		}
		if (status) return lua_error(s);
		return 1;
	}
	void close() {
		if (L) lua_close(L);
		L = nullptr;
		allocated = 0;
		sources.clear();
		modules.clear();
		loading.clear();
		busy = false;
	}
	static void budget(lua_State* s) {
		Impl* p = self(s);
		if ((++p->nativeSteps & 63) == 0) {
			p->instructions += 64;
			if (p->exhausted || p->instructions >= InstructionLimit || std::chrono::steady_clock::now() > p->deadline) {
				p->exhausted = true;
				luaL_error(s, "Lua execution budget exceeded in string operation");
			}
		}
	}
};

namespace {
Result failure(const std::string& error) {
	Result r;
	r.error = error;
	return r;
}
}  // namespace

Kernel::Kernel() : impl_(std::make_unique<Impl>()) {}
Kernel::~Kernel() { impl_->close(); }
size_t Kernel::memoryUsed() const { return impl_->allocated; }

bool Kernel::hasFunction(const std::string& name) {
	lua_State* L = impl_->L;
	if (!L || impl_->busy) return false;
	lua_pushlstring(L, name.data(), name.size());
	lua_rawget(L, LUA_GLOBALSINDEX);
	const bool yes = lua_isfunction(L, -1);
	lua_pop(L, 1);
	return yes;
}

Result Kernel::configure(const std::map<std::string, std::string>& sources, const std::string& entry) {
	Impl& k = *impl_;
	if (k.busy) return failure("Lua runtime is already executing");
	k.close();
	if (sources.empty() || sources.size() > 128 || !sources.count(entry)) return failure("Invalid Lua module bundle");
	size_t total = 0;
	for (const auto& [name, text] : sources) total += text.size();
	if (total > 4 * 1024 * 1024) return failure("Lua source bundle exceeds 4 MiB");
	k.sources = sources;
	k.L = lua_newstate(Impl::allocate, &k);
	lua_State* L = k.L;
	if (!L) return failure("Could not create Lua state");
	lua_pushlightuserdata(L, &SelfKey);
	lua_pushlightuserdata(L, &k);
	lua_rawset(L, LUA_REGISTRYINDEX);
	lua_pushcfunction(L, luaopen_base);
	lua_call(L, 0, 0);
	lua_settop(L, 0);
	for (lua_CFunction open : {luaopen_math, luaopen_string, luaopen_table}) {
		lua_pushcfunction(L, open);
		lua_call(L, 0, 0);
	}
	lua_settop(L, 0);
	for (const char* name : {"dofile", "loadfile", "load", "newproxy", "collectgarbage", "print", "coroutine", "loadstring"}) {
		lua_pushnil(L);
		lua_setglobal(L, name);
	}
	lua_getglobal(L, "string");
	lua_pushnil(L);
	lua_setfield(L, -2, "dump");
	lua_pop(L, 1);
	lua_getglobal(L, "math");
	for (const char* name : {"random", "randomseed"}) {
		lua_pushnil(L);
		lua_setfield(L, -2, name);
	}
	lua_pop(L, 1);
	lua_pushcfunction(L, Impl::requireModule);
	lua_setglobal(L, "require");
	k.begin();
	int status = k.compile(k.sources.at(entry), "@" + entry + ".lua");
	if (!status) status = lua_pcall(L, 0, 0, 0);
	Result out = k.result(status, 0);
	if (out.ok && k.allocated > 8 * 1024 * 1024) out = failure("Lua initialization exceeds 8 MiB");
	if (!out.ok) k.close();
	return out;
}

Result Kernel::invoke(const std::string& name, const std::vector<Value>& arguments, bool arrays) {
	Impl& k = *impl_;
	k.arrays = arrays;
	lua_State* L = k.L;
	if (!L || k.busy) return failure("Lua runtime is unavailable or already executing");
	if (arguments.size() > 32) return failure("Too many Lua arguments");
	lua_pushlstring(L, name.data(), name.size());
	lua_rawget(L, LUA_GLOBALSINDEX);
	if (!lua_isfunction(L, -1)) {
		lua_pop(L, 1);
		return failure("Missing Lua function: " + name);
	}
	for (const Value& a : arguments) {
		if (!k.push(a, 0)) {
			lua_settop(L, 0);
			return failure("Invalid Lua argument");
		}
	}
	k.begin();
	const int status = lua_pcall(L, int(arguments.size()), 1, 0);
	return k.result(status, 0);
}

Result activate(const Bundle& bundle) {
	Kernel kernel;
	Result r = kernel.configure(bundle.sources, bundle.entry);
	if (!r.ok) return r;
	for (const std::string& h : bundle.hooks)
		if (!kernel.hasFunction(h)) return failure("Missing declared function: " + h);
	return r;
}

DataTransform transformData(const std::vector<Bundle>& bundles, const std::string& hookName, const Value& value, Value context,
	const std::string& campaign, const std::string& mode, const Validate& validate, const OptionOverrides* overrides) {
	DataTransform out;
	out.value = value;
	const Hook* bounds = hook(hookName);
	if (!bounds || bounds->structured != bool(validate)) {
		out.ok = false;
		out.error = "unknown hook " + hookName;
		return out;
	}
	if (!context.isObject()) context = Value::makeObject();
	context.object["campaign"] = Value::makeString(campaign);
	context.object["mode"] = Value::makeString(mode);
	for (const Bundle& b : bundles) {
		if (std::find(b.hooks.begin(), b.hooks.end(), hookName) == b.hooks.end()) continue;
		Kernel kernel;
		Result r = kernel.configure(b.sources, b.entry);
		for (size_t i = 0; r.ok && i < b.hooks.size(); ++i)
			if (!kernel.hasFunction(b.hooks[i])) r = failure("Missing declared function: " + b.hooks[i]);
		if (r.ok) {
			Value options = Value::makeObject();
			for (const auto& [id, v] : b.options) options.object[id] = Value::makeNumber(v);
			if (overrides)
				if (const auto saved = overrides->find(b.id); saved != overrides->end())
					for (const auto& [id, v] : saved->second) options.object[id] = Value::makeNumber(v);
			++out.invocations;
			r = kernel.invoke(hookName, {out.value, context, options}, bounds->structured);
		}
		if (!r.ok || (validate ? !validate(r.value) : !r.value.isNumber() || !std::isfinite(r.value.number)
			|| (bounds->integral && !r.value.isWhole()) || r.value.number < bounds->min || r.value.number > bounds->max)) {
			std::string reason = r.error;
			if (reason.empty()) reason = validate ? "Invalid structured result" : "Result outside the hook's numeric range";
			out.ok = false;
			out.error = b.id + " / " + hookName + ": " + reason;
			out.value = value;
			return out;
		}
		out.value = std::move(r.value);
	}
	return out;
}

Transform transform(const std::vector<Bundle>& bundles, const std::string& hookName, double value, Value context, const std::string& campaign,
	const std::string& mode, const OptionOverrides* overrides) {
	auto result = transformData(bundles, hookName, Value::makeNumber(value), std::move(context), campaign, mode, {}, overrides);
	return {result.ok, result.value.number, std::move(result.error), result.invocations};
}

}  // namespace ei::modlua

// lstrlib.c's pattern matcher shares the call's instruction and time budget.
void ei_lua_budget(lua_State* s) { ei::modlua::Kernel::Impl::budget(s); }
