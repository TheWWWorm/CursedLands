// The running level script in a save (VM::saveState / restoreState, vm.gd
// save_state / _restore): a run saved part-way and restored on a fresh VM
// of the same program goes on exactly as the run that was never saved.
#include "../EIScript.h"
#include "ei_test.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

using namespace ei;

namespace {
struct SaveHost : script::Host {
	std::vector<std::string> log;
	script::Value call(const std::string& name, const std::vector<script::Value>& a, bool& known) override {
		using script::Value;
		if (name == "GetObject") return Value::object(a.empty() ? 0 : int64_t(script::VM::num(a[0])));
		if (name == "Trace") {
			log.push_back(script::VM::text(a.empty() ? Value() : a[0]));
			return Value();
		}
		known = false;
		return Value();
	}
	bool valid(int64_t o) const override { return o > 0; }
};

const char* const Program = R"q(GlobalVars ( gN : float, gGuards : group, gLast : object )
DeclareScript Watch ( u : object, n : float )
DeclareScript Late ( )
Script Watch
(
	if ( IsGreater( gN, n ) )
	then ( Trace( "watch" ) Sleep( 6 ) gLast = u Trace( "watched" ) KillScript( ) )
)
Script Late
(
	if ( IsGreater( gN, 3 ) )
	then ( KillScript( ) SleepUntil( IsGreater( gN, 5 ) ) Trace( "late" ) )
)
WorldScript
(
	AddObject( gGuards, GetObject( 5 ) )
	AddObject( gGuards, GetObject( 6 ) )
	AddObject( gGuards, GetObject( 7 ) )
	For( g, gGuards ) ( Watch( g, 2 ) )
	Late( )
	For( g, gGuards ) ( gN = Add( gN, 1 ) Trace( "step" ) Sleep( 3 ) For( h, gGuards ) ( Sleep( 1 ) ) )
	gN = Add( gN, 10 )
	Trace( "end" )
)
)q";

std::string join(const std::vector<std::string>& v) {
	std::string s;
	for (const auto& x : v) s += x + ",";
	return s;
}
}  // namespace

EI_TEST_CASE(testScriptSave, "script save") {
	using script::VM;
	SaveHost refHost;
	VM ref(script::Program::parse(Program), &refHost);
	ref.start();
	const int Total = 120;
	for (int t = 0; t < Total; ++t) ref.tick(0.055f);
	CHECK(VM::num(ref.globals["gN"]) == 13.0f);
	// Saved at several points (sleeping in nested loops, a trigger's body
	// asleep, a SleepUntil, between polls) and restored on a fresh VM.
	for (int at : {1, 4, 9, 13, 17, 26, 40, 70}) {
		SaveHost a;
		VM first(script::Program::parse(Program), &a);
		first.start();
		for (int t = 0; t < at; ++t) first.tick(0.055f);
		const VM::SavedState saved = first.saveState();
		SaveHost b;
		VM second(script::Program::parse(Program), &b);
		CHECK(second.restoreState(saved) == 0);
		for (int t = at; t < Total; ++t) second.tick(0.055f);
		std::vector<std::string> both = a.log;
		both.insert(both.end(), b.log.begin(), b.log.end());
		CHECK(join(both) == join(refHost.log));
		CHECK(VM::num(second.globals["gN"]) == VM::num(ref.globals["gN"]));
		CHECK(second.globals["gLast"].obj == ref.globals["gLast"].obj);
		CHECK(second.instancesNow().size() == ref.instancesNow().size());
	}
	// A saved thread whose script is gone is dropped, not run.
	SaveHost c;
	VM orphan(script::Program::parse(Program), &c);
	orphan.start();
	for (int t = 0; t < 9; ++t) orphan.tick(0.055f);
	VM::SavedState s = orphan.saveState();
	bool hadWatch = false;
	for (auto& i : s.instances) {
		hadWatch = hadWatch || i.name == "Watch";
		if (i.name == "Watch") i.name = "Gone";
	}
	SaveHost d;
	VM other(script::Program::parse(Program), &d);
	CHECK(hadWatch && other.restoreState(s) > 0);
	// A side quest merged since the save starts its WorldScript; the saved one runs on.
	script::Program withQuest = script::Program::parse(Program);
	CHECK(script::mergeScript(withQuest, "WorldScript\n(\n\tTrace( \"quest\" )\n)\n", "z1q1", "q:z1q1").empty());
	SaveHost e;
	VM quest(std::move(withQuest), &e);
	CHECK(quest.restoreState(orphan.saveState()) == 0);
	quest.tick(0.055f);
	CHECK(!e.log.empty() && e.log[0] == "quest");
	CHECK(quest.saveState().questSource == "q:z1q1");
	// AUD-f673bac: a save over a changed script, made while a Watch body thread sleeps in Sleep( 6 ).
	const std::string base = Program;
	auto variant = [&](const std::string& from, const std::string& to) {
		std::string text = base;
		text.replace(text.find(from), from.size(), to);
		return text;
	};
	SaveHost f;
	VM before(script::Program::parse(Program), &f);
	before.start();
	int savedAt = 0;
	auto watchAsleep = [](const VM::SavedState& s) {
		for (const auto& i : s.instances)
			if (i.name == "Watch" && i.sleeping && !i.frames.empty()) return true;
		return false;
	};
	while (savedAt < Total && !watchAsleep(before.saveState())) { before.tick(0.055f); ++savedAt; }
	CHECK(savedAt < Total);
	const VM::SavedState asleep = before.saveState();
	// A command inserted before the wait: the sleeping thread resumes after the same Sleep, past the new command.
	const std::string inserted = variant("Trace( \"watch\" ) Sleep( 6 )", "Trace( \"watch\" ) Trace( \"inserted\" ) Sleep( 6 )");
	SaveHost g;
	VM moved(script::Program::parse(inserted), &g);
	CHECK(moved.restoreState(asleep) == 0);
	CHECK(moved.relocatedFrames > 0);
	for (int t = savedAt; t < Total; ++t) moved.tick(0.055f);
	// Later firings run the new code (watch, inserted, ..., watched); the resumed thread finishes the old flow
	// (watched alone), so more threads finish than run the inserted command.
	const auto count = [&](const std::string& what) { return std::count(g.log.begin(), g.log.end(), what); };
	CHECK(count("watched") > count("inserted"));
	CHECK(moved.globals["gLast"].obj == ref.globals["gLast"].obj);
	// The wait itself changed: no statement matches, so the thread is dropped rather than resumed in new code.
	SaveHost h;
	VM changed(script::Program::parse(variant("Sleep( 6 )", "Sleep( 60 )")), &h);
	CHECK(changed.restoreState(asleep) > 0);
	// An unchanged script relocates nothing; an older save (no fingerprints) keeps the index rules it had.
	SaveHost k;
	VM same(script::Program::parse(Program), &k);
	CHECK(same.restoreState(asleep) == 0 && same.relocatedFrames == 0);
	VM::SavedState older = asleep;
	for (auto& i : older.instances)
		for (auto& fr : i.frames) fr.at = 0;
	SaveHost m;
	VM legacy(script::Program::parse(inserted), &m);
	legacy.restoreState(older);
	CHECK(legacy.relocatedFrames == 0);
}

