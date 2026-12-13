#if WITH_DEV_AUTOMATION_TESTS
// AUD-520ebd7: every fog ray (the eye ray and up to four body rays for each hidden pair) copied its query and walked
// the map's list of crowns left out of sight. The pass now builds that query once and each pair copies it once. The
// verdicts stay: a creature behind a wall is hidden after all five rays, one in the open is seen by the eye ray.
#include "EIOptions.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnitFog.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

void EIUnitFogSightCounts(int32& Queries, int32& Rays);

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFogSightQueryTest, "CursedLands.Campaign.Fog.SightQueryBuiltOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFogSightQueryTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(World);
	if (!TestTrue(TEXT("the unit fog is on"), Fog && Fog->IsActive())) return false;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("cube mesh"), Cube)) return false;
	// A wall 4 m ahead of the hero: 20 cm thick, 30 m wide, 10 m tall, across +X only (y from -15 to 15 m).
	AStaticMeshActor* Wall = World->SpawnActor<AStaticMeshActor>(FVector(400.0, 0.0, 300.0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("wall"), Wall)) return false;
	Wall->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
	Wall->GetStaticMeshComponent()->SetStaticMesh(Cube);
	Wall->SetActorScale3D(FVector(0.2, 30.0, 10.0));
	Wall->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("BlockAll"));
	auto Spawn = [World](const FVector& At, bool bParty)
	{
		const FTransform T(FRotator::ZeroRotator, At);
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = bParty;
		U->FinishSpawning(T);
		U->HP = 100;
		U->Stats.LifeSense = 0.0f;
		return U;
	};
	AEIUnit* Hero = Spawn(FVector(0.0, 0.0, 100.0), true);
	if (!TestNotNull(TEXT("hero"), Hero)) return false;
	Hero->Stats.Sight = 3000.0f;
	TArray<AEIUnit*> Behind;
	for (int32 I = 0; I < 4; ++I) Behind.Add(Spawn(FVector(800.0, -300.0 + 200.0 * I, 100.0), false));
	AEIUnit* Open = Spawn(FVector(-800.0, 0.0, 100.0), false);
	if (!TestTrue(TEXT("units"), Open && !Behind.Contains(nullptr))) return false;

	int32 Queries0 = 0, Rays0 = 0, Queries = 0, Rays = 0;
	EIUnitFogSightCounts(Queries0, Rays0);
	Fog->TickAuthority(0.1f);
	EIUnitFogSightCounts(Queries, Rays);
	for (const AEIUnit* U : Behind) TestTrue(TEXT("a creature behind the wall stays hidden"), U->bFogged);
	TestFalse(TEXT("the one in the open is seen"), Open->bFogged);
	TestEqual(TEXT("seen by the eye ray"), Fog->ByEye, 1);
	TestEqual(TEXT("one refresh"), Fog->Refreshes > 0, true);
	// Four hidden pairs take five rays each, the open one one ray.
	TestEqual(TEXT("the rays"), Rays - Rays0, 4 * 5 + 1);
	TestEqual(TEXT("one sight query for the pass (before: one a ray)"), Queries - Queries0, 1);
	// AUD-bd77d56: the option is read on every refresh. Off shows what the wall hid; on again hides it again.
	{
		const int32 WasFog = EIOptions::Get("unit_fog");
		ON_SCOPE_EXIT { EIOptions::Set("unit_fog", WasFog); };
		EIOptions::Set("unit_fog", 0);
		TestFalse(TEXT("with the option off the fog is not active"), Fog->IsActive());
		Fog->TickAuthority(10.0f);  // past the refresh countdown
		for (const AEIUnit* U : Behind)
			TestFalse(TEXT("with the option off a creature behind the wall shows (before: still hidden)"), U->bFogged);
		EIOptions::Set("unit_fog", 1);
		Fog->TickAuthority(10.0f);
		for (const AEIUnit* U : Behind)
			TestTrue(TEXT("with the option on again the wall hides it again"), U->bFogged);
	}
	return !HasAnyErrors();
}

// CL-559/560/563: a unit the party has noticed showed at any range (sight_list_for, and the original's rule keeps it
// while it fights a hero), so one glimpsed once and later sent after a hero showed from places the party never reached.
// It now shows only within the original's relevance radius (2 x the eye's range + 5 m). The play report names the ones
// shown only by notice beyond every eye's reach.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFogNoticedFarTest, "CursedLands.Campaign.Fog.NoticedBeyondReachReported",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFogNoticedFarTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(World);
	if (!TestTrue(TEXT("the unit fog is on"), Fog && Fog->IsActive())) return false;
	auto Spawn = [World](const FVector& At, bool bParty, const TCHAR* Name)
	{
		const FTransform T(FRotator::ZeroRotator, At);
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = bParty;
		U->Prototype = Name;
		U->FinishSpawning(T);
		U->HP = 100;
		U->Stats.LifeSense = 0.0f;
		return U;
	};
	AEIUnit* Hero = Spawn(FVector(0.0, 0.0, 100.0), true, TEXT("hero"));
	if (!TestNotNull(TEXT("hero"), Hero)) return false;
	Hero->Stats.Sight = 3000.0f;  // 30 m
	Hero->SpawnDefaultController();
	AEIUnitAI* Eye = Cast<AEIUnitAI>(Hero->GetController());
	if (!TestNotNull(TEXT("the hero's AI"), Eye)) return false;
	AEIUnit* Near = Spawn(FVector(1000.0, 0.0, 100.0), false, TEXT("near"));      // 10 m: in reach
	AEIUnit* Far = Spawn(FVector(-10000.0, 0.0, 100.0), false, TEXT("far"));     // 100 m, noticed
	AEIUnit* Chaser = Spawn(FVector(0.0, -5000.0, 100.0), false, TEXT("chaser"));  // 50 m, noticed
	AEIUnit* Stranger = Spawn(FVector(0.0, 9000.0, 100.0), false, TEXT("stranger"));  // 90 m, not noticed
	if (!TestTrue(TEXT("units"), Near && Far && Chaser && Stranger)) return false;
	Eye->RestoreNoticed(Near);
	Eye->RestoreNoticed(Far);
	Eye->RestoreNoticed(Chaser);

	Fog->TickAuthority(0.1f);
	TestFalse(TEXT("the near one is seen"), Near->bFogged);
	// The hero's 30 m sight: relevance 65 m. Before: the noticed one was shown at 100 m too.
	TestTrue(TEXT("a noticed one beyond the relevance radius (100 m) is hidden"), Far->bFogged);
	TestFalse(TEXT("a noticed one within it (50 m) is still seen, as the original's pursuer"), Chaser->bFogged);
	TestTrue(TEXT("an unnoticed one that far stays hidden"), Stranger->bFogged);
	TestEqual(TEXT("one unit shown only by notice beyond reach"), Fog->NoticedFar, 1);
	TestEqual(TEXT("its peak"), Fog->PeakNoticedFar, 1);
	TestTrue(TEXT("the farthest names the unit, the eye and the distance"),
		Fog->FarthestNoticed.StartsWith(TEXT("chaser seen by hero at 50.0 m (reach ")) && Fog->FarthestNoticed.Contains(TEXT("), alive")));
	return !HasAnyErrors();
}
#endif
