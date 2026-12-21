#pragma once
// The cloud choices keep the Godot stored IDs: Off, the moving sheet, volume Low, volume High.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <map>
#include <sstream>
#include <string>
#include <vector>
namespace ei::graphics_options {
inline constexpr std::array<int,4> CloudIds{0,1,2,3};
inline bool cloudModeSupported(int stored) { return stored>=0 && stored<=3; }
inline int cloudChoiceIndex(int stored) {
 for(int i=0;i<int(CloudIds.size());++i)if(CloudIds[i]==stored)return i;
 return 0;
}
inline int cloudChoiceValue(int index) { return CloudIds[std::clamp(index,0,int(CloudIds.size())-1)]; }
inline int effectiveCloudMode(int requested,bool volumeAvailable,bool outdoors,bool forcedOff) {
 if(forcedOff || !outdoors)return 0;
 // The sheet is the sky material's own, and the fallback where a volume cannot draw (clouds.gd mode).
 if(requested==1)return 1;
 return requested==2 || requested==3?(volumeAvailable?requested:1):0;
}
struct CloudSamples { float view,reflection,shadow,shadowReflection; };
inline CloudSamples cloudSamples(int mode) {
 if(mode==2)return {.5f,.25f,.5f,.25f};
 if(mode==3)return {1.f,.5f,1.f,.5f};
 return {0,0,0,0};
}
// gfx.gd apply_env: supplemental AO and ground blobs are not layered over RT GI.
inline bool supplementalOcclusion(bool enabled,bool rayTracedGI) { return enabled && !rayTracedGI; }
}

// TerrainDetails.apply_options: interaction requires the grass blades. The remake's ground cover, which Godot also
// let interact, was removed (CL-571, owner 2026-12-03).
namespace ei::graphics_options {
struct VegetationRequest { bool grass=true,interaction=false; };
struct VegetationLaunch { bool noGrass=false,noInteraction=false,noFar=false; };
struct VegetationState {
 bool grass=true,interaction=false,farField=true;
 bool operator==(const VegetationState& b)const {return grass==b.grass && interaction==b.interaction && farField==b.farField;}
};
inline VegetationState vegetationState(VegetationRequest request,VegetationLaunch launch,bool grassAsset=true) {
 const bool grass=request.grass && !launch.noGrass && grassAsset;
 return {grass,grass && request.interaction && !launch.noInteraction,grass && !launch.noFar};
}
}

