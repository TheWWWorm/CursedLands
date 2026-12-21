#include "../EIFormats_missionlua.h"
#include "../EIFormats_spellcast.h"
#include "../EIFormats_scenery.h"
#include "../EIFormats_nav.h"
#include "ei_test.h"
#include <cstdlib>
#include <fstream>
#include <map>
#define LUA_USE_C89
namespace ei::missionlua {
#include "../../ThirdParty/lua-5.3.6/lua.h"
#include "../../ThirdParty/lua-5.3.6/lauxlib.h"
#include "../../ThirdParty/lua-5.3.6/lualib.h"
}
#undef LUA_USE_C89

EI_TEST_CASE(testMissionLuaSandbox, "Mission Lua agrees with EI-Rebuild sandbox on iteration and text loading") {
	using namespace ei::missionlua;
	const char *probe = R"lua(
        assert(_VERSION=="Lua 5.3" and _G._G==_G and not math.random and not math.randomseed)
        assert(not io and not os and not debug and not package and not loadfile and not dofile and not require)
        local t={a=1,b=2}
        local it,state,key=pairs(t)
        assert(select("#",pairs(t))==3 and state==t and key==nil and it(state)=="a")
        t.b=nil
        t.c=3
        local k,v=it(state)
        assert(k=="b" and v==nil and select("#",it(state))==1)
        local mt={__index={x=4},__pairs=function(self) return next,{item=self.x},nil end}
        local obj=setmetatable({},mt)
        assert(getmetatable(obj)==mt and next(obj)==nil)
        for name,value in pairs(obj) do assert(name=="item" and value==4) seen=value end
        assert(seen==4)
        local keys={}
        for name in pairs({[obj]=1,[true]=2,[3]=3}) do keys[#keys+1]=name end
        assert(keys[1]==3 and keys[2]==true and keys[3]==obj)
        local chunks={"return ","answer"}
        local f=assert(load(function() return table.remove(chunks,1) end,"reader","b",{answer=42}))
        assert(f()==42 and assert(load("return _G"))()==_G)
        assert(assert(load("return _ENV",nil,"t",nil))()==nil)
        assert(assert(load("return _ENV",nil,"t",false))()==false)
        assert(not load(string.dump(f),nil,"b"))
        local ok,err=coroutine.resume(coroutine.create(function() error("expected") end))
        assert(not ok and err:find("expected"))
        libraries=""
        for _,lib in ipairs({string,table,math,utf8,coroutine}) do
            for name,value in pairs(lib) do libraries=libraries..name.."="..type(value).."," end
            libraries=libraries.."|"
        end
    )lua";
	Runtime vm([](const auto &,const auto &){return Value();}, [](const auto &){});
	// Execute the reference wrappers on the same base VM when the upstream fixture is available.
	if (const char *root=std::getenv("EI_REBUILD_SHOWCASE"); root && *root) {
		std::ifstream file(std::string(root)+"/../../src/engine/core/lua_sandbox.cpp");
		std::string src((std::istreambuf_iterator<char>(file)), {});
		auto first=src.find("R\"lua("), last=src.find(")lua\"");
		if (first==std::string::npos || last==std::string::npos || last<=first+6) {
			CHECK(false);
			return;
		}
		auto ref=std::unique_ptr<lua_State, decltype(&lua_close)>(luaL_newstate(), lua_close);
		auto L=ref.get();
		for (luaL_Reg lib : {luaL_Reg{"_G",luaopen_base},{"coroutine",luaopen_coroutine},
				{"math",luaopen_math},{"string",luaopen_string},{"table",luaopen_table},{"utf8",luaopen_utf8}}) {
			luaL_requiref(L,lib.name,lib.func,1);
			lua_pop(L,1);
		}
		CHECK(luaL_dostring(L,"math.random=nil math.randomseed=nil dofile=nil loadfile=nil")==LUA_OK);
		CHECK(luaL_dostring(L,src.substr(first+6,last-first-6).c_str())==LUA_OK);
		lua_setglobal(L,"load");
		lua_setglobal(L,"pairs");
		CHECK(luaL_dostring(L,probe)==LUA_OK);
		lua_getglobal(L,"libraries");
		CHECK(vm.load("sandbox",probe));
		CHECK(vm.global("libraries").str==lua_tostring(L,-1));
	} else {
		CHECK(vm.load("sandbox",probe));
	}
	CHECK(vm.load("bounds",R"(
        assert(getmetatable("")==nil and getmetatable(NewGroup())==nil)
        assert(not pcall(setmetatable,{},{__gc=function() end}))
        local piece=string.rep(" ",524288)
        local n=0
        local f,err=load(function()
            n=n+1
            if n<=2 then return piece elseif n==3 then return "return 1" end
        end)
        assert(not f and err:find("too large"))
        local code=string.dump(function() end)
        assert(not load(function() return code end,"binary","bt"))
        setmetatable(_G,{__index=function() error("outside protected call") end})
        WorldScript=function() end
    )"));
	CHECK(vm.global("missing").str.empty());
}

EI_TEST_CASE(testMissionLuaResume, "Mission Lua replays saved closures, shared cycles and suspended iterators") {
	using namespace ei::missionlua;
	int writes=0, prints=0;
	Dispatch call=[&](const std::string &name,const auto &args) {
		if (name=="GSSetVar") {
			++writes;
			CHECK(args.back().num==writes);
		}
		return Value();
	};
	Diagnostic report=[&](const std::string &msg){CHECK(msg=="once"); ++prints;};
	Runtime vm(call,report);
	CHECK(vm.load("zone",R"(
        local shared=setmetatable({},{__index={increment=1}})
        shared.self=shared
        local function reward(t)
            assert(t==shared and t.self==t)
            t.value=(t.value or 0)+t.increment
            SetGameVar(0,"reward",t.value)
        end
        function WorldScript()
            print("once")
            for k,t in pairs({b=shared,a=shared}) do
                reward(t)
                order=(order or "")..k
                Sleep(2)
            end
        end
    )"));
	CHECK(vm.tick() && writes==1 && prints==1);
	auto save=vm.checkpoint();
	Runtime loaded(call,report);
	CHECK(loaded.load("zone","function WorldScript() error('changed source') end"));
	CHECK(loaded.restore(save) && loaded.restore(save) && writes==1 && prints==1);
	CHECK(loaded.tick() && writes==1 && loaded.tick() && writes==2);
	CHECK(loaded.global("order").str=="ab");
	CHECK(loaded.restore(loaded.checkpoint()) && loaded.tick() && writes==2 && prints==1);
}

EI_TEST_CASE(testMissionLuaLoopArguments, "Mission Lua group loops check arguments and run each body at tick one") {
	using namespace ei::missionlua;
	int errors=0;
	Runtime vm([](const std::string& name,const std::vector<Value>&) {
		return name=="~heroes" ? Value::groupOf({42,27,35}) : Value();
	},[&](const std::string& msg){++errors; std::printf("group loop: %s\n",msg.c_str());});
	CHECK(vm.load("loop",R"(
		GlobalVars{Heroes="group",it="object"}
		function WorldScript()
			local empty=NewGroup()
			local function noop() end
			assert(not pcall(ForEachIf,empty,1,false))
			assert(not pcall(ForEach,empty,noop,0))
			assert(not pcall(ForEachIf,empty,true,noop))
			assert(not pcall(ForEachIf,"Heroes",empty,1,noop))
			assert(not pcall(ForEachIf,Heroes,noop,noop))
			assert(not pcall(Any,empty,false))
			assert(not pcall(Every,Heroes,function() return "yes" end))
			assert(not pcall(Sum,empty,1,2))
			WaitSegment(3)
			order=""
			ForEachIf("it",Heroes,function(o)
				assert(it==o)
				if o==Heroes[2] then return 0 end
				return true
			end,function(o)
				order=order..tostring(o)
				WaitSegment(2)
				error("a waiting member resumed")
			end)
			assert(it==Heroes[1] and Sum(Heroes,function(o) return o~=Heroes[2] end)==2)
			WaitSegment(4)
			done=1
		end
	)"));
	CHECK(vm.tick() && vm.tick() && vm.tick());
	CHECK(vm.global("order").str=="object 42object 27" && errors==0);
	CHECK(vm.restore(vm.checkpoint()) && vm.tick());
	CHECK(vm.global("done").num==1 && errors==0);
}

EI_TEST_CASE(testMissionLuaGroups, "Mission Lua keeps groups in ID order across host results, mutations and saves") {
	using namespace ei::missionlua;
	Dispatch call=[](const std::string &name,const std::vector<Value> &args) {
		if (name=="GetObject") return Value::object(int(args.at(0).num));
		if (name=="~heroes") return Value::groupOf({42,27,42,0});
		return Value();
	};
	int errors=0;
	Runtime vm(call,[&](const std::string &){++errors;});
	CHECK(vm.load("groups",R"(
        GlobalVars{Heroes="group"}
        function Incoming(g) incoming=g end
        function WorldScript()
            local a,b,c=GetObject(27),GetObject(42),GetObject(35)
            assert(#Heroes==2 and Heroes[1]==a and Heroes[2]==b)
            assert(not rawequal(Heroes[1],Heroes[1]) and Heroes[0]==nil and Heroes[3]==nil)
            assert(tostring(Heroes)=="group of 2" and not pcall(CopyGroup,42))
            local group=NewGroup()
            AddObject(group,b) AddObject(group,a) AddObject(group,c)
            AddObject(group,c) AddObject(group,nil)
            assert(#group==3 and group[1]==a and group[2]==c and group[3]==b)
            snapshot=CopyGroup(group)
            RemoveObject(group,c)
            assert(GroupHas(group,c)==0 and GroupHas(snapshot,c)==1)
            Sleep(1)
            order=""
            ForEach(group,function(o) order=order..tostring(o) end)
        end
    )"));
	CHECK(vm.event("Incoming",{Value::groupOf({42,27,42})}));
	CHECK(vm.tick() && errors==0);
	CHECK(vm.global("incoming").group==std::vector<int64_t>({27,42}));
	CHECK(vm.global("snapshot").group==std::vector<int64_t>({27,35,42}));
	CHECK(vm.restore(vm.checkpoint()) && vm.tick() && errors==0);
	CHECK(vm.global("order").str=="object 42object 27");
}

EI_TEST_CASE(testMissionLua, "Mission Lua restores suspended rules without repeating game actions") {
	using namespace ei::missionlua;
	int writes = 0;
	std::vector<std::string> errors;
	Dispatch call = [&](const std::string &key, const std::vector<Value> &args) {
		if (key == "GSSetVar")
			++writes;
		if (key == "GetObject")
			return Value::object(int(args.at(0).num));
		return Value::number(0);
	};
	Diagnostic report = [&](const std::string &message) { errors.push_back(message); };
	Runtime live(call, report);
	// Saves from the insertion-order runtime must replay the same counter and action order.
	CHECK(live.restore("EIM1"));
	CHECK(live.load("zone1", R"(
        GlobalVars{count="float", members="group", visitor="object", order="string"}
        Next=Script{{action=function() KillScript() order=order.."N" end}}
        Watch=Script{
          {condition=function() return 0 end,action=function() order="wrong" end},
          {action=function(x)
           KillScript()
           local n = x + 1
           SetGameVar(0,"first",n)
           Next()
           Sleep(2)
           count=n+1
           SetGameVar(0,"second",count)
        end}}
        function WorldScript()
            AddObject(members,GetObject(42))
            AddObject(members,GetObject(27))
            ForEach("visitor",members,function(o)
                order=order..(o==GetObject(42) and "A" or "B")
                Sleep(2)
                order="wrong"
            end)
            Watch(#members)
        end
    )"));
	CHECK(live.tick() && writes == 1);
	CHECK(live.global("order").str == "BA");
	auto data = live.checkpoint();
	Runtime loaded(call, report);
	CHECK(loaded.restore(data) && writes == 1);
	CHECK(loaded.tick() && writes == 1);
	CHECK(loaded.global("order").str == "BAN");
	CHECK(loaded.tick() && writes == 2);
	CHECK(loaded.global("count").num == 4);
	CHECK(loaded.global("visitor").obj == 42);
	CHECK(loaded.global("members").group == std::vector<int64_t>({42, 27}));
	CHECK(!loaded.restore(data.substr(0, data.size() - 1)));
	CHECK(loaded.reset() && loaded.tick() && writes == 3);
	CHECK(errors.empty());
}

EI_TEST_CASE(testMissionLuaLongSave, "Mission Lua keeps 120000 live ticks across twelve fresh restores") {
	using namespace ei::missionlua;
	int reads=0, writes=0, prints=0;
	Dispatch call=[&](const std::string &name,const auto &args) {
		if (name=="GSGetVar") return Value::number(1+(reads++/10000)%3);
		CHECK(name=="GSSetVar");
		++writes;
		CHECK(args.back().num==writes);
		return Value();
	};
	Diagnostic report=[&](const std::string &msg){ CHECK(msg=="reward"); ++prints; };
	auto vm=std::make_unique<Runtime>(call,report);
	CHECK(vm->load("long",R"(
		local state={n=0}
		state.self=state
		total=0
		function WorldScript()
		    local alias=state
		    while true do
		        assert(alias.self==state)
		        alias.n=alias.n+1
		        total=total+GetGameVar(0,"step")
		        if alias.n%1000==1 then
		            SetGameVar(0,"reward",(alias.n-1)/1000+1)
		            print("reward")
		        end
		        Sleep(1)
		    end
		end
	)"));
	int total=0;
	for (int generation=1; generation<=12; ++generation) {
		for (int tick=0; tick<10000; ++tick) CHECK(vm->tick());
		total+=10000*(1+(generation-1)%3);
		auto save=vm->checkpoint();
		CHECK(!save.empty() && save.size()<16384);
		vm=std::make_unique<Runtime>(call,report);
		CHECK(vm->restore(save));
		CHECK(vm->checkpoint()==save);
		CHECK(vm->global("total").num==total);
		CHECK(reads==generation*10000 && writes==generation*10 && prints==writes);
		if (generation==12) {
			save.pop_back();
			CHECK(!vm->restore(save));
			CHECK(vm->global("total").num==240000);
		}
	}
	CHECK(vm->tick() && vm->global("total").num==240001);
	CHECK(reads==120001 && writes==121 && prints==121);
}

EI_TEST_CASE(testMissionLuaPolling, "Polling mission saves retain every tick with one repeated host observation") {
	using namespace ei::missionlua;
	int reads=0;
	Dispatch call=[&](const auto&, const auto&){ ++reads; return Value::number(2); };
	Diagnostic report=[](const auto&){ CHECK(false); };
	Runtime live(call,report);
	CHECK(live.load("watch",R"(
		counter=0
		function WorldScript()
		    while true do
		        counter=counter+GetGameVar(0,"value")
		        Sleep(1)
		    end
		end
	)"));
	for (int i=0; i<10000; ++i) CHECK(live.tick());
	CHECK(reads==10000);
	auto data=live.checkpoint();
	CHECK(data.size()<512);
	Runtime restored(call,report);
	CHECK(restored.restore(data));
	CHECK(reads==10000 && restored.global("counter").num==20000);
	CHECK(restored.tick() && reads==10001 && restored.global("counter").num==20002);
}

EI_TEST_CASE(testMissionFloatStrings, "Mission Lua reads numeric prefixes and rounds text operands to float32") {
	using namespace ei::missionlua;
	Runtime runtime([](const auto&, const auto&){ return Value(); }, [](const auto&){ CHECK(false); });
	CHECK(runtime.load("numbers", R"(
        assert(FloatToString(16777217,0)=="16777216","float32 before formatting")
        assert(FloatToString(100,0)=="1" and FloatToString(1.25)=="1.25")
        assert(StringToFloat("16777217")==16777216,"float32 after parsing")
        assert(StringToFloat("  -0x1.8p+1abc")==-3 and StringToFloat("+0X.A")==0.625)
        assert(StringToFloat("2.e2")==200 and StringToFloat("+.5e+1 units")==5)
        assert(StringToFloat("--3")==0 and StringToFloat("+-1")==0 and StringToFloat("foo")==0)
        assert(StringToFloat("1e-100")==0 and StringToFloat("1e60")==math.huge)
        assert(StringMid("abc",1.999999999,1)=="b")
    )"));
}

EI_TEST_CASE(testMissionLuaIsolation, "Mission Lua is text only, deterministic and bounded") {
	using namespace ei::missionlua;
	Dispatch call = [](const auto &, const auto &) { return Value(); };
	std::vector<std::string> errors;
	Diagnostic report = [&](const std::string &message) { errors.push_back(message); };
	Runtime safe(call, report);
	CHECK(safe.load("test", R"(
        assert(not io and not os and not debug and not package and not loadfile and not require)
        assert(StringLength("Кёльн")==5 and StringMid("Кёльн",-2,0)=="ьн")
        assert(StringUpper("гёте ä")=="ГЁТЕ Ä" and StringLower("Ü")=="ü")
        assert(FloatToString(1.25)=="1.25" and StringToFloat("-12.5 apples")==-12.5)
        _OnBriefingComplete=Script{{action=function(p,s) KillScript() flag=s end}}
        trace=""
        for k,v in pairs({b=4,[false]=5,[2]=2,a=3,[1]=1,[true]=6}) do trace=trace..v end
    )"));
	CHECK(safe.event("#OnBriefingComplete", {Value::number(0),Value::string("done")}));
	CHECK(safe.tick() && safe.global("flag").str=="done");
	CHECK(safe.global("trace").str == "123456");
	CHECK(errors.empty());
	Runtime binary(call, report);
	CHECK(!binary.load("bad", "\x1bLua"));
	Runtime bounded(call, report);
	CHECK(bounded.load("loop", "function WorldScript() while true do end end"));
	CHECK(!bounded.tick());
	CHECK(bounded.checkpoint().empty() && !bounded.tick());
	Runtime matching(call, report);
	CHECK(matching.load("pattern", "function WorldScript() string.match(string.rep('a',5000),'a*a*a*b') end"));
	CHECK(!matching.tick());
	CHECK(!errors.empty());
}

EI_TEST_CASE(testSpellAim, "Spell Lua aims above the quantized surface including shallow and deep water") {
	ei::nav::CellSource s;
	s.quadsX=s.quadsY=16;
	s.vertexWidth=17;
	s.maxAltitude=51.1;
	s.heights.assign(17*17,2.f);
	s.costOf.fill(2);
	s.ground.assign(256,0);
	ei::nav::Grid grid;
	for (float level : {0.f,3.f,15.f}) {
		s.water.assign(256,level);
		CHECK(grid.build(s,{},1));
		CHECK(std::abs(ei::spells::scriptAimHeight(&grid,4,4)-std::clamp(level,2.f,8.3f)-.3f)<.001f);
		CHECK(ei::spells::scriptGround(&grid,4,4,false)==2.f);
		CHECK(ei::spells::scriptAimHeight(&grid,-2,4)==.3f);
		using ei::spells::scriptUnitHeight;
		CHECK(std::abs(scriptUnitHeight(&grid,{4,4,5},1,0,false,true)-std::clamp(level,2.f,8.3f)-6.8f)<.001f);
		CHECK(std::abs(scriptUnitHeight(&grid,{4,4,5},1,1,false,false)-3.26f)<.001f);
		CHECK(std::abs(scriptUnitHeight(&grid,{4,4,5},1,0,true,false)-2.36f)<.001f);
	}
}

EI_TEST_CASE(testMissionUnitSearch, "Mission nearest prefers first sector result on XY ties and filters living text IDs") {
	using ei::spells::MissionUnitSearch;
	MissionUnitSearch nearest(5,5,5,1);
	nearest.add(5,8,9,true,10); // on the boundary
	nearest.add(2,4,5,true,11);
	nearest.add(3,5,6,false,12);
	CHECK(nearest.nearest()==3);
	CHECK(nearest.search.matches.size()==2);
	MissionUnitSearch living(5,5,5,4);
	living.add(999999999,5,5,true,1);
	living.add(1000000000,5,5,false,2);
	living.add(1000000001,6,6,true,3);
	CHECK(living.nearest()==1000000001 && living.search.matches.size()==1);
	MissionUnitSearch other(5,5,5,2);
	other.add(1000000000,5,5,true,1);
	CHECK(!other.nearest() && other.search.ids().empty());
}

EI_TEST_CASE(testSpellSectorSearch, "Spell Lua follows sector arrival order and strict ground radius with XYZ sorting") {
	using namespace ei;
	using spells::ScriptSearch;
	const auto& spiral=ScriptSearch::sectors();
	std::array<unsigned,spells::SearchSectors::count> offsets{};
	for (unsigned i=0; i<offsets.size(); ++i) offsets[spiral.rank[i]]=i;
	uint32_t hash=0;
	for (auto i:offsets) hash=hash*31+i;
	CHECK(hash==2041691314u && spiral.limit(0)==9 && spiral.limit(32)==21 && spiral.limit(33)==25);
	CHECK(ScriptSearch::sideAllows(false,false,true,false));
	CHECK(!ScriptSearch::sideAllows(false,false,false,true));
	CHECK(ScriptSearch::sideAllows(true,false,false,true));
	CHECK(!ScriptSearch::sideAllows(true,true,true,true));
	ScriptSearch wall({15,15,0},5,false,{0,4,0});
	CHECK(wall.sectorOf({15.5f,18,8})>=0 && wall.sectorOf({15.51f,18,0})<0);
	CHECK(wall.sectorOf({15,20,0})<0);
	ScriptSearch near({15,15,0},5,false);
	ScriptSearch map({15,15,0},5,true);
	nav::Grid grid;
	nav::UnitInit init;
	init.pos={15,15};
	int a=grid.addUnit(init), b=grid.addUnit(init);
	const auto first=grid.unit(a).sectorEntry;
	grid.setUnitPos(a,{10,15});
	CHECK(grid.unit(a).sectorEntry==first);
	grid.setUnitPos(a,{18,15});
	grid.setUnitPos(a,{15,15});
	CHECK(grid.unit(a).sectorEntry>grid.unit(b).sectorEntry);
	for (auto* search : {&near,&map}) {
		auto include=[&](int id, Vec3 point, uint64_t arrival) {
			int sector=search->sectorOf(point);
			if (sector>=0) search->add(id,point,sector,arrival);
		};
		include(3,{15,15,4},grid.unit(a).sectorEntry);
		include(2,{14,15,0},grid.unit(b).sectorEntry);
		include(1,{16,15,0},1);
		include(4,{18,19,0},2);
	}
	CHECK(near.ids()==std::vector<int64_t>({1,2,3}));
	CHECK(map.ids()==std::vector<int64_t>({1,3,2}));
}

EI_TEST_CASE(testSpellSearchLua, "Spell Lua passes FindUnits filters and uses raw exclusion IDs") {
	using namespace ei::missionlua;
	int searches = 0, errors = 0;
	Runtime vm([&](const std::string &key, const std::vector<Value> &args) {
		if (key=="GetObjectID") return Value::number(float(args[0].obj));
		if (key=="~spell.FindUnits") {
			++searches;
			CHECK(args.size()==18);
			if (args.size()==18) {
				CHECK(args[10].num==1);
				if (searches==1) {
					CHECK(args[6].num==0 && args[7].num==1 && args[11].num==1 && args[12].num==1);
					CHECK(args[13].num==1 && !args[14].obj && args[15].num==3 && args[16].num==4);
				} else CHECK(!args[11].num && !args[12].num && !args[13].num);
			}
			return Value::groupOf({42,7});
		}
		return Value{};
	},[&](const std::string &){++errors;});
	CHECK(vm.loadSpell("query",R"(
        return {OnCast=function(c)
            assert(not pcall(c.FindUnits,c,nil,5))
            assert(not pcall(c.FindUnits,c,c.target,5,false))
            local omit=setmetatable({[7]=true},{__index=function() return true end})
            local units=c:FindUnits(c.target,5,{friends=true,alive=0,area=true,unsorted=true,
                                               along={x=3,y=4},exclude=omit})
            assert(#units==1 and units[1]==c.target)
            assert(#c:FindUnits(c.target,5,{allies=true})==2)
            c:Finish()
        end}
    )"));
	CHECK(vm.spell("cast",{Value::string("query"),Value::number(1),Value{},Value::object(42),
		Value::number(1),Value::number(0)}));
	CHECK(searches==2 && !errors);
	CHECK(vm.restore(vm.checkpoint()) && searches==2 && !errors);
}

EI_TEST_CASE(testCastInputs, "Spell input values and events preserve types and replay exactly once") {
    using namespace ei::missionlua;
    auto n=Value::number;
    int sets=0, events=0, moves=0, errors=0;
    Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
        if (key=="~spell.Effect") return n(87);
        if (key=="~spell.End") return Value{};
        CHECK(a.at(1).num==87);
        if (key=="~spell.SetInput") {
            ++sets;
            if (sets==1) CHECK(a.size()==4 && a[2].str=="mode" && a[3].str=="storm");
            if (sets==2) CHECK(a.size()==4 && a[3].num==1);
            if (sets==3) CHECK(a.size()==6 && a[3].num==1 && a[4].num==2 && a[5].num==3);
        } else if (key=="~spell.Fire") {
            ++events;
            CHECK(a.size()==3 && a[2].str=="pulse");
        } else {
            CHECK(key=="~spell.SetVelocity" && a.size()==5 && a[2].num==3 && a[4].num==1);
            ++moves;
        }
        return n(1);
    },[&](const std::string& msg){++errors; std::printf("cast inputs: %s\n",msg.c_str());});
    CHECK(vm.loadSpell("test",R"(
        return {OnCast=function(c)
            local h=c:Effect("Aura",{lifetime=2})
            assert(c:SetInput(h,"mode","storm") and c:SetInput(h,"toggle",true))
            assert(c:SetInput(h,"offset",{x=1,y=2,z=3}))
            assert(not pcall(c.SetInput,c,h,"toggle",nil))
            assert(not c:Fire(123,"pulse") and not c:SetVelocity(123,{1,2,3}))
            c:After(1,"Go",h)
        end,Go=function(c,h)
            assert(c:Fire(h,"pulse") and c:SetVelocity(h,{3,2,1}))
        end}
    )"));
    CHECK(vm.spell("cast",{Value::string("test"),n(1),Value::object(41),Value::object(42),n(4),n(0)}));
    CHECK(vm.restore(vm.checkpoint()) && sets==3 && !errors);
    CHECK(vm.spell("step",{n(1)}));
    CHECK(vm.restore(vm.checkpoint()) && sets==3 && events==1 && moves==1 && !errors);
}

EI_TEST_CASE(testSpellReveal, "Reveal passes only the chosen unit once per tick across replay") {
    using namespace ei::missionlua;
    auto n=Value::number;
    int reveals=0, ends=0, errors=0;
    Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
        if(key=="~spell.Reveal") {
            ++reveals;
            CHECK(a.size()==2 && a[0].num==1 && a[1].obj==42);
        } else { CHECK(key=="~spell.End"); ++ends; }
        return Value{};
    },[&](const std::string&){++errors;});
    CHECK(vm.loadSpell("test",R"(
        return {OnCast=function(c)
            c:Reveal(nil)
            c:Reveal(c.target)
            c:After(1,"Again",c.target)
        end,Again=function(c,u)
            c:Reveal(u)
        end}
    )"));
    CHECK(vm.spell("cast",{Value::string("test"),n(1),Value::object(41),Value::object(42),n(4),n(0),n(1),n(0),n(3)}));
    CHECK(vm.restore(vm.checkpoint()) && reveals==1 && !ends);
    CHECK(vm.spell("step",{n(1)}));
    CHECK(vm.restore(vm.checkpoint()) && reveals==2 && ends==1 && !errors);
}

EI_TEST_CASE(testSpellVelocityOwnership, "Steered shot handles support SetVelocity until release") {
    using namespace ei::missionlua;
    auto n=Value::number;
    int creates=0, controls=0, ends=0, errors=0;
    Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
        if(key=="~spell.Missile") {
            CHECK(a.size()==14 && a[13].str=="magic/lightning/start.wav");
            return n(90+ ++creates);
        }
        if(key=="~spell.SetVelocity") {
            ++controls;
            CHECK(a.size()==5 && a[1].num==91 && a[2].num==2 && a[3].num==3 && a[4].num==4);
            return n(1);
        }
        if(key=="~spell.Release") { CHECK(a.at(1).num==91); return n(1); }
        CHECK(key=="~spell.End");
        ++ends;
        return Value{};
    },[&](const std::string&){++errors;});
    CHECK(vm.loadSpell("test",R"(
        return {OnCast=function(c)
            local h=c:Missile{to=c.target,sound="magic/lightning/start.wav"}
            assert(c:SetVelocity(h,{2,3,4}) and not c:SetVelocity(h+1,{2,3,4}))
            c:After(1,"Drop",h)
        end,Drop=function(c,h)
            assert(c:SetVelocity(h,{2,3,4}) and c:Release(h))
            assert(not c:SetVelocity(h,{2,3,4}))
        end}
    )"));
    CHECK(vm.spell("cast",{Value::string("test"),n(1),Value::object(41),Value::object(42),n(4),n(0),n(1),n(0),n(3)}));
    CHECK(vm.restore(vm.checkpoint()) && creates==1 && controls==1 && !ends);
    CHECK(vm.spell("step",{n(1)}));
    CHECK(vm.restore(vm.checkpoint()) && controls==2 && ends==1 && !errors);
}

EI_TEST_CASE(testSpellVision, "Vision seer and observer, expiry, checkpoint and release") {
    using namespace ei::missionlua;
    auto n=Value::number;
    int creates=0, releases=0, ends=0, errors=0;
    Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
        if(key=="~spell.Vision") {
            ++creates;
            CHECK(a.size()==4 && a[1].obj==42 && a[2].obj==41 && a[3].num==creates-1);
            return n(90+creates);
        }
        if(key=="~spell.Release") { CHECK(a.at(1).num==91); ++releases; return n(1); }
        CHECK(key=="~spell.End");
        ++ends;
        return Value{};
    },[&](const std::string&){++errors;});
    CHECK(vm.loadSpell("test",R"(
        return {OnCast=function(c)
            assert(not pcall(c.Vision,c,nil,c.caster))
            c.data.long=c:Vision(c.target,c.caster)
            c.data.short=c:Vision(c.target,c.caster,{lifetime=1})
            c:After(1,"Drop")
        end,Drop=function(c)
            assert(not c:Release(c.data.short))
            assert(c:Release(c.data.long) and not c:Release(c.data.long))
        end}
    )"));
    CHECK(vm.spell("cast",{Value::string("test"),n(1),Value::object(41),Value::object(42),n(4),n(0),n(1),n(0),n(3)}));
    CHECK(vm.restore(vm.checkpoint()) && creates==2 && !ends);
    CHECK(vm.spell("step",{n(1)}));
    CHECK(vm.restore(vm.checkpoint()) && releases==1 && ends==1 && !errors);
}

EI_TEST_CASE(testSpellLoopHandles, "SoundLoop list, velocity, expiry, checkpoint and release") {
    using namespace ei::missionlua;
    auto n=Value::number;
    int creates=0, sounds=0, releases=0, ends=0, errors=0;
    Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
        if(key=="~spell.SoundLoop") {
            ++creates;
            if(creates==1) {
                CHECK(a.size()==14 && a[1].obj==41 && a[5].str=="intro" && a[6].num==4 && a[7].num==12);
                CHECK(a[8].num==1 && a[9].num==2 && a[10].num==3 && a[11].num==30);
                CHECK(a[12].str=="one" && a[13].str=="two");
            } else CHECK(a.size()==13 && a[5].str.empty() && a[6].num==10 && a[7].num==50 && a[11].num==1);
            return n(90+creates);
        }
        if(key=="~spell.Sound") {
            ++sounds;
            CHECK(a.size()==11 && a[6].num==10 && a[7].num==50 && a[10].num==2);
            return Value{};
        }
        if(key=="~spell.Release") { CHECK(a.at(1).num==91); ++releases; return n(1); }
        CHECK(key=="~spell.End");
        ++ends;
        return Value{};
    },[&](const std::string&){++errors;});
    CHECK(vm.loadSpell("test",R"(
        return {OnCast=function(c)
            c:Sound("one",c.caster,{velocity={0,0,2}})
            c.data.loop=c:SoundLoop(c.caster,{"one","two"},{first="intro",volume=4,hearing=12,velocity={1,2,3},lifetime=30})
            c.data.brief=c:SoundLoop(c.target,"one",{lifetime=1})
            c:After(1,"Drop")
        end,Drop=function(c)
            assert(not c:Release(c.data.brief))
            assert(c:Release(c.data.loop) and not c:Release(c.data.loop))
        end}
    )"));
    CHECK(vm.spell("cast",{Value::string("test"),n(1),Value::object(41),Value::object(42),n(4),n(0),n(1),n(0),n(3)}));
    CHECK(vm.restore(vm.checkpoint()) && creates==2 && sounds==1 && !ends);
    CHECK(vm.spell("step",{n(1)}));
    CHECK(vm.restore(vm.checkpoint()) && releases==1 && ends==1 && !errors);
}

EI_TEST_CASE(testSpellLightHandles, "Light options preserve defaults, velocity overrides rise, restore and release") {
    using namespace ei::missionlua;
    auto n=Value::number;
    int creates=0, releases=0, ends=0, errors=0;
    Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
        if(key=="~spell.Light") {
            ++creates;
            CHECK(a.size()==14);
            if(creates==1) {
                CHECK(a[1].obj==41 && !a[5].num && a[9].kind==Value::Null && !a[13].num);
            } else if(creates==2) {
                CHECK(a[2].num==1 && a[3].num==2 && a[4].num==3 && a[5].num==1);
                CHECK(a[6].num==1 && a[7].num==0.5f && a[8].num==0 && a[9].num==6);
                CHECK(a[10].num==1 && a[11].num==2 && a[12].num==3 && a[13].num==20);
            } else CHECK(a[12].num==4 && a[13].num==1);
            return n(90+creates);
        }
        if(key=="~spell.Release") { CHECK(a.at(1).num==92); ++releases; return n(1); }
        CHECK(key=="~spell.End");
        ++ends;
        return Value{};
    },[&](const std::string&){++errors;});
    CHECK(vm.loadSpell("test",R"(
        return {OnCast=function(c)
            assert(c:Light(c.caster)==91)
            c.data.light=c:Light({1,2,3},{range=6,color={1,0.5},velocity={1,2,3},rise=4,lifetime=20})
            c.data.brief=c:Light(c.target,{rise=4,lifetime=1})
            c:After(1,"Drop")
        end,Drop=function(c)
            assert(not c:Release(c.data.brief))
            assert(c:Release(c.data.light) and not c:Release(c.data.light))
        end}
    )"));
    CHECK(vm.spell("cast",{Value::string("test"),n(1),Value::object(41),Value::object(42),n(4),n(0),n(1),n(0),n(3)}));
    CHECK(vm.restore(vm.checkpoint()) && creates==3 && !ends);
    CHECK(vm.spell("step",{n(1)}));
    CHECK(vm.restore(vm.checkpoint()) && releases==1 && ends==1 && !errors);
}

EI_TEST_CASE(testSpellBoltHandles, "Bolt ownership survives restore and explicit release cancels the lifetime") {
    using namespace ei::missionlua;
    auto n=Value::number;
    int creates=0, releases=0, ends=0, errors=0;
    Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
        if(key=="~spell.Bolt") {
            ++creates;
            CHECK(a.size()==12 && a[1].obj==41 && a[5].obj==42 && a[10].num==(creates==1 ? 40 : 0));
            return n(90+creates);
        }
        if(key=="~spell.Release") { CHECK(a.at(1).num==91); ++releases; return n(1); }
        CHECK(key=="~spell.End");
        ++ends;
        return Value{};
    },[&](const std::string&){++errors;});
    CHECK(vm.loadSpell("test",R"(
        return {OnCast=function(c)
            c.data.arc=c:Bolt(c.caster,c.target,{lifetime=40})
            assert(c:Bolt(c.caster,c.target)==92)
            c:After(1,"Drop")
        end,Drop=function(c)
            assert(c:Release(c.data.arc) and not c:Release(c.data.arc))
        end}
    )"));
    CHECK(vm.spell("cast",{Value::string("test"),n(1),Value::object(41),Value::object(42),n(4),n(0),n(1),n(0),n(3)}));
    CHECK(vm.restore(vm.checkpoint()) && creates==2 && !ends);
    CHECK(vm.spell("step",{n(1)}));
    CHECK(vm.restore(vm.checkpoint()) && releases==1 && ends==1 && !errors);
}

EI_TEST_CASE(testSpellParticleHandles, "Spell Effect keeps offsets and ownership through reload and Release clears pending lifetime") {
    using namespace ei::missionlua;
    auto n=Value::number;
    int creates=0, releases=0, ends=0, errors=0;
    Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
        if(key=="~spell.Effect") {
            ++creates;
            CHECK(a.size()==15 && a[1].str=="Aura" && a[2].obj==42 && a[3].num==1 && a[5].num==3 &&
                  a[6].num==1 && a[7].num==40 && a[8].num==0.5f && a[9].num==4 &&
                  a[10].num==5 && a[12].num==7 && a[13].num==(creates==2) && a[14].num==0);
            return n(90+creates);
        }
        if(key=="~spell.Release") { CHECK(a.at(1).num==91); ++releases; return n(1); }
        CHECK(key=="~spell.End");
        ++ends;
        return Value{};
    },[&](const std::string& msg){++errors; std::printf("spell particle: %s\n",msg.c_str());});
    CHECK(vm.loadSpell("test",R"(
        return {OnCast=function(c)
            local opt={attach=c.target,at={1,2,3},alpha=0.5,param=4,velocity={5,6,7},lifetime=40}
            c.data.fx=c:Effect("Aura",opt)
            opt.free=true
            assert(not c:Release(c:Effect("Aura",opt)))
            c:After(1,"Drop")
        end,Drop=function(c)
            assert(c:Release(c.data.fx) and not c:Release(c.data.fx))
        end}
    )"));
    CHECK(vm.spell("cast",{Value::string("test"),n(1),Value::object(41),Value::object(42),n(4),n(0),n(1),n(0),n(3)}));
    CHECK(vm.restore(vm.checkpoint()) && creates==2 && !ends);
    CHECK(vm.spell("step",{n(1)}));
    CHECK(vm.restore(vm.checkpoint()) && releases==1 && ends==1 && !errors);
}

EI_TEST_CASE(testSpellRelease, "Spell Release discards the matching payload across reload and settles the cast") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int shots=0, released=0, ends=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.Missile") return n(100+(++shots));
		if(key=="~spell.End") { ++ends; return n(0); }
		CHECK(key=="~spell.Release" && args.at(1).num==101);
		++released;
		return n(1);
	},[&](const std::string& msg){++errors; std::printf("spell release: %s\n",msg.c_str());});
	CHECK(vm.loadSpell("test",R"(
		return {OnCast=function(c)
			assert(not c:Release() and not c:Release(0))
			assert(not pcall(c.Release,c,1.5))
			c.data.first=c:Missile{to=c.target,payload="cancel"}
			c.data.second=c:Missile{to=c.target,payload="keep"}
		end,OnHit=function(c,u,p)
			assert(p=="keep" and not c:Release(c.data.second))
			assert(c:Release(c.data.first) and not c:Release(c.data.first))
		end}
	)"));
	CHECK(vm.spell("cast",{t("test"),n(1),o(41),o(40),n(4),n(0),n(1),n(0),n(1),n(30)}));
	CHECK(vm.restore(vm.checkpoint()) && shots==2 && !ends);
	CHECK(vm.spell("hit",{n(1),n(2),o(40)}));
	CHECK(vm.restore(vm.checkpoint()) && released==1 && ends==1 && !errors);
}

EI_TEST_CASE(testSpellShout, "Spell Shout checks acknowledgement names, sends permitted kinds only and never repeats on load") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	std::vector<int> lines;
	int errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.End") return n(0);
		CHECK(key=="~spell.Shout" && args.size()==3 && args.at(1).obj==41);
		lines.push_back(int(args.at(2).num));
		return Value{};
	},[&](const std::string& msg){++errors; std::printf("spell shout: %s\n",msg.c_str());});
	CHECK(vm.loadSpell("test",R"(
		return {OnCast=function(c)
			assert(not pcall(c.Shout,c,nil,"bogus"))
			assert(not pcall(c.Shout,c,c.caster,"Kill"))
			c:Shout(nil,"selected")
			for _,name in ipairs({"selected","cant_teleport","kind_17","bored","scenario","suspicion","kill","fighting_rest"}) do
				c:Shout(c.caster,name)
			end
		end}
	)"));
	CHECK(vm.spell("cast",{t("test"),n(1),o(41),o(40),n(4),n(0),n(1),n(0),n(1),n(30)}));
	CHECK(vm.restore(vm.checkpoint()) && !errors);
	CHECK(lines==std::vector<int>({0,16,23,41,48}));
}

EI_TEST_CASE(testSpellMove, "Spell Move keeps unit height and checks passability by default without moving again on load") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int moves=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.End") return n(0);
		if(key=="~spell.Coordinate") return n(20+args.at(2).num);
		CHECK(key=="~spell.Move" && args.size()==5 && args.at(1).obj==40);
		CHECK(args.at(2).num==21 && args.at(3).num==22);
		CHECK(args.at(4).num==(moves==0 ? 1 : 0));
		return n(++moves==2);
	},[&](const std::string& msg){++errors; std::printf("spell move: %s\n",msg.c_str());});
	CHECK(vm.loadSpell("test",R"(
		return {OnCast=function(c)
			assert(not pcall(c.Move,c,c.target,nil))
			assert(not pcall(c.Move,c,c.target,c.caster,false))
			assert(not c:Move(nil,c.caster))
			assert(not c:Move(c.target,c.caster))
			assert(c:Move(c.target,{x=21,y=22,z=999},{check=false}))
		end}
	)"));
	CHECK(vm.spell("cast",{t("test"),n(1),o(41),o(40),n(4),n(0),n(1),n(0),n(1),n(30)}));
	CHECK(vm.restore(vm.checkpoint()) && moves==2 && !errors);
}

EI_TEST_CASE(testSpellBlock, "Spell Lua replaces a disc with a wall and unblocks once after reload") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int blocks=0, clears=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.End") return n(0);
		if(key=="~spell.Unblock") return n(++clears==2);
		CHECK(key=="~spell.Block" && args.size()==8);
		CHECK(args.at(1).num==1 && args.at(2).num==2);
		if(++blocks==1) CHECK(args[3].num==0 && args[4].num==5);
		else CHECK(args[3].num==1 && args[5].num==3 && args[6].num==-1 && args[7].num==2);
		return n(1);
	},[&](const std::string& msg){++errors; std::printf("spell block: %s\n",msg.c_str());});
	CHECK(vm.loadSpell("test",R"(
		return {OnCast=function(c)
			local at={x=1,y=2}
			assert(not c:Unblock())
			assert(not pcall(c.Block,c,at,{}))
			c:Block(at,{radius=5})
			c:Block(at,{along={x=3,y=-1,z=2},radius="ignored"})
			c:After(1,"Clear")
		end,Clear=function(c)
			assert(c:Unblock() and not c:Unblock())
		end}
	)"));
	CHECK(vm.spell("cast",{t("test"),n(1),o(41),o(40),n(4),n(0),n(1),n(0),n(1),n(30)}));
	CHECK(vm.restore(vm.checkpoint()) && blocks==2 && clears==1);
	CHECK(vm.spell("step",{n(1),o(41),o(40)}));
	CHECK(clears==3 && !errors);
}

