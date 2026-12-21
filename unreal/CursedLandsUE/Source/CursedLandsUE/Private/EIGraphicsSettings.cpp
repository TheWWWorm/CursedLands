#include "EIGraphicsSettings.h"
#include "EIVideoMemory.h"
#include "EILocalPlayer.h"
#include "EIWaterMirror.h"
#include "EIGraphicsHotCVars.h"
#include "EIDisplayTransform.h"
#include "EIGrass.h"
#include "EIAmbientLife.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIFormats_gfx.h"
#include "EIFormats_graphics_options.h"
#include "EIFormats_options.h"
#include "EIMapActor.h"
#include "EIGameMode.h"
#include "EIParticles.h"
#include "EISkyDome.h"
#include "EngineUtils.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/MeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "EIDlss.h"
#include "EIFsr.h"
#include "EIGfxDetect.h"
#include "EIShaderWarmup.h"
#include "Scalability.h"
#include "EIDaylightSubsystem.h"
#include "EIGroundMarks.h"
#include "EIOptions.h"
#include "EIRenderLighting.h"
#include "EIText.h"
#include "Components/VolumetricCloudComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "RHI.h"
#include "RenderUtils.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "SceneView.h"

namespace EIGraphicsSettings {
namespace detail {
FValues EIQualityValues;
bool EIQualityLoaded=false;
IConsoleVariable* QualityCVar(const TCHAR* Name) {
 const int32 HotIndex=FCString::Stricmp(Name,TEXT("r.PathTracing"))==0?0:FCString::Stricmp(Name,TEXT("ShowFlag.Decals"))==0?1:INDEX_NONE;
 if(HotIndex!=INDEX_NONE && IsInGameThread()){static FHotCVars Hot;return Hot.Get(HotIndex);}
 auto* V=IConsoleManager::Get().FindConsoleVariable(Name);
 return V && !V->TestFlags(ECVF_Unregistered) && !V->TestFlags(ECVF_CreatedFromIni)?V:nullptr;
}
bool ForcedFlagOff(const TCHAR* Name) {const auto* V=QualityCVar(Name);return V && V->GetInt()==0;}
bool PathView(UWorld* World) {
 const auto* Path=QualityCVar(TEXT("r.PathTracing"));
 return !GUsingNullRHI && GRHIGlobals.RayTracing.SupportsShaders && IsRayTracingEnabled(GMaxRHIShaderPlatform)
  && FDataDrivenShaderPlatformInfo::GetSupportsPathTracing(GMaxRHIShaderPlatform) && Path && Path->GetInt()!=0
  && World && World->GetGameViewport() && World->GetGameViewport()->EngineShowFlags.PathTracing;
}
bool CloudRenderer(UWorld* World) {
 const auto* V=QualityCVar(TEXT("r.VolumetricCloud"));
 if(GUsingNullRHI || !V || V->GetInt()==0 || PathView(World) || ForcedFlagOff(TEXT("ShowFlag.Cloud")))return false;
 if(World && World->GetGameViewport() && !World->GetGameViewport()->EngineShowFlags.Cloud)return false;
 return LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/EI/MI_EICloud.MI_EICloud"),nullptr,LOAD_NoWarn)
  || LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst"),nullptr,LOAD_NoWarn);
}
bool AORenderer(UWorld* World) {
 if(GUsingNullRHI || ForcedFlagOff(TEXT("r.DefaultFeature.AmbientOcclusion")) || ForcedFlagOff(TEXT("ShowFlag.AmbientOcclusion")))return false;
 if(World && World->GetGameViewport() && !World->GetGameViewport()->EngineShowFlags.AmbientOcclusion)return false;
 const auto* GI=QualityCVar(TEXT("r.DynamicGlobalIlluminationMethod"));
 const auto* Short=QualityCVar(TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO"));
 const auto* Legacy=QualityCVar(TEXT("r.AmbientOcclusionLevels"));
 if(!Legacy)return false;
 if(GI && GI->GetInt()==1) {
  if(Short && Short->GetInt()!=0 && !ForcedFlagOff(TEXT("ShowFlag.LumenShortRangeAmbientOcclusion")))return true;
  const auto* LegacyLumen=QualityCVar(TEXT("r.Lumen.DiffuseIndirect.SSAO"));
  return Short && Short->GetInt()==0 && LegacyLumen && LegacyLumen->GetInt()!=0 && Legacy->GetInt()!=0;
 }
 return Legacy->GetInt()!=0 && !ForcedFlagOff(TEXT("ShowFlag.ScreenSpaceAO"));
}
FValues ReadValues() {return {EIOptions::Get("gfx_clouds"),EIOptions::Get("gfx_ssao")!=0,EIOptions::Get("gfx_contact_shadows")!=0};}
}
const FValues& Current() {if(!detail::EIQualityLoaded){detail::EIQualityValues=detail::ReadValues();detail::EIQualityLoaded=true;}return detail::EIQualityValues;}
namespace detail {
struct FRowText {const char* Name;const TCHAR* Label;const TCHAR* Help;};
const FRowText RowTexts[]={
#include "EIGraphicsRowTexts.inl"
};
const FRowText* FindRow(const FString& Name) {for(const FRowText& R:RowTexts)if(Name==UTF8_TO_TCHAR(R.Name))return &R;return nullptr;}
// Set at the priority the variable already holds, up to and including the launch's: the
// ini's project settings outrank a game setting, EIGameMode writes at command-line priority.
void SetOwned(const TCHAR* Name,int32 Wanted) {
 auto* V=IConsoleManager::Get().FindConsoleVariable(Name);
 if(!V || V->TestFlags(ECVF_Unregistered) || V->TestFlags(ECVF_ReadOnly) || V->GetInt()==Wanted)return;
 V->Set(Wanted,EConsoleVariableFlags(FMath::Max(uint32(ECVF_SetByGameSetting),uint32(V->GetFlags()&ECVF_SetByMask))));
}
void SetOwned(const TCHAR* Name,float Wanted) {
 auto* V=IConsoleManager::Get().FindConsoleVariable(Name);
 if(!V || V->TestFlags(ECVF_Unregistered) || V->TestFlags(ECVF_ReadOnly) || V->GetFloat()==Wanted)return;
 V->Set(Wanted,EConsoleVariableFlags(FMath::Max(uint32(ECVF_SetByGameSetting),uint32(V->GetFlags()&ECVF_SetByMask))));
}
}
bool IsOption(const FString& Name) {return Name==TEXT("gfx_grass") || Name==TEXT("gfx_vegetation_interaction") || Name==TEXT("gfx_clouds") || Name==TEXT("gfx_ssao") || Name==TEXT("gfx_contact_shadows") || Name==TEXT("graphics_preset") || Name==TEXT("auto_vram") || detail::FindRow(Name)!=nullptr;}
// CL-545: a nearly full video memory turns the HD textures off for the session (EIVideoMemory::Check).
bool On(const char* Name) {return ei::graphics_options::effectiveOn(EIOptions::Values(),Name) && (std::strcmp(Name,"gfx_hd_textures")!=0 || EIVideoMemory::HdTexturesAllowed());}
int32 Value(const char* Name) {return EIOptions::Get(Name);}
bool AppliesNextZone(const FString& Name) {
 static const TCHAR* const Rows[]={TEXT("gfx_hd_textures"),TEXT("gfx_materials"),TEXT("gfx_sharp_units"),TEXT("gfx_detailed_heads"),TEXT("q_aniso"),
  TEXT("gfx_terrain"),TEXT("gfx_wind"),TEXT("gfx_soft_ground"),TEXT("gfx_ground_contact"),TEXT("gfx_terrain_cliffs"),TEXT("gfx_terrain_surface"),TEXT("gfx_firelight"),TEXT("gfx_torch_glow"),TEXT("gfx_foliage_light"),
  TEXT("gfx_water"),TEXT("gfx_water_interaction"),TEXT("gfx_water_caustics"),TEXT("gfx_water_current"),TEXT("gfx_water_waves"),TEXT("gfx_waterfalls"),TEXT("gfx_heat_haze"),TEXT("gfx_weather_mist"),TEXT("gfx_rain_puddles"),TEXT("gfx_fire_burns")};
 for(const TCHAR* R:Rows)if(Name==R)return true;
 return false;
}
std::map<std::string,int> PresetValues(int32 Preset) {
 return ei::gfx_presets::presetValues(Preset,ei::gfx_presets::subset(EIOptions::Defaults()),ei::options::gfxMaximum());
}
void ApplyRenderer(UWorld* World) {
 if(GUsingNullRHI || !IConsoleManager::Get().FindConsoleVariable(TEXT("r.BloomQuality")))return;
 using namespace ei::graphics_options;
 detail::SetOwned(TEXT("r.MaxAnisotropy"),anisotropy(Value("q_aniso")));
 constexpr bool Phone=PLATFORM_ANDROID || PLATFORM_IOS;  // the mobile renderer's own levels (ei::graphics_options)
 detail::SetOwned(TEXT("r.BloomQuality"),bloomQuality(On("gfx_bloom"),Phone));
 Scalability::FQualityLevels Levels=Scalability::GetQualityLevels();
 const UEIDaylightSubsystem* Day=UEIDaylightSubsystem::Get(World);
 const bool LumenCave=Day && Day->IsRunning() && Day->bCave && EIRenderLighting::EffectiveMode()==0;
 // CL-545: at most the level a nearly full video memory left (EIVideoMemory::Check).
 const int32 Shadow=FMath::Min(shadowQuality(Value("q_shadows"),Phone),EIVideoMemory::ShadowCap()),GI=LumenCave?caveGlobalIlluminationQuality(Value("q_rt_lighting")):globalIlluminationQuality(Value("q_rt_lighting"));
 if(Levels.ShadowQuality!=Shadow || Levels.GlobalIlluminationQuality!=GI || Levels.ReflectionQuality!=GI){
  Levels.ShadowQuality=Shadow;Levels.GlobalIlluminationQuality=GI;Levels.ReflectionQuality=GI;Scalability::SetQualityLevels(Levels);
 }
 // A launch's -EIRender / -EINoRT / -EISampledLighting keeps the whole lighting setup. The
 // sampled path-tracing modes need Lumen's method left alone: Off restores exactly what GI had.
 if(!EIRenderLighting::CommandLineOwnsMode()){
  const bool Lumen=EIRenderLighting::EffectiveMode()>0 || detail::PathView(World) || On("rt_gi");
  detail::SetOwned(TEXT("r.DynamicGlobalIlluminationMethod"),Lumen?1:0);
  detail::SetOwned(TEXT("r.ReflectionMethod"),Lumen?1:2);
  if(GRHIGlobals.RayTracing.SupportsShaders){
   // The sampled modes own this variable (ApplyTracedSun above).
   if(EIRenderLighting::EffectiveMode()==0)detail::SetOwned(TEXT("r.RayTracing.Shadows"),On("rt_shadows")?1:0);
   // Ray traced only; Natural and Mirror are the water's own (AEIWaterMirror).
   detail::SetOwned(TEXT("r.Lumen.TranslucencyReflections.FrontLayer.Enable"),On("gfx_water_reflections") && Value("gfx_water_reflections")==3 && Lumen?1:0);
  }
 }
 FString Dlss;
 // An active vendor upscaler needs TSR (UPS-8c444f1); otherwise q_aa's filter. A launch option keeps its own.
 if(!FParse::Value(FCommandLine::Get(),TEXT("EIDLSS="),Dlss) && !FParse::Value(FCommandLine::Get(),TEXT("EIRender="),Dlss))
  detail::SetOwned(TEXT("r.AntiAliasingMethod"),effectiveAaMethod(Value("q_aa"),EIDlss::Enabled() || EIFsr::UpscalingActive()));
 detail::SetOwned(TEXT("r.TSR.History.ScreenPercentage"),TsrHistoryPercent);
#if PLATFORM_ANDROID
 detail::SetOwned(TEXT("r.Mobile.AntiAliasing"),mobileAaMethod(Value("q_aa")));
#endif
 EIOptions::ApplyRenderScale();  // q_aa's TSR slot draws at 67 %
}
bool Texts(const FString& Name,FString& Label,FString& Help) {
 const TCHAR* L=nullptr;const TCHAR* H=nullptr;
 if(Name==TEXT("gfx_clouds")) {L=TEXT("Sky clouds");H=TEXT("Wind-driven clouds follow game time and weather. Moving layer is lighter; Volume builds sunlit cloud banks, and High is sharper and costs more GPU time. Clouds appear outdoors. Cloud shadows are a separate option. Changes apply with the check mark.");}
 else if(Name==TEXT("gfx_ssao")) {L=TEXT("Ambient occlusion");H=TEXT("Allow the current renderer's ambient occlusion near surfaces. Ray-traced indirect lighting supplies its own occlusion. Off removes the additional occlusion; On restores the scene's settings. Changes apply with the check mark.");}
 else if(Name==TEXT("gfx_contact_shadows")) {L=TEXT("Contact shadows");H=TEXT("Soft ground shadows under creatures. Ray-traced indirect lighting supplies its own shadows. This controls the ground shadows without changing blood, footprints or scorch marks. Changes apply with the check mark.");}
 else if(Name==TEXT("gfx_grass")){L=TEXT("Grass blades");H=TEXT("Adds grass blades on green ground, with wind and shadows. Off also removes distant grass. Changes apply with the check mark.");}
 else if(Name==TEXT("gfx_vegetation_interaction")){L=TEXT("Grass interaction");H=TEXT("Visible creatures part the grass, which gradually springs back. Requires Grass blades. Off by default. Changes apply with the check mark.");}
 else if(Name==TEXT("graphics_preset")){L=TEXT("Graphics preset");H=TEXT("Choosing a preset sets the graphics rows at once; Custom and Detected show that the rows were set by hand or by the test.");}
 else if(Name==TEXT("auto_vram")){L=TEXT("Auto VRAM limits");H=TEXT("When video memory runs low, reduce shadows for this session, then turn off HD textures from the next area. Your saved choices stay the same. Turn this off to remove the limits and warnings.");}
 else if(const auto* Row=detail::FindRow(Name)){L=Row->Label;H=Row->Help;}
 else return false;
 Label=EIText::T(L);Help=EIText::T(H);return true;
}
bool LaunchOwns(const FString& Name) {
 const TCHAR* Cmd=FCommandLine::Get();
 return (Name==TEXT("gfx_clouds") && FParse::Param(Cmd,TEXT("EINoClouds")))
  || (Name==TEXT("gfx_ssao") && FParse::Param(Cmd,TEXT("EINoAO")))
  || (Name==TEXT("gfx_contact_shadows") && FParse::Param(Cmd,TEXT("EINoContactShadows")))
  || ((Name==TEXT("gfx_grass") || Name==TEXT("gfx_vegetation_interaction")) && FParse::Param(Cmd,TEXT("EINoGrass")))
  || (Name==TEXT("gfx_vegetation_interaction") && FParse::Param(Cmd,TEXT("EINoGrassInteraction")))
  || [&]{
   static const struct {const TCHAR* Row;const TCHAR* Switch;} Gates[]={{TEXT("gfx_hd_textures"),TEXT("EINoHDTextures")},{TEXT("gfx_sharp_units"),TEXT("EINoSharpUnits")},{TEXT("gfx_materials"),TEXT("EINoUnitSurfaces")},
    {TEXT("gfx_detailed_heads"),TEXT("EINoDetailedHeads")},{TEXT("gfx_ambient_wildlife"),TEXT("EINoAmbientWildlife")},{TEXT("gfx_ambient_particles"),TEXT("EINoAmbientParticles")},{TEXT("gfx_wind"),TEXT("EINoWind")},
    {TEXT("gfx_soft_ground"),TEXT("EINoSoftGround")},{TEXT("gfx_ground_contact"),TEXT("EINoGroundContact")},{TEXT("gfx_terrain_cliffs"),TEXT("EINoCliffs")},{TEXT("gfx_terrain_surface"),TEXT("EINoTerrainSurface")},
    {TEXT("gfx_torch_glow"),TEXT("EINoTorchGlow")},{TEXT("gfx_firelight"),TEXT("EINoSpellLights")},{TEXT("gfx_water_waves"),TEXT("EINoWaterWaves")},{TEXT("gfx_waterfalls"),TEXT("EINoWaterfalls")},{TEXT("gfx_weather_mist"),TEXT("EINoWaterMist")},
    {TEXT("gfx_cloud_shadows"),TEXT("EINoCloudShadows")},{TEXT("gfx_soft_particles"),TEXT("EINoSoftParticles")}};
   for(const auto& G:Gates)if(Name==G.Row && FParse::Param(Cmd,G.Switch))return true;
   if((Name==TEXT("rt_gi") || Name==TEXT("rt_shadows") || Name==TEXT("q_rt_lighting") || Name==TEXT("gfx_water_reflections")) && EIRenderLighting::CommandLineOwnsMode())return true;
   FString Value;
   return Name==TEXT("q_aa") && (FParse::Value(Cmd,TEXT("EIDLSS="),Value) || FParse::Value(Cmd,TEXT("EIRender="),Value));
  }();
}
const TCHAR* SelectionBlock(const FString& Name,UWorld* World,bool DraftFilter) {
 if(!IsOption(Name))return nullptr;
 if(LaunchOwns(Name))return TEXT("A launch option controls this setting for this session.");
 if(GUsingNullRHI)return TEXT("This setting requires an active GPU renderer.");
 if(Name==TEXT("gfx_grass") && !UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIGrass.M_EIGrass")))return TEXT("The vegetation material is unavailable in this build.");
 // gfx_clouds stays selectable without cloud volumes: Moving layer and Off need none, and the volume choices draw the
 // moving layer there (CloudMode, clouds.gd mode; AUD-9e21752).
 if(Name==TEXT("gfx_ssao") && !RayTracedOcclusion(World) && !detail::AORenderer(World))return TEXT("Ambient occlusion is unavailable or disabled in the current renderer.");
 if(!DraftFilter && Name==TEXT("q_aa") && EIDlss::Enabled())return TEXT("NVIDIA DLSS controls anti-aliasing while it is active.");
 if(!DraftFilter && Name==TEXT("q_aa") && EIFsr::UpscalingActive())return TEXT("AMD FSR controls anti-aliasing while it is active.");
 if((Name==TEXT("rt_gi") || Name==TEXT("q_rt_lighting") || Name==TEXT("rt_shadows")) && RayTracedOcclusion(World))return TEXT("Path-tracing modes keep their own lighting.");
 // Water reflections stay: Natural and Mirror need no ray tracing, and Ray traced draws Mirror without it.
 if(Name==TEXT("rt_shadows") && !GRHIGlobals.RayTracing.SupportsShaders)return TEXT("Additional lighting modes require hardware ray tracing.");
 if(Name==TEXT("gfx_contact_shadows") && (detail::ForcedFlagOff(TEXT("ShowFlag.Decals")) || (World && World->GetGameViewport() && !World->GetGameViewport()->EngineShowFlags.Decals)))return TEXT("Ground shadows are disabled in the current renderer.");
 return nullptr;
}
int32 CloudMode(UWorld* World,bool Outdoors) {
 const int32 Requested=Current().Clouds;
 if(Requested<=0 || !Outdoors || LaunchOwns(TEXT("gfx_clouds")))return 0;
 return ei::graphics_options::effectiveCloudMode(Requested,detail::CloudRenderer(World),Outdoors,false);
}
bool ProgressivePathTracingActive(UWorld* World) { return detail::PathView(World); }

bool RayTracedOcclusion(UWorld* World) {return EIRenderLighting::EffectiveMode()>0 || (!GUsingNullRHI && detail::PathView(World));}
bool AllowAmbientOcclusion(UWorld* World) {
 return !LaunchOwns(TEXT("gfx_ssao")) && ei::graphics_options::supplementalOcclusion(Current().AmbientOcclusion,RayTracedOcclusion(World));
}
bool AllowContactShadows(UWorld* World) {
 const bool Decals=!detail::ForcedFlagOff(TEXT("ShowFlag.Decals")) && (!World || !World->GetGameViewport() || World->GetGameViewport()->EngineShowFlags.Decals);
 return Decals && !LaunchOwns(TEXT("gfx_contact_shadows")) && ei::graphics_options::supplementalOcclusion(Current().ContactShadows,RayTracedOcclusion(World));
}
// The sampled lighting modes trace the sun: whole frames are 0.5 ms faster in zone19 and
// 3 ms in zone1 than with virtual shadow maps, at 1440p. Lumen takes Godot's cascaded sun
// (ei::gfx::SunShadowDistance): no virtual shadow maps in any mode.
void ApplyTracedSun(int32 Mode) {
 static const auto Remember=[](const TCHAR* Name){const auto* V=IConsoleManager::Get().FindConsoleVariable(Name);return V?V->GetInt():0;};
 static const int32 TracedDefault=Remember(TEXT("r.RayTracing.Shadows"));
 // A raster or Lumen launch from the command line keeps what it set. DefaultEngine.ini
 // outranks a plain game setting, so these go through SetOwned.
 if(Mode<=0 && EIRenderLighting::CommandLineOwnsMode())return;
 detail::SetOwned(TEXT("r.Shadow.Virtual.Enable"),0);
 detail::SetOwned(TEXT("r.RayTracing.Shadows"),Mode>0?1:TracedDefault);
 static const float NormalBiasDefault=[]{const auto* V=IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.NormalBias"));return V?V->GetFloat():0.1f;}();
 detail::SetOwned(TEXT("r.RayTracing.NormalBias"),Mode>0?ei::gfx::TracedSunNormalBias:NormalBiasDefault);
}
void RefreshWorld(UWorld* World) {
 if(!World || !World->IsGameWorld() || World->bIsTearingDown)return;
 ApplyTracedSun(EIRenderLighting::EffectiveMode());
 ApplyRenderer(World);
 EIDisplayTransform::Refresh(World);
 if(auto* Day=UEIDaylightSubsystem::Get(World);Day && Day->IsRunning())Day->RefreshGraphics();
 for(TActorIterator<AEIGroundMarks> It(World);It;++It)It->RefreshGraphics();
 for(TActorIterator<AEIGrass> It(World);It;++It)It->RefreshGraphics();
 // Wildlife and regional particles in the live zone (ambient_life.gd refresh; AUD-109d77f).
 for(TActorIterator<AEIAmbientLife> It(World);It;++It)It->RefreshGraphics();
 // Materials made for the lighting planned at the load: a mode chosen in play left flora black and figures matt.
 for(TActorIterator<AEIMapActor> It(World);It;++It)It->RefreshLighting();
 if(auto* UnitData=UEIGameDataSubsystem::Get(World))UnitData->RefreshLighting();
 const int32 FigureLightingMode=EIRenderLighting::EffectiveMode();
 const bool bPathTraced = FigureLightingMode >= 2 || EIPathTracingRequested();
 for(TActorIterator<AEIMapActor> It(World);It;++It)It->RefreshPathTracedFoliage(bPathTraced);
 EIUnitView::ForEachPresentation(*World,[FigureLightingMode](const EIUnitView::Presentation& View){
  if(View.Figure)View.Figure->RefreshLighting(FigureLightingMode);
 });
}
void ApplySaved(UWorld* World) {detail::EIQualityValues=detail::ReadValues();detail::EIQualityLoaded=true;RefreshWorld(World);}
void Fields(UWorld* World,FJsonObject& Out) {
 const auto& V=Current();const auto* Day=UEIDaylightSubsystem::Get(World);
 EIGfxDetect::Fields(Out);EIShaderWarmup::Fields(Out);
 // Every row's saved value and effective state, and what the renderer then runs with.
 {auto Rows=MakeShared<FJsonObject>();for(const std::string& K:ei::gfx_presets::keys())Rows->SetNumberField(UTF8_TO_TCHAR(K.c_str()),ei::graphics_options::effectiveOn(EIOptions::Values(),K)?EIOptions::Get(K.c_str()):0);Out.SetObjectField(TEXT("gfx_rows"),Rows);
  auto Vars=MakeShared<FJsonObject>();for(const TCHAR* Name:{TEXT("r.MaxAnisotropy"),TEXT("r.BloomQuality"),TEXT("r.DynamicGlobalIlluminationMethod"),TEXT("r.ReflectionMethod"),TEXT("r.RayTracing.Shadows"),TEXT("r.Lumen.TranslucencyReflections.FrontLayer.Enable"),TEXT("r.AntiAliasingMethod"),TEXT("sg.ShadowQuality"),TEXT("sg.GlobalIlluminationQuality"),TEXT("sg.ReflectionQuality"),TEXT("r.ShadowQuality")})if(const auto* C=IConsoleManager::Get().FindConsoleVariable(Name))Vars->SetNumberField(Name,C->GetInt());Out.SetObjectField(TEXT("gfx_cvars"),Vars);
  Out.SetNumberField(TEXT("gfx_cloud_sheet_steps"),Day?Day->CloudSheetSteps:0);Out.SetBoolField(TEXT("gfx_cloud_sheet"),Day && Day->bCloudSheet);
  if(Day && Day->bCloudSheet){Out.SetNumberField(TEXT("gfx_cloud_phase_x"),Day->CloudSheet.phaseX);Out.SetNumberField(TEXT("gfx_cloud_threshold"),Day->CloudSheet.threshold);}
  if(Day)Out.SetNumberField(TEXT("gfx_fog_end_m"),Day->FogEndM);
  // What each material-parameter row left on the actual materials and lights.
  auto Fx=MakeShared<FJsonObject>();
  if(Day)if(const auto* Dome=Day->SkyDome.Get()){Fx->SetNumberField(TEXT("sky_fancy"),Dome->ShownFancy);Fx->SetNumberField(TEXT("sky_sheet"),Dome->ShownSheet);}
  if(Day)if(const auto* SunActor=Day->GetSun())if(const auto* Sun=Cast<UDirectionalLightComponent>(SunActor->GetLightComponent())){Fx->SetBoolField(TEXT("sun_light_function"),Sun->LightFunctionMaterial!=nullptr);Fx->SetBoolField(TEXT("sun_cloud_shadows"),Sun->bCastCloudShadows);}
  if(World)if(const auto* Collection=LoadObject<UMaterialParameterCollection>(nullptr,TEXT("/Game/EI/MPC_EIWeather.MPC_EIWeather"),nullptr,LOAD_NoWarn|LOAD_Quiet))Fx->SetNumberField(TEXT("mpc_wetness"),UKismetMaterialLibrary::GetScalarParameterValue(const_cast<UWorld*>(World),const_cast<UMaterialParameterCollection*>(Collection),TEXT("Wetness")));
  if(World)for(TActorIterator<AEIMapActor> It(World);It;++It){
   if(const auto* Land=It->GetTerrainMaterial()){float Value=0;for(const TCHAR* Name:{TEXT("PuddleOn"),TEXT("ReliefOn"),TEXT("CliffOn")})if(Land->GetScalarParameterValue(FName(Name),Value))Fx->SetNumberField(Name,Value);FLinearColor Size;if(Land->GetVectorParameterValue(FName(TEXT("TransitionSize")),Size))Fx->SetNumberField(TEXT("transition_bits"),Size.B);}
   Fx->SetBoolField(TEXT("water_ssr"),It->WaterScreenSpaceReflections());
   if(const auto* Mirror=It->WaterMirror.Get()){Fx->SetNumberField(TEXT("water_reflection_style"),Mirror->Style);Fx->SetBoolField(TEXT("water_mirror_shown"),Mirror->bMirrorShown);Fx->SetBoolField(TEXT("water_mirror_strength"),It->bWaterMirrorStrength);
    Fx->SetNumberField(TEXT("water_mirror_plane"),FMath::IsFinite(Mirror->Plane)?Mirror->Plane:-1000.0f);Fx->SetNumberField(TEXT("water_mirror_scans"),Mirror->Scans);}
   if(const auto* Water=It->GetWaterMaterial()){FLinearColor Size;if(Water->GetVectorParameterValue(FName(TEXT("FlowSize")),Size))Fx->SetNumberField(TEXT("water_flow_x"),Size.R);float Value=0;if(Water->GetScalarParameterValue(FName(TEXT("Waves")),Value))Fx->SetNumberField(TEXT("water_waves"),Value);FLinearColor MirrorSpecular;if(Water->GetVectorParameterValue(FName(TEXT("MirrorSpecular")),MirrorSpecular)){Fx->SetNumberField(TEXT("water_mirror_specular"),MirrorSpecular.R);Fx->SetNumberField(TEXT("water_mirror_specular_on"),MirrorSpecular.B);}UTexture* Contacts=nullptr;Fx->SetBoolField(TEXT("water_contacts"),Water->GetTextureParameterValue(FName(TEXT("Contacts")),Contacts) && Contacts && Contacts->GetOutermost()==GetTransientPackage());}
   float Specular=0;int32 Seen=0;TArray<UMeshComponent*> Meshes;It->GetComponents<UMeshComponent>(Meshes);for(const auto* Mesh:Meshes){if(Seen>=400)break;if(const auto* M=Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0))){float Value=0;if(M->GetScalarParameterValue(FName(TEXT("Metallic")),Value)){float S=0;M->GetScalarParameterValue(FName(TEXT("Specular")),S);Specular+=S+Value;++Seen;}}}
   Fx->SetNumberField(TEXT("object_surface_sum"),Specular);
   break;
  }
  if(World)for(TActorIterator<AEIParticles> It(World);It;++It){Fx->SetBoolField(TEXT("particles_soft"),It->bShownSoft);Fx->SetBoolField(TEXT("particles_lit"),It->bShownLit);break;}
  float Sharp=-1;if(World)for(TActorIterator<AEIUnit> It(World);It && Sharp<0;++It){TArray<UMeshComponent*> Meshes;It->GetComponents<UMeshComponent>(Meshes);for(const auto* Mesh:Meshes)if(const auto* M=Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)))if(M->GetScalarParameterValue(FName(TEXT("Sharp")),Sharp))break;}
  Fx->SetNumberField(TEXT("unit_sharp"),Sharp);
  Out.SetObjectField(TEXT("gfx_effects"),Fx);
 }
 Out.SetBoolField(TEXT("vegetation_grass_requested"),EIOptions::Get("gfx_grass")!=0);Out.SetBoolField(TEXT("vegetation_interaction_requested"),EIOptions::Get("gfx_vegetation_interaction")!=0);
 TArray<TSharedPtr<FJsonValue>> VegetationActors;if(World)for(TActorIterator<AEIGrass> It(World);It;++It){auto J=MakeShared<FJsonObject>();It->GraphicsFields(*J);VegetationActors.Add(MakeShared<FJsonValueObject>(J));}Out.SetArrayField(TEXT("vegetation_actors"),VegetationActors);