// The rows the Options screen offers and what a saved value means in Unreal.
// Stored IDs stay those of game_data.gd where the choice exists in both; a Godot
// choice with no Unreal counterpart has no ID here and a saved one falls to the
// nearest row value (choiceIds).
namespace ei::graphics_options {
// Requirement chains (the Godot help texts: "Requires ...").
inline bool rowOn(const std::map<std::string,int>& v,const std::string& k) {const auto i=v.find(k);return i!=v.end() && i->second!=0;}
inline bool effectiveOn(const std::map<std::string,int>& v,const std::string& name) {
 if(!rowOn(v,name))return false;
 if(name=="gfx_water_interaction" || name=="gfx_water_caustics" || name=="gfx_water_current" || name=="gfx_waterfalls" || name=="gfx_water_reflections")return rowOn(v,"gfx_water");
 if(name=="gfx_water_waves")return rowOn(v,"gfx_water") && rowOn(v,"gfx_water_interaction");
 if(name=="gfx_torch_glow" || name=="gfx_weather_mist")return rowOn(v,"gfx_volumetric");
 if(name=="gfx_rain_puddles")return rowOn(v,"gfx_weather_surfaces");
 if(name=="gfx_cloud_shadows")return rowOn(v,"gfx_clouds");
 if(name=="gfx_terrain_cliffs")return rowOn(v,"gfx_terrain");
 if(name=="gfx_terrain_surface")return rowOn(v,"gfx_terrain") && rowOn(v,"gfx_materials");
 return true;
}
// Stored IDs of the rows whose choices are not 0..n-1.
inline std::vector<int> choiceIds(const std::string& name) {
 if(name=="q_aa")return {0,1,4,5};
 if(name=="graphics_preset")return {1,6,2,3,4,7,8};
 return {};
}
inline int idChoiceIndex(const std::string& name,int stored) {
 const auto ids=choiceIds(name);
 for(int i=0;i<int(ids.size());++i)if(ids[i]==stored)return i;
 if(name=="graphics_preset")return -1; // Custom or Detected: no row choice, shown by name
 int best=0;
 for(int i=0;i<int(ids.size());++i)if(ids[i]<=stored)best=i;
 return best;
}
inline int idChoiceValue(const std::string& name,int index) {
 const auto ids=choiceIds(name);
 return ids.empty()?index:ids[size_t(std::clamp(index,0,int(ids.size())-1))];
}
// q_aa: r.AntiAliasingMethod (0 none, 1 FXAA, 2 TAA, 4 TSR). Godot's MSAA needs the
// forward renderer and its FSR 2 slot is the engine's own upscaler, TSR.
inline int aaMethod(int stored) {return stored<=0?0:stored<4?1:stored==4?2:4;}
// r.AntiAliasingMethod while a vendor upscaler (DLSS, FSR) owns the frame: TSR. The engine gives a view its temporal
// upscale only under TSR or upsampling TAA (SceneView.cpp), and both plugins run only on such a view, so q_aa's Off or
// FXAA under DLSS drew a 67 % image stretched without DLSS (upscaler audit 2026-11-23, UPS-8c444f1).
constexpr int UpscalerAaMethod=4;
// The method in force: the upscaler's while one is active, else q_aa's.
inline int effectiveAaMethod(int stored,bool upscalerActive) {return upscalerActive?UpscalerAaMethod:aaMethod(stored);}
// Godot's slot 5 is FSR 2 at its Quality mode: game_data.gd draws the 3D view at minf(scale, FSR2_SCALE)
// and upscales it. This slot is TSR, the engine's temporal upscaler, so it takes the same input size.
constexpr float TemporalUpscaleScale=0.67f;
// TSR's history at the window's size, not the Epic tier's 200 %: 0.7 to 0.8 ms less at 1440p in every zone, stills
// within 1 level of 255 (records/pt-performance-2026-11-05.md, "Render scale and TSR history"). Godot has no counterpart.
constexpr int TsrHistoryPercent=100;
// Phones (r.Mobile.AntiAliasing: 0 none, 1 FXAA, 2 TAA, 3 MSAA). Mobile has no TSR, and its temporal AA over the
// engine's 720p default was blurrier than Godot's native 1080p (owner, 2026-11-08). The TSR slot, the port's default,
// takes none, as gfx_detect.gd prepare_startup sets q_aa 0 on a handheld (FXAA cost 3.7 ms at 1080p on the Retroid);
// the edge filters take FXAA and TAA stays TAA.
inline int mobileAaMethod(int stored) {return stored<=0 || stored>=5?0:stored==4?2:1;}
inline float aaViewScale(int stored,float scale) {return aaMethod(stored)==4?std::min(scale,TemporalUpscaleScale):scale;}
inline int anisotropy(int stored) {constexpr int A[5]={1,2,4,8,16};return A[std::clamp(stored,0,4)];}
inline int shadowQuality(int stored) {return std::clamp(stored,0,3);}
// A phone (the mobile renderer) draws the sun with at most two cascades whatever the level, so above level 1 a level
// buys only the wider filter and the larger maps; on the Retroid Pocket 5 at 1080p Medium's level 2 cost 0.8 ms more
// than 1 for the same picture at a glance, and bloom at quality 5 0.6 ms more than 2. Both hold 60 FPS there with
// the rest of Medium (records/android-rp5-2026-11-08.md, 2026-12-01). Desktop keeps the stored levels.
inline int shadowQuality(int stored,bool phone) {return phone?std::min(shadowQuality(stored),1):shadowQuality(stored);}
inline int bloomQuality(bool on,bool phone) {return on?(phone?2:5):0;}
// q_rt_lighting Low/Medium/High: the scalability group's High, Epic, Cinematic.
inline int globalIlluminationQuality(int stored) {return 2+std::clamp(stored,0,2);}
// A cave under Lumen takes one tier less, High at the least: its torches and lava light it directly, and on zone10's route
// the picture's mean colour is the same to 1 level for 1.3 ms of GPU (records/pt-performance-2026-11-05.md).
inline int caveGlobalIlluminationQuality(int stored) {return std::max(2,globalIlluminationQuality(stored)-1);}

// CL-545 (the EID3D renderer's video memory fallback): the process's video memory against the budget the system gives
// it (DXGI). Over VramHighPercent the port lowers what it can for the session, one step a check: the shadow quality a
// level at a time down to Off, then the HD textures (from the next zone). The saved settings stay; saving the graphics
// rows again starts from them. The per-setting cost is not estimated: in zone1 at 2560x1440 the whole game took about
// 1.8 GB of a 23 GB budget whatever the shadow level or texture row (2026-12-02), so the reading itself decides.
constexpr int VramHighPercent=90,VramWarnPercent=80;
inline bool vramHigh(int usageMb,int budgetMb,int percent=VramHighPercent) {return budgetMb>0 && (long long)usageMb*100>(long long)budgetMb*percent;}
struct VramCap {int shadows=3;bool hdTextures=true;};
enum class VramStep {None,Shadows,HdTextures};
inline VramStep vramStep(VramCap& cap,int storedShadows,bool hdOn,int usageMb,int budgetMb) {
 if(!vramHigh(usageMb,budgetMb))return VramStep::None;
 const int now=std::min(cap.shadows,shadowQuality(storedShadows));
 if(now>0){cap.shadows=now-1;return VramStep::Shadows;}
 if(hdOn && cap.hdTextures){cap.hdTextures=false;return VramStep::HdTextures;}
 return VramStep::None;
}
// The question before saving (Options' check mark): memory is already past VramWarnPercent and the new rows ask more
// of it than the ones in force (a higher shadow level, HD textures, render scale, ray-traced lighting and the like).
inline bool vramWarn(const std::map<std::string,int>& now,const std::map<std::string,int>& next,int usageMb,int budgetMb) {
 if(const auto i=next.find("auto_vram");i!=next.end() && !i->second)return false;
 if(!vramHigh(usageMb,budgetMb,VramWarnPercent))return false;
 const auto at=[](const std::map<std::string,int>& m,const char* k){const auto i=m.find(k);return i==m.end()?0:i->second;};
 for(const char* k:{"q_shadows","gfx_hd_textures","render_scale","q_rt_lighting","rt_gi","rt_shadows","gfx_volumetric","gfx_grass","gfx_far_view","gfx_clouds","gfx_materials","gfx_detailed_heads"})
  if(at(next,k)>at(now,k))return true;
 return false;
}
}

