#if WITH_DEV_AUTOMATION_TESTS
// AUD-dd3f833: a follower chose its branch by the leader's speed (above 10 cm/s), and the grid forecast refused a
// leader at zero speed. A leader just ordered to walk, still turning or held before its route, made the follower take
// the standing rule. game.exe 5d6f90 and unit.gd follow_walking decide by the leader's move order; future_pos walks
// the route at the unit's speed. A leader on a fresh move order that has not moved yet is walking; the same leader
// standing without an order is not.
#include "EIFormats_arena_terrain.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIPartyFollowPath.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFollowLeaderHeldTest, "CursedLands.Campaign.AI.FollowLeaderHeldStillWalks",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFollowLeaderHeldTest::RunTest(const FString& Parameters)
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
    if (!TestNotNull(TEXT("isolated follow world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Grid = UEIGridNav::Get(World);
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestTrue(TEXT("campaign grid, map and hostility"), Mode && Grid && Grid->Applies() && Map && Hostility)) return false;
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
    if (!TestTrue(TEXT("flat terrain"), Terrain != nullptr)) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});
    Mode->Map = Map;
    if (!TestTrue(TEXT("grid ready"), Grid->EnsureReady())) return false;

    struct FSubject { AEIUnit* Unit = nullptr; AEIUnitAI* AI = nullptr; };
    const auto Spawn = [&](const FVector& At)
    {
        FSubject S;
        const FTransform Transform(FRotator::ZeroRotator, At);
        S.Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!S.Unit) return S;
        S.Unit->AutoPossessAI = EAutoPossessAI::Disabled;
        S.Unit->bPlayerUnit = true;
        S.Unit->Side = 0;
        S.Unit->FinishSpawning(Transform);
        S.Unit->HP = S.Unit->Stats.MaxHP = 100.0f;
        S.Unit->Body.empty = true;
        S.Unit->WalkSpeed = 240.0f;
        S.Unit->RunSpeed = 350.0f;
        S.Unit->TurnRate = 720.0f;
        S.Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        S.AI = World->SpawnActor<AEIUnitAI>();
        if (S.AI) S.AI->Possess(S.Unit);
        Hostility->Register(S.Unit, 0.0f);
        Hostility->RestoreMask(S.Unit, {1});
        return S;
    };
    constexpr float Step = ei::play::LogicTick;
    const auto Decide = [&](const TCHAR* Name, double Y, bool bOrdered)
    {
        const FString Label(Name);
        // The leader faces +X; its move goes back past the follower, so it first turns on the spot.
        const auto Leader = Spawn(FVector(1800, Y, 150));
        const auto Follower = Spawn(FVector(1000, Y, 150));
        ON_SCOPE_EXIT
        {
            for (const FSubject& S : {Follower, Leader})
            {
                if (IsValid(S.AI)) S.AI->Destroy();
                if (IsValid(S.Unit)) S.Unit->Destroy();
            }
        };
        if (!TestTrue(Label + TEXT(" has a leader and a follower"), Leader.AI && Follower.AI)) return;
        Follower.AI->OrderFollow(Leader.Unit);
        if (bOrdered)
        {
            Leader.Unit->MoveTo(FVector(400, Y, 150), false);
            if (!TestTrue(Label + TEXT(" the leader is on a plain grid move"), Leader.AI->OnPlainMove())) return;
        }
        // Only the follower thinks: the leader stays where it stood, at zero speed, through the decision tick.
        const int32 Decisions = Follower.AI->FollowDecisions, Walking = Follower.AI->FollowWalkingDecisions;
        for (int32 Tick = 0; Tick < 12 && Follower.AI->FollowDecisions == Decisions; ++Tick)
        {
            static_cast<AActor*>(Follower.AI)->Tick(Step);
        }
        TestTrue(Label + TEXT(" the leader has not moved"), Leader.Unit->GetVelocity().Size2D() <= 10.0);
        if (!TestTrue(Label + TEXT(" the follower decided"), Follower.AI->FollowDecisions > Decisions)) return;
        TestEqual(Label + TEXT(" walking branch (before: the standing rule for a zero-speed leader)"),
            Follower.AI->FollowWalkingDecisions - Walking, bOrdered ? 1 : 0);
        ei::partyfollow::Prediction Forecast;
        const bool bForecast = EIPartyFollowPath::Sample(*Leader.AI, Forecast);
        TestEqual(Label + TEXT(" the route is forecast at zero speed (before: refused)"), bForecast, bOrdered);
        if (bOrdered && bForecast)
        {
            TestTrue(Label + TEXT(" the forecast goes along the route"), Forecast.back().x < 17.0f);
        }
    };
    Decide(TEXT("leader just ordered to walk"), -1000, true);
    Decide(TEXT("idle leader"), -2200, false);
    return !HasAnyErrors();
}
#endif
