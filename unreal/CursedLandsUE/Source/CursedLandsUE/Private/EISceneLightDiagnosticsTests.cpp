#if WITH_DEV_AUTOMATION_TESTS
#include "EISceneLightDiagnostics.h"
#include "EIRayShadows.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/PointLight.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace {
TSharedPtr<FJsonObject> LightInventoryFind(const FJsonObject& J,const TCHAR* Array,const UObject* Object)
{for(const auto& Value:J.GetArrayField(Array)){const auto Row=Value->AsObject();if(Row->GetNumberField(TEXT("component_object_id"))==double(Object->GetUniqueID()))return Row;}return nullptr;}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILightInventoryTest,"CursedLands.Development.Rendering.LightInventory",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEILightInventoryTest::RunTest(const FString& Parameters)
{
 if(!TestNotNull(TEXT("native engine world-context owner"),GEngine))return false;
 const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
 auto A=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
 auto B=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
 if(!TestTrue(TEXT("two actual isolated light worlds"),A&&B))return false;
 GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(A);GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(B);
 ON_SCOPE_EXIT {for(UWorld* World:{A,B}){if(World->HasBegunPlay())World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);}};
 auto Sun=A->SpawnActor<ADirectionalLight>();auto Foreign=B->SpawnActor<APointLight>();auto Selector=B->SpawnActor<AEIRayShadows>();
 if(!TestTrue(TEXT("actual native directional point and selector actors"),Sun&&Foreign&&Selector))return false;
 auto Main=CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent());Main->SetIntensity(1234);Main->SetCastShadows(true);Sun->SetActorRotation(FRotator(-40,120,0));
 auto Fill=NewObject<UDirectionalLightComponent>(Sun,TEXT("InventorySunFill"));Fill->SetupAttachment(Sun->GetRootComponent());Fill->SetIntensity(321);Fill->SetCastShadows(false);Fill->RegisterComponent();
 auto Unregistered=NewObject<UPointLightComponent>(Sun,TEXT("InventoryUnregistered"));Unregistered->SetupAttachment(Sun->GetRootComponent());
 auto Point=CastChecked<UPointLightComponent>(Foreign->GetLightComponent());Point->SetIntensity(11);Point->bUseInverseSquaredFalloff=false;Point->SetLightFalloffExponent(1);Point->SetCastShadows(false);Point->SetCastRaytracedShadows(ECastRayTracedShadow::Enabled);
 FJsonObject Json;EISceneLightDiagnostics::Fields(A,Json);
 auto MainRow=LightInventoryFind(Json,TEXT("scene_lights"),Main),FillRow=LightInventoryFind(Json,TEXT("scene_lights"),Fill),UnregisteredRow=LightInventoryFind(Json,TEXT("scene_lights"),Unregistered),ForeignRow=LightInventoryFind(Json,TEXT("other_world_lights"),Point);
 if(!TestTrue(TEXT("component iterator includes same-actor sun fill unregistered and other-world lights"),MainRow&&FillRow&&UnregisteredRow&&ForeignRow))return false;
 TestEqual(TEXT("actual main intensity"),MainRow->GetNumberField(TEXT("intensity")),1234.0);TestTrue(TEXT("actual main shadows"),MainRow->GetBoolField(TEXT("cast_shadows")));TestFalse(TEXT("fill preserves unshadowed flag"),FillRow->GetBoolField(TEXT("cast_shadows")));
 TestEqual(TEXT("sun fill shares exact actor owner"),MainRow->GetNumberField(TEXT("owner_object_id")),FillRow->GetNumberField(TEXT("owner_object_id")));TestTrue(TEXT("sun fill is a separate component"),MainRow->GetNumberField(TEXT("component_object_id"))!=FillRow->GetNumberField(TEXT("component_object_id")));
 TestFalse(TEXT("unregistered component stays visibly unregistered"),UnregisteredRow->GetBoolField(TEXT("registered")));TestFalse(TEXT("foreign world is not current view"),ForeignRow->GetBoolField(TEXT("requested_world")));TestFalse(TEXT("explicit RT flag does not fake selector table membership"),ForeignRow->GetBoolField(TEXT("ray_shadow_selected")));TestEqual(TEXT("explicit RT flag is still reported"),ForeignRow->GetNumberField(TEXT("cast_raytraced_shadow")),double(ECastRayTracedShadow::Enabled));TestFalse(TEXT("actual inverse-square flag retained"),ForeignRow->GetBoolField(TEXT("inverse_squared_falloff")));
 const auto& Direction=MainRow->GetArrayField(TEXT("light_direction_ue"));TestTrue(TEXT("exact native directional vector"),FVector(Direction[0]->AsNumber(),Direction[1]->AsNumber(),Direction[2]->AsNumber()).Equals(Main->GetDirection(),.000001));
 for(const auto& Value:Json.GetArrayField(TEXT("scene_lights")))TestEqual(TEXT("every primary row belongs to requested world"),Value->AsObject()->GetNumberField(TEXT("world_object_id")),double(A->GetUniqueID()));
 TestTrue(TEXT("snapshot did not register dormant light"),!Unregistered->IsRegistered());TestEqual(TEXT("snapshot did not change intensity"),Point->Intensity,11.f);TestFalse(TEXT("snapshot did not change shadows"),Point->CastShadows!=0);TestEqual(TEXT("snapshot did not choose a ray light"),Selector->Traced(),0);
 return true;
}
#endif
