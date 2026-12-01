#pragma once
// Scene ownership helpers: identical initial merge channels, mutable cover
// contributions by source NID. No engine component indices enter save data.
#include "EIFormats.h"
#include <map>
#include <set>
#include <vector>

namespace ei::scenery {
struct Geometry {
 FigMesh Mesh;
 std::vector<Vec2> Root,Height,Contact;
 // The object each vertex belongs to, as colour bytes (ei::camerafade::objectColor).
 std::vector<Color> Object;
};
struct Bounds {Vec3 low,high;bool valid=false;};
Bounds bounds(const FigMesh& mesh);
Bounds append(Geometry& into,const FigMesh& source,const PlacedPart& part,bool sway,float stiffness,bool groundContact);
// Vertices appended since the last call belong to this object.
void markObject(Geometry& into,int id);
PlacedPart localAt(PlacedPart part,const Vec3& objectOrigin);
PlacedPart placedAt(PlacedPart part,const Vec3& objectOrigin);
// Native script objects select the last non-unit record of a public NID.
// Zero/shadow records still retain independent static render/cache ownership.
std::vector<int64_t> recordKeys(const Mob& mob);

class CoverLayers {
public:
 void reset(size_t cells);
 void put(int64_t nid,size_t cell,float height);
 void erase(int64_t nid);
 const std::vector<float>& values() const{return values_;}
 const std::set<size_t>& dirtyCells() const{return dirty_;}
 void clearDirty(){dirty_.clear();}
 size_t owners() const{return owners_.size();}
private:
 std::vector<float> values_;
 std::map<int64_t,std::vector<size_t>> owners_;
 std::map<size_t,std::map<int64_t,float>> cells_;
 std::set<size_t> dirty_;
};
}
