#include "../EIFormats_navheight.h"
#include "ei_test.h"
#include <cstring>
#include <cmath>
#include <limits>

namespace {
using namespace ei;
using navheight::Grid;
std::shared_ptr<FigModel> HeightModel(bool morph=false){
 auto model=std::make_shared<FigModel>();FigModel::Part part;part.name="base_deck";part.hasFig=true;part.fig.n=morph?8:1;
 part.fig.data.resize(40+size_t(part.fig.n)*40);std::vector<float> data(size_t(part.fig.n)*10,0);
 if(morph){
  part.bone.resize(24,0);
  for(int k=0;k<8;++k){data[24+k*3]=-0.8f;data[25+k*3]=-0.8f;data[26+k*3]=0;data[48+k*3]=0.8f;data[49+k*3]=0.8f;data[50+k*3]=(k&2)?5.f:1.f;part.bone[k*3+2]=(k&2)?2.f:0.f;}
 }else{data[3]=-0.8f;data[4]=-0.8f;data[5]=0;data[6]=0.8f;data[7]=0.8f;data[8]=1;}
 if (morph) for (int i=72; i<80; ++i) data[i]=1.5f;
 else data[9]=1.5f;
 std::memcpy(part.fig.data.data()+40,data.data(),data.size()*sizeof(float));model->parts.push_back(std::move(part));return model;
}
MobObject HeightObject(uint32_t nid,float x=2,float y=2){MobObject out;out.kind="OBJECT";out.nid=nid;out.templ="test_deck";out.position={x,y,0};return out;}
Grid HeightFlat(){Grid grid;CHECK(grid.build(8,8,9,511,std::vector<float>(81,0)));return grid;}
struct HeightWriter {
 Bytes bytes;
 HeightWriter& u8(uint8_t value){bytes.push_back(value);return *this;}
 HeightWriter& u16(uint16_t value){return u8(uint8_t(value)).u8(uint8_t(value>>8));}
 HeightWriter& u32(uint32_t value){for(int i=0;i<4;++i)u8(uint8_t(value>>(i*8)));return *this;}
 HeightWriter& f32(float value){uint32_t bits;std::memcpy(&bits,&value,4);return u32(bits);}
};
std::unique_ptr<Terrain> HeightDecodedTerrain(){
 HeightWriter mp;mp.u32(Terrain::MP_MAGIC).f32(329).u32(1).u32(1).u32(1).u32(256).u32(0).u32(64).u16(0).u16(0).u16(0);
 HeightWriter sector;sector.u32(Terrain::SEC_MAGIC).u8(0);
 for(int y=0;y<33;++y)for(int x=0;x<33;++x)sector.u8(0).u8(0).u16(uint16_t(32767+((x+y)&1))).u32((1000u<<22)|(1000u<<11)|1000u);
 sector.bytes.resize(sector.bytes.size()+512);
 const std::vector<std::pair<std::string,Bytes>> files{{"height.mp",mp.bytes},{"height000000.sec",sector.bytes}};
 HeightWriter res;res.u32(ResArchive::MAGIC).u32(2).u32(0).u32(0);std::vector<uint32_t> offsets;
 for(const auto& file:files){offsets.push_back(uint32_t(res.bytes.size()));res.bytes.insert(res.bytes.end(),file.second.begin(),file.second.end());}
 const uint32_t table=uint32_t(res.bytes.size());std::string names;
 for(size_t i=0;i<files.size();++i){res.u32(0).u32(uint32_t(files[i].second.size())).u32(offsets[i]).u32(0).u16(uint16_t(files[i].first.size())).u32(uint32_t(names.size()));names+=files[i].first;}
 res.bytes.insert(res.bytes.end(),names.begin(),names.end());const uint32_t length=uint32_t(names.size());std::memcpy(res.bytes.data()+8,&table,4);std::memcpy(res.bytes.data()+12,&length,4);
 const auto archive=ResArchive::fromBytes(std::move(res.bytes));return archive?Terrain::load(*archive,"height",false):nullptr;
}
}

