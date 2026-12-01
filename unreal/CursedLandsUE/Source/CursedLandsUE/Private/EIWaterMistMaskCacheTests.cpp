#if WITH_DEV_AUTOMATION_TESTS
#include "EIWaterMist.h"
#include "EIGameData.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "TextureResource.h"
#include "UObject/GarbageCollection.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterMistMaskCacheTest,"CursedLands.Development.Rendering.WaterMistMaskCache",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEIWaterMistMaskCacheTest::RunTest(const FString& Parameters)
{
 if(!TestNotNull(TEXT("native engine context"),GEngine))return false;
 const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
 auto World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
 if(!TestNotNull(TEXT("isolated real mist world"),World))return false;
 GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
 ON_SCOPE_EXIT{if(World->HasBegunPlay())World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
 auto Mist=World->SpawnActor<AEIWaterMist>();
 if(!TestNotNull(TEXT("actual mist actor"),Mist))return false;
 Mist->Base=UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIWaterMist.M_EIWaterMist"));
 Mist->Cube=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
 if(!TestTrue(TEXT("actual mist volume material and engine cube prerequisites"),Mist->Base&&Mist->Cube))return false;
 TestNull(TEXT("fixture has no shared game-instance/data context"),World->GetGameInstance());
 auto Source=[](int32 Value){ei::mist::Mask Mask;Mask.count=1;Mask.low=2.f;Mask.high=3.f;for(size_t I=0;I<Mask.texels.size();++I)Mask.texels[I]=float(Value)+float(I)/1024.f;return Mask;};
 auto Prepare=[&](int32 X){
  for(int32 Y=-1;Y<=1;++Y)for(int32 I=X-1;I<=X+1;++I)Mist->Cache.try_emplace({I,Y},ei::mist::Mask());
  Mist->Cache[{X,0}]=Source(X+1);
 };
 auto Admit=[&](int32 X){Prepare(X);Mist->Admit({(float(X)+.5f)*ei::mist::Cell,.5f*ei::mist::Cell});};
 auto Texture=[&](int32 X)->UTexture2D*{
  const auto* Volume=Mist->Live.Find(FIntPoint(X,0));UTexture* Found=nullptr;
  if(Volume&&Volume->Material)Volume->Material->GetTextureParameterValue(FMaterialParameterInfo(TEXT("SourceMask")),Found);
  return Cast<UTexture2D>(Found);
 };
 auto Pixels=[&](int32 X,UTexture2D* Texture){
  if(!TestNotNull(TEXT("live material references actual mask texture"),Texture))return false;
  const bool Shape=TestEqual(TEXT("mask width preserved"),Texture->GetSizeX(),ei::mist::Grid)&TestEqual(TEXT("mask height preserved"),Texture->GetSizeY(),ei::mist::Grid);
  auto& Mip=Texture->GetPlatformData()->Mips[0];const auto Expected=Source(X+1);
  if(!TestEqual(TEXT("actual mask byte count"),Mip.BulkData.GetBulkDataSize(),int64(sizeof(float)*Expected.texels.size())))return false;
  const void* Bytes=Mip.BulkData.LockReadOnly();
  const bool Match=Bytes&&FMemory::Memcmp(Bytes,Expected.texels.data(),sizeof(float)*Expected.texels.size())==0;Mip.BulkData.Unlock();
  return TestTrue(TEXT("exact float32 source-mask texels preserved"),Match)&&Shape;
 };
 Admit(0);auto First=Texture(0);if(!TestNotNull(TEXT("first actual admitted mask"),First)||!Pixels(0,First))return false;
 TWeakObjectPtr<UTexture2D> FirstWeak=First;Admit(2);auto Second=Texture(2);if(!TestNotNull(TEXT("second actual admitted mask"),Second)||!Pixels(2,Second))return false;
 AddInfo(TEXT("WATER_MIST_MASK_CACHE_READY actualAdmit+material+cube+isolatedWorld+exactTexturePixels"));
 TestFalse(TEXT("leaving cell destroys live volume"),Mist->Live.Contains(FIntPoint(0,0)));
 CollectGarbage(RF_NoFlags);TestTrue(TEXT("dormant cached mask survives real GC"),FirstWeak.IsValid());
 for(int32 Repeat=0;Repeat<32;++Repeat){
  Admit(0);TestTrue(TEXT("cached first-cell texture reused on reentry"),Texture(0)==First);Pixels(0,Texture(0));
  Admit(2);TestTrue(TEXT("cached second-cell texture reused on reentry"),Texture(2)==Second);Pixels(2,Texture(2));
 }
 TestEqual(TEXT("two source cells retain only two GPU masks"),Mist->Masks.Num(),2);
 TestTrue(TEXT("GPU masks stay bounded by CPU mask entries"),size_t(Mist->Masks.Num())<=Mist->Cache.size());
 Mist->ClearVolumes();Mist->Cache.clear();CollectGarbage(RF_NoFlags);
 TestEqual(TEXT("signature/time/water reset clears GPU masks"),Mist->Masks.Num(),0);TestFalse(TEXT("reset mask released after real GC"),FirstWeak.IsValid());
 TWeakObjectPtr<UTexture2D> Evicted;
 for(int32 X=0;X<24;++X){
  Admit(X);Pixels(X,Texture(X));if(X==0)Evicted=Texture(0);
  TestTrue(TEXT("CPU cell cache retains established sixteen-entry bound"),Mist->Cache.size()<=size_t(ei::mist::CacheCells));
  TestTrue(TEXT("GPU masks follow CPU eviction bound"),Mist->Masks.Num()<=ei::mist::CacheCells);
 }
 TestFalse(TEXT("early cell actually evicted from CPU cache"),Mist->Cache.contains({0,0}));
 CollectGarbage(RF_NoFlags);TestFalse(TEXT("evicted dormant mask released after real GC"),Evicted.IsValid());
 TestEqual(TEXT("preseeded admission needs no terrain decoder or extra cell builds"),Mist->CellsBuilt,0);
 auto Last=Texture(23);Pixels(23,Last);TWeakObjectPtr<UTexture2D> LastWeak=Last;
 Mist->ClearVolumes();Mist->Cache.clear();CollectGarbage(RF_NoFlags);TestFalse(TEXT("final reset releases last GPU mask"),LastWeak.IsValid());
 return true;
}
#endif