 Out.SetNumberField(TEXT("graphics_clouds_requested"),V.Clouds);Out.SetNumberField(TEXT("graphics_clouds_effective"),Day?Day->GraphicsCloudMode:0);
 Out.SetBoolField(TEXT("graphics_clouds_supported_mode"),ei::graphics_options::cloudModeSupported(V.Clouds));
 Out.SetNumberField(TEXT("graphics_cloud_actor_id"),0);Out.SetBoolField(TEXT("graphics_cloud_registered"),false);Out.SetBoolField(TEXT("graphics_cloud_render_state"),false);
 if(Day)if(const auto* CloudActor=Day->Clouds.Get())if(const auto* Component=CloudActor->FindComponentByClass<UVolumetricCloudComponent>()){
  Out.SetNumberField(TEXT("graphics_cloud_actor_id"),CloudActor->GetUniqueID());Out.SetBoolField(TEXT("graphics_cloud_registered"),Component->IsRegistered());Out.SetBoolField(TEXT("graphics_cloud_render_state"),Component->IsRenderStateCreated());
  Out.SetNumberField(TEXT("graphics_cloud_view_samples"),Component->ViewSampleCountScale);Out.SetNumberField(TEXT("graphics_cloud_reflection_samples"),Component->ReflectionViewSampleCountScaleValue);Out.SetNumberField(TEXT("graphics_cloud_shadow_samples"),Component->ShadowViewSampleCountScale);Out.SetNumberField(TEXT("graphics_cloud_shadow_reflection_samples"),Component->ShadowReflectionViewSampleCountScaleValue);
 }
 Out.SetBoolField(TEXT("graphics_ao_layer_enabled"),Day && Day->GraphicsAOVolume.IsValid() && Day->GraphicsAOVolume->bEnabled);

