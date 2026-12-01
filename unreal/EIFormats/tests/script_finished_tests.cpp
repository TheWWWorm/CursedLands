// AUD-1d80ea4: a console snippet's VM stayed after its statements ran and was ticked for the rest of the zone.
// VM::finished tells the script subsystem when one can go: its WorldScript is done, sleeps included; a script with
// a trigger never finishes.
#include "../EIScript.h"
#include "ei_test.h"

using namespace ei;

namespace {
struct QuietHost : script::Host {
	script::Value call(const std::string&, const std::vector<script::Value>&, bool& known) override {
		known = false;
		return {};
	}
	bool valid(int64_t) const override { return false; }
};
}  // namespace

EI_TEST_CASE(testScriptVmFinished, "script VM: a snippet finishes after its statements and sleeps, a trigger never") {
	QuietHost host;
	{
		script::VM vm(script::Program::parse("WorldScript\n(\n  a = 1\n)\n"), &host);
		CHECK(!vm.finished());  // not started
		vm.start();
		vm.tick(0.055f);
		CHECK(script::VM::num(vm.globals["a"]) == 1.f);
		CHECK(vm.finished());
	}
	{
		script::VM vm(script::Program::parse("WorldScript\n(\n  Sleep( 20 )\n  b = 1\n)\n"), &host);
		vm.start();
		vm.tick(0.055f);
		CHECK(!vm.finished());  // asleep
		for (int t = 0; t < 40; ++t) vm.tick(0.055f);
		CHECK(script::VM::num(vm.globals["b"]) == 1.f);
		CHECK(vm.finished());
	}
	{
		const char* Trigger = R"q(DeclareScript Watch ( this : object )
Script Watch
(
  if
  (
    IsEqual( c, 1 )
  )
  then
  (
    d = 1
  )
)
WorldScript
(
  Watch( NULL )
)
)q";
		script::VM vm(script::Program::parse(Trigger), &host);
		vm.start();
		for (int t = 0; t < 10; ++t) vm.tick(0.055f);
		CHECK(!vm.finished());  // its trigger still watches
	}
}
