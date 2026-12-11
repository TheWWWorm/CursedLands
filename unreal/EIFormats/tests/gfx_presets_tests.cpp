// The graphics rows' meaning, the presets and the first-run test's decisions
// (gfx_presets.gd, gfx_detect.gd), the warm-up cover and the moving cloud sheet.
#include "../EIFormats_graphics_options.h"
#include "../EIFormats_options.h"
#include "ei_test.h"
#include <cmath>
using namespace ei::gfx_presets;
namespace {
Values base() {return subset(ei::options::defaults());}
ChooseConfig config() {ChooseConfig c;for(int t=0;t<=LastTier;++t)c.tiers.push_back(tierValues(t,base()));return c;}
// Replays the ladder as the Unreal test does: measure what it asks for, until it decides.
ChooseResult run(int start,float (*cost)(int),ChooseConfig cfg=config()) {
 std::map<int,float> costs;
 for(int i=0;i<16;++i){const auto r=choose(start,costs,cfg);if(!r.needMeasure)return r;costs[r.measure]=cost(r.measure);}
 return {};
}
}
EI_TEST_CASE(testGfxWatchdog,"the low-FPS watchdog's count, target and when it may offer (GfxDetect.Watchdog)") {
 // Low seconds count up; a good one takes off three, never below nothing.
 CHECK(watchStep(5.f,30.f,60.f,1.f)==6.f);
 CHECK(watchStep(5.f,44.9f,60.f,1.f)==6.f);
 CHECK(watchStep(5.f,45.f,60.f,1.f)==2.f);
 CHECK(watchStep(1.f,60.f,60.f,1.f)==0.f);
 CHECK(WatchSeconds==20.f && WatchLow==.75f && WatchShown==25.f);
 // 20 s at 30 FPS against 60 reach the offer; a dip of 5 s in every 20 never does.
 float acc=0;int s=0;while(acc<WatchSeconds && s<100){acc=watchStep(acc,30.f,60.f,1.f);++s;}
 CHECK(s==20);
 acc=0;for(int i=0;i<400;++i)acc=watchStep(acc,i%20<5?30.f:60.f,60.f,1.f);
 CHECK(acc<WatchSeconds);
 // The target: the detection's 30 FPS cap, else 60 or the display's.
 Record r;r.empty=false;r.tier=2;r.values=tierValues(2,base());
 CHECK(watchTarget(r,0.f)==60.f);
 CHECK(watchTarget(r,144.f)==60.f);
 CHECK(watchTarget(r,50.f)==50.f);
 r.fps=30;CHECK(watchTarget(r,144.f)==30.f);r.fps=0;
 // A tier the test chose, still in force, not the last. Nothing else is offered a step down.
 Values now=base();for(const auto& [k,v]:r.values)now[k]=v;
 CHECK(untouched(r,now));
 CHECK(watchApplies(r,now));
 Values changed=now;changed["render_scale"]=now["render_scale"]+1;
 if(r.values.count("render_scale")){CHECK(!watchApplies(r,changed));}
 r.tier=LastTier;CHECK(!watchApplies(r,now));r.tier=-1;CHECK(!watchApplies(r,now));
 r.tier=2;r.values.clear();CHECK(!watchApplies(r,now));
 // The record keeps the lowering and the cap through its file.
 Record w;w.empty=false;w.version=RecordVersion;w.tier=3;w.fps=30;w.lowered=2;w.fingerprint="f";w.values["q_aniso"]=1;
 const Record back=parseRecord(serializeRecord(w));
 CHECK(back.tier==3 && back.fps==30 && back.lowered==2 && back.values.at("q_aniso")==1);
}
EI_TEST_CASE(testGfxOriginalLookRoundTrip,"AUD-c6d0338: Original look off brings back the detected tier it went on over") {
 const Values b=base();
 Record r;r.empty=false;r.version=RecordVersion;r.tier=2;r.values=tierValues(2,b);
 Values now=b;for(const auto& [k,v]:r.values)now[k]=v;
 // A gfx_* value the detected tier sets apart from a new installation's: the case the toggle lost.
 std::string key;for(const auto& [k,v]:r.values)if(k.rfind("gfx_",0)==0 && b.count(k) && b.at(k)!=v){key=k;break;}
 CHECK(!key.empty());
 if(key.empty())return;
 const int from=originalLookFrom(r,now);
 CHECK(from==2);
 const Values on=originalLookValues(true,r,from,b);
 for(const auto& [k,v]:on)CHECK(v==0);
 const Values off=originalLookValues(false,r,from,b);
 CHECK(off.at(key)==r.values.at(key) && off.at(key)!=b.at(key));  // before: the new installation's value
 for(const auto& [k,v]:off)CHECK(r.values.count(k) ? v==r.values.at(k) : v==b.at(k));
 // Not over the detection (changed since, or no tier): the new installation's values.
 Values edited=now;edited[key]=b.at(key);
 CHECK(originalLookFrom(r,edited)==-1);
 CHECK(originalLookValues(false,r,-1,b).at(key)==b.at(key));
 Record later=r;later.tier=3;  // a newer test: its own tier, not the one Original look went on over
 CHECK(originalLookValues(false,later,2,b).at(key)==b.at(key));
 Record orig=r;orig.tier=OriginalTier;CHECK(originalLookFrom(orig,now)==-1);
 // The record keeps the tier through its file; off again clears it; a missing record becomes a manual one.
 const Record kept=parseRecord(serializeRecord(originalLookRecord(r,true,from,"f")));
 CHECK(kept.originalLookFrom==2 && kept.tier==2 && kept.values==r.values);
 CHECK(parseRecord(serializeRecord(originalLookRecord(kept,false,2,"f"))).originalLookFrom==-1);
 const Record fresh=originalLookRecord(Record(),true,-1,"fp");
 CHECK(!fresh.empty && fresh.manual==1 && fresh.tier==-1 && fresh.fingerprint=="fp" && fresh.originalLookFrom==-1);
}
EI_TEST_CASE(testGfxRowsAreComplete,"every preset key is an option row with a choice for each stored value") {
 for(const std::string& k:keys()){
  const auto* o=ei::options::find(k);CHECK(o!=nullptr);
  if(!o)continue;
  CHECK(ei::options::applied(k));
  if(k=="render_scale")continue;
  CHECK(ei::options::choices(k).size()>=2);
  // No dead row: the Godot options with no Unreal counterpart stay absent.
 }
 for(const char* absent:{"phys_interp","renderer","q_shadow_fit","gfx_cloud_reflections","q_water_rt_quality"})CHECK(ei::options::find(absent)==nullptr);
 // Two rows never share a slot on a page.
 std::map<std::pair<int,int>,std::string> slots;
 for(const auto& o:ei::options::table()){const auto key=std::make_pair(o.group,o.row);CHECK(!slots.count(key));slots[key]=o.name;CHECK(o.row>=0 && (o.group==ei::options::HiddenGroup || o.row<ei::options::BackRow));}
 CHECK(ei::options::parent(ei::options::WorldGroup)==ei::options::AdvancedGroup && ei::options::parent(ei::options::WaterGroup)==ei::options::AdvancedGroup);
}
EI_TEST_CASE(testGfxDefaultsKeepTheAcceptedLook,"defaults are what the port already draws, and the cvars they imply") {
 const auto d=ei::options::defaults();
 for(const char* on:{"gfx_water_waves","gfx_waterfalls","gfx_ambient_wildlife","gfx_ground_contact","gfx_depth_of_field","rt_gi"})CHECK(d.at(on)==1);
 CHECK(d.at("gfx_terrain")==1 && d.at("gfx_terrain_surface")==0 && d.at("gfx_clouds")==0 && d.at("rt_shadows")==0 && d.at("auto_graphics")==1 && d.at("graphics_preset")==Custom);
 using namespace ei::graphics_options;
 CHECK(aaMethod(d.at("q_aa"))==4);               // the ini's TSR
 CHECK(shadowQuality(d.at("q_shadows"))==3);     // the engine's default Epic
 // The owner chose Low (2026-11-07): the same look as Medium on zone1 and bz9k at noon and dusk, about 1 ms less. Godot's default is Medium.
 CHECK(d.at("q_rt_lighting")==0 && globalIlluminationQuality(d.at("q_rt_lighting"))==2);
 CHECK(aaMethod(0)==0 && aaMethod(1)==1 && aaMethod(4)==2 && aaMethod(5)==4);
 CHECK(anisotropy(0)==1 && anisotropy(4)==16 && globalIlluminationQuality(0)==2 && globalIlluminationQuality(2)==4);
 CHECK(caveGlobalIlluminationQuality(0)==2 && caveGlobalIlluminationQuality(d.at("q_rt_lighting"))==2 && caveGlobalIlluminationQuality(2)==3);
}
EI_TEST_CASE(testGfxPhoneRendererLevels,"a phone caps the sun shadows at level 1 and bloom at quality 2; desktop keeps the stored levels") {
 using namespace ei::graphics_options;
 for(int q=0;q<=3;++q){CHECK(shadowQuality(q,false)==q);CHECK(shadowQuality(q,true)==std::min(q,1));}
 CHECK(shadowQuality(9,false)==3 && shadowQuality(-1,true)==0);
 // Medium asks for level 2 (before: the phone drew it, 1 FPS short of 60 at 1080p).
 const auto medium=ei::gfx_presets::presetValues(ei::gfx_presets::Medium,ei::gfx_presets::subset(ei::options::platformDefaults(true)),ei::options::gfxMaximum());
 CHECK(medium.at("q_shadows")==2 && shadowQuality(medium.at("q_shadows"),true)==1 && shadowQuality(medium.at("q_shadows"),false)==2);
 CHECK(bloomQuality(true,false)==5 && bloomQuality(true,true)==2 && bloomQuality(false,true)==0 && bloomQuality(false,false)==0);
}
EI_TEST_CASE(testGfxRequirements,"the Godot help's requirements hold whatever the rows say") {
 using ei::graphics_options::effectiveOn;
 auto v=ei::options::defaults();
 CHECK(effectiveOn(v,"gfx_water_waves") && !effectiveOn(v,"gfx_terrain_surface"));
 v["gfx_terrain_surface"]=1;CHECK(effectiveOn(v,"gfx_terrain_surface"));v["gfx_terrain_surface"]=0;
 v["gfx_water_interaction"]=0;CHECK(!effectiveOn(v,"gfx_water_waves") && effectiveOn(v,"gfx_water_caustics"));
 v["gfx_water"]=0;for(const char* k:{"gfx_water_caustics","gfx_water_current","gfx_waterfalls","gfx_water_reflections"})CHECK(!effectiveOn(v,k));
 v=ei::options::defaults();v["gfx_volumetric"]=0;CHECK(!effectiveOn(v,"gfx_torch_glow") && !effectiveOn(v,"gfx_weather_mist"));
 v=ei::options::defaults();v["gfx_weather_surfaces"]=0;CHECK(!effectiveOn(v,"gfx_rain_puddles"));
 v=ei::options::defaults();CHECK(!effectiveOn(v,"gfx_cloud_shadows"));v["gfx_clouds"]=1;CHECK(effectiveOn(v,"gfx_cloud_shadows"));
 v=ei::options::defaults();v["gfx_terrain"]=0;CHECK(!effectiveOn(v,"gfx_terrain_cliffs") && !effectiveOn(v,"gfx_terrain_surface"));
}
EI_TEST_CASE(testGfxChoiceIds,"rows with sparse stored IDs step through their choices and survive Godot values") {
 using namespace ei::graphics_options;
 int v=5;for(int next:{0,1,4,5}){v=idChoiceValue("q_aa",ei::options::step(idChoiceIndex("q_aa",v),1,4));CHECK(v==next);}
 CHECK(idChoiceIndex("q_aa",2)==1 && idChoiceIndex("q_aa",3)==1);   // Godot's MSAA falls to the cheap one
 // Godot's four water reflection styles (Off, Natural, Mirror, Ray traced) are all choices now:
 // a Godot Mirror (2) stays Mirror instead of falling to Off.
 CHECK(choiceIds("gfx_water_reflections").empty());
 for(int s:{0,1,2,3}){CHECK(idChoiceValue("gfx_water_reflections",s)==s);}
 CHECK(ei::options::choices("gfx_water_reflections").size()==4);
 CHECK(idChoiceIndex("graphics_preset",Custom)==-1 && idChoiceIndex("graphics_preset",Detected)==-1 && idChoiceIndex("graphics_preset",Ultra)==6);
 CHECK(ei::options::step(idChoiceIndex("graphics_preset",Custom),1,7)==0);
 for(int c:{0,1,2,3}){CHECK(cloudModeSupported(c) && cloudChoiceIndex(c)==c);}
 CHECK(effectiveCloudMode(1,false,true,false)==1 && effectiveCloudMode(3,false,true,false)==1 && effectiveCloudMode(1,true,false,false)==0 && effectiveCloudMode(1,true,true,true)==0);
}
EI_TEST_CASE(testGfxTiersAreCumulative,"each tier turns more off, the Original look turns off every effect") {
 const auto b=base();
 int previous=1000000;
 for(int t=0;t<=LastTier;++t){int sum=0;for(const auto& [k,x]:tierValues(t,b))sum+=x;CHECK(sum<=previous);previous=sum;}
 CHECK(tierValues(0,b)==b);
 const auto t1=tierValues(1,b);CHECK(t1.at("gfx_volumetric")==0 && t1.at("q_shadows")==2 && t1.at("gfx_ssao")==1);
 const auto t2=tierValues(2,b);CHECK(t2.at("gfx_grass")==0 && t2.at("q_aa")==4 && t2.at("gfx_firelight")==1 && t2.at("q_rt_lighting")==0);
 const auto o=tierValues(OriginalTier,b);
 for(const auto& [k,x]:o)if(k.rfind("gfx_",0)==0)CHECK(x==0);
 CHECK(o.at("rt_gi")==0 && o.at("render_scale")==4 && o.at("q_aa")==4);
 CHECK(tierValues(6,b).at("render_scale")==2 && tierValues(7,b).at("render_scale")==0);
}
EI_TEST_CASE(testGfxPresets,"presets as GfxPresets.values: Ultra alone keeps the costly rows, AA stays out") {
 const auto b=base();const auto top=ei::options::gfxMaximum();
 const auto u=presetValues(Ultra,b,top);
 CHECK(u.at("gfx_clouds")==3 && u.at("gfx_cloud_shadows")==1 && u.at("gfx_ground_contact")==1 && u.at("q_shadows")==3 && u.at("gfx_depth_of_field")==1 && u.at("gfx_terrain")==2 && !u.count("q_aa"));
 CHECK(u.at("gfx_water_reflections")==3);
 const auto vh=presetValues(VeryHigh,b,top);CHECK(vh.at("gfx_clouds")==3 && vh.at("gfx_cloud_shadows")==0 && vh.at("q_shadows")==2 && vh.at("gfx_terrain")==1 && vh.at("gfx_depth_of_field")==0);
 CHECK(presetValues(High,b,top).at("gfx_clouds")==2 && presetValues(Medium,b,top).at("gfx_clouds")==1 && presetValues(Low,b,top).at("gfx_clouds")==1 && presetValues(VeryLow,b,top).at("gfx_clouds")==0);
 const auto og=presetValues(Original,b,top);for(const auto& [k,x]:og)if(k.rfind("gfx_",0)==0)CHECK(x==0);
 CHECK(og.at("rt_gi")==0);
 CHECK(presetValues(Custom,b,top).empty() && presetValues(Detected,b,top).empty());
 CHECK(controls("gfx_wind") && controls("q_shadows") && controls("render_scale") && controls("rt_gi") && !controls("q_aa") && !controls("auto_graphics") && !controls("vsync"));
}
EI_TEST_CASE(testGfxChoose,"the ladder: first tier that fits with the zone margin, skips, flat costs, step limit") {
 CHECK(startTier(false,24576,true)==0);   // RTX 3090, 3090 Ti
 CHECK(startTier(false,5000,true)==2 && startTier(false,3000,true)==3 && startTier(true,0,true)==3 && startTier(false,8192,false)==2);
 CHECK(targetFps(144.f)==60.f && targetFps(50.f)==50.f && targetFps(0.f)==60.f && targetFps(20.f)==30.f && targetFps(NAN)==60.f);
 // 60 FPS x 0.9 headroom / 1.4 zone margin leaves 10.71 ms.
 CHECK(fits(10.7f,60.f,Headroom,ZoneFactor) && !fits(10.8f,60.f,Headroom,ZoneFactor));
 const auto fast=run(0,[](int){return 6.f;});CHECK(fast.tier==0 && fast.found==0 && fast.steps==1);
 const auto middle=run(0,[](int t){return 12.f-float(t);});CHECK(middle.found==2 && middle.tier==2 && middle.steps==3);
 // Far over budget (over 1.8 x) skips a tier.
 std::vector<int> asked;
 static std::vector<int>* seen;seen=&asked;
 const auto heavy=run(0,[](int t){seen->push_back(t);return 30.f-float(t)*5.f;});
 CHECK(asked.size()>=2 && asked[1]==2 && heavy.found>=0);
 // Lowering nothing changes the cost: the CPU or a cap is the limit, not the graphics.
 const auto flat=run(0,[](int){return 20.f;});CHECK(flat.flat && flat.tier==0 && flat.steps==3 && flat.found<0);
 // ORIGINAL is accepted without the zone margin.
 const auto original=run(0,[](int t){return t>=OriginalTier?14.f:60.f-10.f*float(t);});CHECK(original.found==OriginalTier);
 // Out of steps: one tier below the last that failed.
 auto limited=config();limited.maxSteps=2;
 const auto out=run(0,[](int t){return 30.f-7.5f*float(t);},limited);CHECK(out.tier==3 && out.found<0 && !out.flat);
 CHECK(quantile({10,10,10,10,100},.75f)==10.f && quantile({},.5f)==0.f);
}
EI_TEST_CASE(testGfxPhoneFirstStart,"a phone's new installation holds Portability.defaults and is tested from them") {
 const auto phone=ei::options::platformDefaults(true);
 CHECK(ei::options::platformDefaults(false)==ei::options::defaults());
 CHECK(phone.at("q_aa")==0 && phone.at("q_shadows")==0 && phone.at("q_aniso")==1 && phone.at("fps_limit")==2);
 CHECK(phone.at("confine_mouse")==0 && phone.at("scroll_border")==0 && phone.at("gfx_grass")==0 && phone.at("gfx_ssao")==0);
 CHECK(phone.at("render_scale")==ei::options::defaults().at("render_scale"));  // native resolution on phones
 const std::string fp="Android|20803|Adreno (TM) 650 Vulkan|Vulkan";
 Record none;
 CHECK(autoReason(none,subset(phone),subset(phone),fp,true)=="first");
 // The old baseline: a fresh profile held the desktop defaults, so the phone's first start read as customised.
 CHECK(autoReason(none,subset(ei::options::defaults()),subset(phone),fp,true)=="manual");
}
EI_TEST_CASE(testGfxAutoReason,"the test runs on the first start or a new GPU, never over the player's own settings") {
 const auto b=base();const std::string fp="Windows|4318|NVIDIA GeForce RTX 3090|D3D12";
 Record none;
 CHECK(autoReason(none,b,b,fp,true)=="first");
 CHECK(autoReason(none,b,b,fp,false).empty());
 auto mine=b;mine["gfx_wind"]=0;CHECK(autoReason(none,mine,b,fp,true)=="manual");
 Record r;r.empty=false;r.version=RecordVersion;r.tier=1;r.fingerprint=fp;r.values=tierValues(1,b);
 CHECK(autoReason(r,r.values,b,fp,true).empty());
 CHECK(autoReason(r,r.values,b,"Windows|4318|NVIDIA GeForce RTX 3090 Ti|D3D12",true)=="device");
 CHECK(autoReason(r,mine,b,"other",true).empty());
 r.version=0;CHECK(autoReason(r,r.values,b,fp,true)=="version");
 Record t=r;t.testing=1;CHECK(autoReason(t,r.values,b,fp,true).empty());
 Record i=r;i.interrupted=1;CHECK(autoReason(i,r.values,b,fp,true).empty());
 // The record's round trip, rollback values and owner included.
 Record w;w.empty=false;w.version=1;w.tier=-1;w.testing=1;w.pid=4242;w.fingerprint=fp;w.before={{"gfx_wind",0},{"q_aa",5}};w.values={{"gfx_bloom",1}};
 const auto back=parseRecord(serializeRecord(w));
 CHECK(!back.empty && back.testing==1 && back.pid==4242 && back.fingerprint==fp && back.before==w.before && back.values==w.values && back.tier==-1);
 CHECK(parseRecord("").empty);
}
EI_TEST_CASE(testWarmupCover,"the cover: no message for short work, stays until both queues are idle, bounded") {
 using namespace ei::warmup;
 CHECK(!shown(200,false,true) && shown(600,false,true) && !shown(600,false,false) && shown(10,true,false));
 Work w;w.bundledTotal=100;w.bundledRemaining=40;CHECK(total(w)==100 && done(w)==60 && !idle(w));
 CHECK(!finished(w,5,1.0,60.0) && finished(w,0,60.0,60.0));
 w.bundledRemaining=0;w.precacheActive=2;CHECK(!idle(w) && !finished(w,5,1.0,60.0));
 w.precacheActive=0;CHECK(idle(w) && !finished(w,2,1.0,60.0) && finished(w,3,1.0,60.0));
}
EI_TEST_CASE(testCloudSheet,"the moving sheet integrates the wind and follows the weather (clouds.gd)") {
 using namespace ei::clouds;
 CHECK(std::fabs(fairCoverage("Ingos")-.55f)<1e-6f && std::fabs(fairCoverage("suslanger")-.45f)<1e-6f && std::fabs(fairCoverage("gipat")-.62f)<1e-6f);
 CHECK(std::fabs(coverage("gipat",1.f,0.f)-.88f)<1e-6f);
 CHECK(ei::clouds::daylight(12.f)==1.f && ei::clouds::daylight(2.f)==0.f && ei::clouds::daylight(22.f)==0.f);
 Sheet s;s.advance(1.f,1.f,0.f,0.f,0.f,0.f,12.f,"gipat");
 CHECK(std::fabs(s.phaseX-(1.f-10.f/384.f))<1e-5f && s.phaseZ==0.f);
 CHECK(std::fabs(s.threshold-(.8f-.62f*.5f))<1e-6f && std::fabs(s.shadow-.28f)<1e-6f);
 // A wind that turns moves the sheet from where it is: the phase never jumps.
 const float x=s.phaseX;s.advance(0.f,0.f,1.f,1.f,1.f,0.f,12.f,"gipat");CHECK(s.phaseX==x);
 s.advance(1.f,0.f,1.f,1.f,1.f,0.f,12.f,"gipat");CHECK(s.phaseX==x && std::fabs(s.phaseZ-(1.f-26.f/384.f))<1e-5f);
}

EI_TEST_CASE(testFigureLightingCoefficient,"GitHub #293 (Q-95): figure_lighting Strong is the coefficient 2.0, Moderate game.exe's 1.0") {
 CHECK(ei::graphics_options::objectsLightingCoeff(0)==2.0f);
 CHECK(ei::graphics_options::objectsLightingCoeff(1)==1.0f);
 // The default row is Strong: the look since CL-258 stays unless the player picks Moderate.
 CHECK(ei::graphics_options::objectsLightingCoeff(ei::options::defaults().at("figure_lighting"))==2.0f);
}
