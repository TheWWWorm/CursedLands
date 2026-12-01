#include "EICoopPlayerController.h"
#include "EICoopReplica.h"
#include "EICoopState.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
void AEICoopPlayerController::AppendClientLiveDiagnostics(const TSharedRef<FJsonObject>& J)
{
    AppendClientViewDiagnostics(J);
    const auto& S = *CoopClient;
    J->SetNumberField(TEXT("probe_phase"), S.Phase);
    J->SetNumberField(TEXT("probe_phase_age"), S.PhaseAge);
    J->SetNumberField(TEXT("rejected"), S.Rejected);
    J->SetNumberField(TEXT("stale_snapshots"), S.StaleSnapshots);
    J->SetBoolField(TEXT("reported_to_authority"), S.ReportSent);
    J->SetNumberField(TEXT("owned_entity"), S.Owned);
    J->SetNumberField(TEXT("host_entity"), S.Host);
    J->SetNumberField(TEXT("owned_motion_frames"), S.OwnedMotionFrames);
    J->SetNumberField(TEXT("owned_wire_move_cm"), S.OwnedWireMove);
    J->SetNumberField(TEXT("owned_wire_presented_max_error_cm"), S.OwnedPoseMismatch);
    J->SetStringField(TEXT("owned_baseline_wire_feet"), S.BaselineOwnedWireFeet.ToString());
    J->SetStringField(TEXT("owned_baseline_presented_feet"), (S.Baseline ? S.Start : FVector::ZeroVector).ToString());
    J->SetStringField(TEXT("owned_last_wire_feet"), S.LastOwnedWireFeet.ToString());
    J->SetStringField(TEXT("owned_last_presented_feet"), S.LastOwnedPresentedFeet.ToString());
    J->SetNumberField(TEXT("host_last_wire_hp"), S.LastHostWireHP);
    if (auto Own = Replicas.FindRef(S.Owned))
    {
        const auto Root = Own->GetRootComponent();
        J->SetBoolField(TEXT("owned_root_present"), Root != nullptr);
        J->SetBoolField(TEXT("owned_root_registered"), Root && Root->IsRegistered());
        J->SetNumberField(TEXT("owned_root_mobility"), Root ? int32(Root->Mobility) : -1);
        J->SetStringField(TEXT("owned_actor_position"), Own->GetActorLocation().ToString());
    }
    if (auto Host = Replicas.FindRef(S.Host)) J->SetNumberField(TEXT("host_presented_hp"), Host->HP);
    J->SetNumberField(TEXT("age"), S.Age);
    J->SetNumberField(TEXT("epoch"), S.Epoch);
    J->SetNumberField(TEXT("baseline_count"), S.Baselines);
    J->SetNumberField(TEXT("snapshots"), S.ReceivedSnapshots);
    J->SetNumberField(TEXT("snapshot_calls"), S.SnapshotCalls);
    J->SetNumberField(TEXT("unknown_motion_rows"), S.UnknownMotionRows);
    J->SetNumberField(TEXT("refused_motion_rows"), S.RefusedMotionRows);
    J->SetNumberField(TEXT("owned_wire_rows_seen"), S.OwnedWireRowsSeen);
    J->SetNumberField(TEXT("owned_refused_motion_rows"), S.OwnedRefusedMotionRows);
    J->SetNumberField(TEXT("last_owned_seen_epoch"), S.LastOwnedSeenEpoch);
    J->SetNumberField(TEXT("last_owned_seen_serial"), S.LastOwnedSeenSerial);
    J->SetStringField(TEXT("last_owned_seen_feet"), S.LastOwnedSeenFeet.ToString());
    auto Sizes = MakeShared<FJsonObject>();
    for (const auto& Pair : S.SnapshotSizes) Sizes->SetNumberField(FString::FromInt(Pair.Key), Pair.Value);
    J->SetObjectField(TEXT("snapshot_batch_sizes"), Sizes);
    auto Entities = MakeShared<FJsonObject>();
    for (const auto& Pair : S.SeenEntityRows) Entities->SetNumberField(FString::Printf(TEXT("%lld"), Pair.Key), Pair.Value);
    J->SetObjectField(TEXT("received_entity_rows"), Entities);
    const auto Fence = S.Fences.find(S.Owned);
    J->SetBoolField(TEXT("owned_fence_present"), Fence != S.Fences.end());
    J->SetBoolField(TEXT("owned_fence_ready"), Fence != S.Fences.end() && Fence->second.ready());
    J->SetNumberField(TEXT("owned_fence_serial"), Fence != S.Fences.end() ? double(Fence->second.serial()) : -1);
}
