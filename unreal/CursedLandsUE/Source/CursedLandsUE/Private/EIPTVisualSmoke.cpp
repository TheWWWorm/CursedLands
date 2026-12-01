#include "EIPTVisualSmoke.h"
#include "EIAssetReadiness.h"
#include "EIOptions.h"
#include "EIStreamAssetInventory.h"
#include "EIFormats_still_timing.h"
#include "EIFormats_bench_trace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Misc/StringBuilder.h"
#include "BufferVisualizationData.h"
#include "RayTracingVisualizationData.h"
#include "GlobalShader.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "GameFramework/CheatManager.h"
#include "EIFormats_visual_settle.h"
#include "EIPTGrassMaterialDiagnostics.h"
#include "EISceneLightDiagnostics.h"
#include "EIPTPresets.h"
#include "EIRenderLighting.h"
#include "EIGraphicsSettings.h"
#include "EIPlayGameMode.h"
#include "EIUnitAI.h"
#include "NavigationSystem.h"
#include "NavigationData.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EIScriptSubsystem.h"
#include "EIGrass.h"
#include "EIDaylightSubsystem.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/OutputDevice.h"
#include "RenderCommandFence.h"
#include "RHI.h"
#include "DynamicRHI.h"
#include "Engine/StaticMesh.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "FXRenderingUtils.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

