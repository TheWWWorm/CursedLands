#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundEffectSubmix.h"
#include "EIAudioEffects.generated.h"

// Option reverse_stereo on the sound effects' submix (game_data.gd
// _apply_audio's SFX bus swap): each frame's left and right exchanged
// (ei::soundfx::swapChannels), music and speech untouched.
USTRUCT()
struct CURSEDLANDSUE_API FSubmixEffectEISwapSettings
{
	GENERATED_BODY()

	UPROPERTY()
	bool bSwap = false;
};

class CURSEDLANDSUE_API FSubmixEffectEISwap : public FSoundEffectSubmix
{
public:
	virtual void Init(const FSoundEffectSubmixInitData& InData) override;
	virtual void OnPresetChanged() override;
	virtual void OnProcessAudio(const FSoundEffectSubmixInputData& InData, FSoundEffectSubmixOutputData& OutData) override;
	// Frames the effect has swapped, all instances (smoke).
	static int64 SwappedFrames();
	// Frames it has passed, swapped or not (smoke).
	static int64 ProcessedFrames();

private:
	bool bSwap = false;
};

UCLASS()
class CURSEDLANDSUE_API USubmixEffectEISwapPreset : public USoundEffectSubmixPreset
{
	GENERATED_BODY()

public:
	EFFECT_PRESET_METHODS(SubmixEffectEISwap)

	// The mixer's effect instances made from this preset (they exist once
	// the submix it is in is initialised on the audio render thread).
	int32 NumInstances()
	{
		FScopeLock Lock(&InstancesMutationCriticalSection);
		return Instances.Num();
	}

	void SetSwap(bool bOn)
	{
		// Settings too: the preset's Init (its first effect) copies them over the update.
		Settings.bSwap = bOn;
		UpdateSettings(Settings);
	}

	UPROPERTY()
	FSubmixEffectEISwapSettings Settings;
};
