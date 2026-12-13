#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"
#include "EIText.h"
#include "EIRenderLighting.h"
#include "EIGameData.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDeathNoticeActionsTest, "CursedLands.Coop.Session.DeathNoticeFollowsLoadPermission",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIDeathNoticeActionsTest::RunTest(const FString& Parameters)
{
    // AUD-df92494: a guest without the Load permission has no Load button to hover or reach with the pad.
    if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
    for (const bool bAllow : {true, false})
    {
        TSharedRef<SEIDeathNotice> Notice = SNew(SEIDeathNotice);
        int32 Got = -1;
        Notice->bAllowLoad = bAllow;
        Notice->Show(TEXT("Game over"), TEXT("All is lost."), FString(), [&Got](int32 C) { Got = C; });
        Notice->Relayout(1.0f);
        TestEqual(bAllow ? TEXT("with the permission") : TEXT("without it (before: 3 buttons)"), Notice->Actions.Num(), bAllow ? 3 : 2);
        TestEqual(TEXT("a place for each button"), int32(Notice->Layout.buttons.size()), bAllow ? 3 : 2);
        TestEqual(TEXT("Load is there when it may be used"), Notice->Actions.Contains(int32(SEIDeathNotice::Load)), bAllow);
        Notice->Choose(SEIDeathNotice::Load);
        TestEqual(TEXT("Load answers only with the permission"), Got, bAllow ? int32(SEIDeathNotice::Load) : -1);
        TestEqual(TEXT("a refused Load leaves the notice up"), Notice->IsUp(), !bAllow);
        Notice->Close();
    }
    return !HasAnyErrors();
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICreditsGraphicsLinesTest, "CursedLands.Menu.CreditsOpenWithTheGraphicsTechnologies",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICreditsGraphicsLinesTest::RunTest(const FString& Parameters)
{
    // GAP-af8a081: GraphicsAttribution.credits_bbcode ahead of the scroll: what this package carries.
    if (!TestTrue(TEXT("Slate for the panel and the font measure"), FSlateApplication::IsInitialized())) return false;
    const TArray<SEICredits::FLine> Own = EIGraphicsCreditLines();
    FString Joined;
    for (const SEICredits::FLine& Line : Own) Joined += Line.Text + TEXT("\n");
    const bool bGraphics = EI_WITH_FSR != 0 || EI_WITH_DLSS != 0 || EIRenderLighting::BuiltIn();
    if (bGraphics)
        TestTrue(TEXT("the block opens with its heading"), Own.Num() > 0 && Own[0].Text == EIText::T(TEXT("Graphics technologies")));
    else
        TestFalse(TEXT("a package with no graphics SDK carries no such block"), Joined.Contains(EIText::T(TEXT("Graphics technologies"))));
#if EI_WITH_FSR
    TestTrue(TEXT("AMD FSR is credited"), Joined.Contains(TEXT("FSR")));
#endif
#if EI_WITH_DLSS
    TestTrue(TEXT("NVIDIA DLSS is credited, in the port's own wording"), Joined.Contains(TEXT("DLSS")));
#endif
    TestFalse(TEXT("no Streamline or Reflex: the port ships neither"), Joined.Contains(TEXT("Streamline")) || Joined.Contains(TEXT("Reflex")));
    TestTrue(TEXT("the Unreal Engine notice ends the block"), Joined.Contains(TEXT("Epic Games")));

    // The panel the menu and the ending open: the same lines first, then the outro's.
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("a game with its data open"), Game)) return false;
    UWorld* World = EndScreensWorld();
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    TSharedRef<SEICredits> Panel = SNew(SEICredits);
    TestTrue(TEXT("res/outro.res fills the panel"), EIFillCredits(World, *Panel));
    if (!TestTrue(TEXT("the graphics lines and then the scroll's"), Panel->Lines.Num() > Own.Num())) return false;
    bool bFirst = true;
    for (int32 I = 0; I < Own.Num() && bFirst; ++I)
        bFirst = Panel->Lines[I].Text == Own[I].Text && Panel->Lines[I].Fs == Own[I].Fs;
    TestTrue(TEXT("the package's lines come first, in order (before: the scroll started with the outro)"), bFirst);
    TestTrue(TEXT("credits.scr's speed is kept"), Panel->Speed > 0.0f);
    return !HasAnyErrors();
}

#endif
