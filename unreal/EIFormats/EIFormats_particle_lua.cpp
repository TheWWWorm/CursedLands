// Adapted from DoctorGester/ei-rebuild c3ea939bd808cd942564204e93573300daed00b6
// src/engine/particles/particle_lua.cpp. Source and particle accessors adapted under MIT.
/*
MIT License

Copyright (c) 2026 DoctorGester

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/
#include "EIFormats_particle_lua.h"
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#define LUA_USE_C89
namespace ei::missionlua {
#include "../ThirdParty/lua-5.3.6/lua.h"
#include "../ThirdParty/lua-5.3.6/lauxlib.h"
#include "../ThirdParty/lua-5.3.6/lualib.h"
}

namespace ei::effectdata {
using namespace ei::missionlua;

struct CosmeticLua::Vm {
    using Clock = std::chrono::steady_clock;
    static constexpr int kBudget = 2000;
    static constexpr const char* kSourceMeta = "ei.effect_source";
    static constexpr const char* kParticleMeta = "ei.particle";
    enum Hook { Start, Tick, EventHook, Spawn, Update, Count };
    struct Script {
        int refs[Count]{};
        bool broken = false;
    };
    struct Call {
        ParticleSource* source = nullptr;
        const void* table = nullptr;
        const void* token = nullptr;
        Particle* particle = nullptr;
        const ParticleKind* kind = nullptr;
        Vec3 spaceOrigin{};
        bool killed = false;
    } call;

    Diagnostic report;
    HookAccess access;
    lua_State* L = nullptr;
    size_t bytes = 0;
    int fuel = 0, budget = kBudget;
    Clock::time_point deadline;
    std::map<std::string, Script> scripts;
    int requests = 0;
    bool stopped = false, busy = false;

    static Vm& self(lua_State* s) { return **static_cast<Vm**>(lua_getextraspace(s)); }
    std::uint32_t Draw() { return (call.source->random.*access.next)(); }

    static void* Allocate(void* data, void* old, size_t was, size_t now) {
        auto& m = *static_cast<Vm*>(data);
        if (!old) was = 0;
        if (!now) {
            m.bytes -= was;
            std::free(old);
            return nullptr;
        }
        constexpr size_t limit = 64u << 20;
        if (now > was && now - was > limit - m.bytes) return nullptr;
        void* result = std::realloc(old, now);
        if (result) m.bytes = m.bytes - was + now;
        return result;
    }

    static void CountSteps(lua_State* s, lua_Debug*) {
        auto& m = self(s);
        if (--m.fuel < 0 || Clock::now() > m.deadline) {
            m.stopped = true;
            luaL_error(s, "Effect execution budget exceeded");
        }
    }

    // All allocations for loading, creating a source and passing callback
    // arguments happen inside the protection boundary, including userdata.
    bool Run(lua_CFunction function, void* context) {
        if (!L || busy) return false;
        busy = true;
        stopped = false;
        fuel = 1000;
        deadline = Clock::now() + std::chrono::milliseconds(200);
        lua_sethook(L, CountSteps, LUA_MASKCOUNT, 1000);
        lua_pushcfunction(L, function);
        lua_pushlightuserdata(L, context);
        const int result = lua_pcall(L, 1, 0, 0);
        lua_sethook(L, nullptr, 0, 0);
        const bool ok = result == LUA_OK && !stopped;
        if (!ok && report) {
            const char* reason = result != LUA_OK && lua_type(L,-1)==LUA_TSTRING ? lua_tostring(L,-1) : nullptr;
            report(reason ? std::string(reason, std::min<size_t>(lua_rawlen(L,-1), 1024)) : "Effect hook failed");
        }
        lua_settop(L, 0);
        busy = false;
        return ok;
    }

    static float Number(lua_State* L, int index) {
        const float value = static_cast<float>(luaL_checknumber(L, index));
        if (!std::isfinite(value)) luaL_error(L, "expected finite number");
        return value;
    }

    static Vec3 Point(lua_State* L, int index) { return {Number(L, index), Number(L, index + 1), Number(L, index + 2)}; }

    static int PushNumbers(lua_State* L, const float* values, int count) {
        for (int i = 0; i < count; ++i) lua_pushnumber(L, values[i]);
        return count;
    }

    static int PushPoint(lua_State* L, Vec3 point) {
        const float values[] = {point.x, point.y, point.z};
        return PushNumbers(L, values, 3);
    }

    static int Truncated(lua_Number value, int low, int high) {
        if (!(value > low)) return low;
        if (value >= high) return high;
        return static_cast<int>(value);
    }

    // ---- e: the source's methods -----------------------------------------------------------------------------------------

    static State& SourceState(lua_State* L) {
        const Call& call = self(L).call;
        if (!call.source || lua_topointer(L, 1) != call.table)
            luaL_error(L, "an effect's source works only in its own hook (call its methods with ':')");
        return call.source->data;
    }

    // The point's (on the stack's top) lane `k`: its [k + 1], else its field x, y or z.
    static float Lane(lua_State* L, int k) {
        if (lua_geti(L, -1, k + 1) == LUA_TNIL) {
            lua_pop(L, 1);
            lua_getfield(L, -1, k == 0 ? "x" : k == 1 ? "y" : "z");
        }
        const float value = Number(L, -1);
        lua_pop(L, 1);
        return value;
    }

    // A list input's points: a table of {x, y, z} (or {x = , y = , z = }).
    static std::vector<Vec3> Points(lua_State* L, int index) {
        std::vector<Vec3> points;
        const lua_Integer count = luaL_len(L, index);
        if (count < 0 || count > 4096) luaL_error(L, "too many points");
        for (lua_Integer i = 1; i <= count; ++i) {
            lua_geti(L, index, i);
            luaL_checktype(L, -1, LUA_TTABLE);
            points.push_back({Lane(L, 0), Lane(L, 1), Lane(L, 2)});
            lua_pop(L, 1);
        }
        return points;
    }

    static int Source_set(lua_State* L) {
        State& state = SourceState(L);
        const char* input = luaL_checkstring(L, 2);
        bool done = false;
        if (lua_gettop(L) >= 5) {
            const Vec3 value = Point(L, 3);
            done = (state.*self(L).access.setVector)(input, value.x, value.y, value.z);
        } else {
            switch (lua_type(L, 3)) {
            case LUA_TSTRING: done = (state.*self(L).access.setEnum)(input, lua_tostring(L, 3)); break;
            case LUA_TBOOLEAN: done = (state.*self(L).access.setValue)(input, lua_toboolean(L, 3) ? 1.0f : 0.0f); break;
            case LUA_TTABLE: done = (state.*self(L).access.setList)(input, Points(L, 3)); break;
            default: done = (state.*self(L).access.setValue)(input, Number(L, 3)); break;
            }
        }
        lua_pushboolean(L, done);
        return 1;
    }

    static int Source_fire(lua_State* L) {
        State& state = SourceState(L);
        lua_pushboolean(L, (state.*self(L).access.fire)(luaL_checkstring(L, 2)));
        return 1;
    }

    static int Source_get(lua_State* L) {
        State& state = SourceState(L);
        const std::string_view name = luaL_checkstring(L, 2);
        const Record& record = *state.record;
        if (const Input* input = (record.*self(L).access.findInput)(name)) {
            const float* value = state.inputs.data() + input->slot;
            switch (input->type) {
            case InputType::Vector: return PushNumbers(L, value, 3);
            case InputType::Enum: {
                const std::size_t index = Truncated(*value, 0, std::numeric_limits<int>::max());
                if (index < input->values.size()) lua_pushstring(L, input->values[index].c_str());
                else lua_pushnil(L);
                return 1;
            }
            default: return PushNumbers(L, value, 1);
            }
        }
        for (const Var& var : record.vars)
            if (var.name == name) return PushNumbers(L, state.vars.data() + var.slot, var.width);
        if (name == "stage") {
            if (state.stage >= 0) lua_pushstring(L, record.stages[state.stage].name.c_str());
            else lua_pushnil(L);
            return 1;
        }
        int index = 0, width = 1;
        if (!self(L).access.findSource(name, &index, &width)) return luaL_error(L, "the effect has no value %s", name.data());
        const int radius = static_cast<int>(SourceValue::CarrierRadius);
        const int centre = static_cast<int>(SourceValue::CarrierZ);
        if ((index == radius || index == centre) && state.measure && !state.measured) state.measure(state.measureContext);
        return PushNumbers(L, state.source.data() + index, width);
    }

    static int Source_random(lua_State* L) {
        SourceState(L);
        const int count = lua_gettop(L);
        const float lo = count >= 3 ? Number(L, 2) : 0.0f;
        const float hi = count >= 3 ? Number(L, 3) : count == 2 ? Number(L, 2) : 1.0f;
        lua_pushnumber(L, ((hi - lo) * static_cast<float>(self(L).Draw())) * 0x1p-32f + lo);
        return 1;
    }

    static int Source_pick(lua_State* L) {
        SourceState(L);
        const lua_Integer n = luaL_checkinteger(L, 2);
        luaL_argcheck(L, n >= 1 && static_cast<std::uint64_t>(n) <= std::numeric_limits<std::uint32_t>::max(), 2, "a count of 1 or more");
        lua_pushinteger(L, self(L).Draw() % static_cast<std::uint32_t>(n));
        return 1;
    }

    static int Source_ground(lua_State* L) {
        const auto& ground = SourceState(L).ground;
        const float x = Number(L, 2), y = Number(L, 3);
        lua_pushnumber(L, ground ? ground(x,y) : 0);
        return 1;
    }

    static int Source_effect(lua_State* L) {
        SourceState(L);
        Started started;
        size_t size = 0;
        const char* name = luaL_checklstring(L, 2, &size);
        if (!size || size > 256 || self(L).requests >= 256)
            return luaL_error(L, "effect request limit");
        started.name.assign(name, size);
        if (lua_gettop(L) >= 5) {
            started.placed = true;
            started.place = Point(L, 3);
        }
        ++self(L).requests;
        self(L).call.source->data.effects.push_back(std::move(started));
        return 0;
    }

    // ---- p: the particle's methods ---------------------------------------------------------------------------------------

    static Particle& Current(lua_State* L) {
        Vm& runtime = self(L);
        if (!runtime.call.particle || lua_topointer(L, 1) != runtime.call.token)
            luaL_error(L, "a particle works only in its own on_spawn or on_update (call its methods with ':')");
        return *runtime.call.particle;
    }

    static const Var* ParticleVar(lua_State* L, std::string_view name) {
        for (const Var& var : self(L).call.kind->vars)
            if (var.name == name) return &var;
        return nullptr;
    }

    static int Particle_get(lua_State* L) {
        Particle& p = Current(L);
        const std::string_view name = luaL_checkstring(L, 2);
        if (name == "position") return PushPoint(L, p.pos);
        if (name == "velocity") return PushPoint(L, p.velocity);
        if (name == "size") return PushNumbers(L, &p.size, 1);
        if (name == "alpha" || name == "color") {
            const float channels[4] = {static_cast<float>(p.color >> 24), static_cast<float>((p.color >> 16) & 0xFF),
                                       static_cast<float>((p.color >> 8) & 0xFF), static_cast<float>(p.color & 0xFF)};
            return name == "alpha" ? PushNumbers(L, channels, 1) : PushNumbers(L, channels + 1, 3);
        }
        if (name == "frame") lua_pushinteger(L, p.frame);
        else if (name == "age") lua_pushinteger(L, p.age);
        else if (name == "life") lua_pushinteger(L, p.life);
        else if (name == "kind") lua_pushstring(L, self(L).call.kind->name.c_str());
        else if (const Var* var = ParticleVar(L, name)) return PushNumbers(L, p.vars + var->slot, var->width);
        else return luaL_error(L, "a particle has no value %s", name.data());
        return 1;
    }

    static std::uint32_t Channel(lua_State* L, int index) {
        return static_cast<std::uint32_t>(Truncated(luaL_checknumber(L, index), 0, 255));
    }

    static int Particle_set(lua_State* L) {
        Particle& p = Current(L);
        const Call& call = self(L).call;
        const std::string_view name = luaL_checkstring(L, 2);
        if (name == "position") {
            p.pos = Point(L, 3);
            // Outside world space it rides its source or anchor by its offset.
            if (call.kind->space != Space::World) p.drift = {
                p.pos.x-call.spaceOrigin.x, p.pos.y-call.spaceOrigin.y, p.pos.z-call.spaceOrigin.z};
        } else if (name == "velocity") {
            p.velocity = Point(L, 3);
        } else if (name == "size") {
            p.size = Number(L, 3);
        } else if (name == "alpha") {
            p.color = Channel(L, 3) << 24 | (p.color & 0xFFFFFFu);
        } else if (name == "color") {
            p.color = (p.color & 0xFF000000u) | Channel(L, 3) << 16 | Channel(L, 4) << 8 | Channel(L, 5);
        } else if (name == "frame") {
            p.frame = Truncated(luaL_checknumber(L, 3), 0, std::numeric_limits<int>::max());
        } else if (name == "life") {
            p.life = Truncated(luaL_checknumber(L, 3), 0, std::numeric_limits<int>::max());
        } else if (const Var* var = ParticleVar(L, name)) {
            for (int k = 0; k < var->width; ++k) p.vars[var->slot + k] = Number(L, 3 + k);
        } else {
            return luaL_error(L, "a particle has no value %s to set", name.data());
        }
        return 0;
    }

    static int Particle_kill(lua_State* L) {
        Current(L);
        self(L).call.killed = true;
        return 0;
    }


    static int Open(lua_State* s) {
        const luaL_Reg libraries[] = {{"_G",luaopen_base},{"string",luaopen_string},{"math",luaopen_math},
            {"coroutine",luaopen_coroutine},{"table",luaopen_table},{"utf8",luaopen_utf8}};
        for (auto lib : libraries) {
            luaL_requiref(s, lib.name, lib.func, 1);
            lua_pop(s,1);
        }
        const luaL_Reg source[] = {{"get",Source_get},{"set",Source_set},{"fire",Source_fire},
            {"random",Source_random},{"pick",Source_pick},{"ground",Source_ground},{"effect",Source_effect},{nullptr,nullptr}};
        const luaL_Reg particle[] = {{"get",Particle_get},{"set",Particle_set},{"kill",Particle_kill},{nullptr,nullptr}};
        for (const char* name : {kSourceMeta,kParticleMeta}) {
            luaL_newmetatable(s,name);
            lua_newtable(s);
            luaL_setfuncs(s, name==kSourceMeta ? source : particle, 0);
            lua_setfield(s,-2,"__index");
            lua_pushboolean(s,0);
            lua_setfield(s,-2,"__metatable");
            lua_pop(s,1);
        }
        return 0;
    }

    Vm(Diagnostic log, HookAccess api) : report(std::move(log)), access(api) {
        L = lua_newstate(Allocate, this);
        if (!L) return;
        *static_cast<Vm**>(lua_getextraspace(L)) = this;
        if (!Run(Open,nullptr)) {
            lua_close(L);
            L = nullptr;
        }
    }
    ~Vm() { if (L) lua_close(L); }

    struct LoadRequest { Script& script; const std::string& name; const std::string& text; };
    static int LoadScript(lua_State* s) {
        auto& request = *static_cast<LoadRequest*>(lua_touserdata(s,1));
        const char* setup =
#include "mission_environment.inl"
        ;
        if (luaL_loadbufferx(s,request.text.data(),request.text.size(),request.name.c_str(),"t")!=LUA_OK)
            return lua_error(s);
        if (luaL_loadstring(s,setup)!=LUA_OK) return lua_error(s);
        const luaL_Reg host[] = {
            {"describe", [](lua_State* t){ lua_pushliteral(t,"particle"); return 1; }},
            {"print", [](lua_State*){ return 0; }},
            {"meter", [](lua_State* t){ lua_sethook(lua_tothread(t,1),CountSteps,LUA_MASKCOUNT,1000); return 0; }},
            {"check", [](lua_State* t){ return self(t).stopped ? luaL_error(t,"Effect stopped") : 0; }},
            {nullptr,nullptr}
        };
        luaL_newlib(s,host);
        lua_newtable(s);
        lua_pushboolean(s,1);
        lua_call(s,3,1);
        lua_setupvalue(s,-2,1);
        self(s).fuel = 1000;
        lua_call(s,0,1);
        if (!lua_istable(s,-1)) return luaL_error(s,"Expected effect hooks table");
        const char* names[] = {"on_start","on_tick","on_event","on_spawn","on_update"};
        for (int i=0;i<Count;++i) {
            lua_getfield(s,-1,names[i]);
            if (lua_isfunction(s,-1)) request.script.refs[i] = luaL_ref(s,LUA_REGISTRYINDEX);
            else lua_pop(s,1);
        }
        return 0;
    }

    struct Instance final : Hooks {
        std::weak_ptr<Vm> owner;
        Script& script;
        int ref = LUA_NOREF;
        bool started = false, ended = false;
        std::vector<Started> pending;
        Instance(std::shared_ptr<Vm> vm, Script& item) : owner(vm), script(item) {}
        ~Instance() override {
            if (auto vm=owner.lock(); vm && ref!=LUA_NOREF) luaL_unref(vm->L,LUA_REGISTRYINDEX,ref);
        }
        static int Create(lua_State* s) {
            auto* instance = static_cast<Instance*>(lua_touserdata(s,1));
            lua_newtable(s);
            luaL_setmetatable(s,kSourceMeta);
            instance->ref = luaL_ref(s,LUA_REGISTRYINDEX);
            return 0;
        }
        struct Request { int hook, source; const char* event; int number; };
        static int Invoke(lua_State* s) {
            auto& args = *static_cast<Request*>(lua_touserdata(s,1));
            auto& c = self(s).call;
            lua_rawgeti(s,LUA_REGISTRYINDEX,args.hook);
            lua_rawgeti(s,LUA_REGISTRYINDEX,args.source);
            c.table = lua_topointer(s,-1);
            if (args.event) lua_pushstring(s,args.event);
            if (c.particle) {
                c.token = lua_newuserdata(s,1);
                luaL_setmetatable(s,kParticleMeta);
            }
            if (args.number>=0) lua_pushinteger(s,args.number);
            lua_call(s,lua_gettop(s)-2,0);
            return 0;
        }
        bool RunHook(ParticleSource& source, Hook hook, int number=-1, const char* event=nullptr,
                     Particle* p=nullptr, Vec3 origin={}) {
            auto vm = owner.lock();
            if (!vm || vm->busy || script.broken || !script.refs[hook]) return true;
            if (p) {
                if (!vm->budget) return true;
                --vm->budget;
            }
            Request request{script.refs[hook],ref,event,number};
            vm->call.source = &source;
            vm->call.particle = p;
            vm->call.spaceOrigin = origin;
            if (p) vm->call.kind = &source.data.record->particles[p->kind];
            if (!vm->Run(Invoke,&request)) script.broken = true;
            const bool alive = !vm->call.killed;
            vm->call = {};
            return alive;
        }
        void Event(ParticleSource& source, const char* name, int count) override {
            RunHook(source,EventHook,count,name);
        }
        void BeforeStep(ParticleSource& source, bool stoppedNow) override {
            auto& data = source.data;
            data.effects.clear();
            data.source[int(SourceValue::Age)] = static_cast<float>(data.age);
            if (!started) {
                started = true;
                RunHook(source,Start);
            }
            RunHook(source,Tick,data.age);
            if (stoppedNow) Event(source,"stop",1);
            for (const Input& input : data.record->inputs)
                if (input.type==InputType::Event && data.Pending(input.slot)>0)
                    Event(source,input.name.c_str(),data.Pending(input.slot));
            pending = std::move(data.effects);
        }
        void AfterStep(ParticleSource& source) override {
            auto& requests = source.data.effects;
            requests.insert(requests.begin(), pending.begin(), pending.end());
            pending.clear();
            if (!ended && source.data.ended) {
                ended = true;
                Event(source,"end",1);
            }
        }
        bool ParticleHook(ParticleSource& source, Particle& p, Vec3 origin, int index) override {
            return RunHook(source,index<0 ? Update : Spawn,index,nullptr,&p,origin);
        }
    };
};

CosmeticLua::CosmeticLua(Diagnostic report, HookAccess access) : vm(std::make_shared<Vm>(std::move(report),access)) {}
CosmeticLua::~CosmeticLua() = default;
bool CosmeticLua::Load(const std::string& file, const std::string& text) {
    if (file.empty() || file.size()>256 || text.size()>1048576 || vm->scripts.size()>=256) return false;
    auto [it,inserted] = vm->scripts.try_emplace(file);
    if (!inserted) return false;
    Vm::LoadRequest request{it->second,file,text};
    it->second.broken = !vm->Run(Vm::LoadScript,&request);
    return !it->second.broken;
}
std::unique_ptr<Hooks> CosmeticLua::Attach(const std::string& file) {
    auto it = vm->scripts.find(file);
    if (it==vm->scripts.end() || it->second.broken) return {};
    auto instance = std::make_unique<Vm::Instance>(vm,it->second);
    if (!vm->Run(Vm::Instance::Create,instance.get())) return {};
    return instance;
}
void CosmeticLua::NewTick() { vm->budget = Vm::kBudget; vm->requests = 0; }
int CosmeticLua::BudgetLeft() const { return vm->budget; }

} // namespace ei::effectdata
