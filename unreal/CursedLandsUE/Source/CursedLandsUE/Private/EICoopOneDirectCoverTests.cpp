#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionIdentity.h"
#include "EICameraPawn.h"
#include "EICoopTestSeat.h"
#include "EICoopReplica.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EICoopHudState.h"
#include "EICoopSessionPlayerController.h"
#include "EIOptions.h"
#include "Misc/FileHelper.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "GameFramework/PlayerInput.h"
#include "InputKeyEventArgs.h"

namespace
{
// The isolated two-seat field (as CursedLands.Coop.Architecture.OneDirectHold): the host's campaign mode, each seat
// viewing through its own camera, the host's leader selected and driven in first person, the guest's hero entity driven.
// A guest's leader replica cannot be drawn here (no client world): its covered path with a body is a pair game run's.
struct FEIDirectCoverSeats
{
    UWorld* World = nullptr;
    AEIPlayGameMode* Mode = nullptr;
    AEIPlayerController* Host = nullptr;
    AEICoopSessionPlayerController* Guest = nullptr;
    AEICameraPawn* HostCam = nullptr;
    AEICameraPawn* GuestCam = nullptr;
    AEIUnit* Leader = nullptr;
};

void DirectCoverEnd(FEIDirectCoverSeats& S)
{
    if (!S.World) return;
    if (S.Mode) S.Mode->bEscLoading = false;
    S.World->DestroyWorld(false);
    if (GEngine->GetWorldContextFromWorld(S.World)) GEngine->DestroyWorldContext(S.World);
    S.World = nullptr;
}

bool DirectCoverSeats(FAutomationTestBase& Test, FEIDirectCoverSeats& S)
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
#define EI_DIRECT_COVER_DRIVE(S) \
    (S).Guest->HUDCamera = (S).GuestCam; \
    (S).Host->Selected.Reset();(S).Host->Selected.Add((S).Leader); \
    (S).Host->DirectMode = 3;(S).Host->DirectUnit = (S).Leader; \
    (S).Guest->DirectMode = 3;(S).Guest->GuestDirect.Entity = 41; \
    (S).Guest->GuestState.Clock = 1

// CL-451: a held direct view whose control usable() refuses had two copies: the host's TickDirectView covered it (no
// capture, the strike dropped, the walk stopped, the stick at neutral) under its own usable view, the objectives and the
// topic picker once the view had taken its leader, and its PlayerTick freed the pointer under the pause; a guest's TickHUD
// did it only under its own screens, stopped no walk, and let TickGuestDirect look and walk outside the session's world,
// under the host's map or with its camera not the view. Godot covers it on `not can` (direct_control.gd:254, 264-269).
// Every seat asks FieldDirectCovered and gives the control up through FieldCoverDirect.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneDirectCoverTest, "CursedLands.Coop.Architecture.OneDirectCover",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneDirectCoverTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    EI_DIRECT_COVER_DRIVE(S);
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    AEIUnit* Leader = S.Leader;
    ON_SCOPE_EXIT {Host->DirectMode = 1;Host->DirectUnit.Reset();Host->Selected.Reset();};
    // The view driven is the option's: Auto would want its input's.
    const int32 SavedView = EIOptions::Get("control_mode");
    ON_SCOPE_EXIT {EIOptions::Keep("control_mode", SavedView);};
    EIOptions::Keep("control_mode", 3);

    // The field's pause is one rule: a guest's is the host's clock.
    Guest->GuestState.Clock = 0;
    TestTrue(TEXT("guest: the host's stopped clock is the field's pause"), Guest->FieldDirectPaused());
    Guest->GuestState.Clock = 1;
    TestFalse(TEXT("guest: the host's running clock"), Guest->FieldDirectPaused());
    TestFalse(TEXT("host: its running world"), Host->FieldDirectPaused());
    // Q-56 (owner: like Godot): the pause keeps a held view on every seat; strikes and uses still wait for the clock.
    Guest->GuestState.Clock = 0;
    TestFalse(TEXT("guest: no strike or use in the pause"), Guest->FieldDirectControlAllowed());
    Guest->GuestState.Clock = 1;

    // An Esc load refuses usable(): the host's held view is covered.
    S.Mode->bEscLoading = true;
    TestTrue(TEXT("host: an Esc load covers the held view"), Host->FieldDirectCovered(Host->FieldDirectBody()));
    // Before the view has taken its leader the cover holds the stick too (not can: _neutral).
    Host->DirectUnit.Reset();
    Host->bDirectWaitNeutral = false;
    Host->PostureHeld = 0.5f;
    Host->bShowMouseCursor = false;
    TestTrue(TEXT("host: the tick keeps the direct view"), Host->TickDirectView(0.0f));
    TestTrue(TEXT("host: the covered view waits for neutral (before: the stick was left as it was)"), Host->bDirectWaitNeutral);
    TestEqual(TEXT("host: the posture's hold ends"), Host->PostureHeld, -1.0f);
    TestTrue(TEXT("host: the pointer is freed for the screen"), Host->bShowMouseCursor);
    TestFalse(TEXT("host: no leader is taken under the cover"), Host->DirectUnit.IsValid());
    // The view that holds its leader keeps it.
    Host->DirectUnit = Leader;
    Host->bDirectWaitNeutral = false;
    TestTrue(TEXT("host: the tick keeps the direct view"), Host->TickDirectView(0.0f));
    TestTrue(TEXT("host: the covered view keeps its leader"), Host->DirectUnit.Get() == Leader);
    TestTrue(TEXT("host: and waits for neutral"), Host->bDirectWaitNeutral);
    // CL-976: a view set in Options, which covers the field, is taken under the cover as on a guest.
    EIOptions::Keep("control_mode", 2);
    Host->ApplyControlMode();
    Host->TickDirectView(0.0f);
    TestEqual(TEXT("host: the Options' view is taken under the cover (before: lost)"), Host->DirectMode, 2);
    EIOptions::Keep("control_mode", 3);
    Host->DirectMode = 3;
    S.Mode->bEscLoading = false;
    // Q-56: the host's paused world keeps its held view and mouse look (before: the pause covered it).
    Host->SetPause(true);
    if (TestTrue(TEXT("host: its world pauses"), Host->FieldDirectPaused()))
    {
        TestFalse(TEXT("host: the pause does not cover the held view (before: it did)"), Host->FieldDirectCovered(Host->FieldDirectBody()));
        TestFalse(TEXT("host: no strike or use in the pause"), Host->FieldDirectControlAllowed());
    }
    Host->SetPause(false);

    // CL-976: one step and one walk. A leader that takes no steering, or a stopped clock, turns the view and walks
    // nowhere; before, only the host asked, and a guest kept ordering the walk.
    {
        const auto Step = [&](AEICampaignViewController& Seat, bool& bWait) {
            ei::direct::ControlInput Stick;
            Stick.forward = 1.0f;
            float Heading = 0.0f, Tilt = 0.0f;
            bWait = false;
            return Seat.FieldDirectStep(Stick, Heading, Tilt, bWait).moving;
        };
        bool bWait = false;
        Guest->GuestState.Clock = 1;
        TestTrue(TEXT("guest: the stick walks"), Step(*Guest, bWait));
        Guest->GuestState.Clock = 0;
        TestFalse(TEXT("guest: not under the host's pause (before: it did)"), Step(*Guest, bWait));
        Guest->GuestState.Clock = 1;
        Host->DirectUnit = Leader;
        TestTrue(TEXT("host: the stick walks"), Step(*Host, bWait));
        Leader->bScriptBlocked = true;
        TestFalse(TEXT("host: not a leader a script holds"), Step(*Host, bWait));
        Leader->bScriptBlocked = false;
        Host->SetPause(true);
        TestFalse(TEXT("host: not under its pause"), Step(*Host, bWait));
        if (auto* AI = Cast<AEIUnitAI>(Leader->GetController()))
        {
            const FRotator Was = Leader->GetActorRotation();
            AI->FaceDirectHeading(Was.Yaw + 90.0f);
            TestTrue(TEXT("no seat turns a hero under the stopped clock (before: a guest did)"), Leader->GetActorRotation().Equals(Was, 0.1f));
        }
        Host->SetPause(false);
    }

    // A guest without its leader drawn holds no view to cover; its covered control is the same function.
    TestNull(TEXT("guest without a drawn leader: no body"), Guest->FieldDirectBody());
    TestFalse(TEXT("guest without a drawn leader: nothing covered"), Guest->FieldDirectCovered(Guest->FieldDirectBody()));
    Guest->bDirectWaitNeutral = false;
    Guest->PostureHeld = 0.5f;
    Guest->bShowMouseCursor = false;
    Guest->FieldCoverDirect();
    TestTrue(TEXT("guest: the covered view waits for neutral"), Guest->bDirectWaitNeutral);
    TestEqual(TEXT("guest: the posture's hold ends"), Guest->PostureHeld, -1.0f);
    TestTrue(TEXT("guest: the pointer is freed"), Guest->bShowMouseCursor);

    // A window focus change can flush input between the key down and up.
    if (auto* AI = Cast<AEIUnitAI>(Leader->GetController()))
    {
        Host->PostureHeld = Guest->PostureHeld = .75f;
        AI->DirectInputs.post({1, 0, 0, -1});
        TestTrue(TEXT("host queues a strike before focus loss"), AI->DirectInputPending());
        Host->FlushPressedKeys();
        Guest->FlushPressedKeys();
        TestFalse(TEXT("host cancels the queued strike on focus loss"), AI->DirectInputPending());
        TestEqual(TEXT("host drops the posture hold on focus loss"), Host->PostureHeld, -1.0f);
        TestEqual(TEXT("guest drops the posture hold on focus loss"), Guest->PostureHeld, -1.0f);
    }

