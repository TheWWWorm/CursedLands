#if WITH_DEV_AUTOMATION_TESTS
#include "EICameraPawn.h"
#include "EICoopHudState.h"
#include "EICoopSessionPlayerController.h"
#include "EIOptions.h"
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
// The isolated two-seat field (as CursedLands.Coop.Architecture.OneDirectStrike): the host's campaign mode, each seat
// viewing through its own camera, the host's leader selected and driven in first person, the guest's hero entity driven.
struct FEIDirectGateSeats
{
    UWorld* World = nullptr;
    AEIPlayGameMode* Mode = nullptr;
    AEIPlayerController* Host = nullptr;
    AEICoopSessionPlayerController* Guest = nullptr;
    AEICameraPawn* HostCam = nullptr;
    AEICameraPawn* GuestCam = nullptr;
    AEIUnit* Leader = nullptr;
};

void DirectGateEnd(FEIDirectGateSeats& S)
{
    if (!S.World) return;
    if (S.Mode) S.Mode->bEscLoading = false;
    S.World->DestroyWorld(false);
    if (GEngine->GetWorldContextFromWorld(S.World)) GEngine->DestroyWorldContext(S.World);
    S.World = nullptr;
}

bool DirectGateSeats(FAutomationTestBase& Test, FEIDirectGateSeats& S)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!Test.TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    S.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!Test.TestNotNull(TEXT("isolated two-seat world"), S.World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(S.World);
    S.World->SetGameInstance(GI);
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!Test.TestTrue(TEXT("native campaign mode installed"), S.World->SetGameMode(URL))) return false;
    S.World->InitializeActorsForPlay(URL);
    S.Mode = S.World->GetAuthGameMode<AEIPlayGameMode>();
    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    S.Host = S.World->SpawnActor<AEIPlayerController>();
    S.HostCam = S.World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    S.Guest = S.World->SpawnActor<AEICoopSessionPlayerController>();
    S.GuestCam = S.World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    S.Leader = S.World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    if (!Test.TestTrue(TEXT("the campaign mode, both seats, their cameras and the host's leader"),
        S.Mode && S.Host && S.HostCam && S.Guest && S.GuestCam && S.Leader)) return false;
    // The isolated world never begins play, so nothing gives the unit its AI: give it as play would.
    if (!S.Leader->GetController()) S.Leader->SpawnDefaultController();
    S.Leader->bPlayerUnit = true;
    S.Host->SetPawn(S.HostCam);
    S.Host->SetViewTarget(S.HostCam);
    S.Guest->SetViewTarget(S.GuestCam);
    return true;
}
}

// The seats' private state, set inside each test (the controllers' friends): the guest's camera, the host's leader
// selected and driven in first person, the guest's hero entity driven, its clock running.
#define EI_DIRECT_GATE_DRIVE(S) \
    (S).Guest->HUDCamera = (S).GuestCam; \
    (S).Host->Selected.Reset();(S).Host->Selected.Add((S).Leader); \
    (S).Host->DirectMode = 3;(S).Host->DirectUnit = (S).Leader; \
    (S).Guest->DirectMode = 3;(S).Guest->GuestDirect.Entity = 41; \
    (S).Guest->GuestState.Clock = 1

