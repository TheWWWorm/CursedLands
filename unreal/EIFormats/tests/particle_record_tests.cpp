#include "../EIFormats_particle_lua.h"
#include "ei_test.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace {
using namespace ei::effectdata;
using Problems = std::vector<std::string>;

RawNode document(const std::string& json) {
    Problems errors;
    RawNode tree;
    CHECK(Decode(json, "example", tree, errors));
    return tree;
}

EI_TEST_CASE(testEffectLayers, "Particle records merge named elements in order and reject missing and cyclic bases") {
    Problems errors;
    auto tree = document(R"({"like":"base","texture":"new","particle":[{"name":"a","remove":true},
        {"name":"b","lifetime":8},{"name":"c","before":"b"}]})");
    auto layer = [](std::string_view name, RawNode* out) {
        if (name != "base") return false;
        *out = document(R"({"texture":"old","particle":[{"name":"a"},{"name":"b","size":1}]})");
        return true;
    };
    CHECK(ResolveLike(tree, "child", layer, &errors));
    CHECK(!tree["like"].Exists() && tree["texture"].text == "new");
    const auto& kinds = tree["particle"].items;
    CHECK(kinds.size() == 2 && kinds.front()["name"].text == "c" && kinds.back()["size"].number == 1);
    CHECK(kinds.back()["lifetime"].number == 8);
    auto missing = document(R"({"like":"absent"})");
    CHECK(!ResolveLike(missing, "child", layer, &errors));
    auto cycle = document(R"({"like":"ChIlD"})");
    CHECK(!ResolveLike(cycle, "child", layer, &errors));
    CHECK(errors.size() == 2);
}

EI_TEST_CASE(testEffectScopes, "Particle record expression widths and names belong to their declared scopes") {
    for (const char* json : {
        R"({"texture":"spark","emit":{"rate":"p.age"},"particle":[{"lifetime":1}]})",
        R"({"texture":"spark","emit":{"rate":"a.index"},"particle":[{"lifetime":1}]})",
        R"({"texture":"spark","vars":{"x":"unknown"},"particle":[{"lifetime":1}]})",
        R"({"texture":"spark","particle":[{"lifetime":1,"size":"p.velocity.w"}]})",
        R"({"texture":"spark","particle":[{"lifetime":1,"at":"missing"}]})"}) {
        Problems errors;
        CHECK(!Read(document(json),"bad",&errors) && !errors.empty());
    }
    Problems errors;
    RawNode node;
    CHECK(!Decode(R"({"vars":{"x":1e100}})", "bad", node, errors));
    CHECK(!Decode(R"({"x":1,"x":2})", "bad", node, errors));
    CHECK(!Decode(std::string(524289,' '), "bad", node, errors));
    errors.clear();
    auto record = Read(document(R"json({"texture":"spark","vars":{"zeta":"derived","derived":"vec3(1,2,3)"},
        "emit":{"rate":"zeta.z"},"particle":[{"name":"dust","lifetime":3}]})json"), "good", &errors);
    for (const auto& error : errors) std::printf("effect record: %s\n",error.c_str());
    CHECK(record && record->vars.size()==2 && record->vars[0].name=="zeta" && record->vars[0].width==3);
}

EI_TEST_CASE(testEffectQuota, "Particle state caps multiplicative anchor emission before queue allocation") {
    Problems errors;
    auto record = Read(document(R"({"texture":"spark","anchor":[{"name":"ring","count":4096}],
        "particle":[{"name":"spark","lifetime":3}],
        "stage":[{"name":"start","enter":[{"emit":4096,"kind":"spark","at":"ring"}]}]})"), "burst", &errors);
    for (const auto& error : errors) std::printf("effect record: %s\n",error.c_str());
    CHECK(record);
    if (!record) return;
    State state(record);
    IsaacRandom random(1);
    state.Create(random);
    state.Step(random);
    CHECK(state.ended && state.anchors.size()==4096 && !state.queue.empty() && state.queue.size()<=65536);
}

