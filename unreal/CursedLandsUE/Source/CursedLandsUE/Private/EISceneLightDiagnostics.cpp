#include "EISceneLightDiagnostics.h"
#include "EIRayShadows.h"
#include "EIDaylightSubsystem.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/LightComponentBase.h"
#include "Components/LocalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Level.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectIterator.h"

namespace EISceneLightDiagnostics {
namespace {
TArray<TSharedPtr<FJsonValue>> LightSnapshotVector(const FVector& P)
{return {MakeShared<FJsonValueNumber>(P.X),MakeShared<FJsonValueNumber>(P.Y),MakeShared<FJsonValueNumber>(P.Z)};}
TArray<TSharedPtr<FJsonValue>> LightSnapshotColor(const FLinearColor& C)
{return {MakeShared<FJsonValueNumber>(C.R),MakeShared<FJsonValueNumber>(C.G),MakeShared<FJsonValueNumber>(C.B)};}
void LightSnapshotIdentity(FJsonObject& J,const TCHAR* Prefix,const UObject* Object)
{
 J.SetStringField(FString(Prefix)+TEXT("_path"),GetPathNameSafe(Object));
 J.SetStringField(FString(Prefix)+TEXT("_class"),Object?Object->GetClass()->GetPathName():FString());
 J.SetNumberField(FString(Prefix)+TEXT("_object_id"),Object?double(Object->GetUniqueID()):0);
 // A process-local weak-object-key hash distinguishes reused object indices.
 // It is diagnostic metadata, not a globally unique persistent save identity.
 J.SetNumberField(FString(Prefix)+TEXT("_object_key_hash"),Object?double(GetTypeHash(FObjectKey(Object))):0);
}
TSharedPtr<FJsonObject> LightSnapshotWorld(UWorld* World)
{
 auto J=MakeShared<FJsonObject>();LightSnapshotIdentity(*J,TEXT("world"),World);
 J->SetNumberField(TEXT("world_type"),World?int32(World->WorldType):-1);J->SetBoolField(TEXT("is_game_world"),World&&World->IsGameWorld());J->SetBoolField(TEXT("has_begun_play"),World&&World->HasBegunPlay());J->SetBoolField(TEXT("tearing_down"),World&&World->bIsTearingDown);J->SetNumberField(TEXT("world_time_seconds"),World?World->GetTimeSeconds():0);return J;
}
}
void Fields(UWorld* World,FJsonObject& Out)
{
 check(IsInGameThread());
 auto Snapshot=LightSnapshotWorld(World);Snapshot->SetStringField(TEXT("scope"),TEXT("game-thread component state; no GPU radiance or sky capture completion observation"));
 if(auto Day=UEIDaylightSubsystem::Get(World)){auto D=MakeShared<FJsonObject>();D->SetBoolField(TEXT("running"),Day->IsRunning());D->SetBoolField(TEXT("cave"),Day->bCave);D->SetNumberField(TEXT("shown_hour"),Day->ShownHour);D->SetNumberField(TEXT("applies"),Day->Applies);D->SetNumberField(TEXT("sun_intensity"),Day->SunIntensity);D->SetNumberField(TEXT("sky_captures_requested"),Day->SkyCaptures);D->SetStringField(TEXT("sky_mode"),Day->SkyMode);D->SetStringField(TEXT("lights_path"),Day->LightsPath);D->SetArrayField(TEXT("selected_sun_rotation_pyr"),LightSnapshotVector(FVector(Day->SunRotation.Pitch,Day->SunRotation.Yaw,Day->SunRotation.Roll)));Snapshot->SetObjectField(TEXT("daylight"),D);}
 Out.SetObjectField(TEXT("scene_light_snapshot"),Snapshot);
 TArray<AEIRayShadows*> Selectors;
 TArray<TSharedPtr<FJsonValue>> SelectorRows;
 for(TObjectIterator<AEIRayShadows> It;It;++It)
 {
  auto Selector=*It;if(!IsValid(Selector)||Selector->IsTemplate()||!Selector->GetWorld())continue;
  Selectors.Add(Selector);auto J=MakeShared<FJsonObject>();LightSnapshotIdentity(*J,TEXT("selector"),Selector);LightSnapshotIdentity(*J,TEXT("world"),Selector->GetWorld());J->SetBoolField(TEXT("requested_world"),Selector->GetWorld()==World);J->SetNumberField(TEXT("traced"),Selector->Traced());J->SetNumberField(TEXT("candidates"),Selector->Candidates);J->SetNumberField(TEXT("selections"),Selector->Selections);J->SetNumberField(TEXT("changes"),Selector->Changes);SelectorRows.Add(MakeShared<FJsonValueObject>(J));
 }
 TArray<ULightComponentBase*> Components;
 for(TObjectIterator<ULightComponentBase> It;It;++It)
 {auto L=*It;if(IsValid(L)&&!L->IsTemplate()&&L->GetWorld())Components.Add(L);}
 Components.Sort([](const ULightComponentBase& A,const ULightComponentBase& B){return A.GetPathName()<B.GetPathName();});
 TArray<TSharedPtr<FJsonValue>> Here,Other;
 for(auto L:Components)
 {
  UWorld* LightWorld=L->GetWorld();AActor* Owner=L->GetOwner();auto J=MakeShared<FJsonObject>();LightSnapshotIdentity(*J,TEXT("component"),L);LightSnapshotIdentity(*J,TEXT("owner"),Owner);LightSnapshotIdentity(*J,TEXT("world"),LightWorld);J->SetStringField(TEXT("level_path"),Owner?GetPathNameSafe(Owner->GetLevel()):FString());
  J->SetBoolField(TEXT("requested_world"),LightWorld==World);J->SetNumberField(TEXT("world_type"),int32(LightWorld->WorldType));J->SetBoolField(TEXT("world_tearing_down"),LightWorld->bIsTearingDown);J->SetBoolField(TEXT("registered"),L->IsRegistered());J->SetBoolField(TEXT("render_state_created"),L->IsRenderStateCreated());J->SetBoolField(TEXT("visible"),L->IsVisible());J->SetBoolField(TEXT("owner_hidden"),Owner&&Owner->IsHidden());J->SetBoolField(TEXT("owner_destroying"),Owner&&Owner->IsActorBeingDestroyed());J->SetBoolField(TEXT("destroy_flags"),L->HasAnyFlags(RF_BeginDestroyed|RF_FinishDestroyed));J->SetNumberField(TEXT("mobility"),int32(L->Mobility));J->SetBoolField(TEXT("affects_world"),L->bAffectsWorld!=0);
  J->SetArrayField(TEXT("position_ue"),LightSnapshotVector(L->GetComponentLocation()));J->SetArrayField(TEXT("forward_ue"),LightSnapshotVector(L->GetForwardVector()));J->SetNumberField(TEXT("intensity"),L->Intensity);J->SetArrayField(TEXT("color_linear"),LightSnapshotColor(L->GetLightColor()));J->SetStringField(TEXT("light_guid"),L->LightGuid.ToString());
  J->SetBoolField(TEXT("cast_shadows"),L->CastShadows!=0);J->SetBoolField(TEXT("cast_static_shadows"),L->CastStaticShadows!=0);J->SetBoolField(TEXT("cast_dynamic_shadows"),L->CastDynamicShadows!=0);J->SetNumberField(TEXT("cast_raytraced_shadow"),int32(L->CastRaytracedShadow));J->SetStringField(TEXT("cast_raytraced_shadow_name"),L->CastRaytracedShadow==ECastRayTracedShadow::Enabled?TEXT("Enabled"):L->CastRaytracedShadow==ECastRayTracedShadow::Disabled?TEXT("Disabled"):L->CastRaytracedShadow==ECastRayTracedShadow::UseProjectSetting?TEXT("UseProjectSetting"):TEXT("Unknown"));J->SetBoolField(TEXT("affect_rt_reflection"),L->bAffectReflection!=0);J->SetBoolField(TEXT("affect_rt_gi"),L->bAffectGlobalIllumination!=0);J->SetBoolField(TEXT("affect_translucency"),L->bAffectTranslucentLighting!=0);J->SetNumberField(TEXT("indirect_lighting_intensity"),L->IndirectLightingIntensity);J->SetNumberField(TEXT("volumetric_scattering_intensity"),L->VolumetricScatteringIntensity);J->SetBoolField(TEXT("cast_volumetric_shadow"),L->bCastVolumetricShadow!=0);
  FString Kind=TEXT("other");
  if(auto Light=Cast<ULightComponent>(L)){J->SetArrayField(TEXT("light_direction_ue"),LightSnapshotVector(Light->GetDirection()));J->SetBoolField(TEXT("light_scene_proxy_present"),Light->SceneProxy!=nullptr);J->SetNumberField(TEXT("specular_scale"),Light->SpecularScale);J->SetBoolField(TEXT("use_temperature"),Light->bUseTemperature!=0);J->SetNumberField(TEXT("temperature_kelvin"),Light->Temperature);J->SetArrayField(TEXT("component_colored_brightness_linear"),LightSnapshotColor(Light->GetColoredLightBrightness()));J->SetNumberField(TEXT("max_draw_distance_cm"),Light->MaxDrawDistance);J->SetNumberField(TEXT("max_distance_fade_range_cm"),Light->MaxDistanceFadeRange);J->SetNumberField(TEXT("shadow_bias"),Light->ShadowBias);J->SetNumberField(TEXT("shadow_slope_bias"),Light->ShadowSlopeBias);J->SetNumberField(TEXT("contact_shadow_length"),Light->ContactShadowLength);J->SetBoolField(TEXT("lighting_channel0"),Light->LightingChannels.bChannel0);J->SetBoolField(TEXT("lighting_channel1"),Light->LightingChannels.bChannel1);J->SetBoolField(TEXT("lighting_channel2"),Light->LightingChannels.bChannel2);}
  if(auto Local=Cast<ULocalLightComponent>(L)){Kind=TEXT("local");J->SetNumberField(TEXT("intensity_units"),int32(Local->IntensityUnits));J->SetNumberField(TEXT("attenuation_radius_cm"),Local->AttenuationRadius);}
  if(auto Point=Cast<UPointLightComponent>(L))
  {
   Kind=TEXT("point");J->SetBoolField(TEXT("inverse_squared_falloff"),Point->bUseInverseSquaredFalloff!=0);J->SetNumberField(TEXT("falloff_exponent"),Point->LightFalloffExponent);J->SetNumberField(TEXT("source_radius_cm"),Point->SourceRadius);J->SetNumberField(TEXT("soft_source_radius_cm"),Point->SoftSourceRadius);TArray<TSharedPtr<FJsonValue>> Choices;
   for(auto Selector:Selectors)if(Selector->GetWorld()==LightWorld){bool PreviousShadows=false;float PreviousRadius=0;if(Selector->SelectionForDiagnostics(Point,PreviousShadows,PreviousRadius)){auto C=MakeShared<FJsonObject>();LightSnapshotIdentity(*C,TEXT("selector"),Selector);C->SetBoolField(TEXT("previous_cast_shadows"),PreviousShadows);C->SetNumberField(TEXT("previous_source_radius_cm"),PreviousRadius);Choices.Add(MakeShared<FJsonValueObject>(C));}}
   J->SetBoolField(TEXT("ray_shadow_selected"),!Choices.IsEmpty());J->SetArrayField(TEXT("ray_shadow_selected_by"),Choices);
  }
  if(auto Spot=Cast<USpotLightComponent>(L)){Kind=TEXT("spot");J->SetNumberField(TEXT("inner_cone_angle_deg"),Spot->InnerConeAngle);J->SetNumberField(TEXT("outer_cone_angle_deg"),Spot->OuterConeAngle);}
  if(auto Directional=Cast<UDirectionalLightComponent>(L)){Kind=TEXT("directional");J->SetNumberField(TEXT("source_angle_deg"),Directional->LightSourceAngle);J->SetNumberField(TEXT("source_soft_angle_deg"),Directional->LightSourceSoftAngle);J->SetNumberField(TEXT("forward_shading_priority"),Directional->ForwardShadingPriority);J->SetBoolField(TEXT("atmosphere_sun_light"),Directional->bAtmosphereSunLight!=0);J->SetNumberField(TEXT("atmosphere_sun_index"),Directional->AtmosphereSunLightIndex);}
  if(auto Sky=Cast<USkyLightComponent>(L)){Kind=TEXT("sky");J->SetNumberField(TEXT("sky_source_type"),int32(Sky->SourceType));J->SetBoolField(TEXT("real_time_capture"),Sky->bRealTimeCapture);J->SetNumberField(TEXT("sky_distance_threshold_cm"),Sky->SkyDistanceThreshold);J->SetBoolField(TEXT("lower_hemisphere_black"),Sky->bLowerHemisphereIsBlack);J->SetArrayField(TEXT("lower_hemisphere_color"),LightSnapshotColor(Sky->LowerHemisphereColor));J->SetStringField(TEXT("cubemap_path"),GetPathNameSafe(Sky->Cubemap.Get()));J->SetBoolField(TEXT("processed_sky_texture_present"),Sky->GetProcessedSkyTexture()!=nullptr);J->SetBoolField(TEXT("sky_capture_completion_observed"),false);}
  J->SetStringField(TEXT("kind"),Kind);(LightWorld==World?Here:Other).Add(MakeShared<FJsonValueObject>(J));
 }
 Out.SetArrayField(TEXT("scene_lights"),Here);Out.SetArrayField(TEXT("other_world_lights"),Other);Out.SetArrayField(TEXT("ray_shadow_selectors"),SelectorRows);
 auto Controls=MakeShared<FJsonObject>();for(const TCHAR* Name:{TEXT("r.Shadow.Virtual.Enable"),TEXT("r.RayTracing.Shadows"),TEXT("r.SampledLighting.Direct"),TEXT("r.SampledLighting.Indirect"),TEXT("r.SampledLighting.Indirect.Mode"),TEXT("r.PathTracing")}){auto J=MakeShared<FJsonObject>();auto V=IConsoleManager::Get().FindConsoleVariable(Name);const bool Registered=V&&!V->TestFlags(ECVF_Unregistered)&&!V->TestFlags(ECVF_CreatedFromIni);J->SetBoolField(TEXT("registered"),Registered);if(Registered){J->SetStringField(TEXT("value"),V->GetString());J->SetNumberField(TEXT("flags"),V->GetFlags());}Controls->SetObjectField(Name,J);}Out.SetObjectField(TEXT("render_shadow_controls"),Controls);
}
}
