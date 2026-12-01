// A decoded sample played through a sound generator. A USoundWaveProcedural fed by QueueAudio never finishes: the mixer
// renders silence once the queue is empty and keeps the voice, so every one-shot stayed active. On the Retroid's 32
// voices they filled the mixer within seconds, the menu theme found no voice and later effects went unheard. The
// generator plays the samples once (or loops them) and then reports finished, as a Miles sample ends.
#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundWaveProcedural.h"

#include "EIPcmWave.generated.h"

UCLASS()
class CURSEDLANDSUE_API UEIPcmWave : public USoundWaveProcedural
{
	GENERATED_BODY()

public:
	// Interleaved 16-bit samples at the wave's sample rate and channel count. A loop starts over at its end.
	void SetPcm(TSharedRef<const TArray<int16>, ESPMode::ThreadSafe> InSamples, bool bLoop);

	virtual ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& InParams) override;

private:
	TSharedPtr<const TArray<int16>, ESPMode::ThreadSafe> Samples;
	bool bLoopPcm = false;
};

