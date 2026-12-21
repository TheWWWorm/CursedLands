#include "../EIFormats_graphics_options.h"
#include "../EIFormats_options.h"
#include "ei_test.h"
#include <cmath>
namespace graphics_options_oracle {
#include "graphics_options_oracle.inl"
}
EI_TEST_CASE(testGraphicsCloudIds,"graphics cloud choices preserve source IDs including the moving sheet") {
 using namespace ei::graphics_options;
 CHECK(CloudIds.size()==4 && cloudChoiceValue(0)==0 && cloudChoiceValue(1)==1 && cloudChoiceValue(2)==2 && cloudChoiceValue(3)==3);
 CHECK(cloudChoiceIndex(0)==0 && cloudChoiceIndex(1)==1 && cloudChoiceIndex(2)==2 && cloudChoiceIndex(3)==3);
 CHECK(cloudModeSupported(1) && !cloudModeSupported(4) && cloudChoiceValue(-1)==0 && cloudChoiceValue(99)==3);
 int value=0;for(int next:{1,2,3,0}){value=cloudChoiceValue(ei::options::step(cloudChoiceIndex(value),1,4));CHECK(value==next);}
 auto values=ei::options::defaults();CHECK(values.count("gfx_clouds") && values.count("gfx_ssao") && values.count("gfx_contact_shadows"));
 if(values.count("gfx_clouds") && values.count("gfx_ssao") && values.count("gfx_contact_shadows"))CHECK(values.at("gfx_clouds")==0 && values.at("gfx_ssao")==1 && values.at("gfx_contact_shadows")==1);
 for(int stored:{0,1,2,3}){values["gfx_clouds"]=stored;const auto restored=ei::options::parse(ei::options::serialize(values));CHECK(restored.count("gfx_clouds"));if(restored.count("gfx_clouds"))CHECK(restored.at("gfx_clouds")==stored);}
}
EI_TEST_CASE(testGraphicsCloudCapability,"graphics volume quality and outdoor command-line capability gates") {
 using namespace ei::graphics_options;
 for(int request:{-1,0,1,2,3,4})for(bool available:{false,true})for(bool outdoors:{false,true})for(bool forced:{false,true}) {
  const int wanted=!outdoors || forced || request<1 || request>3?0:request==1 || available?request:1;
  CHECK(effectiveCloudMode(request,available,outdoors,forced)==wanted);
 }
 const auto lo=cloudSamples(2),hi=cloudSamples(3),off=cloudSamples(0);
 CHECK(lo.view==.5f && lo.reflection==.25f && lo.shadow==.5f && lo.shadowReflection==.25f);
 CHECK(hi.view==1.f && hi.reflection==.5f && hi.shadow==1.f && hi.shadowReflection==.5f && off.view==0);
 CHECK(lo.view<hi.view && lo.reflection<hi.reflection);
 for(const auto& Row:graphics_options_oracle::Clouds) {
  if(Row.volumes && (Row.requested==0 || Row.requested==2 || Row.requested==3))CHECK(effectiveCloudMode(Row.requested,true,true,false)==Row.sourceMode);
  if(Row.requested==1)CHECK(effectiveCloudMode(Row.requested,true,true,false)==1); // the moving sheet
 }
}
EI_TEST_CASE(testGraphicsSupplementalOcclusion,"graphics supplemental AO and blobs yield to ray-traced indirect lighting") {
 using namespace ei::graphics_options;
 CHECK(supplementalOcclusion(true,false));CHECK(!supplementalOcclusion(false,false));
 CHECK(!supplementalOcclusion(true,true));CHECK(!supplementalOcclusion(false,true));
 for(const auto& Row:graphics_options_oracle::Occlusion) {
  if(!Row.mobile)CHECK(supplementalOcclusion(Row.ao,Row.rayGI)==Row.sourceAO);
  CHECK(supplementalOcclusion(Row.contact,Row.rayGI)==Row.sourceContact);
 }
}
EI_TEST_CASE(testGraphicsOptionIsolation,"graphics subset leaves accepted display DLSS and gamepad defaults unchanged") {
 using namespace ei::options;
	CHECK(find("display_mode")->def==2 && live("display_mode") && live("rtx_upscaling"));
 CHECK(find("pad_enabled")->def==1 && !live("pad_enabled") && find("cursor_size")->def==0);
 CHECK(parent(14)==AdvancedGroup && parent(15)==AdvancedGroup);
 CHECK(choices("gfx_clouds").size()==4 && find("gfx_clouds"));if(find("gfx_clouds"))CHECK(find("gfx_clouds")->max==4);
 for(const char* key:{"gfx_clouds","gfx_ssao","gfx_contact_shadows"})CHECK(applied(key) && !live(key));
}

