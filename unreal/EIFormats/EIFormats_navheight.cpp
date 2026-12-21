#include "EIFormats_navheight.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <limits>
#include <set>

namespace ei::navheight {
float objectHeight(double queryHeight,float relativeZ) {return static_cast<float>(queryHeight+static_cast<double>(relativeZ));}
namespace {
constexpr int HeightCorners[8][3]={{1,0,0},{0,0,0},{0,1,0},{0,1,1},{1,1,1},{1,0,1},{1,0,0},{0,0,0}};
constexpr float HeightNormals[6][3]={{0,0,-1},{-1,0,0},{0,1,0},{0,0,1},{1,0,0},{0,-1,0}};
int HeightRoundEven(double value){const double low=std::floor(value),part=value-low;const int base=int(low);return base+(part>0.5||(part==0.5&&(base&1)));}
int HeightRoundAway(double value){return int(value>=0?std::floor(value+0.5):std::ceil(value-0.5));}
Vec3 HeightAdd(const Vec3& a,const Vec3& b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 HeightSub(const Vec3& a,const Vec3& b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vec3 HeightScale(const Vec3& a,float value){return {a.x*value,a.y*value,a.z*value};}
Vec3 HeightBone(const std::vector<float>& bone,const Vec3& c){
 if(bone.size()<24)return {};
 const auto lerp=[](double a,double b,double weight){return a+(b-a)*weight;};
 const auto blend=[&](size_t p){
  const double low=lerp(lerp(bone[p],bone[p+3],c.y),lerp(bone[p+6],bone[p+9],c.y),c.x);
  const double high=lerp(lerp(bone[p+12],bone[p+15],c.y),lerp(bone[p+18],bone[p+21],c.y),c.x);
  return float(lerp(low,high,c.z));
 };
 return {blend(0),blend(1),blend(2)};
}
struct HeightBasis {
 Vec3 x,y,z;
 explicit HeightBasis(const Quat& q):x(rotate(q,{1,0,0})),y(rotate(q,{0,1,0})),z(rotate(q,{0,0,1})){}
 Vec3 apply(const Vec3& v) const{return {x.x*v.x+y.x*v.y+z.x*v.z,x.y*v.x+y.y*v.y+z.y*v.z,x.z*v.x+y.z*v.y+z.z*v.z};}
};

void PlaceCorners(const sight::PartBox& box, const HeightBasis& basis, const Vec3& base, Vec3 (&points)[8]) {
 for (int k = 0; k < 8; ++k) {
  points[k] = HeightAdd(basis.apply({HeightCorners[k][0] ? box.hi.x : box.lo.x,
   HeightCorners[k][1] ? box.hi.y : box.lo.y, HeightCorners[k][2] ? box.hi.z : box.lo.z}), base);
 }
}

double Dot(const Vec3& a, const Vec3& b) {
 return double(a.x) * b.x + double(a.y) * b.y + double(a.z) * b.z;
}

struct FloorPart {
 sight::PartBox box;
 Vec3 centre;
 float radius;
 size_t index;
};

std::vector<FloorPart> FloorParts(const FigModel& model,const MobObject& record,std::optional<float> morph){
 std::vector<FloorPart> out;
 if(record.kind=="UNIT")return out;
 Vec3 c=record.complexion;if(morph&&*morph>=0)c.x=*morph;
 std::map<std::string,Vec3> offsets;
 std::set<std::string> shown;
 for(auto name:record.parts){for(char& ch:name)ch=char(std::tolower(uint8_t(ch)));shown.insert(std::move(name));}
 for(size_t index=0; index<model.parts.size(); ++index){
  const auto& part=model.parts[index];
  Vec3 offset=HeightBone(part.bone,c);auto parent=offsets.find(part.parent);if(parent!=offsets.end())offset=HeightAdd(parent->second,offset);
  offsets[part.name]=offset;
  if(!part.hasFig||part.name.rfind("base",0)!=0||(!shown.empty()&&!shown.count(part.name)))continue;
  const auto box=sight::figBox(part.fig,c);if(!box.valid)continue;
  const Vec3 origin=HeightAdd(offset,box.centre);
  out.push_back({{HeightAdd(origin,box.min),HeightAdd(origin,box.max),0},origin,box.radius,index});
 }
 return out;
}
}

std::vector<sight::PartBox> floorBoxes(const FigModel& model,const MobObject& record,std::optional<float> morph){
 std::vector<sight::PartBox> out;
 for (const FloorPart& part : FloorParts(model, record, morph)) out.push_back(part.box);
 return out;
}

bool Grid::build(const Terrain& terrain){return build(terrain.sectorsX*Terrain::SECTOR,terrain.sectorsY*Terrain::SECTOR,terrain.gridWidth(),terrain.maxAltitude,terrain.heights,terrain.heightSamples);}
bool Grid::build(int quadsX,int quadsY,int vertexWidth,double maxAltitude,const std::vector<float>& heights,const std::vector<uint16_t>& rawSamples){
 *this=Grid{};
 if(quadsX<=0||quadsY<=0||vertexWidth<quadsX+1||size_t(quadsY+1)*size_t(vertexWidth)>heights.size()||quadsX>32767||quadsY>32767||!std::isfinite(maxAltitude))return false;
 width_=quadsX*2;height_=quadsY*2;altitude_=maxAltitude>0?511.0/maxAltitude:1.0;
 const size_t n=size_t(width_)*size_t(height_);baseHeight_.resize(n);baseSteps_.resize(n);
 const bool raw=rawSamples.size()==heights.size();
 const auto vertex=[&](size_t i){return raw?float(double(rawSamples[i])*(maxAltitude/65535.0)):heights[i];};
 for(int cy=0;cy<height_;++cy)for(int cx=0;cx<width_;++cx){
  const size_t vi=size_t(cy>>1)*size_t(vertexWidth)+size_t(cx>>1);
  const int nx=cx&1,ny=(cy&1)?vertexWidth:0;
  const double gz=double(vertex(vi+ny+nx))*0.5+(double(vertex(vi+ny+1-nx))+double(vertex(vi+vertexWidth-ny+nx)))*0.25;
  const double quantized=gz*altitude_;if(!std::isfinite(quantized)||std::abs(quantized)>2147483646.0){*this=Grid{};return false;}
  const size_t i=size_t(cy)*size_t(width_)+size_t(cx);baseHeight_[i]=float(gz);baseSteps_[i]=HeightRoundAway(quantized);
 }
 steps_=baseSteps_;return true;
}
int Grid::cell(double coordinate){
 if(!std::isfinite(coordinate)||coordinate>1e8||coordinate<-1e8)return std::numeric_limits<int>::min();
 return HeightRoundEven(coordinate/0.5-0.5);
}
double Grid::query(double x,double y) const{const int cx=cell(x),cy=cell(y);return in(cx,cy)?double(steps_[size_t(cy)*size_t(width_)+size_t(cx)])/altitude_:0.0;}
int32_t Grid::steps(int cx,int cy) const{return in(cx,cy)?steps_[size_t(cy)*size_t(width_)+size_t(cx)]:0;}
int32_t Grid::baseSteps(int cx,int cy) const{return in(cx,cy)?baseSteps_[size_t(cy)*size_t(width_)+size_t(cx)]:0;}

Footprint Grid::raster(const std::vector<sight::PartBox>& parts,const Quat& rotation,const Vec3& base) const{
 struct Span {int32_t bottom=0,top=0;};std::map<size_t,Span> list;const HeightBasis basis(rotation);
 const auto finite=[](const Vec3& value){return std::isfinite(value.x)&&std::isfinite(value.y)&&std::isfinite(value.z);};
 if(!finite(base)||!finite(basis.x)||!finite(basis.y)||!finite(basis.z))return {};
 for(const auto& box:parts){
  if(!finite(box.lo)||!finite(box.hi)||box.lo.x>box.hi.x||box.lo.y>box.hi.y||box.lo.z>box.hi.z)continue;
  Vec3 points[8];
  PlaceCorners(box, basis, base, points);
  for(int face=0;face<6;++face){
   const bool top=basis.apply({HeightNormals[face][0],HeightNormals[face][1],HeightNormals[face][2]}).z>0;
   const auto o=points[face+1],a=HeightSub(points[face],o),b=HeightSub(points[face+2],o);
   const double wantedA=double(std::sqrt(a.x*a.x+a.y*a.y))*3.0,wantedB=double(std::sqrt(b.x*b.x+b.y*b.y))*3.0;
   if(!std::isfinite(wantedA)||!std::isfinite(wantedB)||wantedA>2147483644.0||wantedB>2147483644.0)continue;
   const int na=HeightRoundAway(wantedA)+2,nb=HeightRoundAway(wantedB)+2;
   const Vec3 da{a.x/na,a.y/na,a.z/na},db{b.x/nb,b.y/nb,b.z/nb};
   for(int ia=0;ia<na;++ia){
    const auto pa=HeightAdd(HeightAdd(o,HeightScale(da,float(ia)+0.5f)),HeightScale(db,0.5f));
    for(int ib=0;ib<nb;++ib){
     const double px=(double(pa.x)+double(db.x)*ib)/0.5,py=(double(pa.y)+double(db.y)*ib)/0.5;
     if(!std::isfinite(px)||!std::isfinite(py)||px<0||py<0||px>=width_||py>=height_)continue;
     const int cx=int(std::floor(px)),cy=int(std::floor(py));
     const float scaled=float((double(pa.z)+double(db.z)*ib)*altitude_);
     if(!std::isfinite(scaled))continue;
     const int32_t sample=scaled<=0?0:scaled>=1020?1020:HeightRoundEven(scaled);
     const size_t index=size_t(cy)*size_t(width_)+size_t(cx);
     auto [it,made]=list.try_emplace(index,top?Span{0x7fffffff,sample}:Span{sample,0});if(made)continue;
     if(top)it->second.top=std::max(it->second.top,sample);else it->second.bottom=std::min(it->second.bottom,sample);
    }
   }
  }
 }
 Footprint out;for(const auto& row:list)if(row.second.bottom<row.second.top)out.emplace(row.first,row.second.top);return out;
}
void Grid::applyFloor(size_t index){
 const auto found=floors_.find(index);if(found==floors_.end()||found->second.empty()){steps_[index]=baseSteps_[index];return;}
 int32_t top=0;for(const auto& floor:found->second)top=std::max(top,floor.second);
 const float h=float(std::max(double(baseHeight_[index]),double(top)/altitude_));steps_[index]=HeightRoundAway(double(h)*altitude_);
}
void Grid::replaceFootprint(int64_t key,Footprint footprint){
 for(auto it=footprint.begin();it!=footprint.end();)if(it->first>=steps_.size()||it->second<0||it->second>1020)it=footprint.erase(it);else ++it;
 std::set<size_t> changed;
 auto old=footprints_.find(key);if(old!=footprints_.end())for(const auto& row:old->second){auto cell=floors_.find(row.first);if(cell!=floors_.end()){cell->second.erase(key);if(cell->second.empty())floors_.erase(cell);}changed.insert(row.first);}
 for(const auto& row:footprint)if(row.first<steps_.size()){floors_[row.first][key]=row.second;changed.insert(row.first);}
 footprints_[key]=std::move(footprint);for(auto index:changed)applyFloor(index);
}
bool Grid::eraseFootprint(int64_t key){if(!footprints_.count(key))return false;replaceFootprint(key,{});footprints_.erase(key);return true;}
void Grid::refreshObject(int64_t key,const Object& object){
 ++objectRefreshes_;
 const auto& position=object.record.position;const int cx=cell(position.x),cy=cell(position.y);
 const Vec3 base{position.x,position.y,float(double(position.z)+double(baseSteps(cx,cy))/altitude_)};
 const HeightBasis basis(object.record.rotation);
 std::vector<sight::PartBox> boxes;
 std::vector<FloorFace> faces;
 for (const FloorPart& part : FloorParts(*object.model, object.record, object.morph)) {
  boxes.push_back(part.box);
  const auto& box = part.box;
  if (!(part.radius > 0.0f) || box.lo.x > box.hi.x || box.lo.y > box.hi.y || box.lo.z > box.hi.z) continue;
  const Vec3 centre = HeightAdd(basis.apply(part.centre), base);
  Vec3 corners[8];
  PlaceCorners(box, basis, base, corners);
  for (int k = 0; k < 6; ++k) {
   const Vec3 normal = basis.apply({HeightNormals[k][0], HeightNormals[k][1], HeightNormals[k][2]});
   // 560650: only sufficiently upward faces contribute to ground picking.
   if (!(normal.z >= 0.8f)) continue;
   const Vec3 origin = corners[k + 1];
   const Vec3 a = HeightSub(corners[k], origin), b = HeightSub(corners[k + 2], origin);
   const float lengthA = float(std::sqrt(Dot(a, a))), lengthB = float(std::sqrt(Dot(b, b)));
   if (!(lengthA > 0.0f && lengthB > 0.0f)) continue;
   faces.push_back({centre, origin, normal, HeightScale(a, 1.0f / lengthA), HeightScale(b, 1.0f / lengthB),
                    part.radius, lengthA, lengthB, part.index, k});
  }
 }
 replaceFootprint(key, raster(boxes, object.record.rotation, base));
 if (faces.empty()) {
  if (floorFaces_.erase(key)) ++floorRevision_;
 } else {
  floorFaces_[key] = std::move(faces);
  ++floorRevision_;
 }
}

bool Grid::FloorFace::contains(const Vec3& point) const {
 const double dx = double(point.x) - centre.x, dy = double(point.y) - centre.y;
 if (dx * dx + dy * dy > double(radius) * radius) return false;
 const Vec3 offset = HeightSub(point, origin);
 const double a = Dot(offset, axisA), b = Dot(offset, axisB);
 // 561150: the padded rectangle and its independent XY radius gate.
 return a >= -0.5 && b >= -0.5 && a <= double(lengthA) + 0.5 && b <= double(lengthB) + 0.5;
}

std::optional<float> Grid::FloorFace::heightAt(float x, float y) const {
 const double z = origin.z -
  ((double(x) - origin.x) * normal.x + (double(y) - origin.y) * normal.y) / normal.z;
 const Vec3 point{x, y, float(z)};
 return contains(point) ? std::optional<float>(point.z) : std::nullopt;
}

std::optional<FloorContact> Grid::nearestFloor(float x, float y, float height, float tolerance) const {
 std::optional<FloorContact> nearest;
 float gap = tolerance;
 for (const auto& [object, faces] : floorFaces_) for (const FloorFace& face : faces) {
  if (const auto z = face.heightAt(x, y)) {
   const float distance = std::abs(height - *z);
   if (distance <= gap) {
    nearest = FloorContact{{object, face.part, face.face}, *z};
    gap = distance;
   }
  }
 }
 return nearest;
}

std::optional<float> Grid::floorHeight(float x, float y, FloorSurface surface) const {
 const auto object = floorFaces_.find(surface.object);
 if (object == floorFaces_.end()) return std::nullopt;
 for (const FloorFace& face : object->second) {
  if (face.part == surface.part && face.face == surface.face) return face.heightAt(x, y);
 }
 return std::nullopt;
}

float Grid::walkableHeight(float x, float y, float terrainHeight) const {
 float height = terrainHeight;
 for (const auto& entry : floorFaces_) for (const FloorFace& face : entry.second) {
  if (const auto z = face.heightAt(x, y)) height = std::max(height, *z);
 }
 return height;
}

float Grid::walkableHeightForStep(const Vec3& from, float x, float y, float terrainHeight) const {
 // Preserve the movement probe's reach and use the same contact band as an idle rider.
 constexpr float MaxRise = 1.5f, MaxDrop = 8.0f, ContactBand = 0.2f;
 // At a joint the padded BASE faces can overlap by up to a cell. On the lowered zone7 bridges
 // the next section is up to 0.49 m above the departing one at the previous sample (GH-366).
 constexpr float MaxLip = 0.5f;
 float height = terrainHeight;
 std::optional<float> continuous, joint;
 float contactDistance = ContactBand;
 for (const auto& entry : floorFaces_) for (const FloorFace& face : entry.second) {
  const auto next = face.heightAt(x, y);
  if (!next || *next < terrainHeight || *next > from.z + MaxRise || *next < from.z - MaxDrop) continue;
  const auto previous = face.heightAt(from.x, from.y);
  if (previous) {
   if (*previous > from.z + ContactBand) {
    if (*previous <= from.z + MaxLip && (!joint || *next < *joint)) joint = *next;
    continue;
   }
   const float distance = std::abs(*previous - from.z);
   if (distance <= contactDistance) {
    continuous = *next;
    contactDistance = distance;
   }
  }
  height = std::max(height, *next);
 }
 // Keep a continuing support when a separate higher deck starts over it.
 if (continuous) return height > *continuous + ContactBand ? *continuous : height;
 // Transfer only from a contacted floor that ended. Approaching underneath a deck on the
 // terrain must not pull the walker up to it, even where it just grazes the contact band.
 if (joint && *joint > height && nearestFloor(from.x, from.y, from.z, ContactBand)) return *joint;
 // Near the sides two rounded BASE extents can miss each other by a few centimetres. Keep
 // the departing height across that seam only if both banks of the gap have matching floors.
 if (height < from.z - MaxLip) {
  const float dx = x - from.x, dy = y - from.y, distance = std::sqrt(dx*dx + dy*dy);
  if (distance > 0) {
   const float ax = ContactBand * dx / distance, ay = ContactBand * dy / distance;
   if (nearestFloor(x - ax, y - ay, from.z, ContactBand) &&
       nearestFloor(x + ax, y + ay, from.z, MaxLip)) return from.z;
  }
 }
 return height;
}

std::optional<double> Grid::floorRayFraction(const Vec3& start, const Vec3& end) const {
 const Vec3 ray = HeightSub(end, start);
 double nearest = 1.0;
 bool found = false;
 for (const auto& entry : floorFaces_) for (const FloorFace& face : entry.second) {
  const double normalStep = Dot(face.normal, ray);
  if (!(normalStep < 0.0)) continue;
  const double fraction = Dot(face.normal, HeightSub(face.origin, start)) / normalStep;
  if (!(fraction >= 0.0 && fraction <= nearest)) continue;
  const Vec3 hit = HeightAdd(start, HeightScale(ray, float(fraction)));
  if (!face.contains(hit)) continue;
  nearest = fraction;
  found = true;
 }
 return found ? std::optional<double>(nearest) : std::nullopt;
}

int64_t Grid::addObject(const MobObject& record,std::shared_ptr<const FigModel> model){
 if(record.kind!="UNIT"&&record.nid)changes_.erase(record.nid);
 if(width_==0||record.kind=="UNIT"||record.templ.empty()||!model||model->empty())return 0;
 int64_t key=record.nid;if(key==0||objects_.count(key)){while(objects_.count(nextKey_))--nextKey_;key=nextKey_--;}
 auto [it,made]=objects_.emplace(key,Object{record,std::move(model),{}});if(made)refreshObject(key,it->second);return key;
}
bool Grid::moveObject(int64_t key,const Vec3& position){
 changes_[key]={key,false,position};
 const auto found=objects_.find(key);if(found==objects_.end())return false;
 const auto& old=found->second.record.position;if(old.x==position.x && old.y==position.y && old.z==position.z)return true;
 found->second.record.position=position;refreshObject(key,found->second);
 return true;
}
bool Grid::morphObject(int64_t key,float morph){const auto found=objects_.find(key);if(found==objects_.end())return false;if(found->second.morph.value_or(found->second.record.complexion.x)==morph)return true;found->second.morph=morph;refreshObject(key,found->second);return true;}
bool Grid::removeObject(int64_t key){changes_[key]={key,true,{}};const bool removed=objects_.erase(key)>0;if(removed){eraseFootprint(key);if(floorFaces_.erase(key))++floorRevision_;}return removed;}
void Grid::restoreChanges(const std::vector<ObjectChange>& changes){for(const auto& change:changes){if(change.removed)removeObject(change.nid);else if(change.position)moveObject(change.nid,*change.position);}}
}