    // The old leader is gone and the next living selection has not arrived yet.
    // Even with no body left to release, neither view can retain an input hold.
    S.Mode->bEscLoading = false;
    Host->Selected.Reset();
    Host->DirectUnit.Reset();
    Guest->GuestDirect.Entity = 0;
    Host->bShowMouseCursor = Guest->bShowMouseCursor = false;
    Host->PostureHeld = Guest->PostureHeld = .75f;
    Host->TickDirectView(0.0f);
    Guest->TickDirectView(0.0f);
    TestTrue(TEXT("host frees the pointer with no remaining leader"), Host->bShowMouseCursor);
    TestTrue(TEXT("guest frees the pointer with no remaining leader"), Guest->bShowMouseCursor);
    TestEqual(TEXT("host drops the posture hold with no leader"), Host->PostureHeld, -1.0f);
    TestEqual(TEXT("guest drops the posture hold with no leader"), Guest->PostureHeld, -1.0f);

    // Real controller lifetime, including a guest whose driver has already gone. Do not
    // let that seat keep a captured viewport, a held leader or a drag on the next map.
    Host->Player = NewObject<ULocalPlayer>(GEngine);
    Guest->Player = NewObject<ULocalPlayer>(GEngine);
    if (!TestTrue(TEXT("each simulated seat owns a local player"), Host->IsLocalController() && Guest->IsLocalController())) return false;
    Host->DispatchBeginPlay();
    Guest->DispatchBeginPlay();
    if (!TestTrue(TEXT("both controllers began"), Host->HasActorBegunPlay() && Guest->HasActorBegunPlay())) return false;
    TestEqual(TEXT("the authority enters field input once at start"), Host->FieldInputModes, 1);
    TestEqual(TEXT("the unadmitted seat cannot take input"), Guest->FieldInputModes, 0);
    EI_DIRECT_COVER_DRIVE(S);
    Host->bDirectCaptured = Guest->bDirectCaptured = true;
    Host->bDirectWalking = Guest->bDirectWalking = true;
    Host->FieldActivateInput(false);
    Guest->FieldActivateInput(false);
    TestEqual(TEXT("a refresh respects host mouse look"), Host->FieldInputModes, 1);
    TestEqual(TEXT("a refresh respects guest mouse look"), Guest->FieldInputModes, 0);
    Host->FieldGesture.active = Guest->FieldGesture.active = true;
    Host->PostureHeld = Guest->PostureHeld = .75f;
    Host->RouteEndPlay(EEndPlayReason::LevelTransition);
    Guest->RouteEndPlay(EEndPlayReason::LevelTransition);
    TestFalse(TEXT("host releases the viewport on travel"), Host->bDirectCaptured);
    TestFalse(TEXT("guest releases the viewport on travel"), Guest->bDirectCaptured);
    TestFalse(TEXT("host disarms its field drag on travel"), Host->FieldGesture.active);
    TestFalse(TEXT("guest disarms its field drag on travel"), Guest->FieldGesture.active);
    TestFalse(TEXT("host releases its leader on travel"), Host->DirectUnit.IsValid() || Host->bDirectWalking);
    TestFalse(TEXT("guest releases its leader on travel"), Guest->GuestDirect.Entity != 0 || Guest->bDirectWalking);
    TestEqual(TEXT("host clears held posture on travel"), Host->PostureHeld, -1.0f);
    TestEqual(TEXT("guest clears held posture on travel"), Guest->PostureHeld, -1.0f);
    return !HasAnyErrors();
}

// CL-336: the direct view's take and release had two copies: the host's TickDirectView and a guest's TickGuestDirect /
// EndGuestDirect. The host's leader switch left the stick unwaited, a guest's dropped the pointer, and the host's way back
// centred on the selected leader. Godot's _process (direct_control.gd:191-224) takes u with _neutral and keeps the
// pointer, and its way back sets the saved pose and centres on _hero, the hero the view held. Every seat runs
// FieldDirectTake and FieldDirectRelease.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneDirectTakeTest, "CursedLands.Coop.Architecture.OneDirectTake",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneDirectTakeTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    Guest->HUDCamera = S.GuestCam;
    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Other = S.World->SpawnActor<AEIUnit>(FVector(3200, -4100, 100), FRotator(0, 75, 0), Spawn);
    if (!TestNotNull(TEXT("a second party unit"), Other)) return false;
    if (!Other->GetController()) Other->SpawnDefaultController();
    Other->bPlayerUnit = true;
    ON_SCOPE_EXIT {Host->DirectMode = 1;Host->DirectUnit.Reset();Host->Selected.Reset();Guest->GuestDirect.Entity = 0;Guest->DirectMode = 1;};
    // The host's leader stays selected: the way back centres on the hero the view held, not on the selection.
    Host->Selected.Reset();Host->Selected.Add(S.Leader);
    struct FSeat
    {
        AEICampaignViewController* Field; AEICameraPawn* Cam; const TCHAR* Name; uint64 First, Second;
        TFunction<bool()> Pointer; TFunction<void(bool)> SetPointer; TFunction<bool()> Neutral; TFunction<void(bool)> SetNeutral;
        TFunction<void(int32)> SetMode; TFunction<float()> Tilt; TFunction<void(float)> SetTilt;
    };
    const FSeat Seats[] = {
        {Host, S.HostCam, TEXT("host"), uint64(S.Leader->GetUniqueID()), uint64(Other->GetUniqueID()),
            [Host] { return Host->bDirectPointer; }, [Host](bool b) { Host->bDirectPointer = b; },
            [Host] { return Host->bDirectWaitNeutral; }, [Host](bool b) { Host->bDirectWaitNeutral = b; },
            [Host](int32 M) { Host->DirectMode = M; },
            [Host] { return Host->DirectTilt; }, [Host](float T) { Host->DirectTilt = T; }},
        {Guest, S.GuestCam, TEXT("guest"), 41, 42,
            [Guest] { return Guest->bDirectPointer; }, [Guest](bool b) { Guest->bDirectPointer = b; },
            [Guest] { return Guest->bDirectWaitNeutral; }, [Guest](bool b) { Guest->bDirectWaitNeutral = b; },
            [Guest](int32 M) { Guest->DirectMode = M; },
            [Guest] { return Guest->DirectTilt; }, [Guest](float T) { Guest->DirectTilt = T; }},
    };
    for (const FSeat& Seat : Seats)
    {
        const FString N = Seat.Name;
        Seat.SetMode(3);
        Seat.Cam->SetPose(FVector(900, -1900, 0), 30.0f, 1500.0f, 10.0f);
        FVector At; float Yaw, Distance, Tilt;
        Seat.Cam->GetPose(At, Yaw, Distance, Tilt);
        AActor* First = S.Leader;
        AActor* Second = Other;
        if (Seat.Field == Guest)
        {
            // Drive the real replicas. The guest used to take the host's actors without checking their identities.
            const auto Stats = S.World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"));
            Guest->ReplicaMap = S.World->SpawnActor<AEIMapActor>();
            Guest->bHeldPresentation = true;
            auto& Client = *Guest->CoopClient;
            Client.Baseline = true;Client.Epoch = 3;Client.LocalPlayer = 1;Client.Owned = 41;
            const auto Show = [&](AEIUnit& U, int64 Entity) -> AActor*
            {
                EICoopTestSeat::Set(S.World, NM_Standalone);
                U.Stats.MaxHP = 30;U.HP = 20;
                auto Meta = EICoopViewWire::Capture(U, Entity, 1);
                Meta.Version = 1;Meta.Owner = 1;Meta.Party = true;Meta.MaxHealth = 30;
                Meta.Look.Prototype = TEXT("Human Hero");Meta.Look.Template = Stats.Figure;Meta.Look.Complexion = Stats.Complexion;
                const auto Motion = EICoopViewWire::CaptureMotion(U, Entity, 1);
                EICoopTestSeat::Set(S.World, NM_Client);
                auto* Replica = S.World->SpawnActor<AEICoopReplica>();
                if (!Replica || !Replica->InitializeReadView(EICoopViewWire::Decode(Meta, 3), Motion, 1)) return nullptr;
                Guest->Replicas.Add(Entity, Replica);
                return Replica;
            };
            First = Show(*S.Leader, 41);
            Second = Show(*Other, 42);
            if (!TestTrue(TEXT("two guest bodies"), First && Second && Guest->HUDSubject(41) == First && Guest->HUDSubject(42) == Second)) return false;
        }
        // The view's first leader keeps the tactical pose.
        Seat.Field->FieldDirectTake(Seat.Cam, First, Seat.Second);
        TestTrue(N + TEXT(": a mismatched body and key cannot take control"),
            !Seat.Field->SeatDirectHeld() && !Seat.Field->DirectPose.bSaved);
        Seat.Field->FieldDirectTake(Seat.Cam, First, Seat.First);
        TestTrue(N + TEXT(": the view holds its leader"), Seat.Field->SeatDirectHeld() == Seat.First);
        if (Seat.Field == Host)
        {
            // Moving the aim-wheel cursor must not send a look to the idle leader. Movement is still available.
            const double Before = S.Leader->GetActorRotation().Yaw;
            Host->DirectHeading = 63.147f;
            Host->bAimWheelOpen = true;
            Host->FieldDirectLegs({}, false, .03f);
            TestTrue(TEXT("the open wheel does not turn the idle host"), FMath::IsNearlyEqual(S.Leader->GetActorRotation().Yaw, Before, .001));
            Host->bAimWheelOpen = false;
            Host->FieldDirectLegs({}, false, .03f);
            TestTrue(TEXT("the returning look keeps local precision"), FMath::IsNearlyEqual(S.Leader->GetActorRotation().Yaw, 63.147, .001));
            ei::direct::ControlFrame Forward;
            Forward.moving = true;
            Forward.x = .6f;
            Forward.y = -.8f;
            Host->FieldDirectLegs(Forward, true, .03f);
            TestTrue(TEXT("the first held actor steers in world space"), S.Leader->IsDirectSteering()
                && S.Leader->DirectSteer.Equals(FVector2D(.6, -.8), .001));
            TestTrue(TEXT("a local move needs no packet timeout"), S.Leader->DirectSteerUntil < 0);
        }
        TestTrue(N + TEXT(": the tactical pose is kept"), Seat.Field->DirectPose.bSaved);
        TestTrue(N + TEXT(": the stick waits for neutral"), Seat.Neutral());
        // The leader switch: the pointer stays, the stick waits again, the kept pose is the tactical one.
        Seat.Cam->SetPose(FVector(-500, 700, 0), 120.0f, 600.0f, -5.0f);
        Seat.SetPointer(true);
        Seat.SetNeutral(false);
        Seat.SetTilt(-31.0f);  // the pitch the player set in the view
        Seat.Field->FieldDirectTake(Seat.Cam, Second, Seat.First);
        TestTrue(N + TEXT(": a stale switch cannot drop the previous leader or reset input"),
            Seat.Field->SeatDirectHeldBody() == First && !Seat.Neutral());
        Seat.Field->FieldDirectTake(Seat.Cam, Second, Seat.Second);
        TestEqual(N + TEXT(": PAR-0aad55f: the switch keeps the player's pitch (before: -7)"), Seat.Tilt(), -31.0f);
        TestTrue(N + TEXT(": the view takes the other leader"), Seat.Field->SeatDirectHeld() == Seat.Second);
        if (Seat.Field == Host)
        {
            const auto* AI = Cast<AEIUnitAI>(S.Leader->GetController());
            TestTrue(TEXT("the former leader stops and returns to its AI"), AI && !AI->bDirectControlled && !S.Leader->IsDirectSteering());
        }
        TestTrue(N + TEXT(": the switch waits for neutral (before: the host's did not)"), Seat.Neutral());
        TestTrue(N + TEXT(": the switch keeps the pointer (before: a guest's dropped it)"), Seat.Pointer());
        // The way back: the tactical view, the kept pose, centred on the hero held.
        Seat.SetMode(1);
        Seat.SetNeutral(false);
        Seat.Field->FieldDirectRelease(Seat.Cam);
        TestTrue(N + TEXT(": nothing held"), Seat.Field->SeatDirectHeld() == 0);
        TestFalse(N + TEXT(": the kept pose is used"), Seat.Field->DirectPose.bSaved);
        TestTrue(N + TEXT(": the stick waits for neutral"), Seat.Neutral());
        FVector BackAt; float BackYaw, BackDistance, BackTilt;
        Seat.Cam->GetPose(BackAt, BackYaw, BackDistance, BackTilt);
        TestEqual(N + TEXT(": the tactical yaw returns"), BackYaw, Yaw);
        TestEqual(N + TEXT(": the tactical distance returns"), BackDistance, Distance);
        TestEqual(N + TEXT(": the tactical tilt returns"), BackTilt, Tilt);
        TestTrue(N + TEXT(": both seats centre on the body held"), FVector2D(BackAt).Equals(FVector2D(Second->GetActorLocation()), 1.0));
    }
    EICoopTestSeat::Set(S.World, NM_Standalone);
    FVector HostAt; float HostYaw, HostDistance, HostTilt;
    S.HostCam->GetPose(HostAt, HostYaw, HostDistance, HostTilt);
    TestTrue(TEXT("host: centred on the hero held (before: on the selected leader)"),
        FVector2D(HostAt).Equals(FVector2D(Other->GetActorLocation()), 1.0));
    return !HasAnyErrors();
}

