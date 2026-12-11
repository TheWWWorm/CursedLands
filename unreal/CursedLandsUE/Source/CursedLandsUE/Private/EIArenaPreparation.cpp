#include "EIArenaState.h"
#include "EIArenaOnline.h"
#include "EIArenaText.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIMapActor.h"
#include "EIFigureComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NavigationSystem.h"
#include "NavigationPath.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationData.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "Engine/World.h"

namespace
{
constexpr float PlacementProjectionTolerance = 30.0f;
constexpr float ExactArrivalDistance = 3.0f;
// OrderMove accepts a point within 20 cm of its projected navigation goal.
constexpr float PreparationArrivalTolerance = PlacementProjectionTolerance + 20.0f;

FVector ArenaPreparationPoint(int Player,ei::arena::Point P){auto V=ei::arena::boardWorld(Player,P);return FVector(V.x*100,-V.y*100,0);}
void RequestPreparationMove(AEIUnit& Unit, UPathFollowingComponent* Path, const FVector& Destination)
{
    if (Path) Path->SetLastMoveAtGoal(false);
    Unit.MoveTo(Destination, true);
}

void FinishPreparationMove(AEIUnit& Unit)
{
    if (auto* AI = Cast<AEIUnitAI>(Unit.GetController())) AI->ScriptStop();
    Unit.GetCharacterMovement()->StopMovementImmediately();
    Unit.CustomTimeDilation = 1;
    Unit.SetActorRotation(FRotator(0, Unit.Side == 1 ? 0 : 180, 0));
}
// AUD-7786569: a board this seat does not show has no walk-in to watch. Godot (arena_pve_match.gd formation_motion
// .settle) puts its movers on their slots; before, hidden boards searched walk-in origins and routes and retried
// standing movers every 250 ms. Each seat decides from its own view (preparation is shown locally on every seat).
void SettlePreparationMove(UWorld* World, AEIUnit& Unit, const FVector& Destination)
{
    FVector At(Destination.X, Destination.Y, Unit.GetActorLocation().Z);
    auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    FNavLocation Projected;
    if (Nav && Nav->ProjectPointToNavigation(FVector(Destination.X, Destination.Y, Destination.Z), Projected, FVector(35, 35, 250)))
        At.Z = Projected.Location.Z + Unit.GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2;
    Unit.SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
    FinishPreparationMove(Unit);
}
bool ArenaSamePlacement(const FEIArenaPlacement& A,const FEIArenaPlacement& B){return A.Core.team==B.Core.team&&(A.Core.team==0?A.Core.uid==B.Core.uid:A.EnemySlot==B.EnemySlot);}
}
bool AEIArenaGameMode::PlacementTakes(const ei::arena::Point& Point)const{return PlacementError(0,0,Point).IsEmpty();}
FString AEIArenaGameMode::PlacementError(int32 Player,int32 Uid,ei::arena::Point Point,float Radius)const{
    if(!ei::arena::deployContains(Point))return EIArenaText::T(TEXT("Deploy inside the blue half of the battlefield."));
    if(!ei::arena::insideBoard(Point,Radius))return EIArenaText::T(TEXT("Place creatures inside the arena boundary."));
    auto It=Arena->Boards.find(Player);if(It==Arena->Boards.end()||!It->second)return EIArenaText::T(TEXT("Choose clear ground for this creature."));auto& Board=*It->second;
    const auto& Company=Arena->Mode?static_cast<const ei::arena::Tournament*>(Run())->company(Player):*Run();
    if(Uid>0){auto Spacing=Company.spacingError(Uid,Point);if(!Spacing.empty())return EIArenaText::T(Spacing);}
    AEIUnit* Except=nullptr;for(auto& A:Board.Actors)if(auto U=A->Unit.Get();U&&U->IsAlive()){if(A->Placement.Core.team==0&&A->Placement.Core.uid==Uid&&Uid>0){Except=U;continue;}if(Point.distance(A->Placement.Core.point)<Radius+U->BodyRadius()/100+.25)return EIArenaText::T(TEXT("Leave more space between creatures."));}
    auto Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());auto NavData=Nav?Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate):nullptr;if(!Nav||!NavData)return EIArenaText::T(TEXT("Choose clear ground for this creature."));
    auto AI=Except?Cast<AEIUnitAI>(Except->GetController()):nullptr;auto Filter=AI?AI->GetDefaultNavigationFilterClass():TSubclassOf<UNavigationQueryFilter>();auto Query=UNavigationQueryFilter::GetQueryFilter(*NavData,AI?static_cast<UObject*>(AI):const_cast<AEIArenaGameMode*>(this),Filter);
    FNavLocation Projected;FVector Destination=ArenaPreparationPoint(Player,Point);if(!Nav->ProjectPointToNavigation(Destination,Projected,FVector(35,35,250),NavData,Query)||FVector::Dist2D(Destination,Projected.Location)>PlacementProjectionTolerance)return EIArenaText::T(TEXT("Choose clear ground for this creature."));
    if(Except){auto Path=UNavigationSystemV1::FindPathToLocationSynchronously(GetWorld(),Except->GetActorLocation(),Destination,Except,Filter);if(!Path||!Path->IsValid()||Path->PathPoints.IsEmpty()||FVector::Dist2D(Path->PathPoints.Last(),Destination)>PlacementProjectionTolerance)return EIArenaText::T(TEXT("Choose clear ground for this creature."));}return FString();
}
void AEIArenaGameMode::PrepareMove(FEIArenaBoard& B,AEIUnit* U,const FVector& Destination,bool Entering){
    auto AI=U?Cast<AEIUnitAI>(U->GetController()):nullptr;if(!U||!AI)return;
    if(!PreparationShown(B.Player)){B.PreparationMoves.Remove(U);SettlePreparationMove(GetWorld(),*U,Destination);++Arena->HiddenSettles;return;}
    auto Move=U->GetCharacterMovement();if(Entering){auto Target=ei::arena::boardLocal(B.Player,{Destination.X/100,-Destination.Y/100});auto Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());bool Found=false;
        for(float Distance:{8.f,6.f,4.f,2.f,1.f,-1.f,-2.f,-4.f,-6.f,-8.f}){for(float Side:{0.f,-2.f,2.f,-4.f,4.f}){ei::arena::Point P{FMath::Clamp(Target.x+(U->Side==1?-1:1)*Distance,13.5,50.5),FMath::Clamp(Target.y+Side,13.5,50.5)};bool Clear=true;for(auto& A:B.Actors)if(auto Other=A->Unit.Get();Other&&Other!=U&&Other->IsAlive()){auto Q=ei::arena::boardLocal(B.Player,{Other->FeetLocation().X/100,-Other->FeetLocation().Y/100});if(P.distance(Q)<(U->BodyRadius()+Other->BodyRadius())/100+.2){Clear=false;break;}}FNavLocation Projected;FVector At=ArenaPreparationPoint(B.Player,P);if(!Clear||!Nav||!Nav->ProjectPointToNavigation(At,Projected,FVector(35,35,250))||FVector::Dist2D(At,Projected.Location)>PlacementProjectionTolerance)continue;auto Route=UNavigationSystemV1::FindPathToLocationSynchronously(GetWorld(),Projected.Location,Destination,U,AI->GetDefaultNavigationFilterClass());if(!Route||!Route->IsValid()||Route->PathPoints.IsEmpty()||FVector::Dist2D(Route->PathPoints.Last(),Destination)>PlacementProjectionTolerance)continue;U->SetActorLocation(FVector(At.X,At.Y,Projected.Location.Z+U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+2),false,nullptr,ETeleportType::TeleportPhysics);Found=true;break;}if(Found)break;}}
    if(FVector::Dist2D(U->FeetLocation(), Destination) < ExactArrivalDistance)
    {
        if (B.PreparationMoves.Remove(U)) FinishPreparationMove(*U);
        return;
    }
    U->SetActorTickEnabled(true);
    AI->SetActorTickEnabled(false);
    Move->SetMovementMode(MOVE_Walking);
    U->CustomTimeDilation = FMath::Clamp(U->RunSpeed * .01f * 3.5f, 7.f, 14.f) / FMath::Max(.05f, U->RunSpeed * .01f);
    // CL-577: the walk is registered first. UEIGridNav::AppliesTo takes a preparation move only for a unit in
    // PreparationMoves; requested before, a standing unit's order went to Recast, which cannot move the grid's
    // bodies, and stayed 'Moving' at a standstill (the retry waits for Idle) until a board rebuild ordered it again.
    B.PreparationMoves.Add(U, Destination);
    RequestPreparationMove(*U, AI->GetPathFollowingComponent(), Destination);
}

