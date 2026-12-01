// Native scheduling regression. The animation seam is a real unit action lock;
// the AI tick, follow/swarm decisions and path requests are production code.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIHostilitySubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationData.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignLockedFollowSwarmTest, "CursedLands.Campaign.AI.LockedFollowSwarm",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
        EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignLockedFollowSwarmTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated scheduling world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestNotNull(TEXT("native hostility"), Hostility)) return false;
    constexpr float Step = ei::play::LogicTick;

    struct FSubject
    {
        AEIUnit* Unit = nullptr;
        AEIUnitAI* AI = nullptr;
    };
    const auto Spawn = [&](const FVector& At, bool bParty = true)
    {
        FSubject S;
        const FTransform Transform(At);
        S.Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!S.Unit) return S;
        S.Unit->AutoPossessAI = EAutoPossessAI::Disabled;
        S.Unit->bPlayerUnit = bParty;
        S.Unit->Side = bParty ? 0 : 1;
        S.Unit->FinishSpawning(Transform);
        S.Unit->HP = S.Unit->Stats.MaxHP = 100.0f;
        S.Unit->SetActorEnableCollision(false);
        if (bParty)
        {
            S.AI = World->SpawnActor<AEIUnitAI>();
            if (S.AI) S.AI->Possess(S.Unit);
        }
        Hostility->Register(S.Unit, 0.0f);
        if (bParty) Hostility->RestoreMask(S.Unit, {1});
        return S;
    };
    const auto RequestRoute = [](const FSubject& Subject)
    {
        const FVector Start = Subject.Unit->GetNavAgentLocation();
        const TArray<FVector> Points{Start, Start + FVector(2400, 0, 0)};
        FNavPathSharedPtr Path(new FNavigationPath(Points));
        FAIMoveRequest Request(Points.Last());
        Request.SetAcceptanceRadius(10.0f);
        Request.SetReachTestIncludesAgentRadius(false);
        Request.SetReachTestIncludesGoalRadius(false);
        return Subject.AI->GetPathFollowingComponent()->RequestMove(Request, Path);
    };
    // The path planner is independent of this test. The route is a genuine
    // engine request, admitted into the same order state that OrderSwarm sets.
    const auto StartSwarm = [&](const FSubject& Subject, const FVector& Point)
    {
        const auto Id = RequestRoute(Subject);
        Subject.AI->State = AEIUnitAI::EState::Ordered;
        Subject.AI->bSwarm = true;
        Subject.AI->SwarmPoint = Point;
        Subject.AI->OrderGoal = Subject.Unit->GetActorLocation() + FVector(2400, 0, 0);
        Subject.AI->SwarmIn = 0.0f;
        return Id;
    };

    const auto Leader = Spawn(FVector(0, 0, 200));
    const auto Trailing = Spawn(FVector(-1500, 0, 200));
    if (!TestTrue(TEXT("native cohesion actors"), Leader.AI && Trailing.AI)) return false;
    Trailing.AI->OrderFollow(Leader.Unit);
    const FAIRequestID CohesionRoute = StartSwarm(Leader, Leader.Unit->GetActorLocation());
    if (!TestTrue(TEXT("swarm has a real moving path"), CohesionRoute.IsValid()
        && Leader.AI->GetMoveStatus() == EPathFollowingStatus::Moving)) return false;
    Leader.AI->Tick(Step);
    if (!TestTrue(TEXT("far follower establishes a real cohesion hold"), Leader.AI->bSwarmWaiting
        && Leader.AI->GetMoveStatus() == EPathFollowingStatus::Paused)) return false;

    Leader.Unit->HoldActionAtLeast(0.5f);
    Trailing.Unit->SetActorLocation(FVector(-150, 0, 200));
    Leader.AI->Tick(Step);
    TestTrue(TEXT("near follower cannot release the path during a reaction"), Leader.AI->bSwarmWaiting
        && Leader.AI->GetMoveStatus() == EPathFollowingStatus::Paused && Leader.AI->GetCurrentMoveRequestID() == CohesionRoute);
    Leader.Unit->HoldActionAtMost(0.0f);
    Leader.AI->Tick(0.0f);
    TestTrue(TEXT("due cohesion check resumes the same request on the first eligible frame"),
        !Leader.AI->bSwarmWaiting && Leader.AI->GetMoveStatus() == EPathFollowingStatus::Moving
        && Leader.AI->GetCurrentMoveRequestID() == CohesionRoute);

    const int32 Waits = Leader.AI->SwarmWaits;
    Leader.Unit->HoldActionAtLeast(0.5f);
    Trailing.Unit->SetActorLocation(FVector(-1500, 0, 200));
    Leader.AI->Tick(Step);
    TestTrue(TEXT("far follower does not announce a new wait during a reaction"), !Leader.AI->bSwarmWaiting
        && Leader.AI->SwarmWaits == Waits && Leader.AI->GetMoveStatus() == EPathFollowingStatus::Paused);
    Leader.Unit->HoldActionAtMost(0.0f);
    Leader.AI->Tick(0.0f);
    TestTrue(TEXT("eligible far follower establishes exactly one new cohesion wait"),
        Leader.AI->bSwarmWaiting && Leader.AI->SwarmWaits == Waits + 1
        && Leader.AI->GetMoveStatus() == EPathFollowingStatus::Paused);

    const auto Follow = Spawn(FVector(0, 5000, 200));
    const auto Followed = Spawn(FVector(-170, 5000, 200));
    const auto FollowEnemy = Spawn(FVector(100, 5000, 200), false);
    if (!TestTrue(TEXT("native follow actors"), Follow.AI && Followed.AI && FollowEnemy.Unit)) return false;
    Follow.Unit->bAggressive = true;
    Follow.AI->OrderFollow(Followed.Unit);
    Follow.Unit->HoldActionAtLeast(0.5f);
    Followed.AI->OrderAttack(FollowEnemy.Unit);
    if (!TestEqual(TEXT("real party call exposes the follow candidate"), Follow.AI->PartyCallTarget(), FollowEnemy.Unit)) return false;
    Follow.AI->Tick(Step);
    TestTrue(TEXT("follower retains its leader and no target during the reaction"), Follow.AI->FollowsPartyLeader()
        && !Follow.AI->CurrentTarget() && Follow.AI->PartyFollowEngages == 0);
    Followed.AI->ScriptStop();
    Follow.Unit->HoldActionAtMost(0.0f);
    Follow.AI->Tick(0.0f);
    TestTrue(TEXT("a party call withdrawn before expiry was never acted on"),
        Follow.AI->FollowsPartyLeader() && !Follow.AI->CurrentTarget() && Follow.AI->PartyFollowEngages == 0);

    Followed.AI->OrderAttack(FollowEnemy.Unit);
    Follow.Unit->HoldActionAtLeast(0.5f);
    Follow.AI->Tick(Step);
    TestEqual(TEXT("persistent call also waits while locked"), Follow.AI->PartyFollowEngages, 0);
    Follow.Unit->HoldActionAtMost(0.0f);
    Follow.AI->Tick(0.0f);
    TestEqual(TEXT("persistent call engages on first eligible frame"), Follow.AI->PartyFollowEngages, 1);

    const auto Swarm = Spawn(FVector(0, 10000, 200));
    const auto SwarmEnemy = Spawn(FVector(100, 10000, 200), false);
    if (!TestTrue(TEXT("native swarm actors"), Swarm.AI && SwarmEnemy.Unit)) return false;
    const auto SwarmRoute = StartSwarm(Swarm, SwarmEnemy.Unit->GetActorLocation());
    if (!TestTrue(TEXT("second actual path request"), SwarmRoute.IsValid())) return false;
    Swarm.Unit->HoldActionAtLeast(0.5f);
    Swarm.AI->Notice(SwarmEnemy.Unit);
    if (!TestEqual(TEXT("real swarm selection sees the noticed enemy"), Swarm.AI->SwarmTarget(), SwarmEnemy.Unit)) return false;
    Swarm.AI->Tick(Step);
    TestTrue(TEXT("swarm keeps its original route and no target while locked"), Swarm.AI->IsSwarming()
        && !Swarm.AI->CurrentTarget() && Swarm.AI->SwarmEngages == 0
        && Swarm.AI->GetCurrentMoveRequestID() == SwarmRoute
        && Swarm.AI->GetMoveStatus() == EPathFollowingStatus::Paused);
    Swarm.AI->Noticed.Remove(SwarmEnemy.Unit);
    Swarm.Unit->HoldActionAtMost(0.0f);
    Swarm.AI->Tick(0.0f);
    TestTrue(TEXT("transient sighting does not replace the resumed swarm route"), Swarm.AI->IsSwarming()
        && Swarm.AI->SwarmEngages == 0 && Swarm.AI->GetCurrentMoveRequestID() == SwarmRoute
        && Swarm.AI->GetMoveStatus() == EPathFollowingStatus::Moving);

    Swarm.Unit->HoldActionAtLeast(0.5f);
    Swarm.AI->Notice(SwarmEnemy.Unit);
    Swarm.AI->Tick(Step);
    TestEqual(TEXT("known enemy stays pending during the second reaction"), Swarm.AI->SwarmEngages, 0);
    Swarm.Unit->HoldActionAtMost(0.0f);
    Swarm.AI->Tick(0.0f);
    TestTrue(TEXT("persistent enemy replaces swarm on first eligible frame"), !Swarm.AI->IsSwarming()
        && Swarm.AI->SwarmEngages == 1 && Swarm.AI->GetCurrentMoveRequestID() != SwarmRoute);
    return true;
}
#endif
