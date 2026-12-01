// Port audit AUD-c5c8d84: a tornado's hit tested the unit's drawn actor, which trails the grid's position by up to a
// tick, so a unit the grid had inside the 5 m radius could be missed (tornado.gd tests unit.pos). And a long frame
// ran at most 8 of its 55 ms steps and dropped the rest, while the units' logic runs 10 after a hitch.
#if WITH_DEV_AUTOMATION_TESTS
#include "EITornadoes.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITornadoLogicStepTest, "CursedLands.Campaign.Weather.TornadoLogicStep",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
        EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEITornadoLogicStepTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    const FTransform Transform(FVector(505.0f, 0.0f, 200.0f));  // drawn 5.05 m east of the hit
    AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!TestNotNull(TEXT("unit"), U)) return false;
    U->AutoPossessAI = EAutoPossessAI::Disabled;
    U->bPlayerUnit = true;
    U->Side = 0;
    U->FinishSpawning(Transform);
    U->HP = U->Stats.MaxHP = 100.0f;
    U->SetActorEnableCollision(false);
    // The grid has it at 4.95 m; the actor is drawn where it was a moment ago.
    U->SetLogicSpot(FVector(495.0f, 0.0f, 200.0f));
    U->NoteLogicDrawn(U->GetActorLocation());
    AEITornadoes* Tornadoes = World->SpawnActor<AEITornadoes>();
    if (!TestNotNull(TEXT("tornadoes"), Tornadoes)) return false;
    Tornadoes->HitAt({0.0f, 0.0f});
    TestEqual(TEXT("the unit the grid has inside the radius is struck (before: missed by its drawn pose)"), Tornadoes->Struck, 1);
    U->SetLogicSpot(FVector(505.0f, 0.0f, 200.0f));
    U->SetActorLocation(FVector(495.0f, 0.0f, 200.0f));
    U->NoteLogicDrawn(U->GetActorLocation());
    Tornadoes->HitAt({0.0f, 0.0f});
    TestEqual(TEXT("and one the grid has outside it is not, wherever it is drawn"), Tornadoes->Struck, 1);

    // A 551 ms frame is ten logic steps: a tornado far from everyone with 33 ticks to live has 23 left.
    Tornadoes->Start({500.0f, 500.0f}, {0.0f, 0.0f}, 33);
    Tornadoes->Tick(0.551f);
    if (!TestEqual(TEXT("one tornado"), int32(Tornadoes->State.list.size()), 1)) return false;
    TestEqual(TEXT("ten steps ran (before: 8, the rest dropped)"), Tornadoes->State.list.front().life, 23);
    return true;
}
#endif
