#include "../EIFormats.h"
#include "../EIScript.h"
#include "ei_test.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

// GH-305: in a co-op campaign a story check on the host's hero (GetObjectByName("Hero"), GetUnitOfPlayer(0, 0)) never
// counted a guest's hero: zone1's "reach the dragon" step (VCheck#0#296) and its tutorial and quest steps waited for
// the host's hero alone. admitCoopHeroChecks gives such a block one condition, RemakeCoopAny, met by the authored
// conditions or by the same conditions with another player's hero read as the host's.
namespace {
using namespace ei::script;

struct CoopHeroHost : Host {
	std::map<int64_t, Point2> at{{1, {0, 0}}, {2, {50, 50}}, {3, {90, 90}}};
	std::vector<int64_t> guests{2};
	std::map<int64_t, bool> blocked;
	bool valid(int64_t id) const override { return at.count(id) != 0; }
	std::vector<int64_t> coopHeroes() const override { return guests; }
	bool position(int64_t id, float& x, float& y) const override {
		const auto p = at.find(id);
		if (p == at.end()) return false;
		x = p->second.x;
		y = p->second.y;
		return true;
	}
	Value call(const std::string& name, const std::vector<Value>& a, bool& known) override {
		if (name == "GetUnitOfPlayer") return VM::num(a[0]) == 0 && VM::num(a[1]) == 0 ? Value::object(1) : Value();
		if (name == "GetObjectByName") return Value::object(VM::text(a[0]) == "Dragon" ? 3 : 1);
		if (name == "GetX" || name == "GetY") {
			const Point2 p = at.at(a[0].obj);
			return Value::number(name == "GetX" ? p.x : p.y);
		}
		if (name == "DistanceUnitPoint" || name == "DistanceUnitUnit") {
			const Point2 p = at.at(a[0].obj);
			const Point2 q = name == "DistanceUnitPoint" ? Point2{VM::num(a[1]), VM::num(a[2])} : at.at(a[1].obj);
			return Value::number(std::hypot(p.x - q.x, p.y - q.y));
		}
		if (name == "GetObjectID") return Value::number(float(a[0].obj));
		if (name == "IsUnitBlocked") return Value::number(blocked[a[0].obj] ? 1.f : 0.f);
		known = false;
		return {};
	}
};

const char* kChecks = R"(
	GlobalVars( NULL:object, Dragon:object, near:float, dragon:float, box:float, far:float, notnear:float, same:float,
		stuck:float, any:float )
	DeclareScript Near(this:object)
	DeclareScript AtDragon(this:object)
	DeclareScript Box(this:object)
	DeclareScript Far(this:object)
	DeclareScript NotNear(this:object)
	DeclareScript Same(this:object)
	DeclareScript Stuck(this:object)
	Script Near( if( IsLess(DistanceUnitPoint(GetUnitOfPlayer(0,0),50,52),3) ) then( KillScript() near = 1 ) )
	Script AtDragon( if( IsLess(DistanceUnitUnit(GetObjectByName("Hero"),Dragon),10) ) then( KillScript() dragon = 1 ) )
	Script Box( if( IsLess(GetX(GetUnitOfPlayer(0,0)),60) IsGreater(GetX(GetUnitOfPlayer(0,0)),40)
		IsLess(GetY(GetUnitOfPlayer(0,0)),95) IsGreater(GetY(GetUnitOfPlayer(0,0)),85) ) then( KillScript() box = 1 ) )
	Script Far( if( IsGreater(DistanceUnitPoint(GetUnitOfPlayer(0,0),0,0),31) ) then( KillScript() far = 1 ) )
	Script NotNear( if( Not(IsLess(DistanceUnitPoint(GetUnitOfPlayer(0,0),0,0),3)) ) then( KillScript() notnear = 1 ) )
	Script Same( if( IsEqual(GetObjectID(GetUnitOfPlayer(0,0)),GetObjectID(Dragon)) ) then( KillScript() same = 1 ) )
	Script Stuck( if( IsUnitBlocked(GetObjectByName("hero")) ) then( KillScript() stuck = 1 ) )
	WorldScript( Dragon = GetObjectByName("Dragon") Near(NULL) AtDragon(NULL) Box(NULL) Far(NULL) NotNear(NULL)
		Same(NULL) Stuck(NULL) )
)";

