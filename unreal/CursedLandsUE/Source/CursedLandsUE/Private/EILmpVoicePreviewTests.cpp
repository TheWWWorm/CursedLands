#if WITH_DEV_AUTOMATION_TESTS
// AUD-68f66d0: choosing a creation voice says one of its lines (SEINetworkPanel::ChooseVoice -> VoicePreview). The preview
// picks a random Selected line, else a Move line, and says nothing when that line's sound cannot be read. The packaged
// check on pkg-amd-de91be9b8 saw the arrow key's preview of the next voice stay silent once. This asks every voice of
// both creation lists for many previews, so any line of theirs that cannot be read shows up.
#include "EIAudioSubsystem.h"
#include "EIGameData.h"
#include "EILmp.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpEveryVoicePreviewSpeaksTest, "CursedLands.Coop.Lmp.EveryVoicePreviewSpeaks",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpEveryVoicePreviewSpeaksTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance() && UEIGameDataSubsystem::Get(W) && UEIGameDataSubsystem::Get(W)->IsOpen())
			{
				World = W;
				break;
			}
	if (!TestNotNull(TEXT("a game world with open data"), World)) return false;
	const UEILmpSubsystem* Lmp = World->GetGameInstance()->GetSubsystem<UEILmpSubsystem>();
	if (!TestNotNull(TEXT("the LMP subsystem"), Lmp)) return false;
	int32 Voices = 0, Silent = 0;
	for (const bool bFemale : {false, true})
	{
		const TArray<FString> List = Lmp->Voices(bFemale);
		TestTrue(*FString::Printf(TEXT("%s voices to choose from"), bFemale ? TEXT("female") : TEXT("male")), List.Num() > 0);
		for (const FString& Voice : List)
		{
			++Voices;
			TSet<FString> Heard;
			int32 Quiet = 0;
			for (int32 I = 0; I < 60; ++I)
			{
				const FString Wav = UEIAudioSubsystem::VoicePreview(World, Voice);
				if (Wav.IsEmpty()) ++Quiet;
				else Heard.Add(Wav);
			}
			Silent += Quiet;
			AddInfo(FString::Printf(TEXT("%s: %d lines heard, %d of 60 previews silent"), *Voice, Heard.Num(), Quiet));
			TestTrue(*FString::Printf(TEXT("%s says a line every time it is chosen"), *Voice), Quiet == 0);
		}
	}
	AddInfo(FString::Printf(TEXT("%d voices, %d silent previews"), Voices, Silent));
	return true;
}
#endif
