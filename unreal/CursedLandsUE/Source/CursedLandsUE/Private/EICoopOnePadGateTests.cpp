#if WITH_DEV_AUTOMATION_TESTS
#include "EICameraPawn.h"
#include "EICoopPlayerController.h"
#include "EICoopSessionPlayerController.h"
#include "EIGamepadSubsystem.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
UGameInstance* OnePadGateGame()
{
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) return Existing->GetGameInstance();
    return nullptr;
}

UWorld* OnePadGateWorld(FAutomationTestBase& Test, UGameInstance* GI)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!Test.TestNotNull(TEXT("isolated two-seat world"), World)) return nullptr;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    if (GI) World->SetGameInstance(GI);
    return World;
}
}

// CL-432: the pad's field gate (pad_field.gd takes_input) was two copies: the host's PadFieldReady asked
// CampaignFieldAvailable (a leader and the campaign's field) and LocalUIAvailable, without the screens and panels its
// own SeatFieldOpen refuses, and let the field act under the open aim wheel; a guest's SeatPadFieldReady asked
// FieldReady (a leader and the wheel shut), and its pad orders (SeatPadOrdersUsable) had no gate at all. Godot asks one
// takes_input on every peer (pad_field.gd:105-113: the session's world, hud.blocks_camera, the text field's focus; no
// leader) and _on_action gives a press to an open wheel, not the field (pad_field.gd:598-604); the direct view keeps
// the aim wheel (direct_control.gd usable(true), 161-166). Both seats now run FieldPadReady: the interact and ring
// picks also wait for the wheel to shut, the orders ask it, the host's DirectUsable asks it with its leader.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadFieldGateTest, "CursedLands.Coop.Architecture.OnePadFieldGate",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadFieldGateTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = OnePadGateGame();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    UWorld* World = OnePadGateWorld(*this, GI);
    if (!World) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false); if (GEngine->GetWorldContextFromWorld(World)) GEngine->DestroyWorldContext(World);};
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("native campaign mode installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("the host's campaign mode"), Mode)) return false;

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>();
    auto* HostCam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    auto* Leader = World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* GuestCam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("both seats, their cameras and a leader"), Host && HostCam && Leader && Guest && GuestCam)) return false;
    ON_SCOPE_EXIT
    {
        Host->bAimWheelOpen = false;
        Guest->bAimWheelOpen = false;
        Host->Selected.Reset();
        Host->PadAim = -1;
        Guest->PadAim = -1;
        Mode->bEscLoading = false;
    };
    Leader->bPlayerUnit = true;
    Host->SetPawn(HostCam);
    Guest->HUDCamera = GuestCam;
    Host->SetViewTarget(HostCam);
    Guest->SetViewTarget(GuestCam);
    Host->Selected.Reset();
    Host->DirectMode = 1;
    Guest->GuestDirect.Mode = 1;

    const bool bLocal = Host->FieldTakesInput();
    if (!bLocal) AddWarning(TEXT("the window is not active: no field takes the pad; only the refusals are checked"));

    // takes_input asks no leader: the host's pad order goes without one (before: CampaignFieldAvailable refused it).
    TestEqual(TEXT("host without a leader: the pad's field takes input (before: refused)"), Host->FieldPadReady(), bLocal);
    Host->PadAim = -1;
    Host->FieldPadAction(TEXT("aim"), 2, false);
    TestEqual(TEXT("host without a leader: the ring's body part is taken (before: refused)"), Host->PadAim, bLocal ? 2 : -1);
    Host->PadAim = -1;
    TestFalse(TEXT("host without a leader: no direct view"), Host->DirectUsable());

    // A guest outside the session's world: no pad input, its orders too (before: a guest's pad orders always went).
    TestFalse(TEXT("guest outside the session's world: the pad's field takes none"), Guest->FieldPadReady());
    Guest->PadAim = -1;
    Guest->FieldPadAction(TEXT("aim"), 2, false);
    TestEqual(TEXT("guest outside the session's world: no ring order (before: it went)"), Guest->PadAim, -1);

    // A leader: the direct view is usable where the pad's field is.
    Host->Selected.Add(Leader);
    TestEqual(TEXT("host with a leader: the direct view is usable"), Host->DirectUsable(), bLocal);

    // The aim wheel up: takes_input lets it through and the direct view keeps it (usable(true)), but a pad press goes to
    // the wheel, not the field (before: the host's ring pick acted under the wheel).
    Host->bAimWheelOpen = true;
    TestEqual(TEXT("host: the aim wheel up: the pad's field still takes input"), Host->FieldPadReady(), bLocal);
    TestEqual(TEXT("host: the aim wheel up: the direct view keeps it"), Host->DirectUsable(), bLocal);
    TestFalse(TEXT("host: the aim wheel up: the guide's field is not ready"), Host->FieldControlReady());
    Host->PadLastAim = -1;
    Host->FieldPadAction(TEXT("ringaim"), 3, false);
    TestEqual(TEXT("host: the aim wheel up: no ring pick on the field (before: it ran)"), Host->PadLastAim, -1);
    Host->bAimWheelOpen = false;
    Host->FieldPadAction(TEXT("ringaim"), 3, false);
    TestEqual(TEXT("host: the wheel shut: the ring pick runs"), Host->PadLastAim, bLocal ? 3 : -1);
    Host->PadLastAim = -1;
    Guest->bAimWheelOpen = true;
    TestFalse(TEXT("guest: the aim wheel up outside the session's world: none"), Guest->FieldPadReady());
    Guest->bAimWheelOpen = false;

    // The seat's field closed (FieldTakesInput over SeatFieldOpen): an Esc load, the view elsewhere.
    Mode->bEscLoading = true;
    TestFalse(TEXT("host: an Esc load: the pad's field takes none"), Host->FieldPadReady());
    TestFalse(TEXT("host: an Esc load: no direct view"), Host->DirectUsable());
    Host->FieldPadAction(TEXT("aim"), 4, false);
    TestEqual(TEXT("host: an Esc load: no ring order"), Host->PadAim, -1);
    Mode->bEscLoading = false;
    Host->SetViewTarget(Leader);
    TestFalse(TEXT("host: the view elsewhere: the pad's field takes none"), Host->FieldPadReady());
    Host->SetViewTarget(HostCam);
    TestEqual(TEXT("host: back on its field: it takes the pad again"), Host->FieldPadReady(), bLocal);

    // PAR-ccccfe5: pad_field.gd runs the D-pad in every view. A held D-pad up selects the whole party in the direct view
    // and with the pad pointer on, as in the tactical view (before: ignored outside the tactical view).
    UEIGamepadSubsystem* Pad = World->GetSubsystem<UEIGamepadSubsystem>();
    auto* Second = World->SpawnActor<AEIUnit>(FVector(1400, -2300, 100), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("the seat's pad and a second party member"), Pad && Second)) return false;
    if (World->GetFirstPlayerController() != Host) World->AddController(Host);
    if (!TestTrue(TEXT("the pad's seat is the host"), World->GetFirstPlayerController() == Host)) return false;
    Second->bPlayerUnit = true;
    Host->Party = {Leader, Second};
    ON_SCOPE_EXIT {Host->Party.Reset(); Host->DirectMode = 1; Host->bGamepadPointer = false;};
    const auto HoldUp = [&](int32 Mode, bool bPointer)
    {
        Host->Selected.Reset();
        Host->Selected.Add(Leader);
        Host->DirectMode = Mode;
        Host->bGamepadPointer = bPointer;
        Pad->State.clear();
        Pad->Dispatch(ei::pad::Event{"up", ei::pad::Phase::Hold, ei::pad::Route::Field, Pad->RouteToken});
        return Host->Selected.Num();
    };
    if (bLocal)
    {
        TestEqual(TEXT("tactical view: a held D-pad up selects the party"), HoldUp(1, false), 2);
        TestEqual(TEXT("direct view: a held D-pad up selects the party (before: ignored)"), HoldUp(3, false), 2);
        TestEqual(TEXT("pad pointer: a held D-pad up selects the party (before: ignored)"), HoldUp(1, true), 2);
    }
    return !HasAnyErrors();
}