// CL-334: game.gd _unhandled_input's cancel had the host's PlayerTick copy and a guest's HUDEscape / HUDRightDown with
// their own guards: the host's Esc kept the touch force without aim_press_once and its right press cancelled the picked
// choice in mouse look, where direct.handle_input takes the press (game.gd:810). Every seat runs FieldCancelPress.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneCancelPressTest, "CursedLands.Coop.Architecture.OneCancelPress",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneCancelPressTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    Guest->HUDCamera = S.GuestCam;
    const int32 SavedOnce = EIOptions::Get("aim_press_once");
    ON_SCOPE_EXIT {EIOptions::Keep("aim_press_once", SavedOnce);};
    EIOptions::Keep("aim_press_once", 0);
    ON_SCOPE_EXIT {Host->DirectMode = 1;Host->DirectUnit.Reset();Host->Selected.Reset();Guest->GuestDirect.Entity = 0;};
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const FString N = Seat == Host ? TEXT("host") : TEXT("guest");
        Seat->FieldPressFrame = 0;
        // The touch force (cancel_touch_target), without aim_press_once too.
        Seat->TouchForce = 2;
        TestTrue(N + TEXT(": Esc takes the touch force back"), Seat->FieldCancelPress(true));
        TestEqual(N + TEXT(": no touch force (before: the host's Esc kept it)"), Seat->TouchForce, 0);
        Seat->FieldPressFrame = 0;
        // A picked choice (Follow) is put back by a right press.
        Seat->FieldTargetMode = EIFieldTargetMode::Follow;
        TestTrue(N + TEXT(": the right press puts Follow back"), Seat->FieldCancelPress(false));
        TestTrue(N + TEXT(": Follow ends"), Seat->FieldTargetMode == EIFieldTargetMode::None);
        // The aim wheel's own press does nothing else.
        Seat->FieldTargetMode = EIFieldTargetMode::Follow;
        Seat->FieldPressFrame = GFrameCounter;
        TestTrue(N + TEXT(": the wheel's press is taken"), Seat->FieldCancelPress(false));
        TestTrue(N + TEXT(": and keeps Follow"), Seat->FieldTargetMode == EIFieldTargetMode::Follow);
        Seat->FieldPressFrame = 0;
        // Nothing to cancel: a right press is the seat's (its camera's turn).
        Seat->FieldTargetMode = EIFieldTargetMode::None;
        TestFalse(N + TEXT(": an empty right press is left to the seat"), Seat->FieldCancelPress(false));
    }
    // In a direct view's mouse look the right press is the view's (direct.handle_input), on every seat.
    Host->Selected.Reset();Host->Selected.Add(S.Leader);
    Host->DirectMode = 3;Host->DirectUnit = S.Leader;Host->bDirectPointer = false;
    Guest->DirectMode = 3;Guest->GuestDirect.Entity = 41;Guest->bDirectPointer = false;
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const FString N = Seat == Host ? TEXT("host") : TEXT("guest");
        Seat->FieldPressFrame = 0;
        Seat->FieldTargetMode = EIFieldTargetMode::Follow;
        TestFalse(N + TEXT(": mouse look's right press is the view's"), Seat->FieldCancelPress(false));
        TestTrue(N + TEXT(": Follow stays (before: the host's put it back)"), Seat->FieldTargetMode == EIFieldTargetMode::Follow);
        Seat->FieldTargetMode = EIFieldTargetMode::None;
    }
    return !HasAnyErrors();
}

