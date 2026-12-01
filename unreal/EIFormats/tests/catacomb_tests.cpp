#include "../EIFormats_catacomb.h"
#include "../EIFormats_arena_terrain.h"
#include "ei_test.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr int64_t LiftId=2240358;
const std::vector<int64_t> LeftFrame{1983521,2251725,2040961,2069726,2098507,2127311},RightFrame{2251724,2251726,2251727,2280587,2309456,2338345},LeftCargo{2338355,1052297},RightCargo{2338351,2338352,2171692,2206284,2338348};
ei::Mob LayoutMob()
{
 ei::Mob mob;mob.scriptText="original mover must remain byte-identical";
 const auto add=[&](int64_t id,const char* model,ei::Vec3 p){ei::MobObject object;object.nid=uint32_t(id);object.kind=id==LiftId||id==338779||id==1357456?"LEVER":"OBJECT";object.templ=model;object.position=p;object.complexion={0,1,0};object.name="retain authored name";object.texture="retain texture";object.rotation={.5f,.5f,.5f,.5f};mob.objects.push_back(object);};
 add(LiftId,"stbr6",{30.722f,60.451f,-.3f});add(338779,"stst58",{29.62972f,61.67737f,.2f});add(1357456,"stst58",{29.66708f,62.68576f,.2f});
 for(const auto& group:{LeftFrame,RightFrame,LeftCargo,RightCargo})for(int64_t id:group)add(id,std::find(LeftCargo.begin(),LeftCargo.end(),id)!=LeftCargo.end()?"stst82":"stst83",{31,60,.5f});
 add(123,"custom",{2,3,4});return mob;
}
ei::Terrain LayoutTerrain()
{
 ei::Bytes header(38,0);const uint32_t magic=ei::Terrain::MP_MAGIC,textureSize=256,tileSize=64;std::memcpy(header.data(),&magic,4);std::memcpy(header.data()+20,&textureSize,4);std::memcpy(header.data()+28,&tileSize,4);
 auto loaded=ei::arena::courtyardHeader(header,false);CHECK(loaded!=nullptr);if(!loaded)return {};
 ei::Terrain terrain=std::move(*loaded);terrain.maxAltitude=64;terrain.heights.resize(65*65);terrain.heightSamples.clear();
 for(int y=0;y<65;++y)for(int x=0;x<65;++x)terrain.heights[size_t(y)*65+size_t(x)]=float(x)*.125f+float(y)*.0625f;
 return terrain;
}
bool SamePos(const ei::Vec3& a,const ei::Vec3& b){return a.x==b.x&&a.y==b.y&&a.z==b.z;}
ei::MobObject& Record(ei::Mob& mob,int64_t id){return *std::find_if(mob.objects.begin(),mob.objects.end(),[&](const auto& o){return o.nid==id;});}
}

EI_TEST_CASE(testCatacombLayout,"authored Catacomb layout preserves mover identity frame height and cargo slope")
{
 auto mob=LayoutMob();const auto terrain=LayoutTerrain();const auto before=mob;const auto changed=ei::catacomb::apply(true,"zone1dun2","zone1dun2",mob,terrain);
 CHECK(changed.size()==2 && SamePos(Record(mob,LiftId).position,before.objects[0].position));
 CHECK(Record(mob,LiftId).complexion.x==0 && Record(mob,LiftId).complexion.y==2.1f && Record(mob,LiftId).complexion.z==0);
 CHECK(mob.scriptText==before.scriptText && mob.objects.size()==before.objects.size());
 for(size_t i=0;i<mob.objects.size();++i)
 {const auto& a=before.objects[i];const auto& b=mob.objects[i];CHECK(a.kind==b.kind && a.templ==b.templ && a.name==b.name && a.texture==b.texture && a.rotation.w==b.rotation.w && a.rotation.x==b.rotation.x && a.rotation.y==b.rotation.y && a.rotation.z==b.rotation.z);}
 for(int64_t id:LeftFrame)CHECK(Record(mob,id).position.x==30 && near(Record(mob,id).position.z,.625f));
 for(int64_t id:RightFrame)CHECK(Record(mob,id).position.x==32 && near(Record(mob,id).position.z,.375f));
 for(int64_t id:LeftCargo)CHECK(Record(mob,id).position.x==30 && Record(mob,id).position.z==.5f);
 for(int64_t id:RightCargo)CHECK(Record(mob,id).position.x==32 && Record(mob,id).position.z==.5f);
 CHECK(SamePos(Record(mob,123).position,{2,3,4}));const auto again=ei::catacomb::apply(true,"zone1dun2","zone1dun2",mob,terrain);CHECK(again.empty());
}

