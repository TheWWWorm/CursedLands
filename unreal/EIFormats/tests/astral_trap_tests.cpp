#include "../EIFormats.h"
#include "../EIScript.h"
#include "ei_test.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

// AUD-fba4bbd: zone13's Path to the Healer traps arm a child per member of Heroes when anyone reaches the
// area; a participant who arrives later was never armed and walked through. story_coop_traps.gd
// apply_astral_registration arms each later participant once, until the quest step is 2.
namespace {
using namespace ei::script;

// The shipped roots' form (LiA zone13.mob Trap#0#1 / Trap#1#1); the area test is a variable here, and the
// children wait so that the armed ones can be counted.
const char* kZone13 = R"(
	GlobalVars( NULL:object, VSS#i#val:object, Heroes:group )
	DeclareScript Trap#0#1(this:object)
	DeclareScript Trap#0#2(this:object)
	DeclareScript Trap#0#3(this:object)
	DeclareScript Trap#1#1(this:object)
	DeclareScript Trap#1#2(this:object)
	DeclareScript Trap#1#3(this:object)
	Script Trap#0#1( if( IsEqual(GSGetVar(0,"in1"),1) Not(IsEqual(GSGetVar(0,"q.gz13g.q17g.2"),2)) )
		then( KillScript() For(VSS#i#val, Heroes)( Trap#0#2(VSS#i#val) ) ) )
	Script Trap#0#2( if(0) then( KillScript() Trap#0#3(this) ) )
	Script Trap#0#3( if() then( KillScript() InflictDamage(this, 2000) ) )
	Script Trap#1#1( if( IsEqual(GSGetVar(0,"in2"),1) Not(IsEqual(GSGetVar(0,"q.gz13g.q17g.4"),2)) )
		then( KillScript() For(VSS#i#val, Heroes)( Trap#1#2(VSS#i#val) ) ) )
	Script Trap#1#2( if(0) then( KillScript() Trap#1#3(this) ) )
	Script Trap#1#3( if() then( KillScript() InflictDamage(this, 2000) ) )
	WorldScript( Trap#0#1(NULL) Trap#1#1(NULL) )
)";

struct TrapHost : Host {
	std::vector<PrisonActor> party{{1, "h:0", 0, true}, {2, "g:2", -1, true}};
	bool valid(int64_t id) const override { return id != 0; }
	std::vector<PrisonActor> prisonActors() const override { return party; }
	Value call(const std::string&, const std::vector<Value>&, bool& known) override {
		known = false;
		return {};
	}
};

std::vector<int64_t> armed(const VM& vm, const char* child) {
	std::vector<int64_t> out;
	for (const auto& i : vm.instancesNow())
		if (i->name == child && !i->killed) out.push_back(i->locals.at("this").obj);
	std::sort(out.begin(), out.end());
	return out;
}
}  // namespace

EI_TEST_CASE(testAstralTrapLateParticipant, "zone13 traps arm a participant who arrives after the trap went off") {
	auto program = Program::parse(kZone13, "gz13g", true);
	CHECK(program.errors.empty());
	CHECK(program.trapJoins.count("Trap#0#1") == 1 && program.trapJoins.count("Trap#1#1") == 1);
	CHECK(program.scripts.count("Trap#0#1#RemakeParticipants") == 1);
	// Outside the official zone13 nothing is added.
	CHECK(Program::parse(kZone13, "gz12g", true).trapJoins.empty());
	CHECK(Program::parse(kZone13, "gz13g", false).trapJoins.empty());

	TrapHost host;
	VM vm(program, &host);
	vm.globals["Heroes"] = Value::groupOf({1, 2});
	vm.start();
	vm.tick(Poll);
	CHECK(armed(vm, "Trap#0#2").empty());
	vm.vars["in1"] = 1;
	vm.tick(Poll);
	vm.tick(Poll);
	CHECK(armed(vm, "Trap#0#2") == std::vector<int64_t>({1, 2}));  // the original For: the two present
	CHECK(armed(vm, "Trap#1#2").empty());                          // the other trap is not touched

	// A guest's hero arrives after the trap went off (before: never armed).
	host.party.push_back({3, "g:3", -1, true});
	vm.tick(Poll);
	CHECK(armed(vm, "Trap#0#2") == std::vector<int64_t>({1, 2, 3}));
	vm.tick(Poll);
	CHECK(armed(vm, "Trap#0#2") == std::vector<int64_t>({1, 2, 3}));  // once each

	// Hidden or fallen arrivals wait until they are back; the seen roster survives a save.
	host.party.push_back({4, "g:4", -1, false});
	vm.tick(Poll);
	CHECK(armed(vm, "Trap#0#2").size() == 3);
	const auto saved = vm.saveState();
	VM restored(program, &host);
	CHECK(restored.restoreState(saved) == 0);
	restored.tick(Poll);
	CHECK(armed(restored, "Trap#0#2") == std::vector<int64_t>({1, 2, 3}));  // no second copy after a load
	host.party.back().active = true;
	restored.tick(Poll);
	CHECK(armed(restored, "Trap#0#2") == std::vector<int64_t>({1, 2, 3, 4}));

	// Once the quest step is done, a later arrival is not armed.
	restored.vars["q.gz13g.q17g.2"] = 2;
	restored.tick(Poll);
	host.party.push_back({5, "g:5", -1, true});
	restored.tick(Poll);
	restored.tick(Poll);
	CHECK(armed(restored, "Trap#0#2") == std::vector<int64_t>({1, 2, 3, 4}));
	const auto watching = std::count_if(restored.instancesNow().begin(), restored.instancesNow().end(), [](const auto& i) {
		return i->name == "Trap#0#1#RemakeParticipants" && !i->killed;
	});
	CHECK(watching == 0);
}

EI_TEST_CASE(testAstralTrapChangedScriptUntouched, "a changed zone13 trap registration stays as authored") {
	// A mod that arms only the first hero, or changes the guard, keeps its own rule.
	std::string modded = kZone13;
	const std::string loop = "For(VSS#i#val, Heroes)( Trap#0#2(VSS#i#val) )";
	modded.replace(modded.find(loop), loop.size(), "Trap#0#2(GetUnitOfPlayer(0,0))");
	auto program = Program::parse(modded, "gz13g", true);
	CHECK(program.errors.empty());
	CHECK(program.trapJoins.count("Trap#0#1") == 0 && program.trapJoins.count("Trap#1#1") == 1);
	CHECK(program.scripts.count("Trap#0#1#RemakeParticipants") == 0);
}

EI_TEST_CASE(testAstralTrapShippedZone13, "the shipped LiA zone13 script admits both trap registrations") {
	const char* env = std::getenv("EI_UE_ASTRAL");
	const std::string root = env ? env : "C:/projects/local/runtime/reference/lia-1.02-native";
	std::ifstream file(root + "/maps/zone13.mob", std::ios::binary);
	if (!file) {
		std::printf("  SKIP LiA data absent at %s\n", root.c_str());
		return;
	}
	const ei::Bytes bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	const ei::Mob mob = ei::Mob::load(bytes);
	CHECK(!mob.scriptText.empty());
	const auto program = Program::parse(mob.scriptText, "gz13g", true);
	CHECK(program.errors.empty());
	CHECK(program.trapJoins.count("Trap#0#1") == 1 && program.trapJoins.count("Trap#1#1") == 1);
	CHECK(program.trapJoins.at("Trap#0#1").children == std::vector<std::string>{"Trap#0#2"} && program.trapJoins.at("Trap#1#1").quest == "q.gz13g.q17g.4");
	CHECK(program.trapJoins.count("Trap#2#1") == 0);  // the third trap has no For(Heroes) registration
}

// CL-479: zone19's eleven prison traps (VTriger#0#76's For(Heroes) of four children) arm a later participant.
EI_TEST_CASE(testPrisonDamageLateParticipant, "zone19 prison traps arm a participant who arrives later") {
	const char* zone19 = R"(
		GlobalVars( NULL:object, VSS#i#val:object, Heroes:group )
		DeclareScript VTriger#0#76(this:object)
		DeclareScript VCheck#0#86(this:object)
		DeclareScript VCheck#0#87(this:object)
		DeclareScript VCheck#0#88(this:object)
		DeclareScript VTriger#0#113(this:object)
		Script VTriger#0#76( if() then( KillScript()
			For(VSS#i#val, Heroes)( VCheck#0#86(VSS#i#val) VCheck#0#87(VSS#i#val) VCheck#0#88(VSS#i#val) VTriger#0#113(VSS#i#val) ) ) )
		Script VCheck#0#86( if(0) then( KillScript() ) )
		Script VCheck#0#87( if(0) then( KillScript() ) )
		Script VCheck#0#88( if(0) then( KillScript() ) )
		Script VTriger#0#113( if(0) then( KillScript() ) )
		WorldScript( VTriger#0#76(NULL) )
	)";
	auto program = Program::parse(zone19, "gz19h");
	CHECK(program.errors.empty());
	CHECK(program.trapJoins.count("VTriger#0#76") == 1 && program.trapJoins.at("VTriger#0#76").children.size() == 4);
	CHECK(Program::parse(zone19, "gz18h").trapJoins.empty());
	TrapHost host;
	VM vm(program, &host);
	vm.globals["Heroes"] = Value::groupOf({1, 2});
	vm.start();
	vm.tick(Poll);
	vm.tick(Poll);
	for (const char* child : {"VCheck#0#86", "VCheck#0#87", "VCheck#0#88", "VTriger#0#113"})
		CHECK(armed(vm, child) == std::vector<int64_t>({1, 2}));
	host.party.push_back({3, "g:3", -1, true});
	vm.tick(Poll);
	vm.tick(Poll);
	for (const char* child : {"VCheck#0#86", "VCheck#0#87", "VCheck#0#88", "VTriger#0#113"})
		CHECK(armed(vm, child) == std::vector<int64_t>({1, 2, 3}));  // before: never armed
}

EI_TEST_CASE(testPrisonDamageShippedZone19, "the shipped zone19 script admits the prison trap registration") {
	const char* env = std::getenv("EI_GAME");
	const std::string root = env ? env : "C:/projects/local/runtime/reference/evil-islands-en-native";
	ei::GameData game;
	if (!game.open(root)) {
		std::printf("  SKIP base game data absent at %s\n", root.c_str());
		return;
	}
	const ei::Mob mob = ei::Mob::load(game.readFile("maps/zone19.mob"));
	const auto program = Program::parse(mob.scriptText, "gz19h");
	CHECK(program.errors.empty());
	CHECK(program.trapJoins.count("VTriger#0#76") == 1);
	CHECK(program.prisonGate);  // the gate's own registration is still admitted beside it
}

// CL-479: LiA gz1h's lift kills the story role standing on it when it drops (Lift#64/65/66 for roles 0/1/2);
// a guest's hero, not one of the three roles, stood on it unharmed. apply_family gives it its own copy.
namespace {
const char* kLift = R"(
	GlobalVars( NULL:object )
	DeclareScript Lift#63(this:object)
	DeclareScript Lift#65(this:object)
	DeclareScript Lift#66(this:object)
	Script Lift#63( if( IsEqual(GSGetVar(0,"lever"),1) ) then( KillScript() Lift#65(this) Lift#66(this) Sleep(10) ) )
	Script Lift#65( if( IsLess(DistanceUnitPoint(GetUnitOfPlayer(0,1),165,419),2) IsEqual(GSGetVar(0,"down"),1) )
		then( KillScript() KillUnit(GetUnitOfPlayer(0,1)) ) )
	Script Lift#66( if( IsLess(DistanceUnitPoint(GetUnitOfPlayer(0,2),165,419),2) IsEqual(GSGetVar(0,"down"),1) )
		then( KillScript() KillUnit(GetUnitOfPlayer(0,2)) ) )
	WorldScript( Lift#63(NULL) )
)";
struct LiftHost : TrapHost {
	std::map<int64_t, float> distance{{1, 9}, {2, 9}, {3, 9}, {4, 0}, {5, 0}};
	std::vector<int64_t> killed;
	LiftHost() { party = {{1, "h:0", 0, true}, {2, "h:1", 1, true}, {3, "h:2", 2, true}, {4, "g:4", -1, true}}; }
	Value call(const std::string& name, const std::vector<Value>& args, bool& known) override {
		if (name == "GetUnitOfPlayer") return Value::object(int64_t(args.at(1).num) + 1);
		if (name == "DistanceUnitPoint") return Value::number(args.at(0).kind == Value::Obj ? distance[args.at(0).obj] : 99.f);
		if (name == "IsAlive") return Value::number(args.at(0).kind == Value::Obj ? 1.f : 0.f);
		if (name == "KillUnit") {
			if (args.at(0).kind == Value::Obj) killed.push_back(args.at(0).obj);
			return {};
		}
		known = false;
		return {};
	}
};
}  // namespace

EI_TEST_CASE(testTrapFamilyLateParticipant, "gz1h's lift kills a guest's hero on it like the story roles") {
	auto program = Program::parse(kLift, "gz1h", true);
	CHECK(program.errors.empty());
	CHECK(program.trapFamilies.count("Lift#66") == 1);
	CHECK(program.scripts.count("Lift#66#RemakeParticipant") == 1 && program.scripts.count("Lift#66#RemakeParticipants") == 1);
	CHECK(Program::parse(kLift, "gz1h", false).trapFamilies.empty());
	LiftHost host;
	VM vm(program, &host);
	vm.start();
	vm.vars["lever"] = 1;
	vm.tick(Poll);
	vm.tick(Poll);
	host.party.push_back({5, "g:5", -1, true});  // a second guest arrives after the lever
	vm.tick(Poll);
	vm.tick(Poll);
	int copies = 0;
	for (const auto& i : vm.instancesNow()) copies += i->name == "Lift#66#RemakeParticipant" && !i->killed;
	CHECK(copies == 2);  // the two guests, once each; the story roles keep their own threads
	vm.vars["down"] = 1;
	vm.tick(Poll);
	vm.tick(Poll);
	std::sort(host.killed.begin(), host.killed.end());
	CHECK(host.killed == std::vector<int64_t>({4, 5}));  // before: only a story role on the lift was killed
}

EI_TEST_CASE(testTrapFamilyChangedPeerUntouched, "a role family whose twin differs stays as authored") {
	std::string modded = kLift;
	modded.replace(modded.find("KillUnit(GetUnitOfPlayer(0,1))"), std::string("KillUnit(GetUnitOfPlayer(0,1))").size(), "Nop()");
	auto program = Program::parse(modded, "gz1h", true);
	CHECK(program.errors.empty());
	CHECK(program.trapFamilies.empty() && program.scripts.count("Lift#66#RemakeParticipant") == 0);
}

EI_TEST_CASE(testTrapFamiliesShipped, "the shipped scripts admit every role family") {
	struct Case { const char* env; const char* fallback; const char* map; const char* zone; bool astral; const char* root; };
	const Case cases[] = {
		{"EI_GAME", "C:/projects/local/runtime/reference/evil-islands-en-native", "maps/zone6.mob", "gz6g", false, "VCheck#0#404"},
		{"EI_UE_ASTRAL", "C:/projects/local/runtime/reference/lia-1.02-native", "maps/zone1.mob", "gz1h", true, "Lift#66"},
		{"EI_UE_ASTRAL", "C:/projects/local/runtime/reference/lia-1.02-native", "maps/zone9.mob", "gz9g", true, "VCheck#4#8"},
		{"EI_UE_ASTRAL", "C:/projects/local/runtime/reference/lia-1.02-native", "maps/zonefinal.mob", "gz36j", true, "Trap#0#4"},
	};
	for (const Case& c : cases) {
		const char* env = std::getenv(c.env);
		const std::string root = env ? env : c.fallback;
		ei::GameData game;
		if (!game.open(root)) {
			std::printf("  SKIP data absent at %s\n", root.c_str());
			continue;
		}
		const ei::Bytes bytes = game.readFile(c.map);
		if (bytes.empty()) {
			std::printf("  SKIP %s absent in %s\n", c.map, root.c_str());
			continue;
		}
		const auto program = Program::parse(ei::Mob::load(bytes).scriptText, c.zone, c.astral);
		std::printf("  %s %s: %s\n", c.zone, c.root, program.trapFamilies.count(c.root) ? "admitted" : "NOT admitted");
		CHECK(program.errors.empty());
		CHECK(program.trapFamilies.count(c.root) == 1);
	}
}

// CL-480: a save made before the watchers existed has the trap threads but no watcher; after a load a later
// participant must still be armed, and the ones the save already armed must not be armed twice.
EI_TEST_CASE(testTrapWatcherRecoveredFromOldSave, "a save without trap watchers gets them back on load") {
	auto program = Program::parse(kZone13, "gz13g", true);
	TrapHost host;
	VM vm(program, &host);
	vm.globals["Heroes"] = Value::groupOf({1, 2});
	vm.start();
	vm.vars["in1"] = 1;
	vm.tick(Poll);
	vm.tick(Poll);
	auto saved = vm.saveState();
	// The old save: drop the watcher as if it had never been started.
	saved.instances.erase(std::remove_if(saved.instances.begin(), saved.instances.end(),
		[](const auto& i) { return i.name == "Trap#0#1#RemakeParticipants"; }), saved.instances.end());
	VM restored(program, &host);
	CHECK(restored.restoreState(saved) == 0);
	restored.tick(Poll);
	CHECK(armed(restored, "Trap#0#2") == std::vector<int64_t>({1, 2}));  // no second copy for the armed ones
	host.party.push_back({3, "g:3", -1, true});
	restored.tick(Poll);
	CHECK(armed(restored, "Trap#0#2") == std::vector<int64_t>({1, 2, 3}));  // before: never armed after this load
	// The trap that has not gone off yet starts its own watcher when it does.
	CHECK(armed(restored, "Trap#1#2").empty());

	// A role family whose caller ran before the save: the root still waits, its watcher is back.
	auto lift = Program::parse(kLift, "gz1h", true);
	LiftHost lh;
	VM before(lift, &lh);
	before.start();
	before.vars["lever"] = 1;
	before.tick(Poll);
	before.tick(Poll);
	auto old = before.saveState();
	old.instances.erase(std::remove_if(old.instances.begin(), old.instances.end(),
		[](const auto& i) { return i.name == "Lift#66#RemakeParticipants" || i.name == "Lift#66#RemakeParticipant"; }),
		old.instances.end());
	VM after(lift, &lh);
	CHECK(after.restoreState(old) == 0);
	after.tick(Poll);
	after.tick(Poll);
	after.vars["down"] = 1;
	after.tick(Poll);
	after.tick(Poll);
	CHECK(lh.killed == std::vector<int64_t>({4}));
}
