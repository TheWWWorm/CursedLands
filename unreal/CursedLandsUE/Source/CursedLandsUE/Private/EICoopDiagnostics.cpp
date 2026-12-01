#include "EICoopGameMode.h"
#include "EICoopState.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIMapActor.h"
#include "EIFigureComponent.h"
#include "Components/CapsuleComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "Engine/World.h"
#include "Dom/JsonObject.h"

namespace
{
TSharedRef<FJsonObject> CoopDiagnosticVector(const FVector& Value)
{
    auto Json = MakeShared<FJsonObject>();
    Json->SetNumberField(TEXT("x"), Value.X);
    Json->SetNumberField(TEXT("y"), Value.Y);
    Json->SetNumberField(TEXT("z"), Value.Z);
    return Json;
}
TSharedRef<FJsonObject> CoopDiagnosticNavigation(AEIUnit* Unit, AEIUnit* Focus, AEIUnitAI* AI)
{
    auto Json = MakeShared<FJsonObject>();
    const auto Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Unit->GetWorld());
    const auto Data = Nav ? Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) : nullptr;
    Json->SetBoolField(TEXT("available"), Nav && Data);
    Json->SetNumberField(TEXT("move_class"), Unit->MoveClass());
    Json->SetStringField(TEXT("filter"), GetNameSafe(AI->GetDefaultNavigationFilterClass()));
    Json->SetObjectField(TEXT("agent_location"), CoopDiagnosticVector(Unit->GetNavAgentLocation()));
    if (auto Following = AI->GetPathFollowingComponent())
    {
        Json->SetBoolField(TEXT("last_move_reached_goal"), Following->DidMoveReachGoal());
        Json->SetNumberField(TEXT("active_acceptance_radius_cm"), Following->GetAcceptanceRadius());
        Json->SetStringField(TEXT("active_move_goal"), GetNameSafe(Following->GetMoveGoal()));
        Json->SetObjectField(TEXT("active_move_goal_location"), CoopDiagnosticVector(Following->GetCurrentTargetLocation()));
        if (Focus)
        {
            FAIMoveRequest Request(Focus);
            Request.SetAcceptanceRadius(FMath::Max(10.f, AI->Reach(Focus) - 30.f));
            Request.SetReachTestIncludesAgentRadius(false);
            Request.SetReachTestIncludesGoalRadius(false);
            Json->SetNumberField(TEXT("fight_acceptance_radius_cm"), Request.GetAcceptanceRadius());
            Json->SetBoolField(TEXT("fight_includes_agent_radius"), Request.IsReachTestIncludingAgentRadius());
            Json->SetBoolField(TEXT("fight_includes_goal_radius"), Request.IsReachTestIncludingGoalRadius());
            Json->SetBoolField(TEXT("current_actor_goal_reached"), Following->HasReached(Request));
        }
    }
    if (!Nav || !Data || !Focus) return Json;
    Json->SetObjectField(TEXT("target_agent_location"), CoopDiagnosticVector(Focus->GetNavAgentLocation()));
    const auto Filter = UNavigationQueryFilter::GetQueryFilter(*Data, AI, AI->GetDefaultNavigationFilterClass());
    for (bool Filtered : {false, true})
    {
        auto Query = MakeShared<FJsonObject>();
        FNavLocation Start, Goal;
        const auto Effective = Filtered ? Filter : FSharedConstNavQueryFilter();
        const bool StartOn = Nav->ProjectPointToNavigation(Unit->GetNavAgentLocation(), Start, FVector(100, 100, 2000), Data, Effective);
        const bool GoalOn = Nav->ProjectPointToNavigation(Focus->GetNavAgentLocation(), Goal, FVector(100, 100, 2000), Data, Effective);
        Query->SetBoolField(TEXT("start_projects"), StartOn);
        Query->SetBoolField(TEXT("goal_projects"), GoalOn);
        if (StartOn) Query->SetObjectField(TEXT("projected_start"), CoopDiagnosticVector(Start.Location));
        if (GoalOn) Query->SetObjectField(TEXT("projected_goal"), CoopDiagnosticVector(Goal.Location));
        const auto Path = UNavigationSystemV1::FindPathToLocationSynchronously(Unit, Unit->GetNavAgentLocation(),
            Focus->GetNavAgentLocation(), Unit, Filtered ? AI->GetDefaultNavigationFilterClass() : TSubclassOf<UNavigationQueryFilter>());
        Query->SetBoolField(TEXT("valid"), Path && Path->IsValid());
        Query->SetBoolField(TEXT("partial"), Path && Path->IsPartial());
        Query->SetNumberField(TEXT("point_count"), Path ? Path->PathPoints.Num() : 0);
        if (Path && !Path->PathPoints.IsEmpty())
        {
            const auto End = Path->PathPoints.Last();
            Query->SetObjectField(TEXT("end"), CoopDiagnosticVector(End));
            Query->SetNumberField(TEXT("end_to_target_cm"), FVector::Dist2D(End, Focus->GetNavAgentLocation()));
            Query->SetNumberField(TEXT("length_cm"), Path->GetPathLength());
        }
        Json->SetObjectField(Filtered ? TEXT("movement_filter") : TEXT("unfiltered"), Query);
    }
    return Json;
}
TSharedRef<FJsonObject> CoopDiagnosticActor(AEIUnit* Unit, AEIUnit* Focus)
{
    auto Json = MakeShared<FJsonObject>();
    Json->SetBoolField(TEXT("present"), Unit != nullptr);
    if (!Unit) return Json;
    Json->SetStringField(TEXT("actor"), Unit->GetName());
    Json->SetObjectField(TEXT("position"), CoopDiagnosticVector(Unit->GetActorLocation()));
    Json->SetObjectField(TEXT("feet"), CoopDiagnosticVector(Unit->FeetLocation()));
    Json->SetObjectField(TEXT("velocity"), CoopDiagnosticVector(Unit->GetVelocity()));
    Json->SetNumberField(TEXT("yaw"), Unit->GetActorRotation().Yaw);
    Json->SetNumberField(TEXT("hp"), Unit->HP);
    Json->SetNumberField(TEXT("max_hp"), Unit->Stats.MaxHP);
    Json->SetNumberField(TEXT("mana"), Unit->Mana);
    Json->SetNumberField(TEXT("body_radius_cm"), Unit->BodyRadius());
    Json->SetNumberField(TEXT("weapon_range_cm"), Unit->Stats.Range);
    Json->SetBoolField(TEXT("ranged"), Unit->Stats.bRanged);
    Json->SetBoolField(TEXT("alive"), Unit->IsAlive());
    Json->SetBoolField(TEXT("script_blocked"), Unit->bScriptBlocked);
    Json->SetBoolField(TEXT("fogged"), Unit->bFogged);
    Json->SetBoolField(TEXT("hidden"), Unit->IsHidden());
    Json->SetBoolField(TEXT("actor_collision"), Unit->GetActorEnableCollision());
    Json->SetBoolField(TEXT("in_action"), Unit->InAction());
    Json->SetBoolField(TEXT("god_mode"), Unit && AEIPlayGameMode::GodModeFor(*Unit));
    if (const auto Capsule = Unit->GetCapsuleComponent())
    {
        Json->SetNumberField(TEXT("capsule_radius_cm"), Capsule->GetScaledCapsuleRadius());
        Json->SetNumberField(TEXT("capsule_half_height_cm"), Capsule->GetScaledCapsuleHalfHeight());
        Json->SetNumberField(TEXT("capsule_collision"), int32(Capsule->GetCollisionEnabled()));
        Json->SetStringField(TEXT("collision_profile"), Capsule->GetCollisionProfileName().ToString());
    }
    if (Unit->Figure)
    {
        Json->SetStringField(TEXT("clip"), Unit->Figure->CurrentClip());
        Json->SetNumberField(TEXT("clip_time"), Unit->Figure->ClipTime());
        Json->SetNumberField(TEXT("clip_rate"), Unit->Figure->ClipRate());
    }
    if (auto AI = Cast<AEIUnitAI>(Unit->GetController()))
    {
        Json->SetStringField(TEXT("ai_state"), AI->StateName());
        Json->SetNumberField(TEXT("ai_ticks"), AI->AiTicks);
        Json->SetNumberField(TEXT("move_status"), int32(AI->GetMoveStatus()));
        Json->SetNumberField(TEXT("last_move_result"), AI->LastMoveResult);
        Json->SetStringField(TEXT("last_move_result_kind"), TEXT("EPathFollowingRequestResult, not completion"));
        Json->SetObjectField(TEXT("navigation_query"), CoopDiagnosticNavigation(Unit, Focus, AI));
        Json->SetObjectField(TEXT("immediate_goal"), CoopDiagnosticVector(AI->GetImmediateMoveDestination()));
        Json->SetStringField(TEXT("current_target"), AI->CurrentTarget() ? AI->CurrentTarget()->GetName() : FString());
        Json->SetBoolField(TEXT("current_target_is_focus"), Focus && AI->CurrentTarget() == Focus);
        Json->SetNumberField(TEXT("reach_cm"), Focus ? AI->Reach(Focus) : -1);
        Json->SetNumberField(TEXT("resolved_strikes"), AI->Strikes);
        Json->SetNumberField(TEXT("landed_hits"), AI->Hits);
        Json->SetNumberField(TEXT("resolved_misses"), AI->Strikes - AI->Hits);
        Json->SetNumberField(TEXT("shots"), AI->Shots);
        Json->SetNumberField(TEXT("strikes_from_adb"), AI->ImpactsFromFrame);
        Json->SetBoolField(TEXT("recovering_from_attack"), AI->RecoveringFromAttack());
        Json->SetNumberField(TEXT("party_targets_lost"), AI->PartyTargetsLost);
        Json->SetNumberField(TEXT("script_stops"), AI->ScriptStops);
        if (const auto PathFollowing = AI->GetPathFollowingComponent())
        {
            const auto Path = PathFollowing->GetPath();
            Json->SetBoolField(TEXT("path_valid"), Path.IsValid() && Path->IsValid());
            Json->SetBoolField(TEXT("path_partial"), Path.IsValid() && Path->IsPartial());
            if (Path.IsValid() && !Path->GetPathPoints().IsEmpty())
                Json->SetObjectField(TEXT("path_end"), CoopDiagnosticVector(Path->GetPathPoints().Last().Location));
        }
    }
    return Json;
}
}
void AEICoopGameMode::ObserveCombatMoves(AEIUnitAI* AI)
{
    // Opt-in fixture observer only. Weak binding dies with this mode; it never
    // requests, redirects, stops or reissues movement.
    if (!CoopAuthority || CoopAuthority->ObservingCombatMoves || !AI || !AI->GetPathFollowingComponent()) return;
    CoopAuthority->ObservingCombatMoves = true;
    const TWeakObjectPtr<AEIUnitAI> WeakAI(AI);
    AI->GetPathFollowingComponent()->OnRequestFinished.AddWeakLambda(this,
        [this, WeakAI](FAIRequestID Id, const FPathFollowingResult& Result)
        {
            if (!CoopAuthority) return;
            auto& S = *CoopAuthority;
            ++S.MoveCompletions;
            S.LastMoveCompletionCode = int32(Result.Code);
            S.LastMoveCompletionFlags = Result.Flags;
            S.LastMoveCompletionId = Id.GetID();
            if (auto Controller = WeakAI.Get())
                if (auto Unit = Cast<AEIUnit>(Controller->GetPawn()))
                {
                    S.LastMoveCompletionFeet = Unit->FeetLocation();
                    const auto Target = Controller->CurrentTarget();
                    S.LastMoveCompletionDistance = Target ? float(FVector::Dist2D(Unit->GetActorLocation(), Target->GetActorLocation())) : -1;
                }
        });
}
void AEICoopGameMode::AppendLiveDiagnostics(const TSharedRef<FJsonObject>& Json)
{
    AppendViewDiagnostics(Json);
    auto& S = *CoopAuthority;
    auto Guest = Party.IsValidIndex(1) ? Party[1].Get() : nullptr;
    auto Target = Party.IsValidIndex(0) ? Party[0].Get() : nullptr;
    auto Live = MakeShared<FJsonObject>();
    Live->SetNumberField(TEXT("age"), S.Age);
    Live->SetNumberField(TEXT("move_completions"), S.MoveCompletions);
    Live->SetNumberField(TEXT("last_move_completion_code"), S.LastMoveCompletionCode);
    Live->SetNumberField(TEXT("last_move_completion_flags"), S.LastMoveCompletionFlags);
    Live->SetNumberField(TEXT("last_move_completion_id"), S.LastMoveCompletionId);
    Live->SetNumberField(TEXT("last_move_completion_distance_cm"), S.LastMoveCompletionDistance);
    Live->SetObjectField(TEXT("last_move_completion_feet"), CoopDiagnosticVector(S.LastMoveCompletionFeet));
    Live->SetNumberField(TEXT("epoch"), S.Core ? S.Core->epoch() : 0);
    Live->SetNumberField(TEXT("serial"), S.Serial);
    Live->SetNumberField(TEXT("guest_entity"), S.GuestEntity);
    Live->SetNumberField(TEXT("host_entity"), S.HostEntity);
    Live->SetNumberField(TEXT("applied"), S.Applied);
    Live->SetNumberField(TEXT("rejected"), S.Rejected);
    Live->SetNumberField(TEXT("combat_stage"), S.CombatStage);
    Live->SetNumberField(TEXT("guest_sent_frames"), S.GuestSentFrames);
    Live->SetObjectField(TEXT("guest_baseline_wire_feet"), CoopDiagnosticVector(S.BaselineGuestSentFeet));
    Live->SetObjectField(TEXT("guest_last_sent_wire_feet"), CoopDiagnosticVector(S.LastGuestSentFeet));
    Live->SetNumberField(TEXT("guest_last_sent_wire_hp"), S.LastGuestSentHP);
    Live->SetObjectField(TEXT("legacy_goal_ei"), CoopDiagnosticVector(FVector(S.Goal.X, S.Goal.Y, 0)));
    Live->SetObjectField(TEXT("guest"), CoopDiagnosticActor(Guest, Target));
    Live->SetObjectField(TEXT("target"), CoopDiagnosticActor(Target, Guest));
    Live->SetNumberField(TEXT("distance_cm"), Guest && Target ? FVector::Dist2D(Guest->GetActorLocation(), Target->GetActorLocation()) : -1);
    if (Guest && Target)
    {
        const FVector Delta = Target->GetActorLocation() - Guest->GetActorLocation();
        Live->SetNumberField(TEXT("angle_error_degrees"), FMath::Abs(FMath::FindDeltaAngleDegrees(Guest->GetActorRotation().Yaw, Delta.Rotation().Yaw)));
        const auto AI = Cast<AEIUnitAI>(Guest->GetController());
        const auto Capsule = Guest->GetCapsuleComponent();
        if (AI && Capsule && Delta.Size2D() > UE_KINDA_SMALL_NUMBER)
        {
            const float Remaining = FMath::Max(0.f, float(Delta.Size2D()) - AI->Reach(Target) + 5.f);
            FHitResult Hit;
            FCollisionQueryParams Params(SCENE_QUERY_STAT(EICoopDiagnosticContact), false, Guest);
            const FVector End = Guest->GetActorLocation() + Delta.GetSafeNormal2D() * Remaining;
            const bool Blocked = GetWorld()->SweepSingleByProfile(Hit, Guest->GetActorLocation(), End, FQuat::Identity,
                Capsule->GetCollisionProfileName(), FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), Capsule->GetScaledCapsuleHalfHeight()), Params);
            Live->SetBoolField(TEXT("contact_step_blocked"), Blocked);
            Live->SetNumberField(TEXT("contact_step_cm"), Remaining);
            Live->SetNumberField(TEXT("contact_step_hit_cm"), Blocked ? Hit.Distance : -1);
            Live->SetStringField(TEXT("contact_step_blocker"), Hit.GetActor() ? Hit.GetActor()->GetName() : FString());
            Live->SetStringField(TEXT("contact_step_component"), Hit.GetComponent() ? Hit.GetComponent()->GetName() : FString());
        }
    }
    Json->SetObjectField(TEXT("live"), Live);
}
