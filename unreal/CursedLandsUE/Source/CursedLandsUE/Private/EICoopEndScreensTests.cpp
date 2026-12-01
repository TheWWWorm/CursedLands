#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopBroadcast.h"
#include "EICoopSessionPlayerController.h"
#include "EICredits.h"
#include "EIDeathNotice.h"
#include "EIMessageBox.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
UWorld* EndScreensWorld()
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    return UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopEndOfGameBoxTest, "CursedLands.Coop.Session.EndOfGameOneBox",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopEndOfGameBoxTest::RunTest(const FString& Parameters)
{
    // CL-372: game_hud.gd _show_end_of_game is EIDeathNotices::ShowEndOfGame on every seat. The guest's copy had no
    // Esc-menu or game-over guard, no saveload frame and left the pointer as it was.
    if (!TestTrue(TEXT("Slate for the box"), FSlateApplication::IsInitialized())) return false;
    UWorld* World = EndScreensWorld();
    if (!TestNotNull(TEXT("isolated seat world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* PC = World->SpawnActor<AEICoopSessionPlayerController>();
    if (!TestNotNull(TEXT("seat controller"), PC)) return false;
    TSharedPtr<SEIMessageBox> Box = SNew(SEIMessageBox);  // the seat's box, already made
    int32 Frozen = 0, Thawed = 0;
    auto Freeze = [&Frozen] { ++Frozen; };
    auto Thaw = [&Thawed] { ++Thawed; };
    TestFalse(TEXT("not over the seat's Esc menu"), EIDeathNotices::ShowEndOfGame(*PC, Box, true, false, Freeze, Thaw));
    TestFalse(TEXT("not after the seat's game over"), EIDeathNotices::ShowEndOfGame(*PC, Box, false, true, Freeze, Thaw));
    TestTrue(TEXT("a blocked seat shows and freezes nothing"), !Box->IsUp() && Frozen == 0);
    PC->SetShowMouseCursor(false);
    TestTrue(TEXT("a free seat shows the box"), EIDeathNotices::ShowEndOfGame(*PC, Box, false, false, Freeze, Thaw));
    TestTrue(TEXT("up, the seat frozen once, the pointer shown"), Box->IsUp() && Frozen == 1 && PC->ShouldShowMouseCursor());
    TestFalse(TEXT("one box at a time"), EIDeathNotices::ShowEndOfGame(*PC, Box, false, false, Freeze, Thaw));
    TestEqual(TEXT("still frozen once"), Frozen, 1);
    Box->Answer(false);
    TestTrue(TEXT("either answer closes it, thaws the seat and gives the pointer back"),
        !Box->IsUp() && Thawed == 1 && !PC->ShouldShowMouseCursor());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopEndingCreditsTest, "CursedLands.Coop.Session.EndingCreditsOneSequence",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopEndingCreditsTest::RunTest(const FString& Parameters)
{
    // CL-371: GameHUD._show_ending -> CreditsPanel is EIStartCredits / EICloseCredits on every seat. Without its window
    // or the archives the guest's copy showed nothing and never went on to the outro and the menu; the host's closed.
    if (!TestTrue(TEXT("Slate for the panel"), FSlateApplication::IsInitialized())) return false;
    UWorld* World = EndScreensWorld();
    if (!TestNotNull(TEXT("isolated seat world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* PC = World->SpawnActor<AEICoopSessionPlayerController>();
    if (!TestNotNull(TEXT("seat controller"), PC)) return false;
    TSharedPtr<SEICredits> Panel = SNew(SEICredits);
    Panel->Open();
    int32 Closed = 0, Ended = 0;
    TObjectPtr<UAudioComponent> Music;
    TestFalse(TEXT("an open panel is not started again"), EIStartCredits(*PC, Panel, Music, [&Closed](bool) { ++Closed; }));
    TestEqual(TEXT("and its close is not called"), Closed, 0);
    Panel->Close(false);
    // This world has no game archives: the seat goes straight on (the close, the track stopped, the end).
    Music = NewObject<UAudioComponent>(PC);
    TestFalse(TEXT("nothing shown without the archives"), EIStartCredits(*PC, Panel, Music, [&](bool bByUser)
    {
        ++Closed;
        TestFalse(TEXT("not closed by the player"), bByUser);
        EICloseCredits(*PC, Music, [&Ended] { ++Ended; });
    }));
    TestTrue(TEXT("closed once, the track stopped, the end reached"), Closed == 1 && !Music && Ended == 1 && !Panel->bOpen);
    // The guest's Ending event runs the same sequence: the close clears its track slot.
    PC->GuestCreditsMusic = NewObject<UAudioComponent>(PC);
    FEICoopGuestEvent Event;
    Event.Kind = EEICoopGuestEvent::Ending;
    EICoopBroadcast::ReadEvent(*PC, Event);
    TestNull(TEXT("the guest went on through the shared close"), PC->GuestCreditsMusic.Get());
    return true;
}
#endif