EI_TEST_CASE(testEffectMovement, "Data particles follow source or anchor, animate, die and emit at death") {
    Problems errors;
    auto r = Read(document(R"json({"texture":"test","frames":2,"emit":{"rate":2,"once":true},
        "anchor":[{"name":"pin","count":1,"position":{"tick":"vec3(age,0,0)"}}],
        "particle":[{"name":"local","when":"total == 0","space":"source","lifetime":2,
                     "velocity":"vec3(1,0,0)","frame":{"start":1,"delay":1,"mode":"loop"},
                     "on_death":[{"emit":1,"kind":"child"}]},
                    {"name":"pinpoint","space":"anchor","at":"pin","lifetime":8,
                     "frame":{"start":0,"delay":1,"mode":"die"}},
                    {"name":"child","lifetime":1}]})json"), "motion", &errors);
    for (const auto& error : errors) std::printf("effect record: %s\n",error.c_str());
    CHECK(r && errors.empty());
    if (!r) return;
    ParticleSource source(r, 1);
    auto& p = source.particles;
    CHECK(source.Tick({2,0,0}) && p.size()==2 && !source.emitting);
    if (p.size()!=2) return;
    const float pin = p[1].pos.x;
    CHECK(source.Tick({5,0,0}) && p.size()==2);
    CHECK(p[0].prevPos.x==2 && p[0].pos.x==6 && p[0].frame==0 && p[0].prevFrame==1);
    CHECK(p[1].pos.x==pin+4 && p[1].frame==1);
    CHECK(source.Tick({9,0,0}) && p.size()==3);
    if (p.size()!=3) return;
    CHECK(p[0].dead && p[1].dead && p[1].frame==1);
    CHECK(p[2].kind==2 && p[2].pos.x==6);
    CHECK(source.Tick({}) && p.size()==1 && p[0].dead);
    CHECK(!source.Tick({}) && p.empty());
}

EI_TEST_CASE(testEffectEmissionLimits, "Data particle attempts and live population are bounded") {
    Problems errors;
    auto r = Read(document(R"({"texture":"test","emit":{"rate":1e30,"spacing":0,"max":1000000000},
        "particle":[{"name":"drop","lifetime":5,"frame":{"start":1e30,"mode":"hold","delay":1}}]})"), "limits", &errors);
    for (const auto& error : errors) std::printf("effect record: %s\n",error.c_str());
    CHECK(r);
    if (!r) return;
    ParticleSource source(r, 2);
    CHECK(source.Tick({}) && source.particles.size()==16384);
    CHECK(source.Tick({}) && source.particles.size()==16384 && source.particles.front().frame==15);
}

EI_TEST_CASE(testEffectWorldInputs, "World particle values reach both seats and event deltas are bounded") {
    Problems errors;
    auto r=Read(document(R"({"texture":"test","inputs":{"gain":{"type":"float"},"offset":{"type":"vector"},
        "pulse":{"type":"event"}},"emit":{"rate":"gain"},"particle":[{"name":"p","lifetime":2}]})"),"world",&errors);
    CHECK(r && errors.empty());
    if (!r) return;
    ParticleSource host(r,1), guest(r,2);
    for (auto* seat : {&host,&guest}) {
        CHECK(seat->SetInput("gain",{2,0,0},false));
        CHECK(seat->SetInput("offset",{1,2,3},true));
        CHECK(!seat->SetInput("offset",{5,0,0},false));
        CHECK(!seat->SetInput("pulse",{},false) && !seat->FireEvent("gain"));
    }
    for (int i=1;i<=21;++i) CHECK(host.FireEvent("pulse")==i);
    CHECK(guest.FireEvent("pulse",21)==21);
    const int event=r->FindInput("pulse")->slot, offset=r->FindInput("offset")->slot;
    for (auto* seat : {&host,&guest}) {
        seat->Tick({});
        CHECK(seat->data.rate==2 && seat->data.inputs[offset+2]==3 && seat->data.inputs[event]==16);
        CHECK(seat->FireEvent("pulse",21)==21);
        seat->Tick({});
        CHECK(seat->data.inputs[event]==0);
        CHECK(seat->FireEvent("pulse",24)==24);
        seat->Tick({});
        CHECK(seat->data.inputs[event]==3);
    }
}

