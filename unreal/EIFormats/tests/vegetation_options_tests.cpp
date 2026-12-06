// windows.h defines far and near as nothing, and the NvRTX engine build reaches this header after it:
// a field with either name stops compiling there and only there.
#define far
#define near
#include "../EIFormats_graphics_options.h"
#undef far
#undef near
#include "../EIFormats_options.h"
#include "ei_test.h"
namespace vegetation_oracle {
#include "vegetation_options_oracle.inl"
}
EI_TEST_CASE(testVegetationSourcePolicy,"vegetation grass and interaction match the Godot node oracle without ground cover (CL-571)") {
 using namespace ei::graphics_options;
 CHECK(std::size(vegetation_oracle::Rows)==16);
 // Godot's rows without its ground cover: the port has none since CL-571.
 int compared=0;
 for(const auto& r:vegetation_oracle::Rows)if(!r.cover){++compared;const auto s=vegetationState({r.grass,r.interaction},{});CHECK(s.grass==r.actualGrass && s.interaction==r.actualInteraction);CHECK(r.soft==r.actualSoft);}
 CHECK(compared==8);
 const auto neither=vegetationState({false,true},{});CHECK(!neither.grass && !neither.interaction && !neither.farField);
}
EI_TEST_CASE(testVegetationLaunchPolicy,"vegetation launch master and independent partial masks retain ownership") {
 using namespace ei::graphics_options;
 for(int request=0;request<4;++request)for(int flags=0;flags<8;++flags)for(int assets=0;assets<2;++assets){
  const bool g=(request&1)!=0,i=(request&2)!=0,ng=(flags&1)!=0,ni=(flags&2)!=0,nf=(flags&4)!=0,ga=assets!=0;
  const auto s=vegetationState({g,i},{ng,ni,nf},ga);
  CHECK(s.grass==(g&&!ng&&ga));CHECK(s.interaction==(s.grass&&i&&!ni));CHECK(s.farField==(s.grass&&!nf));
 }
 const auto before=vegetationState({true,true},{true,false,false});
 CHECK(before==vegetationState({false,false},{true,false,false}));
 CHECK(!(before==vegetationState({true,false},{})));
}
EI_TEST_CASE(testVegetationPersistence,"vegetation source opt-in defaults roundtrip and deferred apply") {
 using namespace ei::options;
 const char* keys[]={"gfx_grass","gfx_vegetation_interaction"};const int defaultsWanted[]={1,0};
 // The terrain page under Advanced graphics, packed (owner's menu, 2026-11-13): its first two rows (CL-571: no cover).
 const int groupWanted[]={22,22},rowWanted[]={0,1};
 for(int n=0;n<2;++n){const auto* row=find(keys[n]);CHECK(row);if(!row)continue;CHECK(row->group==groupWanted[n] && row->row==rowWanted[n] && row->kind==1 && row->max==2 && row->def==defaultsWanted[n]);CHECK(applied(keys[n]) && !live(keys[n]));CHECK(choices(keys[n])==std::vector<std::string>({"Off","On"}));
  for(int value:{0,1}){auto values=defaults();values[keys[n]]=value;const auto back=parse(serialize(values));CHECK(back.at(keys[n])==value);}
 }
 CHECK(parent(22)==AdvancedGroup);CHECK(find("pt_mode")->def==0 && find("gfx_contact_shadows")->def==1 && find("pad_enabled")->def==1);
 // CL-571: the ground cover is no option any more; a saved line of it is skipped, and no preset or page lists it.
 CHECK(!find("gfx_biome_cover") && !applied("gfx_biome_cover"));
 CHECK(parse("gfx_grass=1\ngfx_biome_cover=1\ngfx_vegetation_interaction=1\n").count("gfx_biome_cover")==0);
 for(const auto& k:ei::gfx_presets::keys())CHECK(k!="gfx_biome_cover");
 for(int preset:{ei::gfx_presets::High,ei::gfx_presets::VeryHigh,ei::gfx_presets::Ultra})CHECK(ei::gfx_presets::presetValues(preset,ei::gfx_presets::subset(platformDefaults(true)),gfxMaximum()).count("gfx_biome_cover")==0);
}
