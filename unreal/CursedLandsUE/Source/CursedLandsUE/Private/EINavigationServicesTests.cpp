#if WITH_DEV_AUTOMATION_TESTS
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIPathFollowingComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NavigationSystem.h"
#include "AI/Navigation/AvoidanceManager.h"
#include "Navigation/CrowdFollowingComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINavigationServicesTest,"CursedLands.Campaign.Navigation.Services",
    (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEINavigationServicesTest::RunTest(const FString& Parameters) {
    if(!TestNotNull(TEXT("actual engine"),GEngine))return false;
    UGameInstance* Instance=nullptr;
    for(const auto& Context:GEngine->GetWorldContexts())if(auto Existing=Context.World();Existing&&Existing->GetGameInstance()){Instance=Existing->GetGameInstance();break;}
    if(!TestNotNull(TEXT("existing actual game instance"),Instance))return false;
    auto OriginalWorld=Instance->GetWorld();
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(true).CreateAISystem(true);
    auto World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated navigation world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);World->SetGameInstance(Instance);
    ON_SCOPE_EXIT {World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);if(GEngine->GetWorldContextFromWorld(World))GEngine->DestroyWorldContext(World);};
    World->InitializeActorsForPlay(FURL());
    auto Navigation=FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    if(!TestNotNull(TEXT("real runtime navigation system remains enabled"),Navigation))return false;
    TestNull(TEXT("unused Detour crowd manager is not constructed without Recast"),Navigation->GetCrowdManager());
    TestNotNull(TEXT("independent real RVO avoidance manager remains available"),World->GetAvoidanceManager());
    FActorSpawnParameters P;P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto Unit=World->SpawnActor<AEIUnit>(FVector(0,0,200),FRotator::ZeroRotator,P);
    auto Controller=World->SpawnActor<AEIUnitAI>();
    if(!TestTrue(TEXT("actual character and gameplay AI"),Unit&&Controller))return false;
    TestTrue(TEXT("existing native CharacterMovement RVO stays enabled"),Unit->GetCharacterMovement()->bUseRVOAvoidance);
    auto Following=Controller->GetPathFollowingComponent();
    TestTrue(TEXT("actual final-request path following remains installed"),Following&&Following->IsA<UEIPathFollowingComponent>());
    TestFalse(TEXT("gameplay does not use a Detour crowd following component"),Following&&Following->IsA<UCrowdFollowingComponent>());
    TestTrue(TEXT("shared instance world is never rebound"),Instance->GetWorld()==OriginalWorld);
    return true;
}
#endif
