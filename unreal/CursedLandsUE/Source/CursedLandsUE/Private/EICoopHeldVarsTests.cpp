#if WITH_DEV_AUTOMATION_TESTS
// CL-402: LmpTravel's contexts share one session.state (lmp_travel.gd FIELDS swaps only per-world fields), so a
// zone held beside the session's world plays on that world's campaign variables. Before, the held zone's script
// started on an empty table of its own: the guest's variable sync (read from the session's world) missed what the
// held quest wrote, and a quest finished there by a party alone never reached the base's giver (SideQuests.finish's
// "_3" topic), and was lost when the held world was released.
#include "EIGameData.h"
#include "EILmp.h"
#include "EILmpWorlds.h"
#include "EIPlayGameMode.h"
#include "EIScriptSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHeldVarsTest, "CursedLands.Coop.Lmp.HeldSharesVariables",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopHeldVarsTest::RunTest(const FString& Parameters)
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
	UWorld* World = Game->GetWorld();
	UEIScriptSubsystem* Base = World ? UEIScriptSubsystem::Get(World) : nullptr;
	if (!TestNotNull(TEXT("the session's world's script"), Base)) return false;
	const TMap<FString, float> Before = Base->Vars();
	// The base's own values come back as they were; the keys written here go.
	ON_SCOPE_EXIT
	{
		const TMap<FString, float> After = Base->Vars();
		for (const auto& V : After)
			if (const float* Was = Before.Find(V.Key)) {if (*Was != V.Value) Base->SetVar(TCHAR_TO_UTF8(*V.Key), *Was);}
			else Base->DelVar(TCHAR_TO_UTF8(*V.Key));
	};
	Base->SetVar("q.cl402.base.1", 2.0f);
	if (!TestEqual(TEXT("the base's script holds a value"), Base->Var("q.cl402.base.1"), 2.0f)) return false;

	FString Error;
	UWorld* Sub = EILmpWorlds::Create(*Game, TEXT("gz1g"), Error);
	if (!TestNotNull(*FString::Printf(TEXT("held zone built (%s)"), *Error), Sub)) return false;
	ON_SCOPE_EXIT {EILmpWorlds::Release(Sub);};
	UEIScriptSubsystem* Held = UEIScriptSubsystem::Get(Sub);
	if (!TestTrue(TEXT("the held zone has its own script"), Held && Held != Base)) return false;

	TestEqual(TEXT("the held zone reads the base's variable"), Held->Var("q.cl402.base.1"), 2.0f);
	Held->SetVar("q.cl402.held.1", 3.0f);
	TestEqual(TEXT("the base reads the held zone's write"), Base->Var("q.cl402.held.1"), 3.0f);
	// The held zone's own script (GSSetVar in its machine) writes the one table too.
	TestTrue(TEXT("a script statement in the held zone"), Held->RunSnippet(TEXT("GSSetVar(0,\"q.cl402.script.1\",4)")));
	for (int32 I = 0; I < 10; ++I) EILmpWorlds::Step(*Sub, ei::play::LogicTick);
	TestEqual(TEXT("the base reads the held script's GSSetVar"), Base->Var("q.cl402.script.1"), 4.0f);
	bool bListed = false;
	for (const auto& V : Held->VarList()) bListed |= V.first == "q.cl402.base.1";
	TestTrue(TEXT("the held zone's list is the base's (the guest's sync, the journal)"), bListed);

	// SideQuests.finish for the quest a party finished alone in the held zone: the base's giver gets it.
	if (auto* Lmp = Game->GetSubsystem<UEILmpSubsystem>())
	{
		const auto CycleWas = Lmp->Cycle;
		const bool bActiveWas = Lmp->bActive;
		ON_SCOPE_EXIT {Lmp->Cycle = CycleWas;Lmp->bActive = bActiveWas;};
		Lmp->bActive = true;
		Lmp->Cycle.quest = "cl402q";
		TestTrue(TEXT("the quest is finished in the held zone"), Lmp->QuestFinished(EILmpWorlds::ModeOf(Sub), TEXT("cl402q")));
		TestEqual(TEXT("the base sees it finished"), Base->Var("q.cl402q.cl402q.1"), 2.0f);
		TestEqual(TEXT("the base's network zone flag"), Base->Var(ei::lmp::GameZoneVar), 1.0f);
	}
	else AddError(TEXT("no LMP subsystem"));
	return true;
}
#endif
