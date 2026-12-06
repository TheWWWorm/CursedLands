// Engine-seam coverage only: this is NOT an actor collision/locomotion proof.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIPartyFollowPath.h"
#include "EIUnitAI.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationData.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <limits>

namespace {
struct FFollowCostPath : FNavigationPath
{
    double Cost=500;
    explicit FFollowCostPath(const TArray<FVector>& Points):FNavigationPath(Points) {}
    virtual FVector::FReal GetCostFromIndex(int32) const override { return Cost; }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPartyFollowPathTest,"CursedLands.Campaign.Follow.PathForecast",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)
bool FEIPartyFollowPathTest::RunTest(const FString& Parameters)
{
    if (!TestNotNull(TEXT("engine context registry"),GEngine)) return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,
        true,ERHIFeatureLevel::Num,&Init);
    if (!TestNotNull(TEXT("isolated forecast world"),World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    const FTransform At(FVector(1000,1000,300));
    AEIUnit* Leader=World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),At,
        nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!TestNotNull(TEXT("real leader actor"),Leader)) return false;
    Leader->AutoPossessAI=EAutoPossessAI::Disabled; Leader->FinishSpawning(At);
    Leader->SetActorEnableCollision(false); Leader->SetActorTickEnabled(false);
    Leader->GetCharacterMovement()->SetComponentTickEnabled(false);
    Leader->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    Leader->GetCharacterMovement()->Velocity=FVector(200,0,0);
    AEIUnitAI* AI=World->SpawnActor<AEIUnitAI>();
    if (!TestNotNull(TEXT("real production AI controller"),AI)) return false;
    AI->SetActorTickEnabled(false); AI->Possess(Leader);
    TestTrue(TEXT("possession restart clears the pre-possess velocity seed"),Leader->GetVelocity().IsNearlyZero());
    UPathFollowingComponent* PFC=AI->GetPathFollowingComponent();
    if (!TestNotNull(TEXT("actual native path-follow component"),PFC)) return false;
    const FVector Start=Leader->GetNavAgentLocation();
    TArray<FVector> Route{Start,Start+FVector(100,0,0),Start+FVector(100,300,0)};
    FNavPathSharedPtr Path(new FNavigationPath(Route));
    FAIMoveRequest Move(Route.Last());
    Move.SetAcceptanceRadius(20); Move.SetReachTestIncludesAgentRadius(false);
    Move.SetReachTestIncludesGoalRadius(false);
    if (!TestTrue(TEXT("native current route request accepted"),PFC->RequestMove(Move,Path).IsValid())) return false;
    TestEqual(TEXT("actual PFC moving status"),int32(PFC->GetStatus()),int32(EPathFollowingStatus::Moving));
    if (!TestTrue(TEXT("current request retains the supplied native path"),PFC->GetPath()==Path && PFC->HasValidPath())) return false;
    TestFalse(TEXT("fixture path is complete"),Path->IsPartial());
    TestFalse(TEXT("fixture path is not waiting for repath"),Path->IsWaitingForRepath());
    TestFalse(TEXT("fixture path has no custom links"),Path->ContainsAnyCustomLink());
    TestFalse(TEXT("fixture is not traversing a nav link"),PFC->HasStartedNavLinkMove());
    TestTrue(TEXT("actual next native segment exists"),Path->GetPathPoints().IsValidIndex(int32(PFC->GetNextPathIndex())));
    TestFalse(TEXT("current native segment target is finite"),PFC->GetCurrentTargetLocation().ContainsNaN());
    ei::partyfollow::Prediction P;
    // AUD-dd3f833 (game.exe 5d6f90, unit.gd future_pos): a leader on a move order that has not moved yet is walking
    // and is forecast along its route at its own speed (CL-600: this assertion still held the earlier rule, that a
    // leader at zero speed is not forecast).
    const float OwnSpeed=float(Leader->GetCharacterMovement()->GetMaxSpeed()/100);
    if (!TestTrue(TEXT("restarted stationary leader on a move order is forecast"),EIPartyFollowPath::Sample(*AI,P))) return false;
    TestTrue(FString::Printf(TEXT("at its own speed (%.2f m/s) along the route's first segment"),OwnSpeed),
        OwnSpeed>0 && FMath::Abs(P[1].x-(10+FMath::Min(1.0f,OwnSpeed*ei::play::LogicTick)))<.001f && FMath::Abs(P[1].y-10)<.001f);
    // Possess calls DispatchRestart(false), which clears movement velocity.
    // Seed controlled movement only after possession/request initialization;
    // APawn::GetVelocity reads this real movement component (no root-velocity fake).
    Leader->GetCharacterMovement()->Velocity=FVector(200,0,0);
    TestEqual(TEXT("pawn query observes post-request movement velocity"),float(Leader->GetVelocity().Size2D()),200.0f);
    if (!TestTrue(TEXT("native moving route actually sampled"),EIPartyFollowPath::Sample(*AI,P))) return false;
    TestTrue(TEXT("five ticks stay on first real segment"),FMath::Abs(P[5].x-10.55f)<.0001f && FMath::Abs(P[5].y-10)<.0001f);
    TestTrue(TEXT("forecast turns around native path corner"),FMath::Abs(P[10].x-11)<.0001f && FMath::Abs(P[10].y-10.1f)<.0001f);
    TestTrue(TEXT("P40 clamps to actual route end"),FMath::Abs(P[40].x-11)<.0001f && FMath::Abs(P[40].y-13)<.0001f);
    Leader->GetCharacterMovement()->Velocity=FVector(-200,0,0);
    TestTrue(TEXT("current velocity direction does not replace native route"),EIPartyFollowPath::Sample(*AI,P) && FMath::Abs(P[10].x-11)<.0001f);
    AI->StopMovement();
    TestFalse(TEXT("stopped route is not extrapolated from residual velocity"),EIPartyFollowPath::Sample(*AI,P));
    TestFalse(TEXT("no navigation context cannot authorize an aside"),EIPartyFollowPath::Plan(*AI,Route.Last(),10).IsValid());

    TArray<FVector> FiveMetres{Start,Start+FVector(500,0,0)};
    FFollowCostPath CostPath(FiveMetres);
    TestTrue(TEXT("complete bounded cost route admitted"),EIPartyFollowPath::Admit(CostPath,FiveMetres.Last(),10));
    TestFalse(TEXT("too expensive short route rejected"),EIPartyFollowPath::Admit(CostPath,FiveMetres.Last(),4));
    CostPath.Cost=1001;
    TestFalse(TEXT("terrain weighted travel cost bounded independently of length"),EIPartyFollowPath::Admit(CostPath,FiveMetres.Last(),10));
    CostPath.Cost=500; CostPath.SetIsPartial(true);
    TestFalse(TEXT("partial obstacle route cannot authorize an aside"),EIPartyFollowPath::Admit(CostPath,FiveMetres.Last(),10));
    CostPath.SetIsPartial(false);
    TestFalse(TEXT("wrong endpoint rejected"),EIPartyFollowPath::Admit(CostPath,FiveMetres.Last()+FVector(40,0,0),10));
    CostPath.Cost=0;
    TestFalse(TEXT("unknown zero navigation cost is not bounded search evidence"),EIPartyFollowPath::Admit(CostPath,FiveMetres.Last(),10));
    CostPath.Cost=std::numeric_limits<double>::infinity();
    TestFalse(TEXT("infinite navigation cost rejected"),EIPartyFollowPath::Admit(CostPath,FiveMetres.Last(),20));
    TestFalse(TEXT("fixture never starts gameplay actors"),World->HasBegunPlay());
    return true;
}
#endif
