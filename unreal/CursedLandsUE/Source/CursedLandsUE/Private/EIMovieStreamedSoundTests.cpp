#if WITH_DEV_AUTOMATION_TESTS
// AUD-be158a4: a film's start decoded its whole sound track on the game thread before the first frame (the base intro:
// about 100 ms and 14 MB of PCM). The track is now decoded two seconds ahead of the picture as it plays
// (ei::bink::audioFramesDue). This plays the data's intro: the start decodes only the lead, playing on decodes the
// packets due, and the streamed track adds up to the same samples as a decode in one piece.
#include "EIGameData.h"
#include "EIMovieSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundWaveProcedural.h"

class FEIMovieStreamedSoundTest : public FAutomationTestBase
{
public:
	FEIMovieStreamedSoundTest(const FString& InName) : FAutomationTestBase(InName, false) {}
	virtual EAutomationTestFlags GetTestFlags() const override
	{
		return EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter;
	}
	virtual uint32 GetRequiredDeviceNum() const override { return 1; }
	virtual FString GetTestSourceFileName() const override { return __FILE__; }
	virtual int32 GetTestSourceFileLine() const override { return __LINE__; }
protected:
	virtual void GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const override
	{
		OutBeautifiedNames.Add(GetBeautifiedTestName());
		OutTestCommands.Add(FString());
	}
	virtual FString GetBeautifiedTestName() const override { return TEXT("CursedLands.Development.Movies.SoundTrackStreamsAhead"); }
	virtual bool RunTest(const FString& Parameters) override
	{
		UEIMovieSubsystem* Movies = nullptr;
		if (GEngine)
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
				if (UGameInstance* Game = Context.World() ? Context.World()->GetGameInstance() : nullptr)
					if ((Movies = Game->GetSubsystem<UEIMovieSubsystem>()) != nullptr) break;
		if (!TestNotNull(TEXT("the game's movie subsystem"), Movies)) return false;
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Movies);
		if (!TestTrue(TEXT("the game data"), Data && Data->IsOpen())) return false;
		// The reference: the whole track in one piece (the old start).
		ei::bink::Movie Reference;
		if (!TestTrue(TEXT("the data's intro"), Reference.open(UEIMovieSubsystem::ReadMovie(*Data, TEXT("intro"))) && !Reference.tracks.empty())) return false;
		ei::bink::Audio Whole(Reference.tracks[0], Reference.revision);
		std::vector<int16_t> Pcm;
		for (int I = 0; I < Reference.frameCount; ++I) Whole.decode(Reference.audioPacket(I), Pcm);

		Movies->Play(TEXT("intro"));
		if (!TestTrue(TEXT("the intro plays"), Movies->IsPlaying())) return false;
		const int32 Frames = Movies->FrameCount;
		const int32 Lead = ei::bink::audioFramesDue(-1, double(Movies->Fps), Frames);
		AddInfo(FString::Printf(TEXT("%d frames at %.2f fps; %d packets at the start (%.1f ms)"), Frames, Movies->Fps, Movies->AudioStartFrames, Movies->AudioDecodeMs));
		TestTrue(TEXT("a film longer than the lead"), Frames > Lead * 4);
		TestEqual(TEXT("the start decodes the first seconds only (before: every packet)"), Movies->AudioStartFrames, Lead);
		TestTrue(TEXT("its wave holds them"), Movies->SoundWave.IsValid() && Movies->AudioSamples > 0 && Movies->AudioSamples < int32(Pcm.size()));
		// Playing on: the packets due with frame 100 on screen.
		Movies->PumpAudio(100);
		TestEqual(TEXT("frame 100: two seconds ahead"), Movies->AudioFrames, ei::bink::audioFramesDue(100, double(Movies->Fps), Frames));
		Movies->PumpAudio(50);
		TestEqual(TEXT("an earlier frame decodes nothing again"), Movies->AudioFrames, ei::bink::audioFramesDue(100, double(Movies->Fps), Frames));
		// The last frame: the whole track, the same samples as in one piece.
		Movies->PumpAudio(Frames - 1);
		TestEqual(TEXT("every packet by the end"), Movies->AudioFrames, Frames);
		TestEqual(TEXT("the streamed track has the whole track's samples"), Movies->AudioSamples, int32(Pcm.size()));
		Movies->Skip();
		TestFalse(TEXT("skipped"), Movies->IsPlaying());
		TestFalse(TEXT("the decoder goes with the film"), Movies->AudioTrack.IsValid());
		return !HasAnyErrors();
	}
};
namespace { FEIMovieStreamedSoundTest FEIMovieStreamedSoundTestInstance(TEXT("FEIMovieStreamedSoundTest")); }
#endif