// CL-433: the direct view's cursor had two copies: the host's TickDirectView showed it for Tab's pointer or the open
// aim wheel (bShowMouseCursor = bDirectPointer || bAimWheelOpen); a guest's TickGuestDirect also for the click that
// closed the wheel while it was held (HUDAimWheelUp: bAimWheelClickHeld), so its cursor stayed, its mouse look paused
// and its view did not turn until the button came up. Godot captures the mouse again as soon as the wheel shuts
// (direct_control.gd:263-264 _capture(can and ... not field()._keyboard_aim); the closing click is spent by the wheel,
// pad_field.gd:872-877, and its release is a captured click, direct_control.gd:287-290). Both seats now run
// FieldDirectCursor, and the click held keeps only its own rule (FieldDirectStrike's: no strike).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneDirectCursorTest, "CursedLands.Coop.Architecture.OneDirectCursor",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneDirectCursorTest::RunTest(const FString& Parameters)
{
    UWorld* World = OnePadGateWorld(*this, OnePadGateGame());
    if (!World) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false); if (GEngine->GetWorldContextFromWorld(World)) GEngine->DestroyWorldContext(World);};
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Coop = World->SpawnActor<AEICoopPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Leader = World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("host, guest and co-op seats and the host's leader"), Host && Guest && Coop && Leader)) return false;
    const auto View = [&](bool bPointer, bool bWheel, bool bClickHeld)
    {
        Host->DirectMode = 3;
        Host->DirectUnit = Leader;
        Host->bDirectPointer = bPointer;
        Guest->GuestDirect.Mode = 3;
        Guest->GuestDirect.Entity = 41;
        Guest->GuestDirect.Pointer = bPointer;
        Coop->GuestDirect.Mode = 3;
        Coop->GuestDirect.Entity = 41;
        Coop->GuestDirect.Pointer = bPointer;
        for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host),
                 static_cast<AEICampaignViewController*>(Guest), static_cast<AEICampaignViewController*>(Coop)})
        {
            Seat->bAimWheelOpen = bWheel;
            Seat->bAimWheelClickHeld = bClickHeld;
        }
    };
    ON_SCOPE_EXIT {View(false, false, false); Host->DirectMode = 1; Host->DirectUnit.Reset();};
    const auto Cursor = [&](const TCHAR* When, bool bShown)
    {
        TestEqual(*FString::Printf(TEXT("host: %s"), When), Host->FieldDirectCursor(), bShown);
        TestEqual(*FString::Printf(TEXT("guest: %s"), When), Guest->FieldDirectCursor(), bShown);
        TestEqual(*FString::Printf(TEXT("co-op seat: %s"), When), Coop->FieldDirectCursor(), bShown);
    };

    View(false, false, false);
    Cursor(TEXT("mouse look: no cursor"), false);
    TestTrue(TEXT("guest: mouse look"), Guest->FieldMouseLook());
    View(false, true, false);
    Cursor(TEXT("the aim wheel up: the cursor"), true);
    // The click that closed the wheel, still held: the look is back (before: a guest's cursor stayed until the release).
    View(false, false, true);
    Cursor(TEXT("the wheel shut by a held click: no cursor (before: a guest's stayed)"), false);
    View(true, false, false);
    Cursor(TEXT("Tab's pointer: the cursor"), true);
    View(true, false, true);
    Cursor(TEXT("Tab's pointer with a held click: the cursor"), true);
    return !HasAnyErrors();
}
#endif
