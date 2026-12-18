#include "../EIFormats_modlua.h"
#include "../EIFormats_lmp.h"
#include "ei_test.h"
using namespace ei::modlua;

namespace {
Bundle fixture(const std::string& source, const std::string& id = "fixture") {
	Bundle b;
	b.id = id;
	b.entry = "main";
	b.hooks = {"experience_reward"};
	b.sources["main"] = source;
	return b;
}
Transform reward(const std::vector<Bundle>& bundles, double v = 100.0) {
	Value context = Value::makeObject();
	context.object["source"] = Value::makeString("kill");
	return transform(bundles, "experience_reward", v, context, "cursed_lands", "single_player");
}
}  // namespace

EI_TEST_CASE(testModLuaFormulas, "mod_formula.gd / ModLuaKernel: bounded, stateless formulas and their failures") {
	// The example: a multiplier option, the context's campaign and mode.
	Bundle expedition = fixture("local m = require('scale')\nfunction experience_reward(v,c,o) assert(c.campaign=='cursed_lands' and c.mode=='single_player' and c.source=='kill'); return m.apply(v, o.multiplier) end");
	expedition.sources["scale"] = "return { apply = function(v, k) return v * (k or 1) + 50 end }";
	expedition.options["multiplier"] = 2;
	CHECK(activate(expedition).ok);
	Transform t = reward({expedition});
	CHECK(t.ok && t.value == 250.0 && t.invocations == 1);
	CHECK(reward({expedition}).value == 250.0);  // the same run repeats

	// A fresh state per call: globals and captured locals start again.
	Bundle stateless = fixture("local count=0\nfunction experience_reward(v,c,o) count=count+1; c.source='mutated'; return v+count end");
	for (int i = 0; i < 3; ++i) CHECK(reward({stateless}).value == 101.0);
	// Chained in order: each takes the previous result.
	CHECK(reward({stateless, expedition}).value == 2 * 101.0 + 50);

	// No filesystem, process, loader, clock or random.
	Bundle isolated = fixture("function experience_reward(v,c,o) assert(io==nil and os==nil and debug==nil and package==nil and loadfile==nil and dofile==nil and loadstring==nil and load==nil and coroutine==nil and collectgarbage==nil and print==nil and math.random==nil and string.dump==nil); return v end");
	CHECK(reward({isolated}).ok && reward({isolated}).value == 100.0);
	CHECK(reward({fixture("function experience_reward(v,c,o) return 0 end")}).value == 0.0);

	// Activation refuses a missing function and a cyclic module.
	CHECK(!activate(fixture("function not_the_hook() return 1 end")).ok);
	Bundle cyclic = fixture("require('main')");
	CHECK(!activate(cyclic).ok);
	Bundle missingModule = fixture("require('nowhere')\nfunction experience_reward(v) return v end");
	CHECK(!activate(missingModule).ok);
	Bundle bytecode = fixture(std::string("\x1bLua", 4));
	CHECK(!activate(bytecode).ok);

	// Failures name the package and hook and return no value.
	for (const char* source : {"function experience_reward(v,c,o) return 'bad' end", "function experience_reward(v,c,o) return 0/0 end",
			 "function experience_reward(v,c,o) return 1000000001 end", "function experience_reward(v,c,o) while true do end end",
			 "function experience_reward(v,c,o) local t={} for i=1,1000 do t[i]=string.rep('x',1048576) end return v end",
			 "function experience_reward(v,c,o) error('stop') end",
			 "function experience_reward(v,c,o) return string.find(string.rep('a',200000), string.rep('a?',200000)..string.rep('a',200000)) and v end"}) {
		const Transform f = reward({expedition, fixture(source, "bad")});
		CHECK(!f.ok && f.value == 100.0 && f.error.rfind("bad / experience_reward: ", 0) == 0);
	}
	// Each hook's own range.
	Bundle revival = fixture("function revival_seconds(v,c,o) return v*2 end");
	revival.hooks = {"revival_seconds"};
	CHECK(transform({revival}, "revival_seconds", 5, Value::makeObject(), "lost_in_astral", "campaign_coop").value == 10.0);
	CHECK(!transform({revival}, "revival_seconds", 20, Value::makeObject(), "lost_in_astral", "campaign_coop").ok);  // 40 > 30
	// A hook the bundle does not declare does not run it.
	CHECK(transform({revival}, "experience_reward", 7, Value::makeObject(), "cursed_lands", "single_player").invocations == 0);

	// Results are plain data; tables come back as objects.
	Kernel k;
	CHECK(k.configure({{"main", "function f(a) return {x=a.y, [1]=true} end"}}, "main").ok);
	Value arg = Value::makeObject();
	arg.object["y"] = Value::makeNumber(3);
	const Result r = k.invoke("f", {arg});
	CHECK(r.ok && r.value.isObject() && r.value.get("x") && r.value.get("x")->number == 3 && r.value.get("1") && r.value.get("1")->boolean);
	CHECK(!k.invoke("missing", {}).ok && k.memoryUsed() > 0);
	// AUD-66de2e3: table keys are held to the string cap and the conversion budget as values are.
	Kernel keys;
	CHECK(keys.configure({{"main",
		"function huge() return {[string.rep('k', 1048577)] = 1} end\n"
		"function many() local t = {} for i = 1, 20 do t[string.rep('k', 131072) .. i] = i end return t end\n"
		"function fine() return {[string.rep('k', 1024)] = 1} end"}}, "main").ok);
	CHECK(!keys.invoke("huge", {}).ok);
	CHECK(!keys.invoke("many", {}).ok);
	CHECK(keys.invoke("fine", {}).ok);
}

