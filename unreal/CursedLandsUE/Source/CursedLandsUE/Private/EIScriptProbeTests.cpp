#if WITH_DEV_AUTOMATION_TESTS
// AUD-dfe71c1: a checkpoint's read-only query (RecordedEval with bReadOnly) evaluated on the level's VM, and Any / Every
// set their iterator by name: a name without a local wrote the live global. A read-only query now observes
// through VM::probe and leaves the globals as they were; a writing query still sets them.
#include "EIGameData.h"
#include "EILmpWorlds.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptProbeTest, "CursedLands.Campaign.Script.ReadOnlyQueryKeepsGlobals",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptProbeTest::RunTest(const FString& Parameters)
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
	for (int32 I = 0; I < 2; ++I) EILmpWorlds::Step(*Zone, ei::play::LogicTick);
	TArray<int64> Ids;
	for (TActorIterator<AEIUnit> It(Zone); It && Ids.Num() < 2; ++It)
		if (It->ScriptId > 0 && !Ids.Contains(It->ScriptId)) Ids.Add(It->ScriptId);
	if (!TestEqual(TEXT("two units with script ids"), Ids.Num(), 2)) return false;

	double Number = 0;
	const auto Query = [&](const FString& Expression, bool bReadOnly)
	{
		Number = 0;
		Error.Reset();
		TestTrue(*(Expression + TEXT(": ") + Error), Script->RecordedEval(Expression, bReadOnly, Number, Error));
		return Number;
	};
	const FString First = FString::Printf(TEXT("GetObject(%lld)"), Ids[0]), Second = FString::Printf(TEXT("GetObject(%lld)"), Ids[1]);
	// A writing query sets the global iterator, as the language does.
	Query(FString::Printf(TEXT("Any(qaudprobe, %s, IsEqual(1, 1))"), *First), false);
	TestEqual(TEXT("the writing query set it"), Query(TEXT("GetObjectID(qaudprobe)"), true), double(Ids[0]));
	// Read-only ones see their iterator inside the expression and leave the global alone.
	TestEqual(TEXT("Any's iterator inside it"), Query(FString::Printf(TEXT("Any(qaudprobe, %s, IsEqual(GetObjectID(qaudprobe), %lld))"), *Second, Ids[1]), true), 1.0);
	TestEqual(TEXT("Every's"), Query(FString::Printf(TEXT("Every(qaudprobe, %s, IsEqual(GetObjectID(qaudprobe), %lld))"), *Second, Ids[1]), true), 1.0);
	TestEqual(TEXT("the global is as the writing query left it (before: the probed unit)"), Query(TEXT("GetObjectID(qaudprobe)"), true), double(Ids[0]));
	return !HasAnyErrors();
}
#endif