EI_TEST_CASE(testSpellAI, "Spell Lua passes AI event positions, integer levels and delay without replaying writes") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int noise=0, wake=0, notice=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.End") return n(0);
		if(key=="~spell.Coordinate") return n(10+args.at(2).num);
		if(key=="~spell.Noise") {
			CHECK(args.size()==6 && args[1].num==1 && args[2].num==-2 && args[3].num==3);
			CHECK(args[4].num==4.5f && args[5].num==(noise==0 ? 26 : 0));
			++noise;
		} else if(key=="~spell.Wake") {
			CHECK(args.size()==5 && args[1].num==11 && args[2].num==12 && args[3].num==13 && args[4].num==32);
			++wake;
		} else if(key=="~spell.Notice") {
			CHECK(args.size()==6 && args[1].obj==40 && args[2].num==1 && args[3].num==-2 && args[4].num==3 && args[5].num==300);
			++notice;
		} else CHECK(false);
		return Value{};
	},[&](const std::string& msg){++errors; std::printf("spell AI: %s\n",msg.c_str());});
	CHECK(vm.loadSpell("test",R"(
		return {OnCast=function(c)
			local at={x=1,y=-2,z=3}
			assert(not pcall(c.Noise,c,at,1,1.1))
			assert(not pcall(c.Wake,c,nil,5))
			assert(not pcall(c.Notice,c,nil,at,1.1))
			c:Noise(at,4.5)
			c:Noise(at,4.5,-1)
			c:Wake(c.target,32)
			c:Notice(c.target,at,300)
			c:Notice(nil,at,1)
		end}
	)"));
	CHECK(vm.spell("cast",{t("test"),n(1),o(41),o(40),n(4),n(0),n(1),n(0),n(1),n(30)}));
	CHECK(vm.restore(vm.checkpoint()));
	CHECK(noise==2 && wake==1 && notice==1 && !errors);
}

