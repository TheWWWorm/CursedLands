#if WITH_DEV_AUTOMATION_TESTS
// AUD-a3f8a9e: gfx.gd republishes ei_rain_puddles whenever the surface options apply. The terrain's PuddleOn was set only
// when the map was built, so a new value showed in the next zone.
#include "EIGameData.h"
#include "EIGraphicsSettings.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPuddlesOptionTest, "CursedLands.Campaign.Weather.PuddlesFollowTheOptionAtOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPuddlesOptionTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("original data"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const int32 OldSurfaces = EIOptions::Get("gfx_weather_surfaces"), OldPuddles = EIOptions::Get("gfx_rain_puddles");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_rain_puddles", OldPuddles); EIOptions::Set("gfx_weather_surfaces", OldSurfaces); };
	EIOptions::Set("gfx_weather_surfaces", 1);  // the puddles row needs it (effectiveOn)
	EIOptions::Set("gfx_rain_puddles", 1);
	if (!TestTrue(TEXT("puddles are on"), EIGraphicsSettings::On("gfx_rain_puddles"))) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	Map->bCollision = true;
	FString Failure;
	if (!TestTrue(FString::Printf(TEXT("zone1 loads (%s)"), *Failure), Map->LoadMap(Data->CampaignRoot(), TEXT("zone1"), TEXT("zone1"), false, false, Failure))) return false;
	UMaterialInstanceDynamic* Land = Map->GetTerrainMaterial();
	if (!TestNotNull(TEXT("the terrain material"), Land)) return false;
	const auto Puddles = [Land]() { float V = -1.0f; return Land->GetScalarParameterValue(FName(TEXT("PuddleOn")), V) ? V : -1.0f; };
	TestEqual(TEXT("built with puddles on"), Puddles(), 1.0f);

	EIOptions::Set("gfx_rain_puddles", 0);
	Map->RefreshLighting();  // what applying a graphics value does for the map in play
	TestEqual(TEXT("switched off in the zone (before: still 1)"), Puddles(), 0.0f);
	EIOptions::Set("gfx_rain_puddles", 1);
	Map->RefreshLighting();
	TestEqual(TEXT("and on again"), Puddles(), 1.0f);
	return !HasAnyErrors();
}
#endif
