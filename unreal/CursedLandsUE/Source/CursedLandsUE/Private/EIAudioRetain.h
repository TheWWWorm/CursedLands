// The audio mixer renders a procedural wave on its own thread after the game
// has forgotten it. Opening a level collects the retiring world's objects
// while their sources are still stopping, and a source whose wave is gone
// fails the mixer's check in FMixerSourceBuffer::GetNextBuffer. So every
// procedural wave lives in the transient package (no reference back to a world)
// and is kept here until the mixer cannot be using it any more.
#pragma once

#include "CoreMinimal.h"

class UObject;
class USoundWaveProcedural;
class UEIPcmWave;
namespace ei::audio { struct Pcm; }

namespace EIAudioRetain
{
	// A new wave outside any world. Call one of the Hold functions before playing it.
	USoundWaveProcedural* NewWave();
	// The same for a decoded sample that ends by itself (EIPcmWave.h): Samples interleaved, played once or looped.
	UEIPcmWave* NewPcmWave(const int16* Samples, int32 Num, bool bLoop);
	// A cached decoded sample, played from its own buffer (AUD-a4293f2: no copy per playback).
	UEIPcmWave* NewPcmWave(TSharedRef<const ei::audio::Pcm, ESPMode::ThreadSafe> Pcm, bool bLoop);
	// Sample bytes copied into new waves since start (the copying factory), for tests.
	int64 PcmBytesCopied();
	// A finite sound: kept for its longest possible playing time.
	void HoldFor(USoundWaveProcedural* Wave, float PlaySeconds);
	// A loop or a stream: kept while Owner lives, then for the mixer's stop.
	void HoldWhile(USoundWaveProcedural* Wave, const UObject* Owner);
	// Music, a film's sound: above every effect (USoundBase::Priority 1), so a mixer full of effects never takes their voice.
	constexpr float StreamPriority = 100.0f;
	// Waves currently retained (smoke logs and tests).
	int32 Num();
	// Waves kept while Owner lives, and when a wave is let go (FPlatformTime seconds; infinite while its owner lives,
	// negative when it is not held): AUD-3f52084 test, read only.
	int32 OwnedBy(const UObject* Owner);
	double ReleaseAt(const USoundWaveProcedural* Wave);
}
