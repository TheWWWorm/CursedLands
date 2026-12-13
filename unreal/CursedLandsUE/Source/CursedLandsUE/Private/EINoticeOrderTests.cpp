#if WITH_DEV_AUTOMATION_TESTS
// AUD-62b310f: the notice and friend lists follow the original's cell order (farthest rank first), not the registry.
#include "EIArenaGameMode.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINoticeOrderTest, "CursedLands.Campaign.AI.NoticeCandidatesFollowTheCellOrder",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEINoticeOrderTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance()) {Game = W->GetGameInstance(); break;}
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    FURL URL;
    URL.AddOption(TEXT("game=/Script/CursedLandsUE.EIArenaGameMode"));
    if (!TestTrue(TEXT("isolated play mode"), World->SetGameMode(URL))) return false;
    AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("mode with a unit registry"), Mode)) return false;
    ON_SCOPE_EXIT {Mode->Units.Reset();};

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Make = [&](const FVector& At) -> AEIUnit*
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator, Spawn);
        if (U) {U->HP = U->Stats.MaxHP = 50.0f; U->Stats.Sight = 6000.0f; U->Stats.LifeSense = 60.0f;}
        return U;
    };
    // Cells are 16 m: x 2000 cm is cell 1; UE y -2000 is the original's +20, cell 1.
    AEIUnit* Watcher = Make(FVector(0, 0, 100));
    AEIUnit* Far = Make(FVector(2000, -2000, 100));  // offset (1,1): rank 2
    AEIUnit* Same = Make(FVector(300, 0, 100));      // offset (0,0): rank 0
    AEIUnit* Mid = Make(FVector(2000, 0, 100));      // offset (1,0): rank 1
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("a watcher and three units"), Watcher && Far && Same && Mid && AI)) return false;
    AI->Possess(Watcher);
    Watcher->bPlayerUnit = true;  // a party watcher takes every living unit as a candidate (no relations needed)
    Mode->Units.Reset();
    for (AEIUnit* U : {Watcher, Far, Same, Mid}) Mode->Units.Add(U);  // registry order: Far, Same, Mid

    AI->RefreshNoticeCandidates();
    const auto Names = [](const TArray<TWeakObjectPtr<AEIUnit>>& L) {TArray<AEIUnit*> Out; for (const auto& P : L) Out.Add(P.Get()); return Out;};
    const TArray<AEIUnit*> Expected = {Far, Mid, Same};
    TestTrue(TEXT("the friend list in the original's cell order (before: the registry's Far, Same, Mid)"), Names(AI->FriendCandidates) == Expected);
    TestTrue(TEXT("the notice list likewise"), Names(AI->NoticeCandidates) == Expected);
    return !HasAnyErrors();
}
#endif
