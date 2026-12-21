#if WITH_DEV_AUTOMATION_TESTS
#include "EICampaignSubsystem.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayGameMode.h"
#include "EICoopSessionPlayerController.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EISeatScreens.h"
#include "EITravelMap.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-355: game.gd set_speed and pad_field.gd's held pause are one function on every seat (FieldClock,
// FieldPadSpeedHold). Before, the pad's hold asked the host's GameSpeed on the host (paused at fast: normal) and the
// dial in the guest view on the guest (paused at fast: fast); the host's request checked its Esc menu and the guest's
// re-derived the shared-clock switch without a film's hold, with its own click and notice. Godot changes nothing
// while paused (pad_field.gd ["pause", "hold"]: not get_tree().paused). Both seats here read one clock: the host's,
// as the guest view publishes it (SeatClockAllowed(0), ClockDial()). A guest's order needs a host process, so the guest's
// requests are counted where FieldClock decides them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneClockRequestTest, "CursedLands.Coop.Architecture.OneClockRequest",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneClockRequestTest::RunTest(const FString& Parameters)
{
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
    if (!TestTrue(TEXT("both seats"), Host && Guest)) return false;
    // ApplyClockSector keeps the field's speed in the campaign (Session.field_speed): put the game instance's back.
    auto* Campaign = UEICampaignSubsystem::Get(Host);
    const int32 SavedSpeed = Campaign ? Campaign->FieldSpeed : 0;
    ON_SCOPE_EXIT {if (Campaign) Campaign->FieldSpeed = SavedSpeed;};

    // The guest view as PublishGuest fills it: the host's own gate and dial; the guest granted pause and speed.
    auto& View = Guest->GuestState;
    const auto Publish = [&] {View.bClockEnabled = Host->SeatClockAllowed(0);View.Clock = Host->ClockDial();};
    View.Permissions = 3;
    Publish();
    if (!TestTrue(TEXT("the host's clock is open here (no shared-clock session, no village, no film)"), View.bClockEnabled)) return false;
    const auto Hold = [&]
    {
        Publish();
        Host->FieldClockLastSector = Guest->FieldClockLastSector = -1;
        Host->FieldPadSpeedHold();
        Guest->FieldPadSpeedHold();
    };

    // Normal speed: both seats ask for fast, and the host's clock runs fast.
    Host->FieldClock(1);
    TestEqual(TEXT("the host's own request: normal speed"), Host->ClockDial(), 1);
    Hold();
    TestEqual(TEXT("normal: the host's hold asks for fast"), Host->FieldClockLastSector, 2);
    TestEqual(TEXT("normal: the guest's hold asks for fast alike"), Guest->FieldClockLastSector, 2);
    TestEqual(TEXT("normal: the host's clock runs fast"), Host->ClockDial(), 2);
    // Fast: both seats ask for normal.
    Hold();
    TestEqual(TEXT("fast: the host's hold asks for normal"), Host->FieldClockLastSector, 1);
    TestEqual(TEXT("fast: the guest's hold asks for normal alike"), Guest->FieldClockLastSector, 1);
    TestEqual(TEXT("fast: the host's clock runs normal"), Host->ClockDial(), 1);

    // Paused at fast speed: neither seat's hold touches the clock (before: the host asked for normal, the guest for fast).
    Host->FieldClock(2);
    Host->FieldClock(0);
    if (Host->IsPaused())
    {
        TestEqual(TEXT("paused: the dial shows the pause"), Host->ClockDial(), 0);
        const int32 HostSent = Host->FieldClockSent, GuestSent = Guest->FieldClockSent;
        Hold();
        TestEqual(TEXT("paused at fast: the host's hold sends nothing (before: normal)"), Host->FieldClockSent, HostSent);
        TestEqual(TEXT("paused at fast: the guest's hold sends nothing (before: fast)"), Guest->FieldClockSent, GuestSent);
        TestTrue(TEXT("paused at fast: the host's clock still stands at fast"), Host->IsPaused() && Host->GameSpeed == 1);
        Host->FieldClock(0);
        TestFalse(TEXT("the pause toggles off again"), Host->IsPaused());
    }
    else AddWarning(TEXT("this world does not pause: the paused clock is checked on the guest's view alone"));
    {
        View.Clock = 0;  // the host's clock paused, as its view says
        const int32 GuestSent = Guest->FieldClockSent;
        Guest->FieldPadSpeedHold();
        TestEqual(TEXT("a paused host clock: the guest's hold sends nothing (before: fast)"), Guest->FieldClockSent, GuestSent);
    }

    // The grant: without the speed permission a guest's speed request is refused with the notice; its pause goes. The
    // host owns its clock.
    Publish();
    View.Permissions = 1;
    int32 Sent = Guest->FieldClockSent;
    Guest->FieldClock(2);
    TestEqual(TEXT("no speed grant: the guest's request is refused"), Guest->FieldClockRefused, 1);
    TestEqual(TEXT("no speed grant: nothing sent"), Guest->FieldClockSent, Sent);
    Guest->FieldClock(0);
    TestEqual(TEXT("the pause grant: the guest's pause goes"), Guest->FieldClockSent, Sent + 1);
    TestEqual(TEXT("the host owns its clock: never refused"), Host->FieldClockRefused, 0);

    // The host's gate: a village or the route map refuse speed, and the host's closed gate (the shared clock off, a
    // film's hold: SeatClockAllowed(0) in the view) refuses everything.
    View.Permissions = 3;
    Publish();
    Sent = Guest->FieldClockSent;
    View.bVillage = true;
    Guest->FieldClock(2);
    View.bVillage = false;
    View.bMapOpen = true;
    TestTrue(TEXT("a map reported first covers the field and the guide"), Guest->FieldInputBlocked() && Guest->SeatCampaignCovered());
    TestFalse(TEXT("a map report alone cannot open camp"), Guest->FieldCampAvailable());
    Guest->FieldClock(1);
    View.bMapOpen = false;
    TestEqual(TEXT("a village or the route map: no speed request"), Guest->FieldClockSent, Sent);
    {
        // The reliable route offer can open the map before the next general view, or over an older view.
        auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
        auto* Map = World->SpawnActor<AEITravelMap>();
        FEISeatScreens Screens;
        if (!TestTrue(TEXT("two travel screens"), Mode && Map && Guest->SeatScreens(Screens) && Screens.Map)) return false;
        Mode->TravelMap = Map;
        *Screens.Map = Map;
        ON_SCOPE_EXIT {Map->Close(); Mode->TravelMap = nullptr; *Screens.Map = nullptr;};
        Map->Open(TEXT("gz1g"), {}, {});
        if (!TestTrue(TEXT("the visible map is ahead of the snapshot"),
            Host->SeatMapUp() && Guest->SeatMapUp() && !View.bMapOpen)) return false;
        const int32 HostSent = Host->FieldClockSent;
        Host->FieldClock(2);
        Guest->FieldClock(2);
        TestEqual(TEXT("a map covers host speed"), Host->FieldClockSent, HostSent);
        TestEqual(TEXT("a map covers guest speed before its next snapshot"), Guest->FieldClockSent, Sent);
        TestTrue(TEXT("the route retains pause on both seats"), Host->SeatClockAllowed(0) && Guest->SeatClockAllowed(0));
        TestTrue(TEXT("the route covers host gameplay"), Host->SeatCampaignCovered());
        TestTrue(TEXT("the route covers guest gameplay before a snapshot"), Guest->SeatCampaignCovered());
        TestFalse(TEXT("a covered world takes no host lever input"), Host->SeatWorldReady());
        TestFalse(TEXT("a covered world takes no guest lever input"), Guest->SeatWorldReady());
    }
    TestTrue(TEXT("both seats can change speed again after closing the map"),
        Host->SeatClockAllowed(2) && Guest->SeatClockAllowed(2));
    Sent = Guest->FieldClockSent;
    View.bClockEnabled = false;
    Guest->FieldClock(0);
    TestEqual(TEXT("the host's gate shut: no request at all"), Guest->FieldClockSent, Sent);
    TestEqual(TEXT("the gate refuses before the grant: no notice"), Guest->FieldClockRefused, 1);
    if (Host->IsPaused()) Host->FieldClock(0);
    Host->FieldClock(1);
    return !HasAnyErrors();
}

