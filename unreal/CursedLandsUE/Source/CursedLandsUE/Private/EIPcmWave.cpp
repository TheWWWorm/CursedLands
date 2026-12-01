#include "EIPcmWave.h"

#include "EIFormats_audio.h"
#include "Sound/SoundGenerator.h"

namespace
{
	class FEIPcmGenerator final : public ISoundGenerator
	{
	public:
		FEIPcmGenerator(TSharedRef<const TArray<int16>, ESPMode::ThreadSafe> InSamples, bool bInLoop)
			: Samples(MoveTemp(InSamples)), bLoop(bInLoop)
		{
		}

		virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override
		{
			return ei::audio::renderPcm(Samples->GetData(), size_t(Samples->Num()), bLoop, Cursor, OutAudio, NumSamples);
		}

		virtual bool IsFinished() const override
		{
			return ei::audio::pcmFinished(size_t(Samples->Num()), bLoop, Cursor);
		}

	private:
		TSharedRef<const TArray<int16>, ESPMode::ThreadSafe> Samples;
		bool bLoop = false;
		int64_t Cursor = 0;
	};
}

void UEIPcmWave::SetPcm(TSharedRef<const TArray<int16>, ESPMode::ThreadSafe> InSamples, bool bLoop)
{
	Samples = InSamples;
	bLoopPcm = bLoop;
}

ISoundGeneratorPtr UEIPcmWave::CreateSoundGenerator(const FSoundGeneratorInitParams& InParams)
{
	if (!Samples.IsValid())
	{
		return nullptr;  // the queued-audio path, as a plain procedural wave
	}
	return MakeShared<FEIPcmGenerator, ESPMode::ThreadSafe>(Samples.ToSharedRef(), bLoopPcm);
}