EI_TEST_CASE(testSpellPackedVitals, "Spell injury reads packed HP and scenery eyes use merged local boxes") {
	using ei::spells::scriptHurt;
	CHECK(!scriptHurt(9.5f,10) && scriptHurt(8.5f,9) && !scriptHurt(10.49f,10));
	CHECK(!scriptHurt(-1,65535) && scriptHurt(11,10));
	ei::scenery::Bounds box;
	ei::scenery::includePart(box,{1,0,0},{0,1,0},{-1,-1,-1},{1,1,1});
	ei::scenery::includePart(box,{3,0,2},{0,1,2},{-1,-1,-1},{1,1,1});
	ei::scenery::includePart(box,{40000,0,0},{},{},{});
	const auto centre=ei::scenery::centreOf(box);
	CHECK(centre.x==2 && centre.y==1 && centre.z==2);
}

EI_TEST_CASE(testSpellUnitQueries, "Spell object predicates and eye and hit coordinates replay without stale reads") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int calls=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.End") return n(0);
		++calls;
		CHECK(args.size()>=2);
		const auto id=args.at(1).obj;
		if(key=="~spell.Missile") return n(1);
		if(key=="~spell.IsUnit") return n(id==40 || id==41);
		if(key=="~spell.IsDead") return n(id==41);
		if(key=="~spell.IsHurt") return n(id==40);
		CHECK(key=="~spell.Coordinate" && args.size()==4);
		if(id==43) return Value{};
		return n(float(id)+args.at(2).num+(args.at(3).str=="eye" ? 10 : 0));
	},[&](const std::string& msg){++errors; std::printf("unit query: %s\n",msg.c_str());});
	CHECK(vm.loadSpell("test",R"(
		return {OnCast=function(c)
			assert(c:IsUnit(c.target) and c:IsHurt(c.target) and not c:IsDead(c.target))
			assert(c:IsUnit(c.caster) and c:IsDead(c.caster) and not c:IsHurt(c.caster))
			assert(not c:IsUnit(nil) and not c:IsHurt(nil) and not c:IsDead(nil))
			assert(not pcall(c.Eye,c,nil) and not pcall(c.HitPoint,c,nil))
			c:Missile{to=c.target}
			c:Missile{to=c.target,payload=true}
		end,OnHit=function(c,u,gone)
			assert(not c:IsUnit(u) and not c:IsDead(u) and not c:IsHurt(u))
			if gone then
				assert(not pcall(c.Eye,c,u) and not pcall(c.HitPoint,c,u))
				return
			end
			local a,b=c:Eye(u),c:HitPoint(u)
			assert(a.x==53 and a.y==54 and a.z==55 and b.x==43 and b.y==44 and b.z==45)
		end}
	)"));
	CHECK(vm.spell("cast",{t("test"),n(1),o(41),o(40),n(4),n(0),n(1),n(0),n(1),n(30)}));
	CHECK(vm.spell("hit",{n(1),n(1),o(42)}));
	CHECK(vm.spell("hit",{n(1),n(2),o(43)}));
	const int before=calls;
	CHECK(vm.restore(vm.checkpoint()));
	CHECK(before>=15 && calls==before && !errors);
}

