#if WITH_DEV_AUTOMATION_TESTS
// AUD-4f740c3: a skipped film's decoded sound track stayed retained for twice its length plus the mixer grace (the base
// intro: 13.4 MiB for 167 s). The end of the film now lets it go after the grace alone.
#include "EIAudioRetain.h"
#include "EIMovieSubsystem.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundWaveProcedural.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMovieSkipAudioTest, "CursedLands.Development.Movies.SkipReleasesAudio",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIMovieSkipAudioTest::RunTest(const FString& Parameters)
{
	UEIMovieSubsystem* Movies = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UGameInstance* Game = Context.World() ? Context.World()->GetGameInstance() : nullptr)
				if ((Movies = Game->GetSubsystem<UEIMovieSubsystem>()) != nullptr) break;
	if (!TestNotNull(TEXT("the game's movie subsystem"), Movies)) return false;
	Movies->Play(TEXT("intro"));
	if (!TestTrue(TEXT("the data's intro plays"), Movies->IsPlaying())) return false;
	USoundWaveProcedural* Wave = Movies->SoundWave.Get();  // also held with the audio device off
	if (!TestNotNull(TEXT("with its sound track"), Wave))
	{
		Movies->Skip();
		return false;
	}
	const double Now = FPlatformTime::Seconds();
	TestTrue(TEXT("held for the film while it plays"), EIAudioRetain::ReleaseAt(Wave) > Now + 30.0);
	Movies->Skip();
	TestFalse(TEXT("skipped"), Movies->IsPlaying());
	const double After = EIAudioRetain::ReleaseAt(Wave) - FPlatformTime::Seconds();
	AddInfo(FString::Printf(TEXT("retained %.1f s after the skip"), After));
	TestTrue(TEXT("then only for the mixer's grace (before: twice the film's length)"), After > 0.0 && After <= 9.0);
	return !HasAnyErrors();
}
#endif