// CL-435: direct_control.gd usable()'s field (the session's world, hud.blocks_camera, the window's and a text field's
// focus: direct_control.gd:161-166, 177-180) had two copies under the shared FieldDirectControlAllowed: the host's seat
// asked the pad's gate (FieldPadReady), a guest's only !HUDFieldBlocked, without its camera as the view, the host's
// map or the session's world. A guest struck and interacted before the host's baseline was in or with its camera not
// the view. FieldDirectControlAllowed now asks FieldPadReady itself on every seat.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneDirectFieldGateTest, "CursedLands.Coop.Architecture.OneDirectFieldGate",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneDirectFieldGateTest::RunTest(const FString& Parameters)
{
    FEIDirectGateSeats S;
    ON_SCOPE_EXIT {DirectGateEnd(S);};
    if (!DirectGateSeats(*this, S)) return false;
    EI_DIRECT_GATE_DRIVE(S);
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    AEIUnit* Leader = S.Leader;
    // The view driven, the stick at neutral, nothing picked, no pointer, no wheel, the clock running.
    Host->bDirectWaitNeutral = false;Guest->bDirectWaitNeutral = false;
    Host->bDirectPointer = false;Guest->bDirectPointer = false;
    Host->bAimWheelOpen = false;Guest->bAimWheelOpen = false;
    Host->PendingSpell.Reset();Host->PendingBelt.Reset();Guest->GuestBelt.Reset();
    Leader->bScriptBlocked = false;

    // The field's gate is the pad's on every seat: control goes exactly where the pad's field takes input.
    TestEqual(TEXT("host: direct control where the pad's field takes input"), Host->FieldDirectControlAllowed(), Host->FieldPadReady());
    TestEqual(TEXT("guest: direct control where the pad's field takes input"), Guest->FieldDirectControlAllowed(), Guest->FieldPadReady());

    // A guest outside the session's world (no host baseline): no direct control (before: !HUDFieldBlocked let it).
    TestFalse(TEXT("guest outside the session's world: its field takes no input"), Guest->FieldPadReady());
    TestFalse(TEXT("guest outside the session's world: no direct control (before: allowed)"), Guest->FieldDirectControlAllowed());
    const int32 Cancels = Guest->FieldDirectCancels;
    TestFalse(TEXT("guest outside the session's world: no strike (before: a press struck)"), Guest->FieldDirectStrikeDue(*Leader, true, true));
    TestEqual(TEXT("guest outside the session's world: a buffered strike is dropped"), Guest->FieldDirectCancels, Cancels + 1);
    Guest->GuestBelt = TEXT("potion");
    Guest->FieldDirectInteract();
    TestEqual(TEXT("guest outside the session's world: interact keeps the pick (before: it dropped it)"), Guest->GuestBelt, FString(TEXT("potion")));
    Guest->GuestBelt.Reset();
    // Its camera not the view (a film's, a shot's): refused as the pad's field.
    Guest->SetViewTarget(Leader);
    TestFalse(TEXT("guest: the view elsewhere: no direct control (before: allowed)"), Guest->FieldDirectControlAllowed());
    Guest->SetViewTarget(S.GuestCam);

    // The host's field: an Esc load and the view elsewhere refuse it, as they refuse its pad.
    const bool bLocal = Host->FieldPadReady();
    if (!bLocal) AddWarning(TEXT("the window is not active: the host's field refuses direct input; only the refusals are checked"));
    TestEqual(TEXT("host: direct control on its open field"), Host->FieldDirectControlAllowed(), bLocal);
    TestEqual(TEXT("host: DirectAiming is the shared gate"), Host->DirectAiming(), Host->FieldDirectControlAllowed());
    S.Mode->bEscLoading = true;
    TestFalse(TEXT("host: an Esc load: no direct control"), Host->FieldDirectControlAllowed());
    TestFalse(TEXT("host: an Esc load: DirectAiming refuses"), Host->DirectAiming());
    S.Mode->bEscLoading = false;
    Host->SetViewTarget(Leader);
    TestFalse(TEXT("host: the view elsewhere: no direct control"), Host->FieldDirectControlAllowed());
    Host->SetViewTarget(S.HostCam);
    TestEqual(TEXT("host: back on its field"), Host->FieldDirectControlAllowed(), bLocal);
    return !HasAnyErrors();
}

// CL-436: "the aim wheel is up" had two copies: the host's (SeatAimWheelUp and FieldInputBlocked: the wheel shown) and a
// guest's HUDAimWheelUp, which also counted the click that closed the wheel until its button came up. While that click
// was held a guest's field keys, a Ctrl or Alt spell key's close, its direct posture and interact keys, its right and
// middle presses, its Esc and its camera wheel did nothing; the host's took them. Godot's wheel holds input only while
// it is shown (pad_field.gd:860-880, _input under _keyboard_aim; finish_keyboard_aim on the left press), and usable() and
// can_switch ask f.wheel.visible (direct_control.gd:165, 297). Every seat asks FieldAimWheelUp; the held click keeps only
// its own click (FieldDirectStrike; the release's world click).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneAimWheelUpTest, "CursedLands.Coop.Architecture.OneAimWheelUp",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneAimWheelUpTest::RunTest(const FString& Parameters)
{
    FEIDirectGateSeats S;
    ON_SCOPE_EXIT {DirectGateEnd(S);};
    if (!DirectGateSeats(*this, S)) return false;
    EI_DIRECT_GATE_DRIVE(S);
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    // The tactical view on both seats: the right and middle presses turn the camera.
    Host->DirectMode = 1;Host->DirectUnit.Reset();
    Guest->DirectMode = 1;Guest->GuestDirect.Entity = 0;
    const auto Wheel = [&](bool bOpen, bool bClickHeld)
    {
        for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
        {
            Seat->bAimWheelOpen = bOpen;
            Seat->bAimWheelClickHeld = bClickHeld;
            Seat->FieldPressFrame = 0;
        }
    };
    ON_SCOPE_EXIT {Wheel(false, false);};

    // The click that closed the wheel, still held: the wheel is down on every seat.
    Wheel(false, true);
    TestFalse(TEXT("host: the wheel shut by a held click is not up"), Host->FieldAimWheelUp());
    TestFalse(TEXT("guest: the wheel shut by a held click is not up (before: HUDAimWheelUp counted the click)"), Guest->FieldAimWheelUp());
    TestFalse(TEXT("host: the field keys are not the wheel's"), Host->FieldInputBlocked());
    TestFalse(TEXT("guest: a press is not the wheel's (before: it was)"), Guest->HUDAimWheelTookPress());
    TestTrue(TEXT("host: the mouse can turn the camera after closing the wheel"), Host->FieldTacticalInput(*S.HostCam));
    TestTrue(TEXT("guest: the mouse can turn the camera after closing the wheel"), Guest->FieldTacticalInput(*S.GuestCam));

    // The wheel up: it takes them on every seat.
    Wheel(true, false);
    TestTrue(TEXT("host: the wheel is up"), Host->FieldAimWheelUp());
    TestTrue(TEXT("guest: the wheel is up"), Guest->FieldAimWheelUp());
    TestTrue(TEXT("host: the wheel takes the field keys"), Host->FieldInputBlocked());
    TestTrue(TEXT("guest: the wheel takes a press"), Guest->HUDAimWheelTookPress());
    S.HostCam->SetTurnInput(1.f);
    S.GuestCam->SetTurnInput(1.f);
    TestFalse(TEXT("host: the wheel takes mouse input"), Host->FieldTacticalInput(*S.HostCam));
    TestFalse(TEXT("guest: the wheel takes mouse input"), Guest->FieldTacticalInput(*S.GuestCam));
    TestEqual(TEXT("host: the old turn is released"), S.HostCam->TurnInputNow(), 0.f);
    TestEqual(TEXT("guest: the old turn is released"), S.GuestCam->TurnInputNow(), 0.f);

    // A press the wheel spent this frame (a right press or Esc that closed it) does nothing else on the guest's seat.
    Wheel(false, false);
    Guest->FieldPressFrame = GFrameCounter;
    TestTrue(TEXT("guest: the press that closed the wheel is spent"), Guest->HUDAimWheelTookPress());
    return !HasAnyErrors();
}