EI_TEST_CASE(testCatacombGates,"authored Catacomb gates leave base custom missing and already widened data intact")
{
 const auto terrain=LayoutTerrain();
 for(int mode=0;mode<8;++mode)
 {
  auto mob=LayoutMob();if(mode==3)Record(mob,LiftId).complexion.y=2.1f;else if(mode==4)Record(mob,338779).position.x+=.01f;else if(mode==5)Record(mob,1983521).templ="custom-frame";else if(mode==6)mob.objects.erase(mob.objects.begin()+20);else if(mode==7)Record(mob,LiftId).complexion.x=.01f;
  const auto before=mob;const auto changes=ei::catacomb::apply(mode!=0,mode==1?"zone1dun1":"zone1dun2",mode==2?"custom":"zone1dun2",mob,terrain);
  CHECK(changes.empty() && mob.scriptText==before.scriptText && mob.objects.size()==before.objects.size());
  for(size_t i=0;i<mob.objects.size();++i)CHECK(SamePos(mob.objects[i].position,before.objects[i].position)&&SamePos(mob.objects[i].complexion,before.objects[i].complexion));
 }
}

EI_TEST_CASE(testCatacombSavedPosition,"authored switch saved and scripted coordinates migrate once while custom XY remains")
{
 auto mob=LayoutMob();const auto moves=ei::catacomb::apply(true,"zone1dun2","zone1dun2",mob,LayoutTerrain());
 for(const auto& item:moves)
 {
  const auto& move=item.second;for(float z:{move.before.z,7.25f,28.654f})
  {const ei::Vec3 input{move.before.x,move.before.y,z};const auto once=ei::catacomb::movedPosition(moves,item.first,input);CHECK(once.x==move.after.x && near(once.z,z+move.after.z-move.before.z));CHECK(SamePos(once,ei::catacomb::movedPosition(moves,item.first,once)));}
  const ei::Vec3 custom{move.before.x+.01f,move.before.y+.02f,7.25f};CHECK(SamePos(custom,ei::catacomb::movedPosition(moves,item.first,custom)));
  CHECK(SamePos(move.after,ei::catacomb::movedPosition(moves,item.first,move.after)));
  const ei::Vec3 nearOld{std::nextafter(move.before.x,INFINITY),move.before.y,7.25f};CHECK(ei::catacomb::movedPosition(moves,item.first,nearOld).x<move.before.x-.8f);
 }
 const ei::Vec3 p{1,2,3};CHECK(SamePos(p,ei::catacomb::movedPosition(moves,LiftId,p)));
}

EI_TEST_CASE(testCatacombSourceHeight,"authored layout height compensation uses original decoder samples without changing movement terrain")
{
 auto terrain=LayoutTerrain();std::fill(terrain.heights.begin(),terrain.heights.end(),0.f);terrain.heightSamples.resize(65*65);
 for(int y=0;y<65;++y)for(int x=0;x<65;++x)terrain.heightSamples[size_t(y)*65+size_t(x)]=uint16_t(x*100+y*20);
 auto mob=LayoutMob();ei::catacomb::apply(true,"zone1dun2","zone1dun2",mob,terrain);
 const float a=float(double(31*100+60*20)*(64./65535.)),b=float(double(30*100+60*20)*(64./65535.));
 CHECK(Record(mob,1983521).position.z==float(.5+double(a)-double(b)));
 CHECK(terrain.heightAt(31,60)==0 && terrain.heights[60*65+31]==0);
}