EI_TEST_CASE(testModLuaSavedOptionOverrides, "AUD-e382fbb: a save's option values override in place, nothing copied") {
	// Two packages; only the first declares the hook. The save's own values for each package reach only that package,
	// over its mounted option, and the mounted bundles are left as they were.
	Bundle scaled = fixture("function experience_reward(v,c,o) return v * o.k end", "scaled");
	scaled.options["k"] = 2;
	Bundle other = fixture("function rest_cost(v,c,o) return v end", "other");
	other.hooks = {"rest_cost"};
	other.sources["main"] += "\n-- " + std::string(1 << 20, 'x');  // a 1 MiB package the hook never needs
	const std::vector<Bundle> mounted = {scaled, other};
	Value context = Value::makeObject();
	CHECK(transform(mounted, "experience_reward", 100.0, context, "cursed_lands", "single_player").value == 200.0);
	OptionOverrides saved;
	saved["scaled"]["k"] = 3;
	saved["other"]["k"] = 7;
	const Transform t = transform(mounted, "experience_reward", 100.0, context, "cursed_lands", "single_player", &saved);
	CHECK(t.ok && t.value == 300.0 && t.invocations == 1);
	CHECK(mounted[0].options.at("k") == 2.0);  // the mount keeps its own value
	OptionOverrides elsewhere;
	elsewhere["other"]["k"] = 7;
	CHECK(transform(mounted, "experience_reward", 100.0, context, "cursed_lands", "single_player", &elsewhere).value == 200.0);
}

