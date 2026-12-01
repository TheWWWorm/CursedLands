#if WITH_DEV_AUTOMATION_TESTS
#include "EIGroundVolumeSpawn.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "VT/RuntimeVirtualTexture.h"
#include "VT/RuntimeVirtualTextureVolume.h"
#include "Components/RuntimeVirtualTextureComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "HAL/ThreadSafeCounter.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
namespace {
class FGroundVolumeMobilityCapture final : public FOutputDevice {
public:
    FThreadSafeCounter Warnings;
    virtual void Serialize(const TCHAR* Message,ELogVerbosity::Type Verbosity,const FName& Category) override {
        if(Verbosity==ELogVerbosity::Warning && Category==FName(TEXT("PIE")) && FString(Message).Contains(TEXT("VirtualTextureComponent")))Warnings.Increment();
    }
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGroundVolumeSpawnTest,"CursedLands.Development.Rendering.GroundVolumeSpawn",
    (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEIGroundVolumeSpawnTest::RunTest(const FString& Parameters) {
    if(!TestNotNull(TEXT("actual engine"),GEngine))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT {World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);if(GEngine->GetWorldContextFromWorld(World))GEngine->DestroyWorldContext(World);};
    World->InitializeActorsForPlay(FURL());
    auto Owner=World->SpawnActor<AActor>();
    auto Source=LoadObject<URuntimeVirtualTexture>(nullptr,TEXT("/Game/EI/RVT_EIGround.RVT_EIGround"));
    // A virtual texture owns projection state. Give this isolated world its
    // own transient copy so the fixture cannot replace the live world's RVT.
    auto Texture=Source?DuplicateObject<URuntimeVirtualTexture>(Source,GetTransientPackage(),MakeUniqueObjectName(GetTransientPackage(),URuntimeVirtualTexture::StaticClass(),FName(TEXT("GroundVolumeRegressionRVT")))):nullptr;
    if(!TestTrue(TEXT("actual owner and isolated original-configuration RVT"),Owner&&Texture&&Texture!=Source))return false;
    Texture->ClearFlags(RF_Public|RF_Standalone);Texture->SetFlags(RF_Transient);
    const FTransform Box(FQuat(FRotator(0,37,0)),FVector(1250.5,-6400,-5000),FVector(6400,3200,12000));
    FGroundVolumeMobilityCapture Capture;GLog->AddOutputDevice(&Capture);
    ON_SCOPE_EXIT {GLog->RemoveOutputDevice(&Capture);};
    auto Volume=EIGroundVolumeSpawn::Spawn(World,Owner,Box,Texture);
    if(!TestNotNull(TEXT("real native RVT volume spawned"),Volume))return false;
    TestTrue(TEXT("actor projection transform exact at initial spawn"),Volume->GetActorTransform().Equals(Box,1.e-4));
    TestTrue(TEXT("stationary component projection transform exact"),Volume->VirtualTextureComponent->GetComponentTransform().Equals(Box,1.e-4));
    TestTrue(TEXT("original stationary mobility retained"),Volume->VirtualTextureComponent->Mobility==EComponentMobility::Stationary);
    TestTrue(TEXT("ground texture binding retained"),Volume->VirtualTextureComponent->GetVirtualTexture()==Texture);
    const auto Actual=Volume->VirtualTextureComponent->GetBounds();
    const FBox Expected=FBox(FVector::ZeroVector,FVector::OneVector).TransformBy(Box);
    TestTrue(TEXT("actual unit-box world bounds unchanged"),Actual.GetBox().Min.Equals(Expected.Min,1.e-3)&&Actual.GetBox().Max.Equals(Expected.Max,1.e-3));
    TestEqual(TEXT("no post-registration mobility warning"),Capture.Warnings.GetValue(),0);
    TestNull(TEXT("missing world cannot create an orphan volume"),EIGroundVolumeSpawn::Spawn(nullptr,Owner,Box,Texture));
    Volume->Destroy();return true;
}
#endif
