#if WITH_DEV_AUTOMATION_TESTS
// AUD-a4293f2: every one-shot copied its cached decoded sample into a new array (EIAudioRetain::NewPcmWave), so a
// crowded fight's steps and hits copied the same samples again for each playback. A cached sample is immutable and
// lives in the process's sfx store, so its waves now read the cache's own buffer; a sample that is not in the cache
// (a decoded speech line) is still copied, and a wave keeps its samples alive after the cache lets them go.
#include "EIAudioRetain.h"
#include "EIAudioSubsystem.h"
#include "EIFormats_audio.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EIPcmWave.h"
#include "EIMusicSubsystem.h"
#include "Async/TaskGraphInterfaces.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISharedOneShotPcmTest, "CursedLands.Campaign.Audio.OneShotsShareCachedPcm",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISharedOneShotPcmTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("the original data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
	if (!TestNotNull(TEXT("the audio"), Audio)) return false;

	const TSharedPtr<ei::audio::Pcm> Hit = Audio->SfxShared(TEXT("magic\\Firework\\end.wav"));
	if (!TestTrue(TEXT("a cached sample"), Hit.IsValid() && Hit->valid())) return false;
	const int64 Copied = EIAudioRetain::PcmBytesCopied();
	TArray<UEIPcmWave*> Waves;
	for (int32 I = 0; I < 20; ++I)
		Waves.Add(Cast<UEIPcmWave>(Audio->MakeWave(*Hit, false)));
	for (const UEIPcmWave* Wave : Waves)
		if (!TestTrue(TEXT("each one-shot plays the cache's own samples"), Wave && Wave->PcmData() == Hit->samples.data())) break;
	// Before: 20 copies of the sample.
	TestEqual(TEXT("no sample bytes copied for cached one-shots"), EIAudioRetain::PcmBytesCopied() - Copied, int64(0));
	// The same through the raw-pointer lookup most callers use.
	const ei::audio::Pcm* Raw = Audio->Sfx(TEXT("magic\\Firework\\end.wav"));
	const UEIPcmWave* ViaRaw = Cast<UEIPcmWave>(Audio->MakeWave(*Raw, false));
	TestTrue(TEXT("Sfx() gives the same shared sample"), Raw == Hit.Get() && ViaRaw && ViaRaw->PcmData() == Hit->samples.data());

	// A sample outside the cache (a decoded line) is copied: the wave must not read a buffer it does not own.
	const ei::audio::Pcm Line = *Hit;
	const UEIPcmWave* Copy = Cast<UEIPcmWave>(Audio->MakeWave(Line, true));
	TestTrue(TEXT("an uncached sample gets its own copy"), Copy && Copy->PcmData() && Copy->PcmData() != Line.samples.data());
	TestEqual(TEXT("its bytes are counted"), EIAudioRetain::PcmBytesCopied() - Copied, int64(Line.samples.size() * sizeof(int16)));

	return !HasAnyErrors();
}

extern int32 GEISpeechWorkerDecodes, GEISpeechGameThreadDecodes, GEISpeechStarted, GEISpeechDropped;  // EIAudioSubsystem.cpp

// AUD-cabb7c9: opening a voiced phrase decoded the whole line on the game thread (5.8 ms for a median 9 s line, 29 ms
// for the longest, 40 s). Its length now comes from the frame headers and its samples decode on a worker; the
// dialog's timer keeps the decoded length to the sample, and a line stopped before its samples are ready never starts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISpeechOffGameThreadTest, "CursedLands.Campaign.Audio.SpeechDecodesOffTheGameThread",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISpeechOffGameThreadTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestNotNull(TEXT("the original data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
	if (!TestNotNull(TEXT("the audio"), Audio)) return false;
	// CL-559: the line as Speech finds it (ei::talk::speechKey): briefing/m24/1.mp3, or s/ and t/ voices of it in
	// editions such as the Russian GOG one, of which Speech picks one at random.
	const auto Archive = ei::ResArchive::open(Data->Game().findFile("res/speech.res"));
	const auto Has = [&Archive](const std::string& Key) { return Archive->has(Key); };
	if (!TestTrue(TEXT("speech.res"), Archive && !ei::talk::speechKey(Has, "m24", 1, 0).empty())) return false;
	// The decoded length (Pcm::seconds) of the line Speech chose, the length the dialog waited for before.
	const auto DecodedLine = [&Archive](const FString& Key, ei::audio::Pcm& Decoded)
	{
		const ei::Bytes Bytes = Archive->read(TCHAR_TO_UTF8(*Key));
		TArray<int16> Samples;
		int32 Channels = 0, Rate = 0;
		if (!UEIMusicSubsystem::DecodeMp3(TArray<uint8>(Bytes.data(), int32(Bytes.size())), Samples, Channels, Rate)) return false;
		Decoded.channels = Channels;
		Decoded.rate = Rate;
		Decoded.samples.assign(Samples.GetData(), Samples.GetData() + Samples.Num());
		return true;
	};
	const auto Settle = [](const int32& Counter, int32 From)
	{
		for (int32 Wait = 0; Wait < 500 && Counter == From; ++Wait)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FPlatformProcess::Sleep(0.01f);
		}
	};
	const int32 Worker = GEISpeechWorkerDecodes, GameThread = GEISpeechGameThreadDecodes, Started = GEISpeechStarted, Dropped = GEISpeechDropped;
	const float Seconds = UEIAudioSubsystem::Speech(World, TEXT("m24"), 1);
	ei::audio::Pcm Decoded;
	if (!TestTrue(TEXT("the line decodes"), !Audio->LastSpeech.IsEmpty() && DecodedLine(Audio->LastSpeech, Decoded))) return false;
	TestEqual(TEXT("the dialog waits the decoded length to the sample"), Seconds, Decoded.seconds());
	TestEqual(TEXT("the line decodes on a worker"), GEISpeechWorkerDecodes - Worker, 1);
	TestEqual(TEXT("not on the game thread (before: the whole line there)"), GEISpeechGameThreadDecodes - GameThread, 0);
	Settle(GEISpeechStarted, Started);
	TestEqual(TEXT("its samples start once decoded"), GEISpeechStarted - Started, 1);
	TestEqual(TEXT("its decode time is still recorded"), Audio->SpeechDecodeMs > 0.0f, true);

	// A phrase skipped before its samples are ready: the line never starts.
	const int32 StartedBefore = GEISpeechStarted;
	UEIAudioSubsystem::Speech(World, TEXT("m24"), 1);
	UEIAudioSubsystem::StopSpeech(World);
	Settle(GEISpeechDropped, Dropped);
	TestEqual(TEXT("a stopped line's samples are dropped"), GEISpeechDropped - Dropped, 1);
	TestEqual(TEXT("and it does not start"), GEISpeechStarted, StartedBefore);
	return !HasAnyErrors();
}
#endif
