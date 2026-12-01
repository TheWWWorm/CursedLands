#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Navigation/PathFollowingComponent.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptedLeaderFollowTest, "CursedLands.Campaign.AI.ScriptedLeaderFollow",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptedLeaderFollowTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance for native campaign Grid"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated native follow world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("actual campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Grid = UEIGridNav::Get(World);
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestTrue(TEXT("real campaign grid, map and hostility"), Mode && Grid && Grid->Applies() && Map && Hostility))
        return false;
    Mode->CurrentZone = TEXT("gz1g");
    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value)
    {
        for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2);
    Put(12, 2);
    Put(16, 2);
    Put(20, 256);
    Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("actual flat terrain"), Terrain != nullptr)) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});
    Mode->Map = Map;
    if (!TestTrue(TEXT("Grid ready for native walk and follow routes"), Grid->EnsureReady())) return false;

    struct FSubject { AEIUnit* Unit = nullptr; AEIUnitAI* AI = nullptr; };
    const auto Spawn = [&](const FVector& At, int32 Side, bool bParty, bool bController)
    {
        FSubject S;
        const FTransform Transform(FRotator::ZeroRotator, At);
        S.Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!S.Unit) return S;
        S.Unit->AutoPossessAI = EAutoPossessAI::Disabled;
        S.Unit->bPlayerUnit = bParty;
        S.Unit->Side = Side;
        S.Unit->FinishSpawning(Transform);
        S.Unit->HP = S.Unit->Stats.MaxHP = 100.0f;
        S.Unit->Body.empty = true;
        S.Unit->WalkSpeed = 240.0f;
        S.Unit->RunSpeed = 350.0f;
        S.Unit->TurnRate = 720.0f;
        S.Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        if (bController)
        {
            S.AI = World->SpawnActor<AEIUnitAI>();
            if (S.AI) S.AI->Possess(S.Unit);
        }
        Hostility->Register(S.Unit, 0.0f);
        if (bParty) Hostility->RestoreMask(S.Unit, {1});
        return S;
    };
    constexpr float Step = ei::play::LogicTick;
    const auto Run = [&](const TCHAR* Name, double LaneY, bool bPartyLeader, bool bAggressive)
    {
        const FString Label(Name);
        const auto Follower = Spawn(FVector(1000, LaneY, 150), 0, true, true);
        const auto Leader = Spawn(FVector(1800, LaneY, 150), bPartyLeader ? 0 : 2, bPartyLeader, true);
        const auto Caller = Spawn(FVector(1000, LaneY + 150, 150), 0, true, true);
        const auto Enemy = Spawn(FVector(1200, LaneY + 350, 150), 1, false, false);
        ON_SCOPE_EXIT
        {
            for (const FSubject& Subject : {Follower, Leader, Caller, Enemy})
            {
                if (IsValid(Subject.AI)) Subject.AI->Destroy();
                if (IsValid(Subject.Unit)) Subject.Unit->Destroy();
            }
        };
        if (!TestTrue(Label + TEXT(" has a leader, follower, party caller and enemy"),
            Follower.AI && Leader.AI && Caller.AI && Enemy.Unit)) return;
        Follower.Unit->bAggressive = bAggressive;
        if (!TestFalse(Label + TEXT(" follow target is not hostile"), Follower.AI->IsHostile(Leader.Unit))) return;

        // The unit entry point used by the script VM's MoveToPoint opcode.
        Leader.Unit->MoveTo(FVector(2700, LaneY, 150), false);
        const FAIRequestID LeaderRoute = Leader.AI->GetCurrentMoveRequestID();
        if (!TestTrue(Label + TEXT(" leader has a real ordinary Grid move"),
            Leader.AI->OnPlainMove() && LeaderRoute.IsValid() && Leader.AI->GetMoveStatus() == EPathFollowingStatus::Moving))
            return;
        Follower.AI->OrderFollow(Leader.Unit);
        static_cast<AActor*>(Follower.AI)->Tick(Step);
        const FAIRequestID FollowRoute = Follower.AI->GetCurrentMoveRequestID();
        if (!TestTrue(Label + TEXT(" follow starts a real route before any hostile is revealed"),
            Follower.AI->PartyLeaderUnit() == Leader.Unit && !Follower.AI->CurrentTarget() && FollowRoute.IsValid()
            && Follower.AI->GetMoveStatus() == EPathFollowingStatus::Moving)) return;

        Follower.AI->NoticeThreat(Enemy.Unit);
        Caller.AI->OrderAttack(Enemy.Unit);
        if (!TestTrue(Label + TEXT(" a nearby party caller targets the noticed hostile"),
            Follower.AI->HasNoticed(Enemy.Unit) && Follower.AI->IsHostile(Enemy.Unit)
            && Caller.AI->CurrentTarget() == Enemy.Unit)) return;
        static_cast<AActor*>(Follower.AI)->Tick(Step);
        const bool bShouldEngage = !bPartyLeader && bAggressive;
        TestTrue(Label + TEXT(" leader remains in the same plain move"),
            Leader.AI->OnPlainMove() && Leader.AI->GetCurrentMoveRequestID() == LeaderRoute);
        TestEqual(Label + TEXT(" engagement count follows leader ownership and follower stance"),
            Follower.AI->PartyFollowEngages, bShouldEngage ? 1 : 0);
        TestEqual(Label + TEXT(" hostile acquisition matches expected follow policy"),
            Follower.AI->CurrentTarget(), bShouldEngage ? Enemy.Unit : nullptr);
        TestEqual(Label + TEXT(" following assignment survives the combat decision"),
            Follower.AI->PartyLeaderUnit(), Leader.Unit);
        if (!bShouldEngage)
        {
            TestTrue(Label + TEXT(" retains the same follow path"),
                Follower.AI->GetCurrentMoveRequestID() == FollowRoute
                && Follower.AI->GetMoveStatus() == EPathFollowingStatus::Moving);
            return;
        }
        TestTrue(Label + TEXT(" the attack interrupts the prior follow path"),
            Follower.AI->GetCurrentMoveRequestID() != FollowRoute);
        const int32 Walks = Follower.AI->PartyFollowWalks;
        Enemy.Unit->Kill();
        for (int32 Tick = 0; Tick < 16 && Follower.AI->PartyFollowWalks == Walks; ++Tick)
        {
            static_cast<AActor*>(Follower.AI)->Tick(Step);
        }
        TestTrue(Label + TEXT(" starts a fresh native follow route after the enemy dies"),
            Follower.AI->PartyFollowWalks > Walks && Follower.AI->PartyLeaderUnit() == Leader.Unit
            && FString(Follower.AI->OrderKind()) == TEXT("follow") && Follower.AI->GetCurrentMoveRequestID().IsValid()
            && Follower.AI->GetCurrentMoveRequestID() != FollowRoute
            && Follower.AI->GetMoveStatus() == EPathFollowingStatus::Moving);
        TestEqual(Label + TEXT(" there was only one combat interruption"), Follower.AI->PartyFollowEngages, 1);
    };

    Run(TEXT("aggressive follower of a party leader"), -1000, true, true);
    Run(TEXT("aggressive follower of a neutral scripted leader"), -2200, false, true);
    Run(TEXT("defensive follower of a neutral scripted leader"), -3400, false, false);
    const auto CheckBlock = [&](const TCHAR* Name, double Y, bool bOwnedLeader, bool bSameParty, bool bFollow, bool bBatched)
    {
        const FString Label(Name);
        const auto Leader = Spawn(FVector(1049.99, Y, 150), 0, bOwnedLeader, true);
        const auto Follower = Spawn(FVector(1800, Y - 500, 150), 0, bSameParty, true);
        ON_SCOPE_EXIT
        {
            for (const FSubject& S : {Follower, Leader})
            {
                if (IsValid(S.AI)) S.AI->Destroy();
                if (IsValid(S.Unit)) S.Unit->Destroy();
            }
        };
        if (!TestTrue(Label + TEXT(" has two real units"), Leader.AI && Follower.AI)) return;
        Grid->AddUnit(Follower.Unit);
        Leader.Unit->MoveTo(FVector(2300, Y, 150), false);
        auto* Row = Grid->RowOf(Leader.Unit);
        const auto* Other = Grid->RowOf(Follower.Unit);
        if (!TestTrue(Label + TEXT(" starts an ordinary grid route"), Row && Other && Row->bOrder
            && Leader.AI->GetMoveStatus() == EPathFollowingStatus::Moving)) return;
        if (bFollow) Follower.AI->OrderFollow(Leader.Unit);

        // Put the blocker into the planned first step after the path has been accepted.
        // Use the registered units' own radii and the grid's struck cell at this position.
        const auto Start = Grid->View()->unit(Row->Handle).pos;
        const ei::Vec2 Next{Start.x + 0.1f, Start.y};
        ei::nav::Mover::Step Hit;
        Hit.blockedAt = Next;
        for (int32 Offset = 1; Offset <= 200; ++Offset)
        {
            Follower.Unit->SetActorLocation(Leader.Unit->GetActorLocation() + FVector(Offset, 0, 0));
            Grid->SyncPlacedUnit(Follower.Unit);
            Hit.blocker = Grid->View()->stepBlocker(Row->Handle, Next);
            if (Hit.blocker.unit == Other->Handle && Hit.blocker.standing) break;
        }
        if (!TestTrue(Label + TEXT(" hits the standing follower in the next cell"),
            Hit.blocker.unit == Other->Handle && Hit.blocker.standing)) return;
        const FVector BlockedAt = Follower.Unit->GetActorLocation();
        const bool bMayWait = bOwnedLeader && bSameParty && bFollow;
        const auto Check = [&](int32 Age)
        {
            const int32 Replans = Grid->Replans;
            Grid->Block(*Row, Hit);
            TestEqual(Label + FString::Printf(TEXT(" replan count at tick %d"), Age),
                Grid->Replans - Replans, bMayWait && Age < 2 ? 0 : 1);
            const auto At = Grid->View()->unit(Row->Handle).pos;
            TestTrue(Label + TEXT(" blocked leader stays at its grid position"), At.x == Start.x && At.y == Start.y);
        };
        Check(0);
        if (!bMayWait) return;
        if (bBatched)
        {
            // Two held steps in a single frame age the order before the world's catch-up pass.
            Grid->StepWithAI(Leader.Unit, 2.1f * Step, true);
            Check(2);
            Grid->LogicTick(World->GetTimeSeconds());
            Grid->LogicTick(World->GetTimeSeconds());
            Check(2);
        }
        else
        {
            for (int32 Age = 1; Age <= 2; ++Age)
            {
                Grid->StepWithAI(Leader.Unit, Step, true);
                Grid->LogicTick(World->GetTimeSeconds());
                Check(Age);
            }
        }
        Follower.Unit->SetActorLocation(FVector(1800, Y - 500, 150));
        Grid->SyncPlacedUnit(Follower.Unit);
        Leader.Unit->MoveTo(FVector(2400, Y, 150), false);
        Grid->StepWithAI(Leader.Unit, 2.1f * Step, true);
        Grid->LogicTick(World->GetTimeSeconds());
        Grid->LogicTick(World->GetTimeSeconds());
        TArray<FVector> Path;
        if (!TestTrue(Label + TEXT(" posture change replans the existing route"), Grid->ReplanPostureRoute(Leader.AI, Path))) return;
        Follower.Unit->SetActorLocation(BlockedAt);
        Grid->SyncPlacedUnit(Follower.Unit);
        Check(2);
        Follower.Unit->SetActorLocation(FVector(1800, Y - 500, 150));
        Grid->SyncPlacedUnit(Follower.Unit);
        // A replacement move starts its own full grace window.
        if (bBatched) Grid->StepWithAI(Leader.Unit, 2.1f * Step, true);
        Leader.Unit->MoveTo(FVector(2500, Y, 150), false);
        if (!TestTrue(Label + TEXT(" replacement move accepted"), Row->bOrder)) return;
        Follower.Unit->SetActorLocation(BlockedAt);
        Grid->SyncPlacedUnit(Follower.Unit);
        const int32 Before = Grid->Replans;
        Grid->Block(*Row, Hit);
        TestEqual(Label + TEXT(" replacement order gets a new wait"), Grid->Replans, Before);
        Follower.Unit->SetActorLocation(FVector(1800, Y - 500, 150));
        Grid->SyncPlacedUnit(Follower.Unit);
        for (int32 I = 0; I < 12; ++I) Grid->LogicTick(World->GetTimeSeconds());
        const auto After = Grid->View()->unit(Row->Handle).pos;
        TestTrue(Label + TEXT(" leader advances after blocker clears"), After.x > Start.x + 0.1f);
    };
    CheckBlock(TEXT("same party, serial"), -1025, true, true, true, false);
    CheckBlock(TEXT("same party, catch-up"), -2225, true, true, true, true);
    CheckBlock(TEXT("follower outside the party"), -3225, true, false, true, false);
    CheckBlock(TEXT("unowned leader and follower"), -4225, false, false, true, false);
    CheckBlock(TEXT("same party without a Follow order"), -5225, true, true, false, false);

    // ACC-2457ef6: the original PlayerMode (unit_ai_modes.cpp CommandAttack/CommandUse/CommandCast) keeps the
    // leader through an attack or use order and follows again once it ends; only walk orders drop it.
    // A non-party unit's follow is just its current action, which the attack replaces.
    const auto CheckOrderKeepsLeader = [&](const TCHAR* Name, double Y, bool bParty, bool bSteal)
    {
        const FString Label(Name);
        const auto Leader = Spawn(FVector(1800, Y, 150), 0, true, true);
        const auto Follower = Spawn(FVector(1000, Y, 150), 0, bParty, true);
        const auto Enemy = Spawn(FVector(1200, Y + 300, 150), 1, false, false);
        ON_SCOPE_EXIT
        {
            for (const FSubject& S : {Follower, Leader, Enemy})
            {
                if (IsValid(S.AI)) S.AI->Destroy();
                if (IsValid(S.Unit)) S.Unit->Destroy();
            }
        };
        if (!TestTrue(Label + TEXT(" has a leader, follower and enemy"), Leader.AI && Follower.AI && Enemy.Unit)) return;
        Leader.Unit->MoveTo(FVector(2700, Y, 150), false);
        Follower.AI->OrderFollow(Leader.Unit);
        static_cast<AActor*>(Follower.AI)->Tick(Step);
        if (!TestEqual(Label + TEXT(" follows before the order"), Follower.AI->PartyLeaderUnit(), Leader.Unit)) return;
        if (bSteal) Follower.AI->OrderSteal(Enemy.Unit, false);
        else Follower.AI->OrderAttack(Enemy.Unit);
        TestEqual(Label + TEXT(" keeps its leader only in the party"), Follower.AI->PartyLeaderUnit(),
            bParty ? Leader.Unit : nullptr);
        if (!bParty || bSteal) return;
        TestEqual(Label + TEXT(" the attack order takes the enemy"), Follower.AI->CurrentTarget(), Enemy.Unit);
        const int32 Walks = Follower.AI->PartyFollowWalks;
        Enemy.Unit->Kill();
        for (int32 Tick = 0; Tick < 16 && Follower.AI->PartyFollowWalks == Walks; ++Tick)
        {
            static_cast<AActor*>(Follower.AI)->Tick(Step);
        }
        TestTrue(Label + TEXT(" follows the leader again once the target is dead"),
            Follower.AI->PartyFollowWalks > Walks && Follower.AI->PartyLeaderUnit() == Leader.Unit
            && FString(Follower.AI->OrderKind()) == TEXT("follow"));
    };
    CheckOrderKeepsLeader(TEXT("party member ordered to attack"), -1000, true, false);
    CheckOrderKeepsLeader(TEXT("party member ordered to steal"), -2200, true, true);
    CheckOrderKeepsLeader(TEXT("non-party follower ordered to attack"), -3400, false, false);

    return !HasAnyErrors();
}
#endif