EI_TEST_CASE(testNavHeightTerrain,"quantized height nearest corner cells and distinct rounding") {
 Grid grid;const std::vector<float> heights{0,0,0,8};CHECK(grid.build(1,1,2,511,heights));
 CHECK(grid.steps(0,0)==0);CHECK(grid.steps(1,0)==2);CHECK(grid.steps(0,1)==2);CHECK(grid.steps(1,1)==4);
 // At the quarter-quad centre bilinear height would be0.5. GetZValue is0.
 CHECK(grid.query(0.25,0.25)==0);CHECK(grid.query(0.75,0.75)==4);
 CHECK(Grid::cell(0)==0);CHECK(Grid::cell(0.5)==0);CHECK(Grid::cell(1.0)==2);CHECK(Grid::cell(1.5)==2);
 CHECK(Grid::cell(-0.01)==-1);CHECK(grid.query(-0.01,0.75)==0);CHECK(grid.query(1.0,0.75)==0);
 CHECK(grid.query(0.5,0.75)==2);CHECK(grid.query(0.50001,0.75)==4);
 CHECK(grid.build(1,1,2,511,std::vector<float>(4,0.5f)));CHECK(grid.query(0.25,0.25)==1);
 CHECK(!grid.build(1,1,2,511,std::vector<float>(3)));CHECK(grid.width()==0);
 CHECK(!grid.build(1,1,2,511,std::vector<float>(4,std::numeric_limits<float>::quiet_NaN())));
}

EI_TEST_CASE(testNavHeightDecoderSidecar,"quantized height raw decoder precision sidecar preserves movement") {
 const auto terrain=HeightDecodedTerrain();CHECK(terrain!=nullptr);if(!terrain)return;
 CHECK(terrain->heightSamples.size()==33*33);CHECK(terrain->heightSamples[0]==32767);CHECK(terrain->heightSamples[1]==32768);
 CHECK(terrain->heights[0]==164.49749755859375f);CHECK(terrain->heights[1]==164.5025177001953f);
 const auto originalHeights=terrain->heights;const float originalHeightAt=terrain->heightAt(0.25f,0.25f);
 Grid legacy,source;CHECK(legacy.build(32,32,33,329,terrain->heights));CHECK(source.build(*terrain));
 CHECK(legacy.baseSteps(0,0)==256);CHECK(source.baseSteps(0,0)==255);
 CHECK(terrain->heights==originalHeights);CHECK(terrain->heightAt(0.25f,0.25f)==originalHeightAt);
}

EI_TEST_CASE(testNavHeightRaster,"quantized BASE raster nearest even samples and overlaps") {
 auto grid=HeightFlat();const std::vector<sight::PartBox> boxes{{{-1,-1,-1},{1,1,2.5f},0}};
 auto footprint=grid.raster(boxes,{}, {2,2,0});CHECK(!footprint.empty());
 for(const auto& cell:footprint)CHECK(cell.second==2);
 grid.replaceFootprint(1,footprint);CHECK(grid.query(2.25,2.25)==2);
 auto upper=grid.raster({{{-1,-1,0},{1,1,7},0}}, {}, {2,2,0});grid.replaceFootprint(2,upper);CHECK(grid.query(2.25,2.25)==7);
 CHECK(grid.eraseFootprint(2));CHECK(grid.query(2.25,2.25)==2);
 CHECK(grid.eraseFootprint(1));CHECK(grid.query(2.25,2.25)==0);
 grid.replaceFootprint(3,{{999999,50}});CHECK(grid.eraseFootprint(3));CHECK(grid.floorCells()==0);
 auto zero=grid.raster({{{-1,-1,-1},{1,1,0.5f},0}}, {}, {2,2,0});CHECK(zero.empty());
 CHECK(grid.raster({{{-1,-1,0},{1,1,std::numeric_limits<float>::quiet_NaN()},0}}, {}, {2,2,0}).empty());
 auto maximum=grid.raster({{{-1,-1,0},{1,1,5000},0}}, {}, {2,2,0});CHECK(!maximum.empty());for(const auto& cell:maximum)CHECK(cell.second==1020);
}

EI_TEST_CASE(testNavHeightMorph,"quantized height authored BASE morph and moved origin") {
 auto grid=HeightFlat();const auto model=HeightModel(true);auto object=HeightObject(42);
 CHECK(grid.addObject(object,model)==42);CHECK(grid.query(2.25,2.25)==1);
 CHECK(grid.morphObject(42,1));CHECK(grid.query(2.25,2.25)==7);
 CHECK(grid.moveObject(42,{5,5,1}));CHECK(grid.query(2.25,2.25)==0);CHECK(grid.query(5.25,5.25)==8);
 CHECK(grid.morphObject(42,0));CHECK(grid.query(5.25,5.25)==2);
 CHECK(grid.removeObject(42));CHECK(grid.query(5.25,5.25)==0);
 object.kind="UNIT";CHECK(grid.addObject(object,model)==0);
 object.kind="OBJECT";object.parts={"BODY"};CHECK(navheight::floorBoxes(*model,object).empty());
 object.parts={"BASE_DECK"};CHECK(navheight::floorBoxes(*model,object).size()==1);
}

