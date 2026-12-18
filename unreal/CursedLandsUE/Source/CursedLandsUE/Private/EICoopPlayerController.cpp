#include "EICoopPlayerController.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EIMusicSubsystem.h"
#include "EIWindSubsystem.h"
#include "EICoopSessionIdentity.h"
#include "EITravelMap.h"
#include "EICoopGameMode.h"
#include "EICoopReplica.h"
#include "EISeveredLimb.h"
#include "EILever.h"
#include "EIQuestBird.h"
#include "EICoopViewWire.h"
#include "EICoopInternal.h"
#include "EIGameData.h"
#include "EIWorldPresentation.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIScriptSubsystem.h"
#include "EIHostilitySubsystem.h"
#include "EITraps.h"
#include "EISpells.h"
#include "EIPlayGameState.h"
#include "Components/SceneComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Camera/CameraComponent.h"
#include "Subsystems/WorldSubsystem.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include <map>

#include "EICoopState.h"
#include "EICoopHudState.h"
#include "EIHUD.h"
#include "EICameraPawn.h"

DEFINE_LOG_CATEGORY_STATIC(LogEICoopProbeCamera, Log, All);

namespace
{
// CL-939. In the legacy probe both seats follow their own party member
// with one lens and offset. The initial baseline can precede the body.
void ProbeCamera(AEICoopPlayerController& PC, TObjectPtr<ACameraActor>& Camera, TOptional<FVector> Feet = {})
{
    if (PC.HUDCameraPawn()) return;
    if (!Camera)
    {
        Camera = PC.GetWorld()->SpawnActor<ACameraActor>();
        if (!Camera) return;
        Camera->GetCameraComponent()->SetFieldOfView(55);
    }
    // A late spectator transition can replace the baseline view. Keep it
    // on the followed unit until the HUD takes control.
    if (PC.GetViewTarget() != Camera.Get()) PC.SetViewTarget(Camera);
    if (!Feet.IsSet()) return;

    const FVector At = Feet.GetValue();
    Camera->SetActorLocation(At + FVector(-1200, -1400, 1800));
    Camera->SetActorRotation((At - Camera->GetActorLocation()).Rotation());
    if (UE_LOG_ACTIVE(LogEICoopProbeCamera, Verbose))
    {
        const FVector Offset = Camera->GetActorLocation() - At;
        UE_LOG(LogEICoopProbeCamera, Verbose, TEXT("probe view %d %.2f %.2f %.2f %.2f %.6f"),
            int32(PC.GetViewTarget() == Camera.Get()), Camera->GetCameraComponent()->FieldOfView,
            Offset.X, Offset.Y, Offset.Z, FVector::DotProduct(Camera->GetActorForwardVector(), -Offset.GetSafeNormal()));
    }
}
}