 Out.SetBoolField(TEXT("graphics_gpu_renderer"),!GUsingNullRHI);Out.SetBoolField(TEXT("graphics_ao_renderer_available"),detail::AORenderer(World));Out.SetBoolField(TEXT("graphics_cloud_renderer_available"),detail::CloudRenderer(World));
 Out.SetBoolField(TEXT("graphics_ray_occlusion"),RayTracedOcclusion(World));Out.SetBoolField(TEXT("graphics_ao_requested"),V.AmbientOcclusion);Out.SetBoolField(TEXT("graphics_contact_requested"),V.ContactShadows);
 Out.SetBoolField(TEXT("graphics_ao_allowed"),AllowAmbientOcclusion(World));Out.SetBoolField(TEXT("graphics_contact_allowed"),AllowContactShadows(World));
 int32 Total=0,Visible=0,SurfaceMarks=0;if(World)for(TActorIterator<AEIGroundMarks> It(World);It;++It){Total+=It->ContactShadowCount(false);Visible+=It->ContactShadowCount(true);SurfaceMarks+=It->VisibleSurfaceMarkCount();}
 Out.SetNumberField(TEXT("graphics_contact_components"),Total);Out.SetNumberField(TEXT("graphics_contact_visible"),Visible);
 Out.SetNumberField(TEXT("graphics_surface_marks_visible"),SurfaceMarks);
 TArray<TSharedPtr<FJsonValue>> CVarRows;
 for(const TCHAR* Name:{TEXT("r.Shadow.Virtual.Enable"),TEXT("r.RayTracing.Shadows"),TEXT("r.VolumetricCloud"),TEXT("r.DynamicGlobalIlluminationMethod"),TEXT("r.DefaultFeature.AmbientOcclusion"),TEXT("r.AmbientOcclusionLevels"),TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO"),TEXT("r.Lumen.DiffuseIndirect.SSAO"),TEXT("ShowFlag.Cloud"),TEXT("ShowFlag.Decals"),TEXT("ShowFlag.AmbientOcclusion")})if(const auto* C=detail::QualityCVar(Name)){
  auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("name"),Name);Row->SetNumberField(TEXT("value"),C->GetInt());Row->SetNumberField(TEXT("flags"),uint32(C->GetFlags()));CVarRows.Add(MakeShared<FJsonValueObject>(Row));
 }
 Out.SetArrayField(TEXT("graphics_cvars"),CVarRows);Out.SetBoolField(TEXT("graphics_final_postprocess"),false);
 if(World)if(auto* PC=World->GetFirstPlayerController())if(auto* Player=PC->GetLocalPlayer())if(Player->ViewportClient && Player->ViewportClient->Viewport){
  FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Player->ViewportClient->Viewport,World->Scene,Player->ViewportClient->EngineShowFlags).SetRealtimeUpdate(true));
  FVector Location;FRotator Rotation;if(const auto* View=Player->CalcSceneView(&Family,Location,Rotation,Player->ViewportClient->Viewport)){
   Out.SetBoolField(TEXT("graphics_final_postprocess"),true);Out.SetNumberField(TEXT("graphics_final_lumen_ao"),View->FinalPostProcessSettings.LumenAmbientOcclusionIntensity);Out.SetNumberField(TEXT("graphics_final_ssao"),View->FinalPostProcessSettings.AmbientOcclusionIntensity);
   UEILocalPlayer::ViewFields(*View,Out);  // GitHub #184
  }
 }
}
}