EI_TEST_CASE(testHandheldStartTier,"graphics detection: gfx_detect.gd's handheld start tier by GPU, screen and cores") {
 using namespace ei::gfx_presets;
 CHECK(gpuModelNumber("Adreno (TM) 650")==650 && gpuModelNumber("Mali-G78 MP24")==78 && gpuModelNumber("NVIDIA GeForce RTX 3090")==0);
 // The Retroid Pocket 5: Adreno 650, 1920x1080, 8 cores: Medium (2), as Godot starts it.
 CHECK(handheldStartTier("Adreno (TM) 650",1920*1080,8)==2);
 CHECK(handheldStartTier("Adreno (TM) 740",1920*1080,8)==1 && handheldStartTier("Adreno (TM) 618",1920*1080,8)==3 && handheldStartTier("Adreno (TM) 610",1920*1080,8)==4);
 CHECK(handheldStartTier("Mali-G78 MP24",1920*1080,8)==2 && handheldStartTier("Mali-G57 MC2",1920*1080,8)==3 && handheldStartTier("Mali-G52",1920*1080,8)==4);
 CHECK(handheldStartTier("PowerVR Rogue GE8320",1920*1080,8)==4 && handheldStartTier("Some GPU",1920*1080,8)==3);
 // A large screen and a weak CPU each take one step down; never past the Original look.
 CHECK(handheldStartTier("Adreno (TM) 650",2960*1440,8)==3 && handheldStartTier("Adreno (TM) 650",2960*1440,4)==4);
 CHECK(handheldStartTier("PowerVR",2960*1440,4)==OriginalTier);
 CHECK(HandheldHeadroom<Headroom && HandheldMaxSteps==5);
}

EI_TEST_CASE(testVideoMemoryStepDown,"video memory: shadows a level at a time, then HD textures, only over the budget") {
 using namespace ei::graphics_options;
 VramCap cap;
 // Under 90 % of the budget nothing changes; a missing budget never counts as full.
 CHECK(vramStep(cap,3,true,8900,10000)==VramStep::None && cap.shadows==3 && cap.hdTextures);
 CHECK(!vramHigh(5000,0) && vramHigh(9100,10000) && !vramHigh(9000,10000));
 // Over it: the stored level 2 goes to 1, then 0, then the HD textures go, then nothing is left.
 CHECK(vramStep(cap,2,true,9500,10000)==VramStep::Shadows && cap.shadows==1);
 CHECK(vramStep(cap,2,true,9500,10000)==VramStep::Shadows && cap.shadows==0);
 CHECK(vramStep(cap,2,true,9500,10000)==VramStep::HdTextures && !cap.hdTextures);
 CHECK(vramStep(cap,2,true,9500,10000)==VramStep::None);
 // Shadows already Off and HD textures off: nothing to lower.
 VramCap off;
 CHECK(vramStep(off,0,false,9900,10000)==VramStep::None && off.shadows==3 && off.hdTextures);
 // The warning: memory past 80 % and a row asking more; a lower or equal row, or memory to spare, asks nothing.
 const std::map<std::string,int> now{{"q_shadows",1},{"gfx_hd_textures",0},{"render_scale",4}};
 CHECK(vramWarn(now,{{"q_shadows",2},{"gfx_hd_textures",0},{"render_scale",4}},8500,10000));
 CHECK(!vramWarn(now,{{"q_shadows",2},{"gfx_hd_textures",1},{"auto_vram",0}},9500,10000));
 CHECK(vramWarn(now,{{"q_shadows",2},{"gfx_hd_textures",1},{"auto_vram",1}},9500,10000));
 CHECK(vramWarn(now,{{"q_shadows",1},{"gfx_hd_textures",1},{"render_scale",4}},8500,10000));
 CHECK(!vramWarn(now,{{"q_shadows",0},{"gfx_hd_textures",0},{"render_scale",3}},8500,10000));
 CHECK(!vramWarn(now,{{"q_shadows",3},{"gfx_hd_textures",1},{"render_scale",8}},7000,10000));
 CHECK(!vramWarn(now,{{"q_shadows",3}},8500,0));
}

EI_TEST_CASE(testHandheldChoose,"graphics detection: a handheld goes on down the ladder and falls back to 30 FPS as gfx_detect.gd") {
 using namespace ei::gfx_presets;
 ChooseConfig cfg;for(int t=0;t<=LastTier;++t)cfg.tiers.push_back(tierValues(t,{{"gfx_grass",1},{"gfx_bloom",1},{"gfx_terrain",2},{"render_scale",4}}));
 cfg.headroom=HandheldHeadroom;cfg.maxSteps=HandheldMaxSteps;cfg.handheld=true;
 // Costs that fit 60 at tier 4 (9 ms x 1.4 under 16.7 x 0.8): found there, at 60.
 std::map<int,float> fit{{2,14.f},{3,12.f},{4,9.f}};
 ChooseResult r=choose(2,fit,cfg);
 CHECK(!r.needMeasure && r.tier==4 && r.found==4 && r.fps==0);
 // Flat costs that never fit 60: a desktop stops at the third step, a handheld goes on to the Original look and then
 // takes the first measured tier that holds 30, capped at 30 (five measured steps: 2, 3, 4, 6, 7; tier 5 equals 4 in this test's values).
 std::map<int,float> flat{{2,17.f},{3,17.f},{4,17.f},{6,17.f},{7,17.f}};
 r=choose(2,flat,cfg);
 CHECK(!r.needMeasure && r.tier==2 && r.fps==30);
 cfg.handheld=false;cfg.headroom=Headroom;cfg.maxSteps=MaxSteps;
 r=choose(2,flat,cfg);
 CHECK(!r.needMeasure && r.flat && r.fps==0);
}
