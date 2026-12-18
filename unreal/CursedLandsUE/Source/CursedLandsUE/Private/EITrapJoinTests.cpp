#if WITH_DEV_AUTOMATION_TESTS
// CL-479, CL-480: the trap scripts that arm a child per member of Heroes, or that name one story role, also arm a co-op
// participant who arrives later, once, and a save made before their join watchers existed gets the watchers back when it
// loads. The native astral_trap_tests run the rules on made-up scripts and check that the shipped ones are admitted;
// these run the shipped scripts of the open base campaign, and of Lost in Astral when EI_UE_ASTRAL names its data.
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIScript.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include <algorithm>
#include <set>

namespace
{
const std::string TrapJoinWatch = "#RemakeParticipants", TrapJoinCopy = "#RemakeParticipant";

// The world the trap scripts ask about: everybody stands clear of the traps but the units in Near.
struct FEITrapJoinHost : ei::script::Host
{
	std::vector<PrisonActor> Party;
	std::set<int64_t> Near;
	std::vector<int64_t> Struck;  // whom a fired trap acted on

	virtual bool valid(int64_t Id) const override { return Id != 0; }
	virtual std::vector<PrisonActor> prisonActors() const override { return Party; }
	virtual ei::script::Value call(const std::string& Name, const std::vector<ei::script::Value>& Args, bool& bKnown) override
	{
		using ei::script::Value;
		bKnown = true;
		const auto Object = [&Args](size_t At) { return At < Args.size() && Args[At].kind == Value::Obj ? Args[At].obj : int64_t(0); };
		if (Name == "GetUnitOfPlayer") return Value::object(Args.size() > 1 ? int64_t(Args[1].num) + 1 : 0);
		if (Name == "GetObject") return Value::object(Args.empty() ? 0 : int64_t(Args[0].num));
		if (Name == "DistanceUnitPoint" || Name == "DistanceUnitUnit") return Value::number(Near.count(Object(0)) ? 0.f : 99.f);
		if (Name == "GetY") return Value::number(Near.count(Object(0)) ? 100.f : 0.f);
		if (Name == "IsAlive") return Value::number(Object(0) ? 1.f : 0.f);
		if (Name == "GetLeverState" || Name == "HaveItem") return Value::number(1);
		if (Name == "KillUnit") Struck.push_back(Object(0));
		if (Name == "UMFollow") Struck.push_back(Object(1));
		if (Name == "CastSpellUnit") Struck.push_back(Object(3));
		return Value::number(0);
	}
};

void TrapJoinRun(ei::script::VM& Vm, int32 Ticks)
{
	for (int32 I = 0; I < Ticks; ++I) Vm.tick(ei::script::Poll);
}

// The units that a waiting script is armed for.
std::vector<int64_t> TrapJoinArmed(const ei::script::VM& Vm, const std::string& Script)
{
	std::vector<int64_t> Out;
	for (const auto& Instance : Vm.instancesNow())
	{
		if (Instance->name != Script || Instance->killed) continue;
		const auto Who = Instance->locals.find("this");
		Out.push_back(Who == Instance->locals.end() ? 0 : Who->second.obj);
	}
	std::sort(Out.begin(), Out.end());
	return Out;
}

// A save as a build without the join watchers wrote it: these scripts were never started.
ei::script::VM::SavedState TrapJoinWithout(const ei::script::VM::SavedState& Saved, const std::set<std::string>& Scripts)
{
	ei::script::VM::SavedState Out = Saved;
	Out.instances.clear();
	std::vector<int> At;
	for (const auto& Instance : Saved.instances)
	{
		const bool bKeep = !Scripts.count(Instance.name);
		At.push_back(bKeep ? int(Out.instances.size()) : -1);
		if (bKeep) Out.instances.push_back(Instance);
	}
	for (auto& Instance : Out.instances)
		Instance.owner = Instance.owner >= 0 && size_t(Instance.owner) < At.size() ? At[size_t(Instance.owner)] : -1;
	return Out;
}

ei::script::Stmt TrapJoinCall(const std::string& Script)
{
	ei::script::Stmt Out;
	Out.kind = ei::script::Stmt::Call;
	Out.name = Script;
	ei::script::Node Null;
	Null.kind = ei::script::Node::Var;
	Null.text = "NULL";
	Out.args.push_back(Null);
	return Out;
}

// A shipped zone script that runs only the trap: Start (or the WorldScript's own calls of Root and its watcher).
ei::script::Program TrapJoinProgram(ei::GameData& Game, const char* Map, const char* Zone, bool bAstral, const std::string& Root,
	const char* Start)
{
	ei::script::Program Out = ei::script::Program::parse(ei::Mob::load(Game.readFile(Map)).scriptText, Zone, bAstral);
	if (!bAstral) ei::script::admitCoopHeroChecks(Out);  // as UEIScriptSubsystem starts a base zone
	if (Start)
	{
		Out.world = {TrapJoinCall(Start)};
		return Out;
	}
	std::vector<ei::script::Stmt> Calls;
	for (const ei::script::Stmt& Statement : Out.world)
		if (Statement.kind == ei::script::Stmt::Call && (Statement.name == Root || Statement.name == Root + TrapJoinWatch))
			Calls.push_back(Statement);
	Out.world = Calls;
	return Out;
}

ei::GameData* TrapJoinBase()
{
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
				Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
				return &Data->Game();
	return nullptr;
}

// False: not installed here, or a failure already reported.
bool TrapJoinAstral(FAutomationTestBase& Test, ei::GameData& Game)
{
	const FString Root = FPlatformMisc::GetEnvironmentVariable(TEXT("EI_UE_ASTRAL"));
	if (Root.IsEmpty())
	{
		Test.AddInfo(TEXT("EI_UE_ASTRAL is not set: the Lost in Astral trap scripts are not checked"));
		return false;
	}
	std::string Error;
	const bool bOpen = Game.open(TCHAR_TO_UTF8(*Root), &Error);
	return Test.TestTrue(FString::Printf(TEXT("the Lost in Astral data opens (%s)"), UTF8_TO_TCHAR(Error.c_str())), bOpen);
}

// A registration that arms Children for each member of Heroes, then is gone.
void TrapJoinRegistration(FAutomationTestBase& Test, ei::GameData& Game, const char* Map, const char* Zone, bool bAstral,
	const std::string& Root, const std::vector<std::string>& Children, bool bOldSave)
{
	const FString Label = FString(UTF8_TO_TCHAR(Zone)) + TEXT(" ") + UTF8_TO_TCHAR(Root.c_str());
	const ei::script::Program Program = TrapJoinProgram(Game, Map, Zone, bAstral, Root, bAstral ? Root.c_str() : nullptr);
	if (!Test.TestTrue(Label + TEXT(": the shipped script parses"), Program.errors.empty() && Program.scripts.count(Root) == 1)) return;
	const auto Everyone = [&](const ei::script::VM& Vm, const std::vector<int64_t>& Want)
	{
		return std::all_of(Children.begin(), Children.end(), [&](const std::string& Child) { return TrapJoinArmed(Vm, Child) == Want; });
	};
	FEITrapJoinHost Host;
	Host.Party = {{1, "h:0", 0, true}, {2, "g:2", -1, true}};
	ei::script::VM Vm(Program, &Host);
	Vm.globals["Heroes"] = ei::script::Value::groupOf({1, 2});
	Vm.areas[1].push_back({true, 0, 0, 1000, 0});  // zone13: the party stands in the trap's area
	Vm.start();
	TrapJoinRun(Vm, 5);
	if (!Test.TestTrue(Label + TEXT(": the two present are armed"), Everyone(Vm, {1, 2}))) return;
	if (!bOldSave)
	{
		Host.Party.push_back({3, "g:3", -1, true});
		TrapJoinRun(Vm, 3);
		Test.TestTrue(Label + TEXT(": a later participant is armed too (before: never)"), Everyone(Vm, {1, 2, 3}));
		TrapJoinRun(Vm, 5);
		Test.TestTrue(Label + TEXT(": once"), Everyone(Vm, {1, 2, 3}));
	}
	const auto Whole = Vm.saveState();
	const auto Saved = bOldSave ? TrapJoinWithout(Whole, {Root + TrapJoinWatch}) : Whole;
	if (bOldSave) Test.TestTrue(Label + TEXT(": the watcher was running when the save was made"), Saved.instances.size() < Whole.instances.size());
	ei::script::VM Loaded(Program, &Host);
	Test.TestEqual(Label + TEXT(": the save loads whole"), Loaded.restoreState(Saved), 0);
	TrapJoinRun(Loaded, 3);
	Test.TestTrue(Label + TEXT(": the load arms nobody a second time"), bOldSave ? Everyone(Loaded, {1, 2}) : Everyone(Loaded, {1, 2, 3}));
	if (!bOldSave) return;
	Host.Party.push_back({3, "g:3", -1, true});
	TrapJoinRun(Loaded, 8);
	Test.TestTrue(Label + TEXT(": who joins after that load is armed once (before: never)"), Everyone(Loaded, {1, 2, 3}));
}

// A trap written for one story role: each participant outside the covered roles has a copy of it.
void TrapJoinFamily(FAutomationTestBase& Test, ei::GameData& Game, const char* Map, const char* Zone, bool bAstral,
	const std::string& Root, const char* Start, bool bOldSave)
{
	const FString Label = FString(UTF8_TO_TCHAR(Zone)) + TEXT(" ") + UTF8_TO_TCHAR(Root.c_str());
	ei::script::Program Program = TrapJoinProgram(Game, Map, Zone, bAstral, Root, Start);
	const auto Family = Program.trapFamilies.find(Root);
	if (!Test.TestTrue(Label + TEXT(": the shipped script parses and its family is admitted"),
			Program.errors.empty() && Family != Program.trapFamilies.end()))
		return;
	const int32 Story = 3 - (Family->second.slot + 1);  // the story roles outside the covered ones have a copy as well
	const auto Copies = [&](const ei::script::VM& Vm) { return int32(TrapJoinArmed(Vm, Root + TrapJoinCopy).size()); };
	FEITrapJoinHost Host;
	Host.Party = {{1, "h:0", 0, true}, {2, "h:1", 1, true}, {3, "h:2", 2, true}, {4, "g:4", -1, true}};
	ei::script::VM Vm(Program, &Host);
	Vm.start();
	TrapJoinRun(Vm, 80);  // gz1h: the lift's fall before its caller starts the family
	if (!Test.TestEqual(Label + TEXT(": the story role's own trap waits"), int32(TrapJoinArmed(Vm, Root).size()), 1)) return;
	Test.TestEqual(Label + TEXT(": the guest has a copy (before: none)"), Copies(Vm), Story + 1);
	if (!bOldSave)
	{
		Host.Party.push_back({5, "g:5", -1, true});
		TrapJoinRun(Vm, 5);
		Test.TestEqual(Label + TEXT(": a later guest has one too, once"), Copies(Vm), Story + 2);
	}
	const auto Whole = Vm.saveState();
	const auto Saved = bOldSave ? TrapJoinWithout(Whole, {Root + TrapJoinWatch, Root + TrapJoinCopy}) : Whole;
	ei::script::VM Loaded(Program, &Host);
	Test.TestEqual(Label + TEXT(": the save loads whole"), Loaded.restoreState(Saved), 0);
	TrapJoinRun(Loaded, 5);
	Test.TestEqual(Label + TEXT(": each has one copy after the load"), Copies(Loaded), Story + (bOldSave ? 1 : 2));
	if (bOldSave)
	{
		Host.Party.push_back({5, "g:5", -1, true});
		TrapJoinRun(Loaded, 5);
		Test.TestEqual(Label + TEXT(": who joins after that load has one"), Copies(Loaded), Story + 2);
	}
	Test.TestTrue(Label + TEXT(": nobody is near, nothing fires"), Host.Struck.empty());
	Host.Near = {4, 5};
	TrapJoinRun(Loaded, 10);
	std::sort(Host.Struck.begin(), Host.Struck.end());
	Test.TestTrue(Label + TEXT(": the trap acts on both guests, once each, and on no story role"), Host.Struck == std::vector<int64_t>({4, 5}));
}

bool TrapJoinScripts(FAutomationTestBase& Test, bool bOldSave)
{
	ei::GameData* Base = TrapJoinBase();
	if (!Test.TestNotNull(TEXT("the open base campaign"), Base)) return false;
	// VTriger#0#113 starts its eight area checks at once and is gone: VCheck#0#115 is the first of them.
	TrapJoinRegistration(Test, *Base, "maps/zone19.mob", "gz19h", false, "VTriger#0#76",
		{"VCheck#0#86", "VCheck#0#87", "VCheck#0#88", "VCheck#0#115"}, bOldSave);
	TrapJoinFamily(Test, *Base, "maps/zone6.mob", "gz6g", false, "VCheck#0#404", nullptr, bOldSave);
	ei::GameData Astral;
	if (!TrapJoinAstral(Test, Astral)) return !Test.HasAnyErrors();
	TrapJoinRegistration(Test, Astral, "maps/zone13.mob", "gz13g", true, "Trap#0#1", {"Trap#0#2"}, bOldSave);
	TrapJoinFamily(Test, Astral, "maps/zone1.mob", "gz1h", true, "Lift#66", "Lift#63", bOldSave);
	TrapJoinFamily(Test, Astral, "maps/zone9.mob", "gz9g", true, "VCheck#4#8", "VCheck#4#5", bOldSave);
	TrapJoinFamily(Test, Astral, "maps/zonefinal.mob", "gz36j", true, "Trap#0#4", nullptr, bOldSave);
	return !Test.HasAnyErrors();
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrapJoinLateParticipantTest, "CursedLands.Campaign.Script.TrapJoinLateParticipant",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITrapJoinLateParticipantTest::RunTest(const FString& Parameters)
{
	return TrapJoinScripts(*this, false);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrapJoinOldSaveTest, "CursedLands.Campaign.Script.TrapJoinOldSave",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITrapJoinOldSaveTest::RunTest(const FString& Parameters)
{
	return TrapJoinScripts(*this, true);
}
#endif