// CL-335: PartyFaces._gui_input and the spell column's double press had a copy in AEIHUD::ClickHud and one in
// ClickCoopHud. Every seat runs FieldFaceClick and FieldSpellCellClick: an armed choice takes the face (an empty cell
// too), a click selects one's own unit, a second within 0.35 s is the double click, another player's face selects
// nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneFaceClickTest, "CursedLands.Coop.Architecture.OneFaceClick",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneFaceClickTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    ON_SCOPE_EXIT {Host->Selected.Reset();Host->FieldTargetMode = EIFieldTargetMode::None;Guest->FieldTargetMode = EIFieldTargetMode::None;};
    const uint64 LeaderKey = uint64(S.Leader->GetUniqueID());
    // The host's own face: selected, then the double click follows.
    Host->Selected.Reset();
    TestTrue(TEXT("host: an own face is a click"), Host->FieldFaceClick(LeaderKey, S.Leader, true) == EIFaceClick::Click);
    TestTrue(TEXT("host: it selects the unit"), Host->Selected.Num() == 1 && Host->Selected[0].Get() == S.Leader);
    TestTrue(TEXT("host: the second click follows it"), Host->FieldFaceClick(LeaderKey, S.Leader, true) == EIFaceClick::Follow);
    TestEqual(TEXT("host: the double click is spent"), Host->FieldLastFaceTime, -1.0);
    // Another player's face: no selection.
    Host->Selected.Reset();
    TestTrue(TEXT("host: a foreign face is a click"), Host->FieldFaceClick(LeaderKey, S.Leader, false) == EIFaceClick::Click);
    TestEqual(TEXT("host: it selects nothing"), Host->Selected.Num(), 0);
    // PAR-5ed02a7: Shift on an own face or a member key toggles the unit in or out of the selection, as game.exe's
    // ToggleMember (0x6379a0: Shift held toggles chosen[i], else clears all and sets it); without Shift it is selected
    // alone. Before, Shift+face and Shift+member key replaced the selection.
    {
        FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AEIUnit* Mate = S.World->SpawnActor<AEIUnit>(FVector(1300, -2300, 100), FRotator::ZeroRotator, Spawn);
        if (!TestNotNull(TEXT("host: a companion"), Mate)) return false;
        Mate->bPlayerUnit = true;
        for (AEIUnit* U : {S.Leader, Mate}) {U->Stats.MaxHP = 30;U->HP = 20;}
        ON_SCOPE_EXIT {Host->Party.Reset();Host->Selected.Reset();};
        Host->Party.Reset();Host->Party.Add(S.Leader);Host->Party.Add(Mate);
        const uint64 MateKey = uint64(Mate->GetUniqueID());
        const auto Face = [&](bool bAdd) {Host->FieldLastFace = 0;Host->FieldLastFaceTime = -1.0;return Host->FieldFaceClick(MateKey, Mate, true, bAdd);};
        const auto Both = [&] {return Host->Selected.Num() == 2 && Host->Selected.Contains(S.Leader) && Host->Selected.Contains(Mate);};
        const auto Only = [&](AEIUnit* U) {return Host->Selected.Num() == 1 && Host->Selected[0].Get() == U;};
        Host->Selected.Reset();Host->Selected.Add(S.Leader);
        // PAR-67988e6: a face that ends chosen says "Selected" (game.exe 0x638eb0 -> 0x6379a0); before, silent.
        int32 Said = Host->FieldSelectedSaid;
        const int32 Acks = Host->SelectAcks;
        TestTrue(TEXT("host: Shift+face is a click"), Face(true) == EIFaceClick::Click);
        TestTrue(TEXT("host: Shift+face adds the companion"), Both());
        TestEqual(TEXT("host: the added companion says Selected"), Host->FieldSelectedSaid, Said + 1);
        TestEqual(TEXT("host: through the seat's acknowledgement"), Host->SelectAcks, Acks + 1);
        Face(true);
        TestTrue(TEXT("host: Shift+face again takes it out"), Only(S.Leader));
        TestEqual(TEXT("host: one taken out says nothing"), Host->FieldSelectedSaid, Said + 1);
        Face(false);
        TestTrue(TEXT("host: a plain face click selects it alone"), Only(Mate));
        TestEqual(TEXT("host: and it says Selected"), Host->FieldSelectedSaid, Said + 2);
        // PAR-67988e6: the select-all key (single player only) has the first own unit say it.
        if (!EICoopSessionIdentity::MenuSession())
        {
            Said = Host->FieldSelectedSaid;
            Host->SelectAllKey();
            TestTrue(TEXT("host: select all selects both"), Both());
            TestEqual(TEXT("host: select all says Selected once"), Host->FieldSelectedSaid, Said + 1);
        }
        Host->Selected.Reset();Host->Selected.Add(S.Leader);
        Host->SelectMemberKey(1, true);
        TestTrue(TEXT("host: Shift+member key adds the companion"), Both());
        Host->SelectMemberKey(1, true);
        TestTrue(TEXT("host: Shift+member key again takes it out"), Only(S.Leader));
        Host->SelectMemberKey(1, false);
        TestTrue(TEXT("host: a plain member key selects it alone"), Only(Mate));
        Host->FieldLastFace = 0;Host->FieldLastFaceTime = -1.0;
    }
    // AUD-7d3728f (party_faces.gd, TouchInput.enabled): on touch one tap selects an own unit and follows it, and
    // follows another player's unit leaving the selection; the desktop click above only selects.
    {
        ei::enemybars::InputUse* Use = Host->SeatInputUse();
        if (!TestNotNull(TEXT("host: its input record"), Use)) return false;
        const ei::enemybars::InputUse Was = *Use;
        ON_SCOPE_EXIT {*Use = Was;};
        Use->touching(FPlatformTime::Seconds());
        Use->pinnedTouch = true;
        Host->FieldLastFace = 0; Host->FieldLastFaceTime = -1.0;
        Host->Selected.Reset();
        TestTrue(TEXT("host, touch: one tap on an own face follows (before: a click)"), Host->FieldFaceClick(LeaderKey, S.Leader, true) == EIFaceClick::Follow);
        TestTrue(TEXT("host, touch: and selects the unit"), Host->Selected.Num() == 1 && Host->Selected[0].Get() == S.Leader);
        Host->FieldLastFace = 0; Host->FieldLastFaceTime = -1.0;
        Host->Selected.Reset();
        TestTrue(TEXT("host, touch: one tap on a foreign face follows"), Host->FieldFaceClick(LeaderKey, S.Leader, false) == EIFaceClick::Follow);
        TestEqual(TEXT("host, touch: and leaves the selection"), Host->Selected.Num(), 0);
        Host->FieldTargetMode = EIFieldTargetMode::Follow;
        TestTrue(TEXT("host, touch: an armed choice still takes the tap"), Host->FieldFaceClick(LeaderKey, S.Leader, true) == EIFaceClick::Cast);
        Host->FieldTargetMode = EIFieldTargetMode::None;
        Host->FieldLastFace = 0; Host->FieldLastFaceTime = -1.0;
    }
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const FString N = Seat == Host ? TEXT("host") : TEXT("guest");
        Seat->FieldLastFace = 0;Seat->FieldLastFaceTime = -1.0;
        TestTrue(N + TEXT(": an empty cell with nothing armed goes on"), Seat->FieldFaceClick(0, nullptr, false) == EIFaceClick::None);
        // Follow armed: the face is its target, an empty cell too (the click consumed, the choice kept).
        Seat->FieldTargetMode = EIFieldTargetMode::Follow;
        TestTrue(N + TEXT(": Follow takes an empty cell's click"), Seat->FieldFaceClick(0, nullptr, false) == EIFaceClick::Cast);
        TestTrue(N + TEXT(": and stays armed"), Seat->FieldTargetMode == EIFieldTargetMode::Follow);
        Seat->FieldTargetMode = EIFieldTargetMode::None;
        // A guest's foreign face (the guest's replica is not drawn here): two clicks are its double click.
        Seat->FieldFaceClick(77, nullptr, false);
        Seat->FieldFaceClick(77, nullptr, false);
        TestEqual(N + TEXT(": the second press is the double click"), Seat->FieldLastFaceTime, -1.0);
        // The spell column: a second press of the same cell within 0.35 s is the double press.
        Seat->FieldLastSpellCell = -1;
        TestFalse(N + TEXT(": the first press picks"), Seat->FieldSpellCellClick(2));
        TestTrue(N + TEXT(": the second casts at once"), Seat->FieldSpellCellClick(2));
        TestFalse(N + TEXT(": then a press picks again"), Seat->FieldSpellCellClick(2));
        TestFalse(N + TEXT(": another cell picks"), Seat->FieldSpellCellClick(3));
    }
    return !HasAnyErrors();
}

// CL-494: Game._click's release had the host's OnClickEnd and a guest's HUDLeftRelease with HUDForcedClick, each
// ordering the picked choice, the frame, the armed aim and the forced order itself. Every seat runs FieldWorldClick:
// Follow and Use/Steal end on the click whatever it found, a picked spell takes a dragged frame (no selection box)
// and ends, the touch force is a forced click that spends it, and the armed and wheel aims are spent on any click
// but a frame (PAR-6abb653).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneWorldClickTest, "CursedLands.Coop.Architecture.OneWorldClick",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneWorldClickTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    ON_SCOPE_EXIT {Host->FieldTargetMode = EIFieldTargetMode::None;Guest->FieldTargetMode = EIFieldTargetMode::None;
        Host->TouchForce = Guest->TouchForce = 0;Host->PendingSpell.Reset();Guest->GuestBelt.Reset();};
    const FVector2D A(10, 10), B(400, 300);
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const FString N = Seat == Host ? TEXT("host") : TEXT("guest");
        Seat->FieldTargetMode = EIFieldTargetMode::Follow;
        Seat->ArmedAim = 2;Seat->WheelAim = 3;
        Seat->FieldWorldClick(A, A, false, false);
        TestTrue(N + TEXT(": Follow ends on a click on nothing"), Seat->FieldTargetMode == EIFieldTargetMode::None);
        TestEqual(N + TEXT(": the armed aim is spent"), Seat->ArmedAim, -1);
        TestEqual(N + TEXT(": the wheel's aim is spent"), Seat->WheelAim, -1);
        Seat->FieldTargetMode = EIFieldTargetMode::Science;
        Seat->FieldWorldClick(A, B, true, false);
        TestTrue(N + TEXT(": Use/Steal takes a dragged frame and ends"), Seat->FieldTargetMode == EIFieldTargetMode::None);
        // Force move from the touch controls: a forced click with or without a selection, and it is spent.
        Seat->TouchForce = 1;
        Seat->FieldWorldClick(A, A, false, false);
        TestEqual(N + TEXT(": the forced click spends the touch force"), Seat->TouchForce, 0);
        // A frame with the touch force held is the frame's: the force stays for the next click.
        Seat->TouchForce = 1;
        Seat->FieldWorldClick(A, B, true, false);
        TestEqual(N + TEXT(": a frame leaves the touch force"), Seat->TouchForce, 1);
        Seat->TouchForce = 0;
        // PAR-6abb653: a frame leaves the armed and wheel aims for the next world click, which spends them.
        Seat->ArmedAim = 2;Seat->WheelAim = 3;
        Seat->FieldWorldClick(A, B, true, false);
        TestEqual(N + TEXT(": a frame leaves the armed aim (before: dropped)"), Seat->ArmedAim, 2);
        TestEqual(N + TEXT(": a frame leaves the wheel's aim (before: dropped)"), Seat->WheelAim, 3);
        Seat->FieldWorldClick(A, A, false, false);
        TestEqual(N + TEXT(": the next click spends the armed aim"), Seat->ArmedAim, -1);
        TestEqual(N + TEXT(": and the wheel's"), Seat->WheelAim, -1);
    }
    // A picked choice takes the frame and ends: the host's spell, the guest's belt item.
    Host->PendingSpell = TEXT("fireball");
    Host->FieldWorldClick(A, B, true, false);
    TestTrue(TEXT("host: the picked spell takes the frame and ends"), Host->PendingSpell.IsEmpty());
    if (!EICoopTestSeat::PickGuestPotion(*this, *Guest, *S.Leader)) return false;
    ON_SCOPE_EXIT { EICoopTestSeat::Set(S.World, NM_Standalone); };
    Guest->FieldWorldClick(A, B, true, false);
    TestTrue(TEXT("guest: the picked belt item takes the frame and ends"), Guest->GuestBelt.IsEmpty());
    return !HasAnyErrors();
}

// CL-329: hud.blocks_input's screens had a host list (FieldScreenUp) and a guest list (GuestFieldScreenUp,
// SeatKeysBlocked) that differed: the host's lacked the zone objectives and the death notice, a guest's the ending.
// Every seat asks FieldScreenUp over its own screens.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneScreenListTest, "CursedLands.Coop.Architecture.OneScreenList",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneScreenListTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    ON_SCOPE_EXIT {S.Mode->bObjectivesPending = false;S.Mode->EndingStage.Reset();Guest->bGuestObjectivesPending = false;};
    TestFalse(TEXT("host: nothing over the field"), Host->FieldScreenUp());
    TestFalse(TEXT("guest: nothing over the field"), Guest->FieldScreenUp());
    // The zone objectives waiting to show: the field is covered on every seat (before: the host's list lacked them).
    S.Mode->bObjectivesPending = true;
    TestTrue(TEXT("host: the zone objectives cover the field"), Host->FieldScreenUp() && Host->FieldInputBlocked());
    S.Mode->bObjectivesPending = false;
    Guest->bGuestObjectivesPending = true;
    TestTrue(TEXT("guest: its zone objectives cover the field"), Guest->FieldScreenUp() && Guest->FieldInputBlocked());
    Guest->bGuestObjectivesPending = false;
    // The ending's stages cover the host's field.
    S.Mode->EndingStage = TEXT("credits");
    TestTrue(TEXT("host: the ending covers the field"), Host->FieldScreenUp());
    S.Mode->EndingStage.Reset();
    // The open aim wheel blocks the field's input, not its screens.
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        Seat->bAimWheelOpen = true;
        TestTrue(TEXT("the wheel blocks the field's input"), Seat->FieldInputBlocked());
        TestFalse(TEXT("and is no screen"), Seat->FieldScreenUp());
        Seat->bAimWheelOpen = false;
    }
    return !HasAnyErrors();
}

