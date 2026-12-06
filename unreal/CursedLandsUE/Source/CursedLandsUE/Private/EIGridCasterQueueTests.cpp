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

// AUD-9d50b8d: the original's blocker routine (547890) queues behind a same-side, same-class blocker whose attack or
// cast order has the same target (command ids 3-5, target +0x198). The Grid adapter read the target only in the
// Fighting state, so a caster still walking into range replanned instead of waiting.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGridCasterQueueTest, "CursedLands.Campaign.Movement.CastersQueueOnSharedTarget",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGridCasterQueueTest::RunTest(const FString& Parameters)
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
    if (!TestNotNull(TEXT("isolated Grid world"), World)) return false;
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
    if (!TestTrue(TEXT("Grid ready"), Grid->EnsureReady())) return false;

    struct FSubject { AEIUnit* Unit = nullptr; AEIUnitAI* AI = nullptr; };
    const auto Spawn = [&](const FVector& At, int32 Side, bool bController)
    {
        FSubject S;
        const FTransform Transform(FRotator::ZeroRotator, At);
        S.Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!S.Unit) return S;
        S.Unit->AutoPossessAI = EAutoPossessAI::Disabled;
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
        return S;
    };
    using EState = AEIUnitAI::EState;
    // Mover: attack or cast toward Target; blocker: the same kind of order on BlockerTarget.
    const auto Check = [&](const TCHAR* Name, double Y, EState MoverOrder, EState BlockerOrder, bool bSameTarget)
    {
        const FString Label(Name);
        const auto Mover = Spawn(FVector(1049.99, Y, 150), 2, true);
        const auto Blocker = Spawn(FVector(1800, Y - 500, 150), 2, true);
        const auto Target = Spawn(FVector(3500, Y, 150), 1, false);
        const auto Other = Spawn(FVector(3500, Y - 400, 150), 1, false);
        ON_SCOPE_EXIT
        {
            for (const FSubject& S : {Mover, Blocker, Target, Other})
            {
                if (IsValid(S.AI)) S.AI->Destroy();
                if (IsValid(S.Unit)) S.Unit->Destroy();
            }
        };
        if (!TestTrue(Label + TEXT(" has real units"), Mover.AI && Blocker.AI && Target.Unit && Other.Unit)) return;
        Grid->AddUnit(Blocker.Unit);
        Mover.Unit->MoveTo(FVector(2300, Y, 150), false);
        auto* Row = Grid->RowOf(Mover.Unit);
        const auto* BlockerRow = Grid->RowOf(Blocker.Unit);
        if (!TestTrue(Label + TEXT(" starts an ordinary grid route"), Row && BlockerRow && Row->bOrder
            && Mover.AI->GetMoveStatus() == EPathFollowingStatus::Moving)) return;
        // The approach of each order (AEIUnitAI walks into range in its order's own state).
        const auto Order = [](const FSubject& S, EState State, AEIUnit* On)
        {
            S.AI->State = State;
            if (State == EState::Casting) S.AI->CastTarget = On;
            else S.AI->Target = On;
        };
        Order(Mover, MoverOrder, Target.Unit);
        Order(Blocker, BlockerOrder, bSameTarget ? Target.Unit : Other.Unit);

        const auto Start = Grid->View()->unit(Row->Handle).pos;
        const ei::Vec2 Next{Start.x + 0.1f, Start.y};
        ei::nav::Mover::Step Hit;
        Hit.blockedAt = Next;
        for (int32 Offset = 1; Offset <= 200; ++Offset)
        {
            Blocker.Unit->SetActorLocation(Mover.Unit->GetActorLocation() + FVector(Offset, 0, 0));
            Grid->SyncPlacedUnit(Blocker.Unit);
            Hit.blocker = Grid->View()->stepBlocker(Row->Handle, Next);
            if (Hit.blocker.unit == BlockerRow->Handle && Hit.blocker.standing) break;
        }
        if (!TestTrue(Label + TEXT(" hits the standing blocker in the next cell"),
            Hit.blocker.unit == BlockerRow->Handle && Hit.blocker.standing)) return;
        const int32 Replans = Grid->Replans;
        Grid->Block(*Row, Hit);
        const bool bQueued = Grid->Replans == Replans && Row->Mover && Row->Mover->waitOn == BlockerRow->Handle;
        TestEqual(Label + TEXT(" queues behind the blocker only for a shared target"), bQueued, bSameTarget);
    };
    Check(TEXT("attack/attack, shared target"), -1025, EState::Fighting, EState::Fighting, true);
    Check(TEXT("cast/cast, shared target"), -2225, EState::Casting, EState::Casting, true);
    Check(TEXT("attack/cast, shared target"), -3425, EState::Fighting, EState::Casting, true);
    Check(TEXT("cast/attack, shared target"), -4625, EState::Casting, EState::Fighting, true);
    Check(TEXT("cast/cast, different targets"), -5825, EState::Casting, EState::Casting, false);
    return !HasAnyErrors();
}
#endif
