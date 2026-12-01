#include "../EIScript.h"
#include "ei_test.h"

#include <algorithm>
#include <set>

namespace {
using namespace ei::script;

struct PatrolHost : Host {
	struct Actor { float x; bool alive = true; bool hidden = false; };
	std::map<int64_t, Actor> actors{{1, {0}}, {2, {0}}, {3, {0}}, {7, {90}}, {8, {95}}};
	std::set<std::pair<int64_t, int64_t>> seen;
	std::vector<int64_t> party{1, 2, 3};

	bool valid(int64_t id) const override { return actors.count(id) != 0; }
	Value call(const std::string&, const std::vector<Value>&, bool& known) override {
		known = false;
		return {};
	}
	bool livingGuard(int64_t id) const override { return valid(id) && actors.at(id).alive; }
	std::vector<PatrolTarget> patrolTargets(int64_t intruder, bool wholeParty) const override {
		std::vector<PatrolTarget> targets;
		for (auto id : wholeParty ? party : std::vector<int64_t>{intruder}) {
			if (valid(id) && actors.at(id).alive && !actors.at(id).hidden) {
				targets.push_back({{actors.at(id).x, 0}, [this, id](int64_t guard) {
					return seen.count({guard, id}) != 0;
				}});
			}
		}
		return targets;
	}
};
}

EI_TEST_CASE(testPrisonPatrol, "prison gate party escape and contact") {
	using namespace ei::script;
	// Run the predicates in a polling level script with a gate, two guards
	// and three controlled units. No original assets are needed.
	auto program = Program::parse(R"(
		GlobalVars( guards:group, intruder:object )
		DeclareScript Watch()
		Script Watch( if() then(
			GSSetVar(0,"contact", RemakeGuardContact(guards,intruder))
			GSSetVar(0,"escaped", RemakeGuardsEscaped(guards))
		))
		WorldScript( AddRectToArea(1,-5,-5,5,5) Watch() )
	)");
	PatrolHost world;
	VM vm(program, &world);
	vm.globals["guards"] = Value::groupOf({7, 8});
	vm.globals["intruder"] = Value::object(1);
	vm.start();
	auto check = [&](VM& machine, bool contact, bool escaped) {
		machine.tick(Poll);
		CHECK(machine.unknownCalls.empty());
		CHECK(machine.vars.at("contact") == float(contact));
		CHECK(machine.vars.at("escaped") == float(escaped));
	};
	check(vm, true, false); // gate alarm summons distant reinforcements
	world.actors.at(1).x = 51;
	world.actors.at(2).x = 50;
	check(vm, false, false); // third party member still in the gate
	world.actors.at(3).x = 52;
	world.seen.emplace(8, 1);
	check(vm, true, false); // outside, one guard still senses the intruder
	auto saved = vm.saveState();
	VM restored(program, &world);
	CHECK(restored.restoreState(saved) == 0);
	world.seen.clear();
	check(restored, false, true); // sight lost with both guards still alive
	world.actors.at(1).x = 5;
	check(restored, true, false); // re-enter at the inclusive edge
	world.actors.at(1).hidden = true;
	check(restored, false, true);
	world.actors.at(2).alive = false;
	world.actors.at(3).hidden = true;
	check(restored, false, false); // no visible living party cannot escape
	world.actors.at(7).alive = false;
	world.actors.at(8).alive = false;
	check(restored, false, true); // original defeat route still completes
	restored.globals["guards"] = Value::groupOf({});
	check(restored, false, false); // unregistered guards never finish
}

EI_TEST_CASE(testPrisonGateLateParticipant, "prison gate target and late registration") {
	using namespace ei::script;
	struct GateHost : Host {
		std::vector<PrisonActor> party{{1,"h:0",0,true},{2,"m:2",1,true},{3,"m:3",2,true}};
		std::vector<Value> order;
		bool valid(int64_t id) const override { return id != 0; }
		bool position(int64_t id, float& x, float& y) const override { x = float(id); y = 330; return true; }
		std::vector<PrisonActor> prisonActors() const override { return party; }
		Value call(const std::string& name, const std::vector<Value>& args, bool& known) override {
			if (name == "UMSentry") order = args;
			else known = false;
			return {};
		}
	} host;
	auto program = Program::parse(R"(
		DeclareScript VTriger#0#416#RemakeParticipants(initial:group)
		DeclareScript VCheck#0#417(this:object)
		Script VTriger#0#416#RemakeParticipants(if() then(RemakeTrapJoin("VTriger#0#416")))
		Script VCheck#0#417(if(0) then(Nop()))
		WorldScript()
	)");
	CHECK(program.errors.empty());
	program.prisonGate = true;  // production admits this only for the matching zone19 script
	VM vm(program, &host);
	const char* watch = "VTriger#0#416#RemakeParticipants";
	const char* wait = "VCheck#0#417";
	for (int64_t id : {1,2,3}) vm.spawn(wait, {Value::object(id)});
	vm.spawn(watch, {Value::groupOf({1,2,3})});
	vm.tick(Poll);
	auto waits = [wait](VM& machine) {
		std::vector<int64_t> armed;
		for (const auto& i : machine.instancesNow())
			if (i->name == wait) armed.push_back(i->locals.at("this").obj);
		return armed;
	};
	CHECK(waits(vm) == std::vector<int64_t>({1,2,3}));
	VM::Instance scope;
	Node intruder{Node::Var, 0, "Try1", {}};
	Node target{Node::Call, 0, "RemakeCaptivityTarget", {intruder}};
	CHECK(vm.eval(target, scope).obj == 3);  // no intruder: retain the original third role
	scope.locals["Try1"] = Value::object(1);
	CHECK(vm.eval(target, scope).obj == 3);
	host.party.push_back({17,"u:17",-1,false});
	scope.locals["Try1"] = Value::object(17);
	vm.tick(Poll);
	CHECK(vm.eval(target, scope).kind == Value::Null && waits(vm).size() == 3);
	host.party.back().active = true;
	vm.tick(Poll);
	CHECK(waits(vm) == std::vector<int64_t>({1,2,3,17}));
	vm.eval({Node::Call, 0, "RemakeSentryTarget", {{Node::Var,0,"Try1",{}}, target}}, scope);
	CHECK(host.order.size() == 3 && host.order[0].obj == 17 && host.order[1].num == 17 && host.order[2].num == 330);
	host.party.back().active = false;
	host.order.clear();
	vm.eval({Node::Call, 0, "RemakeSentryTarget", {{Node::Var,0,"Try1",{}}, target}}, scope);
	CHECK(host.order.empty());  // no sentry at (0,0) for a lost target
	host.party.back().active = true;
	auto saved = vm.saveState();
	VM restored(program, &host);
	CHECK(restored.restoreState(saved) == 0);
	restored.tick(Poll);
	CHECK(waits(restored) == std::vector<int64_t>({1,2,3,17}));
	// Pre-watcher save: surviving native waits prove who is already armed.
	saved.instances.erase(std::remove_if(saved.instances.begin(), saved.instances.end(),
		[watch](const auto& i) { return i.name == watch; }), saved.instances.end());
	host.party.push_back({18,"u:18",-1,true});
	VM legacy(program, &host);
	CHECK(legacy.restoreState(saved) == 0);
	legacy.tick(Poll);
	CHECK(waits(legacy) == std::vector<int64_t>({1,2,3,17,18}));
}