// AUD-93ee3bd: with the shared clock off (coop_clock 0) a menu session's host has no clock either (Session.can_change_clock):
// its dial and keys change neither the speed nor the pause. Before, only the pause asked the option and the fast sector
// still set the campaign's rate. Switching the option off live runs the world again at normal speed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopSharedClockGatesHostTest, "CursedLands.Coop.Session.SharedClockGatesTheHost",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopSharedClockGatesHostTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated session world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    const bool bMenuWas = EICoopSessionIdentity::MenuSession();
    const int32 ClockWas = EIOptions::Preference("coop_clock");
    UEICampaignSubsystem* Campaign = GI->GetSubsystem<UEICampaignSubsystem>();
    const int32 SpeedWas = Campaign ? Campaign->FieldSpeed : 0;
    ON_SCOPE_EXIT
    {
        EIOptions::Set("coop_clock", ClockWas);
        EICoopSessionIdentity::SetMenuSession(bMenuWas);
        if (Campaign) Campaign->FieldSpeed = SpeedWas;
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    // The session's own mode (as EICoopPresentationHoldTests.cpp: no session is started, only the menu session's rules).
    EICoopSessionIdentity::SetMenuSession(true);
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EICoopSessionPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("the session's game mode installed"), World->SetGameMode(URL))) return false;
    auto* Mode = World->GetAuthGameMode<AEICoopSessionPlayGameMode>();
    auto* Host = World->SpawnActor<AEIPlayerController>();
    auto* Pauser = World->SpawnActor<APlayerState>();
    if (!TestTrue(TEXT("the mode, the host and the campaign"), Mode && Host && Pauser && Campaign)) return false;
    Host->PlayerState = Pauser;
    if (World->GetFirstPlayerController() != Host) World->AddController(Host);
    if (!TestTrue(TEXT("the host is the world's player"), World->GetFirstPlayerController() == Host)) return false;
    Campaign->FieldSpeed = 0;

    // Off: the dial and the keys (FieldClock, FieldClockKey) change nothing.
    if (!TestTrue(TEXT("the shared clock switches off"), EIOptions::Set("coop_clock", 0) && EIOptions::Get("coop_clock") == 0)) return false;
    TestFalse(TEXT("off: no pause for the host"), Host->SeatClockAllowed(0));
    TestFalse(TEXT("off: no speed either"), Host->SeatClockAllowed(2));
    const int32 Sent = Host->FieldClockSent;
    Host->FieldClock(2);
    Host->FieldClock(2);
    TestEqual(TEXT("off: the fast sector leaves the dial (before: fast)"), Host->ClockDial(), 1);
    TestEqual(TEXT("off: and the campaign's speed (before: 1)"), Campaign->FieldSpeed, 0);
    TestTrue(TEXT("off: and the world's rate (before: 55 / 27)"), FMath::IsNearlyEqual(UGameplayStatics::GetGlobalTimeDilation(World), 1.0f));
    Host->FieldClock(0);
    TestFalse(TEXT("off: the pause sector does not stop the shared world"), World->IsPaused());
    TestEqual(TEXT("off: nothing was asked"), Host->FieldClockSent, Sent);

    // On: the same requests go through.
    if (!TestTrue(TEXT("the shared clock switches on"), EIOptions::Set("coop_clock", 1) && EIOptions::Get("coop_clock") == 1)) return false;
    Host->FieldClock(2);
    TestEqual(TEXT("on: the fast sector"), Host->ClockDial(), 2);
    TestEqual(TEXT("on: the campaign's speed"), Campaign->FieldSpeed, 1);
    TestTrue(TEXT("on: the world runs faster"), UGameplayStatics::GetGlobalTimeDilation(World) > 1.5f);
    Host->FieldClock(0);
    if (!TestTrue(TEXT("on: the pause sector stops the world"), World->IsPaused())) return false;

    // Switched off while the clock stands paused at fast: the session's tick runs the world again at normal speed.
    EIOptions::Set("coop_clock", 0);
    Mode->Tick(0.0f);
    TestFalse(TEXT("switched off live: the world runs again"), World->IsPaused());
    TestEqual(TEXT("switched off live: at normal speed"), Campaign->FieldSpeed, 0);
    TestEqual(TEXT("switched off live: one reset"), Mode->ClockResets, 1);
    return !HasAnyErrors();
}
#endif