// CL-437: whether a chosen direct view holds its leader had two copies: the host's TickDirectView gave the view up, back
// to the tactical camera, whenever DirectUsable refused (a talk, a film, the loading cover, the leave box, an Esc load),
// keeping it only under the journal, the camp and the objectives; a guest's TickGuestDirect kept it while its leader's
// body was drawn (its covering screens take only the control, TickHUD). Godot keeps the view while active() has a
// leader() (direct_control.gd:191-193, on := active(); u := leader()) and usable() gates only the control
// (direct_control.gd:254-269: no capture, _fire off, _neutral, the walk stopped). Both seats now resolve the leader's
// body through FieldDirectBody; the host keeps its view under every refusal with the pointer freed and the input
// waiting for neutral.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneDirectHoldTest, "CursedLands.Coop.Architecture.OneDirectHold",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneDirectHoldTest::RunTest(const FString& Parameters)
{
    FEIDirectGateSeats S;
    ON_SCOPE_EXIT {DirectGateEnd(S);};
    if (!DirectGateSeats(*this, S)) return false;
    EI_DIRECT_GATE_DRIVE(S);
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    AEIUnit* Leader = S.Leader;
    ON_SCOPE_EXIT {Host->DirectMode = 1;Host->DirectUnit.Reset();Host->Selected.Reset();};
    // The view driven is the option's: Auto would want its input's.
    const int32 SavedView = EIOptions::Get("control_mode");
    ON_SCOPE_EXIT {EIOptions::Keep("control_mode", SavedView);};
    EIOptions::Keep("control_mode", 3);

    // Each seat's leader body: the host's selected unit; a guest with no drawn leader has none.
    TestTrue(TEXT("host: the leader's body is its unit"), Host->FieldDirectBody() == Leader);
    TestNull(TEXT("guest without a drawn leader: no body"), Guest->FieldDirectBody());

    // An Esc load refuses usable(): the host's view keeps its leader, the pointer freed, the input waiting for neutral.
    S.Mode->bEscLoading = true;
    TestFalse(TEXT("host: an Esc load refuses direct control"), Host->DirectUsable());
    Host->bDirectWaitNeutral = false;
    Host->bShowMouseCursor = false;
    TestTrue(TEXT("host: the tick keeps a direct view"), Host->TickDirectView(0.0f));
    TestTrue(TEXT("host: an Esc load keeps the view on its leader (before: back to the tactical camera)"), Host->DirectUnit.Get() == Leader);
    TestEqual(TEXT("host: the view stays first person"), Host->DirectMode, 3);
    TestTrue(TEXT("host: the pointer is freed for the screen"), Host->bShowMouseCursor);
    TestTrue(TEXT("host: the input waits for neutral"), Host->bDirectWaitNeutral);
    S.Mode->bEscLoading = false;

    // Without a leader the view lets go on every seat.
    Host->Selected.Reset();
    TestNull(TEXT("host without a leader: no body"), Host->FieldDirectBody());
    Host->TickDirectView(0.0f);
    TestFalse(TEXT("host without a leader: the view lets go"), Host->DirectUnit.IsValid());
    Guest->TickDirectView(0.0f);
    TestEqual(TEXT("guest without a leader: the view lets go"), Guest->GuestDirect.Entity, int64(0));
    return !HasAnyErrors();
}
#endif