EI_TEST_CASE(testSpellGeometry, "Spell flight and wall geometry use float ground distance and nearest-even ticks") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int calls=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.End") return n(0);
		++calls;
		if(key=="~spell.Ground") {
			CHECK(args.size()==5 && args[1].num==3 && args[2].num==4 && args[3].num==1 && args[4].num==2);
			return n(9);
		}
		CHECK(key=="~spell.Coordinate" && args.size()==3 && args[1].obj==40);
		return n(2+args[2].num);
	},[&](const std::string& msg){++errors; std::printf("geometry: %s\n",msg.c_str());});
	CHECK(vm.loadSpell("test",R"(
		return {OnCast=function(c)
			local a={x=0,y=0,z=30}
			local p=c:Position(c.target)
			assert(p.x==3 and p.y==4 and p.z==5)
			local b=c:Ground(p,{water=true,above=2})
			assert(b.z==9 and p.z==5)
			local d=c:Across(a,b,5)
			assert(d.x==-4 and d.y==3 and d.z==0)
			local same=c:Across(a,a,3)
			assert(same.x==0 and same.y==3)
			local f=c:Flight(a,p)
			assert(f.distance==5 and f.ticks==2 and f.speed==30 and f.velocity.z==0)
			assert(math.abs(f.velocity.x-1.2)<1e-6 and math.abs(f.velocity.y-1.6)<1e-6)
			assert(c:Flight(a,{x=7}).ticks==4)
			assert(c:Flight(a,p,-1).speed==5)
			assert(c:Flight(a,a).ticks==0)
			assert(not pcall(c.Flight,c,nil,p) and not pcall(c.Across,c,a,{x=false},1))
		end}
	)"));
	CHECK(vm.spell("cast",{t("test"),n(1),o(7),o(40),n(4),n(0),n(1),n(0),n(1),n(30)}));
	CHECK(vm.restore(vm.checkpoint()));
	CHECK(calls==4 && !errors);
}