// CL-452: a direct view change had two gates: the host's cycle asked its usable view (bCycle && bUsable, which lets the
// aim wheel through), a guest's key, pad request and option change asked nothing. Godot's switch_view and cycle_view ask
// can_switch (direct_control.gd:293-299, 309-310, 329-330, 345-346), which refuses the shown wheel. Every seat asks
// FieldDirectSwitchReady (FieldControlReady under the running clock).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneDirectSwitchTest, "CursedLands.Coop.Architecture.OneDirectSwitch",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneDirectSwitchTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    EI_DIRECT_COVER_DRIVE(S);
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    const int32 SavedView = EIOptions::Get("control_mode");
    ON_SCOPE_EXIT {EIOptions::Keep("control_mode", SavedView);};
    ON_SCOPE_EXIT {Host->bAimWheelOpen = false;Guest->bAimWheelOpen = false;Host->DirectMode = 1;Host->DirectUnit.Reset();Host->Selected.Reset();};
    EIOptions::Keep("control_mode", 3);

    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
        TestEqual(TEXT("the switch gate is can_switch, which a pause does not refuse (Q-56)"), Seat->FieldDirectSwitchReady(),
            Seat->FieldControlReady());

    // A guest outside the session's world: its tactical request waits.
    TestFalse(TEXT("guest outside the session's world: no view change"), Guest->FieldDirectSwitchReady());
    Guest->SeatPadView(1);
    Guest->TickDirectView(0.0f);
    TestEqual(TEXT("guest: the request waits for can_switch (before: it went through)"), Guest->DirectViewMode(), 3);
    TestEqual(TEXT("guest: the saved view stays (before: tactical was kept)"), EIOptions::Get("control_mode"), 3);

    // The open aim wheel refuses can_switch (wheel.visible) on every seat.
    Host->bAimWheelOpen = true;
    Guest->bAimWheelOpen = true;
    TestFalse(TEXT("host: the wheel up: no view change"), Host->FieldDirectSwitchReady());
    TestFalse(TEXT("guest: the wheel up: no view change"), Guest->FieldDirectSwitchReady());
    if (!Host->FieldPadReady()) AddWarning(TEXT("the window is not active: the host's view is covered; its cycle is not reached"));
    Host->SeatPadView(1);  // the pad's chosen view, switch_view's (Auto's and the option's wants ask nothing)
    Host->TickDirectView(0.0f);
    TestEqual(TEXT("host: the wheel up keeps the view (before: its usable view let the cycle through)"), Host->DirectMode, 3);
    TestEqual(TEXT("host: the saved view stays"), EIOptions::Get("control_mode"), 3);

    // The option's view is active()'s wants (direct_control.gd:146-148): it asks no can_switch on any seat, so it changes
    // under the open wheel too (before: batch 11's gate held a guest's Auto and option view; the host's had held them
    // behind its usable view).
    EIOptions::Keep("control_mode", 2);
    Guest->ApplyControlMode();
    Guest->TickDirectView(0.0f);
    TestEqual(TEXT("guest: the option's view needs no can_switch"), Guest->DirectViewMode(), 2);
    Host->ApplyControlMode();
    Host->TickDirectView(0.0f);
    if (Host->FieldPadReady()) TestEqual(TEXT("host: the option's view needs no can_switch"), Host->DirectMode, 2);
    return !HasAnyErrors();
}

