// AUD-dfe71c1: a checkpoint's read-only query ran on the live VM, and Any / Every / Sum set their iterator by name: a
// name without a local wrote the live global, so a probe changed a global a sleeping thread reads when it wakes
// (the audit's case: a For loop's iterator). VM::probe keeps the iterator the expression's own.
#include "../EIScript.h"
#include "ei_test.h"

using namespace ei;

namespace {
struct ProbeHost : script::Host {
	script::Value call(const std::string& name, const std::vector<script::Value>& a, bool& known) override {
		using script::Value;
		if (name == "GetObject") return Value::object(a.empty() ? 0 : int64_t(script::VM::num(a[0])));
		if (name == "GetObjectID") return Value::number(a.empty() || a[0].kind != Value::Obj ? 0.f : float(a[0].obj));
		known = false;
		return Value();
	}
	bool valid(int64_t o) const override { return o > 0; }
};

const char* const Waiting = R"q(GlobalVars ( i : object, seen : float )
WorldScript
(
	i = GetObject( 1 )
	Sleep( 20 )
	seen = GetObjectID( i )
)
)q";

script::Value probe(script::VM& vm, const char* expression) {
	const script::Program q = script::Program::parse(std::string("WorldScript\n(\n__console( ") + expression + " )\n)\n");
	return vm.probe(q.world.at(0).args.at(0));
}

float run(bool probed) {
	ProbeHost host;
	script::VM vm(script::Program::parse(Waiting), &host);
	vm.start();
	for (int t = 0; t < 3; ++t) vm.tick(0.055f);  // asleep, i set
	CHECK(vm.globals["i"].obj == 1);
	if (probed) {
		// The iterator works inside the expression, as the language sets it.
		CHECK(script::VM::num(probe(vm, "Any( i, GetObject( 7 ), IsEqual( GetObjectID( i ), 7 ) )")) == 1.f);
		CHECK(script::VM::num(probe(vm, "Every( i, GetObject( 7 ), IsEqual( GetObjectID( i ), 7 ) )")) == 1.f);
		CHECK(script::VM::num(probe(vm, "Sum( i, GetObject( 9 ), GetObjectID( i ) )")) == 9.f);
		CHECK(vm.globals["i"].obj == 1);  // before: 9
	}
	for (int t = 0; t < 200 && !vm.finished(); ++t) vm.tick(0.055f);
	CHECK(vm.finished());
	return script::VM::num(vm.globals["seen"]);
}
}  // namespace

EI_TEST_CASE(testScriptProbeKeepsGlobals, "script VM: a read-only probe's iterator leaves the live globals alone") {
	CHECK(run(false) == 1.f);
	CHECK(run(true) == 1.f);  // before: 9
}