bool AEIArenaGameMode::PreparationShown(int32 Player) const
{
    return Arena && (Arena->bOverview || Player == Arena->Watched);
}

bool AEIArenaGameMode::PreparationWalking(const AEIUnit* Unit) const
{
    const FEIArenaBoard* B = Unit ? BoardFor(Unit) : nullptr;
    return B && B->PreparationMoves.Contains(const_cast<AEIUnit*>(Unit));
}

void AEIArenaGameMode::AdvancePreparation(float Real)
{
    for (auto& Pair : Arena->Boards)
    {
        if (!Pair.second) continue;
        auto& Board = *Pair.second;
        if (!PreparationShown(Board.Player))
        {
            // The view left the board mid-walk: its movers take their slots (AUD-7786569).
            for (auto It = Board.PreparationMoves.CreateIterator(); It; ++It)
            {
                if (AEIUnit* Unit = It.Key().Get()) {SettlePreparationMove(GetWorld(), *Unit, It.Value());++Arena->HiddenSettles;}
                It.RemoveCurrent();
            }
            continue;
        }
        Board.MoveRetry += Real;
        const bool bRetry = Board.MoveRetry >= .25f;
        if (bRetry) Board.MoveRetry = 0;
        for (auto It = Board.PreparationMoves.CreateIterator(); It; ++It)
        {
            AEIUnit* Unit = It.Key().Get();
            if (!Unit)
            {
                It.RemoveCurrent();
                continue;
            }
            auto* AI = Cast<AEIUnitAI>(Unit->GetController());
            auto* Path = AI ? AI->GetPathFollowingComponent() : nullptr;
            const FVector Feet = Unit->FeetLocation();
            const FVector Target(It.Value().X, It.Value().Y, Feet.Z);
            const bool bReachedSlot = Path && Path->DidMoveReachGoal()
                && Path->HasReached(Target, EPathFollowingReachMode::ExactLocation, PreparationArrivalTolerance);
            if (FVector::Dist2D(Feet, Target) < ExactArrivalDistance || bReachedSlot)
            {
                FinishPreparationMove(*Unit);
                It.RemoveCurrent();
            }
            else if (bRetry && Path && Path->GetStatus() == EPathFollowingStatus::Idle && Unit->GetVelocity().Size2D() < 1)
            {
                RequestPreparationMove(*Unit, Path, It.Value());
            }
        }
    }
}

