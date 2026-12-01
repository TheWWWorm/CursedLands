#if WITH_DEV_AUTOMATION_TESTS
#include "EIArenaFxOwner.h"
#include "EIMapActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/GarbageCollection.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaFxOwnerIdentityTest,"CursedLands.Arena.Particles.BirthOwnerIdentity",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIArenaFxOwnerIdentityTest::RunTest(const FString& Parameters)
{
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* A=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    UWorld* B=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    ON_SCOPE_EXIT{if(A)A->DestroyWorld(false);if(B)B->DestroyWorld(false);};
    if(!TestTrue(TEXT("isolated worlds"),A&&B))return false;
    auto MapA=A->SpawnActor<AEIMapActor>(),MapA2=A->SpawnActor<AEIMapActor>(),MapB=B->SpawnActor<AEIMapActor>();
    if(!TestTrue(TEXT("real map actors"),MapA&&MapA2&&MapB))return false;
    FEIArenaFxOwner Own(A,MapA,7,0),Copy=Own,NewGeneration(A,MapA,8,0),OtherMap(A,MapA2,7,0),OtherWorld(B,MapB,7,0),Empty;
    TestTrue(TEXT("same birth matches"),Own.Matches(Copy));
    TestTrue(TEXT("same board place across generations"),Own.SamePlace(NewGeneration));
    TestFalse(TEXT("old generation cannot own replacement"),Own.Matches(NewGeneration));
    TestFalse(TEXT("map identity does not alias"),Own.Matches(OtherMap));
    TestFalse(TEXT("world identity does not alias"),Own.Matches(OtherWorld));
    TestFalse(TEXT("empty campaign token cannot request retirement"),Empty.Matches(Empty));
    TWeakObjectPtr<UWorld> WeakA=A,WeakB=B;
    A->DestroyWorld(false);A=nullptr;B->DestroyWorld(false);B=nullptr;
    // Collect the disposable test worlds while the normal engine is alive.
    // This is the actual stale-weak-pointer case, not a fabricated null token.
    CollectGarbage(RF_NoFlags,true);
    TestNull(TEXT("first old world genuinely collected"),WeakA.Get());
    TestNull(TEXT("second old world genuinely collected"),WeakB.Get());
    TestFalse(TEXT("collected birth is not live"),Own.IsLive());
    TestTrue(TEXT("serial identity survives collection"),Own.HasIdentity()&&Own.Matches(Copy));
    TestFalse(TEXT("two stale maps are not the same owner"),Own.Matches(OtherMap));
    TestFalse(TEXT("two stale worlds are not the same owner"),Own.Matches(OtherWorld));
    TestFalse(TEXT("stale generation is still isolated"),Own.Matches(NewGeneration));
    return true;
}
#endif
