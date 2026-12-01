// Port audit AUD-a38f097: eight condition builtins of the original evaluator (0x4b41e0) fell through to the unknown
// call (null, read as 0). Cases from tools/parity/cases_ext_quest_query.py; the answers are the decompile's
// (0x51/0x52 the stat record, a dead unit's too; 0x65 +0x250; 0x6a every member; 0x8f -1 without a unit; 0xaa the
// raw night value; 0xbb inclusive with the corners as given; 0xe1 a player's record, 0 for none).
#include "../EIFormats_script_queries.h"
#include "../EIScript.h"
#include "ei_test.h"

#include <map>
#include <string>
#include <vector>

using namespace ei;

namespace {
class Facts : public script::QueryFacts {
public:
	float night = 0;
	std::map<int64_t, script::ObjectFacts> units;
	script::ObjectFacts object(int64_t id) const override {
		const auto it = units.find(id);
		return it == units.end() ? script::ObjectFacts{} : it->second;
	}
	float groundHeight(float, float) const override { return 0; }
	double quantizedHeight(float, float) const override { return 0; }
	int leverState(int64_t) const override { return 0; }
	float money() const override { return 0; }
	bool hasQuestItem(const script::Value&) const override { return false; }
	float worldHour() const override { return 12; }
	int partyCount() const override { return 0; }
	int64_t partyMember(int) const override { return 0; }
	bool partyMemberAlive(int) const override { return false; }
	bool rosterAway() const override { return false; }
	float nightValue() const override { return night; }
	int lootItems(int player) const override { return player == 0 ? 7 : 0; }
};

float ask(const Facts& w, const char* name, std::vector<script::Value> args) {
	script::Value out;
	CHECK(script::objectQuery(name, args, w, out));
	return script::VM::num(out);
}
script::Value n(float v) { return script::Value::number(v); }
script::Value o(int64_t id) { return script::Value::object(id); }

// Sum through the VM: HP per member from the query rules.
struct SumHost : script::Host {
	Facts facts;
	script::Value call(const std::string& name, const std::vector<script::Value>& a, bool& known) override {
		if (name == "GetObject") return script::Value::object(a.empty() ? 0 : int64_t(script::VM::num(a[0])));
		script::Value out;
		if (script::objectQuery(name, a, facts, out)) return out;
		known = false;
		return script::Value();
	}
	bool valid(int64_t id) const override { return id > 0; }
};
const char* const Sums = R"q(GlobalVars ( G : group, None : group, g : object, hp : float, alive : float, lit : float, empty : float )
WorldScript
(
	AddObject( G, GetObject( 10 ) )
	AddObject( G, GetObject( 11 ) )
	AddObject( G, GetObject( 12 ) )
	hp = Sum( g, G, HP( g ) )
	alive = Sum( g, G, IsAlive( g ) )
	lit = Sum( g, G, 2.5 )
	empty = Sum( g, None, HP( g ) )
)
)q";
}  // namespace

