#if WITH_DEV_AUTOMATION_TESTS
// AUD-d593d99 / AUD-d98a33a: a stall of 3.25 loops folds every whole loop at once; the next ticks stay in the loop.
#include "EIFormats_bink.h"
#include "EIGameData.h"
#include "EIMovieSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMovieLoopFoldTest, "CursedLands.Development.Movies.LoopFoldsALongStall",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMovieLoopFoldTest::RunTest(const FString& Parameters)
{
    UEIMovieSubsystem* Movies = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UGameInstance* Game = Context.World() ? Context.World()->GetGameInstance() : nullptr)
                if ((Movies = Game->GetSubsystem<UEIMovieSubsystem>()) != nullptr) break;
    if (!TestNotNull(TEXT("the game's movie subsystem"), Movies)) return false;
    if (!TestTrue(TEXT("the intro loops"), Movies->PlayLoop(TEXT("intro")) && Movies->IsLooping() && Movies->Movie && Movies->Fps > 0.0f && Movies->FrameCount > 20)) return false;
    ON_SCOPE_EXIT { Movies->StopLoop(); FlushRenderingCommands(); };
    const double Length = double(Movies->FrameCount) / Movies->Fps;
    const double Now = FPlatformTime::Seconds();
    Movies->StartedAt = Now - 3.25 * Length;   // the resume after a stall of 3.25 loops
    const int32 DecodedBefore = Movies->FramesDecoded, LoopsBefore = Movies->Loops;
    Movies->TickMovie(0.0f);
    const int32 FirstTick = Movies->FramesDecoded - DecodedBefore;
    TestEqual(TEXT("the three whole loops are folded at once (before: one a tick)"), Movies->Loops - LoopsBefore, 3);
    TestTrue(TEXT("the first tick decodes the quarter loop's prefix"), FirstTick > 0 && FirstTick <= Movies->FrameCount / 3);
    for (int32 I = 0; I < 3; ++I) Movies->TickMovie(0.0f);
    TestTrue(FString::Printf(TEXT("the next ticks do not decode that prefix again (%d more; before: a whole prefix again each tick)"), Movies->FramesDecoded - DecodedBefore - FirstTick),
        Movies->FramesDecoded - DecodedBefore - FirstTick < FirstTick);  // decoding takes time, so a few frames fall due
    TestEqual(TEXT("and no further loop is counted"), Movies->Loops - LoopsBefore, 3);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMovieTruncatedFrameTest, "CursedLands.Development.Movies.CutFramesAreNotShown",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMovieTruncatedFrameTest::RunTest(const FString& Parameters)
{
    UEIMovieSubsystem* Movies = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UGameInstance* Game = Context.World() ? Context.World()->GetGameInstance() : nullptr)
                if ((Movies = Game->GetSubsystem<UEIMovieSubsystem>()) != nullptr) break;
    UEIGameDataSubsystem* Data = Movies ? UEIGameDataSubsystem::Get(Movies->GetGameInstance()->GetWorld()) : nullptr;
    if (!TestTrue(TEXT("movie subsystem and open data"), Movies && Data && Data->IsOpen())) return false;
    ei::Bytes Whole = UEIMovieSubsystem::ReadMovie(*Data, TEXT("intro"));
    if (!TestTrue(TEXT("the intro's bytes"), Whole.size() > 20000)) return false;
    if (!TestTrue(TEXT("a loop to drive"), Movies->PlayLoop(TEXT("intro")))) return false;
    ON_SCOPE_EXIT { Movies->StopLoop(); FlushRenderingCommands(); };
    Whole.resize(Whole.size() * 2 / 3);   // the file's end is missing
    Movies->Movie = MakeUnique<ei::bink::Movie>();
    if (!TestTrue(TEXT("the cut file still opens"), Movies->Movie->open(std::move(Whole)))) return false;
    Movies->FrameCount = Movies->Movie->frameCount;
    int32 FirstCut = -1;
    for (int32 I = 0; I < Movies->FrameCount && FirstCut < 0; ++I) if (Movies->Movie->truncated(I)) FirstCut = I;
    if (!TestTrue(TEXT("the last frames are cut"), FirstCut > 2 && FirstCut < Movies->FrameCount - 1)) return false;

    const auto SeekTo = [&](int32 Frame) {Movies->StartedAt = FPlatformTime::Seconds() - (double(Frame) + 0.5) / Movies->Fps; Movies->TickMovie(0.0f);};
    Movies->Decoded = -1;
    const int32 ShownBefore = Movies->FramesShown, CutBefore = Movies->FramesCut;
    SeekTo(FirstCut - 1);                  // every whole frame
    const int32 ShownWhole = Movies->FramesShown;
    TestTrue(TEXT("the whole frames are shown"), ShownWhole > ShownBefore && Movies->FramesCut == CutBefore);
    SeekTo(Movies->FrameCount - 1);        // only cut frames are due
    TestTrue(TEXT("the cut frames are counted as cut"), Movies->FramesCut - CutBefore >= Movies->FrameCount - FirstCut);
    TestEqual(TEXT("and none of them is uploaded or counted shown (before: shown)"), Movies->FramesShown, ShownWhole);
    return !HasAnyErrors();
}
#endif