void AEIArenaGameMode::ReconcileBoard(FEIArenaBoard& B,bool Opponents){
    auto League=Arena->Mode?static_cast<ei::arena::Tournament*>(Run()):nullptr;auto& Company=League?League->company(B.Player):*Run();B.RoundArmy=Company.army;B.Opponents.clear();std::vector<FEIArenaPlacement> Wanted;for(auto P:ei::arena::formationFor(B.RoundArmy,0))Wanted.push_back({P,-1});std::vector<ei::arena::Placement> Enemy;
    if(League){int Other=League->opponentFor(B.Player);if(Other>=0)B.Opponents=League->company(Other).army;if(Opponents)Enemy=Other<0?ei::arena::enemies(Run()->wave,Run()->runSeed,Arena->Content->stateContent()):ei::arena::formationFor(B.Opponents,1);}else Enemy=ei::arena::enemies(Run()->wave,Run()->runSeed,Arena->Content->stateContent(),Run()->challenge);
    int Slot=0;for(auto P:Enemy)Wanted.push_back({P,Slot++});B.MissingFighters=0;if(B.Effects)B.Effects->stop();B.Effects.reset();
    for(auto It=B.Actors.begin();It!=B.Actors.end();){auto& A=**It;auto P=std::find_if(Wanted.begin(),Wanted.end(),[&A](const auto& V){return ArenaSamePlacement(A.Placement,V)&&ei::arena::keepsFighter(A.Placement.Core,V.Core);});if(P==Wanted.end()){if(auto U=A.Unit.Get()){B.PreparationMoves.Remove(U);Arena->Membership.Remove(U);Units.Remove(U);if(auto AI=U->GetController())AI->Destroy();U->Destroy();}It=B.Actors.erase(It);}else ++It;}
    B.World.actors.clear();for(auto& A:B.Actors)B.World.actors.push_back(&A->View);B.Rng.reseed(uint64(League?League->boardSeed(B.Player):Company.battleSeed()));
    for(auto& P:Wanted){auto It=std::find_if(B.Actors.begin(),B.Actors.end(),[&P](const auto& A){return ArenaSamePlacement(A->Placement,P);});const bool New=It==B.Actors.end();AEIUnit* U=New?SpawnFighter(B,P):(*It)->Unit.Get();if(!U){++B.MissingFighters;continue;}FEIArenaActor* A=nullptr;for(auto& Candidate:B.Actors)if(Candidate->Unit.Get()==U){A=Candidate.get();break;}if(!A)continue;A->Placement=P;A->View.item=P.Core.item;auto Target=ArenaPreparationPoint(B.Player,P.Core.point);
        if (Opponents)
        {
            // Starting a round can interrupt a fighter on its way to a new slot.
            FinishPreparationMove(*U);
            U->SetActorLocation(Target + FVector(0, 0, U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2),
                                false, nullptr, ETeleportType::TeleportPhysics);
        }
        else
        {
            PrepareMove(B, U, Target, New);
        }
    }
    if(Opponents)B.PreparationMoves.Reset();ApplyEffects(B,!Opponents);B.Rng.reseed(uint64(League?League->boardSeed(B.Player):Company.battleSeed()));
}
