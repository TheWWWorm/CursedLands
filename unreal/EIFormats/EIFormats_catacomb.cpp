#include "EIFormats_catacomb.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace ei::catacomb {
namespace {
constexpr int64_t CatacombLift=2240358;
constexpr std::array<int64_t,2> CatacombSwitches{{338779,1357456}};
constexpr std::array<int64_t,6> CatacombLeftFrame{{1983521,2251725,2040961,2069726,2098507,2127311}};
constexpr std::array<int64_t,6> CatacombRightFrame{{2251724,2251726,2251727,2280587,2309456,2338345}};
constexpr std::array<int64_t,2> CatacombLeftCargo{{2338355,1052297}};
constexpr std::array<int64_t,5> CatacombRightCargo{{2338351,2338352,2171692,2206284,2338348}};
bool CatacombVectorNear(const Vec3& a,const Vec3& b)
{
 const auto near=[](float x,float y){return x==y || std::abs(x-y)<std::max(0.00001f,std::abs(x)*0.00001f);};
 return near(a.x,b.x)&&near(a.y,b.y)&&near(a.z,b.z);
}
bool CatacombScalarNear(float a,float b)
{
 // GDScript's free is_equal_approx accepts binary64 scalars even when
 // they came from a float32 Vector3 component (unlike Vector3's method).
 return a==b || std::abs(double(a)-double(b))<std::max(0.00001,std::abs(double(a))*0.00001);
}
double CatacombLerp(double a,double b,double weight)
{
 volatile double difference=b-a;volatile double product=difference*weight;return a+product;
}
double CatacombSourceHeight(const Terrain& terrain,double x,double y)
{
 const int w=terrain.gridWidth(),h=terrain.sectorsY*Terrain::SECTOR+1;
 if(w<2||h<2||terrain.heights.size()<size_t(w)*size_t(h))return 0;
 x=std::clamp(x,0.0,double(w)-1.001);y=std::clamp(y,0.0,double(h)-1.001);
 const int ix=int(x),iy=int(y);const double fx=x-ix,fy=y-iy;const size_t i=size_t(iy)*size_t(w)+size_t(ix);
 const bool raw=terrain.heightSamples.size()==terrain.heights.size();
 const auto vertex=[&](size_t index){return double(raw?float(double(terrain.heightSamples[index])*(double(terrain.maxAltitude)/65535.0)):terrain.heights[index]);};
 return CatacombLerp(CatacombLerp(vertex(i),vertex(i+1),fx),CatacombLerp(vertex(i+size_t(w)),vertex(i+size_t(w)+1),fx),fy);
}
}

Relocations apply(bool astral,const std::string& mapName,const std::string& mobName,Mob& mob,const Terrain& terrain)
{
 if(!astral||mapName!="zone1dun2"||mobName!=mapName)return {};
 std::map<int64_t,MobObject*> objects;for(auto& object:mob.objects)objects[object.nid]=&object;
 const auto expected=[&](int64_t id,const char* templ,const Vec3& position){const auto found=objects.find(id);return found!=objects.end()&&found->second->templ==templ&&CatacombVectorNear(found->second->position,position);};
 if(!expected(CatacombLift,"stbr6",{30.722f,60.451f,-.3f})||!expected(338779,"stst58",{29.62972f,61.67737f,.2f})||!expected(1357456,"stst58",{29.66708f,62.68576f,.2f}))return {};
 if(!CatacombVectorNear(objects.at(CatacombLift)->complexion,{0,1,0}))return {};
 const auto templates=[&](const auto& ids,const char* name){for(int64_t id:ids){const auto found=objects.find(id);if(found==objects.end()||found->second->templ!=name)return false;}return true;};
 if(!templates(CatacombLeftFrame,"stst83")||!templates(CatacombRightFrame,"stst83")||!templates(CatacombLeftCargo,"stst82")||!templates(CatacombRightCargo,"stst83"))return {};
 objects.at(CatacombLift)->complexion={0,2.1f,0};Relocations relocated;
 const auto shift=[&](const auto& ids,double dx,bool preserveHeight,bool controls)
 {
  for(int64_t id:ids)
  {
   auto& object=*objects.at(id);const Vec3 before=object.position;Vec3 after=before;after.x=float(double(before.x)+dx);
   if(preserveHeight){volatile double difference=CatacombSourceHeight(terrain,before.x,before.y)-CatacombSourceHeight(terrain,after.x,after.y);after.z=float(double(before.z)+difference);}
   object.position=after;if(controls)relocated[id]={before,after};
  }
 };
 shift(CatacombSwitches,-.9,true,true);shift(CatacombLeftFrame,-1,true,false);shift(CatacombRightFrame,1,true,false);
 shift(CatacombLeftCargo,-1,false,false);shift(CatacombRightCargo,1,false,false);return relocated;
}

bool recallSource(bool astral,const std::string& zone,const std::string& map,const std::string& mob,
 const std::string& rawScript,const std::string& canonicalProgram,const std::string& liftTemplate)
{
 return astral && zone=="gz1d2" && map=="zone1dun2" && mob==map && liftTemplate=="stbr6"
  && rawScript=="d5f3a9e451ed98205459da0ad781c13130d88fee0c140e5d5908df281439329b"
  && canonicalProgram=="04c576995e84bddf601f29ee1f2a38946d049ce64d50ea4c34b50b9d27f9b07b";
}
bool recallAvailable(bool recognized,bool hasOriginalThreads,bool initialCallActive,int upState,int downState,float liftZ)
{
 // GDScript is_equal_approx on the source float32 position widened to double.
 return recognized && hasOriginalThreads && !initialCallActive && upState==0 && downState==0
  && std::abs(double(liftZ)+.3)<std::max(.00001,std::abs(double(liftZ))*.00001);
}
bool recallUsable(const play::Lever& lever,bool recallSwitch,bool available)
{
 if(!lever.enabled)return false;
 if(recallSwitch && lever.state>=lever.states-1)return available;
 return play::leverUsable(lever);
}
void consumeUse(play::Lever& lever,bool recallSwitch)
{
 // The original consumes every successful use. Godot's explicit authored
 // recall exception retains permission; script SetState never restores it.
 if(!recallSwitch)lever.enabled=false;
}

Vec3 movedPosition(const Relocations& relocated,int64_t nid,const Vec3& position)
{
 const auto found=relocated.find(nid);if(found==relocated.end())return position;const auto& move=found->second;
 if(!CatacombScalarNear(position.x,move.before.x)||!CatacombScalarNear(position.y,move.before.y))return position;
 volatile float dx=move.after.x-move.before.x,dy=move.after.y-move.before.y,dz=move.after.z-move.before.z;
 return {position.x+dx,position.y+dy,position.z+dz};
}
}
