#if WITH_DEV_AUTOMATION_TESTS
// CL-580: when an Autochess board's fight ended, its surviving fighters kept their run clip looping, because
// AEIArenaGameMode::FinishBoard only stopped their movement and ticks. arena_pve_match.gd _stop_locomotion sets every
// living unit's action to idle; FinishBoard now does the same, for a runner and a striker, and leaves a corpse alone.
#include "EIArenaGameMode.h"
#include "EIArenaState.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaFinishIdleTest, "CursedLands.Arena.Board.FinishedFightersStandIdle",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaFinishIdleTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    FURL URL;
    URL.AddOption(TEXT("game=/Script/CursedLandsUE.EIArenaGameMode"));
    if (!TestTrue(TEXT("isolated arena game mode"), World->SetGameMode(URL))) return false;
    AEIArenaGameMode* Mode = World->GetAuthGameMode<AEIArenaGameMode>();
    if (!TestNotNull(TEXT("arena mode"), Mode)) return false;
    Mode->Arena.Reset(new FEIArenaState());

    const FEIUnitStats Stats = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("the fighter's figure"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Fighter = [&](const FVector& At)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator, Spawn);
        if (!U) return U;
        U->Prototype = TEXT("Human Hero");
        U->ApplyStats(Stats);
        U->HP = Stats.MaxHP;
        U->Side = 1;
        FEIUnitSpawn Body;
        Body.Prototype = U->Prototype;
        Body.Template = Stats.Figure;
        Body.Complexion = Stats.Complexion;
        return U->SetupGear(Body) ? U : nullptr;
    };
    AEIUnit* Runner = Fighter(FVector(0, 0, 100));
    AEIUnit* Striker = Fighter(FVector(300, 0, 100));
    AEIUnit* Fallen = Fighter(FVector(600, 0, 100));
    if (!TestTrue(TEXT("three fighters"), Runner && Striker && Fallen && Runner->Figure && Striker->Figure && Fallen->Figure)) return false;

    // A board of the second player (no run, no tournament): FinishBoard's own stop, nothing of the result.
    auto& Board = Mode->Arena->Boards[2];
    Board = std::make_unique<FEIArenaBoard>();
    Board->Player = 2;
    Board->bFighting = true;
    for (AEIUnit* U : {Runner, Striker, Fallen})
    {
        auto Actor = std::make_unique<FEIArenaActor>();
        Actor->Unit = U;
        Actor->Placement.Core.family = 0;
        Board->Actors.push_back(std::move(Actor));
        Mode->Arena->Membership.Add(U, Board.get());
    }
    const FString RunClip = Runner->StandingWalkClip();  // its locomotion clip (the run clip is not public)
    if (!TestFalse(TEXT("the fighter has a move clip"), RunClip.IsEmpty())) return false;
    Runner->Figure->Play(RunClip, 1.0f, 0.0f);
    TestEqual(TEXT("the runner runs"), Runner->Figure->CurrentClip(), RunClip);
    const float StrikeTime = Striker->PlayAction(TEXT("attack"));
    TestTrue(TEXT("the striker swings"), StrikeTime > 0.0f && Striker->InAction());
    const FString StrikeClip = Striker->Figure->CurrentClip();
    Fallen->Kill();
    const FString DeathClip = Fallen->Figure->CurrentClip();
    TestFalse(TEXT("the fallen fighter is dead"), Fallen->IsAlive());

    Mode->FinishBoard(*Board, 0);
    TestTrue(TEXT("the board is finished"), Board->bFinished && !Board->bFighting);
    // Before: the runner's move clip and the striker's swing went on looping on the stopped units. Now each plays a
    // standing idle (the standing state may pick another idle than the one it held).
    const auto Idle = [](const AEIUnit* U) { return U->Figure->CurrentClip().Contains(TEXT("idle")); };
    TestTrue(FString::Printf(TEXT("the runner stands idle (%s)"), *Runner->Figure->CurrentClip()), Idle(Runner));
    TestTrue(FString::Printf(TEXT("the striker stands idle (%s)"), *Striker->Figure->CurrentClip()), Idle(Striker));
    TestNotEqual(TEXT("the runner's move clip is over"), Runner->Figure->CurrentClip(), RunClip);
    TestNotEqual(TEXT("the striker's swing clip is over"), Striker->Figure->CurrentClip(), StrikeClip);
    TestFalse(TEXT("the striker's swing is over"), Striker->InAction());
    TestEqual(TEXT("a corpse keeps its death"), Fallen->Figure->CurrentClip(), DeathClip);
    return !HasAnyErrors();
}
#endif
