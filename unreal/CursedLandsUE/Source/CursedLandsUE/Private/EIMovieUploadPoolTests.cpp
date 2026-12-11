#if WITH_DEV_AUTOMATION_TESTS
// AUD-0541758: each shown frame allocated a second full BGRA buffer and an upload region and copied the picture into
// them (16.6 MiB/s for the 640 x 272 intro). Frames are now converted straight into pooled buffers the render thread
// gives back.
#include "EIMovieSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "RenderingThread.h"

struct FEIMovieUploadPool;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMovieUploadPoolTest, "CursedLands.Development.Movies.UploadReusesBuffers",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

int32 EIMovieUploadsMade(const FEIMovieUploadPool& Pool);

bool FEIMovieUploadPoolTest::RunTest(const FString& Parameters)
{
	UEIMovieSubsystem* Movies = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UGameInstance* Game = Context.World() ? Context.World()->GetGameInstance() : nullptr)
				if ((Movies = Game->GetSubsystem<UEIMovieSubsystem>()) != nullptr) break;
	if (!TestNotNull(TEXT("the game's movie subsystem"), Movies)) return false;
	Movies->Play(TEXT("intro"));
	if (!TestTrue(TEXT("the data's intro plays with its picture"), Movies->IsPlaying() && Movies->Texture && Movies->Movie)) return false;
	// The pool lives as long as the subsystem: a film an earlier test played left its buffers counted (3 after
	// Movies.PeerWait in one run). Count only what these 12 frames make.
	FlushRenderingCommands();
	const int32 Before = Movies->UploadPool.IsValid() ? EIMovieUploadsMade(*Movies->UploadPool) : 0;
	for (int32 I = 0; I < 12; ++I)
	{
		Movies->Upload();
		FlushRenderingCommands();  // the render thread has copied it and given it back
	}
	const int32 Total = Movies->UploadPool.IsValid() ? EIMovieUploadsMade(*Movies->UploadPool) : -1;
	const int32 Made = Total - Before;
	AddInfo(FString::Printf(TEXT("%d new buffers for 12 frames (%d made before)"), Made, Before));
	TestTrue(TEXT("frames reuse their buffers (before: one new buffer and copy each)"), Total >= 1 && Made >= 0 && Made <= 2);
	Movies->Skip();
	return !HasAnyErrors();
}
#endif
