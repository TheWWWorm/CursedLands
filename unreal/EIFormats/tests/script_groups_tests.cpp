// Port audit AUD-c81f056: the original script language's RemoveObject, GroupAdd and GroupSub went to the unknown-call
// path, so a mod's removed member stayed in its group and a union or difference read as empty. Cases from the
// original-parity fixture (docs/original-parity-quest-commands.md, original-parity-perception-triggers.md).
#include "../EIScript.h"
#include "ei_test.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace ei;

namespace {
struct GroupHost : script::Host {
	std::vector<std::string> log;
	int unknown = 0;
	script::Value call(const std::string& name, const std::vector<script::Value>& a, bool& known) override {
		using script::Value;
		if (name == "GetObject") return Value::object(a.empty() ? 0 : int64_t(script::VM::num(a[0])));
		if (name == "Trace") {
			log.push_back(script::VM::text(a.empty() ? Value() : a[0]));
			return Value();
		}
		++unknown;
		known = false;
		return Value();
	}
	bool valid(int64_t o) const override { return o > 0; }
};

const char* const Groups = R"q(GlobalVars ( G : group, H : group, U : group, D : group, E : group, n : float, has : float, i : object )
WorldScript
(
	AddObject( G, GetObject( 1 ) )
	AddObject( G, GetObject( 2 ) )
	AddObject( G, GetObject( 3 ) )
	RemoveObject( G, GetObject( 2 ) )
	RemoveObject( G, GetObject( 9 ) )
	AddObject( H, GetObject( 3 ) )
	AddObject( H, GetObject( 4 ) )
	U = GroupAdd( G, H )
	D = GroupSub( G, H )
	E = GroupSub( GroupAdd( E, G ), G )
	n = 0
	For( i, G )
	(
		n = Add( n, 1 )
	)
	has = GroupHas( G, GetObject( 2 ) )
)
)q";

std::vector<int64_t> members(script::VM& vm, const char* name) { return vm.globals[name].group; }
}  // namespace

EI_TEST_CASE(testScriptGroupSets, "script groups: RemoveObject, GroupAdd and GroupSub") {
	GroupHost host;
	script::VM vm(script::Program::parse(Groups), &host);
	vm.start();
	for (int i = 0; i < 5; ++i) vm.tick(0.055f);
	CHECK(host.unknown == 0);
	// The removed member is gone from the group, from GroupHas and from For; an absent one changes nothing.
	CHECK((members(vm, "G") == std::vector<int64_t>{1, 3}));
	CHECK(script::VM::num(vm.globals["n"]) == 2.f);
	CHECK(script::VM::num(vm.globals["has"]) == 0.f);
	// A shared member once in the union; the difference keeps what H lacks; empty operands give empty sets.
	CHECK((members(vm, "U") == std::vector<int64_t>{1, 3, 4}));
	CHECK((members(vm, "D") == std::vector<int64_t>{1}));
	CHECK(members(vm, "E").empty());
}

namespace {
// original-parity-quest-commands for_body_sleep_unauthored: natively the member's suffix never runs and the
// statement after For runs in the first slice; a nested loop ends only its own member; a Sleep after the loop waits.
const char* const Sleeps = R"q(GlobalVars ( G : group, H : group, i : object, j : object, order : float, inner : float, seen : float, finished : float, after : float )
WorldScript
(
	AddObject( G, GetObject( 1 ) )
	AddObject( G, GetObject( 2 ) )
	AddObject( H, GetObject( 5 ) )
	For( i, G )
	(
		seen = Add( seen, 1 )
		Sleep( 20 )
		order = 1
	)
	For( i, G )
	(
		For( j, H )
		(
			Sleep( 20 )
			inner = 1
		)
		order = Add( order, 10 )
	)
	finished = 1
	Sleep( 20 )
	after = 1
)
)q";
}  // namespace

EI_TEST_CASE(testScriptSleepInFor, "script groups: a Sleep inside For ends that member's body") {
	GroupHost host;
	script::VM vm(script::Program::parse(Sleeps), &host);
	vm.start();
	vm.tick(0.055f);
	CHECK(script::VM::num(vm.globals["seen"]) == 2.f);   // every member's body began
	CHECK(script::VM::num(vm.globals["inner"]) == 0.f);  // no suffix after a Sleep in a body
	CHECK(script::VM::num(vm.globals["order"]) == 20.f); // the outer bodies' rest ran, the first loop's suffix not
	CHECK(script::VM::num(vm.globals["finished"]) == 1.f);  // in the first slice
	CHECK(script::VM::num(vm.globals["after"]) == 0.f);  // a Sleep outside a loop still waits
	for (int t = 0; t < 400; ++t) vm.tick(0.055f);
	CHECK(script::VM::num(vm.globals["after"]) == 1.f);
	CHECK(script::VM::num(vm.globals["order"]) == 20.f && script::VM::num(vm.globals["inner"]) == 0.f);
}
