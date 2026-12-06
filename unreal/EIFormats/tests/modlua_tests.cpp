#include "../EIFormats_modlua.h"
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
