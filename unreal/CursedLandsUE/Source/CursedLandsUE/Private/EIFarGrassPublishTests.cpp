#if WITH_DEV_AUTOMATION_TESTS
// AUD-1cb5b21: the far grass showed each newly built tile at once, while the coarser tile it replaced stayed shown
// until all of its replacements were in, so the parent's and the child's nested layouts drew the same roots twice in
// between. Now the built tiles wait hidden and a replacement group is published together (ei::fargrass::publish,
// far_grass.gd _commit_ready): the parent goes as its children appear, a coarser tile appears as the tiles it covers
// go. The real streamer (AEIGrass::UpdateFar) on zone1's land, the focus swept across the far tiles' boundaries.
#include "EIGameData.h"
#include "EIGrass.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFarGrassPublishTest, "CursedLands.Rendering.Grass.FarTilesPublishTogether",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFarGrassPublishTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands"))
			{
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("the base campaign's data"), Data)) return false;
	const int32 OldGrass = EIOptions::Get("gfx_grass");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_grass", OldGrass); };
	EIOptions::Set("gfx_grass", 1);
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Data->GetGameInstance());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	Map->SceneryFactory = [] { return ei::Mob(); };  // the land alone
	FString Failure;
	if (!Map->LoadMap(Data->CampaignRoot(), TEXT("zone1"), TEXT("zone1"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}
	auto* Grass = World->SpawnActor<AEIGrass>();
	if (!TestNotNull(TEXT("the grass"), Grass)) return false;
	Grass->SetActorTickEnabled(false);
	Grass->Setup(Map, TEXT("zone1"));
	if (!TestTrue(TEXT("the far field is on"), Grass->bFar && Grass->Field)) return false;

	// A shown tile and a shown tile it contains: the same roots drawn twice.
	const auto ShownPairs = [&]
	{
		int32 Pairs = 0;
		for (const auto& [A, TA] : Grass->Far)
			for (const auto& [B, TB] : Grass->Far)
				Pairs += TA.bShown && TB.bShown && TA.Mesh && TB.Mesh && TA.Mesh->IsVisible() && TB.Mesh->IsVisible()
					&& !(A == B) && ei::fargrass::contains(A, B) ? 1 : 0;
		return Pairs;
	};
	const FVector2D Size = Map->SizeEI();
	int32 Worst = 0, Frames = 0, Settled = 0, Places = 0;
	bool bHidden = false;
	// Across the map and back, 6 m a step; at each place the streamer runs until its plan is all shown.
	for (int32 Leg = 0; Leg < 2; ++Leg)
		for (double T = 0.1; T <= 0.9; T += 6.0 / FMath::Max(1.0, Size.X))
		{
			const double X = Size.X * (Leg == 0 ? T : 1.0 - T), Y = Size.Y * 0.5;
			const FVector Focus(X * 100.0, -Y * 100.0, double(Map->HeightAtEI(float(X), float(Y))) * 100.0);
			++Places;
			Grass->FarPlanTime = -1.0;  // plan at once (the 0.2 s throttle is world time, which stands still here)
			for (int32 I = 0; I < 200; ++I)
			{
				Grass->UpdateFar(Focus, false);
				++Frames;
				Worst = FMath::Max(Worst, ShownPairs());
				bool bAll = true;
				for (const ei::fargrass::Key& K : Grass->FarPlan)
				{
					const auto It = Grass->Far.find(K);
					bAll &= It != Grass->Far.end() && It->second.bShown;
				}
				if (bAll)
				{
					++Settled;
					break;
				}
			}
			for (const auto& [K, Tile] : Grass->Far)
				bHidden |= Tile.Mesh && Tile.bShown != Tile.Mesh->IsVisible();
		}
	AddInfo(FString::Printf(TEXT("%d frames, %d of %d places settled, tiles built %d, shown %d, retired %d, worst shown parent-child pairs %d (counter %d)"),
		Frames, Settled, Places, Grass->FarBuilt, Grass->FarShown, Grass->FarRetired, Worst, Grass->FarMaxShownOverlaps));
	TestTrue(TEXT("the sweep refines and coarsens tiles"), Grass->FarBuilt > 20 && Grass->FarRetired > 10);
	TestEqual(TEXT("every place's plan ends up shown (no bare area)"), Settled, Places);
	TestFalse(TEXT("a tile's shown flag is its mesh's visibility"), bHidden);
	TestEqual(TEXT("a tile and a tile it contains are never shown together"), Worst, 0);
	TestEqual(TEXT("the streamer's own overlap counter"), Grass->FarMaxShownOverlaps, 0);
	return !HasAnyErrors();
}
#endif
