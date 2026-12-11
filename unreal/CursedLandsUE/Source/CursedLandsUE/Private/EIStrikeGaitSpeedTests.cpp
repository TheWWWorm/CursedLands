// GH-294: the strike limit's speed term is the target's gait speed (52f920, vtable +0xec in 54ca40), standing or
// running, not the speed it moves at on the planning tick. In game.exe (zone1 opening, 2026-12-06) Zak's blows on
// the villagers who start running as he swings land at 3.6-5.5 m; the port's escaped at 2.3 m when the villager
// had its order but no velocity yet on the planning tick, which left the limit at reach + 0.5 m.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
UGameInstance* EIStrikeGaitGame()
{
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
                return Context.World()->GetGameInstance();
    return nullptr;
}

AEIUnit* EIStrikeGaitSpawn(UWorld* World, const FVector& At, double Yaw)
{
    const FTransform Transform(FRotator(0.0, Yaw, 0.0), At);
    AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (U)
    {
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->FinishSpawning(Transform);
    }
    return U;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStrikeGaitSpeedTest, "CursedLands.Campaign.Combat.StrikeLimitGaitSpeed",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIStrikeGaitSpeedTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = EIStrikeGaitGame();
    if (!TestNotNull(TEXT("game instance with original data"), Game)) return false;
    auto* Data = Game->GetSubsystem<UEIGameDataSubsystem>();
    const FEIUnitStats Human = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("human prototype"), Human.bFound)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    AEIUnit* Attacker = EIStrikeGaitSpawn(World, FVector(0, 0, 200), 0.0);
    AEIUnit* Target = EIStrikeGaitSpawn(World, FVector(100, 0, 200), 0.0);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("attacker, target and controller"), Attacker && Target && AI)) return false;
    Attacker->ApplyStats(Human);
    Target->ApplyStats(Human);
    Attacker->bPlayerUnit = true;
    Attacker->Side = 0;
    Target->Side = 1;
    Target->HP = Target->Stats.MaxHP = 1000.0f;
    AI->Possess(Attacker);

    // The target stands in reach in front of the attacker with its run ordered: a villager on the tick its script
    // run starts, before its first step.
    const float R = AI->Reach(Target);
    if (!TestTrue(TEXT("a melee reach"), R > 10.0f)) return false;
    Target->SetActorLocation(FVector(R * 0.8f, 0.0f, 200.0f));
    Target->bRunning = true;
    TestEqual(TEXT("the target has not moved yet"), float(Target->GetVelocity().Size2D()), 0.0f);
    TestTrue(TEXT("its gait is the run"), Target->CanRun() && Target->RunSpeed > Target->WalkSpeed);

    ei::play::StrikePlan Run;
    if (!TestTrue(TEXT("the strike is planned"), AI->PlanMeleeStrike(Target, FString(), Run))) return false;
    const float Base = R / 100.0f + 0.5f;
    const float RunLimit = FMath::Sqrt(Run.limit2);
    AddInfo(FString::Printf(TEXT("reach %.2f m, limit %.2f m, run %.0f cm/s"), R / 100.0f, RunLimit, Target->RunSpeed));
    TestTrue(TEXT("the limit adds the run's way during the swing (52f920), standing or not"), RunLimit > Base + 0.1f);

    Target->bRunning = false;
    ei::play::StrikePlan Walk;
    AI->PlanMeleeStrike(Target, FString(), Walk);
    const float WalkLimit = FMath::Sqrt(Walk.limit2);
    TestTrue(TEXT("a walking target adds the walk's way, less than the run's"), WalkLimit > Base && WalkLimit < RunLimit);
    Target->bRunning = true;

    // The no-plan fallback takes the same speed.
    TestTrue(TEXT("the fallback limit adds the gait's way too"),
        AI->StrikeLimit2(Target, R, 0.5f) > FMath::Square(R + 50.0f) + 1.0f);

    // The target runs off; at the impact it stands between reach + 0.5 m and the planned limit: the blow lands
    // (the original's landed at 3.6-5.5 m). With the old live-speed term the limit was reach + 0.5 m and it escaped.
    const float At = (Base + RunLimit) * 0.5f * 100.0f;
    Target->SetActorLocation(FVector(At, 0.0f, 200.0f));
    const int32 Escaped = AI->BlowsEscaped;
    AI->LandBlow(Target, Run.limit2 * 10000.0f, false, nullptr);
    TestEqual(TEXT("the blow at the planned limit lands"), AI->BlowsEscaped, Escaped);
    Target->SetActorLocation(FVector(RunLimit * 100.0f + 30.0f, 0.0f, 200.0f));
    AI->LandBlow(Target, Run.limit2 * 10000.0f, false, nullptr);
    TestEqual(TEXT("beyond the limit it still escapes (549d40)"), AI->BlowsEscaped, Escaped + 1);
    return true;
}
#endif
