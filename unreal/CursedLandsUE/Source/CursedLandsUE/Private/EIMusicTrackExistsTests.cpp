#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-08c8cad (music_system.gd music_path, GameFiles.exists): GameData::findFile always names a path, and the
// forced-track queue and the world map took any name as an existing file. A missing track now does not exist.
#include "EIGameData.h"
#include "EIMusicSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMusicTrackExistsTest, "CursedLands.Campaign.Music.TrackExists",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMusicTrackExistsTest::RunTest(const FString& Parameters)
{
    UEIMusicSubsystem* Music = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* W = Context.World(); W && UEIGameDataSubsystem::Get(W) && UEIGameDataSubsystem::Get(W)->IsOpen())
            if ((Music = W->GetSubsystem<UEIMusicSubsystem>()) != nullptr) break;
    if (!TestNotNull(TEXT("the open game's music"), Music)) return false;
    if (!TestTrue(TEXT("its deck opens"), Music->EnsureOpen())) return false;
    const auto& Rules = Music->Rules();
    if (!TestTrue(TEXT("the check is set"), bool(Rules.exists))) return false;
    TestTrue(TEXT("a shipped track exists"), Rules.exists("attack"));
    TestFalse(TEXT("a track with no file does not"), Rules.exists("ei_no_such_track_for_test"));
    // AUD-697f911: the deck took a track with no file (findFile's candidate path), stopped the playing one and left
    // the failure to its worker; the rules then held the silent track as current. It is a missing track now.
    const int32 Missing = Music->TracksMissing, Started = Music->TracksStarted;
    float Rate = 0.0f;
    TestFalse(TEXT("the deck refuses a track with no file"), Music->DeckStart(TEXT("ei_no_such_track_for_test"), Rate));
    TestEqual(TEXT("it counts as missing"), Music->TracksMissing, Missing + 1);
    TestEqual(TEXT("and is not started"), Music->TracksStarted, Started);
    TestFalse(TEXT("nothing is left loading"), Music->DeckPlaying());
    return !HasAnyErrors();
}
#endif
