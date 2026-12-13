#if WITH_DEV_AUTOMATION_TESTS
// AUD-7f88426: 3D sounds fell off with the spherical distance, so a sound on a raised bridge or under a high camera was
// quieter than in the original and Godot (SoundMixer.volume_pan), which use the HORIZONTAL distance and multiply by a
// separate camera-height fade (none from a listener height of 70 m). The attenuations are now vertical capsules (the
// horizontal distance), and UEIAudioSubsystem::Spatial applies the fade to every 3D sound and loop.
#include "EIAudioSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Sound/SoundAttenuation.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISpatialFalloffTest, "CursedLands.Campaign.Audio.HorizontalFalloffAndCameraFade",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISpatialFalloffTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
    if (!TestNotNull(TEXT("the audio"), Audio)) return false;

    // A spell or script sound with min 10 m and max 50 m at the origin (volume_pan: 100 to 10 m, 0 at 50 m).
    const FSoundAttenuationSettings& A = Audio->AttenuationFor(10.0f, 50.0f)->Attenuation;
    const FTransform Origin(FVector::ZeroVector);
    const auto Gain = [&A, &Origin](double X, double Z) { return A.Evaluate(Origin, FVector(X * 100.0, 0.0, Z * 100.0)); };
    TestEqual(TEXT("30 m away on the level: half"), Gain(30.0, 0.0), 0.5f, 0.01f);
    // Before: 50 m apart through space, silent.
    TestEqual(TEXT("30 m away and 40 m above: still half"), Gain(30.0, 40.0), 0.5f, 0.01f);
    TestEqual(TEXT("5 m away and 30 m below: whole"), Gain(5.0, -30.0), 1.0f, 0.01f);
    TestEqual(TEXT("past max: silent"), Gain(55.0, 0.0), 0.0f, 0.01f);
    // AUD-2cef429: an authored inner radius larger than the outer one (a small fire, 40 m / 7 m): the outer radius rules.
    const FSoundAttenuationSettings& Odd = Audio->AttenuationFor(40.0f, 7.0f)->Attenuation;
    const auto OddGain = [&Odd, &Origin](double X) { return Odd.Evaluate(Origin, FVector(X * 100.0, 0.0, 0.0)); };
    TestEqual(TEXT("inner above outer: whole inside the outer radius"), OddGain(6.0), 1.0f, 0.01f);
    TestEqual(TEXT("inner above outer: silent just past the outer radius (before: whole to 40 m)"), OddGain(8.0), 0.0f, 0.01f);
    TestEqual(TEXT("inner above outer: silent at 39 m (before: whole)"), OddGain(39.0), 0.0f, 0.01f);
    const FSoundAttenuationSettings& Ten = Audio->AttenuationFor(10.0f, 7.0f)->Attenuation;
    TestEqual(TEXT("10 m / 7 m: silent at 8 m"), Ten.Evaluate(Origin, FVector(800.0, 0.0, 0.0)), 0.0f, 0.01f);
    // The unit sounds' own attenuation follows the same rule.
    const FSoundAttenuationSettings& U = Audio->UnitAttenuation()->Attenuation;
    TestEqual(TEXT("unit sound: height does not change it"), U.Evaluate(Origin, FVector(2000.0, 0.0, 3000.0)), U.Evaluate(Origin, FVector(2000.0, 0.0, 0.0)), 0.001f);

    // The camera-height fade (SoundMixer._cam_fade): whole to 30 m, half at 50 m, none from 70 m.
    const FVector Was = Audio->ListenerAt;
    ON_SCOPE_EXIT { Audio->ListenerAt = Was; Audio->UpdateSpatialFade(); };
    for (const TPair<float, float> Case : {TPair<float, float>(20.0f, 1.0f), TPair<float, float>(50.0f, 0.5f), TPair<float, float>(80.0f, 0.0f)})
    {
        Audio->ListenerAt = FVector(0.0, 0.0, Case.Key * 100.0);
        Audio->UpdateSpatialFade();
        TestEqual(*FString::Printf(TEXT("fade at a listener height of %.0f m"), Case.Key), Audio->CamFadeNow, Case.Value, 0.01f);
    }
    return !HasAnyErrors();
}
#endif
