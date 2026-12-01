#if WITH_DEV_AUTOMATION_TESTS
#include "EIAmbientLife.h"
#include "EIStreamAssetInventory.h"
#include "EIUnrealConvert.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/GarbageCollection.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAmbientParticleBufferTest,"CursedLands.Development.Rendering.AmbientParticleBufferLifecycle",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEIAmbientParticleBufferTest::RunTest(const FString& Parameters){
 if(!TestNotNull(TEXT("engine available"),GEngine))return false;
 const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
 UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);if(!TestNotNull(TEXT("isolated actual component world"),World))return false;GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
 ON_SCOPE_EXIT{if(World){World->DestroyWorld(false);GEngine->DestroyWorldContext(World);}};
 const auto Actor=World->SpawnActor<AEIAmbientLife>();if(!TestNotNull(TEXT("production ambient actor"),Actor))return false;
 Actor->InitializeParticles(UMaterial::GetDefaultMaterial(MD_Surface));const auto Component=Actor->Component.Get();if(!TestNotNull(TEXT("actual persistent procedural component"),Component))return false;
 const auto Material=Actor->Material.Get();const auto Legacy=GetDefault<UStaticMeshComponent>();
 TestEqual(TEXT("legacy explicit collision disabled"),Component->GetCollisionEnabled(),ECollisionEnabled::NoCollision);TestFalse(TEXT("no navigation export"),Component->CanEverAffectNavigation());TestFalse(TEXT("legacy shadows disabled"),bool(Component->CastShadow));TestFalse(TEXT("legacy decals disabled"),bool(Component->bReceivesDecals));TestEqual(TEXT("legacy RT visibility intent retained"),bool(Component->bVisibleInRayTracing),bool(Legacy->bVisibleInRayTracing));TestEqual(TEXT("legacy main pass intent retained"),bool(Component->bRenderInMainPass),bool(Legacy->bRenderInMainPass));
 FEIStreamAssetInventory AllocationEvents(250000,8192,0,true);TestTrue(TEXT("real create/delete observer arms"),AllocationEvents.BeginEvents());
 std::vector<ei::ambient::Record> Records(2);Records[0].point={1,2,3};Records[0].kind=1;Records[0].seed=.25f;Records[0].size=.13f;Records[1].point={-4,5,6};Records[1].kind=7;Records[1].seed=.75f;Records[1].size=.055f;
 Actor->ApplyParticleRecords(Records,2);const auto FirstSection=Component->GetProcMeshSection(0);if(!TestNotNull(TEXT("actual fixed section"),FirstSection))return false;
 TestEqual(TEXT("one geometry creation"),Actor->ParticleGeometryCreates,1);TestEqual(TEXT("fixed vertices incl two unindexed bounds points"),FirstSection->ProcVertexBuffer.Num(),1154);TestEqual(TEXT("fixed topology"),FirstSection->ProcIndexBuffer.Num(),1152);TestFalse(TEXT("no collision cooking for section"),FirstSection->bEnableCollision);
 for(int I=0;I<12;++I){const auto& V=FirstSection->ProcVertexBuffer[I];const auto& R=Records[std::size_t(I/6)];TestTrue(TEXT("same native float anchor payload"),V.Position.Equals(FVector(EIUnreal::Pos(R.point)),.0001));TestTrue(TEXT("same seed kind UV1"),V.UV1.Equals(FVector2D(R.seed,R.kind),.0001));TestTrue(TEXT("same scale UV2"),V.UV2.Equals(FVector2D(R.size*2,0),.0001));}
 FBox Expected(ForceInit);for(const auto& R:Records)Expected+=FVector(EIUnreal::Pos(R.point));Expected.Min-=FVector(150,150,50);Expected.Max+=FVector(150,150,400);TestTrue(TEXT("legacy asymmetric WPO min bounds"),FirstSection->SectionLocalBox.Min.Equals(Expected.Min,.01));TestTrue(TEXT("legacy asymmetric WPO max bounds"),FirstSection->SectionLocalBox.Max.Equals(Expected.Max,.01));
 auto FirstVertex=FirstSection->ProcVertexBuffer.GetData();auto FirstIndex=FirstSection->ProcIndexBuffer.GetData();
 for(int N:{1,192,0,7}){Records.resize(std::size_t(N));Actor->ApplyParticleRecords(Records,1);const auto Current=Component->GetProcMeshSection(0);TestTrue(TEXT("same component and section throughout updates"),Actor->Component.Get()==Component&&Current==FirstSection);TestTrue(TEXT("same CPU section vertex/index allocations"),Current->ProcVertexBuffer.GetData()==FirstVertex&&Current->ProcIndexBuffer.GetData()==FirstIndex);TestTrue(TEXT("same material"),Component->GetMaterial(0)==Material);TestEqual(TEXT("empty admission visibility only"),Component->IsVisible(),N>0);}
 TestEqual(TEXT("section created exactly once"),Actor->ParticleGeometryCreates,1);TestEqual(TEXT("four in-place geometry updates"),Actor->ParticleGeometryUpdates,4);
 AllocationEvents.Stop();TestTrue(TEXT("actual closed observer history complete"),AllocationEvents.EventHistoryComplete());TestEqual(TEXT("reported failure: no repeated UStaticMesh allocations"),AllocationEvents.Events()->total(ei::stream_events::Type::StaticMesh,ei::stream_events::Kind::Create),0u);
 TWeakObjectPtr<UProceduralMeshComponent> WeakComponent=Component;CollectGarbage(RF_NoFlags);TestTrue(TEXT("registered component survives ordinary GC"),WeakComponent.IsValid());
 World->DestroyWorld(false);GEngine->DestroyWorldContext(World);World=nullptr;CollectGarbage(RF_NoFlags);TestFalse(TEXT("component retires with owning world"),WeakComponent.IsValid());return !HasAnyErrors();
}
#endif