namespace ei::graphics_options {
// figure_lighting (GitHub #293, Q-95): the figure lighting coefficient game.exe applies to the sun and the point lights
// on units and map objects before its clamp (FigureMeshDrawer::DrawLit, registry ObjectsLightingCoeff). Strong (0) is
// 2.0, the CD 1.06 installer's value the port has shown since CL-258; Moderate (1) is game.exe's own 1.0.
inline float objectsLightingCoeff(int figureLighting) {return figureLighting==1?1.0f:2.0f;}
}
// gfx_presets.gd, gfx_detect.gd: the ladder, the presets and the first-run test.
namespace ei::gfx_presets {
using Values=std::map<std::string,int>;
constexpr int Custom=0,Original=1,Low=2,Medium=3,High=4,Detected=5,VeryLow=6,VeryHigh=7,Ultra=8;
constexpr int OriginalTier=5,LastTier=7,RecordVersion=1;
constexpr float ZoneFactor=1.4f,Headroom=.9f,JumpRatio=1.8f,Flat=1.15f,WarmSeconds=.4f,MeasureSeconds=1.f,DeadlineSeconds=12.f;
constexpr int MaxSteps=6;
inline int tierOfPreset(int preset) {
 switch(preset){case Original:return 5;case VeryLow:return 4;case Low:return 3;case Medium:return 2;case High:return 1;case VeryHigh:case Ultra:return 0;default:return -1;}
}
// GfxPresets.controls: a change by hand makes the preset Custom.
inline bool controls(const std::string& key) {
 return key.rfind("gfx_",0)==0 || key=="q_shadows" || key=="q_aniso" || key=="render_scale" || key=="q_rt_lighting" || key=="rt_gi";
}
inline const std::vector<std::string>& keys() {
 static const std::vector<std::string> K={"gfx_hd_textures","gfx_materials","gfx_sharp_units","gfx_detailed_heads","gfx_sky","gfx_far_view",
  "gfx_ambient_wildlife","gfx_ambient_particles","gfx_terrain","gfx_wind","gfx_grass","gfx_vegetation_interaction","gfx_soft_ground",
  "gfx_ground_contact","gfx_terrain_cliffs","gfx_terrain_surface","gfx_firelight","gfx_torch_glow","gfx_lava_light","gfx_foliage_light","gfx_volumetric",
  "gfx_ssao","gfx_contact_shadows","gfx_bloom","gfx_depth_of_field","gfx_water","gfx_water_reflections","gfx_water_interaction","gfx_water_caustics",
  "gfx_water_current","gfx_water_waves","gfx_waterfalls","gfx_clouds","gfx_cloud_shadows","gfx_weather_mist","gfx_weather_surfaces","gfx_heat_haze",
  "gfx_weather_sand","gfx_fire_burns","gfx_soft_particles","gfx_lit_particles","gfx_severed_limbs","gfx_rain_puddles","q_aa","q_shadows","q_aniso","q_rt_lighting","rt_gi","render_scale"};
 return K;
}
// GfxDetect.tier_values, cumulative, in the same cost / visual value order. The
// Unreal differences: temporal AA stays (Lumen and virtual shadows rely on it), so
// the step is TSR to TAA; Lumen's quality joins the ladder and the Original look
// has no global illumination, as the 2000 game and Godot's default renderer.
inline Values tierValues(int tier,const Values& base) {
 Values v=base;
 const auto off=[&v](std::initializer_list<const char*> names){for(const char* n:names)if(v.count(n))v[n]=0;};
 const auto cap=[&v](const char* n,int m){if(v.count(n))v[n]=std::min(v[n],m);};
 if(tier>=1){off({"gfx_volumetric","gfx_depth_of_field","gfx_weather_mist","gfx_torch_glow"});cap("q_shadows",2);}
 if(tier>=2){off({"gfx_ssao","gfx_water_reflections","gfx_heat_haze","gfx_weather_sand","gfx_fire_burns","gfx_soft_particles","gfx_far_view","gfx_grass","gfx_ground_contact","gfx_water_interaction",
   "gfx_water_caustics","gfx_water_current","gfx_water_waves","gfx_waterfalls","gfx_vegetation_interaction","gfx_ambient_wildlife","gfx_ambient_particles",
   "gfx_clouds","gfx_cloud_shadows","gfx_terrain_cliffs"});cap("q_rt_lighting",0);cap("q_aa",4);}
 if(tier>=3){off({"gfx_firelight","gfx_lava_light","gfx_bloom","gfx_hd_textures","gfx_materials","gfx_terrain_surface","gfx_weather_surfaces","gfx_rain_puddles","gfx_contact_shadows","gfx_soft_ground"});
  cap("q_shadows",1);cap("q_aniso",2);}
 if(tier>=4){off({"gfx_terrain","gfx_water","gfx_detailed_heads","gfx_foliage_light"});cap("q_shadows",0);}
 if(tier>=OriginalTier){for(auto& [k,x]:v)if(k.rfind("gfx_",0)==0)x=0;off({"rt_gi"});cap("q_aniso",1);}
 if(tier>=6){int s=std::min(base.count("render_scale")?base.at("render_scale"):4,2);if(base.count("render_scale") && s==base.at("render_scale") && s>0)--s;v["render_scale"]=s;}
 if(tier>=7)v["render_scale"]=0;
 return v;
}
// GfxPresets.values. Ultra keeps every effect at its highest; a lower preset never
// asks for the cost reserved to Ultra. AA stays the Screen page's choice.
inline Values presetValues(int preset,const Values& base,const Values& maximum) {
 const int tier=tierOfPreset(preset);
 if(tier<0)return {};
 Values top=maximum;for(const auto& [k,x]:base)if(!top.count(k))top[k]=x;
 Values r=tierValues(tier,top);
 if(preset!=Ultra){
  r["gfx_depth_of_field"]=0;r["gfx_terrain"]=std::min(r["gfx_terrain"],1);
  r["gfx_clouds"]=preset==Original || preset==VeryLow?0:preset==VeryHigh?3:preset==High?2:1;
  r["gfx_cloud_shadows"]=0;r["gfx_ground_contact"]=0;r["q_shadows"]=std::min(r["q_shadows"],2);
 }
 r.erase("q_aa");
 return r;
}
// The start of the ladder. Godot's desktop starts at the top; the hardware class
// (integrated, video memory, no hardware ray tracing) saves steps on a weak PC
// where one step costs more than a second. Measured either way.
inline int startTier(bool integrated,int videoMemoryMb,bool hardwareRayTracing) {
 int t=0;
 if(!hardwareRayTracing)t=std::max(t,2);
 if(videoMemoryMb>0 && videoMemoryMb<6144)t=std::max(t,2);
 if(videoMemoryMb>0 && videoMemoryMb<4096)t=std::max(t,3);
 if(integrated)t=std::max(t,3);
 return t;
}
// gfx_detect.gd on a phone or handheld: HEADROOM 0.8 (thermal throttling), MAX_STEPS 5, and start_tier by the GPU's
// family and generation, one lower for a screen over 2.6 Mpx or 4 cores or fewer; unknown GPUs start at Low. The port's
// mobile renderer is a phone renderer, as Godot's Compatibility is, so Godot's Forward+ step does not apply.
constexpr float HandheldHeadroom=.8f;
constexpr int HandheldMaxSteps=5;
// The test runs on the menu island. In Godot a zone costs more than the menu (ZONE_FACTOR 1.4, the Adreno 650 on
// Compatibility 6.5); on the port's phone renderer the menu costs more: GPU 19.3 / 16.4 / 16.0 ms at tiers 2 / 4 / 5 against
// zone1 13.4 and zone19 11.8 at tier 3 on the Retroid Pocket 5 (records/android-rp5-2026-11-08.md).
constexpr float HandheldZoneFactor=.8f;
// "Adreno (TM) 650" gives 650, "Mali-G78 MP24" 78: the first number after the family's name, 0 if none.
inline int gpuModelNumber(const std::string& adapter) {
 std::string a;for(char c:adapter)a+=char(std::tolower(static_cast<unsigned char>(c)));
 for(const char* fam:{"adreno","mali","xclipse","immortalis"}){
  const size_t at=a.find(fam);if(at==std::string::npos)continue;
  size_t i=at+std::string(fam).size();while(i<a.size() && !std::isdigit(static_cast<unsigned char>(a[i])))++i;
  int n=0;while(i<a.size() && std::isdigit(static_cast<unsigned char>(a[i])))n=n*10+(a[i++]-'0');
  return n;
 }
 return 0;
}
inline int handheldStartTier(const std::string& adapter,int screenPixels,int cpus) {
 std::string a;for(char c:adapter)a+=char(std::tolower(static_cast<unsigned char>(c)));
 const int num=gpuModelNumber(adapter);
 int t=3;
 if(a.find("adreno")!=std::string::npos)t=num>=730?1:num>=640?2:num>=615?3:4;
 else if(a.find("immortalis")!=std::string::npos || a.find("apple")!=std::string::npos)t=1;
 else if(a.find("mali")!=std::string::npos)t=(num>=710 || (num>=76 && num<100))?2:num>=57?3:4;
 else if(a.find("xclipse")!=std::string::npos)t=2;
 else if(a.find("powervr")!=std::string::npos || a.find("llvmpipe")!=std::string::npos || a.find("swiftshader")!=std::string::npos)t=4;
 if(screenPixels>2600000)++t;
 if(cpus>0 && cpus<=4)++t;
 return std::clamp(t,0,OriginalTier);
}
inline float targetFps(float refresh) {
 if(!(refresh>0.f) || !std::isfinite(refresh))return 60.f;
 return std::clamp(std::round(refresh),30.f,60.f);
}
inline bool fits(float costMs,float fps,float headroom,float zone) {return costMs*zone<=1000.f/fps*headroom;}
struct ChooseConfig {float target=60.f,headroom=Headroom,zone=ZoneFactor;int maxSteps=MaxSteps;std::vector<Values> tiers;bool handheld=false;};
// fps: 30 when a handheld settles for the 30 FPS cap (GfxDetect.choose), else 0.
struct ChooseResult {int tier=LastTier;bool needMeasure=false;int measure=-1;int steps=0;int found=-1;bool flat=false;int fps=0;};
// GfxDetect.choose, replayed over `costs` measured so far (handheld: phones always go on down the ladder, and when 60
// needs a lower resolution or cannot be had, the best tier that holds 30 at Original resolution or above, capped at 30):
// needMeasure names the next tier to measure, else tier is the decision.
inline ChooseResult choose(int start,const std::map<int,float>& costs,const ChooseConfig& cfg) {
 ChooseResult out;
 int t=std::clamp(start,0,LastTier),lastT=-1,steps=0;float lastCost=0,firstCost=-1,minCost=1e30f;
 while(t<=LastTier){
  float c=lastCost;
  const bool same=lastT>=0 && t<int(cfg.tiers.size()) && lastT<int(cfg.tiers.size()) && cfg.tiers[size_t(t)]==cfg.tiers[size_t(lastT)];
  if(!same){
   if(steps>=cfg.maxSteps)break;
   const auto it=costs.find(t);
   if(it==costs.end()){out.needMeasure=true;out.measure=t;out.steps=steps;return out;}
   c=it->second;++steps;
  }
  if(firstCost<0)firstCost=c;
  minCost=std::min(minCost,c);lastT=t;lastCost=c;
  if(fits(c,cfg.target,cfg.headroom,cfg.zone) || (t==OriginalTier && fits(c,cfg.target,cfg.headroom,1.f))){out.found=t;break;}
  if(!cfg.handheld && steps>=3 && firstCost<=minCost*Flat)break;
  int next=t+1;
  if(c*cfg.zone/(1000.f/cfg.target*cfg.headroom)>JumpRatio && t+2<=OriginalTier)next=t+2;
  t=next;
 }
 out.steps=steps;out.tier=out.found;
 if(out.found<0){
  out.tier=lastT>=0?std::min(lastT+1,LastTier):LastTier;
  if(!cfg.handheld && firstCost>=0 && firstCost<=minCost*Flat){
   out.flat=true;
   for(const auto& [k,c]:costs)if(c<=minCost*Flat){out.tier=k;break;}
  }
 }
 if(cfg.handheld && (out.found<0 || out.found>OriginalTier+1)){
  int best=-1;
  for(const auto& [k,c]:costs)if(fits(c,30.f,cfg.headroom,cfg.zone) || (k==OriginalTier && fits(c,30.f,cfg.headroom,1.f))){best=k;break;}
  if(best>=0 && best<=OriginalTier){out.tier=best;out.fps=30;}
  else if(out.found<0)out.fps=30;
 }
 return out;
}
// GfxDetect._pct: the p-quantile with single spikes over 4 x the median left out.
inline float quantile(std::vector<float> a,float p) {
 if(a.empty())return 0.f;
 std::sort(a.begin(),a.end());
 const float med=a[a.size()/2];
 std::vector<float> s;for(float x:a)if(x<=med*4.f)s.push_back(x);
 return s[size_t(std::clamp(int(p*float(s.size()-1)+.5f),0,int(s.size())-1))];
}
// [gfx_detect]: the result, the device and the rollback values of a running test.
struct Record {
 int version=0,tier=-1,manual=0,cancelled=0,interrupted=0,testing=0,fps=0,lowered=0;unsigned pid=0;
 int originalLookFrom=-1;  // original_look_from: the detected tier Original look was switched on over
 std::string fingerprint;Values values,before;
 bool empty=true;
};
inline Record parseRecord(const std::string& text) {
 Record r;std::istringstream in(text);std::string line;
 while(std::getline(in,line)){
  if(!line.empty() && line.back()=='\r')line.pop_back();
  const size_t eq=line.find('=');if(eq==std::string::npos)continue;
  const std::string k=line.substr(0,eq),x=line.substr(eq+1);r.empty=false;
  const int n=std::atoi(x.c_str());
  if(k=="version")r.version=n;else if(k=="tier")r.tier=n;else if(k=="manual")r.manual=n;else if(k=="cancelled")r.cancelled=n;else if(k=="fps")r.fps=n;else if(k=="lowered")r.lowered=n;else if(k=="original_look_from")r.originalLookFrom=n;
  else if(k=="interrupted")r.interrupted=n;else if(k=="testing")r.testing=n;else if(k=="pid")r.pid=unsigned(std::strtoul(x.c_str(),nullptr,10));
  else if(k=="fingerprint")r.fingerprint=x;else if(k.rfind("value.",0)==0)r.values[k.substr(6)]=n;else if(k.rfind("before.",0)==0)r.before[k.substr(7)]=n;
 }
 return r;
}
inline std::string serializeRecord(const Record& r) {
 std::string o="version="+std::to_string(r.version)+"\ntier="+std::to_string(r.tier)+"\nfingerprint="+r.fingerprint+"\n";
 if(r.fps)o+="fps="+std::to_string(r.fps)+"\n";
 if(r.lowered)o+="lowered="+std::to_string(r.lowered)+"\n";
 if(r.originalLookFrom>=0)o+="original_look_from="+std::to_string(r.originalLookFrom)+"\n";
 if(r.manual)o+="manual=1\n";
 if(r.cancelled)o+="cancelled=1\n";
 if(r.interrupted)o+="interrupted=1\n";
 if(r.testing)o+="testing=1\npid="+std::to_string(r.pid)+"\n";
 for(const auto& [k,x]:r.values)o+="value."+k+"="+std::to_string(x)+"\n";
 for(const auto& [k,x]:r.before)o+="before."+k+"="+std::to_string(x)+"\n";
 return o;
}
inline bool matches(const Values& current,const Values& wanted) {
 for(const auto& [k,x]:wanted){const auto i=current.find(k);if(i==current.end() || i->second!=x)return false;}
 return true;
}
// GfxDetect.auto_reason: "first", "device", "version", "manual" or "".
inline std::string autoReason(const Record& r,const Values& current,const Values& base,const std::string& fp,bool enabled) {
 if(!enabled || r.testing || r.interrupted)return "";
 if(r.empty)return matches(current,base)?"first":"manual";
 if(r.tier>=0 && !r.values.empty() && matches(current,r.values)){
  if(r.fingerprint!=fp)return "device";
  if(r.version<RecordVersion)return "version";
 }
 return "";
}
// GfxDetect.untouched: the test chose the settings and they are still in force.
inline bool untouched(const Record& r,const Values& current) {return r.tier>=0 && !r.values.empty() && matches(current,r.values);}
// Original look's round trip (GfxDetect.original_look_*, AUD-c6d0338). Before, switching it off always gave the
// fresh-install values, though its help says the graphics test's choice comes back when it was in force.
// original_look_from: the tier to come back to when Original look goes on over `current`: the detection's tier while
// its settings are still in force and it has effects on, else -1.
inline int originalLookFrom(const Record& r,const Values& current) {return untouched(r,current) && r.tier<OriginalTier ? r.tier : -1;}
// original_look_values: the gfx_* values the toggle sets. On: all off. Off: the detected tier `from`'s (the record's
// values) when it went on over them, else `base`'s (a new installation's).
inline Values originalLookValues(bool on,const Record& r,int from,const Values& base) {
 const bool detected=!on && from>=0 && from<OriginalTier && r.tier==from && !r.values.empty();
 Values out;
 for(const auto& [k,x]:base){
  if(k.rfind("gfx_",0)!=0)continue;
  const auto i=detected ? r.values.find(k) : r.values.end();
  out[k]=on ? 0 : i!=r.values.end() ? i->second : x;
 }
 return out;
}
// original_look_record: the record after the player switched Original look (Options' check mark), a choice of the
// player's; on over the detection's settings it keeps the tier to restore.
inline Record originalLookRecord(Record r,bool on,int from,const std::string& fingerprint) {
 if(r.empty){r=Record();r.empty=false;r.version=RecordVersion;r.fingerprint=fingerprint;r.tier=-1;r.manual=1;}
 r.originalLookFrom=on && from>=0 ? from : -1;
 return r;
}
// The low-FPS watchdog (GfxDetect.Watchdog): this many seconds of play below this share of
// the target offer one tier down, once a session. It never changes anything by itself.
constexpr float WatchSeconds=20.f,WatchLow=.75f,WatchShown=25.f;
// watch_step: low seconds count up; good ones take off three (a short dip in a big fight
// does not add up over a session).
inline float watchStep(float acc,float fps,float target,float dt) {
 if(fps<target*WatchLow)return acc+dt;
 return std::max(0.f,acc-3.f*dt);
}
// watch_target: the frame rate the detection aimed at (its 30 FPS cap, else 60 or the display's).
inline float watchTarget(const Record& r,float refresh) {return r.fps==30?30.f:targetFps(refresh);}
// Whether the watchdog has anything to offer: a tier chosen by the test, still in force, not the last.
inline bool watchApplies(const Record& r,const Values& current) {return r.tier>=0 && r.tier<LastTier && untouched(r,current);}
inline Values subset(const Values& all) {
 Values out;for(const std::string& k:keys()){const auto i=all.find(k);if(i!=all.end())out[k]=i->second;}
 return out;
}
}

