#if WITH_DEV_AUTOMATION_TESTS
#include "EICameraPawn.h"
#include "EICoopSessionPlayerController.h"
#include "EIGamepadSubsystem.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-381: pad_field.gd _process's tactical frame is one function on both seats (FieldPadTacticalStep). The host's
// GamepadStep returned before the right stick's camera with no living leader and skipped the soft-target refresh; the
// guest's GamepadFieldStep turned and zoomed whenever it steered, its refresh gate in the pad's tick. Godot turns and
// zooms the rig whenever the field takes input (pad_field.gd:185-187) and re-chooses the target each 0.12 s, which
// drops it without a leader (_candidates, pad_field.gd:347-351). Nobody is selected on either seat here.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadFieldStepTest, "CursedLands.Coop.Architecture.OnePadFieldStep",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadFieldStepTest::RunTest(const FString& Parameters)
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
    // The host's campaign authority: its field and the states over it (CampaignFieldOpen).
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("native campaign mode installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("the host's campaign mode"), Mode)) return false;

    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>();
    auto* HostCam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    auto* Mark = World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* GuestCam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    auto* Pad = World->GetSubsystem<UEIGamepadSubsystem>();
    if (!TestTrue(TEXT("both seats, their cameras, a unit and the pad"), Host && HostCam && Mark && Guest && GuestCam && Pad)) return false;
    Host->SetPawn(HostCam);
    Guest->HUDCamera = GuestCam;
    // Each seat views through its own camera (the field's view target, CampaignFieldOpen and the guest's FieldReady).
    Host->SetViewTarget(HostCam);
    Guest->SetViewTarget(GuestCam);
    Host->Selected.Reset();
    Host->DirectMode = 1;Guest->DirectMode = 1;

    // Each seat holds a soft target the refresh must drop: no leader, no candidates.
    const auto Hold = [&]
    {
        Host->PadTarget = Host->FieldPadUnit(AEIPlayerController::KeyOf(Mark));
        // No replica stream in this input fixture. Test retention of the stored target across the camera step.
        Guest->PadTarget = Host->PadTarget;
        Guest->PadTarget.Unit = 41;
    };
    Pad->State.config = ei::pad::Config();
    Pad->State.axes[0] = {};Pad->State.axes[1] = {0.8, -0.6};  // the right stick alone: turn right and zoom
    ON_SCOPE_EXIT {Pad->State.axes[0] = Pad->State.axes[1] = {};Pad->Reticle.Reset();Pad->PadTargetDue = 0.0;};
    const float Turn = float(ei::pad::stick(Pad->State.axes[0], Pad->State.axes[1], false, Pad->State.config).x);
    TestTrue(TEXT("the right stick is past its dead zone"), Turn > 0.1f);
    const auto Step = [&](bool bSteer)
    {
        Pad->PadTargetDue = 0.0;Host->FieldPadTacticalStep(*Pad, bSteer, 0.1f);
        Pad->PadTargetDue = 0.0;Guest->FieldPadTacticalStep(*Pad, bSteer, 0.1f);
    };
    const auto SameTurn = [&](const TCHAR* What) { TestEqual(What, GuestCam->TurnInputNow(), HostCam->TurnInputNow()); };
    // No screen over either field: the seats answer alike. An editor window without focus refuses both (LocalUIAvailable).
    const bool bReady = Host->FieldTakesInput();
    TestEqual(TEXT("both seats' fields take the pad alike"), Guest->FieldTakesInput(), bReady);
    if (!bReady) AddWarning(TEXT("the window is not active: the field takes no pad input; only the seats' agreement is checked"));

    Hold();
    const float HostFar = HostCam->GetCameraDistance();
    TestEqual(TEXT("both cameras start alike"), GuestCam->GetCameraDistance(), HostFar);
    Step(true);
    SameTurn(TEXT("no leader: the right stick turns both cameras alike (before: the host's did not turn)"));
    TestEqual(TEXT("no leader: both cameras zoom alike"), GuestCam->GetCameraDistance(), HostCam->GetCameraDistance());
    TestEqual(TEXT("no leader: the refresh runs on both seats alike"), Guest->FieldPadTargetRefreshes, Host->FieldPadTargetRefreshes);
    TestEqual(TEXT("no leader: the soft target goes on both seats alike"), !Guest->PadTarget.Body.IsValid(), !Host->PadTarget.Body.IsValid());
    if (bReady)
    {
        TestEqual(TEXT("no leader: the host's camera turns (pad_field.gd pad_turn)"), HostCam->TurnInputNow(), Turn);
        TestFalse(TEXT("no leader: the host's camera zooms (pad_zoom)"), FMath::IsNearlyEqual(HostCam->GetCameraDistance(), HostFar));
        TestEqual(TEXT("no leader: the host's refresh ran"), Host->FieldPadTargetRefreshes, 1);
        TestTrue(TEXT("no leader: both soft targets dropped (_candidates is empty)"), !Host->PadTarget.Body.IsValid() && !Guest->PadTarget.Body.IsValid());
    }

    // A held spell point keeps each seat's target (no refresh on either); the stick still turns both cameras.
    Hold();
    Pad->Reticle = FVector(1300, -2200, 0);
    Step(true);
    TestEqual(TEXT("a spell point: no refresh on the host"), Host->FieldPadTargetRefreshes, bReady ? 1 : 0);
    TestEqual(TEXT("a spell point: no refresh on the guest"), Guest->FieldPadTargetRefreshes, bReady ? 1 : 0);
    TestTrue(TEXT("a spell point: both targets kept"), Host->PadTarget.Body.IsValid() && Guest->PadTarget.Body.IsValid());
    SameTurn(TEXT("a spell point: both cameras turn alike"));
    Pad->Reticle.Reset();

    // A direct view (the stick steers the body there): no refresh, and the pad's turn let go on both seats.
    Host->DirectMode = 3;Guest->DirectMode = 3;
    Step(true);
    TestEqual(TEXT("a direct view: no refresh on either seat"), Host->FieldPadTargetRefreshes + Guest->FieldPadTargetRefreshes, bReady ? 2 : 0);
    TestTrue(TEXT("a direct view: both cameras let the pad's turn go"), HostCam->TurnInputNow() == 0.0f && GuestCam->TurnInputNow() == 0.0f);
    Host->DirectMode = 1;Guest->DirectMode = 1;
    Step(true);
    SameTurn(TEXT("tactical again: both cameras turn alike"));
    // The pointer shown or the pad not driving (bSteer false): the same release on both seats.
    Step(false);
    TestTrue(TEXT("not steering: both cameras let the pad's turn go"), HostCam->TurnInputNow() == 0.0f && GuestCam->TurnInputNow() == 0.0f);
    TestEqual(TEXT("every refresh alike on both seats"), Guest->FieldPadTargetRefreshes, Host->FieldPadTargetRefreshes);
    TestEqual(TEXT("the refreshes: the two tactical steps without a spell point"), Host->FieldPadTargetRefreshes, bReady ? 2 : 0);

    // The campaign's own states over the field still refuse the host's pad (CampaignFieldOpen, the part of
    // CampaignFieldAvailable that is not the leader; pad_field.gd takes_input refuses under a screen): an Esc load
    // and the game over. They are the authority's facts; a guest meets them as its own screens (the loading cover,
    // the death notice: HUDFieldBlocked).
    for (bool* Flag : {&Mode->bEscLoading, &Mode->bGameOver})
    {
        Pad->PadTargetDue = 0.0;Host->FieldPadTacticalStep(*Pad, true, 0.1f);
        *Flag = true;
        const int32 Before = Host->FieldPadTargetRefreshes;
        TestFalse(TEXT("a campaign state over the field: the host's field refuses the pad"), Host->FieldTakesInput());
        Pad->PadTargetDue = 0.0;Host->FieldPadTacticalStep(*Pad, true, 0.1f);
        TestTrue(TEXT("a campaign state over the field: no turn and no refresh on the host"),
            HostCam->TurnInputNow() == 0.0f && Host->FieldPadTargetRefreshes == Before);
        *Flag = false;
    }

    // CL-497: the movement stick's walk and steer gate is FieldPadSteers on every seat (pad_field.gd _process:
    // takes_input with a leader). A guest outside the session's world (no FieldPadReady) and without a leader neither
    // walks nor steers; before, its direct view steered whenever the pad drove.
    Pad->State.axes[0] = {0, -1};Pad->State.axes[1] = {};
    Guest->DirectMode = 3;Guest->GuestDirect.Entity = 41;
    Guest->bPadSteering = false;
    TestFalse(TEXT("guest: no field and no leader, no pad steer"), Guest->FieldPadSteers(true));
    Guest->GamepadStep(*Pad, 0.1f);
    TestFalse(TEXT("guest: its direct view does not steer outside the field (before: it steered)"), Guest->bPadSteering);
    Host->DirectMode = 3;
    TestFalse(TEXT("host: no leader, no pad steer"), Host->FieldPadSteers(true));
    TestFalse(TEXT("not driving: no pad steer on either seat"), Host->FieldPadSteers(false) || Guest->FieldPadSteers(false));
    Host->GamepadStep(*Pad, 0.1f);
    TestTrue(TEXT("host: no steer, no direct walk input"), Host->PadMoveInput.IsZero());
    // A held first-person look has just switched to shoulder view while input
    // is blocked. The pad must not clamp or turn the saved look before it can steer.
    Host->DirectMode = Guest->DirectMode = 2;
    Host->DirectTilt = Guest->DirectTilt = 70.f;
    Host->GamepadStep(*Pad, .1f);
    Guest->GamepadStep(*Pad, .1f);
    TestEqual(TEXT("blocked host keeps the stored pitch"), Host->DirectTilt, 70.f);
    TestEqual(TEXT("blocked guest keeps the stored pitch"), Guest->DirectTilt, 70.f);
    Guest->GamepadStopSteering();
    Host->DirectMode = 1;Guest->DirectMode = 1;Guest->GuestDirect.Entity = 0;

    // ONE-e3fb252: the stick's walk start centres either seat's camera on the walker, in the modern style with cam_follow
    // on only. Before, the host's camera was locked to the walker and a guest's never moved.
    {
        const int32 OldStyle = EIOptions::Get("camera_style"), OldFollow = EIOptions::Get("cam_follow");
        ON_SCOPE_EXIT {EIOptions::Set("camera_style", OldStyle);EIOptions::Set("cam_follow", OldFollow);};
        const FVector Away(1000, -2000, 300), WalkerAt(1700, -2600, 100);
        for (const int32 Case : {0, 1, 2})  // the original's camera; modern without following; modern with it
        {
            EIOptions::Set("camera_style", Case > 0 ? 1 : 0);
            EIOptions::Set("cam_follow", Case == 1 ? 0 : 1);
            const FVector Expected = Case == 2 ? WalkerAt : Away;
            HostCam->Follow(nullptr);HostCam->SetActorLocation(Away);
            GuestCam->Follow(nullptr);GuestCam->SetActorLocation(Away);
            Host->FieldSteerStart(uint64(Mark->GetUniqueID()) + 100000, &WalkerAt);
            Guest->FieldSteerStart(41, &WalkerAt);
            TestTrue(FString::Printf(TEXT("camera case %d: the host's camera"), Case),
                !HostCam->IsFollowing() && FVector::Dist2D(HostCam->GetActorLocation(), Expected) < 1.0);
            TestTrue(FString::Printf(TEXT("camera case %d: the guest's camera"), Case),
                !GuestCam->IsFollowing() && FVector::Dist2D(GuestCam->GetActorLocation(), Expected) < 1.0);
        }
    }

    return !HasAnyErrors();
}
#endif
