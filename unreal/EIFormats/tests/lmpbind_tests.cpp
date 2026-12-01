// side_quests.gd _lmp_bindings (AUD-4006131): a side quest made for its zone's multiplayer map gets that map's
// declarations and bindings on the campaign zone, so z7q1's "kill the orcs" is not done on arrival.
#include "../EIFormats.h"
#include "../EIScript.h"
#include "ei_test.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

using namespace ei;

namespace {
struct OrcHost : script::Host {
	std::vector<std::string> log;
	script::Value call(const std::string& name, const std::vector<script::Value>& a, bool& known) override {
		using script::Value;
		if (name == "GetObject") return Value::object(a.empty() ? 0 : int64_t(script::VM::num(a[0])));
		if (name == "GetObjectByID") return Value::object(a.empty() ? 0 : std::atoll(script::VM::text(a[0]).c_str()));
		if (name == "IsAlive") return Value::number(1.f);
		if (name == "Trace") {
			log.push_back(script::VM::text(a.empty() ? Value() : a[0]));
			return Value();
		}
		known = false;
		return Value();
	}
	bool valid(int64_t o) const override { return o > 0; }
};

const char* const Zone = "GlobalVars ( Heroes : group )\nWorldScript\n(\n\tTrace( \"zone\" )\n)\n";
const char* const Lmp = R"q(GlobalVars (
  FBoard : object,
  OrcG : group,
  Other : group,
  Heroes : group
)
WorldScript
(
  FBoard = GetObjectByID( "4795" )
  AddObject( OrcG, GetObject( 10 )  )
  AddObject( OrcG, GetObject( 12 )  )
  AddObject( Other, GetObject( 11 )  )
)
)q";
const char* const Quest = R"q(GlobalVars (
  i : object
)
DeclareScript Check ( this : object )
Script Check
(
	if ( Every( i, OrcG, IsEqual( IsAlive( i ), 0 ) ) )
	then ( KillScript( ) Trace( "orcs dead" ) )
)
WorldScript
(
	Check( )
	Trace( FBoard )
)
)q";

std::vector<std::string> run(const std::string& quest) {
	OrcHost host;
	script::Program zone = script::Program::parse(Zone);
	CHECK(script::mergeScript(zone, quest, "z7q1", "q:z7q1").empty());
	script::VM vm(std::move(zone), &host);
	vm.start();
	for (int i = 0; i < 5; ++i) vm.tick(0.055f);
	return host.log;
}
}  // namespace

EI_TEST_CASE(testLmpBindings, "side quest LMP bindings") {
	const auto has = [](const std::vector<std::string>& log, const char* s) { return std::count(log.begin(), log.end(), s) > 0; };
	// As authored on the campaign zone: OrcG is undeclared and empty, so every orc counts as dead at once.
	CHECK(has(run(Quest), "orcs dead"));
	const script::LmpBindings bound = script::lmpBindings(Quest, Zone, Lmp);
	const script::Program merged = script::Program::parse(bound.text);
	CHECK(merged.errors.empty() && merged.globals.count("OrcG") && merged.globals.at("OrcG") == "group");
	CHECK(merged.globals.count("FBoard") && !merged.globals.count("Other") && !merged.globals.count("Heroes"));
	// The ids the bound lines fetch, for the objects only the LMP map has; Other's line is not taken.
	CHECK((bound.objects == std::vector<uint32_t>{10, 12, 4795}));
	const auto log = run(bound.text);
	CHECK(!has(log, "orcs dead") && has(log, "zone"));
	// Nothing missing (a zone built from the LMP map): the text is unchanged and no object is added.
	const script::LmpBindings same = script::lmpBindings(Quest, Lmp, Lmp);
	CHECK(same.text == Quest && same.objects.empty());
}

