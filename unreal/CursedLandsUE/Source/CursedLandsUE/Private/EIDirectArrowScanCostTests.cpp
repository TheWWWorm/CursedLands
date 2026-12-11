#if WITH_DEV_AUTOMATION_TESTS
// AUD-d974da1: each live direct arrow (and the reticle) runs two passes over the zone's units every frame:
// SceneFraction builds its ignore list from every unit and replica before one line trace, and RayBody tests every
// unit's cylinder. The finding asked for the frame cost in a crowded scene before any change. This measures one
// arrow's per-frame work, SceneFraction plus RayBody, over a crowd of 200 units (a crowded stock zone has about 100 to
// 200) on the production functions, and holds it to a budget that leaves eight arrows in flight well inside a frame.
#include "EIDirectAim.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDirectArrowScanCostTest, "CursedLands.Campaign.Combat.DirectArrowScanCost",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDirectArrowScanCostTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("a game instance with game data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};

	// A crowd of 200 on a 20 x 10 grid 2 m apart, the shooter at one edge.
	constexpr int32 Crowd = 200;
	TArray<AEIUnit*> Units;
	for (int32 I = 0; I < Crowd + 1; ++I)
	{
		const FVector At = I == 0 ? FVector(-500.0, 1000.0, 100.0) : FVector(((I - 1) % 20) * 200.0, ((I - 1) / 20) * 200.0, 100.0);
		const FTransform Transform(At);
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) continue;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->bPlayerUnit = I == 0;
		Unit->Side = I == 0 ? 0 : 1;
		Unit->FinishSpawning(Transform);
		Unit->Body.empty = true;
		Unit->HP = Unit->Stats.MaxHP = 100.0f;
		Units.Add(Unit);
	}
	if (!TestEqual(TEXT("the crowd and the shooter"), Units.Num(), Crowd + 1)) return false;
	AEIUnit* Shooter = Units[0];
	const FVector From = EIDirectAim::Muzzle(Shooter);

	// One arrow's frame: the scenery fraction, then the nearest body before it, along a fanned set of shots.
	constexpr int32 Frames = 2000;
	int32 Hits = 0;
	const auto Frame = [&](int32 K)
	{
		const double Angle = FMath::DegreesToRadians(-30.0 + 60.0 * (K % 61) / 60.0);
		const FVector End = From + FVector(FMath::Cos(Angle), FMath::Sin(Angle), -0.02) * 6000.0;
		float Fraction = EIDirectAim::SceneFraction(World, Shooter, From, End);
		Hits += EIDirectAim::RayBody(World, Shooter, From, End, Fraction) ? 1 : 0;
	};
	for (int32 K = 0; K < 100; ++K) Frame(K);  // warm the caches and the query paths
	Hits = 0;
	const double Start = FPlatformTime::Seconds();
	for (int32 K = 0; K < Frames; ++K) Frame(K);
	const double PerArrowUs = (FPlatformTime::Seconds() - Start) * 1e6 / Frames;
	AddInfo(FString::Printf(TEXT("%d units: one direct arrow's frame (SceneFraction + RayBody) %.1f us; %d of %d shots hit a body"),
		Crowd, PerArrowUs, Hits, Frames));
	TestTrue(TEXT("the shots reach the crowd"), Hits > Frames / 4);
	// Measured 48 us on 2026-12-07 (RTX 3090 Ti workstation). The guard: four times that, still under 2 ms for eight
	// arrows and the reticle in a 16.7 ms frame, so a busy machine does not trip it but a much costlier scan does.
	TestTrue(FString::Printf(TEXT("one arrow's frame stays under 200 us (measured %.1f us)"), PerArrowUs), PerArrowUs < 200.0);
	return !HasAnyErrors();
}
#endif
