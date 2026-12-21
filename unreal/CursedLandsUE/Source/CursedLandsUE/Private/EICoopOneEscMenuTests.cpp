#if WITH_DEV_AUTOMATION_TESTS
// CL-379: GameHUD._open_menu / _close_menu (game_hud.gd:1113, 1128) is one GameHUD for every peer in Godot. The port
// kept the host's AEIPlayGameMode::OpenEscMenu / CloseEscMenu and a guest copy (GuestOpenMenu, GuestEnsureMenus,
// GuestCloseMenu) without the BuildVersion footer, the refused boards (an LMP game's Save and Load, issue 142), the
// shader warm-up guard, a modal frame that counts as the menu, or the pointer. Both seats now run
// FieldEnsureEscMenu / FieldOpenEscMenu / FieldCloseEscMenu (EISaveMenus.cpp) on their own widgets (SeatScreens).
#include "EICoopSessionPlayerController.h"
#include "EISeatScreens.h"
#include "EIGamepadRing.h"
#include "EIGamepadSubsystem.h"
#include "EIText.h"
#include "EIMessageBox.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneEscMenuTest, "CursedLands.Coop.Architecture.OneEscMenu",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneEscMenuTest::RunTest(const FString& Parameters)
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
    ON_SCOPE_EXIT {Host->FieldCloseEscMenu();Guest->FieldCloseEscMenu();Guest->GuestState.bLmp = false;};
    int32 SaveBoard = -1, LoadBoard = -1;
    for (int32 I = 0; I < int32(ei::esc::Boards.size()); ++I)
    {
        const FString Action = UTF8_TO_TCHAR(ei::esc::Boards[size_t(I)].action);
        if (Action == TEXT("save")) SaveBoard = I;
        if (Action == TEXT("load")) LoadBoard = I;
    }
    if (!TestTrue(TEXT("the signpost has its Save and Load boards"), SaveBoard >= 0 && LoadBoard >= 0)) return false;
    // RequestModal opens the menu at once where no frame can be taken (no game viewport, the null RHI).
    const bool bAtOnce = GUsingNullRHI || !GEngine->GameViewport;

    const auto Run = [&](AEICampaignViewController& Seat, const TCHAR* Name) -> bool
    {
        const auto Say = [Name](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Name, What); };
        FEISeatScreens S;
        if (!TestTrue(*Say(TEXT("the seat names its menu")), Seat.SeatScreens(S) && S.Valid())) return false;
        Seat.SetShowMouseCursor(false);
        Seat.FieldOpenEscMenu();
        if (!TestTrue(*Say(TEXT("the signpost, its box and its version footer are built")),
            S.Menu->IsValid() && S.Box->IsValid() && S.Footer->IsValid())) return false;
        TestTrue(*Say(TEXT("the frame held for it counts as the menu")), S.Frame->IsValid() && Seat.FieldEscMenuUp());
        TestTrue(*Say(TEXT("the pointer is shown")), Seat.ShouldShowMouseCursor());
        if (bAtOnce) TestTrue(*Say(TEXT("the signpost is up")), (*S.Menu)->IsUp());
        TestTrue(*Say(TEXT("the refused boards are wired")), bool((*S.Menu)->Locked));
        const int32 Opens = (*S.Menu)->Opens;
        const TSharedPtr<FEIFrozenFrame> Frame = *S.Frame;
        Seat.FieldOpenEscMenu();
        TestTrue(*Say(TEXT("a second open keeps the menu and its frame")), (*S.Menu)->Opens == Opens && *S.Frame == Frame);
        TestTrue(*Say(TEXT("the pad and keyboard address the same menu and its question")),
            Seat.FieldEscMenu() == *S.Menu && Seat.FieldEscQuestion() == *S.Box);
        Seat.FieldCoverEsc(true);
        TestTrue(*Say(TEXT("a confirmation covers this signpost")), (*S.Menu)->IsCovered());
        Seat.FieldCoverEsc(false);
        TestFalse(*Say(TEXT("cancel uncovers this signpost")), (*S.Menu)->IsCovered());
        bool bAnswered = false, bYes = true;
        (*S.Box)->Ask(TEXT("quit"), TEXT("quit_msg"), false, [&bAnswered, &bYes](bool bAnswer) { bAnswered = true; bYes = bAnswer; });
        TestFalse(*Say(TEXT("a quit prompt is never a zone exit")), Seat.IsLeaveBoxUp());
        Seat.AnswerLeaveBox(false);
        TestTrue(*Say(TEXT("a leave answer cannot reply to the quit prompt")), !bAnswered && (*S.Box)->IsUp());
        Seat.FieldCloseEscMenu();
        TestTrue(*Say(TEXT("closed: the signpost down, the frame let go")),
            !Seat.FieldEscMenuUp() && !(*S.Menu)->IsUp() && !S.Frame->IsValid());
        TestTrue(*Say(TEXT("its question answered no")), bAnswered && !bYes && !(*S.Box)->IsUp());
        TestFalse(*Say(TEXT("no pause is left behind")), World->IsPaused());
        return true;
    };

    if (!Run(*Host, TEXT("host"))) return false;
    FEISeatScreens HostSlots;
    Host->SeatScreens(HostSlots);
    TestFalse(TEXT("host: the campaign mode allows Save and Load"),
        (*HostSlots.Menu)->IsLocked(SaveBoard) || (*HostSlots.Menu)->IsLocked(LoadBoard));
    TestNotNull(TEXT("host: its Save / Load screen built beside the signpost"), HostSlots.SaveLoad ? HostSlots.SaveLoad->Get() : nullptr);
    Host->FieldOpenEscMenu();
    TestTrue(TEXT("host: the mode's IsEscMenuOpen reads the same menu"), Mode->IsEscMenuOpen() && Host->FieldEscMenuUp());
    Mode->CloseEscMenu();
    TestFalse(TEXT("host: the mode's close is the shared close"), Mode->IsEscMenuOpen() || Host->FieldEscMenuUp());

    if (!Run(*Guest, TEXT("guest"))) return false;
    FEISeatScreens GuestSlots;
    Guest->SeatScreens(GuestSlots);
    TestNull(TEXT("guest: no Save / Load screen of its own"), GuestSlots.SaveLoad);
    Guest->FieldOpenEscMenu();
    TestTrue(TEXT("guest: its open is the shared open"), GuestSlots.EscUp() && Guest->FieldEscMenuUp());
    TestFalse(TEXT("guest: a network game's menu leaves the world running"), World->IsPaused());
    Guest->FieldCloseEscMenu();
    TestFalse(TEXT("guest: its close is the shared close"), Guest->FieldEscMenuUp());
    Guest->GuestState.bLmp = false;
    TestFalse(TEXT("guest: outside LMP its Save and Load boards are open"),
        (*GuestSlots.Menu)->IsLocked(SaveBoard) || (*GuestSlots.Menu)->IsLocked(LoadBoard));
    Guest->GuestState.bLmp = true;
    TestTrue(TEXT("guest: an LMP game refuses them, as the host's mode does"),
        (*GuestSlots.Menu)->IsLocked(SaveBoard) && (*GuestSlots.Menu)->IsLocked(LoadBoard));
    return true;
}
// PAR-f7c5a0f: GameHUD._draw_esc_hints draws the pad's four prompts under every peer's Esc signpost; the port read
// the host mode's EscMenu only, so a guest's signpost had none. EIGamepadRing::EscHints takes the seat's own menu.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneEscPadHintsTest, "CursedLands.Coop.Architecture.OneEscPadHints",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneEscPadHintsTest::RunTest(const FString& Parameters)
{
    if (!TestTrue(TEXT("Slate for the menu"), FSlateApplication::IsInitialized())) return false;
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    const UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(GI->GetWorld());
    if (!TestNotNull(TEXT("the pad"), Pad)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    const auto Seat = [&](bool bHost) -> bool
    {
        const TCHAR* Name = bHost ? TEXT("host") : TEXT("guest");
        const auto Say = [Name](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Name, What); };
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        if (!TestNotNull(*Say(TEXT("isolated world")), World)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->SetGameInstance(GI);
        ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
        // The host's world runs the campaign mode; a guest's has none (its seat is its controller).
        const FURL URL(nullptr, bHost ? TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode") : TEXT("/Engine/Maps/Entry"), TRAVEL_Absolute);
        if (bHost && !TestTrue(*Say(TEXT("campaign mode installed")), World->SetGameMode(URL))) return false;
        World->InitializeActorsForPlay(URL);
        AEICampaignViewController* PC = bHost ? static_cast<AEICampaignViewController*>(World->SpawnActor<AEIPlayerController>())
            : static_cast<AEICampaignViewController*>(World->SpawnActor<AEICoopSessionPlayerController>());
        if (!TestNotNull(*Say(TEXT("the seat")), PC)) return false;
        TestEqual(*Say(TEXT("the seat is the world's player")), static_cast<APlayerController*>(PC), World->GetFirstPlayerController());
        TestEqual(*Say(TEXT("only the host's world has the mode")), World->GetAuthGameMode<AEIPlayGameMode>() != nullptr, bHost);
        ON_SCOPE_EXIT {PC->FieldCloseEscMenu();};
        TArray<TPair<FString, FString>> Hints;
        TestFalse(*Say(TEXT("no hints without the signpost")), EIGamepadRing::EscHints(World, *Pad, Hints) || Hints.Num());
        PC->FieldOpenEscMenu();
        FEISeatScreens S;
        if (!TestTrue(*Say(TEXT("the seat's signpost is built")), PC->SeatScreens(S) && S.Valid() && S.Menu->IsValid())) return false;
        // Where a frame is taken first the signpost comes up a frame later; open it as that frame would.
        if (!(*S.Menu)->IsUp()) (*S.Menu)->Open(nullptr);
        TestTrue(*Say(TEXT("the signpost is up")), (*S.Menu)->IsUp());
        TestTrue(*Say(TEXT("its pad prompts are drawn")), EIGamepadRing::EscHints(World, *Pad, Hints));
        TestEqual(*Say(TEXT("all four")), Hints.Num(), 4);
        if (Hints.Num() == 4)
        {
            TestEqual(*Say(TEXT("A selects")), Hints[0].Value, EIText::T(TEXT("Select")));
            TestEqual(*Say(TEXT("B resumes")), Hints[1].Value, EIText::T(TEXT("Resume")));
            TestEqual(*Say(TEXT("quick save")), Hints[2].Value, EIText::T(TEXT("Quick save")));
            TestTrue(*Say(TEXT("quick load (hold)")), Hints[3].Value.StartsWith(EIText::T(TEXT("Quick load"))));
        }
        return true;
    };
    return Seat(true) && Seat(false);
}
#endif
