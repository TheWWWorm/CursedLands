// A decoded sample played through a sound generator. A USoundWaveProcedural fed by QueueAudio never finishes: the mixer
// renders silence once the queue is empty and keeps the voice, so every one-shot stayed active. On the Retroid's 32
// voices they filled the mixer within seconds, the menu theme found no voice and later effects went unheard. The
// generator plays the samples once (or loops them) and then reports finished, as a Miles sample ends.
#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundWaveProcedural.h"

#include "EIPcmWave.generated.h"

namespace ei::audio { struct Pcm; }

UCLASS()
class CURSEDLANDSUE_API UEIPcmWave : public USoundWaveProcedural
{
	GENERATED_BODY()

public:
	// Interleaved 16-bit samples at the wave's sample rate and channel count. A loop starts over at its end.
	void SetPcm(TSharedRef<const TArray<int16>, ESPMode::ThreadSafe> InSamples, bool bLoop);
	// AUD-a4293f2: a cached decoded sample's own buffer, shared by every wave that plays it (no copy per playback).
	void SetPcm(TSharedRef<const ei::audio::Pcm, ESPMode::ThreadSafe> InPcm, bool bLoop);
	const int16* PcmData() const { return Data; }

	virtual ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& InParams) override;

private:
	TSharedPtr<const TArray<int16>, ESPMode::ThreadSafe> Samples;
	TSharedPtr<const ei::audio::Pcm, ESPMode::ThreadSafe> Shared;
	const int16* Data = nullptr;
	int32 Num = 0;
	bool bLoopPcm = false;
};