AEICoopPlayerController::AEICoopPlayerController()
{
    PrimaryActorTick.bCanEverTick = true;
    CoopClient = MakeShared<FEICoopClientState>();
    CoopHUD = MakeShared<FEICoopHudState>();
}
void AEICoopPlayerController::ConfigureClientDiagnostics(const TCHAR *CommandLine)
{
    auto &S = *CoopClient;
    if (S.Result.IsEmpty())
        FParse::Value(CommandLine, TEXT("EICoopResult="), S.Result);
    S.Probe |= FParse::Param(CommandLine, TEXT("EICoopProbe"));
    S.Combat |= FParse::Param(CommandLine, TEXT("EICoopCombatProbe"));
}
void AEICoopPlayerController::InitializeReplicaClient()
{
    auto &S = *CoopClient;
    if (S.Finished || S.InitPhase != EEICoopClientPhase::AwaitingBeginPlay)
        return;
    ConfigureClientDiagnostics(FCommandLine::Get());
    S.InitPhase = EEICoopClientPhase::LoadingManifest;

    S.Manifest = EICoopBridge::Manifest(this, S.Error);
    S.ManifestReady = S.Error.IsEmpty() && S.Manifest.Protocol > 0 && !S.Manifest.Campaign.IsEmpty() &&
                      !S.Manifest.Content.IsEmpty() && !S.Manifest.Rules.IsEmpty();
    if (!S.ManifestReady && S.Error.IsEmpty())
        S.Error = TEXT("client_manifest_incomplete");
    S.InitPhase = S.ManifestReady ? EEICoopClientPhase::ReadyForHello : EEICoopClientPhase::Failed;
}
bool AEICoopPlayerController::TrySendHello()
{
    auto &S = *CoopClient;
    if (!S.ManifestReady || S.InitPhase != EEICoopClientPhase::ReadyForHello || S.Finished || S.Baseline ||
        S.Age < S.NextHello)
        return false;
    S.NextHello = S.Age + 1;
    ++S.HelloAttempts;
    ServerHello(S.Manifest);
    return true;
}
void AEICoopPlayerController::BeginPlay()
{
    Super::BeginPlay();
    if (IsLegacyCoopLane() && GetNetMode() == NM_Client)
        InitializeReplicaClient();
}
void AEICoopPlayerController::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    // CL-939. Exercise the legacy fallback for a full probe on both seats.
    // Normally the HUD takes over as soon as its selection is available.
    const bool bProbeCamera = IsLegacyCoopLane() && FParse::Param(FCommandLine::Get(), TEXT("EICoopProbeCamera"));
    if (IsLocalController() && !bProbeCamera) TickHUD(DeltaSeconds);
    if (CoopClient->Baseline && CoopClient->OwnedMotionFrames)
        if (const auto Replica=Replicas.FindRef(CoopClient->Owned))
        {
            CoopClient->LastOwnedPresentedFeet=Replica->GetActorLocation();
            if (!Replica->IsActorTickEnabled())
                CoopClient->OwnedPoseMismatch=FMath::Max(CoopClient->OwnedPoseMismatch,
                    float(FVector::Dist(CoopClient->LastOwnedWireFeet,Replica->GetActorLocation())));
        }
    if(!IsLegacyCoopLane())return;
    if (GetNetMode() != NM_Client)
    {
        if (IsLocalController() && (bProbeCamera || FParse::Param(FCommandLine::Get(), TEXT("EICoopCombatProbe"))))
            if (auto Mode = GetWorld()->GetAuthGameMode<AEICoopGameMode>(); Mode && !Mode->Party.IsEmpty())
                // Authority resolves the local subject from the party.
                ProbeCamera(*this, ReplicaCamera, Mode->Party[0]->FeetLocation());
        return;
    }
    TickReplicaClient(DeltaSeconds);
}
void AEICoopPlayerController::TickReplicaClient(float DeltaSeconds)
{
    ConfigureClientDiagnostics(FCommandLine::Get());
    auto &S = *CoopClient;
    S.Age += DeltaSeconds;
    S.PhaseAge += DeltaSeconds;
    if (S.Finished)
        return;

    int Units = 0, Ai = 0;
    for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
        ++Units;
    for (TActorIterator<AEIUnitAI> It(GetWorld()); It; ++It)
        ++Ai;
    if (Units || Ai || GetWorld()->GetAuthGameMode())
        ++S.NoSimulationViolations;
    if (S.SimCaptured)
    {
        const auto Script = UEIScriptSubsystem::Get(this);
        const auto Hostility = UEIHostilitySubsystem::Get(this);
        const auto Traps = UEITrapSubsystem::Get(this);
        const auto Spells = UEISpellSubsystem::Get(this);
        const auto Economy = GetWorld()->GetGameState<AEIPlayGameState>();
        if ((Script && Script->Ticks != S.ScriptBase) || (Hostility && Hostility->LogicTicks != S.HostilityBase) ||
            (Traps && Traps->Ticks != S.TrapsBase) || (Spells && Spells->Applied != S.SpellsBase) ||
            (Economy && Economy->BagRecharges != S.EconomyBase))
            ++S.NoSimulationViolations;
    }
    if (!S.Error.IsEmpty() || S.Age > 160)
    {
        WriteClientResult(S.Error.IsEmpty() ? TEXT("client_timeout") : S.Error);
        FPlatformMisc::RequestExitWithStatus(false, 3);
        return;
    }
    TrySendHello();
    if (S.Probe)
    {
        if (S.Combat)
            CombatProbeTick(DeltaSeconds);
        else
            ProbeTick(DeltaSeconds);
    }
    if (S.Probe && S.Baseline && !S.Result.IsEmpty() && S.Age >= S.NextClientDiagnostic)
    {
        S.NextClientDiagnostic = S.Age + 1;
        auto Progress = MakeShared<FJsonObject>();
        AppendClientLiveDiagnostics(Progress);
        FString Text;
        FJsonSerializer::Serialize(Progress, TJsonWriterFactory<>::Create(&Text));
        FFileHelper::SaveStringToFile(Text, *(S.Result + TEXT(".progress.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }
    // The guest resolves the same subject from the received owner id.
    if (auto Own = Replicas.FindRef(S.Owned); Own && ReplicaCamera)
        ProbeCamera(*this, ReplicaCamera, Own->GetActorLocation());
}
void AEICoopPlayerController::ServerHello_Implementation(const FEICoopManifest &Manifest)
{
    if (auto Mode = GetWorld()->GetAuthGameMode<AEICoopGameMode>())
        Mode->Hello(this, Manifest);
}
void AEICoopPlayerController::ServerBaselineReady_Implementation(int64 Epoch, int64 Serial)
{
    if (auto Mode = GetWorld()->GetAuthGameMode<AEICoopGameMode>())
        Mode->BaselineReady(this, Epoch, Serial);
}
void AEICoopPlayerController::ServerIntent_Implementation(int64 Sequence, int64 Epoch, const FString &Zone,
                                                          uint8 Action, int64 Entity, const FVector2D &Goal, bool bRun)
{
    if (auto Mode = GetWorld()->GetAuthGameMode<AEICoopGameMode>())
        Mode->QueueIntent(this, Sequence, Epoch, Zone, Action, Entity, Goal, bRun);
}
void AEICoopPlayerController::ServerProbeComplete_Implementation(int64 Epoch, int32 Snapshots, int32 Rejects,
                                                                 int32 StaleSnapshots, int32 NoSimulationViolations)
{
    if (auto Mode = GetWorld()->GetAuthGameMode<AEICoopGameMode>())
        Mode->ProbeComplete(this, Epoch, Snapshots, Rejects, StaleSnapshots, NoSimulationViolations);
}
void AEICoopPlayerController::ClientBaseline_Implementation(const FEICoopManifest &Manifest, int64 Epoch, int64 Serial,
                                                            int64 OwnedEntity, int64 HostEntity, const FVector2D &Goal,
                                                            int32 LocalPlayer, const TArray<FEICoopSpawn> &Units)
{
    auto &S = *CoopClient;
    if (GetNetMode() != NM_Client || Epoch <= S.Epoch || Units.IsEmpty() || Units.Num() > 256)
        return;
    if (!EICoopViewWire::ValidBaseline(Units, Epoch, Serial, LocalPlayer, OwnedEntity, HostEntity))
    {
        S.Error = TEXT("invalid_complete_view_baseline");
        return;
    }
    if (ei::coop::compatible(EICoopBridge::Portable(S.Manifest), EICoopBridge::Portable(Manifest)) !=
        ei::coop::Compatibility::Match)
    {
        S.Error = TEXT("baseline_manifest_mismatch");
        return;
    }

    if (!ReplicaMap)
    {
        const FString RenderMode = EIWorldPresentation::SpawnCampaignEnvironment(*GetWorld());
        ReplicaMap = EIWorldPresentation::SpawnCampaignMap(*GetWorld(), false);
        if (!ReplicaMap) { S.Error = TEXT("replica map spawn failed"); return; }
        FString Error;
        if (!ReplicaMap->LoadMap(UEIGameDataSubsystem::DefaultRoot(), TEXT("zone1"), TEXT("zone1"), false, false,
                                 Error) || !EIWorldPresentation::CampaignMapReady(*ReplicaMap, Error))
        {
            S.Error = Error;
            return;
        }
        // Install the view before the guest renderer starts, as soon as the baseline arrives.
        ProbeCamera(*this, ReplicaCamera);
        EIWorldPresentation::ActivateCampaignRenderer(*GetWorld(), RenderMode);
    }
    if (!InstallViewActors(Epoch, Serial, LocalPlayer, OwnedEntity, HostEntity, Units))
    {
        S.Error = TEXT("real_view_baseline_install_failed");
        return;
    }
    S.Epoch = Epoch;
    S.BaselineSerial = Serial;
    S.Owned = OwnedEntity;
    S.LocalPlayer = LocalPlayer;
    S.Host = HostEntity;
    S.Goal = Goal;
    if (!S.InitialViewVersion)
        for (const auto& Row : Units)
            if (Row.Motion.Entity == OwnedEntity)
            {
                S.InitialViewVersion = Row.View.Version;
                S.InitialViewOwner = Row.View.Owner;
                S.InitialViewName = Row.View.NameValue;
                S.InitialViewMaxHealth = Row.View.MaxHealth;
                S.InitialViewMaxStamina = Row.View.MaxStamina;
            }
    for (const auto& Row : Units)
        if (Row.Motion.Entity == OwnedEntity) S.BaselineOwnedWireFeet = Row.Motion.Feet;
    S.Baseline = true;
    S.InitPhase = EEICoopClientPhase::BaselineReady;
    ++S.Baselines;
    if (!S.SimCaptured)
    {
        if (auto X = UEIScriptSubsystem::Get(this))
            S.ScriptBase = X->Ticks;
        if (auto X = UEIHostilitySubsystem::Get(this))
            S.HostilityBase = X->LogicTicks;
        if (auto X = UEITrapSubsystem::Get(this))
            S.TrapsBase = X->Ticks;
        if (auto X = UEISpellSubsystem::Get(this))
            S.SpellsBase = X->Applied;
        if (auto X = GetWorld()->GetGameState<AEIPlayGameState>())
            S.EconomyBase = X->BagRecharges;
        S.SimCaptured = true;
    }
    if (Epoch == 1)
    {
        S.Start = Replicas.FindRef(S.Owned)->GetActorLocation();
        S.Phase = 1;
        S.PhaseAge = 0;
    }
    else if (Epoch == 2)
    {
        S.Epoch2Start = Replicas.FindRef(S.Owned)->GetActorLocation();
        S.Phase = 4;
        S.PhaseAge = 0;
    }
    ServerBaselineReady(Epoch, Serial);
}
void AEICoopPlayerController::ClientMotion_Implementation(int64 Epoch, int64 Serial, const TArray<FEICoopMotion> &Units)
{
    auto &S = *CoopClient;
    if (S.Probe)
    {
        ++S.SnapshotCalls;
        ++S.SnapshotSizes.FindOrAdd(Units.Num());
    }
    if (Units.Num() > 8)
        return;
    for (const auto &Row : Units)
    {
        if (S.Probe)
        {
            ++S.SeenEntityRows.FindOrAdd(Row.Entity);
            if (Row.Entity == S.Owned)
            {
                ++S.OwnedWireRowsSeen;
                S.LastOwnedSeenFeet = Row.Feet;
                S.LastOwnedSeenEpoch = Epoch;
                S.LastOwnedSeenSerial = Serial;
            }
        }
        auto Replica = Replicas.FindRef(Row.Entity);
        auto Fence = S.Fences.find(Row.Entity);
        if (!Replica || Fence == S.Fences.end())
        {
            if (S.Probe) ++S.UnknownMotionRows;
            continue;
        }
        const auto Decision = Epoch == S.Epoch && Serial > 0
            ? Replica->ApplyViewMotion(Epoch, Serial, Row) : ei::coopview::Decision::WrongWorld;
        if (Decision == ei::coopview::Decision::QueuedFutureMetadata)
        {
            ++S.FutureMotionRows;
            S.MaxPendingMotions = FMath::Max(S.MaxPendingMotions, Replica->PendingViewMotions());
            continue;
        }
        if (Decision != ei::coopview::Decision::Accepted)
        {
            if (S.Probe) { ++S.RefusedMotionRows; S.OwnedRefusedMotionRows += Row.Entity == S.Owned; }
            if (Epoch < S.Epoch) ++S.StaleSnapshots;
            if (Decision == ei::coopview::Decision::Invalid) {
                if(S.Probe && !S.FirstInvalidMotion.Present) {
                    auto& Invalid=S.FirstInvalidMotion;const auto Current=Replica->ReadView();Invalid.Present=true;
                    Invalid.WireValid=EICoopViewWire::ValidPose(Row);Invalid.PortableValid=ei::coopview::valid(EICoopViewWire::Decode(Row,Epoch,Serial));
                    Invalid.Entity=Row.Entity;Invalid.Epoch=Epoch;Invalid.Serial=Serial;Invalid.Metadata=Row.MetadataVersion;
                    Invalid.ViewMetadata=Replica->MetadataVersion();Invalid.ViewSerial=Replica->MotionSerial();Invalid.MotionHasBody=Row.HasBody;Invalid.ViewHasBody=Current&&Current->hasBody;Invalid.ViewReady=Current!=nullptr;
                    Invalid.RawFeet=Row.Feet.ToString();Invalid.RawPools=FString::Printf(TEXT("hp=%.9g mana=%.9g yaw=%.9g pose=%.9g rate=%.9g"),Row.HP,Row.Mana,Row.Yaw,Row.Pose,Row.Rate);Invalid.RawClip=Row.Clip;Invalid.ClipLength=Row.Clip.Len();
                    for(int32 Part=0;Part<6;++Part)Invalid.RawBody+=FString::Printf(TEXT("%d:hp=%.9g,state=%d;"),Part,Row.Body[Part].Health,Row.Body[Part].State);
                }
                S.Error = TEXT("invalid_host_view_snapshot");
            }
            continue;
        }
        Fence->second.snapshot(uint64(Epoch), uint64(Serial));
        if (Row.Entity == S.Owned)
        {
            S.LastOwnedWireFeet = Row.Feet;
            S.OwnedWireMove = FMath::Max(S.OwnedWireMove, float(FVector::Dist2D(S.BaselineOwnedWireFeet, Row.Feet)));
            ++S.OwnedMotionFrames;
        }
        if (Row.Entity == S.Host) S.LastHostWireHP = Row.HP;

        ++S.ReceivedSnapshots;
    }
}
void AEICoopPlayerController::ClientIntentReceipt_Implementation(int64 Sequence, int32 Applied,
                                                                 const TArray<uint8> &Rejected)
{
    auto &S = *CoopClient;
    S.Applied += Applied;
    S.Rejected += Rejected.Num();
}
void AEICoopPlayerController::ClientFinished_Implementation(const FString &Error)
{
    if (GetNetMode() != NM_Client)
        return;
    WriteClientResult(Error);
    FPlatformMisc::RequestExitWithStatus(false, Error.IsEmpty() ? 0 : 3);
}
bool AEICoopPlayerController::SendOwnedMove(const FVector2D &Goal, bool bRun)
{
    auto &S = *CoopClient;
    if (!S.Baseline || GetNetMode() != NM_Client)
        return false;
    if (FParse::Param(FCommandLine::Get(), TEXT("EICoopHudProbe")))
    {
        ei::coop::Command Command;Command.action=ei::coop::Action::Move;Command.actor=S.Owned;Command.x=Goal.X;Command.y=Goal.Y;Command.run=bRun;
        return SubmitHUD(Command);
    }
    ServerIntent(++S.Outbound, S.Epoch, TEXT("gz1g"), 1, S.Owned, Goal, bRun);
    return true;
}
bool AEICoopPlayerController::SendOwnedStop()
{
    auto &S = *CoopClient;
    if (!S.Baseline || GetNetMode() != NM_Client)
        return false;
    if (FParse::Param(FCommandLine::Get(), TEXT("EICoopHudProbe")))
    {
        ei::coop::Command Command;Command.action=ei::coop::Action::Stop;Command.actor=S.Owned;
        return SubmitHUD(Command);
    }
    ServerIntent(++S.Outbound, S.Epoch, TEXT("gz1g"), 2, S.Owned, FVector2D::ZeroVector, false);
    return true;
}
void AEICoopPlayerController::ProbeTick(float DeltaSeconds)
{
    auto &S = *CoopClient;
    auto Own = Replicas.FindRef(S.Owned);
    if (!S.Baseline || !Own || S.ReportSent)
        return;
    FVector At = Own->GetActorLocation();
    S.Moved = FMath::Max(S.Moved, float(FVector::Dist2D(S.Start, At)));
    if (S.Phase == 1 && S.PhaseAge > .3)
    {
        ServerIntent(1, S.Epoch, TEXT("gz1g"), 1, S.Host, S.Goal, false);
        S.Outbound = 1;
        SendOwnedMove(S.Goal, false);
        ServerIntent(2, S.Epoch, TEXT("gz1g"), 1, S.Owned, S.Goal, false);
        ServerIntent(3, S.Epoch, TEXT("gz1g"), 1, S.Owned, FVector2D(1e9, 1e9), false);
        S.Outbound = 3;
        S.Phase = 2;
        S.PhaseAge = 0;
    }
    if (S.Phase == 2 && S.Moved > 180)
    {
        SendOwnedStop();
        ServerIntent(4, S.Epoch, TEXT("gz1g"), 2, S.Owned, FVector2D::ZeroVector, false);
        ServerIntent(6, S.Epoch, TEXT("gz1g"), 99, S.Owned, FVector2D::ZeroVector, false);
        SendOwnedStop();
        S.Outbound = 6;
        S.StopAt = At;
        S.Phase = 3;
        S.PhaseAge = 0;
    }
    if (S.Phase == 3)
        S.StoppedDrift = FMath::Max(S.StoppedDrift, float(FVector::Dist2D(S.StopAt, At)));
    if (S.Phase == 4 && S.PhaseAge > .3)
    {
        ServerIntent(7, 1, TEXT("gz1g"), 1, S.Owned, S.Goal, false);
        S.Outbound = 7;
        SendOwnedMove(S.Goal, false);
        S.Phase = 5;
        S.PhaseAge = 0;
    }
    if (S.Phase == 5)
    {
        S.Epoch2Moved = FMath::Max(S.Epoch2Moved, float(FVector::Dist2D(S.Epoch2Start, At)));
        if (S.Epoch2Moved > 100)
        {
            SendOwnedStop();
            S.StopAt = At;
            S.Phase = 6;
            S.PhaseAge = 0;
        }
    }
    if (S.Phase == 6)
    {
        S.StoppedDrift = FMath::Max(S.StoppedDrift, float(FVector::Dist2D(S.StopAt, At)));
        if (S.PhaseAge > 1.2 && S.Rejected >= 4 && S.StaleSnapshots >= 1)
        {
            S.ReportSent = true;
            ServerProbeComplete(S.Epoch, S.ReceivedSnapshots, S.Rejected, S.StaleSnapshots, S.NoSimulationViolations);
        }
    }
}
void AEICoopPlayerController::WriteClientResult(const FString &Error)
{
    ConfigureClientDiagnostics(FCommandLine::Get());
    auto &S = *CoopClient;
    if (S.Finished)
        return;
    const auto PhaseBeforeReport = S.InitPhase;
    S.Finished = true;
    S.InitPhase = EEICoopClientPhase::Finished;
    auto J = MakeShared<FJsonObject>();
    const TCHAR *Phase = PhaseBeforeReport == EEICoopClientPhase::AwaitingBeginPlay ? TEXT("awaiting_begin_play")
                         : PhaseBeforeReport == EEICoopClientPhase::LoadingManifest ? TEXT("loading_manifest")
                         : PhaseBeforeReport == EEICoopClientPhase::ReadyForHello   ? TEXT("ready_for_hello")
                         : PhaseBeforeReport == EEICoopClientPhase::BaselineReady   ? TEXT("baseline_ready")
                         : PhaseBeforeReport == EEICoopClientPhase::Failed          ? TEXT("failed")
                                                                                    : TEXT("finished");
    J->SetStringField(TEXT("client_init_state"), Phase);
    J->SetBoolField(TEXT("manifest_ready"), S.ManifestReady);
    J->SetNumberField(TEXT("hello_attempts"), S.HelloAttempts);
    if (S.Combat)
    {
        J->SetBoolField(TEXT("combat"), true);
        J->SetBoolField(TEXT("observed_damage"), S.ObservedDamage);
        J->SetBoolField(TEXT("observed_heal"), S.ObservedHeal);
        J->SetBoolField(TEXT("observed_wait"), S.ObservedWait);
        J->SetBoolField(TEXT("observed_paid_replacement"), S.ObservedPaid);
        J->SetBoolField(TEXT("observed_dead_owner"), S.ObservedDead);
    }
    J->SetNumberField(TEXT("schema"), 1);
    J->SetStringField(TEXT("role"), TEXT("replica"));
    J->SetStringField(TEXT("error"), Error);
    J->SetNumberField(TEXT("epoch"), S.Epoch);
    J->SetNumberField(TEXT("baseline_count"), S.Baselines);
    J->SetNumberField(TEXT("snapshots"), S.ReceivedSnapshots);
    AppendClientLiveDiagnostics(J);
    J->SetNumberField(TEXT("rejected"), S.Rejected);
    J->SetNumberField(TEXT("stale_snapshots"), S.StaleSnapshots);
    J->SetNumberField(TEXT("applied_receipts"), S.Applied);
    J->SetNumberField(TEXT("no_simulation_violations"), S.NoSimulationViolations);
    J->SetNumberField(TEXT("move_cm"), S.Moved);
    J->SetNumberField(TEXT("epoch2_move_cm"), S.Epoch2Moved);
    J->SetNumberField(TEXT("stopped_drift_cm"), S.StoppedDrift);
    J->SetNumberField(TEXT("replica_actors"), Replicas.Num());
    J->SetStringField(TEXT("content"), S.Manifest.Content);
    J->SetNumberField(TEXT("manifest_protocol"), S.Manifest.Protocol);
    J->SetStringField(TEXT("manifest_campaign"), S.Manifest.Campaign);
    J->SetStringField(TEXT("manifest_rules"), S.Manifest.Rules);
    J->SetBoolField(TEXT("reported_to_authority"), S.ReportSent);
    FString Text;
    FJsonSerializer::Serialize(J, TJsonWriterFactory<>::Create(&Text));
    if (!S.Result.IsEmpty())
    {
        if (!FFileHelper::SaveStringToFile(Text, *S.Result, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
            UE_LOG(LogTemp, Error, TEXT("Coop client result write failed: %s"), *S.Result);
    }
    else if (S.Probe)
        UE_LOG(LogTemp, Error, TEXT("Coop client probe has no configured result path"));
}
