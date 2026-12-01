#include "EIPathFollowingComponent.h"
#include "EIGridNav.h"
#include "EIUnit.h"
#include "NavigationData.h"

void UEIPathFollowingComponent::FinishGridMove(bool bArrived)
{
    if (Status==EPathFollowingStatus::Moving || Status==EPathFollowingStatus::Paused)
        OnPathFinished(FPathFollowingResult(bArrived?EPathFollowingResult::Success:EPathFollowingResult::Invalid,FPathFollowingResultFlags::None));
}

void UEIPathFollowingComponent::FailPostureRepath(FAIRequestID Request)
{
    if (GetCurrentRequestId().GetID()==Request.GetID() && Status!=EPathFollowingStatus::Idle)
        OnPathFinished(FPathFollowingResult(EPathFollowingResult::Invalid,FPathFollowingResultFlags::None));
}

void UEIPathFollowingComponent::FollowPathSegment(float DeltaTime)
{
    if (!bGridMotor) Super::FollowPathSegment(DeltaTime);
}

void UEIPathFollowingComponent::UpdatePathSegment()
{
    if (!bGridMotor) Super::UpdatePathSegment();
}

void UEIPathFollowingComponent::OnPathFinished(const FPathFollowingResult& Result)
{
    if (bGridMotor)
        if (const AController* Owner=Cast<AController>(GetOwner()))
            if (AEIUnit* Unit=Cast<AEIUnit>(Owner->GetPawn()))
                if (UEIGridNav* Grid=UEIGridNav::Get(this))
                    Grid->EndMove(Unit,Result.HasFlag(FPathFollowingResultFlags::NewRequest));  // GH-263
    Super::OnPathFinished(Result);
}

bool UEIPathFollowingComponent::HasReachedDestination(const FVector& CurrentLocation) const
{
    const bool bReached=Super::HasReachedDestination(CurrentLocation);
    // UE5.8 can test CurrentDestination while it is still an intermediate
    // corner (or a moving actor's stale destination). Preserve the engine's
    // partial/tethered/clamped policies, otherwise verify its Success against
    // the final goal through the same native request reach API.
    if (!bReached || !Path.IsValid() || Path->IsPartial() ||
        !bMoveToGoalOnLastSegment || bMoveToGoalClampedToNavigation)
        return bReached;
    FAIMoveRequest Final;
    if (AActor* Goal=GetMoveGoal()) Final.SetGoalActor(Goal);
    else Final.SetGoalLocation(GetPathDestination());
    Final.SetAcceptanceRadius(GetFinalAcceptanceRadius(*Path,OriginalMoveRequestGoalLocation));
    Final.SetReachTestIncludesAgentRadius(bReachTestIncludesAgentRadius);
    Final.SetReachTestIncludesGoalRadius(bReachTestIncludesGoalRadius);
    return HasReached(Final);
}
