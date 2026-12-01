// AUD-3f52084: a loop wave (and its PCM copy) is kept while its audio component lives, then for the mixer's stop.
// Before, PlayLoop's waves were held by the world's audio subsystem, so every ambient change, torch and spell
// circle added a wave that lived until the world ended.
#include "EIAudioRetain.h"
#include "EIPcmWave.h"
#include "Components/AudioComponent.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAudioRetainLoopTest, "CursedLands.Audio.LoopWaveFollowsItsComponent",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIAudioRetainLoopTest::RunTest(const FString& Parameters)
{
	const int16 Samples[8] = {0, 100, 200, 300, 200, 100, 0, -100};
	constexpr int32 Loops = 20;
	TArray<USoundWaveProcedural*> Waves;
	TArray<TWeakObjectPtr<UAudioComponent>> Components;
	for (int32 I = 0; I < Loops; ++I)
	{
		UEIPcmWave* Wave = EIAudioRetain::NewPcmWave(Samples, 8, true);
		UAudioComponent* C = NewObject<UAudioComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		C->SetSound(Wave);
		EIAudioRetain::HoldFor(Wave, 0.0f);  // MakeWave's own hold, then PlayLoop hands the wave to its component
		EIAudioRetain::HoldWhile(Wave, C);
		TestEqual(TEXT("the loop's wave is held by its component"), EIAudioRetain::OwnedBy(C), 1);
		TestTrue(TEXT("and kept while it lives"), EIAudioRetain::ReleaseAt(Wave) == TNumericLimits<double>::Max());
		Waves.Add(Wave);
		Components.Add(C);
	}
	// The loops end: PruneLoops destroys their components (here: collected). The waves stay alive in the retainer.
	for (const TWeakObjectPtr<UAudioComponent>& C : Components)
		if (C.IsValid()) C->MarkAsGarbage();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	int32 Alive = 0;
	for (const TWeakObjectPtr<UAudioComponent>& C : Components) Alive += C.IsValid() ? 1 : 0;
	if (!TestEqual(TEXT("the components are gone"), Alive, 0)) return false;
	const double Now = FPlatformTime::Seconds();
	for (USoundWaveProcedural* Wave : Waves)
	{
		const double At = EIAudioRetain::ReleaseAt(Wave);
		TestTrue(TEXT("each wave is let go once the mixer's stop has passed, not kept for the world"), At > Now && At < Now + 60.0);
	}
	return true;
}

#endif