// CL-453: the direct posture, quests and interact keys had two gates: the host's TickDirectView asked its usable view
// with no pointer and no wheel, a guest's TickGuestKeys its own screens and its own world's pause, after returning early
// outside the session's world with the posture's hold kept. Godot's handle_input takes them under `usable() and not
// pointer` (direct_control.gd:363). Every seat asks FieldDirectControlAllowed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneDirectKeysTest, "CursedLands.Coop.Architecture.OneDirectKeys",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneDirectKeysTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    EI_DIRECT_COVER_DRIVE(S);
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    ON_SCOPE_EXIT {Host->bAimWheelOpen = false;Guest->bAimWheelOpen = false;Host->bDirectPointer = false;Guest->bDirectPointer = false;
        Host->DirectMode = 1;Host->DirectUnit.Reset();Host->Selected.Reset();};

    // A guest outside the session's world: its direct keys are refused and the posture's hold ends.
    Guest->PostureHeld = 0.5f;
    TestFalse(TEXT("guest outside the session's world: no direct keys"), Guest->FieldDirectControlAllowed());
    Guest->TickDirectView(0.0f);
    TestEqual(TEXT("guest outside the session's world: the posture's hold ends (before: kept)"), Guest->PostureHeld, -1.0f);

    // The Tab pointer and the open wheel refuse them on every seat; the click that closed the wheel does not.
    Host->bDirectPointer = true;Guest->bDirectPointer = true;
    TestFalse(TEXT("host: the pointer refuses the direct keys"), Host->FieldDirectControlAllowed());
    TestFalse(TEXT("guest: the pointer refuses the direct keys"), Guest->FieldDirectControlAllowed());
    Host->PostureHeld = 0.5f;
    Host->TickDirectView(0.0f);
    TestEqual(TEXT("host: a refused key gate ends the posture's hold"), Host->PostureHeld, -1.0f);
    Host->bDirectPointer = false;Guest->bDirectPointer = false;
    Host->bAimWheelOpen = true;Guest->bAimWheelOpen = true;
    TestFalse(TEXT("host: the wheel up refuses the direct keys"), Host->FieldDirectControlAllowed());
    TestFalse(TEXT("guest: the wheel up refuses the direct keys"), Guest->FieldDirectControlAllowed());
    Host->bAimWheelOpen = false;Guest->bAimWheelOpen = false;
    // The gate as it stands with the wheel shut (its field and its view depend on the window's focus and the direct
    // view's tick above); the held click that closed the wheel changes nothing in it.
    const bool bHostGate = Host->FieldDirectControlAllowed();
    Host->bAimWheelClickHeld = true;
    TestEqual(TEXT("host: the held closing click is no wheel"), Host->FieldDirectControlAllowed(), bHostGate);
    Host->bAimWheelClickHeld = false;

    // CL-499: direct_control.gd "direct_pointer" was two copies, the host's TickDirectView block and the guest's
    // ToggleGuestDirectPointer. Every seat runs FieldDirectTogglePointer: the pointer flips, the posture's hold ends and
    // the stick waits for neutral.
    const auto Pointer = [&](AEICampaignViewController* Seat) { return Seat->HasDirectPointer(); };
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const FString Who = Seat == Host ? TEXT("host") : TEXT("guest");
        Host->bDirectWaitNeutral = false;Guest->bDirectWaitNeutral = false;
        Host->PostureHeld = 0.5f;Guest->PostureHeld = 0.5f;
        const bool bWas = Pointer(Seat);
        const int32 Toggles = Seat->FieldDirectPointerToggles;
        Seat->FieldDirectTogglePointer();
        TestEqual(Who + TEXT(": the toggle flips the pointer"), Pointer(Seat), !bWas);
        TestEqual(Who + TEXT(": through the shared toggle"), Seat->FieldDirectPointerToggles, Toggles + 1);
        TestTrue(Who + TEXT(": the stick waits for neutral"), Seat == Host ? Host->bDirectWaitNeutral : Guest->bDirectWaitNeutral);
        TestEqual(Who + TEXT(": the posture's hold ends"), Seat == Host ? Host->PostureHeld : Guest->PostureHeld, -1.0f);
        Seat->FieldDirectTogglePointer();
        TestEqual(Who + TEXT(": a second toggle hides it again"), Pointer(Seat), bWas);
    }

    // CL-956. A pad press belongs to the direct tick so simultaneous keyboard and pad input can toggle only once.
    Host->DirectMode = Guest->DirectMode = 2;
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const FString Who = Seat == Host ? TEXT("host") : TEXT("guest");
        const int32 Toggles = Seat->FieldDirectPointerToggles;
        Seat->FieldPadAction(TEXT("pointer"), 0, false);
        TestFalse(Who + TEXT(": a queued pad press waits for the direct tick"), Pointer(Seat));
        TestEqual(Who + TEXT(": dispatch leaves the toggle count unchanged"), Seat->FieldDirectPointerToggles, Toggles);
        Seat->FieldDirectPointerTick();
        TestTrue(Who + TEXT(": the direct tick shows the pad pointer"), Pointer(Seat) && Seat->GamepadPointer());
        Seat->FieldDirectPointerTick();
        TestEqual(Who + TEXT(": one pad press toggles exactly once"), Seat->FieldDirectPointerToggles, Toggles + 1);
        Seat->FieldPadAction(TEXT("pointer"), 0, false);
        Seat->FieldDirectPointerTick();
        TestFalse(Who + TEXT(": the second pad tap hides the pointer"), Seat->GamepadPointer());
    }
    // CL-957. Each seat owns its tactical pointer. The direct view reads its own pointer instead.
    Host->DirectMode = Guest->DirectMode = 1;
    Host->FieldPadAction(TEXT("pointer"), 0, false);
    TestTrue(TEXT("host: tactical pointer toggles immediately"), Host->GamepadPointer());
    TestFalse(TEXT("guest: a host tap leaves this pointer off"), Guest->GamepadPointer());
    Guest->FieldPadAction(TEXT("pointer"), 0, false);
    TestTrue(TEXT("guest: tactical pointer toggles immediately"), Guest->GamepadPointer());
    Host->DirectMode = Guest->DirectMode = 3;
    TestFalse(TEXT("host: tactical pointer stays out of first person"), Host->GamepadPointer());
    TestFalse(TEXT("guest: tactical pointer stays out of first person"), Guest->GamepadPointer());
    Host->DirectMode = Guest->DirectMode = 1;
    TestTrue(TEXT("both tactical pointers are retained"), Host->GamepadPointer() && Guest->GamepadPointer());
    Host->FieldPadAction(TEXT("pointer"), 0, false);
    Guest->FieldPadAction(TEXT("pointer"), 0, false);

    // handle_input in a direct view: Tab is the pointer's only while direct_pointer is bound to it. Before, the host
    // took the literal Tab whatever the binding, and a guest only while it drove a unit.
    const ei::options::KeyMap Before = EIOptions::Keys();
    ON_SCOPE_EXIT {EIOptions::Commit(EIOptions::Values(), &Before);};
    const auto BindPointer = [&](const char* Key)
    {
        ei::options::KeyMap Keys = Before;
        Keys[ei::options::layoutAction("direct_pointer", AEIPlayerController::ClassicKeyLayout())] = {Key};
        return EIOptions::Commit(EIOptions::Values(), &Keys);
    };
    const auto PressTab = [](APlayerController* Seat)
    {
        if (!Seat->PlayerInput) Seat->PlayerInput = NewObject<UPlayerInput>(Seat);
        Seat->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Tab, IE_Pressed, 1.0f));
        Seat->PlayerInput->ProcessInputStack({}, 0.0f, false);
    };
    Host->DirectMode = 3;Guest->DirectMode = 3;  // both seats in first person (the tick above may have left it)
    PressTab(Host);
    PressTab(Guest);
    if (!TestTrue(TEXT("Tab is down on both seats"), Host->IsInputKeyDown(EKeys::Tab) && Guest->IsInputKeyDown(EKeys::Tab))) return false;
    if (!TestTrue(TEXT("the pointer key moved to P"), BindPointer("P"))) return false;
    TestFalse(TEXT("host: Tab opens the quests when the pointer is on another key (before: the host took it)"), Host->FieldTabIsPointer());
    TestFalse(TEXT("guest: Tab opens the quests when the pointer is on another key"), Guest->FieldTabIsPointer());
    if (!TestTrue(TEXT("the pointer key back on Tab"), BindPointer("Tab"))) return false;
    // PAR-3b189a7: only while the view can switch (can_switch); the window's focus may refuse it here.
    TestEqual(TEXT("host: a direct view's Tab is the pointer's"), Host->FieldTabIsPointer(), Host->FieldDirectSwitchReady());
    // PAR-3b189a7: with the aim wheel up the view cannot switch: Tab opens the quests (before: swallowed on both seats).
    Host->bAimWheelOpen = Guest->bAimWheelOpen = true;
    TestFalse(TEXT("host: the wheel up: Tab is not the pointer's (before: it was)"), Host->FieldTabIsPointer());
    TestFalse(TEXT("guest: the wheel up: Tab is not the pointer's (before: it was)"), Guest->FieldTabIsPointer());
    Host->bAimWheelOpen = Guest->bAimWheelOpen = false;
    Guest->GuestDirect.Entity = 0;  // the direct view chosen, its leader not taken yet
    Guest->bDirectPointer = true;
    TestTrue(TEXT("guest: a missing body does not change the direct pointer read"), Guest->GamepadPointer());
    Guest->bDirectPointer = false;
    TestEqual(TEXT("guest: a direct view's Tab is the pointer's before it drives, when the view can switch (before: only while driving)"),
        Guest->FieldTabIsPointer(), Guest->FieldDirectSwitchReady());
    // PAR-3b189a7: the pointer on another key (Q) takes that key, not the literal Tab: "obj" on Q stays out.
    for (APlayerController* Seat : {static_cast<APlayerController*>(Host), static_cast<APlayerController*>(Guest)})
    {
        Seat->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Q, IE_Pressed, 1.0f));
        Seat->PlayerInput->ProcessInputStack({}, 0.0f, false);
    }
    if (TestTrue(TEXT("the pointer key moved to Q"), BindPointer("Q")))
    {
        TestEqual(TEXT("host: Q is the pointer's (before: obj ran too)"), Host->FieldTabIsPointer(), Host->FieldDirectSwitchReady());
        TestEqual(TEXT("guest: Q is the pointer's (before: obj ran too)"), Guest->FieldTabIsPointer(), Guest->FieldDirectSwitchReady());
    }
    BindPointer("Tab");
    Host->DirectMode = 1;Guest->DirectMode = 1;
    TestFalse(TEXT("host: the tactical view's Tab opens the quests"), Host->FieldTabIsPointer());
    TestFalse(TEXT("guest: the tactical view's Tab opens the quests"), Guest->FieldTabIsPointer());

    // CL-498: a view change's side effects were two copies (the host's TickDirectView, the guest's TickGuestDirect).
    // Every seat runs FieldDirectViewChange: the pointer hides on any change; the stick waits for neutral only to or
    // from tactical (direct_control.gd _process's active() change), not between the shoulder and first-person views.
    struct FChange { int32 From, To; bool bWaits; };
    for (const FChange C : {FChange{3, 2, false}, FChange{2, 3, false}, FChange{1, 3, true}, FChange{3, 1, true}})
        for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
        {
            const FString Who = FString::Printf(TEXT("%s %d to %d"), Seat == Host ? TEXT("host") : TEXT("guest"), C.From, C.To);
            Host->bDirectPointer = true;Guest->bDirectPointer = true;
            Host->bDirectWaitNeutral = false;Guest->bDirectWaitNeutral = false;
            const int32 Changes = Seat->FieldDirectViewChanges;
            Seat->FieldDirectViewChange(C.From, C.To);
            TestEqual(Who + TEXT(": through the shared change"), Seat->FieldDirectViewChanges, Changes + 1);
            TestFalse(Who + TEXT(": the pointer hides"), Pointer(Seat));
            TestEqual(Who + TEXT(": the stick waits for neutral only to or from tactical (before: a guest always waited)"),
                Seat == Host ? Host->bDirectWaitNeutral : Guest->bDirectWaitNeutral, C.bWaits);
        }
    Host->bDirectPointer = true;
    Host->FieldDirectViewChange(3, 3);
    TestTrue(TEXT("host: the same view changes nothing"), Host->bDirectPointer);
    Host->bDirectPointer = false;Guest->bDirectPointer = false;

    // CL-495: the shoulder view's wheel zoom asks direct_control.gd handle_input's gate (usable() and not pointer) on
    // every seat. A guest outside the session's world (no FieldPadReady) and a pointer refuse it. Before, the guest
    // zoomed whenever it drove a unit without the pointer and its own world was not paused.
    Host->DirectMode = 2;Guest->DirectMode = 2;Guest->GuestDirect.Entity = 41;
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const FString Who = Seat == Host ? TEXT("host") : TEXT("guest");
        AEICameraPawn* Cam = Seat == Host ? S.HostCam : S.GuestCam;
        for (const bool bPointer : {false, true})
        {
            Host->bDirectPointer = bPointer;Guest->bDirectPointer = bPointer;
            const bool bAllowed = Seat->FieldDirectControlAllowed();
            if (bPointer) TestFalse(Who + TEXT(": the pointer refuses direct control"), bAllowed);
            const float Was = Cam->DirectShoulderDistance();
            const float Notch = Was > 300.0f ? 1.0f : -1.0f;
            Seat->FieldCameraWheel(Notch);
            TestEqual(Who + (bPointer ? TEXT(" with the pointer") : TEXT("")) + TEXT(": the wheel zooms exactly when direct control is allowed"),
                Cam->DirectShoulderDistance() != Was, bAllowed);
        }
    }
    TestFalse(TEXT("guest outside the session's world: no direct control, so no zoom"), Guest->FieldDirectControlAllowed());
    Host->bDirectPointer = false;Guest->bDirectPointer = false;

    // CL-496: the tactical camera's gate is camera_rig.gd _input_blocked on every seat (FieldCameraBlocked). The open aim
    // wheel stops it on both; before, a guest panned under it.
    Host->DirectMode = 1;Host->DirectUnit.Reset();Guest->DirectMode = 1;Guest->GuestDirect.Entity = 0;
    Host->bAimWheelOpen = true;Guest->bAimWheelOpen = true;
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const FString Who = Seat == Host ? TEXT("host") : TEXT("guest");
        auto* Camera = Seat == Host ? S.HostCam : S.GuestCam;
        TestTrue(Who + TEXT(": the aim wheel blocks the camera"), Seat->FieldCameraBlocked());
        TestFalse(Who + TEXT(": no tactical input while aiming"), Seat->FieldTacticalInput(*Camera));
        Seat->bAimWheelOpen = false;
        TestEqual(Who + TEXT(": camera keys follow the field gate"), Seat->FieldTacticalInput(*Camera), !Seat->FieldCameraBlocked());
    }

    // CL-500: direct_control.gd focus_portrait and view_target on every seat (FieldDirectFocusPortrait,
    // FieldDirectViewTarget): the pointer shows and the face is watched while it lives, a dead one skipped but kept,
    // the watch gone with the pointer. The guest had made its stick wait for neutral and forgot a face it could not draw.
    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Mate = S.World->SpawnActor<AEIUnit>(FVector(1400, -2300, 100), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("an own party member to watch"), Mate)) return false;
    Mate->bPlayerUnit = true;Mate->Stats.MaxHP = Mate->HP = 50.0f;
    S.Leader->Stats.MaxHP = S.Leader->HP = 50.0f;
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const FString Who = Seat == Host ? TEXT("host") : TEXT("guest");
        Host->DirectMode = 1;Host->DirectUnit.Reset();Guest->DirectMode = 1;Guest->GuestDirect.Entity = 0;
        Host->bDirectPointer = false;Guest->bDirectPointer = false;
        Seat->FieldDirectFocusPortrait(Mate);
        TestFalse(Who + TEXT(": the tactical view watches no face"), Seat->FieldDirectWatch.IsValid() || Pointer(Seat));
        Host->DirectMode = 3;Host->DirectUnit = S.Leader;Guest->DirectMode = 3;Guest->GuestDirect.Entity = 41;
        Host->bDirectWaitNeutral = false;Guest->bDirectWaitNeutral = false;
        Seat->FieldDirectFocusPortrait(Mate);
        TestTrue(Who + TEXT(": a double-clicked face shows the pointer"), Pointer(Seat));
        TestFalse(Who + TEXT(": the stick does not wait for neutral (before: the guest's waited)"),
            Seat == Host ? Host->bDirectWaitNeutral : Guest->bDirectWaitNeutral);
        TestTrue(Who + TEXT(": the living face is viewed"), Seat->FieldDirectViewTarget(S.Leader) == Mate);
        Mate->Kill();
        TestTrue(Who + TEXT(": a dead face gives the view back to the leader"), Seat->FieldDirectViewTarget(S.Leader) == S.Leader);
        TestTrue(Who + TEXT(": and stays watched (before: the guest forgot it)"), Seat->FieldDirectWatch.Get() == Mate);
        Mate->Rise(1.0f);
        Host->bDirectPointer = false;Guest->bDirectPointer = false;
        TestTrue(Who + TEXT(": the pointer away, the leader is viewed"), Seat->FieldDirectViewTarget(S.Leader) == S.Leader);
        TestFalse(Who + TEXT(": and the watch is gone"), Seat->FieldDirectWatch.IsValid());
    }
    Host->DirectMode = 1;Host->DirectUnit.Reset();Guest->DirectMode = 1;Guest->GuestDirect.Entity = 0;
    return !HasAnyErrors();
}

