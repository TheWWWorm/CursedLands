#include "../EIFormats_path_presets.h"
#include "../EIFormats_options.h"
#include "ei_test.h"
#include <map>
namespace preset_oracle {
#include "path_presets_oracle.inl"
}
namespace native_path_depth {
#include "native_path_depth_proof.inl"
}
using namespace ei::path_presets;

EI_TEST_CASE(testCustomLightingDisplay,"CL-695: unowned sampled modes appear as Custom, including ReSTIR GI") {
 CHECK(displayMode(true, Off, 0) == Off);
 CHECK(displayMode(false, Off, 0) == Off);
 for(int effective : {1,2,3}) CHECK(displayMode(false, Off, effective) == -1);
 CHECK(displayMode(true, Balanced, 3) == Balanced);
}

EI_TEST_CASE(testPTPresetSourceOracle,"PT presets match actual Godot stored IDs order bounce counts and retained tuning") {
 CHECK((Order==std::array<int,4>{0,3,1,2}));
 CHECK(choiceValue(choiceIndex(0))==0 && choiceValue(choiceIndex(3))==3);
 CHECK(choiceValue(choiceIndex(1))==1 && choiceValue(choiceIndex(2))==2);
 for(const auto& row:preset_oracle::Rows){
  CHECK(mode(row.stored)==row.mode);CHECK(continuationBounces(row.stored)==row.bounces);CHECK(row.unchanged);
  if(!row.tuning){CHECK(accumulation(row.stored,row.rawAccum)==row.accum);CHECK(directLighting(row.stored,row.rawDirect)==row.direct);}
 }
 CHECK(mode(-1)==Off && mode(4)==Quality && mode(99)==Quality);
 CHECK(ei::options::parse("pt_mode=99\n").at("pt_mode")==Quality);
 CHECK(ei::options::parse("pt_mode=-1\n").at("pt_mode")==Off);
 CHECK(ei::options::parent(ei::options::PathGroup)==0);
 int index=0;for(int expected:{3,1,2,0}){index=(index+1)%4;CHECK(choiceValue(index)==expected);}
}
EI_TEST_CASE(testPTPresetNativeSurfaceDepth,"PT continuation bounces match installed NvRTX mode3 inclusive surface-vertex loop") {
 // Constants/loop semantics are extracted and pinned from the installed shader,
 // not inferred from the similarly named renderer setting.
 for(int stored:{0,3,1,2,4,-1}){
  const int limit=nativeSurfaceLimit(stored);int iterations=0;
  if(mode(stored)!=Off)for(int depth=native_path_depth::InitialDepth;depth<=limit;++depth)++iterations;
  CHECK(iterations==continuationBounces(stored));
 }
 CHECK(nativeSurfaceLimit(Performance)==2 && nativeSurfaceLimit(Balanced)==3 && nativeSurfaceLimit(Quality)==5);
 CHECK(quarterResolution(Performance)==1 && quarterResolution(Balanced)==0 && quarterResolution(Quality)==0 && quarterResolution(Off)==0);
 CHECK(!ownsPreset(false,false));CHECK(ownsPreset(false,true));CHECK(ownsPreset(true,false));
}