EI_TEST_CASE(testNavHeightSceneSave,"quantized height moved and removed scene memento survives rebuild") {
 auto first=HeightFlat();auto model=HeightModel();const auto a=HeightObject(11,2,2),b=HeightObject(12,5,5);
 first.addObject(a,model);first.addObject(b,model);first.moveObject(11,{4,3,4});first.removeObject(12);
 // Unmodelled script objects still need their move/removal state saved.
 first.moveObject(99,{1,1,2});first.removeObject(100);
 std::vector<navheight::ObjectChange> saved;for(const auto& row:first.changes())saved.push_back(row.second);
 auto loaded=HeightFlat();loaded.addObject(a,model);loaded.addObject(b,model);
 CHECK(loaded.query(2.25,2.25)==1&&loaded.query(5.25,5.25)==1);
 loaded.restoreChanges(saved);
 CHECK(loaded.query(2.25,2.25)==0);CHECK(loaded.query(4.25,3.25)==5);CHECK(loaded.query(5.25,5.25)==0);
 CHECK(loaded.changes().size()==4);if(loaded.changes().size()!=4)return;
 CHECK(loaded.changes().at(99).position->z==2);CHECK(loaded.changes().at(100).removed);
 // Old saves without a memento retain the authored scene.
 auto old=HeightFlat();old.addObject(a,model);old.restoreChanges({});CHECK(old.query(2.25,2.25)==1);
}

EI_TEST_CASE(testNavHeightFloorRay,"authored BASE ray uses exact front faces, footprint and object lifetime") {
 auto grid=HeightFlat();const auto model=HeightModel();
 auto lower=HeightObject(11),upper=HeightObject(12),roof=HeightObject(13);
 upper.position.z=2;roof.position.z=3;roof.parts={"ordinary_roof"};
 grid.addObject(lower,model);grid.addObject(upper,model);grid.addObject(roof,model);
 const Vec3 eye{1.2f,2,5},end{2.45f,2,0};
 const auto upperHit=grid.floorRayFraction(eye,end);
 CHECK(upperHit && near(float(*upperHit),0.4f));
 CHECK(grid.removeObject(12));
 const auto lowerHit=grid.floorRayFraction(eye,end);
 CHECK(lowerHit && near(float(*lowerHit),0.8f));
 CHECK(!grid.floorRayFraction(end,eye));
 CHECK(grid.floorRayFraction({3.2f,2,5},{3.2f,2,0}).has_value()); // native edge pad
 CHECK(!grid.floorRayFraction({3.4f,2,5},{3.4f,2,0})); // outside the padded rectangle
 CHECK(!grid.floorRayFraction({3.2f,3.2f,5},{3.2f,3.2f,0})); // inside rectangle, outside radius
 CHECK(grid.moveObject(11,{5,2,0}));
 CHECK(!grid.floorRayFraction(eye,end));
 CHECK(grid.floorRayFraction({5,2,5},{5,2,0}).has_value());
}

EI_TEST_CASE(testNavHeightFloorRaySlope,"authored BASE ray follows slope and excludes steep faces") {
 auto grid=HeightFlat();const auto model=HeightModel();
 auto shallow=HeightObject(11,2,2),steep=HeightObject(12,6,6);
 const float halfThirty=0.26179939f,halfFortyFive=0.39269908f;
 shallow.rotation={std::cos(halfThirty),std::sin(halfThirty),0,0};
 steep.rotation={std::cos(halfFortyFive),std::sin(halfFortyFive),0,0};
 grid.addObject(shallow,model);grid.addObject(steep,model);
 const auto slope=grid.floorRayFraction({2,2,4},{2,2,0});
 CHECK(slope && near(float(4.0-4.0 * (*slope)),1.1547005f));
 CHECK(!grid.floorRayFraction({6,6,4},{6,6,0}));
}

EI_TEST_CASE(testNavHeightFloorForStep,"Grid supports authored lower and upper decks without stepping through a ceiling") {
 auto grid=HeightFlat();const auto model=HeightModel();
 auto lower=HeightObject(11),upper=HeightObject(12,3.4f,2);
 upper.position.z=0.8f;
 CHECK(grid.addObject(lower,model)==11);
 CHECK(grid.addObject(upper,model)==12);
 CHECK(near(grid.walkableHeightForStep({1.25f,2,1},2.65f,2,0),1.f)); // ceiling starts over continuing lower deck
 CHECK(near(grid.walkableHeightForStep({2.65f,2,1},2.75f,2,0),1.f)); // ceiling already overhead
 CHECK(near(grid.walkableHeightForStep({2.65f,2,1.8f},2.75f,2,0),1.8f));
 CHECK(near(grid.walkableHeightForStep({0.45f,2,0},1.25f,2,0),1.f)); // ordinary approach onto an eligible deck
 CHECK(near(grid.walkableHeightForStep({5,2,0.25f},5.25f,2,0.3f),0.3f));
 CHECK(near(grid.walkableHeightForStep({2.65f,2,1},2.75f,2,1.2f),1.2f)); // terrain buries lower deck
}

