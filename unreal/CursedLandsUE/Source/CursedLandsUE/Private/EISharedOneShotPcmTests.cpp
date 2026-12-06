#if WITH_DEV_AUTOMATION_TESTS
// AUD-a4293f2: every one-shot copied its cached decoded sample into a new array (EIAudioRetain::NewPcmWave), so a
// crowded fight's steps and hits copied the same samples again for each playback. A cached sample is immutable and
// lives in the process's sfx store, so its waves now read the cache's own buffer; a sample that is not in the cache
// (a decoded speech line) is still copied, and a wave keeps its samples alive after the cache lets them go.
#include "EIAudioRetain.h"
#include "EIAudioSubsystem.h"
#include "EIFormats_audio.h"
#include "EIGameData.h"
#include "EIPcmWave.h"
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
#endif
