#if WITH_DEV_AUTOMATION_TESTS
#include "EILever.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/HitResult.h"
#include "ProceduralMeshComponent.h"
#include "Interfaces/Interface_CollisionDataProvider.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"

namespace {
class FLeverProcWarnings : public FOutputDevice
{
public:
    TSet<FString> Components;
    int32 Degenerate=0;
    virtual void Serialize(const TCHAR* Text,ELogVerbosity::Type Verbosity,const FName& Category) override
    {
        if (Verbosity!=ELogVerbosity::Warning || Category!=TEXT("LogProceduralComponent")) return;
        const FString Message(Text);
        if (!Message.Contains(TEXT("degenerate triangle"))) return;
        for (const FString& Component:Components)
            if (Message.Contains(Component)) { ++Degenerate; break; }
        // This observer never consumes, suppresses, or downgrades the log.
    }
};

ei::LeverPart TrianglePart(bool bVertexOnly=false)
{
    ei::LeverPart P;
    P.part=bVertexOnly?"unused_bounds":"valid";
    P.at0.positions={{0,0,0},{1,0,0},{0,1,0}};
    P.at0.normals={{0,0,1},{0,0,1},{0,0,1}};
    P.at0.uv={{0,0},{1,0},{0,1}};
    P.at0.indices=bVertexOnly?std::vector<uint32_t>{0,0,1,1,2,1}
        :std::vector<uint32_t>{0,2,1,0,0,1,1,2,1};
    if (bVertexOnly) for(auto& V:P.at0.positions) V.x+=20;
    P.at1=P.at0;
    for(auto& V:P.at1.positions) V.z+=1;
    return P;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILeverTopologyTest,"CursedLands.Campaign.Lever.ProcTopology",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)
bool FEILeverTopologyTest::RunTest(const FString& Parameters)
{
    if (!TestNotNull(TEXT("engine"),GEngine) || !TestNotNull(TEXT("unfiltered log observer"),GLog)) return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,
        true,ERHIFeatureLevel::Num,&Init);
    if (!TestNotNull(TEXT("isolated lever physics world"),World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    FLeverProcWarnings Warnings;
    GLog->AddOutputDevice(&Warnings);
    ON_SCOPE_EXIT { GLog->RemoveOutputDevice(&Warnings); };
    auto Components=[&](AEILever* Lever,UProceduralMeshComponent*& Visual,UProceduralMeshComponent*& Shape)
    {
        TArray<UProceduralMeshComponent*> Found;
        Lever->GetComponents(Found);
        for (UProceduralMeshComponent* C:Found)
        {
            if(C->GetFName()==TEXT("Visual")) Visual=C;
            if(C->GetFName()==TEXT("Shape")) Shape=C;
            Warnings.Components.Add(C->GetFullName());
            C->bUseAsyncCooking=false; // deterministic actual collision cooking, no world tick
        }
        return Visual && Shape;
    };
    AEILever* Lever=World->SpawnActor<AEILever>();
    if (!TestNotNull(TEXT("actual production lever"),Lever)) return false;
    UProceduralMeshComponent *Visual=nullptr,*Shape=nullptr;
    if (!TestTrue(TEXT("unchanged named visual and target shape components"),Components(Lever,Visual,Shape))) return false;
    TestFalse(TEXT("uninitialized shape cannot register empty navigation bounds"),Shape->CanEverAffectNavigation());
    ei::MobObject Object;
    Object.kind="LEVER"; Object.templ="fixture"; Object.nid=991890; Object.leverStates=2;
    ei::LeverPart Empty;
    Empty.part="empty";
    const auto Valid=TrianglePart(),VertexOnly=TrianglePart(true);
    Lever->Setup(Object,FVector::ZeroVector,{Empty,Valid,VertexOnly},{},10);
    TestTrue(TEXT("valid target collision retains navigation admission"),Shape->CanEverAffectNavigation());
    const FProcMeshSection* V=Visual->GetProcMeshSection(1);
    const FProcMeshSection* S=Shape->GetProcMeshSection(1);
    if (!TestTrue(TEXT("valid source slot survives empty part without renumbering"),V && S)) return false;
    TestEqual(TEXT("visual effective face count"),V->ProcIndexBuffer.Num(),3);
    TestEqual(TEXT("shape effective face count"),S->ProcIndexBuffer.Num(),3);
    TestTrue(TEXT("exact existing Unreal winding retained"),V->ProcIndexBuffer==TArray<uint32>{0,1,2} && S->ProcIndexBuffer==V->ProcIndexBuffer);
    TestEqual(TEXT("vertex normal UV buffers retain source count"),V->ProcVertexBuffer.Num(),3);
    TestTrue(TEXT("source UV retained"),V->ProcVertexBuffer[1].UV0.Equals(FVector2D(1,0)));
    const FProcMeshSection* Unused=Visual->GetProcMeshSection(2);
    TestTrue(TEXT("vertex-only authored bounds are preserved"),Unused && Unused->ProcVertexBuffer.Num()==3 && Unused->ProcIndexBuffer.IsEmpty() && Lever->UseRadius()>1000);
    FTriMeshCollisionData Collision;
    Shape->GetPhysicsTriMeshData(&Collision,false);
    TestEqual(TEXT("collision exports the same single valid face"),Collision.Indices.Num(),1);
    TestTrue(TEXT("collision keeps original material section ID"),Collision.MaterialIndices.Num()==1 && Collision.MaterialIndices[0]==1);
    auto Trace=[&](float Z)
    {
        FHitResult Hit;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(EILeverTopology),true);
        const bool bHit=World->LineTraceSingleByChannel(Hit,FVector(25,-25,200),FVector(25,-25,-200),ECC_Visibility,Query);
        return bHit && Hit.GetActor()==Lever && Hit.GetComponent()==Shape && FMath::Abs(Hit.ImpactPoint.Z-Z)<.01;
    };
    TestTrue(TEXT("valid face still blocks actual complex collision"),Trace(0));
    Lever->SetState(1,0);
    TestTrue(TEXT("state target still moves actual collision"),Trace(100));
    Lever->Restore(0,.5f,true);
    TestTrue(TEXT("restored morph still moves actual collision"),Trace(50));

    AEILever* Reused=World->SpawnActor<AEILever>();
    UProceduralMeshComponent *RV=nullptr,*RS=nullptr;
    if (!TestTrue(TEXT("second real lever and components"),Reused && Components(Reused,RV,RS))) return false;
    Object.nid=991891;
    Reused->Setup(Object,FVector(5,0,0),{Valid},{},10);
    Reused->Setup(Object,FVector(5,0,0),{Empty},{},10);
    TestFalse(TEXT("truly empty target withdraws only its own navigation"),RS->CanEverAffectNavigation());
    TestFalse(TEXT("truly empty target exports no collision faces"),RS->ContainsPhysicsTriMeshData(false));
    TestTrue(TEXT("empty reused visual cannot retain stale geometry"),RV->GetProcMeshSection(0) && RV->GetProcMeshSection(0)->ProcVertexBuffer.IsEmpty());
    Reused->Setup(Object,FVector(5,0,0),{Valid},{},10);
    TestTrue(TEXT("valid geometry after an empty slot recreates visual and collision"),RV->GetProcMeshSection(0)->ProcIndexBuffer.Num()==3 && RS->ContainsPhysicsTriMeshData(false) && RS->CanEverAffectNavigation());
    TestEqual(TEXT("no repeated-index faces reach the engine call"),Warnings.Degenerate,0);
    TestFalse(TEXT("fixture does not fake gameplay BeginPlay"),World->HasBegunPlay());
    return true;
}
#endif
