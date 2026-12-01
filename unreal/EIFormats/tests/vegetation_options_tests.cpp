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
EI_TEST_CASE(testVegetationSourcePolicy,"vegetation independent cover and interaction match actual Godot node oracle") {
 using namespace ei::graphics_options;
 CHECK(std::size(vegetation_oracle::Rows)==16);
 for(const auto& r:vegetation_oracle::Rows){const auto s=vegetationState({r.grass,r.cover,r.interaction},{});CHECK(s.grass==r.actualGrass && s.cover==r.actualCover && s.interaction==r.actualInteraction);CHECK(r.soft==r.actualSoft);}
 const auto coverOnly=vegetationState({false,true,true},{});CHECK(!coverOnly.grass && coverOnly.cover && coverOnly.interaction && !coverOnly.farField);
 const auto neither=vegetationState({false,false,true},{});CHECK(!neither.grass && !neither.cover && !neither.interaction && !neither.farField);
}
EI_TEST_CASE(testVegetationLaunchPolicy,"vegetation launch master and independent partial masks retain ownership") {
 using namespace ei::graphics_options;
 for(int request=0;request<8;++request)for(int flags=0;flags<16;++flags)for(int assets=0;assets<4;++assets){
  const bool g=(request&1)!=0,c=(request&2)!=0,i=(request&4)!=0,ng=(flags&1)!=0,nc=(flags&2)!=0,ni=(flags&4)!=0,nf=(flags&8)!=0,ga=(assets&1)!=0,ca=(assets&2)!=0;
  const auto s=vegetationState({g,c,i},{ng,nc,ni,nf},ga,ca);
  CHECK(s.grass==(g&&!ng&&ga));CHECK(s.cover==(c&&!ng&&!nc&&ca));CHECK(s.interaction==((s.grass||s.cover)&&i&&!ni));CHECK(s.farField==(s.grass&&!nf));
 }
 const auto before=vegetationState({true,true,true},{true,false,false,false});
 CHECK(before==vegetationState({false,false,false},{true,false,false,false}));
 CHECK(!(before==vegetationState({true,false,false},{})));
}
EI_TEST_CASE(testVegetationPersistence,"vegetation source opt-in defaults roundtrip and deferred apply") {
 using namespace ei::options;
 const char* keys[]={"gfx_grass","gfx_biome_cover","gfx_vegetation_interaction"};const int defaultsWanted[]={1,0,0};
 // The terrain page under Advanced graphics, packed (owner's menu, 2026-11-13): its first three rows.
 const int groupWanted[]={22,22,22},rowWanted[]={0,1,2};
 for(int n=0;n<3;++n){const auto* row=find(keys[n]);CHECK(row);if(!row)continue;CHECK(row->group==groupWanted[n] && row->row==rowWanted[n] && row->kind==1 && row->max==2 && row->def==defaultsWanted[n]);CHECK(applied(keys[n]) && !live(keys[n]));CHECK(choices(keys[n])==std::vector<std::string>({"Off","On"}));
  for(int value:{0,1}){auto values=defaults();values[keys[n]]=value;const auto back=parse(serialize(values));CHECK(back.at(keys[n])==value);}
 }
 CHECK(parent(22)==AdvancedGroup);CHECK(find("pt_mode")->def==0 && find("gfx_contact_shadows")->def==1 && find("pad_enabled")->def==1);
 if(find("gfx_biome_cover"))CHECK(parse("gfx_grass=9\ngfx_biome_cover=-3\ngfx_vegetation_interaction=4\n").at("gfx_biome_cover")==0);
}