// CL-454: the click that closed the aim wheel had two ends: the host's OnClickEnd took it at the button's release (and a
// click pressed and released in one frame left it set, so the next click's release was eaten), a guest's aim tick when it
// saw the button up and its release never took it. Godot spends the press (pad_field.gd:876), so game.gd never begins the
// click (game.gd:829-844). Every seat's world click takes it (FieldTakeAimWheelClick) and every seat's aim tick ends one
// whose button is up (FieldAimTick).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneAimWheelClickTest, "CursedLands.Coop.Architecture.OneAimWheelClick",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneAimWheelClickTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    EI_DIRECT_COVER_DRIVE(S);
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    ON_SCOPE_EXIT {Host->bAimWheelClickHeld = false;Guest->bAimWheelClickHeld = false;Host->DirectMode = 1;Host->DirectUnit.Reset();Host->Selected.Reset();};

    // The closing click with its button already up (a press and its release in one frame): every seat's aim tick ends it.
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        Seat->bAimWheelOpen = false;
        Seat->bAimWheelClickHeld = true;
        Seat->FieldAimTick(false);
        TestFalse(TEXT("the click that closed the wheel ends with its button (before: the host's waited for a release)"), Seat->bAimWheelClickHeld);
    }

    // The release takes it on every seat, once.
    Host->bAimWheelClickHeld = true;
    TestTrue(TEXT("host: the release takes the closing click"), Host->FieldTakeAimWheelClick());
    TestFalse(TEXT("host: once"), Host->FieldTakeAimWheelClick());
    Guest->bAimWheelClickHeld = true;
    Guest->FieldRelease();
    TestFalse(TEXT("guest: its release takes the closing click (before: its aim tick did later)"), Guest->bAimWheelClickHeld);
    return !HasAnyErrors();
}

// AUD-2f68cbf: Game._unhandled_input asks direct.handle_input first, so direct_tactical, when it can switch, consumes
// its press (direct_control.gd:343-348): the Classic minimap bound to the same key does not also open. Every seat's
// field keys run FieldKeyAction, which asks FieldViewKeyTakes; when the view cannot switch, the key is the field's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneViewKeyTest, "CursedLands.Coop.Architecture.OneViewKey",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneViewKeyTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    EI_DIRECT_COVER_DRIVE(S);
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    Host->DirectMode = 1;Guest->DirectMode = 1;  // Tactical
    ON_SCOPE_EXIT {Host->DirectMode = 1;Host->DirectUnit.Reset();Host->Selected.Reset();};
    // The view key moved onto M, the Classic minimap's key (the binding editor allows the pair).
    const ei::options::KeyMap Before = EIOptions::Keys();
    ON_SCOPE_EXIT {EIOptions::Commit(EIOptions::Values(), &Before);};
    ei::options::KeyMap Shared = Before;
    Shared[ei::options::layoutAction("direct_tactical", AEIPlayerController::ClassicKeyLayout())] = {"M"};
    if (!TestTrue(TEXT("the view key is saved on M"), EIOptions::Commit(EIOptions::Values(), &Shared))) return false;
    if (!TestTrue(TEXT("the minimap is on M"), AEIPlayerController::OptionKeysNow(TEXT("w_minimap")).Contains(EKeys::M))) return false;
    // ApplyKeyBindings' direct keys (it returns before them without an input context, as in this world).
    Host->DirectKeys.Reset();
    for (const ei::options::Action& A : ei::options::actions())
        if (A.group == ei::options::DirectKeysGroup) Host->DirectKeys.Add(UTF8_TO_TCHAR(A.name), AEIPlayerController::DirectBinding(UTF8_TO_TCHAR(A.name)));
    Guest->DirectKeys.Reset();
    Guest->TickDirectView(0.0f);  // the guest's direct keys, read from the same bindings
    const auto Press = [](APlayerController* Seat, const FKey& Key)
    {
        if (!Seat->PlayerInput) Seat->PlayerInput = NewObject<UPlayerInput>(Seat);
        Seat->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1.0f));
        Seat->PlayerInput->ProcessInputStack({}, 0.0f, false);
    };
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const FString Who = Seat == Host ? TEXT("host") : TEXT("guest");
        TestFalse(Who + TEXT(": no press, the minimap key is the field's"), Seat->FieldViewKeyTakes(TEXT("w_minimap")));
        Press(Seat, EKeys::M);
        TestTrue(Who + TEXT(": M is the seat's view key, pressed"), Seat->SeatDirectKeyPressed(TEXT("direct_tactical")));
        // One rule: the view key takes the press exactly when it can switch (a guest outside the session's world cannot).
        TestEqual(Who + TEXT(": the view key takes M when it can switch"), Seat->FieldViewKeyTakes(TEXT("w_minimap")),
            Seat->FieldDirectSwitchReady());
        TestFalse(Who + TEXT(": a key on another key stays the field's"), Seat->FieldViewKeyTakes(TEXT("journal")));
        const int32 Taken = Seat->FieldKeysTakenByView;
        Seat->FieldKeyAction(TEXT("w_minimap"));
        TestEqual(Who + TEXT(": the field key ran or was taken by the same rule"), Seat->FieldKeysTakenByView - Taken,
            Seat->FieldDirectSwitchReady() ? 1 : 0);
    }
    if (!Host->FieldDirectSwitchReady()) AddWarning(TEXT("the host cannot switch here (window focus): its taking was not reached"));
    else TestTrue(TEXT("the host's view key took the minimap's press (before: both ran)"), Host->FieldKeysTakenByView == 1);
    return !HasAnyErrors();
}

namespace EIOptions { extern bool GWriteFailsForTest; }

// CL-464: switch_view and cycle_view save the chosen view as control_mode through _set_view_mode (direct_control.gd:
// 302-340); active()'s wants (Auto following the input in use, the option's view: direct_control.gd:138-148) save
// nothing. The host's TickDirectView saved for a chosen view or outside Auto, a guest's TickGuestDirect on every
// request. Both seats choose through FieldChooseView.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneViewSaveTest, "CursedLands.Coop.Architecture.OneViewSave",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneViewSaveTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    EI_DIRECT_COVER_DRIVE(S);
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    const int32 SavedView = EIOptions::Get("control_mode");
    const int32 SavedHints = EIOptions::Get("direct_hints");
    ON_SCOPE_EXIT {EIOptions::Keep("direct_hints", SavedHints); EIOptions::Keep("control_mode", SavedView);};
    ON_SCOPE_EXIT {Host->DirectMode = 1;Host->DirectUnit.Reset();Host->Selected.Reset();};
    // CL-1006: a live guide preview is independent of the chosen camera preference.
    TestTrue(TEXT("save the full control guide"), EIOptions::Keep("direct_hints", 2));
    TestTrue(TEXT("preview the compact guide"), EIOptions::Set("direct_hints", 1));
    TestTrue(TEXT("save Auto"), EIOptions::Keep("control_mode", 0));
    auto CheckProfile = [&](const TCHAR* Who, int32 View)
    {
        FString Text;
        if (!TestTrue(TEXT("read the actual preferences"), FFileHelper::LoadFileToString(Text, *EIOptions::Path()))) return;
        const auto Saved = ei::options::parse(TCHAR_TO_UTF8(*Text), {});
        TestTrue(FString(Who) + TEXT(": the camera choice reached disk"), Saved.count("control_mode") && Saved.at("control_mode") == View);
        TestTrue(FString(Who) + TEXT(": the guide on disk stayed full"), Saved.count("direct_hints") && Saved.at("direct_hints") == 2);
        TestEqual(FString(Who) + TEXT(": the live guide stayed compact"), EIOptions::Get("direct_hints"), 1);
    };
    CheckProfile(TEXT("Auto"), 0);
    {
        TGuardValue<bool> WriteFails(EIOptions::GWriteFailsForTest, true);
        TestFalse(TEXT("a refused write is reported"), EIOptions::Keep("control_mode", 2));
    }
    TestEqual(TEXT("a refused write leaves Auto active"), EIOptions::Get("control_mode"), 0);
    CheckProfile(TEXT("refusal"), 0);
    EIOptions::Keep("control_mode", 0);

    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const TCHAR* Name = Seat == Host ? TEXT("host") : TEXT("guest");
        const auto Say = [Name](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Name, What); };
        TestEqual(*Say(TEXT("no key and no chosen view choose nothing")), Seat->FieldChooseView(2, -1, false), 0);
        TestEqual(*Say(TEXT("and Auto stays")), EIOptions::Get("control_mode"), 0);
        if (!Seat->FieldDirectSwitchReady())
        {
            TestEqual(*Say(TEXT("can_switch refused: the pad's view and the key choose nothing")), Seat->FieldChooseView(2, 3, true), 0);
            TestEqual(*Say(TEXT("and save nothing")), EIOptions::Get("control_mode"), 0);
            continue;
        }
        {
            TGuardValue<bool> WriteFails(EIOptions::GWriteFailsForTest, true);
            TestEqual(*Say(TEXT("a refused pad write cannot enter first person")), Seat->FieldChooseView(2, 3, false), 0);
            TestEqual(*Say(TEXT("a refused key write cannot change the camera")), Seat->FieldChooseView(1, -1, true), 0);
            CheckProfile(Name, 0);
        }
        TestEqual(*Say(TEXT("the pad's chosen view")), Seat->FieldChooseView(2, 3, false), 3);
        TestEqual(*Say(TEXT("is saved: a chosen view leaves Auto")), EIOptions::Get("control_mode"), 3);
        CheckProfile(Name, 3);
        EIOptions::Keep("control_mode", 0);
        TestEqual(*Say(TEXT("the key cycles from the view")), Seat->FieldChooseView(3, -1, true), 1);
        TestEqual(*Say(TEXT("and saves it")), EIOptions::Get("control_mode"), 1);
        EIOptions::Keep("control_mode", 0);
    }

    // A rejected choice must not suppress Auto for a frame. Use a cover on the host
    // and a guest outside the session world, both with a stale first-person view.
    S.Mode->bEscLoading = true;
    TestFalse(TEXT("host under a cover: no view change"), Host->FieldDirectSwitchReady());
    Host->SeatPadView(3);
    Host->TickDirectView(0.0f);
    TestEqual(TEXT("host: a refused chosen view saves nothing"), EIOptions::Get("control_mode"), 0);
    TestEqual(TEXT("host: its view is Auto's want"), Host->DirectViewMode(), Host->FieldViewFor(0));
    S.Mode->bEscLoading = false;
    TestFalse(TEXT("guest outside the session's world: no view change"), Guest->FieldDirectSwitchReady());
    Guest->SeatPadView(3);
    Guest->TickDirectView(0.0f);
    TestEqual(TEXT("guest: a refused chosen view saves nothing"), EIOptions::Get("control_mode"), 0);
    TestEqual(TEXT("guest: its view is Auto's want"), Guest->DirectViewMode(), Guest->FieldViewFor(0));
    // The host's Auto want (no chosen view) takes its view and keeps Auto.
    Host->DirectMode = 1;
    Host->DirectUnit.Reset();
    Host->PadViewRequest = 2;
    Host->bPadViewChosen = false;
    Host->TickDirectView(0.0f);
    TestEqual(TEXT("host: Auto's want takes the view"), Host->DirectMode, 2);
    TestEqual(TEXT("host: and keeps Auto"), EIOptions::Get("control_mode"), 0);
    return !HasAnyErrors();
}