EI_TEST_CASE(testSavedQuestThreadsStayWithTheirQuest, "CL-730: a save made while another side quest played drops that quest's threads") {
	// Two quests of one zone, made with the same editor, name their checks alike (VCheck#1#19).
	const char* zone = "GlobalVars ( gq : float )\nWorldScript\n(\n\tgq = 0\n)\n";
	const char* questA = "DeclareScript VCheck#1#19 ( )\nScript VCheck#1#19\n(\n\tif ( IsEqual( gq, 1 ) )\n\tthen ( Trace( \"A done\" ) KillScript( ) )\n)\nWorldScript\n(\n\tVCheck#1#19( )\n)\n";
	const char* questB = "DeclareScript VCheck#1#19 ( )\nScript VCheck#1#19\n(\n\tif ( IsEqual( gq, 2 ) )\n\tthen ( Trace( \"B done\" ) KillScript( ) )\n)\nWorldScript\n(\n\tVCheck#1#19( )\n)\n";
	script::Program withA = script::Program::parse(zone);
	CHECK(script::mergeScript(withA, questA, "z3q1", "q:z3q1").empty());
	SaveHost host;
	script::VM a(std::move(withA), &host);
	a.start();
	for (int i = 0; i < 4; ++i) a.tick(0.055f);
	const script::VM::SavedState saved = a.saveState();
	CHECK(saved.questSource == "q:z3q1");
	// The zone again with the next quest: A's waiting check must not come back as B's.
	script::Program withB = script::Program::parse(zone);
	CHECK(script::mergeScript(withB, questB, "z3q2", "q:z3q2").empty());
	SaveHost later;
	script::VM b(std::move(withB), &later);
	CHECK(b.restoreState(saved) == 1);  // before: 0, A's thread resumed on B's script
	for (int i = 0; i < 4; ++i) b.tick(0.055f);
	b.globals["gq"] = script::Value::number(2);
	for (int i = 0; i < 10; ++i) b.tick(0.055f);
	CHECK(std::count(later.log.begin(), later.log.end(), "B done") == 1);  // before: 2
	// The same quest restored keeps its thread.
	script::Program again = script::Program::parse(zone);
	CHECK(script::mergeScript(again, questA, "z3q1", "q:z3q1").empty());
	SaveHost same;
	script::VM c(std::move(again), &same);
	CHECK(c.restoreState(saved) == 0);
	c.globals["gq"] = script::Value::number(1);
	for (int i = 0; i < 10; ++i) c.tick(0.055f);
	CHECK(std::count(same.log.begin(), same.log.end(), "A done") == 1);
}