EI_TEST_CASE(testBridgeFloorTransfer,"a step off the end of one bridge section reaches an overlapping higher section") {
 // The lowered stbr9 leaves a small lip above the fixed ramp. Its padded face is already under
 // the footprint before the ramp ends, in either direction (zone7 OB1, OB2 and OB3, GH-366).
 for(float direction:{-1.f,1.f})for(float lip:{.25f,.45f}){
  auto grid=HeightFlat();const auto model=HeightModel();
  auto ramp=HeightObject(12,4,4),deck=HeightObject(11,4+direction*2,4);
  ramp.position.z=4;deck.position.z=4+lip;
  grid.addObject(ramp,model);grid.addObject(deck,model);
  const Vec3 join{4+direction,4,5};
  const float end=4+direction*1.5f;
  CHECK(near(grid.walkableHeightForStep({4,4,5},join.x,4,0),5.f)); // still on the ramp
  CHECK(near(grid.walkableHeightForStep(join,end,4,0),5+lip)); // the ramp has ended
  CHECK(near(grid.walkableHeightForStep({end,4,5+lip},4+direction*2,4,0),5+lip));
  // No ramp under the feet: remain below an overhead deck, even at the same gap.
  CHECK(grid.removeObject(12));
  CHECK(near(grid.walkableHeightForStep(join,end,4,5),5.f));
  // A separate storey above an ending floor is still a ceiling.
  grid.addObject(ramp,model);deck.position.z=4.8f;CHECK(grid.moveObject(11,deck.position));
  CHECK(near(grid.walkableHeightForStep(join,end,4,0),0.f));
 }
}

EI_TEST_CASE(testBridgeFloorGap,"short steps span a narrow gap between adjacent floors but still leave real ledges") {
 auto grid=HeightFlat();const auto model=HeightModel();
 auto first=HeightObject(12,2,2),second=HeightObject(11,4.75f,2);
 first.position.z=4;second.position.z=4.4f;
 grid.addObject(first,model);grid.addObject(second,model);
 // Padded extents end at 3.3 and start at 3.45. No floor covers the centre of the seam.
 CHECK(near(grid.walkableHeight(3.38f,2,0),0.f));
 for(float direction:{1.f,-1.f}){
  Vec3 v=direction>0?Vec3{3.28f,2,5}:Vec3{3.47f,2,5.4f};
  for(int n=0;n<10;++n){
   const float x=v.x+.02f*direction;
   v={x,2,grid.walkableHeightForStep(v,x,2,0)};
   CHECK(v.z>=5.f && v.z<=5.4f);
  }
  CHECK(near(v.z,direction>0?5.4f:5.f));
 }
 CHECK(grid.moveObject(11,{5.25f,2,4.4f}));
 CHECK(near(grid.walkableHeightForStep({3.28f,2,5},3.32f,2,0),0.f));
 CHECK(near(grid.walkableHeightForStep({3.28f,2,5},3.32f,2,4.8f),4.8f));
}

EI_TEST_CASE(testObjectHeightComposition,"map-object GetZ query plus relativeZ rounds once after addition") {
 const double halfway=1.0+std::ldexp(1.0,-24);const float z=std::ldexp(1.0f,-24);
 CHECK(navheight::objectHeight(halfway,z)==std::nextafter(1.0f,2.0f));
 CHECK(static_cast<float>(halfway)+z!=navheight::objectHeight(halfway,z));
 CHECK(navheight::objectHeight(33.525440313111545,-.3f)==static_cast<float>(33.525440313111545+double(-.3f)));
 CHECK(navheight::objectHeight(0,2.5f)==2.5f);
 auto grid=HeightFlat();auto model=HeightModel(true);auto object=HeightObject(42);grid.addObject(object,model);
 CHECK(navheight::objectHeight(grid.query(2.25,2.25),.25f)==1.25f);
 grid.morphObject(42,1);CHECK(navheight::objectHeight(grid.query(2.25,2.25),.25f)==7.25f);
}