bool wrapped(const Program& p, const char* name) {
	const auto& conds = p.scripts.at(name).blocks[0].conds;
	return conds.size() == 1 && conds[0].kind == Node::Call && conds[0].text == "RemakeCoopAny";
}
float global(const VM& vm, const char* name) {
	const auto g = vm.globals.find(name);
	return g == vm.globals.end() ? -1.f : VM::num(g->second);
}
void run(VM& vm, int ticks) {
	for (int i = 0; i < ticks; ++i) vm.tick(Poll);
}
}  // namespace

EI_TEST_CASE(testCoopHeroChecksAdmission, "co-op: story checks on the host's hero admit only near, area and blocked reads") {
	Program program = Program::parse(kChecks, "gz1g");
	CHECK(program.errors.empty());
	CHECK(!wrapped(program, "Near"));  // parse alone leaves the authored form
	admitCoopHeroChecks(program);
	CHECK(program.coopHeroChecks);
	for (const char* name : {"Near", "AtDragon", "Box", "Stuck"}) CHECK(wrapped(program, name));
	for (const char* name : {"Far", "NotNear", "Same"}) CHECK(!wrapped(program, name));  // stay as authored
	CHECK(program.scripts.at("Box").blocks[0].conds[0].args.size() == 9);  // one hero meets all four bounds
	admitCoopHeroChecks(program);  // a second pass changes nothing
	CHECK(program.scripts.at("Box").blocks[0].conds[0].args.size() == 9);
	// A .mob merged into an admitted program is admitted too (a side quest, AddMob).
	mergeScript(program, R"(
		GlobalVars( q:float )
		DeclareScript QuestStep(this:object)
		Script QuestStep( if( IsLess(DistanceUnitPoint(GetUnitOfPlayer(0,0),9,9),3) ) then( KillScript() q = 1 ) )
		WorldScript( QuestStep(NULL) ))", "z1q", "q:z1q");
	CHECK(wrapped(program, "QuestStep"));
}

EI_TEST_CASE(testCoopHeroChecksGuestMeets, "co-op: a guest's hero meets the host's story checks; far and identity checks stay the host's") {
	Program program = Program::parse(kChecks, "gz1g");
	admitCoopHeroChecks(program);
	CoopHeroHost host;
	VM vm(program, &host);
	vm.start();
	run(vm, 3);
	// The host's hero at (0, 0), the guest's at (50, 50): 2 m from the step's point, 70 m from the dragon.
	CHECK(global(vm, "near") == 1);  // before: 0 while the host's hero stood away
	CHECK(global(vm, "dragon") != 1);
	CHECK(global(vm, "box") != 1);
	CHECK(global(vm, "far") != 1 && global(vm, "notnear") != 1 && global(vm, "same") != 1);
	// Within 10 m of the dragon, in the box: one hero meets all four bounds.
	host.at[2] = {88, 88};
	run(vm, 3);
	CHECK(global(vm, "dragon") == 1);
	CHECK(global(vm, "box") != 1);  // x 88 is outside 40..60
	host.at[2] = {50, 90};
	run(vm, 3);
	CHECK(global(vm, "box") == 1);
	// Far and Not-near read the host's hero only: the guest far away does not meet them.
	CHECK(global(vm, "far") != 1 && global(vm, "notnear") != 1);
	host.blocked[2] = true;
	run(vm, 3);
	CHECK(global(vm, "stuck") == 1);
}

EI_TEST_CASE(testCoopHeroChecksSoloUnchanged, "co-op: without another player's hero the admitted checks behave as authored") {
	Program program = Program::parse(kChecks, "gz1g");
	admitCoopHeroChecks(program);
	CoopHeroHost host;
	host.guests.clear();
	host.at[2] = {50, 52};
	VM vm(program, &host);
	vm.start();
	run(vm, 3);
	CHECK(global(vm, "near") != 1);
	host.at[1] = {50, 51};  // the host's own hero
	run(vm, 3);
	CHECK(global(vm, "near") == 1);
}