EI_TEST_CASE(testSpellEffectLookup, "Spell effect queries resolve kinds and replay removal without a second write") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int calls=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.End") return n(0);
		++calls;
		CHECK(args.size()==3 && args[0].num==1);
		if(args.size()!=3) return n(-1);
		if(args[2].str=="unknown") return n(-1);
		CHECK(args[2].str=="ember");
		if(key=="~spell.Has") return n(args[1].obj==40 ? 2 : 0);
		CHECK(key=="~spell.Remove" && args[1].obj==40);
		return n(2);
	},[&](const std::string&){++errors;});
	CHECK(vm.loadSpell("ember",R"(
		return {OnCast=function(c)
			assert(c:Has(c.target,"OwN") == true)
			assert(c:Has(nil,"EmBeR") == false)
			assert(not pcall(c.Remove,c,nil,"unknown"))
			local count=c:Remove(c.target,"EMBER")
			assert(count==2 and math.type(count)=="integer")
		end}
	)"));
	CHECK(vm.spell("cast",{t("ember"),n(1),o(7),o(40),n(4),n(0),n(1),n(0),n(1),n(1)}));
	CHECK(vm.restore(vm.checkpoint()));
	CHECK(calls==4 && !errors);
}

EI_TEST_CASE(testSpellStatTransaction, "Stat operations validate keys and commit only after a successful hook") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int errors=0;
	std::vector<std::string> calls;
	Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
		CHECK(key=="~spell.Stat" && a.size()==4);
		calls.push_back(a[1].str+":"+a[2].str);
		return Value{};
	},[&](const std::string&){++errors;});
	CHECK(vm.loadSpell("brand",R"(
		local last
		return {OnStats=function(e,s)
			if e.value==1 then
				last=s
				s:Add("Strength",12)
				error("rollback")
			end
			assert(not pcall(s.Add,last,"Strength",1))
			assert(not pcall(s.Add,s,"strength",1))
			assert(not pcall(s.Add,s,"Strength",false))
			s:Subtract("Strength",2)
			s:Multiply("Strength",3)
			s:Larger("Haste",4)
		end}
	)"));
	auto stat=[&](int v){return vm.spell("effect",{t("OnStats"),t("brand"),n(1),o(40),n(2),n(float(v))});};
	CHECK(stat(1) && calls.empty() && errors==1);
	CHECK(stat(2) && errors==1);
	CHECK(calls==std::vector<std::string>({"Subtract:Strength","Multiply:Strength","Larger:Haste"}));
	CHECK(vm.restore(vm.checkpoint()) && calls.size()==3);
}

