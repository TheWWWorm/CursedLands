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
#endif
