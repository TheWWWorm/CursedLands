#if WITH_DEV_AUTOMATION_TESTS
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EIGraphicsSettings.h"
#include "EIRenderLighting.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFigurePTSelectionGlowTest,"CursedLands.Rendering.Figure.PTSelectionGlow",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)

bool FEIFigurePTSelectionGlowTest::RunTest(const FString& Parameters)
{
    if(!TestNotNull(TEXT("actual engine registry"),GEngine))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated figure material world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT {World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    World->InitializeActorsForPlay(FURL());
    auto* A=World->SpawnActor<AEIUnit>();auto* B=World->SpawnActor<AEIUnit>();
    if(!TestTrue(TEXT("actual unit figures"),A&&B&&A->Figure&&B->Figure))return false;
    TestTrue(TEXT("no borrowed game instance"),World->GetGameInstance()==nullptr);
    auto* Cube=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
    if(!TestNotNull(TEXT("actual part mesh"),Cube))return false;
    TArray<UMaterialInstanceDynamic*> Shared;TArray<UStaticMeshComponent*> Parts;
    const auto Scalar=[&](UMaterialInterface* M){float Value=-1;TestTrue(TEXT("real authored Lit scalar"),M&&M->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Lit")),Value));return Value;};
    const auto Part=[&](AEIUnit* Owner,UMaterialInterface* Material){auto* P=NewObject<UStaticMeshComponent>(Owner);P->SetStaticMesh(Cube);P->SetMaterial(0,Material);P->SetCollisionEnabled(ECollisionEnabled::NoCollision);P->SetupAttachment(Owner->Figure);P->RegisterComponent();return P;};
    for(const TCHAR* Path:{TEXT("/Game/EI/M_EIFigure.M_EIFigure"),TEXT("/Game/EI/M_EIFigureMasked.M_EIFigureMasked"),TEXT("/Game/EI/M_EIFigureStealth.M_EIFigureStealth")})
    {
        auto* Base=LoadObject<UMaterialInterface>(nullptr,Path);
        if(!TestNotNull(TEXT("real authored figure variant"),Base))return false;
        auto* M=UMaterialInstanceDynamic::Create(Base,World->GetWorldSettings());M->SetScalarParameterValue(TEXT("Lit"),0);M->SetScalarParameterValue(TEXT("Sharp"),.23f);M->SetVectorParameterValue(TEXT("Tint"),FLinearColor(.2f,.4f,.6f));Shared.Add(M);
        auto* P=Part(A,M);Parts.Add(P);A->Figure->PartComponents.Add(P);
    }
    auto* Head=Part(A,Shared[0]);A->Figure->DetailHead=Head;
    auto* Other=Part(B,Shared[0]);B->Figure->PartComponents.Add(Other);
    A->Figure->RefreshLighting(0);A->Figure->SetLit(true,UEIFigureComponent::LitSelected);
    TArray<UMaterialInterface*> Owned;for(auto* P:Parts){Owned.Add(P->GetMaterial(0));TestTrue(TEXT("highlight owns its MID"),P->GetMaterial(0)->GetOuter()==A);}
    const auto Check=[&](float Expected){
        for(int32 I=0;I<Parts.Num();++I){TestEqual(TEXT("actual material emission follows mode"),Scalar(Parts[I]->GetMaterial(0)),Expected);TestTrue(TEXT("mode preserves MID identity"),Parts[I]->GetMaterial(0)==Owned[I]);float Sharp=0;Parts[I]->GetMaterial(0)->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Sharp")),Sharp);TestEqual(TEXT("authored override preserved"),Sharp,.23f);}
        TestEqual(TEXT("detailed head follows same emission rule"),Scalar(Head->GetMaterial(0)),Expected);
        TestEqual(TEXT("unselected other unit remains dark"),Scalar(Other->GetMaterial(0)),0.f);
        for(auto* M:Shared)TestEqual(TEXT("shared cache never changed"),Scalar(M),0.f);
    };
    Check(1);for(int32 Mode:{2,3,1,0,3}){A->Figure->RefreshLighting(Mode);Check(Mode==2||Mode==3?0.f:1.f);TestTrue(TEXT("mode retains selection request"),A->Figure->LitBy(UEIFigureComponent::LitSelected));}
    A->Figure->SetLit(true,UEIFigureComponent::LitQuest);A->Figure->SetLit(false,UEIFigureComponent::LitSelected);Check(0);
    TestTrue(TEXT("overlapping quest request retained"),A->Figure->LitBy(UEIFigureComponent::LitQuest));
    A->Figure->RefreshLighting(1);Check(1);A->Figure->RefreshLighting(3);Check(0);
    // Existing world lifecycle supplies actual mode once, including a paused
    // figure; explicit mode arguments above test the MID policy, not fake RHI.
    A->SetActorTickEnabled(false);A->Figure->SetComponentTickEnabled(false);EIGraphicsSettings::RefreshWorld(World);
    Check(EIRenderLighting::EffectiveMode()==2||EIRenderLighting::EffectiveMode()==3?0.f:1.f);
    A->Figure->RefreshLighting(3);A->Figure->SetLit(false,UEIFigureComponent::LitQuest);A->Figure->RefreshLighting(0);Check(0);
    TestFalse(TEXT("all reasons really clear"),A->Figure->IsLit());
    A->Figure->RefreshLighting(3);A->Figure->SetLit(true,UEIFigureComponent::LitSelected);
    auto* Rebuilt=Part(A,Shared[0]);A->Figure->PartComponents.Add(Rebuilt);A->Figure->SetLit(true,UEIFigureComponent::LitSelected);
    TestEqual(TEXT("newly rebuilt selected part stays nonemissive in PT"),Scalar(Rebuilt->GetMaterial(0)),0.f);
    A->Figure->RefreshLighting(0);TestEqual(TEXT("rebuilt part restores non-PT selection"),Scalar(Rebuilt->GetMaterial(0)),1.f);
    TestFalse(TEXT("world never fakes BeginPlay"),World->HasBegunPlay());
    return !HasAnyErrors();
}
#endif