EI_TEST_CASE(testSpellModules, "Foreign effect modules retain locals across replay and isolate a failed import") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int errors=0, calls=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
		CHECK(key=="~spell.Heal" && a.size()==3 && a[2].num==calls+1);
		++calls;
		return n(1);
	},[&](const std::string&){++errors;});
	CHECK(vm.loadSpell("ember","return {}"));
	CHECK(vm.ensureSpell("broken","error('bad module')"));
	CHECK(errors==1);
	CHECK(vm.ensureSpell("spark",R"(
		local i=0
		return {OnEffectTick=function(e,u) i=i+1 e:Heal(i) end}
	)"));
	auto tick=[&](){return vm.spell("effect",{t("OnEffectTick"),t("spark"),n(1),o(40),n(2),n(1)});};
	CHECK(tick());
	const auto bytes=vm.checkpoint();
	CHECK(vm.restore(bytes));
	CHECK(vm.ensureSpell("spark","error('already loaded')"));
	CHECK(vm.checkpoint()==bytes);
	CHECK(tick());
	CHECK(calls==2);
}

EI_TEST_CASE(testSpellApplyRecord, "Apply decodes power bytes and uses strength for renewal") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int calls=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& a) {
		if(key=="~spell.End") return n(0);
		CHECK(key=="~spell.Apply" && a.size()==7 && a[2].str=="ember");
		++calls;
		CHECK(a[3].num==(calls==1 ? 60 : 11));
		CHECK(a[4].num==4 && a[5].num==(calls==1 ? 1.125f : 33.f/16));
		CHECK(a[6].num==(calls==1 ? 3 : 7));
		return n(0);
	},[&](const std::string& msg){++errors; std::printf("apply: %s\n",msg.c_str());});
	CHECK(vm.loadSpell("ember",R"(
		return {OnCast=function(c)
			c:Apply(c.target,"own")
			c:Apply(c.target,"EmBeR",{ticks=11.75,strength=7,power=33.9})
			assert(not pcall(c.Apply,c,c.target,"own",{value=false}))
		end}
	)"));
	CHECK(vm.spell("cast",{t("ember"),n(1),o(7),o(40),n(4),n(60),n(1),n(3),n(1.15f),n(1)}));
	CHECK(vm.restore(vm.checkpoint()));
	CHECK(calls==2 && !errors);
}

EI_TEST_CASE(testSpellEffectHooks, "Active effect handles heal and remove only in their own hook across restore") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int heals=0, removes=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		CHECK(args.size()>=2 && args[0].num==1 && args[1].obj==40);
		if(key=="~spell.Heal") {
			++heals;
			CHECK(args.size()==3 && args[2].num==9);
			return n(3);
		}
		CHECK(key=="~spell.EffectRemove");
		return n(++removes==1 ? 1 : 0);
	},[&](const std::string& msg){++errors; std::printf("effect: %s\n",msg.c_str());});
	CHECK(vm.loadSpell("ember",R"(
		local old
		return {
			OnStats=function(e,s)
				assert(e.kind=="ember" and e.value==5 and not e.Heal and not e.Remove and not e.Damage)
			end,
			OnEffectApplied=function(e,u,...)
				assert(e.kind=="ember" and e.ticks==10 and select("#",...)==0)
				old=e
				assert(e:Heal(9)==3)
			end,
			OnEffectTick=function(e,u,...)
				assert(select("#",...)==0 and not pcall(e.Heal,old,9))
				assert(e:Remove()==true and e:Remove()==false)
			end,
			OnEffectEnded=function(e,u,reason)
				assert(reason=="removed" and e:Remove()==false)
			end
		}
	)"));
	auto hook=[&](const char* name){return vm.spell("effect",{t(name),t("ember"),n(1),o(40),n(10),n(5),t("removed")});};
	CHECK(hook("OnStats") && hook("OnEffectApplied"));
	CHECK(vm.restore(vm.checkpoint()));
	CHECK(hook("OnEffectTick") && hook("OnEffectEnded"));
	CHECK(vm.restore(vm.checkpoint()));
	CHECK(heals==1 && removes==3 && !errors);
}

EI_TEST_CASE(testSpellDamageOptions, "Spell casts and active effects share explicit damage splitting") {
	using namespace ei::missionlua;
	using ei::spells::scriptSplit;
	CHECK(scriptSplit(2.9f)==2 && scriptSplit(8)==8);
	CHECK(scriptSplit(-3)==1 && scriptSplit(1.9f)==1 && scriptSplit(2147483648.f)==1);
	const auto hit=ei::spells::spellHit(12,scriptSplit(8),2,1,1);
	CHECK(hit.power==6 && hit.af==.5f && hit.damage==4.5f);
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int hits=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.Damage" || key=="~spell.EffectDamage") {
			++hits;
			CHECK(args.size()==6);
			if(args.size()!=6) return n(0);
			CHECK(args[1].obj==40 && args[2].num==12 && args[3].str=="fire");
			CHECK(bool(args[4].num)==(hits==1));
			CHECK(args[5].num==(hits==1 ? 2.9f : hits==2 ? 1.f : 8.f));
		}
		return n(0);
	},[&](const std::string&){++errors;});
	CHECK(vm.loadSpell("test",R"(
		return {
			OnCast=function(c)
				c:Damage(c.target,"12","FiRe",{noCredit=true,split="2.9"})
				c:Damage(c.target,12,"fire")
				assert(not pcall(c.Damage,c,c.target,12,"fire",{split=false}))
				assert(not pcall(c.Damage,c,nil,1,"bogus"))
				assert(not pcall(c.Damage,c,c.target,true,"fire"))
			end,
			OnEffectTick=function(e)
				assert(not pcall(e.Damage,e,1,"bogus"))
				assert(not pcall(e.Damage,e,false,"fire"))
				e:Damage("12","FIRE",setmetatable({split=8},{__index=function(_,k)
					assert(k~="noCredit")
				end}))
			end
		}
	)"));
	CHECK(vm.spell("cast",{t("test"),n(1),o(7),o(40),n(4),n(0),n(1),n(0),n(1),n(1)}));
	CHECK(vm.spell("effect",{t("OnEffectTick"),t("test"),n(1),o(40),n(2),n(1)}));
	CHECK(hits==3 && !errors);
	CHECK(vm.restore(vm.checkpoint()) && hits==3 && !errors);
}

EI_TEST_CASE(testLegacyDamageReplay, "Old effect damage results survive stricter type checks") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto t=Value::string;
	auto o=Value::object;
	int hits=0, errors=0, caught=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>&) {
		if(key=="~spell.EffectDamage") ++hits;
		if(key=="GSSetVar") ++caught;
		return n(0);
	},[&](const std::string&){++errors;});
	CHECK(vm.loadSpell("old",R"(return {OnEffectTick=function(e) if not pcall(e.Damage,e,1,"fire") then SetGameVar(0,"caught",1) end end})"));
	auto tick=[&](){return vm.spell("effect",{t("OnEffectTick"),t("old"),n(1),o(40),n(2),n(1)});};
	CHECK(tick() && hits==1 && errors==0);
	// Old hooks dispatched unknown types and recorded the host's zero.
	auto old=vm.checkpoint();
	auto kind=old.find("fire"), hook=old.find("invoke");
	CHECK(kind!=std::string::npos && hook!=std::string::npos);
	if(kind==std::string::npos || hook==std::string::npos) return;
	old.replace(kind,4,"oops");
	old.replace(hook,6,"effect");
	CHECK(vm.restore(old) && hits==1 && errors==0);
	CHECK(tick() && hits==1 && caught==1 && errors==0);
	CHECK(vm.restore(vm.checkpoint()) && hits==1 && caught==1 && errors==0);
}

EI_TEST_CASE(testSpellStoredReference, "Another spell addresses a live cast on its own clock across separate checkpoints") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto t=Value::string;
	for (int save : {-1, 0, 3, 7, 8, 9}) {
		std::vector<std::string> events, errors;
		auto report=[&](const std::string& msg) { errors.push_back(msg); };
		Runtime waiter([&](const std::string& key,const std::vector<Value>& args) {
			if (key=="~spell.End") events.push_back("end "+args.at(1).str);
			else if (key=="GSSetVar") events.push_back(args.at(1).str+" "+std::to_string(int(args.at(2).num)));
			else CHECK(false);
			return Value{};
		},report);
		int signals=0;
		Runtime poker([&](const std::string& key,const std::vector<Value>& args) {
			if (key=="~spell.CastRef") return waiter.exportsCast(1,args.at(0).str) ? n(1) : Value{};
			if (key=="~spell.CastSignal") {
				++signals;
				CHECK(args.at(0).num==1);
				return n(waiter.spell("signal",args) ? 1.f : 0.f);
			}
			CHECK(key=="~spell.End" && args.at(1).str=="finished");
			return Value{};
		},report);
		CHECK(waiter.spell("link",{}) && waiter.loadSpell("waiter",R"(
			return {
				OnCast=function(c)
					_G.waiter=c
					_G.privateKey={id=c.id}
					_G.privateFn=function() end
					c:After(10,"Late")
				end,
				Late=function() error("a cancelled timer ran") end,
				Ping=function(c,p)
					assert(c==waiter and p.amount==3.25 and p.nested[1]==false and p.nested.x=="ok")
					SetGameVar(0,"ping",c.tick)
				end,
				OnEnd=function(c,reason)
					assert(reason=="finished")
					SetGameVar(0,"finished",c.tick)
				end
			}
		)"));
		CHECK(poker.spell("link",{}) && poker.loadSpell("poker",R"(
			return {
				OnCast=function(c)
					assert(privateKey==nil and privateFn==nil)
					c:After(3,"Poke")
				end,
				Poke=function(c)
					local p={amount=3.25,nested={false,x="ok"}}
					assert(waiter==_G.waiter and waiter.data==nil and waiter.Damage==nil)
					waiter:After(5,"Ping",p)
					p.amount=0
					c:After(6,"Stop",waiter)
				end,
				Stop=function(c,other)
					assert(other==waiter)
					other:Finish()
					c:Finish()
				end
			}
		)"));
		CHECK(waiter.spell("cast",{t("waiter"),n(1),n(0),n(0),n(1),n(0)}));
		CHECK(poker.spell("cast",{t("poker"),n(2),n(0),n(0),n(1),n(0)}));
		CHECK(waiter.exportsCast(1,"waiter") && !waiter.exportsCast(2,"waiter") && !waiter.exportsCast(1,"privateKey"));
		for (int round=1; round<=11; ++round) {
			if (save==round-1) {
				const auto a=waiter.checkpoint(), b=poker.checkpoint();
				const auto before=events;
				const int posted=signals;
				CHECK(poker.restore(b) && waiter.restore(a));
				CHECK(events==before && signals==posted);
			}
			CHECK(waiter.spell("step",{n(1)}));
			CHECK(poker.spell("step",{n(2)}));
		}
		CHECK(!waiter.exportsCast(1,"waiter"));
		const auto ended=waiter.checkpoint();
		CHECK(!waiter.spell("signal",{n(1)}) && waiter.checkpoint()==ended);
		CHECK(errors.empty() && signals==2);
		CHECK((events==std::vector<std::string>{"ping 8","finished 10","end finished"}));
	}
}

EI_TEST_CASE(testSpellSignalLimit, "A foreign timer cannot displace the recipient's own timers or break replay") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto t=Value::string;
	int ends=0, callbacks=0;
	Runtime target([&](const std::string& key,const std::vector<Value>& args) {
		if (key=="~spell.End") {
			CHECK(args.at(1).str=="finished");
			++ends;
		} else if (key=="GSSetVar") ++callbacks;
		else CHECK(false);
		return Value{};
	},[](const std::string&){ CHECK(false); });
	CHECK(target.spell("link",{}) && target.loadSpell("full",R"(
		return {
			OnCast=function(c)
				waiter=c
				for i=1,1024 do c:After(1,"First") end
			end,
			First=function(c)
				waiter=nil
				SetGameVar(0,"first",c.tick)
				c:Finish()
			end
		}
	)"));
	CHECK(target.spell("cast",{t("full"),n(4),n(0),n(0),n(1),n(0)}));
	CHECK(target.exportsCast(4,"waiter"));
	const auto before=target.checkpoint();
	CHECK(!target.spell("signal",{n(4),t("1"),t("Overflow")}));
	CHECK(target.checkpoint()==before && target.restore(before));
	CHECK(target.spell("step",{n(4)}) && ends==1 && callbacks==1);
	CHECK(!target.exportsCast(4,"waiter") && target.restore(target.checkpoint()));
	CHECK(ends==1 && callbacks==1);
}

EI_TEST_CASE(testSpellTimerOrder, "Spell timers fire by registration order and validate the callback when due") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto t=Value::string;
	std::vector<std::string> ends, errors;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.End") ends.push_back(args[1].str);
		return n(0);
	},[&](const std::string& error){errors.push_back(error);});
	CHECK(vm.loadSpell("timed",R"(
		return {
			OnCast=function(c)
				local p={}; c.data.p=p
				c:After(1.9,"One",p)
				c:After("2.7","Two",p)
				c:After(2,"Missing")
				p.changed=true
			end,
			One=function(c,p)
				assert(c.tick==1 and p==c.data.p and p.changed)
				c:After(-2,"Nested")
			end,
			Two=function(c,p)
				assert(c.tick==2 and p.changed and p==c.data.p)
				if c.id==1 then c:Finish() end
			end,
			Nested=function() error("late callback ran") end
		}
	)"));
	for (int id=1; id<=2; ++id) {
		CHECK(vm.spell("cast",{t("timed"),n(float(id)),n(0),n(0),n(1),n(0)}));
		CHECK(vm.spell("step",{n(float(id))}));
		CHECK(vm.restore(vm.checkpoint()));
		CHECK(vm.spell("step",{n(float(id))}));
	}
	CHECK(ends.size()==2 && ends[0]=="finished" && ends[1]=="error");
	CHECK(errors.size()==1 && errors[0].find("no function Missing for a timer")!=std::string::npos);
}