// CL-465: game.gd _unhandled_input's left button (game.gd:809-834) is not the field's while direct.handle_input takes it
// (the direct view's control usable() without the pointer, direct_control.gd:363-369), the aim wheel spends the press
// that closes it (pad_field.gd:872-877) or hud.blocks_input refuses it. The host's OnClickStart asked DirectAiming and
// FieldInputBlocked, not the held closing click; a guest's HUDLeftClick asked its leader driven without the pointer
// (HUDMouseLooks: a covered view whose cursor was shown clicked nothing), HUDClicksBlocked and HUDClickTaken. Every
// seat's press, release and held gesture ask FieldClickRefused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneClickRefusedTest, "CursedLands.Coop.Architecture.OneClickRefused",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneClickRefusedTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    EI_DIRECT_COVER_DRIVE(S);
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    ON_SCOPE_EXIT {Host->bAimWheelOpen = false;Guest->bAimWheelOpen = false;Host->bAimWheelClickHeld = false;Guest->bAimWheelClickHeld = false;
        Host->PlacedCursor.Reset();Host->FieldGesture.cancel();Host->DirectMode = 1;Host->DirectUnit.Reset();Host->Selected.Reset();};
    const TArray<AEICampaignViewController*> Seats{Host, Guest};

    // The direct view takes the press as its control does on every seat. Outside the session's world a guest's
    // control is refused, so its press goes on as the host's would.
    for (AEICampaignViewController* Seat : Seats)
        TestEqual(TEXT("the direct view takes the press as its control does"), Seat->FieldClickRefused(), Seat->FieldDirectControlAllowed());
    TestTrue(TEXT("guest: its leader is driven without the pointer"), Guest->FieldMouseLook());
    TestFalse(TEXT("guest: its refused control passes the press on (before: HUDMouseLooks held it)"), Guest->FieldClickRefused());

    // The tactical views: the wheel takes the press, shown or with its closing click held, on every seat.
    Host->DirectMode = 1;
    Host->DirectUnit.Reset();
    Guest->DirectMode = 1;
    Guest->GuestDirect.Entity = 0;
    for (AEICampaignViewController* Seat : Seats)
    {
        const TCHAR* Name = Seat == Host ? TEXT("host") : TEXT("guest");
        const auto Say = [Name](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Name, What); };
        TestFalse(*Say(TEXT("a tactical press is the field's")), Seat->FieldClickRefused());
        Seat->bAimWheelOpen = true;
        TestTrue(*Say(TEXT("the shown wheel takes the press")), Seat->FieldClickRefused());
        Seat->bAimWheelOpen = false;
        Seat->bAimWheelClickHeld = true;
        TestTrue(*Say(TEXT("the click that closed the wheel is spent")), Seat->FieldClickRefused());
        Seat->bAimWheelClickHeld = false;
    }

    // The host's press: with the closing click held it begins no field click; a free press begins one.
    Host->PlacedCursor = FVector2D(200.0, 150.0);
    Host->bAimWheelClickHeld = true;
    Host->FieldPress();
    TestFalse(TEXT("host: the held closing click begins no field click (before: it began one)"), Host->FieldGesture.active);
    Host->bAimWheelClickHeld = false;
    Host->FieldPress();
    TestTrue(TEXT("host: a free press begins the field's click"), Host->FieldGesture.active);
    return !HasAnyErrors();
}

// CL-502: direct_control.gd steer() and the pad walk's start gave the other selected units one follow order to the
// leader in two copies: the host's EIDirectControl and EIGamepadController looped IssueFollowOrder, a guest's
// EICoopGuestDirect and EICoopGuestPad sent FormationFollow. Every seat now calls FieldSteerStart, each sending the
// order through SeatFollowLeader (the host's order, a guest's FormationFollow command).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneSteerStartTest, "CursedLands.Coop.Architecture.OneSteerStart",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneSteerStartTest::RunTest(const FString& Parameters)
{
    FEIDirectCoverSeats S;
    ON_SCOPE_EXIT {DirectCoverEnd(S);};
    if (!DirectCoverSeats(*this, S)) return false;
    AEIPlayerController* Host = S.Host;
    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Follower = S.World->SpawnActor<AEIUnit>(FVector(1400, -2300, 100), FRotator::ZeroRotator, Spawn);
    AEIUnit* Stray = S.World->SpawnActor<AEIUnit>(FVector(1600, -2300, 100), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("the follower and an unselected unit"), Follower && Stray)) return false;
    for (AEIUnit* U : {S.Leader, Follower, Stray})
    {
        if (!U->GetController()) U->SpawnDefaultController();
        U->bPlayerUnit = true;U->Prototype = TEXT("Human Hero");U->Stats.MaxHP = 50;U->HP = 50;
    }
    AEIUnitAI* FollowerAI = Cast<AEIUnitAI>(Follower->GetController());
    AEIUnitAI* StrayAI = Cast<AEIUnitAI>(Stray->GetController());
    AEIUnitAI* LeaderAI = Cast<AEIUnitAI>(S.Leader->GetController());
    if (!TestTrue(TEXT("every unit's AI"), FollowerAI && StrayAI && LeaderAI)) return false;
    Host->Party = {S.Leader, Follower, Stray};
    Host->Selected = {S.Leader, Follower};
    TestFalse(TEXT("nobody follows before the steering starts"), FollowerAI->FollowsPartyLeader());
    Host->FieldDirectTake(S.HostCam, S.Leader, uint64(S.Leader->GetUniqueID()));
    ei::direct::ControlFrame Forward;
    Forward.x = 1.f;
    Forward.moving = true;
    Host->FieldDirectLegs(Forward, false, .03f);
    TestTrue(TEXT("host: the selected unit follows the steered leader"), FollowerAI->PartyLeaderUnit() == S.Leader);
    TestFalse(TEXT("host: the leader does not follow itself"), LeaderAI->FollowsPartyLeader());
    TestFalse(TEXT("host: an unselected unit keeps its own order"), StrayAI->FollowsPartyLeader());
    const int32 FirstWalk = Host->FieldFollowOrders;
    TestEqual(TEXT("one follow at the start of the walk"), FirstWalk, 1);
    // Stopping the physical body between samples need not mean the player released the stick.
    S.Leader->StopDirectSteering();
    Host->FieldDirectLegs(Forward, true, .03f);
    TestTrue(TEXT("body resumes steering"), S.Leader->IsDirectSteering());
    TestEqual(TEXT("a held walk cannot issue follow twice after the body stops"), Host->FieldFollowOrders, FirstWalk);
    Host->FieldDirectLegs({}, false, .03f);
    Host->FieldDirectLegs(Forward, false, .03f);
    TestEqual(TEXT("releasing and starting again issues a second follow"), Host->FieldFollowOrders, FirstWalk + 1);
    Host->FieldDirectRelease(S.HostCam);
    // A leader that is not the seat's own unit gives no order.
    Host->Selected = {Stray};
    Host->FieldSteerStart(uint64(Stray->GetUniqueID()) + 100000);
    TestFalse(TEXT("host: an unknown leader orders nothing"), StrayAI->FollowsPartyLeader());
    Stray->bPlayerUnit = false;
    Host->FieldSteerStart(uint64(S.Leader->GetUniqueID()));
    TestFalse(TEXT("host: a released unit cannot join a formation"), StrayAI->FollowsPartyLeader());
    Stray->bPlayerUnit = true;
    Host->FieldSteerStart(uint64(S.Leader->GetUniqueID()));
    TestTrue(TEXT("host: control restores the formation order"), StrayAI->PartyLeaderUnit() == S.Leader);
    // A guest seat reaches the same function; its primitive is the FormationFollow command (no views here: none sent).
    S.Guest->FieldFollowOrders = 0;
    S.Guest->FieldSteerStart(41);
    TestEqual(TEXT("guest: no order without the leader's view"), S.Guest->FieldFollowOrders, 0);
    return !HasAnyErrors();
}
#endif
