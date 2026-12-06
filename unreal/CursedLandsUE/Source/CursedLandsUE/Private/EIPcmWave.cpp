#include "EIPcmWave.h"

#include "EIFormats_audio.h"
#include "Sound/SoundGenerator.h"

namespace
{
	class FEIPcmGenerator final : public ISoundGenerator
	{
	public:
		FEIPcmGenerator(TSharedPtr<const TArray<int16>, ESPMode::ThreadSafe> InSamples,
			TSharedPtr<const ei::audio::Pcm, ESPMode::ThreadSafe> InShared, const int16* InData, int32 InNum, bool bInLoop)
			: Samples(MoveTemp(InSamples)), Shared(MoveTemp(InShared)), Data(InData), Num(InNum), bLoop(bInLoop)
		{
		}

		virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override
		{
			return ei::audio::renderPcm(Data, size_t(Num), bLoop, Cursor, OutAudio, NumSamples);
		}

		virtual bool IsFinished() const override
		{
			return ei::audio::pcmFinished(size_t(Num), bLoop, Cursor);
		}

	private:
		// Whichever holds the samples (a copy, or a cached Pcm) lives as long as the generator reads them.
		TSharedPtr<const TArray<int16>, ESPMode::ThreadSafe> Samples;
		TSharedPtr<const ei::audio::Pcm, ESPMode::ThreadSafe> Shared;
		const int16* Data = nullptr;
		int32 Num = 0;
		bool bLoop = false;
		int64_t Cursor = 0;
	};
}

void UEIPcmWave::SetPcm(TSharedRef<const TArray<int16>, ESPMode::ThreadSafe> InSamples, bool bLoop)
{
	Samples = InSamples;
	Shared.Reset();
	Data = InSamples->GetData();
	Num = InSamples->Num();
	bLoopPcm = bLoop;
}

void UEIPcmWave::SetPcm(TSharedRef<const ei::audio::Pcm, ESPMode::ThreadSafe> InPcm, bool bLoop)
{
	Samples.Reset();
	Shared = InPcm;
	Data = InPcm->samples.data();
	Num = int32(InPcm->samples.size());
	bLoopPcm = bLoop;
}

ISoundGeneratorPtr UEIPcmWave::CreateSoundGenerator(const FSoundGeneratorInitParams& InParams)
{
	if (!Samples.IsValid() && !Shared.IsValid())
	{
		return nullptr;  // the queued-audio path, as a plain procedural wave
	}
	return MakeShared<FEIPcmGenerator, ESPMode::ThreadSafe>(Samples, Shared, Data, Num, bLoopPcm);
}
