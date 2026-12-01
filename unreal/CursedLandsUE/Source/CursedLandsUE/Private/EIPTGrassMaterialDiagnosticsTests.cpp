#if WITH_DEV_AUTOMATION_TESTS
#include "EIPTGrassMaterialDiagnostics.h"
#include "EIGrass.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPTGrassMaterialDiagnosticsTest,"CursedLands.Rendering.Grass.MaterialDiagnostics",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)

bool FEIPTGrassMaterialDiagnosticsTest::RunTest(const FString& Parameters)
{
    FJsonObject Empty;EIPTGrassMaterialDiagnostics::Append(nullptr,Empty);
    const auto& EmptyReport=Empty.GetObjectField(TEXT("grass_material_diagnostics"));
    TestFalse(TEXT("null world explicitly unavailable"),EmptyReport->GetBoolField(TEXT("world_available")));
    TestEqual(TEXT("null world has no bindings"),EmptyReport->GetArrayField(TEXT("bindings")).Num(),0);
    if(!TestNotNull(TEXT("actual world registry"),GEngine))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated native world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT {World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    TestTrue(TEXT("fixture has actual world context"),GEngine->GetWorldContextFromWorld(World)!=nullptr);
    TestTrue(TEXT("fixture never borrows game instance"),World->GetGameInstance()==nullptr);
    World->InitializeActorsForPlay(FURL());
    auto Grass=World->SpawnActor<AEIGrass>();
    if(!TestNotNull(TEXT("actual grass actor"),Grass))return false;
    Grass->SetActorTickEnabled(false);
    auto Parent=NewObject<UMaterial>(Grass,TEXT("M_EIGrass"));
    Parent->TwoSided=true;Parent->bTangentSpaceNormal=false;Parent->SetShadingModel(MSM_TwoSidedFoliage);
    auto MID=UMaterialInstanceDynamic::Create(Parent,Grass,TEXT("DiagnosticGrassMID"));
    auto Mesh=NewObject<UStaticMesh>(Grass);
    Mesh->GetStaticMaterials().Add(FStaticMaterial(MID));
    Mesh->GetStaticMaterials().Add(FStaticMaterial(MID));
    Mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr));
    auto Component=NewObject<UStaticMeshComponent>(Grass);
    Grass->AddInstanceComponent(Component);Component->SetStaticMesh(Mesh);
    // No geometry registration/render-thread access is needed to inspect real
    // component bindings. The unrelated actor is an exclusion control.
    auto Other=World->SpawnActor<AActor>();auto Foreign=NewObject<UStaticMeshComponent>(Other);
    Other->AddInstanceComponent(Foreign);Foreign->SetStaticMesh(Mesh);
    const IConsoleVariable* Backface=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SampledLighting.Indirect.BackfaceLighting"));
    const FString Before=Backface?Backface->GetString():FString();
    FJsonObject Capture;EIPTGrassMaterialDiagnostics::Append(World,Capture);
    const auto& Report=Capture.GetObjectField(TEXT("grass_material_diagnostics"));
    TestEqual(TEXT("only real grass actors enumerated"),Report->GetIntegerField(TEXT("actor_count")),1);
    TestEqual(TEXT("only grass mesh components enumerated"),Report->GetIntegerField(TEXT("component_count")),1);
    TestEqual(TEXT("shared MID deduplicated"),Report->GetIntegerField(TEXT("material_count")),1);
    TestEqual(TEXT("all actual slots including null retained"),Report->GetArrayField(TEXT("bindings")).Num(),3);
    const auto& Bindings=Report->GetArrayField(TEXT("bindings"));
    TestTrue(TEXT("first MID binding observed"),Bindings[0]->AsObject()->GetBoolField(TEXT("material_available")));
    TestEqual(TEXT("second MID shares actual material identity"),Bindings[1]->AsObject()->GetIntegerField(TEXT("material_index")),0);
    TestFalse(TEXT("null binding remains explicit"),Bindings[2]->AsObject()->GetBoolField(TEXT("material_available")));
    const auto& Row=Report->GetArrayField(TEXT("materials"))[0]->AsObject();
    TestEqual(TEXT("classification uses actual base material"),Row->GetStringField(TEXT("family")),FString(TEXT("procedural_grass")));
    TestEqual(TEXT("actual MID class observed"),Row->GetStringField(TEXT("class")),MID->GetClass()->GetPathName());
    TestEqual(TEXT("actual parent chain retained"),Row->GetArrayField(TEXT("parent_chain")).Num(),2);
    TestTrue(TEXT("actual declared two sided"),Row->GetBoolField(TEXT("two_sided")));
    TestTrue(TEXT("actual declared foliage shading"),Row->GetBoolField(TEXT("two_sided_foliage")));
    TestFalse(TEXT("actual declared world space normal"),Row->GetBoolField(TEXT("base_tangent_space_normal")));
    const auto& Ground=Row->GetObjectField(TEXT("scalar_parameters"))->GetObjectField(TEXT("GroundNormal"));
    TestFalse(TEXT("absent graph parameter is unavailable"),Ground->GetBoolField(TEXT("available")));
    TestFalse(TEXT("absent parameter never fabricated as zero"),Ground->HasField(TEXT("value")));
    TestFalse(TEXT("CPU declarations never prove GPU evaluation"),Report->GetBoolField(TEXT("actual_gpu_material_evaluation_observed")));
    TestFalse(TEXT("game thread readiness never proves fallback"),Report->GetBoolField(TEXT("render_thread_fallback_observed")));
    TestEqual(TEXT("diagnostics never alter backface CVar"),Backface?Backface->GetString():FString(),Before);
    TestTrue(TEXT("component MID binding unchanged"),Component->GetMaterial(0)==MID && Component->GetMaterial(1)==MID);
    TestTrue(TEXT("parent identity unchanged"),MID->Parent==Parent);
    TestTrue(TEXT("material flags unchanged"),Parent->TwoSided && !Parent->bTangentSpaceNormal && Parent->GetShadingModels().HasShadingModel(MSM_TwoSidedFoliage));
    TestFalse(TEXT("fixture does not fake BeginPlay"),World->HasBegunPlay());
    return !HasAnyErrors();
}
#endif
