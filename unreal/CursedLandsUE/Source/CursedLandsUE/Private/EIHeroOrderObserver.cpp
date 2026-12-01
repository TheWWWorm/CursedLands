#include "EIHeroOrderObserver.h"
#include "EIUnitAI.h"
#include "EIUnit.h"
#include "EIPlayGameMode.h"
#include "EIPathFollowingComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineGlobals.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace
{
const FString& RequestedPath()
{
    static const FString Path = [] { FString P; FParse::Value(FCommandLine::Get(), TEXT("EIHeroOrderTrace="), P); return P; }();
    return Path;
}
TSharedPtr<FJsonValue> HeroOrderJsonVector(const FVector& V)
{
    TArray<TSharedPtr<FJsonValue>> A;
    for (double N : { double(V.X), double(V.Y), double(V.Z) }) A.Add(MakeShared<FJsonValueNumber>(N));
    return MakeShared<FJsonValueArray>(A);
}
void Actor(FJsonObject& J, const TCHAR* Key, const AActor* A)
{
    auto R = MakeShared<FJsonObject>();
    R->SetBoolField(TEXT("present"), IsValid(A));
    if (IsValid(A)) { R->SetStringField(TEXT("path"), A->GetPathName()); R->SetNumberField(TEXT("object_id"), A->GetUniqueID()); }
    if (IsValid(A)) if (const auto Unit = Cast<AEIUnit>(A)) R->SetStringField(TEXT("script_id"), LexToString(Unit->ScriptId));
    J.SetObjectField(Key, R);
}
}
bool FEIHeroOrderObserver::Requested()
{
#if UE_BUILD_SHIPPING
    return false;
#else
    return !RequestedPath().IsEmpty();
#endif
}

