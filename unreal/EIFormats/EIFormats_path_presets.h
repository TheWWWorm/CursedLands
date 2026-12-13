#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Godot PathTraceSettings: saved IDs stay independent of menu order and of
// NvRTX's algorithm IDs. No capability queries belong in these pure functions.
namespace ei::path_presets {
constexpr int Off=0, Balanced=1, Quality=2, Performance=3;
inline constexpr std::array<int,4> Order{Off,Performance,Balanced,Quality};
inline int mode(int stored) {return stored<0?Off:stored>Performance?Quality:stored;}
// CL-695: legacy ReSTIR GI also has no matching rung on the preset ladder.
inline int displayMode(bool owned, int stored, int effective) {
 return owned ? mode(stored) : effective > 0 ? -1 : Off;
}
inline int continuationBounces(int stored) {constexpr int Bounces[]{0,2,4,1};return Bounces[mode(stored)];}
inline int choiceIndex(int stored) {
 const int normalized=mode(stored);
 for(int index=0;index<int(Order.size());++index)if(Order[size_t(index)]==normalized)return index;
 return 0;
}
inline int choiceValue(int index) {return Order[size_t(std::clamp(index,0,int(Order.size())-1))];}
// Installed NvRTX mode3 starts at surface-vertex depth2, not0. The eye and
// direct lighting are not continuation bounces; see the pinned shader proof.
inline int nativeSurfaceLimit(int stored) {return mode(stored)==Off?0:continuationBounces(stored)+1;}
inline int directLighting(int stored,int retained) {return mode(stored)==Off?retained:int(mode(stored)==Quality);}
// Performance gathers indirect light at quarter resolution: about 4 ms of 18 at
// 1440p, zone19, for a nearly identical image. The other presets keep it full.
inline int quarterResolution(int stored) {return int(mode(stored)==Performance);}
inline int accumulation(int stored,int retained) {return mode(stored)==Off?retained:0;}
inline bool ownsPreset(bool written,bool explicitEdit) {return written || explicitEdit;}
// PathTraceSettings.value under --ei-pt-tuning: a tuning row's saved value replaces what the preset
// derives; without tuning (or with path tracing Off) the preset's own value stands. pt_accumulation
// (AccumulationMode) and pt_restir (RTXDI Direct) map directly. pt_sharc maps to the sampled-lighting
// renderer's own radiance cache for the last bounce (r.SampledLighting.Indirect.MultiBounceWithLumen, the
// Lumen surface cache): like SHaRC it reuses cached indirect light to cut noise and extend bounces, and like
// Godot only with Responsive accumulation. pt_refraction maps to ray-traced translucency with refraction
// (r.RayTracing.Translucency). Without tuning both keep the engine's current value, as the presets' help says.
// pt_denoiser has no counterpart and no row: NvRTX builds NRD without its SH mode (NV_NRD_RELAX_SH=0), so Godot's
// Directional output cannot be produced. The row was shown greyed until it was removed (owner, 2026-11-13).
inline int sharcLastBounce(int stored,int accumulationValue,bool tuning,int saved,int retained) {
 if(mode(stored)==Off || !tuning)return retained;
 return int(accumulationValue==0 && saved>0);
}
inline int refraction(int stored,bool tuning,int saved,int retained) {
 return mode(stored)==Off || !tuning?retained:int(saved>0);
}
inline bool tuningRow(const std::string& name) {return name=="pt_accumulation" || name=="pt_restir" || name=="pt_target_fps" || name=="pt_sharc" || name=="pt_refraction";}
inline int tuned(int derived,int saved,bool tuning) {return tuning?std::clamp(saved,0,1):derived;}
// pt_target_fps (scene_raytrace.gd _budget.configure): Off, 30, 45 or 60 rendered frames a second, only
// under tuning, with path tracing on, Responsive accumulation and no Ray Reconstruction. The port reaches
// it with Unreal's dynamic resolution (65 % to 100 %, as Godot's PT scale), so an upscaler that owns the
// resolution (DLSS, FSR) holds it off too.
inline int targetFps(int saved) {constexpr int Fps[]{0,30,45,60};return Fps[std::clamp(saved,0,3)];}
inline int frameTarget(bool tuning,int stored,int accumulation,bool reconstruction,bool upscaler,int saved) {
 return tuning && mode(stored)!=Off && accumulation==0 && !reconstruction && !upscaler?targetFps(saved):0;
}
constexpr int TargetMinPercent=65, TargetMaxPercent=100;
// scene_raytrace.gd gates its budget on the current path mode: the target runs only while the saved preset owns the
// renderer (no launch option holds it, the renderer can take the preset, no progressive view) and the renderer is
// path tracing responsively now, effective mode 2 or 3 (AUD-ca1cf80: before, saved ownership alone, so a GI
// launch, effective mode 1, got dynamic resolution).
inline bool frameTargetAdmitted(bool presetSaved,bool launchOwns,bool capable,int effectiveMode) {
 return presetSaved && !launchOwns && capable && (effectiveMode==2 || effectiveMode==3);
}

struct State {
 int value=0;
 uint32_t flags=0;
 bool operator==(const State& Other)const{return value==Other.value && flags==Other.flags;}
 bool operator!=(const State& Other)const{return !(*this==Other);}
};
struct Request {std::string name;int value=0;std::optional<uint32_t> restoredFlags;};
enum class Result {Applied,Rejected,RollbackIncomplete};

// Console is supplied by the native adapter: read/writable/write/restore.
// Resolve names afresh. Never retain engine variable pointers across lifetimes.
// A failed write is included in rollback, since a callback may have changed it
// before readback detects rejection. Later higher-priority owners are preserved.
class Transaction {
 std::vector<std::pair<std::string,State>> Before;
 size_t Attempted=0;
public:
 template<class Console> bool rollback(Console& console) {
  bool restored=true;
  while(Attempted>0){--Attempted;const auto& old=Before[Attempted];restored=console.restore(old.first,old.second)&&restored;}
  return restored;
 }
 template<class Console> Result apply(Console& console,const std::vector<Request>& requests) {
  Before.clear();Attempted=0;
  for(const auto& request:requests){State state;if(!console.read(request.name,state) || !console.writable(state))return Result::Rejected;Before.emplace_back(request.name,state);}
  for(size_t index=0;index<requests.size();++index){
   State current;
   if(!console.read(requests[index].name,current) || !(current==Before[index].second))return rollback(console)?Result::Rejected:Result::RollbackIncomplete;
   ++Attempted;
   const auto& request=requests[index];
   const bool changed=request.restoredFlags?console.restore(request.name,{request.value,*request.restoredFlags}):console.write(request.name,request.value);
   if(!changed)return rollback(console)?Result::Rejected:Result::RollbackIncomplete;
  }
  return Result::Applied;
 }
};
}