EI_TEST_CASE(testCatacombRecallSource,"authored recall requires exact official campaign map script and template")
{
 const std::string raw="d5f3a9e451ed98205459da0ad781c13130d88fee0c140e5d5908df281439329b",ast="04c576995e84bddf601f29ee1f2a38946d049ce64d50ea4c34b50b9d27f9b07b";
 CHECK(ei::catacomb::recallSource(true,"gz1d2","zone1dun2","zone1dun2",raw,ast,"stbr6"));
 for(int mode=0;mode<7;++mode)CHECK(!ei::catacomb::recallSource(mode!=0,mode==1?"gz1h":"gz1d2",mode==2?"custom":"zone1dun2",mode==3?"custom":"zone1dun2",mode==4?raw+"x":raw,mode==5?ast+"x":ast,mode==6?"custom":"stbr6"));
}
EI_TEST_CASE(testCatacombRecallReadiness,"authored recall waits for consumed starter idle controls and actual lower stop")
{
 CHECK(ei::catacomb::recallAvailable(true,true,false,0,0,-.3f));
 for(int mode=0;mode<7;++mode)CHECK(!ei::catacomb::recallAvailable(mode!=0,mode!=1,mode==2,mode==3?1:mode==4?-1:0,mode==5?1:0,mode==6?28.654f:-.3f));
 CHECK(ei::catacomb::recallAvailable(true,true,false,0,0,-.300009f));
 CHECK(!ei::catacomb::recallAvailable(true,true,false,0,0,-.30002f));
}
EI_TEST_CASE(testCatacombRecallPermission,"authored recall permission stays explicit and ordinary exhausted levers remain consumed")
{
 ei::play::Lever lever;lever.states=2;lever.state=0;lever.enabled=true;
 CHECK(ei::catacomb::recallUsable(lever,true,false));
 ei::play::leverSetState(lever,-1);ei::catacomb::consumeUse(lever,true);
 CHECK(lever.enabled && !ei::catacomb::recallUsable(lever,true,false));
 CHECK(ei::catacomb::recallUsable(lever,true,true));
 lever.enabled=false;CHECK(!ei::catacomb::recallUsable(lever,true,true));
 ei::catacomb::consumeUse(lever,true);CHECK(!lever.enabled); // old explicit false is never healed
 for(bool cycled:{false,true})for(int states:{1,2,3})for(int state=0;state<states;++state)
 {
  lever.enabled=true;lever.cycled=cycled;lever.states=states;lever.state=state;
  CHECK(ei::catacomb::recallUsable(lever,false,false)==ei::play::leverUsable(lever));
  ei::catacomb::consumeUse(lever,false);CHECK(!lever.enabled && !ei::catacomb::recallUsable(lever,false,true));
  ei::play::leverSetState(lever,0);CHECK(!lever.enabled); // script reset never restores permission
 }
 lever.enabled=true;lever.states=2;lever.state=0;lever.science={0,0,0};CHECK(!ei::catacomb::recallUsable(lever,true,true));
 lever.state=1;CHECK(ei::catacomb::recallUsable(lever,true,true)); // source endpoint branch precedes science
 CHECK(!ei::catacomb::recallUsable(lever,false,true));
}

EI_TEST_CASE(testLeverLegacyGodotUse, "AUD-5b3fb82: a legacy Godot lever row is used up at its end") {
	// Resolved against the mechanism: a chest at its last state is used up (before: usable again).
	ei::play::Lever chest;
	chest.states = 2;
	chest.state = 1;
	CHECK(!ei::play::leverLegacyEnabled(chest, true, false));
	chest.state = 0;
	CHECK(ei::play::leverLegacyEnabled(chest, true, false));  // not at its end: as saved
	CHECK(!ei::play::leverLegacyEnabled(chest, false, false));
	ei::play::Lever single;
	single.states = 1;
	CHECK(!ei::play::leverLegacyEnabled(single, true, false));
	ei::play::Lever three;
	three.states = 3;
	three.state = 1;
	CHECK(ei::play::leverLegacyEnabled(three, true, false));
	three.state = 2;
	CHECK(!ei::play::leverLegacyEnabled(three, true, false));
	ei::play::Lever cycling = three;
	cycling.cycled = true;
	CHECK(ei::play::leverLegacyEnabled(cycling, true, false));  // a cycling switch at its last state still turns
	chest.state = 1;
	CHECK(ei::play::leverLegacyEnabled(chest, true, true));  // the Catacombs recall switch keeps its flag
}
