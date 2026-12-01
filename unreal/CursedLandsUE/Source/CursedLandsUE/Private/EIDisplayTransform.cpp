#include "EIDisplayTransform.h"
#include "EIGameMode.h"
#include "EIMenuGameMode.h"
#include "EIGraphicsSettings.h"
#include "EIRenderLighting.h"
#include "EIFormats_gfx.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"

namespace EIDisplayTransform {
namespace {
const FName OwnerTag(TEXT("EIEnvironmentDisplay"));
bool ActiveTracedOutput(UWorld* World,int32 Mode) {
 const bool Progressive=World && World->GetGameViewport()
  && World->GetGameViewport()->EngineShowFlags.PathTracing && EIGraphicsSettings::RayTracedOcclusion(World);
 return TracedOutput(Mode,Progressive,EIPathTracingRequested());
}
bool KeepEngineCurve() {return FParse::Param(FCommandLine::Get(),TEXT("EIToneCurve"));}
// The remake's curve under real-time path tracing. A project without the asset keeps the engine's.
UMaterialInterface* PathTraceCurve() {
 return LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/EI/M_EIPathTraceTonemap.M_EIPathTraceTonemap"),nullptr,LOAD_NoWarn|LOAD_Quiet);
}
// The existing display owns only these fields while sampled PT is active.
// Weak keys never keep an environment/world alive across travel or shutdown.
struct FGradeState {FVector4 Contrast,Saturation;bool ContrastOverride=false,SaturationOverride=false;float Toe=0;bool ToeOverride=false;};
TMap<TWeakObjectPtr<APostProcessVolume>,FGradeState> SavedGrades;
TSet<TWeakObjectPtr<UWorld>> CurveWorlds;
bool CurveOwned(UWorld* World) {
 for(auto It=CurveWorlds.CreateIterator();It;++It)if(!It->IsValid())It.RemoveCurrent();
 return World && CurveWorlds.Contains(World);
}
void PruneGradeOwners() {
 for(auto It=SavedGrades.CreateIterator();It;++It){const auto* Post=It.Key().Get();if(!Post || !Post->GetWorld() || Post->GetWorld()->bIsTearingDown)It.RemoveCurrent();}
}
void ApplySampledGrade(APostProcessVolume* Post,bool Sampled) {
 const TWeakObjectPtr<APostProcessVolume> Owner(Post);auto& P=Post->Settings;
 if(Sampled){
  if(!SavedGrades.Contains(Owner))SavedGrades.Add(Owner,FGradeState{P.ColorContrast,P.ColorSaturation,bool(P.bOverride_ColorContrast),bool(P.bOverride_ColorSaturation),P.FilmToe,bool(P.bOverride_FilmToe)});
  // Fitted to the remake's path traced shots (black level, mid-tones, highlights, saturation) with the
  // exposure in ei::gfx::displayTransform. The old .90, .90, .40 lifted blacks and flattened the picture.
  P.bOverride_ColorContrast=true;P.ColorContrast=FVector4(1,1,1,1.0);
  P.bOverride_ColorSaturation=true;P.ColorSaturation=FVector4(1,1,1,.74);
  P.bOverride_FilmToe=true;P.FilmToe=.52f;
 }else if(const auto* Saved=SavedGrades.Find(Owner)){
  P.ColorContrast=Saved->Contrast;P.ColorSaturation=Saved->Saturation;
  P.bOverride_ColorContrast=Saved->ContrastOverride;P.bOverride_ColorSaturation=Saved->SaturationOverride;P.FilmToe=Saved->Toe;P.bOverride_FilmToe=Saved->ToeOverride;SavedGrades.Remove(Owner);
 }
}
}
bool SampledGradeMode(int32 EffectiveMode) {return EffectiveMode==2 || EffectiveMode==3;}
bool TracedOutput(int32 EffectiveMode,bool ProgressiveView,bool ProgressiveRequested) {
 return EffectiveMode==2 || EffectiveMode==3 || ProgressiveView || ProgressiveRequested;
}
static void ApplyDisplay(FPostProcessSettings& Settings,const ei::gfx::DisplayTransform& Display,bool KeepCurve) {
 const FPostProcessSettings Defaults;
 const bool Linear=!Display.curve && !KeepCurve;
 Settings.bOverride_ToneCurveAmount=Linear;
 Settings.ToneCurveAmount=Linear?0.f:Defaults.ToneCurveAmount;
 Settings.bOverride_ExpandGamut=Linear;
 Settings.ExpandGamut=Linear?0.f:Defaults.ExpandGamut;
 Settings.bOverride_BlueCorrection=Linear;
 Settings.BlueCorrection=Linear?0.f:Defaults.BlueCorrection;
 Settings.bOverride_AutoExposureBias=true;
 Settings.AutoExposureBias=CalibrationBiasEV-ei::gfx::cameraEV100(
  Defaults.DepthOfFieldFstop,Defaults.CameraShutterSpeed,Defaults.CameraISO)+FMath::Log2(Display.exposure);
}
void Apply(FPostProcessSettings& Settings,bool Traced,bool KeepCurve) {
 ApplyDisplay(Settings,ei::gfx::displayTransform(Traced),KeepCurve);
}
static void ApplyVolume(APostProcessVolume* Post,bool Traced,bool KeepCurve,bool Sampled) {
 if(CurveOwned(Post->GetWorld())){Traced=false;Sampled=false;}
 // AgX in place of the engine's curve and of the grade that stood in for it (saturation .74, toe .52, exposure 1.82).
 UMaterialInterface* Curve=PathTraceCurve();
 if(Sampled && !KeepCurve && Curve){
  ApplyDisplay(Post->Settings,ei::gfx::DisplayTransform{false,ei::gfx::AgXExposure},false);
  Post->Settings.AddBlendable(Curve,1.f);
  ApplySampledGrade(Post,false);
 }else{
  if(Curve)Post->Settings.RemoveBlendable(Curve);
  Apply(Post->Settings,Traced,KeepCurve);
  ApplySampledGrade(Post,Sampled);
 }
 // The signpost scene uses brighter, flatter baked textures than play maps.
 if(Traced && Post->GetWorld()->GetAuthGameMode<AEIMenuGameMode>())
  Post->Settings.AutoExposureBias -= MenuPathTracingExposureEV;
}
void ApplyToOwnedVolumes(UWorld* World,bool Traced,bool KeepCurve,bool Sampled) {
 if(!World || !World->IsGameWorld() || World->bIsTearingDown)return;
 PruneGradeOwners();
 for(TActorIterator<APostProcessVolume> It(World);It;++It)
  if(It->ActorHasTag(OwnerTag))ApplyVolume(*It,Traced,KeepCurve,Sampled);
}
void Initialize(APostProcessVolume* Post) {
 if(!Post)return;
 Post->Tags.AddUnique(OwnerTag);
 PruneGradeOwners();const int32 Mode=EIRenderLighting::EffectiveMode();
 ApplyVolume(Post,ActiveTracedOutput(Post->GetWorld(),Mode),KeepEngineCurve(),SampledGradeMode(Mode));
}
void OwnCurve(UWorld* World) {
 if(!World)return;
 CurveWorlds.Add(World);
 Refresh(World);
}
void Refresh(UWorld* World) {
 if(!World || !World->IsGameWorld() || World->bIsTearingDown)return;
 const int32 Mode=EIRenderLighting::EffectiveMode();
 ApplyToOwnedVolumes(World,ActiveTracedOutput(World,Mode),KeepEngineCurve(),SampledGradeMode(Mode));
}
}
