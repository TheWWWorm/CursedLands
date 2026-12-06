#include "EIPartyFollowPath.h"
#include "AIController.h"
#include "EIGridNav.h"
#include "EIUnit.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationData.h"
#include "NavigationSystem.h"

bool EIPartyFollowPath::Sample(const AAIController& Leader, ei::partyfollow::Prediction& Out)
{
    const APawn* Pawn=Leader.GetPawn();
    const UPathFollowingComponent* PFC=Leader.GetPathFollowingComponent();
    if (!Pawn || !PFC || PFC->GetStatus()!=EPathFollowingStatus::Moving ||
        !PFC->HasValidPath() || PFC->HasStartedNavLinkMove()) return false;
    // A grid walk has the remake's own forecast: its spline's future_pos, also while the leader turns before it or
    // waits on it at zero speed (AUD-dd3f833).
    if (UEIGridNav* Grid=UEIGridNav::Get(&Leader); Grid && Grid->Applies())
        return Grid->PredictMove(Cast<AEIUnit>(Pawn),Out);
    const FNavPathSharedPtr Path=PFC->GetPath();
    if (Path->IsPartial() || Path->IsWaitingForRepath() || Path->ContainsAnyCustomLink()) return false;
    const auto& Points=Path->GetPathPoints();
    const int32 Next=int32(PFC->GetNextPathIndex());
    if (!Points.IsValidIndex(Next)) return false;
    // Read the real current segment target (offset/moving-goal adjusted), then
    // the remaining native route. Never run a second planner for predictions.
    TArray<ei::Vec2,TInlineAllocator<32>> Route;
    const FVector Target=PFC->GetCurrentTargetLocation();
    if (Target.ContainsNaN()) return false;
    Route.Add({float(Target.X/100),float(Target.Y/100)});
    for (int32 I=Next+1;I<Points.Num();++I)
    {
        const FVector V=Points[I].Location;
        if (V.ContainsNaN()) return false;
        Route.Add({float(V.X/100),float(V.Y/100)});
    }
    const FVector At=Pawn->GetActorLocation();
    // future_pos walks the path at the unit's speed(): its own when it stands for the moment (AUD-dd3f833).
    float Speed=float(Pawn->GetVelocity().Size2D()/100);
    if (Speed<=0 && Pawn->GetMovementComponent()) Speed=float(Pawn->GetMovementComponent()->GetMaxSpeed()/100);
    if (!FMath::IsFinite(Speed) || Speed<=0) return false;
    Out=ei::partyfollow::sampleSegments({float(At.X/100),float(At.Y/100)},
        Route.GetData(),size_t(Route.Num()),Speed,ei::play::LogicTick);
    return true;
}

bool EIPartyFollowPath::Admit(const FNavigationPath& Path,const FVector& Goal,float LimitMetres)
{
    if (!FMath::IsFinite(LimitMetres) || LimitMetres<=0 || !Path.IsValid() ||
        Path.IsPartial() || Path.IsWaitingForRepath() || Path.DidSearchReachedLimit() ||
        Path.ContainsAnyCustomLink() || Path.GetPathPoints().IsEmpty()) return false;
    const double Cost=Path.GetCost(),Length=Path.GetLength();
    // A zero-cost generic path is not evidence of a bounded Recast search.
    return FMath::IsFinite(Cost) && Cost>0 && Cost<=LimitMetres*100.0 &&
        FMath::IsFinite(Length) && Length<=LimitMetres*100.0 &&
        FVector::DistSquared2D(Path.GetPathPoints().Last().Location,Goal)<0.1*10000;
}

FNavPathSharedPtr EIPartyFollowPath::Plan(AAIController& Follower,const FVector& Goal,float LimitMetres)
{
    if (UEIGridNav* Grid=UEIGridNav::Get(&Follower); Grid && Grid->Applies())
    {
        // _follow_step_aside: the preliminary move's table, the same admission as below.
        const AEIUnit* Unit=Cast<AEIUnit>(Follower.GetPawn());
        if (!Unit || Goal.ContainsNaN() || !FMath::IsFinite(LimitMetres) || LimitMetres<=0) return {};
        EINavQuery::FPathOptions Options;
        Options.LimitM=LimitMetres; Options.bWetFlat=true; Options.bPoints=true;
        EINavQuery::FPath Route;
        if (!Grid->QueryPath(Unit,Unit->GetActorLocation(),Goal,Options,Route) || !Route.bFits ||
            FVector::DistSquared2D(Route.End,Goal)>=0.1*10000) return {};
        FNavPathSharedPtr Walk=MakeShared<FNavigationPath>(Route.Points,nullptr);
        Walk->MarkReady();
        return Walk;
    }
    auto* Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(Follower.GetWorld());
    if (!Nav || Nav->IsNavigationBuildInProgress() || !Follower.GetPawn() ||
        Goal.ContainsNaN() || !FMath::IsFinite(LimitMetres) || LimitMetres<=0) return {};
    FAIMoveRequest Move(Goal);
    Move.SetUsePathfinding(true); Move.SetAllowPartialPath(false);
    Move.SetAcceptanceRadius(20); Move.SetReachTestIncludesAgentRadius(false);
    Move.SetReachTestIncludesGoalRadius(false);
    FPathFindingQuery Query;
    if (!Follower.BuildPathfindingQuery(Move,Query) || !Query.NavData.IsValid()) return {};
    FNavLocation End;
    if (!Nav->ProjectPointToNavigation(Goal,End,FVector(31.6,31.6,400),
        Query.NavData.Get(),Query.QueryFilter) || FVector::DistSquared2D(Goal,End.Location)>=0.1*10000) return {};
    Query.EndLocation=End.Location;
    Query.CostLimit=LimitMetres*100.0;
    Query.SetAllowPartialPaths(false).SetRequireNavigableEndLocation(true);
    const FPathFindingResult Result=Nav->FindPathSync(Query);
    return Result.IsSuccessful() && Result.Path.IsValid() && Admit(*Result.Path,Goal,LimitMetres)
        ? Result.Path : FNavPathSharedPtr{};
}