EI_TEST_CASE(testLmpBindingsShipped, "side quest LMP bindings: the shipped z7q1 on zone7") {
	const char* env = std::getenv("EI_GAME");
	const std::string root = env ? env : "C:/projects/local/runtime/reference/evil-islands-en-native";
	GameData game;
	if (!game.open(root)) {
		std::printf("  SKIP base game data absent at %s\n", root.c_str());
		return;
	}
	const Mob quest = Mob::load(game.readFile("maps/z7q1.mob"));
	const Mob zone = Mob::load(game.readFile("maps/zone7.mob"));
	const Mob lmp = Mob::load(game.readFile("maps/zone7-lmp.mob"));
	CHECK(!quest.scriptText.empty() && !zone.scriptText.empty() && !lmp.scriptText.empty());
	const script::LmpBindings bound = script::lmpBindings(quest.scriptText, zone.scriptText, lmp.scriptText);
	const script::Program merged = script::Program::parse(bound.text);
	CHECK(merged.errors.empty());
	for (const char* name : {"OrcG", "FBoard", "BBoard"}) CHECK(merged.globals.count(name));
	const auto fetched = [&bound](uint32_t id) { return std::count(bound.objects.begin(), bound.objects.end(), id) > 0; };
	CHECK(fetched(4795) && fetched(286307) && fetched(625264) && fetched(4875));
	// BBoard (286307) is the one object only the multiplayer map has.
	const auto inZone = [&zone](uint32_t id) {
		return std::any_of(zone.objects.begin(), zone.objects.end(), [id](const MobObject& o) { return o.nid == id; });
	};
	// The campaign zone has the orcs the LMP map groups (4875...) and its own bridge board (4795); the LMP map's
	// extra orc units (625264...) are not added, as in Godot, which adds only non-unit objects.
	CHECK(inZone(4795) && inZone(4875) && !inZone(286307) && !inZone(625264));
	const auto lmpObject = [&lmp](uint32_t id) {
		const auto it = std::find_if(lmp.objects.begin(), lmp.objects.end(), [id](const MobObject& o) { return o.nid == id; });
		return it == lmp.objects.end() ? nullptr : &*it;
	};
	CHECK(lmpObject(286307) && lmpObject(286307)->kind != "UNIT" && !lmpObject(286307)->templ.empty());
	std::printf("  z7q1 on zone7: %zu ids bound\n", bound.objects.size());
}

namespace {
struct LeverHost : OrcHost {
	std::map<int64_t, int> levers;
	script::Value call(const std::string& name, const std::vector<script::Value>& a, bool& known) override {
		if (name == "GetLeverState") return script::Value::number(!a.empty() && levers.count(a[0].obj) ? float(levers[a[0].obj]) : 0.f);
		return OrcHost::call(name, a, known);
	}
};

// zone19's teleport panel: VCheck#0#447 arms VCheck#0#1 once TCP-A is off; VCheck#0#1 counts the portal on.
const char* const Panels = R"q(GlobalVars ( TCP-A : object )
DeclareScript VCheck#0#1 ( this : object )
DeclareScript VCheck#0#447 ( this : object )
Script VCheck#0#1
(
	if ( IsEqual( GetLeverState( TCP-A ), 1 ) )
	then ( KillScript( ) Trace( "portal on" ) )
)
Script VCheck#0#447
(
	if ( IsLess( GetLeverState( TCP-A ), 1 ) )
	then ( KillScript( ) VCheck#0#1( this ) )
)
WorldScript
(
	TCP-A = GetObjectByID( "43968" )
	VCheck#0#447( NULL )
)
)q";

bool portalOn(bool rearm) {
	LeverHost host;
	script::VM vm(script::Program::parse(Panels), &host);
	vm.start();
	for (int i = 0; i < 40; ++i) vm.tick(0.055f);
	// The quest's start turns the panel on (side_quests.gd prepare_levers).
	if (rearm) CHECK(vm.rearmLeverChecks(43968, 1) == 1);
	host.levers[43968] = 1;
	for (int i = 0; i < 40; ++i) vm.tick(0.055f);
	return std::count(host.log.begin(), host.log.end(), "portal on") > 0;
}
}  // namespace

