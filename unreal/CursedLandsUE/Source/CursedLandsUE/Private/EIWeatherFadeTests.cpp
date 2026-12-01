#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR
#include "EIRainSnow.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-384: the guest showed the host's weather with a fade it guessed from the zone type (20 / 40 ticks), so forced
// weather snapped on the host and faded on the guest. The fade is the host's fact: its change's own fade goes with it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWeatherFadeFollowsTheHostTest, "CursedLands.Coop.Weather.FadeFollowsTheHost",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIWeatherFadeFollowsTheHostTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::PIE, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated weather world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    auto* Host = World->SpawnActor<AEIRainSnow>();
    auto* Guest = World->SpawnActor<AEIRainSnow>();
    if (!TestTrue(TEXT("a host's and a guest's precipitation"), Host && Guest)) return false;
    Host->Type = Guest->Type = 1;

    // Forced weather (a script or smoke): no fade on the host, so none on the guest.
    Host->Force(1);
    TestEqual(TEXT("a forced change has no fade"), Host->ChangeFade, 0.0f);
    Guest->ShowWeather(Host->State(), Host->ChangeFade);
    TestEqual(TEXT("the guest shows the host's precipitation"), Guest->State(), 1);
    TestEqual(TEXT("the guest snaps as the host does"), Guest->ShownFade(), Host->ShownFade());
    TestEqual(TEXT("no fade on either seat"), Guest->ShownFade(), 0.0f);

    // A change with a fade (host_tick's 40 for snow, here as the host's own call): the same fade on the guest, once.
    Host->Precipitate(0, 40.0f);
    Guest->ShowWeather(Host->State(), Host->ChangeFade);
    TestEqual(TEXT("the host's change fade travels"), Guest->ShownFade(), 40.0f);
    const int32 Changes = Guest->Changes;
    Guest->ShowWeather(Host->State(), Host->ChangeFade);
    TestEqual(TEXT("a view repeating the same weather starts no new change"), Guest->Changes, Changes);
    return true;
}
#endif
#endif
