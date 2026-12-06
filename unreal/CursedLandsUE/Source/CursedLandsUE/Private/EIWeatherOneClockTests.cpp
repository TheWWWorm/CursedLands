#if WITH_DEV_AUTOMATION_TESTS
// AUD-6871134: after a hitch longer than the frame's catch-up steps, the rain and snow actor published its clock (wind,
// wet surfaces) before dropping the extra debt and drew the streaks after: in a fade the published phase ran up to
// two ticks ahead of the drawn one and went back on the next frame. The debt is now dropped first, so the published
// time is the time drawn and it never goes back.
#include "EIRainSnow.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWeatherOneClockTest, "CursedLands.Campaign.Weather.OneClockAfterHitch",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWeatherOneClockTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIRainSnow* Weather = World->SpawnActor<AEIRainSnow>();
	if (!TestNotNull(TEXT("weather"), Weather)) return false;
	Weather->Setup(1, true);
	Weather->SetMenu();  // held: only the scripted fade below changes it
	Weather->Precipitate(1, 20.0f);  // a 20-tick fade-in

	// A 700 ms hitch: ten steps run, about 2.7 ticks are left over and dropped.
	Weather->Tick(0.7f);
	const float Published = Weather->ViewNow, Drawn = float(Weather->Ticks) + Weather->Accumulator / AEIRainSnow::TickSeconds;
	const float RainAfter = Weather->Rain;
	AddInfo(FString::Printf(TEXT("after the hitch: published %.3f, drawn %.3f, rain %.3f"), Published, Drawn, RainAfter));
	TestTrue(TEXT("the published time is the drawn time (before: two ticks ahead)"), FMath::IsNearlyEqual(Published, Drawn, 1e-3f));
	TestTrue(TEXT("less than a tick past the steps"), Published - float(Weather->Ticks) < 1.0f);

	// The next short frame: the clock goes on from there.
	Weather->Tick(0.01f);
	AddInfo(FString::Printf(TEXT("next frame: published %.3f, rain %.3f"), Weather->ViewNow, Weather->Rain));
	TestTrue(TEXT("the published time never goes back (before: it did)"), Weather->ViewNow >= Published);
	TestTrue(TEXT("nor the fading-in rain"), Weather->Rain >= RainAfter);
	return !HasAnyErrors();
}
#endif