EI_TEST_CASE(testLegacySpellTimerOrder, "An old recorded cast keeps its nested timer ordering across repeated loads") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto t=Value::string;
	int calls=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="GSSetVar") ++calls;
		return n(0);
	},[&](const std::string&){++errors;});
	CHECK(vm.loadSpell("old",R"(
		return {
			OnCast=function(c) c:After(1,"Queue") c:After(2,"Finish") end,
			Queue=function(c) c:After(1,"Nested") end,
			Nested=function(c) SetGameVar(0,"earlier",1) end,
			Finish=function(c) c:Finish() end
		}
	)"));
	const size_t header=vm.checkpoint().size();
	CHECK(vm.spell("cast",{t("old"),n(1),n(0),n(0),n(1),n(0)}));
	// Pre-change H records encode a four-byte name "cast". Everything
	// else, including the saved user source, has the same layout.
	auto old=vm.checkpoint();
	CHECK(old.size()>header+9 && old[header]=='H');
	if(old.size()<=header+9) return;
	const auto length=uint32_t(4);
	old.replace(header+1,sizeof length,reinterpret_cast<const char*>(&length),sizeof length);
	old.replace(header+1+sizeof length,5,"cast");
	CHECK(vm.restore(old));
	CHECK(vm.spell("step",{n(1)}) && vm.restore(vm.checkpoint()));
	CHECK(vm.spell("step",{n(1)}) && calls==1 && errors==0);
	CHECK(vm.restore(vm.checkpoint()) && calls==1 && errors==0);
	CHECK(vm.spell("cast",{t("old"),n(2),n(0),n(0),n(1),n(0)}));
	CHECK(vm.spell("step",{n(2)}) && vm.spell("step",{n(2)}));
	CHECK(vm.restore(vm.checkpoint()) && calls==1 && errors==0);
}

EI_TEST_CASE(testSpellFinishAtArrival, "A finishing arrival cancels same-tick hits, timers and OnTick") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto t=Value::string;
	auto o=Value::object;
	int hits=0, ends=0, errors=0;
	Runtime vm([&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.Missile") return args[1];
		if(key=="GSSetVar") ++hits;
		if(key=="~spell.End") {
			++ends;
			CHECK(args[1].str=="finished");
		}
		return n(0);
	},[&](const std::string&){++errors;});
	CHECK(vm.loadSpell("arrivals",R"(
		return {
			OnCast=function(c)
				c:After(1,"Due")
				c:Missile{payload=1}
				c:Missile{payload=2}
			end,
			OnHit=function(c,u,p)
				assert(c.tick==1 and p==1 and u==c.target)
				SetGameVar(0,"hit",1)
				c:Finish()
			end,
			Due=function() error("timer ran") end,
			OnTick=function() error("tick ran") end
		}
	)"));
	CHECK(vm.spell("cast",{t("arrivals"),n(1),o(7),o(40),n(1),n(1)}));
	CHECK(vm.restore(vm.checkpoint()));
	CHECK(vm.spell("advance",{n(1),o(7),o(40)}));
	for (float key : {1.f,2.f}) CHECK(vm.spell("hit",{n(1),n(key),o(40)}));
	CHECK(vm.spell("step",{n(1),o(7),o(40)}));
	CHECK(vm.restore(vm.checkpoint()) && hits==1 && ends==1 && errors==0);
}

