#include "EIAudioRetain.h"

#include "EIPcmWave.h"
#include "EIFormats_audio.h"

#include "Containers/Ticker.h"
#include "HAL/PlatformTime.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/GCObject.h"
#include "UObject/Package.h"

namespace
{
	// Time after the last possible use: the mixer's stop fade and its command
	// queue, also through the long frame of a level load.
	constexpr double GraceSeconds = 8.0;

	class FEIWaveRetainer final : public FGCObject
	{
	public:
		struct FEntry
		{
			TObjectPtr<USoundWaveProcedural> Wave;
			double ReleaseAt = 0.0;
			TWeakObjectPtr<const UObject> Owner;
			bool bOwned = false;
		};

		FEIWaveRetainer()
		{
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
				{
					Sweep();
					return true;
				}), 1.0f);
		}

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override
		{
			for (FEntry& Entry : Entries)
			{
				Collector.AddReferencedObject(Entry.Wave);
			}
		}

		virtual FString GetReferencerName() const override
		{
			return TEXT("FEIWaveRetainer");
		}

		void Sweep()
		{
			const double Now = FPlatformTime::Seconds();
			for (int32 I = Entries.Num() - 1; I >= 0; --I)
			{
				FEntry& Entry = Entries[I];
				if (Entry.bOwned && !Entry.Owner.IsValid())
				{
					// The owner's world has retired: count the grace from here.
					Entry.bOwned = false;
					Entry.ReleaseAt = Now + GraceSeconds;
				}
				if (!Entry.bOwned && Now >= Entry.ReleaseAt)
				{
					Entries.RemoveAtSwap(I);
				}
			}
		}

		TArray<FEntry> Entries;
	};

	FEIWaveRetainer& Retainer()
	{
		// Never destroyed: a static FGCObject would outlive the garbage collector.
		static FEIWaveRetainer* Instance = new FEIWaveRetainer();
		return *Instance;
	}

	void Hold(USoundWaveProcedural* Wave, double ReleaseAt, const UObject* Owner)
	{
		if (!Wave)
		{
			return;
		}
		FEIWaveRetainer& Keep = Retainer();
		FEIWaveRetainer::FEntry* Entry = Keep.Entries.FindByPredicate([Wave](const FEIWaveRetainer::FEntry& E) { return E.Wave == Wave; });
		if (!Entry)
		{
			Entry = &Keep.Entries.AddDefaulted_GetRef();
			Entry->Wave = Wave;
		}
		Entry->ReleaseAt = ReleaseAt;
		Entry->Owner = Owner;
		Entry->bOwned = Owner != nullptr;
	}
}

namespace
{
	int64 CopiedBytes = 0;
}

USoundWaveProcedural* EIAudioRetain::NewWave()
{
	return NewObject<USoundWaveProcedural>(GetTransientPackage(), NAME_None, RF_Transient);
}

UEIPcmWave* EIAudioRetain::NewPcmWave(const int16* Samples, int32 Num, bool bLoop)
{
	UEIPcmWave* Wave = NewObject<UEIPcmWave>(GetTransientPackage(), NAME_None, RF_Transient);
	Wave->SetPcm(MakeShared<const TArray<int16>, ESPMode::ThreadSafe>(Samples, Num), bLoop);
	CopiedBytes += int64(FMath::Max(Num, 0)) * int64(sizeof(int16));
	return Wave;
}

UEIPcmWave* EIAudioRetain::NewPcmWave(TSharedRef<const ei::audio::Pcm, ESPMode::ThreadSafe> Pcm, bool bLoop)
{
	UEIPcmWave* Wave = NewObject<UEIPcmWave>(GetTransientPackage(), NAME_None, RF_Transient);
	Wave->SetPcm(MoveTemp(Pcm), bLoop);
	return Wave;
}

int64 EIAudioRetain::PcmBytesCopied()
{
	return CopiedBytes;
}

void EIAudioRetain::HoldFor(USoundWaveProcedural* Wave, float PlaySeconds)
{
	// Twice the length: the slowest pitch a sound can play at.
	Hold(Wave, FPlatformTime::Seconds() + 2.0 * FMath::Max(PlaySeconds, 0.0f) + GraceSeconds, nullptr);
}

void EIAudioRetain::HoldWhile(USoundWaveProcedural* Wave, const UObject* Owner)
{
	Hold(Wave, 0.0, Owner);
}

int32 EIAudioRetain::Num()
{
	return Retainer().Entries.Num();
}

int32 EIAudioRetain::OwnedBy(const UObject* Owner)
{
	int32 N = 0;
	for (const auto& Entry : Retainer().Entries)
	{
		N += Entry.bOwned && Entry.Owner.Get() == Owner ? 1 : 0;
	}
	return N;
}

double EIAudioRetain::ReleaseAt(const USoundWaveProcedural* Wave)
{
	for (const auto& Entry : Retainer().Entries)
	{
		if (Entry.Wave != Wave) continue;
		if (!Entry.bOwned) return Entry.ReleaseAt;
		// An owner gone since the last pass: the next pass counts the grace from then.
		return Entry.Owner.IsValid() ? TNumericLimits<double>::Max() : FPlatformTime::Seconds() + GraceSeconds;
	}
	return -1.0;
}