bool FEIHeroOrderObserver::Select(AEIUnitAI& AI)
{
    if (bRefused || bEnded) return false;
    if (bSelected) return Owner.Get() == &AI && Hero.IsValid() && Hero->GetWorld() == AI.GetWorld();
    const auto M = AI.GetWorld() ? Cast<AEIPlayGameMode>(AI.GetWorld()->GetAuthGameMode()) : nullptr;
    const auto U = Cast<AEIUnit>(AI.GetPawn());
    if (!M || M->Party.Num() != 1 || M->Party[0].Get() != U || !U || !U->bPlayerUnit) return false;
    Output = FPaths::ConvertRelativePathToFull(RequestedPath());
    // A fresh output belongs to this one observer; never overwrite prior evidence.
    if (IFileManager::Get().FileExists(*Output) || !IFileManager::Get().DirectoryExists(*FPaths::GetPath(Output)))
    { bRefused = true; UE_LOG(LogTemp, Error, TEXT("EI hero order trace refused nonfresh output: %s"), *Output); return false; }
    Owner = &AI; Hero = U; bSelected = true; return true;
}
TSharedPtr<FJsonObject> FEIHeroOrderObserver::Snapshot(AEIUnitAI& AI, const TCHAR* Kind)
{
    auto J = MakeShared<FJsonObject>();
    const auto U = Hero.Get(); const auto W = AI.GetWorld();
    J->SetStringField(TEXT("kind"), Kind);
    J->SetNumberField(TEXT("world_seconds"), W ? W->GetTimeSeconds() : -1);
    J->SetNumberField(TEXT("wall_seconds"), FPlatformTime::Seconds());
    J->SetNumberField(TEXT("engine_frame"), double(GFrameCounter));
    J->SetStringField(TEXT("ai_state"), AI.StateName());
    J->SetBoolField(TEXT("ai_ordered"), AI.IsOrdered());
    J->SetBoolField(TEXT("plain_move"), AI.OnPlainMove());
    J->SetField(TEXT("order_goal_ue_cm"), HeroOrderJsonVector(AI.OrderGoal));
    Actor(*J, TEXT("target"), AI.CurrentTarget()); Actor(*J, TEXT("last_attacker"), AI.LastAttacker.Get());
    J->SetNumberField(TEXT("last_attacked_logic_tick"), AI.LastAttackedTick);
    J->SetNumberField(TEXT("strikes"), AI.Strikes); J->SetNumberField(TEXT("hits"), AI.Hits);
    if (U)
    {
        Actor(*J, TEXT("hero"), U); J->SetNumberField(TEXT("hp"), U->HP); J->SetBoolField(TEXT("alive"), U->IsAlive());
        J->SetBoolField(TEXT("aggressive"), U->bAggressive); J->SetBoolField(TEXT("player_unit"), U->bPlayerUnit);
        J->SetBoolField(TEXT("script_blocked"), U->bScriptBlocked);
        J->SetField(TEXT("actor_ue_cm"), HeroOrderJsonVector(U->GetActorLocation()));
        J->SetField(TEXT("feet_ue_cm"), HeroOrderJsonVector(U->GetNavAgentLocation()));
        J->SetField(TEXT("velocity_ue_cm_s"), HeroOrderJsonVector(U->GetVelocity()));
        J->SetNumberField(TEXT("speed_cm_s"), U->GetVelocity().Size());
        J->SetNumberField(TEXT("remaining_order_xy_cm"), FVector::Dist2D(U->GetActorLocation(), AI.OrderGoal));
    }
    const auto PF = AI.GetPathFollowingComponent();
    J->SetBoolField(TEXT("pfc_present"), PF != nullptr);
    if (PF)
    {
        J->SetNumberField(TEXT("current_request_id"), AI.GetCurrentMoveRequestID().GetID());
        J->SetNumberField(TEXT("pfc_status"), int32(PF->GetStatus()));
        J->SetBoolField(TEXT("path_valid"), PF->GetPath().IsValid());
        J->SetBoolField(TEXT("path_partial"), PF->HasPartialPath());
        J->SetNumberField(TEXT("acceptance_cm"), PF->GetAcceptanceRadius());
        if (PF->GetPath().IsValid()) J->SetField(TEXT("path_destination_ue_cm"), HeroOrderJsonVector(PF->GetPathDestination()));
        if (PF->GetPath().IsValid() && PF->GetStatus() != EPathFollowingStatus::Idle)
            J->SetField(TEXT("current_segment_target_ue_cm"), HeroOrderJsonVector(PF->GetCurrentTargetLocation()));
        const auto HeroOrderPfc = Cast<UEIPathFollowingComponent>(PF);
        J->SetBoolField(TEXT("pfc_details_observed"), HeroOrderPfc != nullptr);
        if (HeroOrderPfc)
        {
            // Copy actual cached inputs/ring only; never issue a path/reach query,
            // update sampling, or call a movement/perception callback.
            auto HeroOrderPfcDetails = MakeShared<FJsonObject>();
            HeroOrderPfcDetails->SetBoolField(TEXT("include_agent_radius"), HeroOrderPfc->bReachTestIncludesAgentRadius);
            HeroOrderPfcDetails->SetBoolField(TEXT("include_goal_radius"), HeroOrderPfc->bReachTestIncludesGoalRadius);
            HeroOrderPfcDetails->SetBoolField(TEXT("move_to_goal_on_last_segment"), HeroOrderPfc->bMoveToGoalOnLastSegment);
            HeroOrderPfcDetails->SetBoolField(TEXT("goal_clamped_to_navigation"), HeroOrderPfc->bMoveToGoalClampedToNavigation);
            HeroOrderPfcDetails->SetBoolField(TEXT("last_move_reached_goal"), HeroOrderPfc->bLastMoveReachedGoal);
            HeroOrderPfcDetails->SetNumberField(TEXT("current_segment_acceptance_cm"), HeroOrderPfc->CurrentAcceptanceRadius);
            HeroOrderPfcDetails->SetNumberField(TEXT("min_agent_radius_pct"), HeroOrderPfc->MinAgentRadiusPct);
            HeroOrderPfcDetails->SetNumberField(TEXT("min_agent_half_height_pct"), HeroOrderPfc->MinAgentHalfHeightPct);
            HeroOrderPfcDetails->SetNumberField(TEXT("segment_start_index"), PF->GetCurrentPathIndex());
            HeroOrderPfcDetails->SetNumberField(TEXT("segment_end_index"), PF->GetNextPathIndex());
            HeroOrderPfcDetails->SetNumberField(TEXT("precise_acceptance_start_index"), HeroOrderPfc->PreciseAcceptanceRadiusCheckStartNodeIndex);
            HeroOrderPfcDetails->SetField(TEXT("original_request_goal_ue_cm"), HeroOrderJsonVector(HeroOrderPfc->OriginalMoveRequestGoalLocation));
            HeroOrderPfcDetails->SetField(TEXT("path_move_input_ue"), HeroOrderJsonVector(PF->GetCurrentMoveInput()));
            Actor(*HeroOrderPfcDetails, TEXT("goal_actor"), PF->GetMoveGoal());
            if (PF->GetPath().IsValid()) HeroOrderPfcDetails->SetNumberField(TEXT("path_point_count"), PF->GetPath()->GetPathPoints().Num());
            HeroOrderPfcDetails->SetBoolField(TEXT("native_destination_reach_test_called"), false);
            if (U && U->GetCharacterMovement()) HeroOrderPfcDetails->SetBoolField(TEXT("rvo_enabled"), U->GetCharacterMovement()->bUseRVOAvoidance);
            auto HeroOrderBlockDetails = MakeShared<FJsonObject>();
            HeroOrderBlockDetails->SetBoolField(TEXT("enabled"), HeroOrderPfc->bUseBlockDetection);
            HeroOrderBlockDetails->SetNumberField(TEXT("threshold_cm"), HeroOrderPfc->BlockDetectionDistance);
            HeroOrderBlockDetails->SetNumberField(TEXT("interval_s"), HeroOrderPfc->BlockDetectionInterval);
            HeroOrderBlockDetails->SetNumberField(TEXT("required_count"), HeroOrderPfc->BlockDetectionSampleCount);
            HeroOrderBlockDetails->SetNumberField(TEXT("actual_count"), HeroOrderPfc->LocationSamples.Num());
            HeroOrderBlockDetails->SetNumberField(TEXT("next_index"), HeroOrderPfc->NextSampleIdx);
            HeroOrderBlockDetails->SetNumberField(TEXT("last_sample_world_s"), HeroOrderPfc->LastSampleTime);
            constexpr int32 HeroOrderRingLimit = 16;
            HeroOrderBlockDetails->SetNumberField(TEXT("retained_limit"), HeroOrderRingLimit);
            HeroOrderBlockDetails->SetBoolField(TEXT("truncated"), HeroOrderPfc->LocationSamples.Num() > HeroOrderRingLimit);
            TArray<TSharedPtr<FJsonValue>> HeroOrderRing;
            for (int32 HeroOrderRingIndex = 0; HeroOrderRingIndex < HeroOrderPfc->LocationSamples.Num() && HeroOrderRingIndex < HeroOrderRingLimit; ++HeroOrderRingIndex)
                HeroOrderRing.Add(HeroOrderJsonVector(*HeroOrderPfc->LocationSamples[HeroOrderRingIndex]));
            HeroOrderBlockDetails->SetArrayField(TEXT("actual_ring_world_ue_cm"), HeroOrderRing);
            HeroOrderBlockDetails->SetStringField(TEXT("scope"), TEXT("actual cached FBasedPosition ring evaluated at observation; no synthetic sample or block detector update"));
            HeroOrderPfcDetails->SetObjectField(TEXT("block_detection"), HeroOrderBlockDetails);
            J->SetObjectField(TEXT("pfc_details"), HeroOrderPfcDetails);
        }
    }
    TArray<TSharedPtr<FJsonValue>> Seen;
    for (const auto& Pair : SightFromEvents) if (Pair.Value.IsValid()) Seen.Add(MakeShared<FJsonValueString>(Pair.Value->GetPathName()));
    J->SetArrayField(TEXT("sight_active_from_observed_events"), Seen);
    J->SetStringField(TEXT("perception_scope"), TEXT("observed Sight callbacks since attachment; not a new perception query or complete preattachment noticed list"));
    return J;
}
void FEIHeroOrderObserver::Append(const TSharedPtr<FJsonObject>& Row, bool bSample)
{
    // Separate bounds reserve event space even after a long stationary sample run.
    if (bSample ? Samples >= 256 : Events >= 256) { if (bSample) ++DroppedSamples; else ++DroppedEvents; bDirty = true; return; }
    if (bSample) ++Samples; else ++Events;
    Rows.Add(MakeShared<FJsonValueObject>(Row)); bDirty = true;
}
void FEIHeroOrderObserver::Sample(AEIUnitAI& AI)
{
    if (!Select(AI)) return;
    const double Now = AI.GetWorld()->GetTimeSeconds();
    if (Now >= NextSample)
    {
        const bool Near = FVector::DistSquared2D(Hero->GetActorLocation(), AI.OrderGoal) <= 800.0f * 800.0f;
        NextSample = Now + (Near ? .5 : 2.0); Append(Snapshot(AI, TEXT("sample")), true);
    }
    if (FPlatformTime::Seconds() >= NextWrite) { NextWrite = FPlatformTime::Seconds() + 2.0; Write(); }
}
void FEIHeroOrderObserver::Event(AEIUnitAI& AI, const TCHAR* Kind)
{ if (Select(AI)) Append(Snapshot(AI, Kind)); }
void FEIHeroOrderObserver::MoveCall(AEIUnitAI& AI, const FVector& Goal, bool bRun)
{
    if (!Select(AI)) return;
    auto J = Snapshot(AI, TEXT("unit_move_to_call")); J->SetField(TEXT("requested_ue_cm"), HeroOrderJsonVector(Goal)); J->SetBoolField(TEXT("run_argument"), bRun); Append(J);
}
void FEIHeroOrderObserver::MoveResult(AEIUnitAI& AI, const FVector& Input, const FVector& Actual, EPathFollowingRequestResult::Type Result)
{
    if (!Select(AI)) return;
    auto J = Snapshot(AI, TEXT("move_to_location_return")); J->SetField(TEXT("input_ue_cm"), HeroOrderJsonVector(Input));
    J->SetField(TEXT("actual_projected_or_original_ue_cm"), HeroOrderJsonVector(Actual)); J->SetNumberField(TEXT("request_result"), int32(Result)); Append(J);
}
void FEIHeroOrderObserver::Completion(AEIUnitAI& AI, FAIRequestID Id, const FPathFollowingResult& Result, bool bBefore)
{
    if (!Select(AI)) return;
    auto J = Snapshot(AI, bBefore ? TEXT("completion_before_super") : TEXT("completion_after_handler"));
    J->SetNumberField(TEXT("completed_request_id"), Id.GetID()); J->SetNumberField(TEXT("completion_code"), int32(Result.Code));
    J->SetNumberField(TEXT("completion_flags"), uint32(Result.Flags)); Append(J);
}
void FEIHeroOrderObserver::Perception(AEIUnitAI& AI, AActor* Other, bool bSensed, bool bSight)
{
    if (!Select(AI) || !Other) return;
    if (bSight) { if (!bSensed) SightFromEvents.Remove(Other->GetUniqueID()); else if (SightFromEvents.Num() < 64) SightFromEvents.Add(Other->GetUniqueID(), Other); }
    auto J = Snapshot(AI, TEXT("perception_callback")); Actor(*J, TEXT("perceived_actor"), Other);
    const auto Unit = Cast<AEIUnit>(Other);
    J->SetBoolField(TEXT("hostile_at_callback"), AI.IsHostile(Unit));
    J->SetBoolField(TEXT("perceived_unit_alive"), Unit && Unit->IsAlive());
    J->SetBoolField(TEXT("sensed"), bSensed); J->SetBoolField(TEXT("sense_is_sight"), bSight); Append(J);
}
void FEIHeroOrderObserver::Damage(AEIUnitAI& AI, AActor* Source, float Before, float After, float DamageAmount, int32 Part)
{
    if (!Select(AI)) return;
    auto J = Snapshot(AI, TEXT("damage_applied_before_death_check")); Actor(*J, TEXT("damage_source"), Source);
    J->SetNumberField(TEXT("hp_before"), Before); J->SetNumberField(TEXT("hp_after"), After);
    J->SetNumberField(TEXT("damage_argument"), DamageAmount); J->SetNumberField(TEXT("part"), Part); Append(J);
}
void FEIHeroOrderObserver::Death(AEIUnitAI& AI, AActor* Killer)
{
    if (!Select(AI)) return;
    auto J = Snapshot(AI, TEXT("unit_die_before_transition")); Actor(*J, TEXT("killer"), Killer); Append(J);
}
void FEIHeroOrderObserver::Write()
{
    if (!bSelected || !bDirty || bRefused) return;
    auto J = MakeShared<FJsonObject>(); J->SetNumberField(TEXT("schema"), 1);
    J->SetStringField(TEXT("scope"), TEXT("passive ordinary single campaign hero; no behavior, navigation or perception queries"));
    J->SetBoolField(TEXT("ended"), bEnded); J->SetBoolField(TEXT("write_failed"), bWriteFailed);
    J->SetNumberField(TEXT("sample_limit"), 256); J->SetNumberField(TEXT("event_limit"), 256);
    J->SetNumberField(TEXT("dropped_samples"), DroppedSamples); J->SetNumberField(TEXT("dropped_events"), DroppedEvents);
    J->SetArrayField(TEXT("rows"), Rows); if (Terminal) J->SetObjectField(TEXT("terminal"), Terminal);
    FString Text; FJsonSerializer::Serialize(J, TJsonWriterFactory<>::Create(&Text));
    if (!FFileHelper::SaveStringToFile(Text, *Output, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    { bWriteFailed = true; UE_LOG(LogTemp, Error, TEXT("EI hero order trace write failed: %s"), *Output); }
    else bDirty = false;
}
void FEIHeroOrderObserver::End(AEIUnitAI& AI)
{
    // The pawn may already be gone during teardown; flush the chosen owner's
    // retained rows without dereferencing it or trying to select a new owner.
    if (!bSelected || Owner.Get() != &AI || bEnded) return;
    Terminal = Snapshot(AI, TEXT("controller_end_play")); bEnded = true; bDirty = true; Write();
}
