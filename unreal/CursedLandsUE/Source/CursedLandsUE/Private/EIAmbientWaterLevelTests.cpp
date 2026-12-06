#if WITH_DEV_AUTOMATION_TESTS
// AUD-c55f68f: the ambient layer (wildlife and ground particles) read the water at its authored levels: its sampler
// was made with 64 zero offsets and nothing told it when a script moved a liquid. In the Canyon of Death the zone8
// script drains a channel by 2.3 m; the exposed bed stayed wet for the frogs and the shore particles, and a rise left
// ground effects under the surface. Godot's habitats keep the water offsets in their signature. Now the map's water
// rebuild (AEIMapActor::FlushWaterRebuild) refreshes the ambient water as it does the mist's. Real zone8 terrain.
#include "EIAmbientLife.h"
#include "EIDaylightSubsystem.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAmbientWaterLevelTest, "CursedLands.Campaign.Ambient.WaterFollowsTheLevel",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAmbientWaterLevelTest::RunTest(const FString& Parameters)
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
	const int32 OldWildlife = EIOptions::Get("gfx_ambient_wildlife");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_ambient_wildlife", OldWildlife); };
	EIOptions::Set("gfx_ambient_wildlife", 1);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	Map->SceneryFactory = [] { return ei::Mob(); };  // the canyon's land and water, no objects
	FString Failure;
	if (!Map->LoadMap(Root, TEXT("zone8"), TEXT("zone8"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}
	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
	if (!TestTrue(TEXT("the zone's daylight record"), Day && Day->Start(TEXT("zone8")))) return false;
	auto* Life = World->SpawnActor<AEIAmbientLife>();
	if (!TestNotNull(TEXT("the ambient layer"), Life)) return false;
	Life->Setup(Map, TEXT("zone8"));
	if (!TestTrue(TEXT("the canyon has ambient wildlife"), Life->Context != TEXT("unknown"))) return false;

	// A water cell a little over its bed: drained 2.3 m as the zone8 script does, the bed is bare.
	const ei::Terrain* T = Map->TerrainData();
	if (!TestTrue(TEXT("the canyon has water"), T && !T->water.empty())) return false;
	const int32 W = T->sectorsX * 32, H = T->sectorsY * 32;
	ei::Vec2 Point{-1.0f, -1.0f};
	int32 Material = -1;
	for (int32 Y = 2; Y < H - 2 && Material < 0; ++Y)
		for (int32 X = 2; X < W - 2; ++X)
		{
			const size_t At = size_t(Y) * size_t(W) + size_t(X);
			const float Ground = T->heightAt(X + 0.5f, Y + 0.5f), Water = T->water[At];
			if (FMath::IsFinite(Water) && T->waterMat[At] != 255 && Water - Ground > 0.4f && Water - Ground < 1.5f
				&& Life->HabitatForTest({X + 0.5f, Y + 0.5f}).wet)
			{
				Point = {X + 0.5f, Y + 0.5f};
				Material = T->waterMat[At];
				break;
			}
		}
	if (!TestTrue(TEXT("a shallow, wet cell"), Material >= 0)) return false;
	const ei::ambient::Habitat Before = Life->HabitatForTest(Point);
	Map->SetWaterOffset(Material, -2.3f, false);
	Map->FlushWaterRebuild();
	const ei::ambient::Habitat Drained = Life->HabitatForTest(Point);
	AddInfo(FString::Printf(TEXT("cell %.1f %.1f material %d: before wet %d area %hs height %.2f; drained wet %d area %hs height %.2f"),
		Point.x, Point.y, Material, Before.wet, Before.area.c_str(), Before.height, Drained.wet, Drained.area.c_str(), Drained.height));
	TestTrue(TEXT("the drain was taken (refreshes)"), Life->WaterRefreshes >= 1);
	TestFalse(TEXT("the drained bed is dry for the residents (before: still wet)"), Drained.wet);

	// The water comes back: wet again.
	Map->SetWaterOffset(Material, 0.0f, false);
	Map->FlushWaterRebuild();
	TestTrue(TEXT("refilled, it is wet again"), Life->HabitatForTest(Point).wet);
	return !HasAnyErrors();
}
#endif
