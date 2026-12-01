#include "EIFormats_scenery.h"
#include "EIFormats_camerafade.h"
#include "EIFormats_contact.h"
#include "EIFormats_surface.h"
#include <algorithm>
#include <limits>

namespace ei::scenery {
Bounds bounds(const FigMesh& mesh){
 Bounds out;const float inf=std::numeric_limits<float>::infinity();out.low={inf,inf,inf};out.high={-inf,-inf,-inf};
 for(const auto& v:mesh.positions){out.low={std::min(out.low.x,v.x),std::min(out.low.y,v.y),std::min(out.low.z,v.z)};out.high={std::max(out.high.x,v.x),std::max(out.high.y,v.y),std::max(out.high.z,v.z)};out.valid=true;}return out;
}
Bounds append(Geometry& into,const FigMesh& source,const PlacedPart& part,bool sway,float stiffness,bool groundContact){
 auto& dst=into.Mesh;const uint32_t base=uint32_t(dst.positions.size());
 for(size_t i=0;i<source.positions.size();++i){
  const Vec3 r=rotate(part.rotation,source.positions[i]);dst.positions.push_back({r.x+part.position.x,r.y+part.position.y,r.z+part.position.z});
  dst.normals.push_back(rotate(part.rotation,source.normals[i]));dst.uv.push_back(source.uv[i]);
  if(sway){into.Root.push_back({part.objectPosition.x,-part.objectPosition.y});into.Height.push_back({std::max(0.0f,part.partOffset.z+source.positions[i].z),stiffness});}
 }
 const auto box=bounds(source);const float band=box.valid?contact::band({box.high.x-box.low.x,box.high.y-box.low.y,box.high.z-box.low.z},part.rotation):0.0f;
 into.Contact.insert(into.Contact.end(),source.positions.size(),{groundContact?band:0.0f,contact::floorPart(part.part)?1.0f:0.0f});
 for(uint32_t index:source.indices)dst.indices.push_back(base+index);return box;
}
void markObject(Geometry& into,int id){
 into.Object.resize(into.Mesh.positions.size(),id<0?Color{}:camerafade::objectColor(id));
}
PlacedPart localAt(PlacedPart part,const Vec3& objectOrigin){
 part.position=rotate(part.rotation,part.partOffset);part.objectPosition=objectOrigin;return part;
}
PlacedPart placedAt(PlacedPart part,const Vec3& objectOrigin){
 part=localAt(std::move(part),objectOrigin);part.position={objectOrigin.x+part.position.x,objectOrigin.y+part.position.y,objectOrigin.z+part.position.z};return part;
}
std::vector<int64_t> recordKeys(const Mob& mob){
 std::map<uint32_t,size_t> last;
 for(size_t i=0;i<mob.objects.size();++i)if(mob.objects[i].kind!="UNIT" && mob.objects[i].nid)last[mob.objects[i].nid]=i;
 std::vector<int64_t> out;out.reserve(mob.objects.size());
 for(size_t i=0;i<mob.objects.size();++i){const auto& object=mob.objects[i];out.push_back(object.kind!="UNIT" && object.nid && last.at(object.nid)==i?int64_t(object.nid):-int64_t(i)-1);}return out;
}
void CoverLayers::reset(size_t cells){owners_.clear();cells_.clear();dirty_.clear();values_.assign(cells,surface::Uncovered);}
void CoverLayers::put(int64_t nid,size_t cell,float height){
 if(cell>=values_.size())return;auto& layer=cells_[cell];const auto found=layer.find(nid);
 if(found==layer.end()){layer.emplace(nid,height);owners_[nid].push_back(cell);}else found->second=std::max(found->second,height);
 const float before=values_[cell];values_[cell]=std::max(values_[cell],height);if(values_[cell]!=before)dirty_.insert(cell);
}
void CoverLayers::erase(int64_t nid){
 const auto owner=owners_.find(nid);if(owner==owners_.end())return;
 for(size_t cell:owner->second){auto layers=cells_.find(cell);if(layers==cells_.end())continue;layers->second.erase(nid);float height=surface::Uncovered;
  for(const auto& value:layers->second)height=std::max(height,value.second);if(values_[cell]!=height)dirty_.insert(cell);values_[cell]=height;if(layers->second.empty())cells_.erase(layers);
 }owners_.erase(owner);
}
}
