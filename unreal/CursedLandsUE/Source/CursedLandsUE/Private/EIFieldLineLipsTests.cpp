#if WITH_DEV_AUTOMATION_TESTS
// CL-561: a line a character says in the world (an order's answer, a script's line) left its lips shut; only a
// conversation moved them (DialogueMouth). The voice now opens the speaker's lips while it plays, on the one path
// every seat plays its lines through (UEIAudioSubsystem::Play): the host's unit and a guest's replica alike, and the
// bottom panel's figure follows its unit's speech (CopySpeechFrom).
#include "EIAudioSubsystem.h"
#include "EICoopReplica.h"
#include "EIFigureComponent.h"
#include "EIFormats_audio.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFieldLineLipsTest, "CursedLands.Campaign.Audio.FieldLineMovesTheLips",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFieldLineLipsTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIUnit* Unit = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
	AEICoopReplica* Replica = World->SpawnActor<AEICoopReplica>(FVector(300, 0, 0), FRotator::ZeroRotator, Spawn);
	if (!TestTrue(TEXT("audio, a host unit and a guest replica"), Audio && Unit && Unit->Figure && Replica && Replica->Figure)) return false;
	// A half-second line in the store, as sfx.res gives it.
	if (!Audio->Cache.IsValid()) Audio->Cache = MakeShared<TMap<FString, TSharedPtr<ei::audio::Pcm>>>();
	auto Line = MakeShared<ei::audio::Pcm>();
	Line->rate = 22050;
	Line->samples.assign(11025, int16(0));
	Audio->Cache->Add(TEXT("cl561/line.wav"), Line);
	ON_SCOPE_EXIT { Audio->Voices.Reset(); Audio->Cache->Remove(TEXT("cl561/line.wav")); };

	for (AActor* Speaker : {static_cast<AActor*>(Unit), static_cast<AActor*>(Replica)})
	{
		const FString Who = Speaker == Unit ? TEXT("the host's unit") : TEXT("a guest's replica");
		UEIFigureComponent* Figure = UEIAudioSubsystem::SpeakerFigure(Speaker);
		if (!TestNotNull(*(Who + TEXT(": its figure")), Figure)) continue;
		TestFalse(*(Who + TEXT(": lips shut before the line")), Figure->IsSpeaking());
		Audio->Play(Speaker, ei::acks::SCENARIO, TEXT("cl561/line.wav"));
		const UEIAudioSubsystem::FVoice* Voice = Audio->Voices.Find(Speaker);
		if (!TestNotNull(*(Who + TEXT(": the line plays")), Voice)) continue;
		TestTrue(*(Who + TEXT(": the lips move while it plays (before: shut)")), Figure->IsSpeaking());
		// The bottom panel's figure copies its unit's speech.
		UEIFigureComponent* Panel = NewObject<UEIFigureComponent>(Speaker);
		Panel->CopySpeechFrom(Figure);
		TestTrue(*(Who + TEXT(": the panel's figure speaks with it")), Panel->IsSpeaking());
		const double Until = Voice->Until;
		Audio->TickVoices(Until - 0.1);
		TestTrue(*(Who + TEXT(": still speaking before the line ends")), Figure->IsSpeaking());
		Audio->TickVoices(Until + 1e-3);
		TestFalse(*(Who + TEXT(": the lips close when the line ends")), Figure->IsSpeaking());
		Panel->CopySpeechFrom(Figure);
		TestFalse(*(Who + TEXT(": and the panel's")), Panel->IsSpeaking());
	}

	return !HasAnyErrors();
}
#endif
