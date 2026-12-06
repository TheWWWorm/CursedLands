#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR
#include "EIDaylightSubsystem.h"
#include "EIOptions.h"
#include "EISandStorm.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-547: sand storms over Suslanger's outdoor zones. The host's change and a guest's copy of it go through one
// ShowStorm and fade the same way; the host ends a storm where no desert is; gfx_weather_sand hides it on a seat
// while the storm runs on; its strength lays the sand haze on the hour's fog.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISandStormTest, "CursedLands.Weather.SandStorm",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEISandStormTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::PIE, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated sand storm world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);
	const int32 OldOption = EIOptions::Get("gfx_weather_sand");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("gfx_weather_sand", OldOption);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	EIOptions::Set("gfx_weather_sand", 1);
	auto* Host = World->SpawnActor<AEISandStorm>();
	auto* Guest = World->SpawnActor<AEISandStorm>();
	if (!TestTrue(TEXT("a host's and a guest's storm"), Host && Guest)) return false;
	Host->Setup(true, true);
	Guest->Setup(true, false);
	// The host's 64-tick chance is random (its odds are the native "sandstorm host tick" case); here the host's
	// changes are made by hand, as hostTick's would be.
	Host->bHeld = true;
	const float Tick = AEISandStorm::TickSeconds;
	auto Step = [&](int32 Ticks)
	{
		for (int32 I = 0; I < Ticks; ++I)
		{
			Host->Tick(Tick);
			Guest->Tick(Tick);
		}
	};
	Step(2);
	TestEqual(TEXT("a calm desert shows no sand"), Host->Strength(), 0.0f);

	// The host's change (as hostTick's) and the guest's copy of it, sent with its fade.
	Host->ShowStorm(1, ei::weather::sand::FadeTicks);
	Guest->ShowStorm(Host->State(), Host->ChangeFade);
	TestEqual(TEXT("the guest shows the host's storm"), Guest->State(), 1);
	TestEqual(TEXT("the change's fade travels"), Guest->ChangeFade, ei::weather::sand::FadeTicks);
	Step(40);
	TestTrue(TEXT("half way through the fade the storm is half up"), FMath::IsNearlyEqual(Host->Strength(), 0.5f, 0.05f));
	TestTrue(TEXT("both seats fade one storm alike"), FMath::IsNearlyEqual(Guest->Strength(), Host->Strength(), 0.02f));
	Step(45);
	TestEqual(TEXT("the storm is up"), Host->Strength(), 1.0f);
	TestEqual(TEXT("on the guest too"), Guest->Strength(), 1.0f);
	TestEqual(TEXT("a full storm shows every streak"), ei::weather::sand::streaks(Host->ShownStrength()), ei::weather::sand::MaxStreaks);
	const int32 Changes = Guest->Changes;
	Guest->ShowStorm(Host->State(), Host->ChangeFade);
	TestEqual(TEXT("a view repeating the storm starts no new change"), Guest->Changes, Changes);

	// gfx_weather_sand off: this seat shows nothing; the storm itself goes on.
	EIOptions::Set("gfx_weather_sand", 0);
	Step(1);
	TestEqual(TEXT("off shows no sand"), Host->ShownStrength(), 0.0f);
	TestEqual(TEXT("the storm still blows"), Host->Strength(), 1.0f);
	EIOptions::Set("gfx_weather_sand", 1);
	Step(1);
	TestEqual(TEXT("on again shows it"), Host->ShownStrength(), 1.0f);

	// The haze on the fog: at full strength the hour's fog starts near and thickens, colour towards the sand.
	if (UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World))
	{
		Day->FogStartM = 140.0f;
		Day->FogDensity = 0.02f;
		Day->FogColor = {0.5f, 0.6f, 0.7f};
		Day->ApplySandHaze(Host->ShownStrength());
		TestEqual(TEXT("the haze pulls the fog in"), Day->SandFogStartM, ei::weather::sand::NearStartM);
		TestTrue(TEXT("and thickens it"), FMath::IsNearlyEqual(Day->SandFogDensity, 0.02f * ei::weather::sand::HazeDensity));
		TestTrue(TEXT("and tints it towards the sand"), Day->SandFogColor[0] > 0.5f && Day->SandFogColor[2] < 0.7f);
		TestEqual(TEXT("the hour's own fog stays"), Day->FogStartM, 140.0f);
		Day->ApplySandHaze(0.0f);
		TestEqual(TEXT("a calm desert leaves the fog as it is"), Day->SandFogStartM, 140.0f);
	}
	else AddError(TEXT("the world has a daylight subsystem"));

	// Leaving the desert (a zone where none blows) ends the host's storm at once, and the guest follows.
	auto* Away = World->SpawnActor<AEISandStorm>();
	Away->Setup(false, true);
	Away->ShowStorm(1, 0.0f);
	Away->Tick(Tick);
	TestEqual(TEXT("no storm outside the desert"), Away->State(), 0);
	TestEqual(TEXT("and no fade to end it"), Away->ChangeFade, 0.0f);
	TestEqual(TEXT("no sand shown"), Away->Strength(), 0.0f);
	return true;
}
#endif
#endif
