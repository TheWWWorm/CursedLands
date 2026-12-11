// LDP-1deeccc (owner, Q-132): a quick load, a death reload or a return to the zone just left built that zone's terrain
// atlas and scenery textures again (about 0.6 s in gz2g, up to 0.8 s in zone1 with HD textures). Only the main menu's
// islands were kept. AEIMapActor::LoadMap now keeps the last campaign zone beside the islands: loading the same zone
// again reuses its prepared atlas, another zone replaces it, and the kept islands stay.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIGameData.h"
#include "EIMapActor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

void EIMapClearKeptMaps();  // EIMapActor.cpp

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIZoneMapKeepTest, "CursedLands.Campaign.Load.LastZoneKeepsItsAtlas",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIZoneMapKeepTest::RunTest(const FString& Parameters)
{
	FString Root;
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
			{
				Root = Data->CampaignRoot();
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestTrue(TEXT("the base campaign's data"), !Root.IsEmpty() && GI)) return false;
	EIMapClearKeptMaps();
	ON_SCOPE_EXIT { EIMapClearKeptMaps(); };

	// One map in a world of its own, gone again afterwards (a travel): its atlas builds and kept-map uses.
	const auto Load = [&](const TCHAR* Name, int32& Builds, int32& KeptUses) -> bool
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(GI);
		ON_SCOPE_EXIT
		{
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		};
		auto* Map = World->SpawnActor<AEIMapActor>();
		if (!Map) return false;
		Map->bWind = false;
		FString Failure;
		if (!Map->LoadMap(Root, Name, Name, false, false, Failure))
		{
			AddError(FString::Printf(TEXT("%s: %s"), Name, *Failure));
			return false;
		}
		Builds = int32(Map->Stats.FindRef(TEXT("terrain_atlas_builds")));
		KeptUses = int32(Map->Stats.FindRef(TEXT("kept_map_builds")));
		AddInfo(FString::Printf(TEXT("%s: atlas builds %d, prepare %.1f ms, kept uses so far %d"), Name, Builds,
			Map->Stats.FindRef(TEXT("terrain_atlas_prepare_ms")), KeptUses));
		return true;
	};
	struct FStep { const TCHAR* Map; int32 Builds; const TCHAR* Why; };
	const FStep Steps[] = {
		{TEXT("zone1"), 1, TEXT("the first load prepares the zone")},
		{TEXT("zone1"), 0, TEXT("a reload of the same zone reuses it (before: prepared again)")},
		{TEXT("zonemainmenunew"), 1, TEXT("the menu island prepares its own")},
		{TEXT("zone1"), 0, TEXT("the zone stays kept beside the island")},
		{TEXT("zonemainmenunew"), 0, TEXT("the island stays kept beside the zone")},
		{TEXT("zone2"), 1, TEXT("another zone prepares its own")},
		{TEXT("zone1"), 1, TEXT("only the last zone is kept")},
		{TEXT("zone1"), 0, TEXT("and kept again")},
		{TEXT("zonemainmenunew"), 0, TEXT("zones never push out the island")},
	};
	int32 LastUses = -1;
	for (const FStep& Step : Steps)
	{
		int32 Builds = -1, Uses = -1;
		if (!TestTrue(FString::Printf(TEXT("%s loads"), Step.Map), Load(Step.Map, Builds, Uses))) return false;
		TestEqual(FString::Printf(TEXT("%s: %s"), Step.Map, Step.Why), Builds, Step.Builds);
		if (LastUses >= 0)
			TestEqual(FString::Printf(TEXT("%s: a kept map is used exactly when the atlas is not prepared"), Step.Map), Uses - LastUses, Step.Builds ? 0 : 1);
		LastUses = Uses;
	}
	return !HasAnyErrors();
}

// AUD-9536530: the macro, detail, caustic, ripple and foam patterns depend only on their generator inputs, not on the
// map, yet each map actor generated them again. TerrainPattern keeps them rooted for the process: a fresh load of a
// zone after the previous world is gone and collected (a travel) asks for the same patterns and builds none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIProceduralPatternsKeptTest, "CursedLands.Campaign.Load.ProceduralPatternsBuiltOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIProceduralPatternsKeptTest::RunTest(const FString& Parameters)
{
	FString Root;
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
			{
				Root = Data->CampaignRoot();
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestTrue(TEXT("the base campaign's data"), !Root.IsEmpty() && GI)) return false;
	ON_SCOPE_EXIT { EIMapClearKeptMaps(); };
	const auto Load = [&](const TCHAR* Name, int32& Asked, int32& Built) -> bool
	{
		EIMapClearKeptMaps();  // a fresh build of the map, not the kept one
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(GI);
		ON_SCOPE_EXIT
		{
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);  // the travel's collection
		};
		auto* Map = World->SpawnActor<AEIMapActor>();
		if (!Map) return false;
		Map->bWind = false;
		FString Failure;
		if (!Map->LoadMap(Root, Name, Name, false, false, Failure))
		{
			AddError(FString::Printf(TEXT("%s: %s"), Name, *Failure));
			return false;
		}
		Asked = int32(Map->Stats.FindRef(TEXT("procedural_requests")));
		Built = int32(Map->Stats.FindRef(TEXT("procedural_builds")));
		AddInfo(FString::Printf(TEXT("%s: %d patterns asked, %d built (%.1f ms)"), Name, Asked, Built, Map->Stats.FindRef(TEXT("procedural_ms"))));
		return true;
	};
	int32 Asked = 0, Built = 0;
	if (!TestTrue(TEXT("zone1 loads"), Load(TEXT("zone1"), Asked, Built))) return false;
	const int32 FirstAsked = Asked;
	if (!TestTrue(TEXT("zone1 loads again after its world was collected"), Load(TEXT("zone1"), Asked, Built))) return false;
	TestTrue(TEXT("the fresh load asks for its patterns"), Asked > 0 && Asked == FirstAsked);
	TestEqual(TEXT("and builds none of them (each map built them again before the shared cache)"), Built, 0);
	return !HasAnyErrors();
}
#endif
