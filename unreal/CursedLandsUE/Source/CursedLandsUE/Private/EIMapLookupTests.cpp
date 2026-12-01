// Engine lookup optimization: preserve world/map lifetime and board isolation.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIMapActor.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMapLookupCacheTest, "CursedLands.Performance.MapLookupCache",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIMapLookupCacheTest::RunTest(const FString& Parameters)
{
    if(!TestNotNull(TEXT("engine context registry"),GEngine))return false;
    IConsoleVariable* Mode = IConsoleManager::Get().FindConsoleVariable(TEXT("ei.MapLookupCache"));
    if (!TestNotNull(TEXT("same-binary counterfactual"), Mode)) return false;
    const int32 Previous = Mode->GetInt();
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* A = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    UWorld* B = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    // Explicit contexts must outlive actor destruction; isolated GameInstance
    // state is still absent. Also clean a successfully allocated first world
    // when creation of the second one fails.
    if(A)GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(A);
    if(B)GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(B);
    ON_SCOPE_EXIT
    {
        Mode->Set(Previous, ECVF_SetByCode);
        for(UWorld* World:{A,B})if(World)
        {
            World->EndPlay(EEndPlayReason::Quit);
            World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
        }
    };
    if (!TestTrue(TEXT("isolated worlds"), A && B)) return false;
    TestTrue(TEXT("first isolated world owns engine context"),GEngine->GetWorldContextFromWorld(A)!=nullptr);
    TestTrue(TEXT("second isolated world owns engine context"),GEngine->GetWorldContextFromWorld(B)!=nullptr);
    TestTrue(TEXT("lookup worlds remain detached from shared GI"),!A->GetGameInstance() && !B->GetGameInstance());
    Mode->Set(1, ECVF_SetByCode);
    TestNull(TEXT("null context even with cache"), AEIMapActor::Find(nullptr));
    TestNull(TEXT("map can be absent"), AEIMapActor::Find(A));
    AEIMapActor* First = A->SpawnActor<AEIMapActor>();
    AEIMapActor* Other = B->SpawnActor<AEIMapActor>();
    if (!TestTrue(TEXT("maps"), First && Other)) return false;
    TestEqual(TEXT("late-spawn map found"), AEIMapActor::Find(A), static_cast<const AEIMapActor*>(First));
    const uint64 Warm = AEIMapActor::LookupTraversalCount();
    for (int32 I = 0; I < 256; ++I) TestEqual(TEXT("repeated exact map"), AEIMapActor::Find(A), static_cast<const AEIMapActor*>(First));
    TestEqual(TEXT("warm lookup never re-enumerates actors"), AEIMapActor::LookupTraversalCount(), Warm);
    AEIMapActor* Additional = A->SpawnActor<AEIMapActor>();
    TestNotNull(TEXT("additional map"), Additional);
    Mode->Set(0, ECVF_SetByCode);
    const AEIMapActor* IteratorFirst = AEIMapActor::Find(A);
    Mode->Set(1, ECVF_SetByCode);
    const uint64 Invalidated = AEIMapActor::LookupTraversalCount();
    TestEqual(TEXT("new map invalidates cached iterator order"), AEIMapActor::Find(A), IteratorFirst);
    TestEqual(TEXT("new map triggers one new enumeration"), AEIMapActor::LookupTraversalCount(), Invalidated + 1);
    Additional->Destroy();
    TestEqual(TEXT("second world never borrows first map"), AEIMapActor::Find(B), static_cast<const AEIMapActor*>(Other));
    TestEqual(TEXT("first world reselected"), AEIMapActor::Find(A), static_cast<const AEIMapActor*>(First));
    First->Destroy();
    TestNull(TEXT("destroyed map is not reused"), AEIMapActor::Find(A));
    AEIMapActor* Replacement = A->SpawnActor<AEIMapActor>();
    TestEqual(TEXT("replacement found"), AEIMapActor::Find(A), static_cast<const AEIMapActor*>(Replacement));
    Mode->Set(0, ECVF_SetByCode);
    const uint64 Before = AEIMapActor::LookupTraversalCount();
    for (int32 I = 0; I < 8; ++I) TestEqual(TEXT("uncached returns same map"), AEIMapActor::Find(A), static_cast<const AEIMapActor*>(Replacement));
    TestEqual(TEXT("counterfactual enumerates every time"), AEIMapActor::LookupTraversalCount() - Before, uint64(8));
    return true;
}
#endif