namespace {
struct Console {
 std::map<std::string,State> values;
 int writes=0,failWrite=0,externalWrite=0;
 std::string unregisterAfterWrite;
 static constexpr uint32_t Priority=0xff00,Game=0x0200,Readonly=1;
 bool read(const std::string& name,State& state){auto it=values.find(name);if(it==values.end())return false;state=it->second;return true;}
 bool writable(State state){return !(state.flags&Readonly) && (state.flags&Priority)<=Game;}
 bool write(const std::string& name,int value){
  auto it=values.find(name);if(it==values.end())return false;++writes;
  it->second={value,(it->second.flags&~Priority)|Game};
  if(!unregisterAfterWrite.empty()){values.erase(unregisterAfterWrite);unregisterAfterWrite.clear();}
  if(writes==externalWrite){it->second={99,(it->second.flags&~Priority)|0x0900};return false;}
  if(writes==failWrite){it->second.value=-999;return false;}
  return true;
 }
 bool restore(const std::string& name,State state){auto it=values.find(name);if(it==values.end() || !writable(it->second))return false;it->second=state;return true;}
};
Console seed(){Console c;c.values={{"mode",{1,0x80000}},{"depth",{-1,0x40100}},{"accum",{1,0x100000}},{"direct",{1,0x200000}},{"enable",{1,0x100}}};return c;}
const std::vector<Request> Desired{{"mode",3},{"depth",5},{"accum",0},{"direct",1},{"enable",1}};
}
EI_TEST_CASE(testPTPresetRollback,"PT renderer transaction restores exact values priority flags and late-registration behavior") {
 CHECK((State{3,0x100}==State{3,0x100}));CHECK((State{3,0x100}!=State{2,0x100}));CHECK((State{3,0x100}!=State{3,0x200}));
 for(int failure=1;failure<=5;++failure){auto c=seed();const auto before=c.values;c.failWrite=failure;Transaction t;CHECK(t.apply(c,Desired)==Result::Rejected);CHECK(c.values==before);}
 {auto c=seed();const auto before=c.values;Transaction t;CHECK(t.apply(c,Desired)==Result::Applied);CHECK(c.values!=before);CHECK(t.rollback(c));CHECK(c.values==before);} // settings-file failure
 {auto c=seed();c.values.erase("depth");Transaction t;CHECK(t.apply(c,Desired)==Result::Rejected);CHECK(c.writes==0);c.values["depth"]={-1,0x40100};CHECK(t.apply(c,Desired)==Result::Applied);} // no cached absence
 for(uint32_t flags:{Console::Readonly,uint32_t(0x900)}){auto c=seed();c.values["direct"].flags=flags;const auto before=c.values;Transaction t;CHECK(t.apply(c,Desired)==Result::Rejected);CHECK(c.values==before && c.writes==0);}
 {auto c=seed();const auto before=c.values;c.unregisterAfterWrite="depth";Transaction t;CHECK(t.apply(c,Desired)==Result::Rejected);CHECK(c.values.at("mode")==before.at("mode"));CHECK(!c.values.count("depth"));}
 {auto c=seed();const auto before=c.values;c.externalWrite=2;Transaction t;CHECK(t.apply(c,Desired)==Result::RollbackIncomplete);CHECK(c.values.at("mode")==before.at("mode"));CHECK(c.values.at("depth").value==99 && (c.values.at("depth").flags&Console::Priority)==0x900);}
 {auto c=seed();const auto raw=c.values;Transaction active;CHECK(active.apply(c,Desired)==Result::Applied);const auto running=c.values;
  std::vector<Request> off;for(const auto* name:{"mode","depth","accum","direct"})off.push_back({name,raw.at(name).value,raw.at(name).flags});off.push_back({"enable",0});
  Transaction stop;CHECK(stop.apply(c,off)==Result::Applied);for(const auto* name:{"mode","depth","accum","direct"})CHECK(c.values.at(name)==raw.at(name));CHECK(c.values.at("enable").value==0);
  CHECK(stop.rollback(c));CHECK(c.values==running);
 }

}

EI_TEST_CASE(pathPresetTuningRows,"--ei-pt-tuning: pt_accumulation and pt_restir replace the preset's derived values") {
    using namespace ei::path_presets;
    CHECK(tuningRow("pt_accumulation") && tuningRow("pt_restir") && !tuningRow("pt_denoiser") && !tuningRow("pt_mode"));
    // Balanced derives no accumulation and no RTXDI direct lighting; tuning keeps the saved rows.
    CHECK(tuned(accumulation(Balanced,0),1,false)==0);
    CHECK(tuned(accumulation(Balanced,0),1,true)==1);
    CHECK(tuned(directLighting(Balanced,0),1,true)==1);
    CHECK(tuned(directLighting(Quality,0),0,true)==0);
    CHECK(tuned(directLighting(Quality,0),0,false)==1);
    CHECK(tuned(0,7,true)==1 && tuned(0,-2,true)==0);
    const auto* row=ei::options::find("pt_accumulation");
    CHECK(row && row->group==ei::options::PathGroup && row->max==2 && row->def==0);
    CHECK(ei::options::find("pt_restir") && ei::options::applied("pt_restir"));
    CHECK((ei::options::choices("pt_accumulation")==std::vector<std::string>{"Responsive","Still scene"}));
}