EI_TEST_CASE(testSpellLua, "Spell casts keep missiles and timers across save without repeating hits") {
	using namespace ei::missionlua;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	int hits=0, ends=0, forbidden=0;
	std::vector<std::string> reports;
	Dispatch call=[&](const std::string& key,const std::vector<Value>& args) {
		if(key=="~spell.FindUnits") return Value::groupOf({40,7});
		if(key=="~spell.Damage") {
			++hits;
			CHECK(args[1].obj==40 && args[2].num==12);
		} else if(key=="~spell.End") {
			++ends;
			CHECK(args[1].str=="finished");
		} else if(key=="GSSetVar") ++forbidden;
		return n(0);
	};
	Diagnostic report=[&](const std::string& s){reports.push_back(s);};
	Runtime live(call,report);
	CHECK(live.loadSpell("test",R"(
		assert(not pcall(SetGameVar,0,"bad",1))
		return {
			OnCast=function(c)
				assert(getmetatable(c)==false and not pcall(setmetatable,c,{}))
				local units=c:FindUnits(c.caster,5)
				assert(units[1]==c.target and units[2]==c.caster)
				c.data.n=assert(load("return n",nil,"t",{n=c.damage}))()
				c:Missile{to=c.target,payload={v=3}}
			end,
			OnHit=function(c,u,p)
				c:Damage(u,c.data.n*p.v,"fire")
				c:After(1,"First",{x=u})
				c:After(2,"Later",{x=u})
			end,
			First=function(c,p) assert(c.tick==1) c:After(1,"Nested",p) end,
			Later=function(c,p) assert(c.tick==2 and p.x==c.target) c.data.earlier=true end,
			Nested=function(c,p) assert(c.tick==2 and p.x==c.target and c.data.earlier) c:Finish() end,
			OnStats=function(e,s) SetGameVar(0,"bad",1) end
		}
	)"));
	CHECK(live.spell("cast",{t("test"),n(1),o(7),o(40),n(4),n(0),n(1),n(0),n(1),n(1)}));
	Runtime flight(call,report);
	CHECK(flight.restore(live.checkpoint()));
	CHECK(flight.spell("hit",{n(1),n(1),o(40)}));
	CHECK(flight.spell("hit",{n(1),n(1),o(40)}));
	CHECK(hits==1 && ends==0);
	CHECK(flight.spell("step",{n(1),o(7),o(40)}));
	Runtime timer(call,report);
	CHECK(timer.restore(flight.checkpoint()));
	CHECK(hits==1 && ends==0);
	CHECK(timer.spell("step",{n(1),o(7),o(40)}));
	CHECK(hits==1 && ends==1 && reports.empty());
	CHECK(timer.spell("effect",{t("OnStats"),t("test"),n(1),o(40),n(2),n(1)}));
	CHECK(forbidden==0 && reports.size()==1);
	CHECK(!timer.spell("load",{}));
}

EI_TEST_CASE(testShowcaseSpellLua, "EI-Rebuild showcase Chain Spark and Ember Brand callbacks") {
	using namespace ei::missionlua;
	const char* root=std::getenv("EI_REBUILD_SHOWCASE");
	if(!root || !*root) return;
	auto n=Value::number;
	auto o=Value::object;
	auto t=Value::string;
	std::vector<float> hits;
	std::vector<int64_t> victims;
	std::map<std::string,float> vars;
	int burns=0, stats=0, applications=0, ends=0, bolts=0, sounds=0, missiles=0;
	Dispatch call=[&](const std::string& key,const std::vector<Value>& args) {
		if(key=="GetObjectID") return n(float(args[0].obj));
		if(key=="GSSetVar") vars[args[1].str]=args[2].num;
		if(key=="GSGetVar") return n(vars[args[1].str]);
		if(key=="~spell.FindUnits") return Value::groupOf({4001,4002,4003});
		if(key=="~spell.Missile") {
			++missiles;
			CHECK(args[1].num==missiles && args[6].obj==4000+missiles && args[10].str=="ChainSpark");
		}
		if(key=="~spell.Bolt") {
			++bolts;
			CHECK(args.size()==12 && args[1].obj==4000+bolts && args[5].obj==4001+bolts);
			CHECK(args[9].num==1.6f && args[10].num==14 && !args[11].num);
		}
		if(key=="~spell.Sound") {
			++sounds;
			CHECK(args.size()==8 && args[1].str=="magic\\lightning\\start.wav" && args[2].obj==4000+sounds);
			CHECK(args[6].num==10 && args[7].num==50);
		}
		if(key=="~spell.Apply") {
			++applications;
			CHECK(args[3].num==(applications<=3 ? 40 : 120));
		}
		if(key=="~spell.Damage") {
			victims.push_back(args[1].obj);
			hits.push_back(args[2].num);
			CHECK(args[3].str=="lightning");
		}
		if(key=="~spell.Stat") {
			++stats;
			CHECK(args[1].str=="Subtract" && args[2].str==(stats==1 ? "Haste" : "Strength"));
			CHECK(args[3].num==(stats==1 ? 1 : 5));
		}
		if(key=="~spell.EffectDamage") {
			++burns;
			CHECK(args[2].num==2 && args[3].str=="fire");
			return n(2);
		}
		if(key=="~spell.End") ++ends;
		return n(0);
	};
	Diagnostic report=[](const std::string& msg){std::printf("showcase: %s\n",msg.c_str());};
	auto start=[&](){return std::make_unique<Runtime>(call,report);};
	auto vm=start();
	auto restore=[&](){
		auto next=start();
		CHECK(next->restore(vm->checkpoint()));
		vm=std::move(next);
	};
	for(auto name:{"chain_spark","ember_brand"}) {
		std::ifstream f(std::string(root)+"/Res/spells/"+name+".lua",std::ios::binary);
		CHECK(f.good());
		std::string src((std::istreambuf_iterator<char>(f)),{});
		CHECK(vm->loadSpell(name,src));
	}
	CHECK(vm->spell("cast",{t("chain_spark"),n(1),o(7),o(4001),n(12),n(0),n(3),n(5),n(.8f),n(1)}));
	for(int i=1;i<=3;++i) {
		CHECK(missiles==i);
		CHECK(vm->spell("hit",{n(1),n(float(i)),o(4000+i)}));
		if(i==1) restore();
		for(int j=0;j<(i==3 ? 30 : 10);++j) CHECK(vm->spell("step",{n(1),o(7),o(4001)}));
	}
	CHECK(ends==1 && sounds==3 && bolts==2 && vars["chain_spark.strikes"]==3);
	CHECK(victims==std::vector<int64_t>({4001,4002,4003}));
	CHECK(hits.size()==3 && near(hits[0],12) && near(hits[1],7.2f) && near(hits[2],4.32f));
	CHECK(vm->spell("effect",{t("OnStats"),t("chain_spark"),n(1),o(4001),n(40),n(1)}));
	CHECK(vm->spell("cast",{t("ember_brand"),n(2),o(7),o(4001),n(5),n(120),n(1),n(0),n(1),n(1)}));
	CHECK(ends==2 && applications==4);
	auto effect=[&](const char* hook,int ticks){
		CHECK(vm->spell("effect",{t(hook),t("ember_brand"),n(2),o(4001),n(float(ticks)),n(5),t("expired")}));
	};
	effect("OnStats",120);
	effect("OnEffectApplied",120);
	for(int i=119;i>0;--i) {
		effect("OnEffectTick",i);
		if(i==65) restore();
	}
	effect("OnEffectEnded",0);
	CHECK(stats==2 && burns==5 && hits.size()==3 && applications==4 && ends==2);
	CHECK(vars["ember_brand.burns"]==5 && vars["ember_brand.lost"]==10 && vars["ember_brand.ended"]==1);
}

EI_TEST_CASE(testSpellPrototypeLua, "Scripted prototypes keep rune scaling and select their own recipients") {
	using namespace ei;
	using namespace ei::missionlua;
	DbRow row;
	row["script"].kind=DbValue::Kind::String;
	row["script"].s="chain_spark.lua";
	row["effect"].kind=DbValue::Kind::Number;
	row["effect"].n=12;
	spells::Spell spell;
	spell.proto=&row;
	spell.code="spark";
	spell.effect=24;
	spell.targets=6;
	spell.radius=7;
	CHECK(spells::directCast(spell));
	row["per_target"].kind=DbValue::Kind::Number;
	row["per_target"].n=1;
	CHECK(!spells::directCast(spell));
	row.erase("per_target");
	int calls=0;
	Runtime vm([&](const std::string& k,const std::vector<Value>& v) {
		if(k=="~spell.Damage") {
			++calls;
			CHECK(v[1].obj==4001 && v[2].num==24);
		}
		return Value{};
	},[](const std::string&){CHECK(false);});
	CHECK(vm.loadSpell("spark",R"(return {OnCast=function(c)
		assert(c.point.x==3 and c.from.y==2 and c.targetCount==6 and c.radius>=7 and c.radius<7.1 and c.power>1)
		c:Damage(c.target,c.damage,"lightning")
	end})"));
	CHECK(spells::startScript(vm,spell,1,7,4001,{1,2,3},{3,2,1}));
	CHECK(calls==1);
	const char* file=std::getenv("EI_REBUILD_SPELL_DATABASE");
	if(!file || !*file) return;
	auto archive=ResArchive::open(file);
	CHECK(archive!=nullptr);
	if(!archive) return;
	auto db=Database::load(*archive);
	const auto built=spells::parse(db,"spark{e1;a1;t1}");
	CHECK(built.proto && built.targets==6 && near(float(built.effect),24) && near(float(built.radius),7.06928f,.001f));
	CHECK(spells::directCast(built) && spells::offensive(db,"spark"));
	CHECK(play::spellPieceTexture(db,"spell:spark")==101);
	CHECK(built.subtype=="lightning" && built.proto && Database::text(*built.proto,"script")=="chain_spark.lua");
	CHECK(spells::startScript(vm,built,2,7,4001,{1,2,3},{3,2,1}));
	CHECK(calls==2);
}

EI_TEST_CASE(testMissionLuaLocalBindings, "Mission Lua point, object ID and console bindings follow EI-Rebuild signatures") {
	using namespace ei::missionlua;
	std::vector<std::string> lines;
	int calls=0;
	Runtime vm([&](const std::string &name,const auto &) {
		++calls;
		CHECK(name=="GetObject");
		return Value::object(123456789);
	},[&](const auto &line){lines.push_back(line);});
	CHECK(vm.load("points",R"(
        assert(DistancePointPoint(-3,4)==5 and DistancePointPoint(0,0)==0)
        assert(IsInSquare(1,2,1,1,2,2)==1 and IsInSquare(1,2,2,2,1,1)==0)
        assert(IsInSquare(1.000000001,1,0,0,1,1)==1 and IsInSquare(1,3,0,0,2,2)==0)
        assert(GetObjectStringID(GetObject(1))=="123456789" and GetObjectStringID(nil)=="")
        assert(not pcall(DistancePointPoint,1,2,3,4) and not pcall(IsInSquare,1,2))
        assert(not pcall(ConsoleFloat,"1") and not pcall(GetObjectStringID,NewGroup()))
        assert(not pcall(ConsoleString) and not pcall(ConsoleString,"ok",1))
        local part=string.rep("x",524289)
        assert(not pcall(ConsoleString,part,part))
        assert(select("#",ConsoleFloat(12.345678))==0)
        assert(select("#",ConsoleString("hello"," ","мир"))==0)
    )"));
	CHECK(vm.restore(vm.checkpoint()));
	CHECK(lines==std::vector<std::string>({"12.3457","hello мир"}) && calls==1);
}

EI_TEST_CASE(testMissionLuaSay, "Mission Lua Say bounds the full line before delivery and never repeats it on restore") {
	using namespace ei::missionlua;
	int calls = 0;
	Runtime vm([&](const std::string &name, const auto &args) {
		++calls;
		CHECK(name == "Say" && args.size() == 2 && args[0].str.size() == 1024 && args[1].str.size() == 1024);
		return Value{};
	}, [](const auto &) { CHECK(false); });
	CHECK(vm.load("announce", R"(
        local part = string.rep("x", 1024)
        assert(not pcall(Say) and not pcall(Say, "one", 2))
        assert(not pcall(Say, part, part, "!"))
        assert(select("#", Say(part, part)) == 0)
    )"));
	CHECK(vm.restore(vm.checkpoint()));
	CHECK(calls == 1);
}

EI_TEST_CASE(testMissionLuaSignatures, "Mission Lua checks typed and variadic keywords before dispatch") {
	using namespace ei::missionlua;
	int calls=0;
	Runtime vm([&](const std::string &name,const auto &args) {
		++calls;
		if (name=="GetObject") return Value::object(7);
		if (name=="GroupAdd") return Value::groupOf({7});
		return Value::number(float(args.size()));
	},[](const std::string &){CHECK(false);});
	std::string probe;
#define MISSION_BIND(keyword, name, signature) probe += "assert(type(" #name ")=='function')\n";
#include "../mission_bindings.inl"
#undef MISSION_BIND
	CHECK(vm.load("signatures",probe+R"(
        assert(not pcall(GetObject,"7") and not pcall(GetObject,7,8))
        assert(not pcall(GetObjectByID,7) and not pcall(IsAlive,NewGroup()))
        assert(not pcall(GroupUnion,nil,nil) and not pcall(SetGameVar,1,"key"))
        assert(not pcall(Random) and not pcall(Random,1,nil) and not pcall(Random,1,2,3))
        assert(not pcall(Add,1) and not pcall(Add,1,2,"3"))
        assert(not pcall(SetParticleInput,1,"x",2,3,"4"))
        assert(Random(1)==1 and Random(1,2)==2 and Add(1,2,3,4)==4)
        assert(IsAlive(nil)==1 and IsAlive(GetObject(7))==1)
        assert(#GroupUnion(NewGroup(),NewGroup())==1)
        assert(select("#",SetGameVar(0,"key",1))==0)
        assert(select("#",SetParticleInput(1,"x",2))==0)
        assert(select("#",SetParticleInput(1,"x",2,3))==0)
        assert(select("#",SetParticleInput(1,"x",2,3,4))==0)
    )"));
	CHECK(calls==11 && vm.restore(vm.checkpoint()) && calls==11);
}

EI_TEST_CASE(testRebirthMath, "Rebirth arithmetic keeps variadic arguments and numeric conditions") {
	using namespace ei::script;
	VM vm(Program{},nullptr);
	VM::Instance frame;
	auto number=[&](const std::string& name,std::initializer_list<float> values){
		Node op;
		op.kind=Node::Call;
		op.text=name;
		for(float x:values){ Node n; n.num=x; op.args.push_back(n); }
		return vm.eval(op,frame).num;
	};
	CHECK(number("Add",{1,2,4})==7 && number("Mul",{2,3,4})==24);
	CHECK(number("Max",{6,5,8})==8 && number("Min",{6,5,1})==1);
	CHECK(number("And",{1,.99f})==0 && number("Or",{.5f,-1})==1);
	CHECK(number("Round",{-2.5f})==-3 && number("Abs",{-4})==4);
	CHECK(number("Floor",{-1.5f})==-2 && number("Ceil",{-1.5f})==-1);
	CHECK(number("Pow",{2,4})==16 && number("Sin",{0})==0 && number("Cos",{0})==1);
	CHECK(number("Random",{7,4})==7 && number("Random",{3,9})==3);
}
