#if WITH_DEV_AUTOMATION_TESTS
// AUD-6d856c3: the graphics option that refines steep cliff walls (gfx_terrain_cliffs) also handed the refined mesh to
// the terrain's collision, so a visual option moved traces (the cursor, sight, the camera) and the engine-nav fallback
// off the authored ground the movement grid uses. The refined mesh is now drawn only and the sector's authored triangles
// stay its collision, as Godot keeps the cliff mesh to the presentation. The zone is loaded with the option off and on
// and the terrain's collision heights must agree everywhere.
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
struct FCliffRun
{
	TArray<float> Heights;  // per sample: the first terrain hit's height (cm), NaN for none
	double Refined = 0.0;
	bool bLoaded = false;
};

FCliffRun LoadAndTrace(const FString& Root, const FString& Zone, int32 Step, int32 Cells)
{
	FCliffRun Out;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!World) return Out;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!Map) return Out;
	Map->bWind = false;
	Map->bCollision = true;
	FString Failure;
	Out.bLoaded = Map->LoadMap(Root, Zone, Zone, false, false, Failure);
	if (!Out.bLoaded) return Out;
	Out.Refined = Map->Stats.FindRef(TEXT("cliff_refined_sectors"));
	const FVector2D Size = Map->SizeEI();
	FCollisionQueryParams Params(SCENE_QUERY_STAT(EICliffCollisionTest), true);
	for (int32 Y = 0; Y < Cells; ++Y)
		for (int32 X = 0; X < Cells; ++X)
		{
			// EI metres to Unreal centimetres (Y negated).
			const double Ex = (X + 0.5) * Size.X / Cells, Ey = (Y + 0.5) * Size.Y / Cells;
			const FVector Top(Ex * 100.0, -Ey * 100.0, 50000.0), Bottom(Ex * 100.0, -Ey * 100.0, -50000.0);
			TArray<FHitResult> Hits;
			World->LineTraceMultiByChannel(Hits, Top, Bottom, ECC_WorldStatic, Params);
			float Z = NAN;
			for (const FHitResult& H : Hits)
				if (H.GetActor() == Map) { Z = float(H.ImpactPoint.Z); break; }
			Out.Heights.Add(Z);
		}
	(void)Step;
	return Out;
}
}  // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICliffCollisionTest, "CursedLands.Development.Terrain.CliffRefinementKeepsCollision",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICliffCollisionTest::RunTest(const FString& Parameters)
{
	FString Root;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen()) { Root = Data->CampaignRoot(); break; }
	if (!TestFalse(TEXT("the game's folder"), Root.IsEmpty())) return false;
	const int32 Cliffs = EIOptions::Get("gfx_terrain_cliffs"), Terrain = EIOptions::Get("gfx_terrain"), Soft = EIOptions::Get("gfx_soft_ground");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("gfx_terrain_cliffs", Cliffs);
		EIOptions::Set("gfx_terrain", Terrain);
		EIOptions::Set("gfx_soft_ground", Soft);
	};
	EIOptions::Set("gfx_terrain", FMath::Max(Terrain, 1));
	EIOptions::Set("gfx_soft_ground", 0);  // the cliffs alone
	constexpr int32 Cells = 192;
	EIOptions::Set("gfx_terrain_cliffs", 0);
	const FCliffRun Plain = LoadAndTrace(Root, TEXT("zone19"), 0, Cells);
	EIOptions::Set("gfx_terrain_cliffs", 1);
	const FCliffRun Refined = LoadAndTrace(Root, TEXT("zone19"), 0, Cells);
	if (!TestTrue(TEXT("zone19 loads both ways"), Plain.bLoaded && Refined.bLoaded)) return false;
	TestEqual(TEXT("off: no refined sector"), Plain.Refined, 0.0);
	if (!TestTrue(TEXT("on: cliffs are refined"), Refined.Refined > 0.0)) return false;
	int32 Hit = 0, Moved = 0;
	float Worst = 0.0f;
	for (int32 I = 0; I < Plain.Heights.Num(); ++I)
	{
		const float A = Plain.Heights[I], B = Refined.Heights[I];
		if (FMath::IsNaN(A) && FMath::IsNaN(B)) continue;
		++Hit;
		const float D = FMath::IsNaN(A) || FMath::IsNaN(B) ? 1.0e6f : FMath::Abs(A - B);
		Worst = FMath::Max(Worst, D);
		Moved += D > 2.0f ? 1 : 0;
	}
	TestTrue(TEXT("the terrain is traced"), Hit > Cells * Cells / 2);
	// Before: the refined cliff faces moved the collision with the option.
	if (Moved) AddError(FString::Printf(TEXT("%d of %d traces moved with the cliff option (worst %.1f cm)"), Moved, Hit, Worst));
	return !HasAnyErrors();
}
#endif
