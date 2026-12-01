#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-4eb1162: the rain and snow actor ran at most eight 55 ms weather ticks a frame and dropped the rest,
// while the units' logic runs ten after a hitch; at fast speed a hitch left the weather schedule (changes, strikes)
// behind the world. It now runs the same ei::play::CatchUpTicks.
#include "EIRainSnow.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWeatherCatchUpTest, "CursedLands.Campaign.Weather.WeatherCatchUp",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
        EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIWeatherCatchUpTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AEIRainSnow* Weather = World->SpawnActor<AEIRainSnow>();
    if (!TestNotNull(TEXT("weather"), Weather)) return false;
    const int32 Before = Weather->Ticks;
    Weather->Tick(0.551f);  // ten 55 ms steps in one frame
    TestEqual(TEXT("a 551 ms frame runs ten weather ticks (before: 8)"), Weather->Ticks - Before, ei::play::CatchUpTicks);
    TestEqual(TEXT("the units' logic runs the same number"), ei::play::CatchUpTicks, 10);
    return !HasAnyErrors();
}
#endif
