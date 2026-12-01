#if WITH_DEV_AUTOMATION_TESTS
// AUD-e1b870e: a console "@" action ran on a later script tick while queries and setvar ran at once, so a command
// file's "@GSSetVar(...)" then "#GSGetVar(...)" printed the old value and a later setvar was overwritten by the
// earlier action. The console's actions now run before their line returns (ConsoleCommands._eval), paused or not:
// RunSnippet(..., bNow), which every console action calls.
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIScriptSubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
std::unique_ptr<ei::Terrain> ConsoleOrderTerrain()
{
	ei::Bytes Header(38, 0);
	auto Put = [&](int At, uint32_t Value) { for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	return ei::arena::courtyardHeader(std::move(Header), false);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIConsoleOrderTest, "CursedLands.Development.Console.ActionBeforeNextLine",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIConsoleOrderTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ConsoleOrderTerrain(), Mob, {});
	if (!TestTrue(TEXT("a level script runs"), Script->Start(Map, {}, {}))) return false;
	// Read after write: "@GSSetVar" then "#GSGetVar", no script tick between (a command file's lines).
	TestTrue(TEXT("the action is accepted"), Script->RunSnippet(TEXT("GSSetVar(0,\"aud_e1b870e\",9)"), nullptr, true));
	TestEqual(TEXT("the next line reads the action's write (before: the old value until a tick)"), Script->Var("aud_e1b870e"), 9.0f);
	TestEqual(TEXT("a finished console action leaves nothing queued"), Script->SnippetsLive(), 0);
	// An action, then a setvar: the setvar stays through the following ticks.
	Script->RunSnippet(TEXT("GSSetVar(0,\"aud_e1b870e\",3)"), nullptr, true);
	Script->SetVar("aud_e1b870e", 5.0f);
	for (int32 I = 0; I < 3; ++I) Script->Tick(0.055f);
	TestEqual(TEXT("a later setvar is not overwritten by the earlier action (before: 3)"), Script->Var("aud_e1b870e"), 5.0f);
	// A setvar, then an action: the action's value at once.
	Script->SetVar("aud_e1b870e", 6.0f);
	Script->RunSnippet(TEXT("GSSetVar(0,\"aud_e1b870e\",7)"), nullptr, true);
	TestEqual(TEXT("the action after a setvar writes at once"), Script->Var("aud_e1b870e"), 7.0f);
	// A statement that waits keeps its later part on the script ticks.
	Script->RunSnippet(TEXT("GSSetVar(0,\"aud_e1b870e.a\",1) Sleep(1) GSSetVar(0,\"aud_e1b870e.b\",1)"), nullptr, true);
	TestEqual(TEXT("its first part ran"), Script->Var("aud_e1b870e.a"), 1.0f);
	TestEqual(TEXT("its waiting part did not"), Script->Var("aud_e1b870e.b"), 0.0f);
	TestEqual(TEXT("and stays queued"), Script->SnippetsLive(), 1);
	// Control: a script's own snippet still starts on the next tick.
	Script->RunSnippet(TEXT("GSSetVar(0,\"aud_e1b870e.c\",1)"));
	TestEqual(TEXT("a deferred snippet waits for the tick"), Script->Var("aud_e1b870e.c"), 0.0f);
	Script->Tick(0.055f);
	TestEqual(TEXT("and runs on it"), Script->Var("aud_e1b870e.c"), 1.0f);
	return !HasAnyErrors();
}
#endif