EI_TEST_CASE(testRearmLeverChecks, "side quest levers re-arm a waiting zone check") {
	// AUD-94c3446: without the re-arm, z19q3 turning TCP-A on at its start fires the zone's q72h portal count.
	CHECK(portalOn(false));
	CHECK(!portalOn(true));
	// A lever no check waits on, or another state, re-arms nothing.
	LeverHost host;
	script::VM vm(script::Program::parse(Panels), &host);
	vm.start();
	for (int i = 0; i < 40; ++i) vm.tick(0.055f);
	CHECK(vm.rearmLeverChecks(43974, 1) == 0 && vm.rearmLeverChecks(43968, 2) == 0);
}

namespace {
// zone19's VCheck#0#379: started by the WorldScript itself, with no IsLess armer to go back to.
const char* const UnarmedPanel = R"q(GlobalVars ( TCP-A : object )
DeclareScript VCheck#0#379 ( this : object )
Script VCheck#0#379
(
	if ( IsEqual( GetLeverState( TCP-A ), 1 ) )
	then ( KillScript( ) Trace( "q72h teleport step" ) )
)
WorldScript
(
	TCP-A = GetObjectByID( "43968" )
	VCheck#0#379( NULL )
)
)q";
int steps(const LeverHost& host) { return int(std::count(host.log.begin(), host.log.end(), "q72h teleport step")); }
}  // namespace

EI_TEST_CASE(testHeldLeverChecks, "a side quest's panels leave an unarmed zone check untouched (Q-59)") {
	// Q-59 (owner 2026-11-29): z19q3 turning the panels on at its start must not complete q72h's teleport steps,
	// which zone19's WorldScript starts with no armer (before: VCheck#0#379 fired at once).
	// The quest puts the panel on before the VM starts; the WorldScript starts the check in its first tick.
	LeverHost host;
	host.levers[43968] = 1;
	script::VM vm(script::Program::parse(UnarmedPanel), &host);
	CHECK(vm.rearmLeverChecks(43968, 1) == 0);
	vm.holdQuestLever(43968, 1);
	vm.start();
	for (int i = 0; i < 40; ++i) vm.tick(0.055f);
	CHECK(steps(host) == 0 && vm.leverChecksHeld == 1);
	// Without the hold the check fires at once (the reported failure).
	LeverHost bare;
	bare.levers[43968] = 1;
	script::VM unheld(script::Program::parse(UnarmedPanel), &bare);
	unheld.start();
	for (int i = 0; i < 40; ++i) unheld.tick(0.055f);
	CHECK(steps(bare) == 1);
	// A running check (a save made without the quest) is held by rearmLeverChecks.
	LeverHost late;
	script::VM running(script::Program::parse(UnarmedPanel), &late);
	running.start();
	for (int i = 0; i < 40; ++i) running.tick(0.055f);
	CHECK(running.rearmLeverChecks(43968, 1) == 0 && running.leverChecksHeld == 1);
	late.levers[43968] = 1;
	for (int i = 0; i < 40; ++i) running.tick(0.055f);
	CHECK(steps(late) == 0);
	// A save keeps the hold.
	const script::VM::SavedState saved = vm.saveState();
	LeverHost loaded;
	loaded.levers[43968] = 1;
	script::VM again(script::Program::parse(UnarmedPanel), &loaded);
	again.restoreState(saved);
	for (int i = 0; i < 40; ++i) again.tick(0.055f);
	CHECK(steps(loaded) == 0);
	// The player switches the panel off (z19q3) and later on again: q72h's step then counts as in the campaign.
	loaded.levers[43968] = 0;
	for (int i = 0; i < 40; ++i) again.tick(0.055f);
	CHECK(steps(loaded) == 0);
	loaded.levers[43968] = 1;
	for (int i = 0; i < 40; ++i) again.tick(0.055f);
	CHECK(steps(loaded) == 1);
}