EI_TEST_CASE(testScriptQueryBuiltins, "script queries: the original's eight condition builtins") {
	Facts w;
	script::ObjectFacts hero;
	hero.exists = hero.unit = hero.alive = true;
	hero.mana = 7.5f;
	hero.maxMana = 30;
	hero.player = 2;
	hero.aiClass = 3;
	w.units[1] = hero;
	script::ObjectFacts dead = hero;
	dead.alive = false;
	w.units[2] = dead;
	CHECK(ask(w, "Mana", {o(1)}) == 7.5f && ask(w, "MaxMana", {o(1)}) == 30.f);
	CHECK(ask(w, "Mana", {o(2)}) == 7.5f);  // a dead unit keeps its record
	CHECK(ask(w, "Mana", {o(9)}) == 0.f && ask(w, "MaxMana", {script::Value()}) == 0.f);
	CHECK(ask(w, "GetPlayer", {o(1)}) == 2.f && ask(w, "GetPlayer", {o(9)}) == 0.f);
	CHECK(ask(w, "GetAIClass", {o(1)}) == 3.f && ask(w, "GetAIClass", {o(9)}) == -1.f);
	w.night = 0.25f;
	CHECK(ask(w, "IsNight", {}) == 0.25f);  // the value itself, not a flag
	// IsInSquare(x, y, x1, y1, x2, y2): the edges are in, a hair outside is out, reversed corners hold nothing.
	CHECK(ask(w, "IsInSquare", {n(5), n(5), n(0), n(0), n(10), n(10)}) == 1.f);
	CHECK(ask(w, "IsInSquare", {n(0), n(0), n(0), n(0), n(10), n(10)}) == 1.f);
	CHECK(ask(w, "IsInSquare", {n(10), n(10), n(0), n(0), n(10), n(10)}) == 1.f);
	CHECK(ask(w, "IsInSquare", {n(-0.000001f), n(5), n(0), n(0), n(10), n(10)}) == 0.f);
	CHECK(ask(w, "IsInSquare", {n(5), n(11), n(0), n(0), n(10), n(10)}) == 0.f);
	CHECK(ask(w, "IsInSquare", {n(5), n(5), n(10), n(10), n(0), n(0)}) == 0.f);
	CHECK(ask(w, "IsInSquare", {n(0), n(0), n(0), n(0), n(0), n(0)}) == 1.f);
	CHECK(ask(w, "GetLootItemsCount", {n(0)}) == 7.f && ask(w, "GetLootItemsCount", {n(1)}) == 0.f);
	CHECK(ask(w, "GetLootItemsCount", {n(0.9f)}) == 7.f);  // the player truncates

	SumHost host;
	for (int k = 0; k < 3; ++k) {
		script::ObjectFacts m;
		m.exists = m.unit = true;
		m.alive = k != 1;
		m.hp = float(5 + 5 * k);
		host.facts.units[10 + k] = m;
	}
	script::VM vm(script::Program::parse(Sums), &host);
	vm.start();
	for (int i = 0; i < 3; ++i) vm.tick(0.055f);
	CHECK(script::VM::num(vm.globals["hp"]) == 30.f);  // the dead member's HP counts too
	CHECK(script::VM::num(vm.globals["alive"]) == 2.f);
	CHECK(script::VM::num(vm.globals["lit"]) == 7.5f);
	CHECK(script::VM::num(vm.globals["empty"]) == 0.f);
	CHECK(vm.globals["g"].kind == script::Value::Obj && vm.globals["g"].obj == 12);  // the iterator keeps the last
}

namespace {
struct SeatHost : script::Host {
	int seats = 1;  // players 0 .. seats - 1
	script::Value call(const std::string&, const std::vector<script::Value>&, bool& known) override {
		known = false;
		return script::Value();
	}
	bool valid(int64_t id) const override { return id > 0; }
	bool playerExists(int player) const override { return player >= 0 && player < seats; }
};
const char* const Vars = R"q(GlobalVars ( got : float, mine : float )
WorldScript
(
	GSSetVar( 0, "a", 1 )
	GSSetVar( 1, "p", 4 )
	GSSetVarMax( 1, "q", 5 )
	GSDelVar( 1, "a" )
	got = GSGetVar( 1, "a" )
	mine = GSGetVar( 0, "a" )
)
)q";
std::map<std::string, float> runVars(int seats, float& got, float& mine) {
	SeatHost host;
	host.seats = seats;
	script::VM vm(script::Program::parse(Vars), &host);
	vm.start();
	vm.tick(0.055f);
	got = script::VM::num(vm.globals["got"]);
	mine = script::VM::num(vm.globals["mine"]);
	return vm.campaign();
}
}  // namespace

EI_TEST_CASE(testScriptMissingPlayerVars, "script queries: GS variables of a missing player do nothing") {
	// AUD-ae71632: in single player GSSetVar(1, "p", 4) wrote the shared store and GSDelVar(1, "a") deleted player
	// zero's "a". The original's absent player 1 leaves the table alone (absent_player_one).
	float got = -1, mine = -1;
	auto solo = runVars(1, got, mine);
	CHECK(!solo.count("p") && !solo.count("q") && solo.count("a") && solo["a"] == 1.f);
	CHECK(got == 0.f && mine == 1.f);
	// A seated co-op player shares the campaign's store.
	auto coop = runVars(2, got, mine);
	CHECK(coop.count("p") && coop["p"] == 4.f && coop.count("q") && coop["q"] == 5.f && !coop.count("a"));
	CHECK(got == 0.f && mine == 0.f);
}
