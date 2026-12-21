#if WITH_DEV_AUTOMATION_TESTS
// CL-427: GameHUD._on_esc_board "options" (game_hud.gd:1186-1188, its closed signal at :191) is one GameHUD for every
// peer in Godot. The port kept the host's AEIPlayGameMode::OpenOptions (the Esc menu opened first where it was not up)
// and a guest copy, SeatOpenOptions, that gave up without its menu. Both seats now run FieldOpenOptions
// (EIOptionsFlow.cpp) on their own Esc menu slots (SeatScreens, CL-379).
#include "EICoopSessionPlayerController.h"
#include "EISeatScreens.h"
#include "EIMessageBox.h"
#include "EIOptionsScreen.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EISaveScreens.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RHI.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneOptionsOpenTest, "CursedLands.Coop.Architecture.OneOptionsOpen",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneOptionsOpenTest::RunTest(const FString& Parameters)
{
    if (!TestTrue(TEXT("Slate for the menu"), FSlateApplication::IsInitialized())) return false;
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("native campaign mode installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);

    auto* Host = World->SpawnActor<AEIPlayerController>();
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestTrue(TEXT("both seats and the host's mode"), Host && Guest && Mode)) return false;
    ON_SCOPE_EXIT {Host->FieldCloseEscMenu();Guest->FieldCloseEscMenu();};
    // RequestModal opens the menu at once where no frame can be taken (no game viewport, the null RHI).
    const bool bAtOnce = GUsingNullRHI || !GEngine->GameViewport;

    const auto Run = [&](AEICampaignViewController& Seat, const TCHAR* Name) -> bool
    {
        const auto Say = [Name](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Name, What); };
        FEISeatScreens S;
        if (!TestTrue(*Say(TEXT("the seat names its menu")), Seat.SeatScreens(S) && S.Valid())) return false;
        Seat.FieldCloseEscMenu();
        if (!TestFalse(*Say(TEXT("starts with its menu down")), Seat.FieldEscMenuUp())) return false;

        // The board's press with the menu not up (the port's direct entries): the menu is opened first.
        Seat.FieldEscAction(TEXT("options"));
        if (!TestTrue(*Say(TEXT("the options open from a closed menu")), S.Options->IsValid() && (*S.Options)->IsUp())) return false;
        TestTrue(*Say(TEXT("its Esc menu came up under them")), S.Menu->IsValid() && S.Frame->IsValid() && Seat.FieldEscMenuUp());
        if (bAtOnce) TestTrue(*Say(TEXT("the signpost is up and covered")), (*S.Menu)->IsUp() && (*S.Menu)->IsCovered());
        const TSharedPtr<SEIOptions> Panel = *S.Options;
        const int32 Opens = Panel->Opens;

        // A direct entry has no parent menu.
        Panel->Close();
        TestTrue(*Say(TEXT("closing the options closes the menu")),
            !Seat.FieldEscMenuUp() && !(*S.Menu)->IsUp() && !S.Frame->IsValid());
        TestFalse(*Say(TEXT("no pause is left behind")), World->IsPaused());

        // From the open menu, as the signpost's board: the same screen, built once, over the menu's frame.
        Seat.FieldOpenEscMenu();
        if (!TestTrue(*Say(TEXT("the menu opens again")), S.Frame->IsValid())) return false;
        Seat.FieldEscAction(TEXT("options"));
        TestTrue(*Say(TEXT("the board opens the one screen again")), *S.Options == Panel && Panel->IsUp() && Panel->Opens == Opens + 1);
        if (bAtOnce) TestTrue(*Say(TEXT("the board covers the signpost")), (*S.Menu)->IsCovered());
        if (bAtOnce)
        {
            const auto Frame = *S.Frame;
            const bool bPaused = World->IsPaused();
            Panel->Cancel();
            TestTrue(*Say(TEXT("cancel uncovers the same signpost")), !Panel->IsUp() && (*S.Menu)->IsUp() &&
                !(*S.Menu)->IsCovered() && *S.Frame == Frame);
            TestEqual(*Say(TEXT("the parent keeps its pause state")), World->IsPaused(), bPaused);
            Seat.FieldEscAction(TEXT("options"));
        }
        Seat.FieldCloseEscMenu();
        TestTrue(*Say(TEXT("the menu's close takes the options down")), !Panel->IsUp() && !Seat.FieldEscMenuUp());
        return true;
    };

    if (!Run(*Host, TEXT("host"))) return false;
    FEISeatScreens HostSlots;
    Host->SeatScreens(HostSlots);
    TestTrue(TEXT("host: its screen is the mode's OptionsPanel"), HostSlots.Options->Get() == Mode->OptionsPanel.Get());
    Mode->OpenOptions();
    TestTrue(TEXT("host: the mode's OpenOptions is the shared open"), Mode->OptionsPanel.IsValid() && Mode->OptionsPanel->IsUp() && Host->FieldEscMenuUp());
    Mode->CloseEscMenu();
    TestFalse(TEXT("host: closed with the menu"), Mode->OptionsPanel->IsUp() || Host->FieldEscMenuUp());

    if (!Run(*Guest, TEXT("guest"))) return false;
    TestTrue(TEXT("guest: its screen lives on its controller"), Guest->FieldOptions().IsValid() && Guest->FieldOptions() != Mode->OptionsPanel);
    TestFalse(TEXT("guest: a network game's menu leaves the world running"), World->IsPaused());
    return true;
}
#endif
