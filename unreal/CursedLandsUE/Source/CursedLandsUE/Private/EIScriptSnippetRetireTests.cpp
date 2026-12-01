#if WITH_DEV_AUTOMATION_TESTS
// AUD-1d80ea4: every console `@` action built a VM in Snippets that stayed, and was ticked every logic step, for
// the rest of the zone. A finished snippet now goes after its tick; one still asleep stays until it is done, and the
// unknown builtins a finished one met are still counted.
#include "EIGameData.h"
#include "EILmpWorlds.h"
#include "EIScriptSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptSnippetRetireTest, "CursedLands.Campaign.Script.FinishedSnippetsGo",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptSnippetRetireTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with campaign data"), Game)) return false;
	FString Error;
	UWorld* Zone = EILmpWorlds::Create(*Game, TEXT("gz1g"), Error);
	if (!TestNotNull(*FString::Printf(TEXT("zone built (%s)"), *Error), Zone)) return false;
	ON_SCOPE_EXIT {EILmpWorlds::Release(Zone);};
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Zone);
	if (!TestNotNull(TEXT("its script"), Script)) return false;
	const auto Step = [&](int32 Ticks) {for (int32 I = 0; I < Ticks; ++I) EILmpWorlds::Step(*Zone, ei::play::LogicTick);};
	Step(2);
	const int32 Base = Script->SnippetsLive();

	// Five batches of a harmless write, one that sleeps, one with an unknown builtin.
	for (int32 I = 0; I < 5; ++I) TestTrue(TEXT("a write"), Script->RunSnippet(FString::Printf(TEXT("GSSetVar(0,\"q.aud1d80.%d\",1)"), I)));
	TestTrue(TEXT("a sleeping snippet"), Script->RunSnippet(TEXT("Sleep(20)\nGSSetVar(0,\"q.aud1d80.late\",1)")));
	TestTrue(TEXT("an unknown builtin"), Script->RunSnippet(TEXT("NoSuchBuiltinAud1d80(1)")));
	Step(2);
	TestEqual(TEXT("the finished snippets are gone (before: all stayed)"), Script->SnippetsLive(), Base + 1);
	TestEqual(TEXT("their writes ran"), Script->Var("q.aud1d80.4"), 1.0f);
	TestTrue(TEXT("the finished snippet's unknown call is still counted"), Script->UnknownCalls().Contains(TEXT("NoSuchBuiltinAud1d80")));
	Step(30);
	TestEqual(TEXT("the sleeper ran to its end"), Script->Var("q.aud1d80.late"), 1.0f);
	TestEqual(TEXT("and went"), Script->SnippetsLive(), Base);
	for (int32 I = 0; I < 5; ++I) Script->DelVar(TCHAR_TO_UTF8(*FString::Printf(TEXT("q.aud1d80.%d"), I)));
	Script->DelVar("q.aud1d80.late");
	return !HasAnyErrors();
}
#endif
