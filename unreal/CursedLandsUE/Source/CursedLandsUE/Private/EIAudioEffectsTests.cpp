#if WITH_DEV_AUTOMATION_TESTS
// AUD-90ad978: reverse_stereo on a four-channel output exchanges the front pair and the surround pair.
#include "EIAudioEffects.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIReverseStereoQuadTest, "CursedLands.Audio.ReverseStereoQuadSwapsBothPairs",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIReverseStereoQuadTest::RunTest(const FString& Parameters)
{
    USubmixEffectEISwapPreset* Preset = NewObject<USubmixEffectEISwapPreset>(GetTransientPackage());
    if (!TestNotNull(TEXT("preset"), Preset)) return false;
    Preset->Settings.bSwap = true;
    Preset->Init();
    FSoundEffectSubmixInitData Start;
    Start.SampleRate = 48000.0f;
    const auto Effect = USoundEffectPreset::CreateInstance<FSoundEffectSubmixInitData, FSubmixEffectEISwap>(Start, *Preset);
    if (!TestTrue(TEXT("effect"), Effect.IsValid())) return false;
    const auto Process = [Effect](int32 Channels, TArray<float> In) -> TArray<float>
    {
        Audio::FAlignedFloatBuffer Input, Output;
        Input.Append(In.GetData(), In.Num());
        Output.SetNumZeroed(In.Num());
        FSoundEffectSubmixInputData InData;
        InData.AudioBuffer = &Input;
        InData.NumFrames = In.Num() / Channels;
        InData.NumChannels = Channels;
        InData.NumDeviceChannels = Channels;
        FSoundEffectSubmixOutputData OutData;
        OutData.AudioBuffer = &Output;
        OutData.NumChannels = Channels;
        Effect->OnProcessAudio(InData, OutData);
        return TArray<float>(Output.GetData(), Output.Num());
    };
    TestEqual(TEXT("stereo (control)"), Process(2, {1, 2}), TArray<float>({2, 1}));
    TestEqual(TEXT("quadraphonic: both pairs (before: 2,1,3,4)"), Process(4, {1, 2, 3, 4}), TArray<float>({2, 1, 4, 3}));
    TestEqual(TEXT("5.1 (control)"), Process(6, {1, 2, 3, 4, 5, 6}), TArray<float>({2, 1, 3, 4, 6, 5}));
    TestEqual(TEXT("7.1 (control)"), Process(8, {1, 2, 3, 4, 5, 6, 7, 8}), TArray<float>({2, 1, 3, 4, 6, 5, 8, 7}));
    return !HasAnyErrors();
}
#endif