EI_TEST_CASE(testModLuaData, "GH-334: Lua table validation, chaining, speed and character rules") {
	using namespace ei::lmp;
	Bundle speed = fixture("function game_speed_multiplier(v,c,o) return c.speed_mode==1 and 3 or v*1.5 end");
	speed.hooks = {"game_speed_multiplier"};
	Value context = Value::makeObject();
	context.object["speed_mode"] = Value::makeNumber(1);
	CHECK(transform({speed}, speed.hooks[0], 55./27., context, "cursed_lands", "campaign_coop").value == 3);
	CHECK(transform({speed}, speed.hooks[0], 1, {}, "cursed_lands", "single_player").value == 1.5);
	CHECK(!transform({speed}, speed.hooks[0], 4, {}, "cursed_lands", "single_player").ok);
	const std::string hookName = "lmp_character_attributes";
	auto attributes = [&](std::string code) {
		auto b = fixture("function " + hookName + "(v,c,o) " + code + " end");
		b.hooks = {hookName};
		return b;
	};
	const auto first = attributes("v.min=10; v.max=50; return v");
	auto apply = [&](const Bundle& next) {
		return transformData({first, next}, hookName, AttributeRules{}.table(), {}, "cursed_lands",
			"original_multiplayer", [](Value& v) { return AttributeRules{}.read(v); });
	};
	const auto result = apply(attributes("assert(v.min==10 and c.mode=='original_multiplayer'); v.total=100; return v"));
	Character c;
	CHECK(result.ok && result.invocations == 2 && c.attributes.read(result.value));
	CHECK(pointsLeft(c) == 25);
	for (int i = 0; i < 25; ++i) CHECK(stepAttr(c, 0, 1));
	CHECK(validAttributes(c) && c.str == 50 && !stepAttr(c, 0, 1));
	CHECK(c.fat <= 1 && c.muscle <= 1);
	c.str = 51; c.dex = 24;
	CHECK(!validAttributes(c));
	for (auto bad : {"v.total=74", "v.total=151", "v.min=26", "v.max=10", "v.default=2.5", "v.foo=0", "v.min=nil", "v=2"}) {
		auto failed = apply(attributes(std::string(bad) + "; return v"));
		CHECK(!failed.ok && failed.value.get("min")->number == AttrMin);
	}
	Kernel k;
	CHECK(k.configure({{"main", "function seq() local a={} for i=12,1,-1 do a[i]=i end return {nested=a} end "
		"function badtext() return {string.char(255)} end function badkey() return {[string.char(0)]=1} end "
		"function gap() return {[2]=1} end function mixed() return {[1]=1,x=2} end"}}, "main").ok);
	auto list = k.invoke("seq", {}, true);
	CHECK(list.ok && list.value.get("nested")->array.size() == 12 && list.value.get("nested")->array[10].number == 11);
	CHECK(!k.invoke("badtext", {}, true).ok && !k.invoke("badkey", {}, true).ok);
	CHECK(!k.invoke("gap", {}, true).ok && !k.invoke("mixed", {}, true).ok);
}

EI_TEST_CASE(testModLuaNetworkBases, "GH-334: mounted base order, title and ordered traders and introductions") {
	using namespace ei::lmp;
	const auto ids = networkBases(ei::daylight::parseCampaign(
		"#zone bz5mpg gipat brief\n#exit 1\nMPGame1 1\n#zone skip gipat brief\n#exit 1\nother 1\n"
		"#zone bz1mpg gipat brief\n#exit 1\nMPGame1 1\n"));
	CHECK((ids == std::vector<std::string>{"bz5mpg", "bz1mpg"}));
	BaseConfig config("bz5mpg");
	auto a = fixture("function lmp_base_config(v) v.title_key='string test'; v.trader_vars={'b.a.constr_1','b.b.constr_2'}; return v end");
	auto b = fixture("function lmp_base_config(v) table.insert(v.trader_vars,1,'b.c.constr_3'); return v end");
	a.hooks = b.hooks = {"lmp_base_config"};
	auto result = transformData({a,b}, a.hooks[0], config.table(), {}, "cursed_lands", "original_multiplayer",
		[](Value& v) { return BaseConfig("bz5mpg").read(v); });
	CHECK(result.ok && config.read(result.value) && config.title == "string test" && config.intros.empty());
	CHECK((config.traders == std::vector<std::string>{"b.c.constr_3","b.a.constr_1","b.b.constr_2"}));
	CHECK(BaseConfig("bz1mpg").title == "string lmp_allod_name_0");
}

EI_TEST_CASE(testModLuaGameplayRanges, "GH-334: gameplay hooks keep the caller value on invalid results") {
	for (const char* name : {"armor_minimum_fraction","friendly_fire_allowed","friendly_fire_damage_multiplier","coop_health_multiplier",
			"coop_damage_multiplier","unit_actions","experience_share","companion_experience","lmp_quests_per_location"}) {
		auto invoke = [&](const std::string& code) {
			auto b = fixture("function " + std::string(name) + "(v,c,o) return " + code + " end");
			b.hooks = {name};
			return transform({b}, name, 1, {}, "cursed_lands", "campaign_coop");
		};
		CHECK(invoke("v").ok);
		CHECK(!invoke("-1").ok && !invoke("1e12").ok);
		if (hook(name)->integral) CHECK(!invoke("1.5").ok);
	}
}