EI_TEST_CASE(testEffectSprites, "Data effect sprites keep atlas rows, per-source scaling and terrain sampling") {
    Problems errors;
    auto r=Read(document(R"json({"texture":"test","frames":64,"columns":8,"emit":{"spacing":0.1},
        "particle":[{"name":"p","position":"on_ground(origin,0.5)","lifetime":5,"frame":17}]})json"), "atlas", &errors);
    CHECK(r && errors.empty());
    if (!r) return;
    ParticleSource source(r,3);
    const float h=4;
    source.data.ground=[h](float x,float y){return h+x+y;};
    source.Resize(2);
    CHECK(source.Tick({1,0,0}) && source.particles.size()==5);
    std::vector<ei::fx::Particle> sprites;
    source.CopySprites(sprites);
    CHECK(sprites.size()==5 && sprites.front().size==2 && sprites.front().pos.z==5.5f);
    if (sprites.empty()) return;
    CHECK(sprites.front().prevFrame==17 && source.Cell(64)==source.Cell(0));
    const auto uv=source.Cell(17);
    CHECK(uv[0]==0.125f+1.f/512 && uv[3]==0.75f-1.f/512);
    source.Resize(1);
    CHECK(source.spacing==0.1f && source.size==1);
    source.particles.front().size=1e30f;
    source.CopySprites(sprites);
    CHECK(sprites.size()==4);
}

