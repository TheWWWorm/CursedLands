#include "EIAudioEffects.h"

#include "EIFormats_soundfx.h"

#include <atomic>

namespace
{
std::atomic<int64> GSwappedFrames{0}, GProcessedFrames{0};
}

void FSubmixEffectEISwap::Init(const FSoundEffectSubmixInitData& InData)
{
	// USoundEffectPreset::CreateInstance sets the preset before Setup: its
	// setting now (a change before this instance existed never reaches it).
	OnPresetChanged();
}

void FSubmixEffectEISwap::OnPresetChanged()
{
	GET_EFFECT_SETTINGS(SubmixEffectEISwap);
	bSwap = Settings.bSwap;
}

void FSubmixEffectEISwap::OnProcessAudio(const FSoundEffectSubmixInputData& InData, FSoundEffectSubmixOutputData& OutData)
{
	if (!InData.AudioBuffer || !OutData.AudioBuffer)
	{
		return;
	}
	const int32 N = FMath::Min(InData.AudioBuffer->Num(), OutData.AudioBuffer->Num());
	GProcessedFrames += InData.NumChannels > 0 ? N / InData.NumChannels : 0;
	FMemory::Memcpy(OutData.AudioBuffer->GetData(), InData.AudioBuffer->GetData(), N * sizeof(float));
	if (bSwap && InData.NumChannels == OutData.NumChannels && InData.NumChannels > 0)
	{
		const int32 Frames = N / InData.NumChannels;
		ei::soundfx::swapChannels(OutData.AudioBuffer->GetData(), size_t(Frames), InData.NumChannels);
		GSwappedFrames += Frames;
	}
}

int64 FSubmixEffectEISwap::SwappedFrames()
{
	return GSwappedFrames.load();
}

int64 FSubmixEffectEISwap::ProcessedFrames()
{
	return GProcessedFrames.load();
}