// shader_warmup.gd's contract: the cover stays until the work it stands for is done.
namespace ei::warmup {
constexpr int ShowDelayMs=500;
struct Work {int bundledTotal=0,bundledRemaining=0,precacheActive=0,itemsTotal=0,itemsDone=0;};
inline int total(const Work& w) {return w.bundledTotal+w.itemsTotal;}
inline int done(const Work& w) {return std::clamp(w.bundledTotal-w.bundledRemaining,0,w.bundledTotal)+std::min(w.itemsDone,w.itemsTotal);}
inline bool idle(const Work& w) {return w.bundledRemaining<=0 && w.precacheActive<=0 && w.itemsDone>=w.itemsTotal;}
// ShaderCompilationScreen._draw: short cached work never shows a full-screen message.
inline bool shown(int elapsedMs,bool alreadyShown,bool hasWork) {return alreadyShown || (hasWork && elapsedMs>=ShowDelayMs);}
// The cover leaves after three idle frames, or when the bound is reached: a driver
// that never settles must not hold the game (the PSOs then compile on first use).
inline bool finished(const Work& w,int idleFrames,double elapsedSeconds,double boundSeconds) {return (idle(w) && idleFrames>=3) || elapsedSeconds>=boundSeconds;}
}

// clouds.gd sample: the moving sheet's wind integration and coverage.
namespace ei::clouds {
constexpr float Height=160.f;
inline float fairCoverage(const std::string& allod) {
 std::string a=allod;for(char& c:a)c=char(std::tolower((unsigned char)c));
 return a=="ingos"?.55f:a=="suslanger"?.45f:.62f;
}
inline float coverage(const std::string& allod,float rain,float snow) {
 const float s=std::clamp(std::max(rain,snow),0.f,1.f),fair=fairCoverage(allod);return fair+(.88f-fair)*s;
}
inline float smooth(float a,float b,float x) {const float t=std::clamp((x-a)/(b-a),0.f,1.f);return t*t*(3-2*t);}
inline float daylight(float hour) {float h=std::fmod(hour,24.f);if(h<0)h+=24.f;return smooth(4.f,6.f,h)*(1.f-smooth(18.f,20.f,h));}
inline float wrap(float x) {return x-std::floor(x);}
struct Sheet {
 float phaseX=0,phaseZ=0,detailX=0,detailZ=0,threshold=0,shadow=0;
 // A changing wind integrates into the phases, never multiplies total time.
 void advance(float dt,float windX,float windZ,float windForce,float rain,float snow,float hour,const std::string& allod) {
  const float storm=std::clamp(std::max(rain,snow*.8f),0.f,1.f),speed=10.f+6.f*std::clamp(windForce,0.f,1.f)+10.f*storm;
  const float dx=windX*speed*dt,dz=windZ*speed*dt;
  phaseX=wrap(phaseX-dx/384.f);phaseZ=wrap(phaseZ-dz/384.f);
  detailX=wrap(detailX-dz/128.f+dt*.0007f);detailZ=wrap(detailZ+dx/128.f+dt*.0004f);
  threshold=.8f-coverage(allod,rain,snow)*.5f;shadow=.28f*daylight(hour);
 }
};
}
