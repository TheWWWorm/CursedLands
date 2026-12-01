#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopSessionReplicaIsolationTest,"CursedLands.Coop.Session.ReplicaIsolation",
    (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEICoopSessionReplicaIsolationTest::RunTest(const FString& Parameters) {
    UGameInstance* Instance=nullptr;
    if(GEngine)for(const auto& Context:GEngine->GetWorldContexts())if(auto Existing=Context.World();Existing && Existing->GetGameInstance()){Instance=Existing->GetGameInstance();break;}
    if(!TestNotNull(TEXT("real existing instance"),Instance))return false;
    auto OriginalWorld=Instance->GetWorld();
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated registered world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);World->SetGameInstance(Instance);
    ON_SCOPE_EXIT {World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);if(GEngine->GetWorldContextFromWorld(World))GEngine->DestroyWorldContext(World);};
    World->InitializeActorsForPlay(FURL());
    FActorSpawnParameters Params;Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto Mode=World->SpawnActor<AEICoopSessionPlayGameMode>(FVector::ZeroVector,FRotator::ZeroRotator,Params);
    auto Existing=World->SpawnActor<AEIUnit>(FVector(0,0,200),FRotator::ZeroRotator,Params);
    if(!TestTrue(TEXT("actual native actors spawned"),Mode && Existing))return false;
    TestFalse(TEXT("default has no active isolation hook"),Mode->AuthorityUnitSpawnHandle.IsValid());
    TestTrue(TEXT("real inherited Pawn replication is the before control"),Existing->GetIsReplicated());
    Mode->InstallAuthorityUnitIsolation();
    TestTrue(TEXT("world-owned handler installed"),Mode->AuthorityUnitSpawnHandle.IsValid());
    TestFalse(TEXT("existing actual authority actor no longer replicates"),Existing->GetIsReplicated());
    TestFalse(TEXT("existing movement no longer replicates"),Existing->IsReplicatingMovement());
    auto Later=World->SpawnActor<AEIUnit>(FVector(300,0,200),FRotator::ZeroRotator,Params);
    if(!TestNotNull(TEXT("later script-style native spawn"),Later))return false;
    TestTrue(TEXT("later actor isolated before SpawnActor returns and before metadata ticks"),!Later->GetIsReplicated()&&!Later->IsReplicatingMovement());
    auto Deferred=World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),FTransform(FVector(600,0,200)),nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if(!TestNotNull(TEXT("deferred native candidate"),Deferred))return false;
    TestTrue(TEXT("unfinished deferred actor already isolated before initialization or a metadata tick"),!Deferred->GetIsReplicated()&&!Deferred->IsReplicatingMovement());
    UGameplayStatics::FinishSpawningActor(Deferred,FTransform(FVector(600,0,200)));
    TestTrue(TEXT("finished deferred candidate isolated before publication"),!Deferred->GetIsReplicated()&&!Deferred->IsReplicatingMovement());
    Mode->EndPlay(EEndPlayReason::Quit);
    TestFalse(TEXT("actual EndPlay removes the world delegate"),Mode->AuthorityUnitSpawnHandle.IsValid());
    auto Control=World->SpawnActor<AEIUnit>(FVector(900,0,200),FRotator::ZeroRotator,Params);
    TestTrue(TEXT("handler removal preserves later ordinary/default actor behavior"),Control&&Control->GetIsReplicated());
    TestTrue(TEXT("instance world ownership never rebound"),Instance->GetWorld()==OriginalWorld);
    return true;
}
#endif
