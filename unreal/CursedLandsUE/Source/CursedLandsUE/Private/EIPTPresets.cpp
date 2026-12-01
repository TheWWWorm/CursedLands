#include "EIPTPresets.h"
#include "EIOptions.h"
#include "EIRenderLighting.h"
#include "EIGraphicsSettings.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "RHI.h"
#include "Misc/CommandLine.h"
#include "EIPTFrameTarget.h"
#include "Misc/Parse.h"

namespace EIPTPresets {
namespace detail {
using ei::path_presets::State;
// Index 5 switches the renderer; 6 (pt_sharc) and 7 (pt_refraction) follow the tuning rows.
const std::array<const char*,8> Names{
 "r.SampledLighting.Indirect.Mode","r.SampledLighting.Indirect.MaxBounces",
 "r.SampledLighting.AccumulationMode","r.SampledLighting.Direct","r.SampledLighting.Indirect.QuarterRes","r.SampledLighting.Indirect",
 "r.SampledLighting.Indirect.MultiBounceWithLumen","r.RayTracing.Translucency"};
TOptional<std::vector<std::pair<std::string,State>>> RawBeforePreset;
bool ProgressiveView(UWorld* World){return World && World->GetGameViewport() && World->GetGameViewport()->EngineShowFlags.PathTracing && EIGraphicsSettings::RayTracedOcclusion(World);}
IConsoleVariable* Variable(const std::string& Name) {
 auto* Value=IConsoleManager::Get().FindConsoleVariable(UTF8_TO_TCHAR(Name.c_str()));
 return Value && !Value->TestFlags(ECVF_Unregistered) && !Value->TestFlags(ECVF_CreatedFromIni)?Value:nullptr;
}
struct FConsole {
 bool read(const std::string& Name,State& Out) {
  if(const auto* Value=Variable(Name)){Out={Value->GetInt(),uint32(Value->GetFlags())};return true;}return false;
 }
 bool writable(State Value)const {
  return !(Value.flags&uint32(ECVF_ReadOnly)) && (Value.flags&uint32(ECVF_SetByMask))<=uint32(ECVF_SetByGameSetting);
 }
 bool write(const std::string& Name,int Value) {
  State Current;if(!read(Name,Current) || !writable(Current))return false;
  auto* Var=Variable(Name);if(!Var)return false;Var->Set(Value,ECVF_SetByGameSetting);
  State Actual;return read(Name,Actual) && Actual.value==Value && (Actual.flags&uint32(ECVF_SetByMask))==uint32(ECVF_SetByGameSetting);
 }
 bool restore(const std::string& Name,State Previous) {
  State Current;if(!read(Name,Current))return false;if(Current==Previous)return true;
  const uint32 PriorityMask=uint32(ECVF_SetByMask);
  if(!writable(Current) || (Current.flags&~PriorityMask)!=(Previous.flags&~PriorityMask))return false;
  auto* Var=Variable(Name);if(!Var)return false;
  // Only the owned priority bits are lowered; do not remove unrelated flags.
  Var->ClearFlags(ECVF_SetByMask);Var->Set(Previous.value,EConsoleVariableFlags(Previous.flags&PriorityMask));
  State Actual;return read(Name,Actual) && Actual==Previous;
 }
};
}
bool OwnsSaved(){return EIOptions::IsSet("pt_mode");}
bool SavedOff(){return OwnsSaved() && DisplayValue()==ei::path_presets::Off;}

static bool PresetActive()
{
 return OwnsSaved() && !SavedOff();
}
bool Tuning() {
 static const bool bTuning=FParse::Param(FCommandLine::Get(),TEXT("EIPtTuning")) || FString(FCommandLine::Get()).Contains(TEXT("--ei-pt-tuning"));
 return bTuning;
}
FTuning SavedTuning(){return {EIOptions::Get("pt_accumulation"),EIOptions::Get("pt_restir"),EIOptions::Get("pt_sharc"),EIOptions::Get("pt_refraction")};}

int32 DisplayValue(){return OwnsSaved()?ei::path_presets::mode(EIOptions::Get("pt_mode")):EIRenderLighting::EffectiveMode()>=2?-1:0;}
const TCHAR* Help(){return TEXT("Performance traces one indirect light bounce at quarter resolution; Balanced traces two; Quality traces four and uses RTXDI direct-light sampling. These presets use responsive path tracing. Water, refraction, denoising and Screen upscaling settings keep their current behavior. Changes apply with the check mark.");}
const TCHAR* CapabilityBlock(UWorld* World) {
 if(detail::ProgressiveView(World))return TEXT("The current renderer uses progressive path tracing. Responsive presets are unavailable in this view.");
 if(!EIRenderLighting::Supported())return TEXT("Path-tracing presets require the NvRTX build and a supported ray-tracing GPU.");
 for(const auto* Name:detail::Names)if(!detail::Variable(Name))return TEXT("The current renderer does not provide the controls required by these path-tracing presets.");
 return nullptr;
}
const TCHAR* SelectionBlock(UWorld* World) {
 if(EIRenderLighting::CommandLineOwnsMode())return TEXT("A launch option controls path tracing for this session.");
 if(detail::ProgressiveView(World))return TEXT("The current renderer uses progressive path tracing. Responsive presets are unavailable in this view.");
 // Off remains a valid persistent choice on stock/unsupported hardware. No
 // missing sampled-lighting cvars are queried or fabricated in that case.
 if(!EIRenderLighting::Supported())return nullptr;
 if(const TCHAR* Reason=CapabilityBlock(World))return Reason;
 detail::FConsole Console;
 for(const auto* Name:detail::Names){detail::State Current;if(!Console.read(Name,Current) || !Console.writable(Current))return TEXT("A renderer override controls path tracing for this session.");}
 return nullptr;
}
const TCHAR* LegacyBlock(bool PendingEdit) {
 return PresetActive() || PendingEdit?TEXT("The path-tracing preset controls lighting. Lighting on the Graphics page chooses it."):nullptr;
}
bool FChange::Apply(int32 Stored,UWorld* InWorld,FString& Error,const FTuning* Tuned) {
 using namespace ei::path_presets;
 World=InWorld;bPrepared=false;bActive=mode(Stored)!=Off;Raw.clear();
 if(const TCHAR* Reason=SelectionBlock(InWorld)){Error=Reason;return false;}
 if(bActive)if(const TCHAR* Reason=CapabilityBlock(InWorld)){Error=Reason;return false;}
 if(!EIRenderLighting::Supported()){bPrepared=true;return true;} // explicit Off, no renderer mutation
 detail::FConsole Console;
 for(const auto* Name:detail::Names){State Current;if(!Console.read(Name,Current) || !Console.writable(Current)){Error=TEXT("A renderer override controls path tracing for this session.");return false;}Raw.emplace_back(Name,Current);}
 std::vector<Request> Desired;
 if(bActive){
  // PathTraceSettings.value: under tuning the saved rows replace the preset's accumulation and RTXDI.
  const bool bTuned=Tuned && Tuning();
  const auto& Retained=detail::RawBeforePreset.IsSet()?detail::RawBeforePreset.GetValue():Raw;
  const int Accumulated=tuned(accumulation(Stored,0),bTuned?Tuned->Accumulation:0,bTuned);
  Desired={{detail::Names[0],3},{detail::Names[1],nativeSurfaceLimit(Stored)},
   {detail::Names[2],Accumulated},
   {detail::Names[3],tuned(directLighting(Stored,0),bTuned?Tuned->Restir:0,bTuned)},
   {detail::Names[4],quarterResolution(Stored)},{detail::Names[5],1},
   {detail::Names[6],sharcLastBounce(Stored,Accumulated,bTuned,bTuned?Tuned->Sharc:0,Retained[6].second.value)},
   {detail::Names[7],refraction(Stored,bTuned,bTuned?Tuned->Refraction:0,Retained[7].second.value)}};
 }else{
  const auto& Restore=detail::RawBeforePreset.IsSet()?detail::RawBeforePreset.GetValue():Raw;
  for(size_t Index=0;Index<Restore.size();++Index)
   if(Index==5)Desired.push_back({detail::Names[5],0});
   else Desired.push_back({Restore[Index].first,Restore[Index].second.value,Restore[Index].second.flags});
 }
 const auto Outcome=Changes.apply(Console,Desired);
 if(Outcome!=Result::Applied){Error=Outcome==Result::RollbackIncomplete?TEXT("Renderer settings changed elsewhere. Close options and try again."):TEXT("The renderer rejected the path-tracing preset. Previous settings were restored.");EIGraphicsSettings::RefreshWorld(InWorld);return false;}
 bPrepared=true;EIGraphicsSettings::RefreshWorld(InWorld);return true;
}
bool FChange::Rollback(){detail::FConsole Console;const bool Restored=Changes.rollback(Console);bPrepared=false;EIGraphicsSettings::RefreshWorld(World.Get());return Restored;}
void FChange::Keep()
{
 if(!bPrepared)return;
 if(!bActive)detail::RawBeforePreset.Reset();
 else if(!detail::RawBeforePreset.IsSet())detail::RawBeforePreset=Raw;
 bPrepared=false;
}
bool ApplySaved(UWorld* World) {
 if(!OwnsSaved())return false;
 FChange Change;FString Error;const FTuning Saved=SavedTuning();
 if(Change.Apply(EIOptions::Get("pt_mode"),World,Error,&Saved))Change.Keep();
 else UE_LOG(LogTemp,Warning,TEXT("Saved path-tracing preset unavailable: %s"),*Error);
 return true;
}
void Fields(UWorld* World,FJsonObject& Out) {
 Out.SetNumberField(TEXT("path_preset_priority_mask"),uint32(ECVF_SetByMask));Out.SetNumberField(TEXT("path_preset_game_setting_flag"),uint32(ECVF_SetByGameSetting));
 Out.SetBoolField(TEXT("path_preset_owned"),OwnsSaved());Out.SetNumberField(TEXT("path_preset_saved"),EIOptions::Get("pt_mode"));Out.SetNumberField(TEXT("path_preset_display"),DisplayValue());
 Out.SetBoolField(TEXT("path_preset_supported"),CapabilityBlock(World)==nullptr);Out.SetBoolField(TEXT("path_preset_changeable"),SelectionBlock(World)==nullptr);
 Out.SetNumberField(TEXT("path_preset_algorithm"),EIRenderLighting::EffectiveMode());
 Out.SetBoolField(TEXT("path_preset_tuning"),Tuning());EIPTFrameTarget::Fields(Out);Out.SetNumberField(TEXT("path_tuning_accumulation"),EIOptions::Get("pt_accumulation"));Out.SetNumberField(TEXT("path_tuning_restir"),EIOptions::Get("pt_restir"));Out.SetNumberField(TEXT("path_tuning_sharc"),EIOptions::Get("pt_sharc"));Out.SetNumberField(TEXT("path_tuning_refraction"),EIOptions::Get("pt_refraction"));
 TArray<TSharedPtr<FJsonValue>> Variables;
 if(EIRenderLighting::Supported())for(const auto* Name:detail::Names)if(const auto* Value=detail::Variable(Name)){
  auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("name"),UTF8_TO_TCHAR(Name));Row->SetNumberField(TEXT("value"),Value->GetInt());Row->SetNumberField(TEXT("flags"),uint32(Value->GetFlags()));Variables.Add(MakeShared<FJsonValueObject>(Row));
 }
 Out.SetArrayField(TEXT("path_preset_cvars"),Variables);
}
}
