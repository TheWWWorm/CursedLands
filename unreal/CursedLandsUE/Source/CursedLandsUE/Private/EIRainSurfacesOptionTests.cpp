#if WITH_DEV_AUTOMATION_TESTS
// AUD-9b9baca: with "Rain on surfaces" off the weather actor kept building its wetness out of sight and still sent the
// full rain to the water material's ripples; switching the option on in a storm showed ground already soaked. Godot's
// surface_weather.gd clears both surface channels and its wetness when the option is off. The rain itself still falls.
#include "EIOptions.h"
#include "EIRainSnow.h"
#include "Engine/World.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRainSurfacesOptionTest, "CursedLands.Campaign.Weather.RainSurfacesOptionOff",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRainSurfacesOptionTest::RunTest(const FString& Parameters)
{
	UMaterialParameterCollection* Collection = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/EI/MPC_EIWeather.MPC_EIWeather"));
	if (!TestNotNull(TEXT("the weather parameters"), Collection)) return false;
	const int32 Old = EIOptions::Get("gfx_weather_surfaces");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_weather_surfaces", Old); };

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIRainSnow* Weather = World->SpawnActor<AEIRainSnow>();
	if (!TestNotNull(TEXT("weather"), Weather)) return false;
	Weather->Setup(1, true);
	Weather->Force(1);  // steady rain

	const auto Run = [&](float Seconds) { for (float T = 0.0f; T < Seconds; T += 0.1f) Weather->Tick(0.1f); };
	const auto Published = [&](const TCHAR* Name) { return UKismetMaterialLibrary::GetScalarParameterValue(World, Collection, Name); };

	// On: it rains on the ground and the water.
	EIOptions::Set("gfx_weather_surfaces", 1);
	Run(6.0f);
	AddInfo(FString::Printf(TEXT("on: rain %.3f wetness %.3f, published rain %.3f wetness %.3f"), Weather->Rain, Weather->Wetness, Published(TEXT("Rain")), Published(TEXT("Wetness"))));
	if (!TestTrue(TEXT("it rains"), Weather->Rain > 0.5f)) return false;
	TestTrue(TEXT("on: the ground gets wet"), Published(TEXT("Wetness")) > 0.05f);
	TestTrue(TEXT("on: the water has its ripples"), Published(TEXT("Rain")) > 0.5f);

	// Off for a long rain: no surface weather, and nothing kept out of sight.
	EIOptions::Set("gfx_weather_surfaces", 0);
	Run(30.0f);
	AddInfo(FString::Printf(TEXT("off: rain %.3f wetness %.3f, published rain %.3f wetness %.3f"), Weather->Rain, Weather->Wetness, Published(TEXT("Rain")), Published(TEXT("Wetness"))));
	TestTrue(TEXT("off: the rain still falls"), Weather->Rain > 0.5f);
	TestEqual(TEXT("off: no wet ground"), Published(TEXT("Wetness")), 0.0f);
	TestEqual(TEXT("off: no ripples on the water (before: the full rain)"), Published(TEXT("Rain")), 0.0f);
	TestEqual(TEXT("off: no wetness built up out of sight (before: soaked)"), Weather->Wetness, 0.0f);

	// On again in the storm: the ground starts dry and wets over time.
	EIOptions::Set("gfx_weather_surfaces", 1);
	Run(0.1f);
	AddInfo(FString::Printf(TEXT("on again: wetness %.3f"), Published(TEXT("Wetness"))));
	TestTrue(TEXT("on again: the ground starts dry (before: soaked at once)"), Published(TEXT("Wetness")) < 0.05f);
	return !HasAnyErrors();
}
#endif