EI_TEST_CASE(testCoopHeroChecksShippedZone1, "co-op: the shipped zone1 admits its dragon and quest steps, not its far checks") {
	const char* env = std::getenv("EI_GAME");
	const std::string root = env ? env : "C:/projects/local/runtime/reference/evil-islands-en-native";
	ei::GameData game;
	if (!game.open(root)) {
		std::printf("  SKIP base game data absent at %s\n", root.c_str());
		return;
	}
	const ei::Mob mob = ei::Mob::load(game.readFile("maps/zone1.mob"));
	Program program = Program::parse(mob.scriptText, "gz1g");
	CHECK(program.errors.empty());
	admitCoopHeroChecks(program);
	// "Reach the dragon" (q.gz1g.q0g.1), the quest steps and the tutorial's walk and blocked steps.
	for (const char* name : {"VCheck#0#296", "VCheck#0#299", "VCheck#0#265", "VCheck#0#201", "VCheck#0#212", "VCheck#0#309"})
		CHECK(wrapped(program, name));
	// The tutorial's "walked away" steps read a greater distance: the host's own hero.
	for (const char* name : {"VCheck#0#253", "VCheck#0#258"}) CHECK(!wrapped(program, name));
	// Per-hero checks on `this` (VCheck#0#1, the peasants' flight) were already every hero's...
	CHECK(!wrapped(program, "VCheck#0#1"));
	// ...of the heroes there 6 s after the start: a later participant is armed by the late-join watcher.
	const auto join = program.trapJoins.find("VTriger#0#13");
	CHECK(join != program.trapJoins.end()
		&& join->second.children == std::vector<std::string>({"VCheck#0#1", "VCheck#0#10", "VCheck#0#299"}));
	CHECK(Program::parse(mob.scriptText, "gz2g").trapJoins.empty());
	CHECK(Program::parse(mob.scriptText, "gz1g", true).trapJoins.empty());
}

namespace {
struct RuinsHost : Host {
	std::vector<PrisonActor> party{{1, "h:0", 0, true}};
	bool valid(int64_t id) const override { return id != 0; }
	std::vector<PrisonActor> prisonActors() const override { return party; }
	Value call(const std::string&, const std::vector<Value>&, bool& known) override {
		known = false;
		return {};
	}
};
std::vector<int64_t> armedFor(const VM& vm, const char* child) {
	std::vector<int64_t> out;
	for (const auto& i : vm.instancesNow())
		if (i->name == child && !i->killed) out.push_back(i->locals.at("this").obj);
	std::sort(out.begin(), out.end());
	return out;
}
}  // namespace

EI_TEST_CASE(testRuinsHeroChecksLateGuest, "co-op: zone1's per-hero checks arm a guest who joins after the start") {
	// The shipped registration's form (zone1.mob VTriger#0#13); the children wait so the armed ones can be counted.
	const char* ruins = R"(
		GlobalVars( NULL:object, VSS#i#val:object, Heroes:group )
		DeclareScript VTriger#0#13(this:object)
		DeclareScript VCheck#0#1(this:object)
		DeclareScript VCheck#0#10(this:object)
		DeclareScript VCheck#0#299(this:object)
		Script VTriger#0#13( if() then( KillScript()
			For(VSS#i#val, Heroes)( VCheck#0#1(VSS#i#val) VCheck#0#10(VSS#i#val) VCheck#0#299(VSS#i#val) ) ) )
		Script VCheck#0#1( if(0) then( KillScript() ) )
		Script VCheck#0#10( if(0) then( KillScript() ) )
		Script VCheck#0#299( if(0) then( KillScript() ) )
		WorldScript( VTriger#0#13(NULL) )
	)";
	const Program program = Program::parse(ruins, "gz1g");
	CHECK(program.errors.empty() && program.trapJoins.count("VTriger#0#13") == 1);
	RuinsHost host;
	VM vm(program, &host);
	vm.globals["Heroes"] = Value::groupOf({1});
	vm.start();
	run(vm, 2);
	for (const char* child : {"VCheck#0#1", "VCheck#0#10", "VCheck#0#299"}) CHECK(armedFor(vm, child) == std::vector<int64_t>({1}));
	host.party.push_back({2, "g:2", -1, true});  // a guest joins
	run(vm, 2);
	for (const char* child : {"VCheck#0#1", "VCheck#0#10", "VCheck#0#299"})
		CHECK(armedFor(vm, child) == std::vector<int64_t>({1, 2}));  // before: the guest had none
	run(vm, 2);
	CHECK(armedFor(vm, "VCheck#0#1") == std::vector<int64_t>({1, 2}));  // once each
}