EI_TEST_CASE(pathPresetFrameTarget,"pt_target_fps: a frame target only under tuning, PT on, Responsive, no RR and no upscaler") {
    using namespace ei::path_presets;
    CHECK(tuningRow("pt_target_fps"));
    CHECK(targetFps(0)==0 && targetFps(1)==30 && targetFps(2)==45 && targetFps(3)==60 && targetFps(9)==60);
    CHECK(frameTarget(true,Balanced,0,false,false,3)==60);
    CHECK(frameTarget(false,Balanced,0,false,false,3)==0);   // without tuning Godot manages it to Off
    CHECK(frameTarget(true,Off,0,false,false,3)==0);
    CHECK(frameTarget(true,Quality,1,false,false,3)==0);     // Still scene accumulates instead
    CHECK(frameTarget(true,Quality,0,true,false,3)==0);      // Ray Reconstruction pauses it
    CHECK(frameTarget(true,Quality,0,false,true,3)==0);      // DLSS/FSR own the resolution
    CHECK(TargetMinPercent==65 && TargetMaxPercent==100);
    CHECK((ei::options::choices("pt_target_fps")==std::vector<std::string>{"Off","30 FPS","45 FPS","60 FPS"}));
    const auto* row=ei::options::find("pt_target_fps");
    CHECK(row && row->group==ei::options::PathGroup && row->max==4 && row->def==0 && ei::options::applied("pt_target_fps"));
}

EI_TEST_CASE(pathPresetInertTuningRows,"pt_denoiser has no row (removed 2026-11-13); pt_sharc and pt_refraction are tuning rows with NvRTX controls") {
    using namespace ei::path_presets;
    // pt_denoiser was kept as a greyed row (the NvRTX renderer has no control for it) until the owner had the rows
    // that do nothing removed.
    CHECK(!tuningRow("pt_denoiser") && !ei::options::find("pt_denoiser") && ei::options::choices("pt_denoiser").empty());
    CHECK(ei::options::applied("pt_sharc") && ei::options::applied("pt_refraction") && !ei::options::applied("pt_denoiser"));
    for (const char* name : {"pt_sharc", "pt_refraction"}) {
        CHECK(tuningRow(name));
        const auto* row = ei::options::find(name);
        CHECK(row && row->group == ei::options::PathGroup && row->max == 2 && row->def == 0);
        // A Godot profile's saved choice survives a save in the port.
        const ei::options::Values saved{{name, 1}};
        CHECK(ei::options::parse(ei::options::serialize(saved), {}).at(name) == 1);
    }
    // A Godot profile's pt_denoiser line is skipped; the rows beside it are read.
    const ei::options::Values godot = ei::options::parse("pt_sharc=1\npt_denoiser=1\npt_refraction=1\n", {});
    CHECK(godot.size() == 2 && godot.at("pt_sharc") == 1 && godot.at("pt_refraction") == 1);
}

EI_TEST_CASE(pathPresetSharcAndRefraction,"pt_sharc: Lumen last bounce only under tuning and Responsive; pt_refraction: RT translucency under tuning") {
    using namespace ei::path_presets;
    constexpr int Retained = -1; // the engine's own value (post-process volume): kept without tuning
    // scene_raytrace.gd: sharc_enabled from the saved row; options_panel greys it unless Responsive accumulation.
    CHECK(sharcLastBounce(Balanced, 0, true, 1, Retained) == 1);
    CHECK(sharcLastBounce(Balanced, 0, true, 0, Retained) == 0);
    CHECK(sharcLastBounce(Balanced, 1, true, 1, Retained) == 0);       // Still scene: no cache
    CHECK(sharcLastBounce(Balanced, 0, false, 1, Retained) == Retained); // without tuning the preset keeps its value
    CHECK(sharcLastBounce(Off, 0, true, 1, Retained) == Retained);
    // transmission_mode = path_mode and pt_refraction > 0.
    CHECK(refraction(Quality, true, 1, Retained) == 1);
    CHECK(refraction(Performance, true, 0, Retained) == 0);
    CHECK(refraction(Quality, false, 1, Retained) == Retained);
    CHECK(refraction(Off, true, 1, 0) == 0);
}

EI_TEST_CASE(pathPresetFrameTargetGate,"pt_target_fps: the frame target runs only while the saved preset path traces now") {
    // AUD-ca1cf80: a GI launch (-EISampledLighting=gi, effective mode 1) with pt_mode saved got dynamic resolution.
    using ei::path_presets::frameTargetAdmitted;
    CHECK(frameTargetAdmitted(true,false,true,2));
    CHECK(frameTargetAdmitted(true,false,true,3));
    CHECK(!frameTargetAdmitted(true,false,true,1));   // GI, not path tracing
    CHECK(!frameTargetAdmitted(true,false,true,0));
    CHECK(!frameTargetAdmitted(true,true,true,2));    // a launch option holds the renderer
    CHECK(!frameTargetAdmitted(true,false,false,2));  // no renderer for the preset, or a progressive view
    CHECK(!frameTargetAdmitted(false,false,true,2));  // no saved preset
}
