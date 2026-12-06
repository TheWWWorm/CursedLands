#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audit AUD-feb0e54: UnitSee's on-demand scan cut targets beyond the visual notice radius before the full sense
// check, so a living target within the watcher's life sense was missed until the regular AI pass noticed it. The
// original fixture (docs/original-parity-perception-triggers.md): a target 14 m behind a watcher of sight 10 m and
// life sense 15 m is sensed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptLifeSenseSeeTest, "CursedLands.Campaign.Script.UnitSeeLifeSense",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptLifeSenseSeeTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEIScriptSubsystem* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&Header](int At, uint32 Value)
	{
		for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});

	// 101 the watcher at the origin facing +X; 102 14 m behind it, 103 16 m to its side (beyond life sense too).
	const FVector Places[] = {FVector(5000, 5000, 200), FVector(3600, 5000, 200), FVector(5000, 6600, 200)};
	TArray<AEIUnit*> Npcs;
	for (int32 I = 0; I < 3; ++I)
	{
		const FTransform At(FRotator::ZeroRotator, Places[I]);
		AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, Map, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
		if (!TestTrue(TEXT("unit and controller"), Unit && AI)) return false;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(At);
		Unit->ScriptId = 101 + I;
		Unit->SpawnIndex = I;
		Unit->Stats.Peripheral = 0.0f;
		Unit->Stats.LifeSense = I == 0 ? 15.0f : 0.0f;
		Unit->Stats.LifeDetect = 1.0f;
		AI->Possess(Unit);
		AI->Configure(1, 500.0f, FVector::ZeroVector);
		AI->ApplySenses(1000.0f, 120.0f);
		Npcs.Add(Unit);
	}
	if (!TestTrue(TEXT("the script runs"), Script->Start(Map, Npcs, {}))) return false;

	auto Eval = [&](const TCHAR* Expression)
	{
		double Number = -1.0;
		FString Error;
		const bool bOk = Script->RecordedEval(Expression, true, Number, Error);
		TestTrue(FString(TEXT("evaluates ")) + Expression + TEXT(": ") + Error, bOk);
		return FString::SanitizeFloat(Number, 0);
	};
	TestEqual(TEXT("only the target within life sense is seen, before any AI pass"),
		Eval(TEXT("GroupSize(UnitSee(GetObject(101)))")), FString(TEXT("1")));
	TestEqual(TEXT("it is the one behind"), Eval(TEXT("GroupHas(UnitSee(GetObject(101)), GetObject(102))")), FString(TEXT("1")));
	TestEqual(TEXT("one beyond life sense and sight is not"), Eval(TEXT("GroupHas(UnitSee(GetObject(101)), GetObject(103))")), FString(TEXT("0")));
	return true;
}
// AUD-2f33378: every UnitSee / GroupSee rescanned the world's units for each watcher, several times per poll (about 88%
// of the Foothills' script time, 6.5 queries a frame). Within a script tick a watcher's noticed list is now kept until
// a builtin that is not a pure query runs (vm.gd _seen_memo). The answers stay those of a fresh scan.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptSightMemoTest, "CursedLands.Campaign.Script.SightMemoWithinATick",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptSightMemoTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEIScriptSubsystem* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&Header](int At, uint32 Value)
	{
		for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	// 101 watches with a 15 m life sense; 102 is 14 m behind it, 103 16 m to its side.
	const FVector Places[] = {FVector(5000, 5000, 200), FVector(3600, 5000, 200), FVector(5000, 6600, 200)};
	TArray<AEIUnit*> Npcs;
	for (int32 I = 0; I < 3; ++I)
	{
		const FTransform At(FRotator::ZeroRotator, Places[I]);
		AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, Map, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
		if (!TestTrue(TEXT("unit and controller"), Unit && AI)) return false;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(At);
		Unit->ScriptId = 101 + I;
		Unit->SpawnIndex = I;
		Unit->Stats.Peripheral = 0.0f;
		Unit->Stats.LifeSense = I == 0 ? 15.0f : 0.0f;
		Unit->Stats.LifeDetect = 1.0f;
		AI->Possess(Unit);
		AI->Configure(1, 500.0f, FVector::ZeroVector);
		AI->ApplySenses(1000.0f, 120.0f);
		Npcs.Add(Unit);
	}
	if (!TestTrue(TEXT("the script runs"), Script->Start(Map, Npcs, {}))) return false;
	auto Eval = [&](const TCHAR* Expression)
	{
		double Number = -1.0;
		FString Error;
		TestTrue(FString(TEXT("evaluates ")) + Expression + TEXT(": ") + Error, Script->RecordedEval(Expression, false, Number, Error));
		return int32(Number);
	};
	// Outside a tick: every query scans.
	int32 Scans = Script->NoticeScans;
	TestEqual(TEXT("seen"), Eval(TEXT("GroupSize(UnitSee(GetObject(101)))")), 1);
	TestEqual(TEXT("seen again"), Eval(TEXT("GroupHas(UnitSee(GetObject(101)), GetObject(102))")), 1);
	TestEqual(TEXT("outside a tick each query scans"), Script->NoticeScans - Scans, 2);
	// Within a tick: one scan per watcher, the same answers (before: one scan per query).
	Script->bSightMemo = true;
	Scans = Script->NoticeScans;
	TestEqual(TEXT("tick: seen"), Eval(TEXT("GroupSize(UnitSee(GetObject(101)))")), 1);
	TestEqual(TEXT("tick: the one behind"), Eval(TEXT("GroupHas(UnitSee(GetObject(101)), GetObject(102))")), 1);
	TestEqual(TEXT("tick: not the one beyond"), Eval(TEXT("GroupHas(UnitSee(GetObject(101)), GetObject(103))")), 0);
	TestEqual(TEXT("tick: GroupSee of the same watcher"), Eval(TEXT("GroupSize(GroupSee(GetObject(101)))")), 1);
	TestEqual(TEXT("tick: one scan for four queries"), Script->NoticeScans - Scans, 1);
	// A builtin that changes the world ends the memo: the next query scans again.
	// (HideObject: the unit behind drops out of what is seen, which a kept list would still name.)
	Eval(TEXT("HideObject(GetObject(102), 1)"));
	TestEqual(TEXT("tick: after a change, the hidden unit is not seen"), Eval(TEXT("GroupSize(UnitSee(GetObject(101)))")), 0);
	TestEqual(TEXT("tick: a change forces a new scan"), Script->NoticeScans - Scans, 2);
	Script->bSightMemo = false;
	Script->SightMemo.Reset();
	// A real tick ends with no memo kept.
	Script->TickAuthority(0.06f);
	TestFalse(TEXT("after a tick: no memo"), Script->bSightMemo || Script->SightMemo.Num() > 0);
	return true;
}
#endif