namespace {
using JObject=TSharedRef<FJsonObject>;
void Vec(FJsonObject& J,const TCHAR* Name,const FVector& V) {
 auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("x"),V.X);R->SetNumberField(TEXT("y"),V.Y);R->SetNumberField(TEXT("z"),V.Z);J.SetObjectField(Name,R);
}
TArray<TSharedPtr<FJsonValue>> Matrix(const FMatrix& M) {
 TArray<TSharedPtr<FJsonValue>> A;for(int32 R=0;R<4;++R)for(int32 C=0;C<4;++C)A.Add(MakeShared<FJsonValueNumber>(M.M[R][C]));return A;
}
TArray<TSharedPtr<FJsonValue>> Four(const FVector4& V){TArray<TSharedPtr<FJsonValue>> A;for(double X:{V.X,V.Y,V.Z,V.W})A.Add(MakeShared<FJsonValueNumber>(X));return A;}
JObject Transform(const FTransform& T) {auto J=MakeShared<FJsonObject>();J->SetArrayField(TEXT("matrix"),Matrix(T.ToMatrixWithScale()));return J;}
// Quality fraction roundoff followed by Renderer CeilToInt may add one pixel.
// Preserve the observed dimensions; only these two near-matched input pairs qualify.
bool TimingQualityInput(const FIntRect& Input){return (Input.Width()==1280 && Input.Height()==720)||(Input.Width()==1281 && Input.Height()==721);}
struct FVisualView {
 uint32 Frame=0;uint64 Sequence=0;double Wall=0;FVector Eye=FVector::ZeroVector;FMatrix Projection=FMatrix::Identity,ViewMatrix=FMatrix::Identity,ProjectionNoAA=FMatrix::Identity;FIntRect Rect,InputRect;
 FVector4 Contrast=FVector4(1,1,1,1),Saturation=FVector4(1,1,1,1),Gamma=FVector4(1,1,1,1);bool ColorGrading=false;int32 ColorGradingCvar=-1;
 float Tone=0,Expand=0,Blue=0,Bias=0,EyeExposure=0,Fstop=0,Shutter=0,ISO=0;
 float FilmSlope=0,FilmToe=0,FilmShoulder=0;int32 Method=0;bool Physical=false,Path=false,Tonemapper=false,Buffer=false,RTDebug=false,DebugShader=false,PostObserved=false;FString BufferTarget,RTTarget;
};
struct FViewMailbox {FCriticalSection Lock;FVisualView Latest;
 bool TimingEnabled=false,Stopped=false;TUniquePtr<ei::still_timing::Buffer<>> TimingBuffer;
 FMatrix ExpectedView=FMatrix::Identity,ExpectedProjection=FMatrix::Identity;FVector ExpectedEye=FVector::ZeroVector;
 double TimingCallbackSeconds=0,TimingCallbackMaxSeconds=0;uint64 TimingCallbacks=0;FVisualView TimingRejectedView;bool TimingViewRejected=false;uint64 TimingRtpsoEvents=0,TimingRtpsoOutsideEvents=0;double TimingRtpsoWall=0;
};
// Watches existing log events in memory; adds no log/metadata I/O.
class FTimingLogDevice final:public FOutputDevice {
 TSharedRef<FViewMailbox,ESPMode::ThreadSafe> Mailbox;
public:
 explicit FTimingLogDevice(TSharedRef<FViewMailbox,ESPMode::ThreadSafe> In):Mailbox(In){}
 virtual bool CanBeUsedOnAnyThread()const override{return true;}
 virtual void Serialize(const TCHAR* Text,ELogVerbosity::Type,const FName&)override{
  if(!FCString::Stristr(Text,TEXT("Creating RTPSO")))return;FScopeLock Guard(&Mailbox->Lock);
  if(!Mailbox->Stopped && Mailbox->TimingEnabled){Mailbox->TimingRtpsoWall=FPlatformTime::Seconds();if(Mailbox->TimingBuffer && Mailbox->TimingBuffer->running()){++Mailbox->TimingRtpsoEvents;Mailbox->TimingBuffer->fail("rtpso_log_event_after_arm");}else ++Mailbox->TimingRtpsoOutsideEvents;}
 }
};
class FVisualExtension final:public FSceneViewExtensionBase {
 bool PostOnly=false;FSceneInterface* Scene;TSharedRef<FViewMailbox,ESPMode::ThreadSafe> Mailbox;
public:
 FVisualExtension(const FAutoRegister& A,FSceneInterface* InScene,TSharedRef<FViewMailbox,ESPMode::ThreadSafe> InBox,bool InPostOnly):FSceneViewExtensionBase(A),PostOnly(InPostOnly),Scene(InScene),Mailbox(InBox){}
 virtual void PreRenderView_RenderThread(FRDGBuilder&,FSceneView& View) override {if(!PostOnly)Record(View);}
 virtual void PostRenderView_RenderThread(FRDGBuilder&,FSceneView& View) override {if(PostOnly)Record(View);}
 void Record(FSceneView& View) {
  if(!View.Family || View.Family->Scene!=Scene || View.bIsSceneCapture || View.bIsReflectionCapture)return;
  const FIntRect Input=View.bIsViewInfo?UE::FXRenderingUtils::GetRawViewRectUnsafe(View):FIntRect();
  // The timing branch performs only bounded POD/filter/clock work here.
  if(PostOnly){const double Stamp=FPlatformTime::Seconds();FScopeLock Guard(&Mailbox->Lock);
   if(Mailbox->TimingEnabled && !Mailbox->Stopped && Mailbox->TimingBuffer && Mailbox->TimingBuffer->running()){
    auto& B=*Mailbox->TimingBuffer;
    if(View.Family->Views.Num()!=1 || View.UnscaledViewRect.Width()!=1920 || View.UnscaledViewRect.Height()!=1080 || !TimingQualityInput(Input))B.fail("unexpected_render_view_or_resolution");
    else if(!View.ViewMatrices.GetWorldToView().Equals(Mailbox->ExpectedView,1.e-6) || !View.ViewMatrices.GetViewToClipNoAA().Equals(Mailbox->ExpectedProjection,1.e-6) || !View.ViewMatrices.GetViewOrigin().Equals(Mailbox->ExpectedEye,.01))B.fail("rendered_camera_changed");
    else if(View.Family->EngineShowFlags.VisualizeBuffer || View.Family->EngineShowFlags.RayTracingDebug)B.fail("debug_view_during_measurement");
    else B.observe(View.Family->FrameNumber,Stamp);
    if(B.phase==ei::still_timing::Phase::Invalid){auto& Bad=Mailbox->TimingRejectedView;Bad.Frame=View.Family->FrameNumber;Bad.Wall=Stamp;Bad.Rect=View.UnscaledViewRect;Bad.InputRect=Input;Bad.Eye=View.ViewMatrices.GetViewOrigin();Bad.ViewMatrix=View.ViewMatrices.GetWorldToView();Bad.ProjectionNoAA=View.ViewMatrices.GetViewToClipNoAA();Mailbox->TimingViewRejected=true;}
    const double Cost=FPlatformTime::Seconds()-Stamp;Mailbox->TimingCallbackSeconds+=Cost;Mailbox->TimingCallbackMaxSeconds=FMath::Max(Mailbox->TimingCallbackMaxSeconds,Cost);++Mailbox->TimingCallbacks;return;
   }
  }
  const auto& P=View.FinalPostProcessSettings;FVisualView V;
  V.Frame=View.Family->FrameNumber;V.Wall=FPlatformTime::Seconds();V.Eye=View.ViewMatrices.GetViewOrigin();V.Projection=View.ViewMatrices.GetWorldToClip();V.Rect=View.UnscaledViewRect;V.InputRect=Input;V.ViewMatrix=View.ViewMatrices.GetWorldToView();V.ProjectionNoAA=View.ViewMatrices.GetViewToClipNoAA();
  V.Contrast=P.ColorContrast;V.Saturation=P.ColorSaturation;V.Gamma=P.ColorGamma;V.ColorGrading=View.Family->EngineShowFlags.ColorGrading;static auto* GradeCvar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Color.Grading"));V.ColorGradingCvar=GradeCvar?GradeCvar->GetInt():-1;
  V.Tone=P.ToneCurveAmount;V.Expand=P.ExpandGamut;V.Blue=P.BlueCorrection;V.Bias=P.AutoExposureBias;V.Method=int32(P.AutoExposureMethod);V.Physical=P.AutoExposureApplyPhysicalCameraExposure;
  V.Fstop=P.DepthOfFieldFstop;V.Shutter=P.CameraShutterSpeed;V.ISO=P.CameraISO;V.FilmSlope=P.FilmSlope;V.FilmToe=P.FilmToe;V.FilmShoulder=P.FilmShoulder;
  V.EyeExposure=View.GetLastEyeAdaptationExposure();V.Path=View.Family->EngineShowFlags.PathTracing;V.Tonemapper=View.Family->EngineShowFlags.Tonemapper;
  V.PostObserved=PostOnly;V.Buffer=View.Family->EngineShowFlags.VisualizeBuffer;V.RTDebug=View.Family->EngineShowFlags.RayTracingDebug;V.BufferTarget=View.CurrentBufferVisualizationMode.ToString();V.RTTarget=GetRayTracingVisualizationData().ApplyOverrides(View.CurrentRayTracingDebugVisualizationMode).ToString();
  if(V.RTDebug){auto* Type=FindShaderTypeByName(FHashedName(TEXT("FRayTracingDebugRGS")));const int32 Permutation=GRHIGlobals.SupportsShaderTimestamp && IsRHIDeviceNVIDIA()?2:0;auto* Map=GetGlobalShaderMap(GMaxRHIFeatureLevel);V.DebugShader=Type && Map && Map->HasShader(Type,Permutation);}
  FScopeLock Guard(&Mailbox->Lock);V.Sequence=Mailbox->Latest.Sequence+1;Mailbox->Latest=V;
 }
};
JObject ViewJson(const FVisualView& V) {
 auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("render_sequence"),double(V.Sequence));J->SetNumberField(TEXT("render_frame"),V.Frame);J->SetNumberField(TEXT("render_wall_s"),V.Wall);Vec(*J,TEXT("eye"),V.Eye);J->SetArrayField(TEXT("view_projection"),Matrix(V.Projection));
 J->SetNumberField(TEXT("width"),V.Rect.Width());J->SetNumberField(TEXT("height"),V.Rect.Height());J->SetNumberField(TEXT("input_width"),V.InputRect.Width());J->SetNumberField(TEXT("input_height"),V.InputRect.Height());J->SetArrayField(TEXT("world_to_view"),Matrix(V.ViewMatrix));J->SetArrayField(TEXT("projection_no_aa"),Matrix(V.ProjectionNoAA));
 J->SetNumberField(TEXT("tone_curve"),V.Tone);J->SetNumberField(TEXT("expand_gamut"),V.Expand);J->SetNumberField(TEXT("blue_correction"),V.Blue);J->SetNumberField(TEXT("exposure_bias_ev"),V.Bias);J->SetNumberField(TEXT("exposure_method"),V.Method);J->SetBoolField(TEXT("physical_camera_exposure"),V.Physical);
 J->SetNumberField(TEXT("camera_fstop"),V.Fstop);J->SetNumberField(TEXT("camera_shutter"),V.Shutter);J->SetNumberField(TEXT("camera_iso"),V.ISO);J->SetNumberField(TEXT("last_eye_adaptation_exposure"),V.EyeExposure);
 J->SetNumberField(TEXT("film_slope"),V.FilmSlope);J->SetNumberField(TEXT("film_toe"),V.FilmToe);J->SetNumberField(TEXT("film_shoulder"),V.FilmShoulder);
 J->SetArrayField(TEXT("color_contrast"),Four(V.Contrast));J->SetArrayField(TEXT("color_saturation"),Four(V.Saturation));J->SetArrayField(TEXT("color_gamma"),Four(V.Gamma));J->SetBoolField(TEXT("showflag_colorgrading"),V.ColorGrading);J->SetNumberField(TEXT("color_grading_cvar"),V.ColorGradingCvar);
 J->SetBoolField(TEXT("showflag_pathtracing"),V.Path);J->SetBoolField(TEXT("showflag_tonemapper"),V.Tonemapper);
 J->SetBoolField(TEXT("showflag_visualizebuffer"),V.Buffer);J->SetBoolField(TEXT("showflag_raytracingdebug"),V.RTDebug);J->SetStringField(TEXT("actual_buffer_target"),V.BufferTarget);J->SetStringField(TEXT("actual_rt_target"),V.RTTarget);J->SetBoolField(TEXT("actual_rt_debug_shader_available"),V.DebugShader);J->SetStringField(TEXT("render_observation_phase"),V.PostObserved?TEXT("post_render_view"):TEXT("pre_render_view"));
 J->SetBoolField(TEXT("final_render_view_postprocess_observed"),true);J->SetBoolField(TEXT("gpu_scene_linear_hdr_observed"),false);J->SetBoolField(TEXT("preexposure_uniform_observed"),false);return J;
}
ei::asset_readiness::Snapshot CpuQueues(const FJsonObject& J) {
 ei::asset_readiness::Snapshot Q;Q.shaders=J.GetIntegerField(TEXT("shader_jobs"));Q.textures=J.GetIntegerField(TEXT("texture_compilations"));Q.assets=J.GetIntegerField(TEXT("asset_compilations_total"));Q.staticMeshes=J.GetIntegerField(TEXT("static_mesh_compilations"));Q.streamingWanted=-1;Q.psoPrecompile=J.GetIntegerField(TEXT("pso_precompile_tasks"));Q.psoPrecache=J.GetIntegerField(TEXT("pso_precache_requests"));Q.psoCacheRemaining=J.GetIntegerField(TEXT("pso_cache_precompiles_remaining"));Q.asyncLoading=J.GetBoolField(TEXT("async_loading"));Q.shaderCompiling=J.GetBoolField(TEXT("shader_manager_compiling"));return Q;
}
JObject QueueJson(const ei::asset_readiness::Snapshot& Q) {
 auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("shader_jobs"),Q.shaders);J->SetNumberField(TEXT("texture_compilations"),Q.textures);J->SetNumberField(TEXT("asset_compilations_total"),Q.assets);J->SetNumberField(TEXT("static_mesh_compilations"),Q.staticMeshes);J->SetNumberField(TEXT("streaming_wanted_resources"),-1);J->SetNumberField(TEXT("streaming_sample_generation"),-1);J->SetBoolField(TEXT("streaming_wanted_observable"),false);J->SetBoolField(TEXT("streaming_generation_observable"),false);J->SetNumberField(TEXT("pso_precompile_tasks"),Q.psoPrecompile);J->SetNumberField(TEXT("pso_precache_requests"),Q.psoPrecache);J->SetNumberField(TEXT("pso_cache_precompiles_remaining"),Q.psoCacheRemaining);J->SetBoolField(TEXT("async_loading"),Q.asyncLoading);J->SetBoolField(TEXT("shader_manager_compiling"),Q.shaderCompiling);J->SetBoolField(TEXT("observed_counts_known"),ei::visual_settle::knownCPU(Q));J->SetBoolField(TEXT("observed_queues_idle"),ei::visual_settle::idleCPU(Q));return J;
}
JObject VisualAssets(const FString& Phase) {
 auto J=EIAssetReadiness::Capture();J->SetStringField(TEXT("capture_phase"),Phase);J->SetStringField(TEXT("scope"),TEXT("known_cpu_compilation_loading_queues"));
 J->SetNumberField(TEXT("streaming_wanted_resources"),-1);J->SetNumberField(TEXT("streaming_sample_generation"),-1);J->SetBoolField(TEXT("streaming_wanted_observable"),false);J->SetBoolField(TEXT("streaming_generation_observable"),false);
 const auto Q=CpuQueues(*J);J->SetBoolField(TEXT("observed_counts_known"),ei::visual_settle::knownCPU(Q));J->SetBoolField(TEXT("observed_queues_idle"),ei::visual_settle::idleCPU(Q));return J;
}
JObject HoldJson(const ei::visual_settle::Hold& H,double Now) {
 auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("wall_s"),Now);J->SetBoolField(TEXT("ready"),H.ready(Now));J->SetNumberField(TEXT("required_clean_s"),H.required);J->SetNumberField(TEXT("completed_clean_s"),H.cleanSeconds(Now));J->SetNumberField(TEXT("clean_since_wall_s"),H.cleanSince);J->SetNumberField(TEXT("last_busy_wall_s"),H.lastBusy);J->SetNumberField(TEXT("last_observed_wall_s"),H.lastObserved);J->SetNumberField(TEXT("restart_wall_s"),H.restartWall);J->SetNumberField(TEXT("samples"),double(H.samples));J->SetNumberField(TEXT("reset_count"),double(H.resets));J->SetNumberField(TEXT("busy_samples"),double(H.busySamples));J->SetNumberField(TEXT("unknown_samples"),double(H.unknownSamples));J->SetObjectField(TEXT("peak_observed_cpu_queues"),QueueJson(H.peak));J->SetStringField(TEXT("scope"),TEXT("known_cpu_compilation_loading_queues"));return J;
}
struct FVisualState:public TSharedFromThis<FVisualState> {
 TWeakObjectPtr<UWorld> World;TWeakObjectPtr<AEIUnit> Hero;TWeakObjectPtr<APlayerController> PC;TWeakObjectPtr<AActor> OriginalTarget;TWeakObjectPtr<ACameraActor> Observer;TWeakObjectPtr<AController> HeroController;
 TSharedRef<FViewMailbox,ESPMode::ThreadSafe> Mailbox=MakeShared<FViewMailbox,ESPMode::ThreadSafe>();TSharedPtr<FVisualExtension,ESPMode::ThreadSafe> Extension;
 JObject Result=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Captures,Attempts;ei::visual_settle::Hold Hold;JObject RequestAssets=MakeShared<FJsonObject>(),RequestHold=MakeShared<FJsonObject>();bool PendingSettled=false,PendingAssetActivity=false;int32 AttemptCount=0;TArray<TWeakObjectPtr<UStaticMeshComponent>> Parts;TArray<FTransform> Reference;
 FTransform HeroAt;FString Clip,Output,Error,PendingName,PendingFile;float ClipTime=0,ClipRate=0;
 FMinimalViewInfo NormalView;FDelegateHandle ScreenshotHandle;double Start=FPlatformTime::Seconds(),PhaseAt=Start,StableSince=-1,ShotAt=0;uint64 LastShotSequence=0,RequestSequence=0;
 bool SoftGrade=false,SoftSaved=false,SoftContrastOverride=false,SoftSaturationOverride=false;FVector4 SoftContrast,SoftSaturation;float SoftWeight=1;bool SoftToeRequested=false,SoftToeOverride=false;float SoftToe=0,SoftToeTarget=0;
 bool Forest=false,ForestMoved=false;FTransform ForestOriginal;TArray<TSharedPtr<FJsonValue>> ForestBackdropAttempts;
 bool SimABA=false,SimSaved=false,SimRestored=false;int32 SimIndex=0,SimLive=0,SimTufts=0,SimPotential1=0,SimPotential8=0,SimAllLive=0,SimAllTufts=0,SimAllPotential8=0;bool SimEligibilityKnown=false;FString SimOld,SimOldDefault;uint32 SimFlags=0;
 bool Debug=false,DebugSaved=false,CommandAccepted=false,DebugMaterialReady=false,DebugRestored=false,ViewCommandAccepted=false,RTCommandAccepted=false,BufferCommandAccepted=false;int32 DebugIndex=-1,OldViewMode=0;TUniquePtr<FEngineShowFlags> OldShowFlags;TWeakObjectPtr<UCheatManager> OldCheats;FString OldBuffer,OldRT;uint32 OldBufferFlags=0,OldRTFlags=0;
 int32 Phase=0;float Warmup=15;bool Frozen=false,ActorTick=false,FigureTick=false,MovementTick=false,ControllerTick=false,OriginalHidden=false,Pending=false,Processed=false,Finishing=false;
#include "EIPTStillTiming.inl"
 ~FVisualState(){StopTiming();RestoreForestGodMode();}
 FVisualView ReadView(){FScopeLock Guard(&Mailbox->Lock);return Mailbox->Latest;}
 bool Need(bool B,const TCHAR* Why){if(!B && Error.IsEmpty())Error=Why;return B;}
 void Write(){if(Timing && TimingMeasuring){Error=TEXT("metadata_write_during_measurement");return;}if(Timing && !Finishing)return;FString Text;FJsonSerializer::Serialize(Result,TJsonWriterFactory<>::Create(&Text));FFileHelper::SaveStringToFile(Text,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);}
 #include "EIPTForestStill.inl"
 JObject SoftGradeState(){auto J=MakeShared<FJsonObject>();if(!Observer.IsValid())return J;auto* C=Observer->GetCameraComponent();const auto& P=C->PostProcessSettings;J->SetArrayField(TEXT("contrast"),Four(P.ColorContrast));J->SetArrayField(TEXT("saturation"),Four(P.ColorSaturation));J->SetArrayField(TEXT("gamma"),Four(P.ColorGamma));J->SetBoolField(TEXT("contrast_override"),P.bOverride_ColorContrast);J->SetBoolField(TEXT("saturation_override"),P.bOverride_ColorSaturation);J->SetNumberField(TEXT("blend_weight"),C->PostProcessBlendWeight);J->SetNumberField(TEXT("exposure_bias"),P.AutoExposureBias);J->SetNumberField(TEXT("exposure_method"),int32(P.AutoExposureMethod));J->SetNumberField(TEXT("tone_curve"),P.ToneCurveAmount);J->SetNumberField(TEXT("film_slope"),P.FilmSlope);if(SoftToeRequested){J->SetNumberField(TEXT("film_toe"),P.FilmToe);J->SetBoolField(TEXT("toe_override"),P.bOverride_FilmToe);}return J;}
 bool ApplySoftGrade(){
  if(!SoftGrade)return true;auto* C=Observer->GetCameraComponent();if(!Need(FMath::IsNearlyEqual(C->PostProcessBlendWeight,1.f),TEXT("soft grade requires existing full camera PP weight")))return false;
  auto& P=C->PostProcessSettings;SoftContrast=P.ColorContrast;SoftSaturation=P.ColorSaturation;SoftContrastOverride=P.bOverride_ColorContrast;SoftSaturationOverride=P.bOverride_ColorSaturation;SoftWeight=C->PostProcessBlendWeight;if(SoftToeRequested){SoftToe=P.FilmToe;SoftToeOverride=P.bOverride_FilmToe;}Result->SetObjectField(TEXT("soft_grade_original"),SoftGradeState());SoftSaved=true;
  P.bOverride_ColorContrast=true;P.ColorContrast=FVector4(1,1,1,.90);P.bOverride_ColorSaturation=true;P.ColorSaturation=FVector4(1,1,1,.90);if(SoftToeRequested){P.bOverride_FilmToe=true;P.FilmToe=SoftToeTarget;}Result->SetObjectField(TEXT("soft_grade_applied"),SoftGradeState());return true;
 }
 bool RestoreSoftGrade(){
  if(!SoftSaved)return true;bool Same=false;if(Observer.IsValid()){auto* C=Observer->GetCameraComponent();auto& P=C->PostProcessSettings;P.ColorContrast=SoftContrast;P.ColorSaturation=SoftSaturation;P.bOverride_ColorContrast=SoftContrastOverride;P.bOverride_ColorSaturation=SoftSaturationOverride;C->PostProcessBlendWeight=SoftWeight;if(SoftToeRequested){P.FilmToe=SoftToe;P.bOverride_FilmToe=SoftToeOverride;}Same=P.ColorContrast==SoftContrast && P.ColorSaturation==SoftSaturation && bool(P.bOverride_ColorContrast)==SoftContrastOverride && bool(P.bOverride_ColorSaturation)==SoftSaturationOverride && C->PostProcessBlendWeight==SoftWeight && (!SoftToeRequested || (P.FilmToe==SoftToe && bool(P.bOverride_FilmToe)==SoftToeOverride));Result->SetObjectField(TEXT("soft_grade_restored_settings"),SoftGradeState());}SoftSaved=false;return Same;
 }
 IConsoleVariable* SimVariable(){return IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Geometry.InstancedStaticMeshes.SimulationCount"));}
 bool SimExpected(){auto* C=SimVariable();return C && C->GetInt()==(SimIndex==1?8:1) && uint32(C->GetFlags())==SimFlags && C->GetDefaultValue()==((SimIndex==1 && (SimFlags&ECVF_SetByMask)==ECVF_SetByConstructor)?FString(TEXT("8")):SimOldDefault);}
 JObject SimulationJson(){auto J=MakeShared<FJsonObject>();auto* C=SimVariable();J->SetNumberField(TEXT("index"),SimIndex);J->SetStringField(TEXT("name"),TEXT("r.RayTracing.Geometry.InstancedStaticMeshes.SimulationCount"));J->SetBoolField(TEXT("available"),C!=nullptr);J->SetStringField(TEXT("value"),C?C->GetString():TEXT("missing"));J->SetNumberField(TEXT("flags"),C?uint32(C->GetFlags()):0);J->SetStringField(TEXT("original_value"),SimOld);J->SetStringField(TEXT("original_default_value"),SimOldDefault);J->SetStringField(TEXT("default_value"),C?C->GetDefaultValue():TEXT("missing"));J->SetStringField(TEXT("setter_api"),TEXT("Set(value,captured_priority)"));J->SetNumberField(TEXT("original_flags"),SimFlags);J->SetBoolField(TEXT("restored"),SimRestored);J->SetNumberField(TEXT("known_rt_eligible_components"),SimLive);J->SetBoolField(TEXT("rt_eligibility_known"),SimEligibilityKnown);J->SetNumberField(TEXT("all_instanced_components"),SimAllLive);J->SetNumberField(TEXT("all_tufts"),SimAllTufts);J->SetNumberField(TEXT("all_potential_geometries_at_1"),SimAllLive);J->SetNumberField(TEXT("all_potential_geometries_at_8"),SimAllPotential8);J->SetNumberField(TEXT("far_field_or_hidden_exceptions"),0);J->SetNumberField(TEXT("tufts"),SimTufts);J->SetNumberField(TEXT("potential_geometries_at_1"),SimPotential1);J->SetNumberField(TEXT("potential_geometries_at_8"),SimPotential8);J->SetBoolField(TEXT("actual_dynamic_blas_observed"),false);J->SetStringField(TEXT("scope"),TEXT("global simulation count; neighboring occluders and wind remain; no full-field uniqueness or GPU-readiness claim"));return J;}
 void RestoreSimulation(){if(!SimSaved)return;auto* C=SimVariable();if(C){C->Set(*SimOld,EConsoleVariableFlags(SimFlags&ECVF_SetByMask));C->SetFlags(EConsoleVariableFlags(SimFlags));SimRestored=C->GetString()==SimOld && uint32(C->GetFlags())==SimFlags && C->GetDefaultValue()==SimOldDefault;}Result->SetBoolField(TEXT("grass_simulation_restored"),SimRestored);}
 bool SimulationMode(int32 Index){
  auto* C=SimVariable();if(!Need(C && !(uint32(C->GetFlags())&(ECVF_ReadOnly|ECVF_Unregistered|ECVF_CreatedFromIni)),TEXT("simulation CVar unavailable/immutable")))return false;
  if(!SimSaved){SimOld=C->GetString();SimOldDefault=C->GetDefaultValue();SimFlags=uint32(C->GetFlags());if(!Need(C->GetInt()==1,TEXT("ABA requires actual initial simulation count1")))return false;if(!Need((SimFlags&ECVF_SetByMask)!=ECVF_SetByConstructor || SimOldDefault==SimOld,TEXT("constructor CVar value/default mismatch before ABA")))return false;}
   SimLive=SimTufts=SimPotential1=SimPotential8=SimAllLive=SimAllTufts=SimAllPotential8=0;SimEligibilityKnown=false;
   for(TActorIterator<AEIGrass> It(World.Get());It;++It){TInlineComponentArray<UInstancedStaticMeshComponent*> Components(*It);for(auto* P:Components)if(P && P->GetInstanceCount()>0){const int32 N=P->GetInstanceCount();++SimAllLive;SimAllTufts+=N;SimAllPotential8+=FMath::Min(N,8);const UStaticMesh* Mesh=P->GetStaticMesh();
    if(!Need(P->IsRegistered() && P->IsRenderStateCreated() && Mesh && !Mesh->IsCompiling() && Mesh->GetRenderData(),TEXT("unknown RT eligibility/mesh readiness in ABA")))return false;
    if(!Need(!P->bRayTracingFarField && !P->bCastHiddenShadow && !P->bAffectIndirectLightingWhileHidden,TEXT("far-field/hidden exceptions outside conservative ABA eligibility")))return false;
    const bool Eligible=P->GetVisibleFlag() && !P->bHiddenInGame && !It->IsHidden() && P->bVisibleInRayTracing && Mesh->bSupportRayTracing;
    if(Eligible){++SimLive;SimTufts+=N;SimPotential1+=1;SimPotential8+=FMath::Min(N,8);}
   }}
   SimEligibilityKnown=true;if(!Need(SimLive>0 && SimPotential8<=512,TEXT("ABA actual geometry scope outside bounded nonempty512 potential")))return false;SimSaved=true;
  SimIndex=Index;if(Index==2)RestoreSimulation();else C->Set(Index==1?8:1,EConsoleVariableFlags(SimFlags&ECVF_SetByMask));
  Result->SetObjectField(TEXT("grass_simulation_state"),SimulationJson());Write();return Need(SimExpected() && (Index!=2 || SimRestored),TEXT("actual simulation CVar/flags/restore mismatch"));
 }
 void RestoreDebug(){
  if(!DebugSaved || !PC.IsValid() || !GEngine || !GEngine->GameViewport)return;
  auto* V=GEngine->GameViewport.Get();V->SetViewMode(EViewModeIndex(OldViewMode));V->EngineShowFlags=*OldShowFlags;
  auto& M=IConsoleManager::Get();auto* B=M.FindConsoleVariable(TEXT("r.BufferVisualizationTarget"));auto* R=M.FindConsoleVariable(TEXT("r.RayTracing.Visualize"));
  B->SetWithCurrentPriority(*OldBuffer);B->SetFlags(EConsoleVariableFlags(OldBufferFlags));R->SetWithCurrentPriority(*OldRT);R->SetFlags(EConsoleVariableFlags(OldRTFlags));PC->CheatManager=OldCheats.Get();
  DebugRestored=V->EngineShowFlags.ToString()==OldShowFlags->ToString() && PC->CheatManager==OldCheats.Get() && V->ViewModeIndex==OldViewMode && B->GetString()==OldBuffer && R->GetString()==OldRT && uint32(B->GetFlags())==OldBufferFlags && uint32(R->GetFlags())==OldRTFlags;Result->SetBoolField(TEXT("debug_state_restored"),DebugRestored);Result->SetStringField(TEXT("debug_original_showflags"),OldShowFlags->ToString());Result->SetStringField(TEXT("debug_restored_showflags"),V->EngineShowFlags.ToString());Result->SetNumberField(TEXT("debug_original_viewmode"),OldViewMode);Result->SetNumberField(TEXT("debug_restored_viewmode"),V->ViewModeIndex);
 }
 bool DebugMode(int32 Index){
  if(!Need(PC.IsValid() && GEngine && GEngine->GameViewport,TEXT("debug viewport unavailable")))return false;
  auto* V=GEngine->GameViewport.Get();auto& M=IConsoleManager::Get();auto* B=M.FindConsoleVariable(TEXT("r.BufferVisualizationTarget"));auto* R=M.FindConsoleVariable(TEXT("r.RayTracing.Visualize"));
  if(!Need(B && R,TEXT("debug target CVars unavailable")))return false;
  if(!DebugSaved){OldViewMode=V->ViewModeIndex;OldShowFlags=MakeUnique<FEngineShowFlags>(V->EngineShowFlags);OldBuffer=B->GetString();OldRT=R->GetString();OldBufferFlags=uint32(B->GetFlags());OldRTFlags=uint32(R->GetFlags());OldCheats=PC->CheatManager;DebugSaved=true;PC->EnableCheats();}
  if(!Need(PC->CheatManager!=nullptr,TEXT("debug viewmode unsupported without actual cheat manager")))return false;
  DebugIndex=Index;DebugMaterialReady=false;CommandAccepted=false;
  if(Index==4){RestoreDebug();return Need(DebugRestored,TEXT("debug state restoration failed"));}
  const bool Ray=Index>=2;const TCHAR* Target=(Index%2)==0?TEXT("BaseColor"):TEXT("WorldNormal");
  ViewCommandAccepted=V->Exec(World.Get(),Ray?TEXT("viewmode Lit"):TEXT("viewmode VisualizeBuffer"),*GLog);
  RTCommandAccepted=GEngine->Exec(World.Get(),*FString::Printf(TEXT("r.RayTracing.Visualize %s"),Ray?Target:TEXT("None")));
  BufferCommandAccepted=Ray || GEngine->Exec(World.Get(),*FString::Printf(TEXT("r.BufferVisualizationTarget %s"),Target));
  CommandAccepted=ViewCommandAccepted && RTCommandAccepted && BufferCommandAccepted;
  ObserveDebugMaterial();Write();
  return Need(CommandAccepted && V->ViewModeIndex==int32(Ray?VMI_Lit:VMI_VisualizeBuffer),TEXT("debug viewport command/viewmode unsupported; exact diagnostics retained"));
 }
 bool ObserveDebugMaterial(){
  if(DebugIndex<0 || DebugIndex>=4)return true;
  const bool Ray=DebugIndex>=2;const FName Target((DebugIndex%2)==0?TEXT("BaseColor"):TEXT("WorldNormal"));auto* V=GEngine?GEngine->GameViewport.Get():nullptr;auto D=MakeShared<FJsonObject>();D->SetNumberField(TEXT("index"),DebugIndex);D->SetStringField(TEXT("target"),Target.ToString());D->SetStringField(TEXT("viewmode_command_dispatch"),TEXT("GameViewportClient::Exec"));D->SetBoolField(TEXT("viewmode_command_accepted"),ViewCommandAccepted);D->SetBoolField(TEXT("rt_command_accepted"),RTCommandAccepted);D->SetBoolField(TEXT("buffer_command_accepted"),BufferCommandAccepted);D->SetBoolField(TEXT("cheat_manager_available"),PC.IsValid() && PC->CheatManager!=nullptr);D->SetNumberField(TEXT("actual_viewmode"),V?V->ViewModeIndex:-1);D->SetNumberField(TEXT("expected_viewmode"),int32(Ray?VMI_Lit:VMI_VisualizeBuffer));
  bool MaterialAvailable=false,ResourceAvailable=false,ShaderMapAvailable=false,CompilationFinished=false;int32 ModeID=INDEX_NONE;
  if(Ray){ModeID=GetRayTracingVisualizationData().GetModeID(Target);DebugMaterialReady=ModeID!=INDEX_NONE;}
  else {auto* Material=GetBufferVisualizationData().GetMaterial(Target);MaterialAvailable=Material!=nullptr;if(Material){auto* Resource=Material->GetMaterialResource(GMaxRHIShaderPlatform);ResourceAvailable=Resource!=nullptr;if(Resource){ShaderMapAvailable=Resource->GetGameThreadShaderMap()!=nullptr;
#if WITH_EDITOR
   CompilationFinished=Resource->IsCompilationFinished();
#else
   CompilationFinished=Resource->IsGameThreadShaderMapComplete();
#endif
}}DebugMaterialReady=MaterialAvailable && ResourceAvailable && ShaderMapAvailable && CompilationFinished;}
#if WITH_EDITOR
  D->SetStringField(TEXT("buffer_readiness_method"),Ray?TEXT("ray_visualization_mode_id"):TEXT("editor_material_compilation_finished"));
#else
  D->SetStringField(TEXT("buffer_readiness_method"),Ray?TEXT("ray_visualization_mode_id"):TEXT("game_thread_shader_map_complete"));
#endif
  D->SetBoolField(TEXT("buffer_material_available"),MaterialAvailable);D->SetBoolField(TEXT("buffer_resource_available"),ResourceAvailable);D->SetBoolField(TEXT("buffer_shader_map_available"),ShaderMapAvailable);D->SetBoolField(TEXT("buffer_compilation_finished"),CompilationFinished);D->SetNumberField(TEXT("rt_mode_id"),ModeID);D->SetBoolField(TEXT("ready"),DebugMaterialReady);D->SetStringField(TEXT("buffer_cvar"),IConsoleManager::Get().FindConsoleVariable(TEXT("r.BufferVisualizationTarget"))->GetString());D->SetStringField(TEXT("rt_cvar"),IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Visualize"))->GetString());Result->SetObjectField(TEXT("debug_mode_readiness"),D);return DebugMaterialReady;
 }
 bool DebugView(const FVisualView& V){
  if(DebugIndex<0 || DebugIndex==4)return !V.Buffer && !V.RTDebug;
  const bool Ray=DebugIndex>=2;const FString Target=(DebugIndex%2)==0?TEXT("BaseColor"):TEXT("WorldNormal");auto& M=IConsoleManager::Get();
  return CommandAccepted && DebugMaterialReady && V.Buffer==!Ray && V.RTDebug==Ray && (Ray?(V.RTTarget==Target && V.DebugShader && M.FindConsoleVariable(TEXT("r.RayTracing.Visualize"))->GetString()==Target):(V.BufferTarget==Target && M.FindConsoleVariable(TEXT("r.BufferVisualizationTarget"))->GetString()==Target));
 }
 void Cleanup() {
  RestoreSoftGrade();
  StopTiming();
  RestoreDebug();RestoreSimulation();RestoreForest();RestoreForestGodMode();
  // This method is called only by the ticker, never from a broadcast closure.
  if(ScreenshotHandle.IsValid()){FScreenshotRequest::OnScreenshotRequestProcessed().Remove(ScreenshotHandle);ScreenshotHandle.Reset();}
  if(Pending && FScreenshotRequest::IsScreenshotRequested() && FScreenshotRequest::GetFilename()==PendingFile)FScreenshotRequest::Reset();
  if(PC.IsValid() && OriginalTarget.IsValid())PC->SetViewTarget(OriginalTarget.Get());
  if(Hero.IsValid() && Frozen){Hero->SetActorTickEnabled(ActorTick);if(Hero->Figure)Hero->Figure->SetComponentTickEnabled(FigureTick);if(Hero->GetCharacterMovement())Hero->GetCharacterMovement()->SetComponentTickEnabled(MovementTick);}
  if(HeroController.IsValid() && Frozen)HeroController->SetActorTickEnabled(ControllerTick);
  Extension.Reset();FRenderCommandFence Fence;Fence.BeginFence();Fence.Wait();
  if(Observer.IsValid())Observer->Destroy();
 }
 bool Finish() {
  if(Finishing)return false;Finishing=true;if(SoftGrade){const bool Restored=RestoreSoftGrade();Result->SetBoolField(TEXT("soft_grade_restored"),Restored);Need(Restored,TEXT("soft grade camera restore failed"));}if(ForestMoved)RestoreForest();RestoreForestGodMode();if(SimSaved){RestoreSimulation();Need(SimRestored,TEXT("simulation restoration failed at finish"));}Result->SetStringField(TEXT("error"),Error);Result->SetBoolField(TEXT("valid"),Error.IsEmpty());Result->SetArrayField(TEXT("captures"),Captures);Result->SetArrayField(TEXT("capture_attempts"),Attempts);Result->SetBoolField(TEXT("performance_acceptance"),false);Result->SetNumberField(TEXT("elapsed_wall_s"),FPlatformTime::Seconds()-Start);
  Cleanup();if(Timing)SerializeTiming();Result->SetStringField(TEXT("status"),Error.IsEmpty()?TEXT("complete"):TEXT("failed"));Result->SetBoolField(TEXT("screenshot_delegate_removed"),!ScreenshotHandle.IsValid());Result->SetBoolField(TEXT("owned_observer_destroyed"),!Observer.IsValid() || Observer->IsActorBeingDestroyed());Write();FPlatformMisc::RequestExit(false);return false;
 }
 bool StablePose(JObject* Out=nullptr) {
  if(Forest && !ForestFocusHeld())return false;
  if(!Need(Hero.IsValid() && Hero->Figure,TEXT("actual main hero lost")))return false;
  double ErrorCm=0;auto J=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> A;FBox Bounds(ForceInit);
  for(int32 I=0;I<Parts.Num();++I){auto* P=Parts[I].Get();if(!Need(P && P->IsRegistered(),TEXT("actual hero part lost")))return false;
   const auto T=P->GetComponentTransform();const auto& B=Reference[I];const double E=FVector::Dist(T.GetLocation(),B.GetLocation())+T.GetRotation().AngularDistance(B.GetRotation())*100+FVector::Dist(T.GetScale3D(),B.GetScale3D())*100;ErrorCm=FMath::Max(ErrorCm,E);
   auto R=Transform(T);R->SetNumberField(TEXT("reference_error_cm"),E);R->SetStringField(TEXT("component"),P->GetPathName());R->SetNumberField(TEXT("object_id"),P->GetUniqueID());R->SetStringField(TEXT("mesh"),GetPathNameSafe(P->GetStaticMesh()));R->SetBoolField(TEXT("visible"),P->IsVisible());R->SetBoolField(TEXT("hidden"),P->bHiddenInGame);Vec(*R,TEXT("bounds_min"),P->Bounds.GetBox().Min);Vec(*R,TEXT("bounds_max"),P->Bounds.GetBox().Max);R->SetBoolField(TEXT("cast_shadow"),P->CastShadow);R->SetBoolField(TEXT("cast_hidden_shadow"),P->bCastHiddenShadow);R->SetBoolField(TEXT("ray_tracing_visible"),P->bVisibleInRayTracing);A.Add(MakeShared<FJsonValueObject>(R));
   if(P->IsVisible() && !P->bHiddenInGame)Bounds+=P->Bounds.GetBox();
  }
  const double Clock=FMath::Abs(Hero->Figure->ClipTime()-ClipTime);const bool SameClip=Hero->Figure->CurrentClip()==Clip && FMath::IsNearlyEqual(Hero->Figure->ClipRate(),ClipRate,.0001f);
  J->SetNumberField(TEXT("pose_error_cm"),ErrorCm);J->SetNumberField(TEXT("clock_error"),Clock);J->SetBoolField(TEXT("same_clip_rate"),SameClip);J->SetStringField(TEXT("clip"),Hero->Figure->CurrentClip());J->SetNumberField(TEXT("clip_time"),Hero->Figure->ClipTime());J->SetNumberField(TEXT("clip_rate"),Hero->Figure->ClipRate());J->SetArrayField(TEXT("parts"),A);J->SetObjectField(TEXT("actor"),Transform(Hero->GetActorTransform()));J->SetNumberField(TEXT("hero_object_id"),Hero->GetUniqueID());J->SetBoolField(TEXT("player"),Hero->bPlayerUnit);J->SetBoolField(TEXT("fogged"),Hero->bFogged);J->SetBoolField(TEXT("script_hidden"),Hero->bScriptHidden);J->SetBoolField(TEXT("hidden"),Hero->IsHidden());
  // Read material state only when an actual pose snapshot is requested,
  // not on each ordinary held-pose/timing verification tick.
  if(Out){
  // Read the logical reasons separately from actual bound-material emission.
  J->SetBoolField(TEXT("figure_highlight_requested"),Hero->Figure->IsLit());
  J->SetBoolField(TEXT("figure_selected_reason"),Hero->Figure->LitBy(UEIFigureComponent::LitSelected));
  J->SetBoolField(TEXT("figure_quest_reason"),Hero->Figure->LitBy(UEIFigureComponent::LitQuest));
  J->SetNumberField(TEXT("figure_emissive_lit_parts"),Hero->Figure->LitParts());
  J->SetBoolField(TEXT("figure_emissive_detailed_head_lit"),Hero->Figure->DetailedHeadLit());
  }
  FCollisionQueryParams Q(SCENE_QUERY_STAT(EIPTVisualFloor),true);Q.AddIgnoredActor(Hero.Get());FHitResult Floor;const FVector Nav=Hero->GetNavAgentLocation();const bool FloorHit=World->LineTraceSingleByChannel(Floor,Nav+FVector(0,0,100),Nav-FVector(0,0,500),ECC_Visibility,Q);J->SetBoolField(TEXT("actor_floor_hit"),FloorHit);if(FloorHit){Vec(*J,TEXT("actor_floor_point"),Floor.ImpactPoint);Vec(*J,TEXT("actor_floor_normal"),Floor.ImpactNormal);J->SetStringField(TEXT("actor_floor_component"),GetPathNameSafe(Floor.GetComponent()));}
  Vec(*J,TEXT("body_min"),Bounds.Min);Vec(*J,TEXT("body_max"),Bounds.Max);Vec(*J,TEXT("nav_location"),Hero->GetNavAgentLocation());
  const bool Stable=ErrorCm<=.01 && Clock<=.0001 && SameClip && Hero->GetActorTransform().Equals(HeroAt,.0001);
  if(!Stable){
   J->SetObjectField(TEXT("expected_actor"),Transform(HeroAt));J->SetStringField(TEXT("expected_clip"),Clip);J->SetNumberField(TEXT("expected_clip_time"),ClipTime);J->SetNumberField(TEXT("expected_clip_rate"),ClipRate);J->SetNumberField(TEXT("failed_at_wall_s"),FPlatformTime::Seconds());J->SetNumberField(TEXT("failed_frame"),double(GFrameCounter));J->SetNumberField(TEXT("visual_phase"),Phase);
   J->SetBoolField(TEXT("actor_tick_enabled"),Hero->IsActorTickEnabled());J->SetBoolField(TEXT("figure_tick_enabled"),Hero->Figure->IsComponentTickEnabled());J->SetBoolField(TEXT("controller_tick_enabled"),HeroController.IsValid() && HeroController->IsActorTickEnabled());
   auto Movement=MakeShared<FJsonObject>();auto* Move=Hero->GetCharacterMovement();Movement->SetBoolField(TEXT("available"),Move!=nullptr);if(Move){Movement->SetBoolField(TEXT("tick_enabled"),Move->IsComponentTickEnabled());Movement->SetBoolField(TEXT("tick_before_hold"),MovementTick);Movement->SetNumberField(TEXT("mode"),int32(Move->MovementMode));Vec(*Movement,TEXT("velocity"),Move->Velocity);Movement->SetBoolField(TEXT("just_teleported"),Move->bJustTeleported);Movement->SetNumberField(TEXT("current_floor_distance_cm"),Move->CurrentFloor.FloorDist);}J->SetObjectField(TEXT("movement_component"),Movement);
   for(int32 I=0;I<A.Num();++I)A[I]->AsObject()->SetObjectField(TEXT("reference_transform"),Transform(Reference[I]));
   Result->SetObjectField(TEXT("failed_pose_check"),J);
  }
  if(Out)*Out=J;return Need(Stable,TEXT("actual hero pose/clock/actor changed during controlled still"));
 }
 void Diagnostics(FJsonObject& J,const FString& Name){
  EIRenderLighting::Fields(J);EIPTPresets::Fields(World.Get(),J);EIGraphicsSettings::Fields(World.Get(),J);EISceneLightDiagnostics::Fields(World.Get(),J);EIPTGrassMaterialDiagnostics::Append(World.Get(),J);
  auto Assets=VisualAssets(Name);J.SetObjectField(TEXT("asset_readiness"),Assets);
  TArray<TSharedPtr<FJsonValue>> Grass;for(TActorIterator<AEIGrass> It(World.Get());It;++It){auto R=MakeShared<FJsonObject>();It->GraphicsFields(*R);Grass.Add(MakeShared<FJsonValueObject>(R));}J.SetArrayField(TEXT("grass_geometry"),Grass);
  if(auto* Clock=UEIScriptSubsystem::Get(World.Get())){J.SetNumberField(TEXT("world_hour"),Clock->WorldHour);J.SetBoolField(TEXT("world_time_fixed"),Clock->bTimeFixed);}
  if(auto* D=UEIDaylightSubsystem::Get(World.Get())){J.SetNumberField(TEXT("daylight_hour"),D->ShownHour);J.SetNumberField(TEXT("sky_captures"),D->SkyCaptures);J.SetNumberField(TEXT("sky_light_scale"),D->SkyLightScale);}
  J.SetStringField(TEXT("rhi"),GDynamicRHI?GDynamicRHI->GetName():TEXT("none"));J.SetStringField(TEXT("adapter"),GRHIAdapterName);
  TArray<TSharedPtr<FJsonValue>> CVars;for(const TCHAR* N:{TEXT("r.SampledLighting.Direct"),TEXT("r.SampledLighting.Indirect"),TEXT("r.SampledLighting.Indirect.Mode"),TEXT("r.Shadow.Virtual.Enable"),TEXT("r.RayTracing.Shadows"),TEXT("r.ContactShadows"),TEXT("r.ScreenPercentage"),TEXT("ei.FigureHiddenHierarchy")})if(auto* C=IConsoleManager::Get().FindConsoleVariable(N)){auto R=MakeShared<FJsonObject>();R->SetStringField(TEXT("name"),N);R->SetStringField(TEXT("value"),C->GetString());R->SetNumberField(TEXT("flags"),uint32(C->GetFlags()));CVars.Add(MakeShared<FJsonValueObject>(R));}J.SetArrayField(TEXT("observed_cvars"),CVars);
 }
 bool Capture(const TCHAR* Name,bool Settled=false) {
  if(!Need(!Pending && !FScreenshotRequest::IsScreenshotRequested(),TEXT("another screenshot owns current frame")))return false;
  JObject Pose=MakeShared<FJsonObject>();if(!StablePose(&Pose))return false;
  const FVisualView V=ReadView();if(Debug && !DebugView(V)){Result->SetObjectField(TEXT("debug_last_unqualified_view"),ViewJson(V));Result->SetNumberField(TEXT("debug_last_unqualified_index"),DebugIndex);return false;}if(!Need(V.Sequence>LastShotSequence && V.Rect.Width()>0 && V.Rect.Height()>0,TEXT("actual render-view observation missing")))return false;
  if(SimABA && !Need(SimExpected(),TEXT("simulation changed before request")))return false;
  RequestAssets=VisualAssets(FString(Name)+TEXT("-request"));const double RequestWall=RequestAssets->GetNumberField(TEXT("wall_s"));
  if(Settled){Hold.observe(RequestWall,CpuQueues(*RequestAssets));if(!Hold.ready(RequestWall))return false;}
  RequestHold=HoldJson(Hold,RequestWall);PendingSettled=Settled;PendingAssetActivity=false;
  PendingName=Name;PendingFile=FPaths::ChangeExtension(Output,TEXT(""))+TEXT(".")+Name+FString::Printf(TEXT(".attempt-%d.png"),AttemptCount++);Pending=true;Processed=false;RequestSequence=V.Sequence;ShotAt=FPlatformTime::Seconds();
  FScreenshotRequest::RequestScreenshot(PendingFile,false,false);return true;
 }
 bool CompleteCapture() {
  if(!Processed)return false;
  JObject Pose=MakeShared<FJsonObject>();if(!StablePose(&Pose))return false;const FVisualView V=ReadView();
  if(Debug && !Need(DebugView(V),TEXT("rendered debug mode/target/shader changed while screenshot pending")))return false;
  if(SimABA && !Need(SimExpected(),TEXT("simulation changed while screenshot pending")))return false;
  if(!Need(V.Sequence>RequestSequence && V.Sequence>LastShotSequence && IFileManager::Get().FileSize(*PendingFile)>32,TEXT("screenshot/render observation not completed")))return false;
  if(!Need(Observer.IsValid() && FVector::Dist(V.Eye,Observer->GetActorLocation())<.01,TEXT("rendered eye does not match owned camera")))return false;
  auto J=MakeShared<FJsonObject>();J->SetStringField(TEXT("name"),PendingName);J->SetStringField(TEXT("png"),PendingFile);J->SetNumberField(TEXT("request_wall_s"),ShotAt);J->SetNumberField(TEXT("complete_wall_s"),FPlatformTime::Seconds());J->SetNumberField(TEXT("seconds_since_view_or_visibility_change"),ShotAt-PhaseAt);J->SetObjectField(TEXT("pose"),Pose);J->SetObjectField(TEXT("final_view"),ViewJson(V));J->SetObjectField(TEXT("camera_actor"),Transform(Observer->GetActorTransform()));J->SetNumberField(TEXT("camera_fov_horizontal"),Observer->GetCameraComponent()->FieldOfView);Diagnostics(*J,PendingName);
  if(SimABA)J->SetObjectField(TEXT("grass_simulation"),SimulationJson());
  if(Debug){auto D=MakeShared<FJsonObject>();if(Result->HasTypedField<EJson::Object>(TEXT("debug_mode_readiness")))D->SetObjectField(TEXT("readiness"),Result->GetObjectField(TEXT("debug_mode_readiness")));D->SetNumberField(TEXT("index"),DebugIndex);D->SetBoolField(TEXT("command_accepted"),CommandAccepted);D->SetBoolField(TEXT("material_available"),DebugMaterialReady);D->SetBoolField(TEXT("state_restored"),DebugRestored);D->SetStringField(TEXT("buffer_cvar"),IConsoleManager::Get().FindConsoleVariable(TEXT("r.BufferVisualizationTarget"))->GetString());D->SetStringField(TEXT("rt_cvar"),IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Visualize"))->GetString());J->SetObjectField(TEXT("material_debug"),D);}
  const auto CompletionAssets=J->GetObjectField(TEXT("asset_readiness"));const auto CompletionQueues=CpuQueues(*CompletionAssets);const double CompletionWall=CompletionAssets->GetNumberField(TEXT("wall_s"));
  if(PendingSettled){Hold.observe(CompletionWall,CompletionQueues);PendingAssetActivity|=!ei::visual_settle::idleCPU(CompletionQueues);}
  auto Gate=MakeShared<FJsonObject>();Gate->SetNumberField(TEXT("schema"),1);Gate->SetBoolField(TEXT("required"),PendingSettled);Gate->SetObjectField(TEXT("request"),RequestHold);Gate->SetObjectField(TEXT("completion"),HoldJson(Hold,CompletionWall));Gate->SetObjectField(TEXT("request_assets"),RequestAssets);Gate->SetBoolField(TEXT("asset_activity_during_pending"),PendingAssetActivity);
  const bool Accepted=!PendingSettled || (!PendingAssetActivity && RequestHold->GetBoolField(TEXT("ready")) && Hold.ready(CompletionWall) && ei::visual_settle::idleCPU(CompletionQueues));Gate->SetBoolField(TEXT("valid"),PendingSettled && Accepted);J->SetObjectField(TEXT("settled_phase_gate"),Gate);J->SetStringField(TEXT("settled_qualification"),!PendingSettled?TEXT("not_requested_immediate_control"):Accepted?TEXT("observed_cpu_queue_hold_only"):TEXT("REJECTED_asset_activity_retained_counterexample"));
  Attempts.Add(MakeShared<FJsonValueObject>(J));Result->SetArrayField(TEXT("capture_attempts"),Attempts);Pending=false;Processed=false;
  if(!Accepted){Hold.rearm(CompletionWall);Write();return false;}
  Captures.Add(MakeShared<FJsonValueObject>(J));LastShotSequence=V.Sequence;Result->SetArrayField(TEXT("captures"),Captures);Write();return true;
 }
 bool CloseCamera() {
  FBox B(ForceInit);for(auto W:Parts)if(auto* P=W.Get();P && P->IsVisible() && !P->bHiddenInGame)B+=P->Bounds.GetBox();if(!Need(B.IsValid!=0,TEXT("actual hero bounds invalid")))return false;
  FCollisionQueryParams Q(SCENE_QUERY_STAT(EIPTVisualCamera),true);Q.AddIgnoredActor(Hero.Get());Q.AddIgnoredActor(Observer.Get());const FVector Aim=B.GetCenter();
  for(int32 I=0;I<16;++I){const float Angle=UE_TWO_PI*(I%8)/8;const FVector Eye=Aim+FVector(FMath::Cos(Angle)*500,FMath::Sin(Angle)*500,I<8?120:240);
   bool Clear=true;FHitResult Hit;for(const FVector& P:{Aim,FVector(Aim.X,Aim.Y,B.Min.Z+5),FVector(Aim.X,Aim.Y,B.Max.Z-5)})Clear&=!World->LineTraceSingleByChannel(Hit,Eye,P,ECC_Visibility,Q);
   if(!Clear)continue;if(Forest && !ForestBackdrop(Eye,Aim))continue;FMinimalViewInfo V=NormalView;V.Location=Eye;V.Rotation=(Aim-Eye).Rotation();V.FOV=60;const FIntRect Rect(0,0,1920,1080);const FMatrix Rotation=FInverseRotationMatrix(V.Rotation)*FMatrix(FPlane(0,0,1,0),FPlane(1,0,0,0),FPlane(0,1,0,0),FPlane(0,0,0,1));const FMatrix VP=FTranslationMatrix(-Eye)*Rotation*V.CalculateProjectionMatrix();
   bool Framed=true;FVector2D Lo(1.e9,1.e9),Hi(-1.e9,-1.e9);for(int32 C=0;C<8;++C){FVector2D Screen;const FVector P((C&1)?B.Max.X:B.Min.X,(C&2)?B.Max.Y:B.Min.Y,(C&4)?B.Max.Z:B.Min.Z);Framed&=FSceneView::ProjectWorldToScreen(P,Rect,VP,Screen);Lo.X=FMath::Min(Lo.X,Screen.X);Lo.Y=FMath::Min(Lo.Y,Screen.Y);Hi.X=FMath::Max(Hi.X,Screen.X);Hi.Y=FMath::Max(Hi.Y,Screen.Y);}
   if(!Framed || Lo.X<1920*.18 || Hi.X>1920*.82 || Lo.Y<1080*.15 || Hi.Y>1080*.85 || Hi.Y-Lo.Y<1080*.2)continue;
   Observer->SetActorLocationAndRotation(Eye,V.Rotation);Observer->GetCameraComponent()->SetFieldOfView(60);Result->SetNumberField(TEXT("close_candidate"),I);return true;
  }
  return Need(false,TEXT("no unobscured close camera around actual unmoved hero"));
 }
 bool Tick() {
  const double Now=FPlatformTime::Seconds();if(!Error.IsEmpty())return Finish();
  if(!Need(World.IsValid() && !World->bIsTearingDown,TEXT("visual fixture world retired")))return Finish();
  if(Now-Start>180){Error=TEXT("bounded visual fixture timeout");return Finish();}
  if(Phase==0){
   auto* U=AEIPlayGameMode::MainHero(World.Get());auto* C=World->GetFirstPlayerController();
   if(!U || !U->Figure || !C || !C->PlayerCameraManager || Now-Start<Warmup)return true;
   auto A=VisualAssets(TEXT("startup"));if(!A->GetBoolField(TEXT("observed_queues_idle"))){StableSince=-1;return true;}if(StableSince<0)StableSince=Now;if(Now-StableSince<2)return true;
   if(!Need(U->bPlayerUnit && !U->IsHidden() && !U->bFogged && !U->bScriptHidden,TEXT("normal real main hero is not naturally visible")))return Finish();
   Hero=U;PC=C;OriginalTarget=C->GetViewTarget();NormalView=C->PlayerCameraManager->GetCameraCacheView();HeroAt=U->GetActorTransform();OriginalHidden=U->IsHidden();HeroController=U->GetController();ActorTick=U->IsActorTickEnabled();FigureTick=U->Figure->IsComponentTickEnabled();MovementTick=U->GetCharacterMovement()->IsComponentTickEnabled();ControllerTick=HeroController.IsValid() && HeroController->IsActorTickEnabled();
   Clip=U->Figure->CurrentClip();ClipTime=U->Figure->ClipTime();ClipRate=U->Figure->ClipRate();TInlineComponentArray<UStaticMeshComponent*> Owned(U);for(auto* P:Owned)if(P && P->IsRegistered() && P->GetStaticMesh()){Parts.Add(P);Reference.Add(P->GetComponentTransform());}
   if(!Need(Parts.Num()>0,TEXT("real hero has no registered mesh parts")))return Finish();
   U->SetActorTickEnabled(false);U->Figure->SetComponentTickEnabled(false);U->GetCharacterMovement()->SetComponentTickEnabled(false);if(HeroController.IsValid())HeroController->SetActorTickEnabled(false);Frozen=true;
   if(Forest && !PlaceForest())return Finish();
   Observer=World->SpawnActor<ACameraActor>(NormalView.Location,NormalView.Rotation);if(!Need(Observer.IsValid(),TEXT("observer camera allocation failed")))return Finish();
   auto* Camera=Observer->GetCameraComponent();Camera->SetFieldOfView(NormalView.FOV);Camera->SetAspectRatio(NormalView.AspectRatio);Camera->bConstrainAspectRatio=NormalView.bConstrainAspectRatio;Camera->PostProcessSettings=NormalView.PostProcessSettings;Camera->PostProcessBlendWeight=NormalView.PostProcessBlendWeight;if(!ApplySoftGrade())return Finish();C->SetViewTarget(Observer.Get());
   if(Timing){Mailbox->TimingEnabled=true;Mailbox->TimingBuffer=MakeUnique<ei::still_timing::Buffer<>>();}
   Extension=FSceneViewExtensions::NewExtension<FVisualExtension>(World->Scene,Mailbox,Debug||SimABA||Timing||Forest||SoftGrade);TWeakPtr<FVisualState> Weak=AsShared();
   if(!Timing)ScreenshotHandle=FScreenshotRequest::OnScreenshotRequestProcessed().AddLambda([Weak](){if(auto S=Weak.Pin();S && S->Pending)S->Processed=true;});
   Result->SetNumberField(TEXT("schema"),1);Result->SetStringField(TEXT("scope"),Forest?TEXT("single_actual_hero_forest_still"):TEXT("single_actual_hero_controlled_still"));Result->SetNumberField(TEXT("spawned_unit_twins"),0);Result->SetBoolField(TEXT("hero_transform_writes"),Forest);Result->SetBoolField(TEXT("pose_replay_or_evaluation_requested"),false);Result->SetBoolField(TEXT("linear_hdr_observed"),false);Result->SetBoolField(TEXT("performance_acceptance"),false);Result->SetNumberField(TEXT("warmup_seconds"),Warmup);Result->SetBoolField(TEXT("normal_ai_enabled"),!FParse::Param(FCommandLine::Get(),TEXT("EINoAI")));Result->SetBoolField(TEXT("normal_scripts_enabled"),!FParse::Param(FCommandLine::Get(),TEXT("EINoScripts")));Result->SetBoolField(TEXT("normal_unit_fog_enabled"),!FParse::Param(FCommandLine::Get(),TEXT("EINoUnitFog")));Result->SetBoolField(TEXT("normal_grass_enabled"),!FParse::Param(FCommandLine::Get(),TEXT("EINoGrass")));Result->SetObjectField(TEXT("original_hero_actor"),Transform(HeroAt));Result->SetNumberField(TEXT("hero_object_id"),U->GetUniqueID());Result->SetStringField(TEXT("hero_template"),U->SpawnRecord.Template);Result->SetStringField(TEXT("hero_texture"),U->SpawnRecord.Texture);
   if(SimABA && !SimulationMode(0))return Finish();
   Phase=1;PhaseAt=Now;Hold=ei::visual_settle::Hold(Warmup);return true;
  }
  if(Timing)return TimingTick(Now);
  if(!StablePose())return Finish();
  if(SimABA && !Need(SimExpected(),TEXT("simulation CVar/flags changed during held phase")))return Finish();
  if(Phase==1 || Phase==4 || Phase==7 || Phase==9 || (Pending && PendingSettled)){const auto Q=EIAssetReadiness::Observe().Queues;Hold.observe(Now,Q);if(Pending && PendingSettled && !ei::visual_settle::idleCPU(Q))PendingAssetActivity=true;}
  if(Pending){if(Now-ShotAt>20){Error=TEXT("screenshot callback deadline");return Finish();}if(!CompleteCapture()){if(!Error.IsEmpty())return Finish();return true;}++Phase;PhaseAt=Now;if(Phase==4)Hold=ei::visual_settle::Hold(Warmup);return true;}
  if(Phase==1){if(!Hold.ready(Now))return true;if(!Capture(SimABA?TEXT("sim-a-before-settled"):TEXT("normal-settled"),true) && !Error.IsEmpty())return Finish();return true;}
  if(SimABA && Phase==2){if(!SimulationMode(1))return Finish();Phase=9;PhaseAt=Now;Hold=ei::visual_settle::Hold(Warmup);return true;}
  if(SimABA && Phase==9){if(!Hold.ready(Now))return true;if(!Capture(SimIndex==1?TEXT("sim-b-eight-settled"):TEXT("sim-a-restored-settled"),true) && !Error.IsEmpty())return Finish();return true;}
  if(SimABA && Phase==10){if(SimIndex==2){Need(Captures.Num()==3 && SimRestored,TEXT("incomplete actual simulation ABA"));return Finish();}if(!SimulationMode(2))return Finish();Phase=9;PhaseAt=Now;Hold=ei::visual_settle::Hold(Warmup);return true;}
  if(Debug && Phase==2){if(!DebugMode(0))return Finish();Phase=7;PhaseAt=Now;Hold=ei::visual_settle::Hold(Warmup);return true;}
  if(Debug && Phase==7){if(!ObserveDebugMaterial() || !Hold.ready(Now))return true;const TCHAR* Names[]={TEXT("raster-basecolor-settled"),TEXT("raster-worldnormal-settled"),TEXT("rt-basecolor-settled"),TEXT("rt-worldnormal-settled"),TEXT("normal-restored-settled")};if(!Capture(Names[DebugIndex],true) && !Error.IsEmpty())return Finish();return true;}
  if(Debug && Phase==8){if(DebugIndex==4){Need(Captures.Num()==6 && DebugRestored,TEXT("incomplete material debug/restore sequence"));return Finish();}if(!DebugMode(DebugIndex+1))return Finish();Phase=7;PhaseAt=Now;Hold=ei::visual_settle::Hold(Warmup);return true;}
  if(Phase==2){if(!CloseCamera())return Finish();PhaseAt=Now;Phase=3;return true;}
  if(Phase==3){if(!Capture(TEXT("close-immediate")))return Finish();return true;}
  if(Phase==4){if(!Hold.ready(Now))return true;if(!Capture(TEXT("close-settled"),true) && !Error.IsEmpty())return Finish();return true;}
  if(Phase==5){Need(Captures.Num()==3,TEXT("incomplete actual visual sequence"));return Finish();}
  Error=TEXT("invalid visual fixture phase");return Finish();
 }
};
}
void EIPTVisualSmoke::Start(UWorld* World) {
 FString Output;if(!FParse::Value(FCommandLine::Get(),TEXT("EIPTVisualProbe="),Output) || Output.IsEmpty())return;
 auto State=MakeShared<FVisualState>();State->World=World;State->Output=Output;State->SoftGrade=FParse::Param(FCommandLine::Get(),TEXT("EIPTSoftGrade"));State->Result->SetBoolField(TEXT("soft_grade_requested"),State->SoftGrade);FString ToeValue;State->SoftToeRequested=FParse::Value(FCommandLine::Get(),TEXT("EIPTSoftGradeToe="),ToeValue);if(State->SoftToeRequested){State->Result->SetBoolField(TEXT("soft_grade_toe_requested"),true);State->Need(State->SoftGrade && LexTryParseString(State->SoftToeTarget,*ToeValue) && FMath::IsFinite(State->SoftToeTarget) && State->SoftToeTarget>=0.f && State->SoftToeTarget<=1.f,TEXT("soft grade toe requires grade flag and finite value in [0,1]"));State->Result->SetNumberField(TEXT("soft_grade_toe"),State->SoftToeTarget);}State->Timing=FParse::Param(FCommandLine::Get(),TEXT("EIPTStillTiming"));State->Forest=FParse::Param(FCommandLine::Get(),TEXT("EIPTForestStill"));State->Result->SetBoolField(TEXT("forest_still_requested"),State->Forest);State->SimABA=FParse::Param(FCommandLine::Get(),TEXT("EIPTGrassSimulationABA"));State->Result->SetBoolField(TEXT("grass_simulation_aba_requested"),State->SimABA);State->Debug=FParse::Param(FCommandLine::Get(),TEXT("EIPTMaterialDebug"));State->Result->SetBoolField(TEXT("material_debug_requested"),State->Debug);State->Need(!State->Forest || !(State->Debug || State->SimABA || State->Timing),TEXT("forest still is exclusive with material/simulation/timing diagnostics"));State->Need(!(State->Debug && State->SimABA),TEXT("material debug and simulation ABA are exclusive"));State->Need(!(State->Timing && (State->Debug || State->SimABA)),TEXT("still timing excludes material debug and simulation ABA"));State->Need(!State->SoftGrade || !(State->Debug || State->SimABA || State->Timing),TEXT("soft grade is beauty-only, exclusive with debug/simulation/timing"));State->Result->SetStringField(TEXT("status"),TEXT("running"));State->Write();
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float){return State->Tick();}));
}