EI_TEST_CASE(testEffectLua, "Cosmetic Lua isolates sources, expires particles and contains failing hooks") {
    Problems errors;
    auto r = Read(document(R"({"texture":"test","inputs":{"pulse":{"type":"event"}},
        "emit":{"rate":2},"particle":[{"name":"p","lifetime":5}]})"),"test",&errors);
    CHECK(r);
    if (!r) return;
    ParticleSource a(r,1), b(r,2);
    {
        CosmeticLua vm([&](const std::string& msg){ errors.push_back(msg); });
        CHECK(vm.Load("ok",R"lua(
            assert(not (os or io or require or package or debug or dofile or loadfile or CreateObject))
            assert(math.random==nil and math.randomseed==nil and not load(string.dump(function()end)))
            local prev
            return {
                on_start=function(e)
                    if prev then assert(not pcall(function() prev:get("size") end)) end
                    prev=e
                    e.n=0
                    e:fire("pulse")
                    e:fire("pulse")
                end,
                on_event=function(e,name,n)
                    if name=="pulse" then e.n=e.n+n end
                end,
                on_tick=function(e,t) e.n=e.n+1 end,
                on_spawn=function(e,p,i)
                    p:set("size",e.n)
                    if i==1 then p:kill() end
                    e:effect("test",1,2,3)
                end
            })lua"));
        a.hooks=vm.Attach("ok");
        b.hooks=vm.Attach("ok");
        CHECK(a.hooks && b.hooks);
        CHECK(a.Tick({}) && a.particles.size()==1 && a.particles.front().size==3);
        CHECK(a.data.effects.size()==2 && a.data.effects.front().place.z==3);
        CHECK(a.Tick({}) && a.particles.back().size==4);
        CHECK(b.Tick({}) && b.particles.size()==1 && b.particles.front().size==3);
        CHECK(errors.empty() && vm.BudgetLeft()==1994);
        CHECK(vm.Load("stale",R"lua(local old
            return {on_spawn=function(e,p) if old then old:kill() end old=p end})lua"));
        a.hooks=vm.Attach("stale");
        a.Tick({});
        CHECK(errors.size()==1 && errors.back().find("own on_spawn")!=std::string::npos);
        CHECK(!vm.Attach("stale"));
        CHECK(!vm.Load("loop","while true do end"));
        CHECK(!vm.Load("nested","return coroutine.wrap(function() while true do end end)()"));
        CHECK(!vm.Load("memory","return string.rep('x', 70000000)"));
        CHECK(!vm.Load("binary",std::string(1,char(27))+"Lua"));
        CHECK(vm.Load("slow","return {on_tick=function() while true do end end}"));
        a.hooks=vm.Attach("slow");
        a.Tick({});
        CHECK(!vm.Attach("slow") && errors.size()==6);
        CHECK(b.Tick({}) && b.particles.back().size==4);
    }
    // A seat can discard its VM while its last particles are draining.
    CHECK(b.Tick({}) && b.particles.back().size==1);
}

EI_TEST_CASE(testEffectBudget, "Cosmetic Lua limits particle callbacks per client tick across sources") {
    Problems errors;
    auto r = Read(document(R"({"texture":"test","emit":{"max":3000,"rate":1200},
        "particle":[{"name":"p","lifetime":5}]})"),"test",&errors);
    CHECK(r);
    if (!r) return;
    CosmeticLua vm([&](const std::string& msg){ errors.push_back(msg); });
    CHECK(vm.Load("test","return {on_spawn=function(e,p) p:set('size',2) end}"));
    ParticleSource a(r,1), b(r,2);
    a.hooks=vm.Attach("test");
    b.hooks=vm.Attach("test");
    a.Tick({});
    b.Tick({});
    CHECK(vm.BudgetLeft()==0 && b.particles.size()==1200);
    if (b.particles.size()==1200) CHECK(b.particles[799].size==2 && b.particles[800].size==1);
    vm.NewTick();
    b.Tick({});
    CHECK(vm.BudgetLeft()==800 && errors.empty());
}

EI_TEST_CASE(testEffectShowcase, "EI-Rebuild Showcase runs six effects, inheritance, aura and original Lua hooks") {
    const char* dir = std::getenv("EI_REBUILD_EFFECT_RECORDS");
    if (!dir) return;
    Problems errors;
    auto load = [&](std::string_view name, RawNode* dest) {
        std::ifstream input(std::filesystem::path(dir)/(std::string(name)+".json"));
        if (!input) return false;
        return Decode(std::string(std::istreambuf_iterator<char>(input),{}),std::string(name),*dest,errors);
    };
    for (auto name : {"ChainSpark","ChainSparkCast","ChainSparkHit","ChainSparkShock","showcase_aura","showcase_hooks"}) {
        RawNode tree;
        CHECK(load(name,&tree) && ResolveLike(tree,name,load,&errors));
        auto record = Read(tree,name,&errors);
        for (const auto& error : errors) std::printf("effect record: %s\n",error.c_str());
        CHECK(record && errors.empty());
        if (!record) continue;
        ParticleSource source(record, 42, {10,20,1});
        source.attached = true;
        source.Spawned();
        auto& p = source.particles;
        source.Tick({10,20,1});
        if (record->name=="ChainSparkShock") {
            // chance(0.5) tests an integer in [0,99]. Pin a visible first tick for
            // the packaged probes and keep an ordinary miss as the control.
            CHECK(p.empty());
            ParticleSource visible(record, 15963, {10,20,1});
            visible.attached = true;
            visible.Spawned();
            CHECK(visible.Tick({10,20,1}));
            CHECK(visible.particles.size()==1);
            for (int tick=1;tick<6;++tick) visible.Tick({10,20,1});
            CHECK(visible.particles.size()>=2);
        }
        if (record->name=="ChainSpark") {
            CHECK(p.size()==2);
            if (p.size()!=2) continue;
            CHECK(p[0].kind==0 && p[0].color==0xffe8f4ff && p[1].kind==1);
            const auto spark = p[1];
            source.Tick({11,20,1});
            CHECK(p.size()==15 && p[0].pos.x==11 && p[0].prevPos.x==10);
            CHECK(p[1].pos.x==spark.pos.x+spark.velocity.x && p[1].size<spark.size);
            source.Stop();
            source.Tick({11,20,1});
            CHECK(p[0].dead && source.data.total==15);
            for (int tick=0;tick<14;++tick) source.Tick({11,20,1});
            CHECK(p.empty());
        } else if (record->name=="ChainSparkHit") {
            CHECK(p.size()==25 && p.front().kind==0 && p.back().kind==1 && !source.emitting);
            source.Tick({11,20,1});
            CHECK(p.size()==25 && p.front().pos.x==11 && p.front().size<p.front().prevSize);
            ParticleSource freeSource(record, 42);
            CHECK(!freeSource.Tick({}) && freeSource.particles.empty());
        } else if (record->name=="showcase_aura") {
            CHECK(source.data.Fire("pulse"));
            source.Tick({10,20,1});
            int sparks[3]{};
            for (const auto& particle : p) if (particle.kind==2 && particle.state>=0 && particle.state<3)
                ++sparks[particle.state];
            CHECK(sparks[0]==8 && sparks[1]==8 && sparks[2]==8);
            for (int tick=0;tick<20;++tick) source.Tick({10,20,1});
            CHECK(source.data.SetValue("charge",1));
            source.Tick({10,20,1});
            int burst=0;
            for (const auto& particle : p) if (particle.kind==2) ++burst;
            CHECK(burst==36);
        } else {
            for (int tick=0;tick<100;++tick) source.Tick({10,20,1});
            CHECK(source.data.total>0 && int(p.size())<=record->maxParticles);
        }
        State state(record);
        IsaacRandom random(42);
        state.Create(random);
        state.Step(random);
        if (record->name=="ChainSparkCast") {
            CHECK(record->texture=="chainspark" && record->attach==Attach::AttachedOnly);
            CHECK(tree["vars"]["picks"].number==6 && state.rate==20);
            bool spark=false;
            for (const auto& kind : record->particles) if (kind.name=="spark") {
                spark=true;
                CHECK(!kind.frameTick.Empty() && kind.frameStart.Run({})==14);
                CHECK(kind.rgb==0xa0d8ff);
            }
            CHECK(spark);
        }
        if (record->name=="showcase_hooks") {
            CHECK(record->script=="showcase_hooks.lua");
            const char* showcase = std::getenv("EI_REBUILD_SHOWCASE");
            CHECK(showcase);
            if (!showcase) continue;
            std::ifstream input(std::filesystem::path(showcase)/"Res"/"effects"/record->script);
            CosmeticLua vm([&](const std::string& msg){ errors.push_back(msg); std::printf("%s\\n",msg.c_str()); });
            CHECK(input && vm.Load(record->script,std::string(std::istreambuf_iterator<char>(input),{})));
            ParticleSource spiral(record,42);
            spiral.hooks = vm.Attach(record->script);
            CHECK(spiral.hooks && spiral.Tick({}) && spiral.data.rate==17);
            int flames=0;
            for (const auto& particle : spiral.particles) if (particle.kind==0) {
                ++flames;
                CHECK(particle.pos.z==0.1f && (particle.color&0xffffff)==0xffaa32);
            }
            CHECK(flames>0);
            CHECK(spiral.data.Fire("pulse"));
            vm.NewTick();
            spiral.Tick({});
            CHECK(spiral.data.stage==1 && spiral.data.rate==24 && spiral.particles.size()==71);
            if (spiral.particles.size()==71) {
                const auto ember=spiral.particles[17];
                CHECK(ember.kind==1 && spiral.data.Fire("calm"));
                vm.NewTick();
                spiral.Tick({});
                CHECK(spiral.data.stage==0 && spiral.particles[17].pos.z==ember.pos.z+0.01f);
            }
            CHECK(errors.empty());
        }
        if (record->name!="showcase_aura") continue;
        CHECK(state.anchors.size()==3 && state.stage==0);
        CHECK(!state.SetEnum("mode","missing") && state.SetEnum("mode","storm"));
        CHECK(!state.Fire("charge") && state.Fire("pulse"));
        state.Step(random);
        CHECK(state.queue.size()==24);
        for (int i=0;i<20;++i) state.Step(random);
        CHECK(state.stage==1 && state.rate==10);
        CHECK(state.SetValue("charge",1));
        state.Step(random);
        CHECK(state.stage==2 && state.queue.size()==36);
    }
}
} // namespace
