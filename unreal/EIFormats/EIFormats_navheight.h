#pragma once
// The AI map height queried by LiA GetZValue, independently of movement,
// Terrain::heightAt and renderer collision. nav_grid.gd cells and BASE floors.
#include "EIFormats.h"
#include "EIFormats_sight.h"
#include <map>
#include <memory>
#include <optional>

namespace ei::navheight {
using Footprint=std::map<size_t,int32_t>;
// Original0x57 map-object GetZ: add relative F32 z to the AI-cell query,
// then round once to F32. Do not pre-round the query before addition.
float objectHeight(double queryHeight,float relativeZ);
struct ObjectChange {
 int64_t nid=0;
 bool removed=false;
 std::optional<Vec3> position;
};
// Source EIFigure.bone_pos uses scalar binary64 lerps before its Vector3
// store. FigureGeometry boxes use the existing float32 vector blend.
std::vector<sight::PartBox> floorBoxes(const FigModel& model,const MobObject& record,
                                     std::optional<float> morph=std::nullopt);

struct FloorSurface {
 int64_t object;
 size_t part;
 int face;
};

struct FloorContact {
 FloorSurface surface;
 float height;
};

class Grid {
public:
 bool build(const Terrain& terrain);
 bool build(int quadsX,int quadsY,int vertexWidth,double maxAltitude,
            const std::vector<float>& heights,const std::vector<uint16_t>& rawSamples={});
 int width() const{return width_;}
 int height() const{return height_;}
 double altitude() const{return altitude_;}
 static int cell(double coordinate);
 double query(double x,double y) const;
 // Continuous front-face hit of the authored BASE floors, in EI metres.
 // Separate from the quantized AI height and from renderer collision.
 std::optional<double> floorRayFraction(const Vec3& start, const Vec3& end) const;
 std::optional<FloorContact> nearestFloor(float x, float y, float height, float tolerance) const;
 std::optional<float> floorHeight(float x, float y, FloorSurface surface) const;
 float walkableHeight(float x, float y, float terrainHeight) const;
 // Moving feet stay on their previous level when another authored face lies overhead.
 float walkableHeightForStep(const Vec3& from, float x, float y, float terrainHeight) const;
 uint64_t floorRevision() const {return floorRevision_;}
 int32_t steps(int cx,int cy) const;
 int32_t baseSteps(int cx,int cy) const;
 Footprint raster(const std::vector<sight::PartBox>& parts,const Quat& rotation,const Vec3& base) const;
 void replaceFootprint(int64_t key,Footprint footprint);
 bool eraseFootprint(int64_t key);
 // A zero or duplicate NID receives a private negative key, like NavGrid.
 int64_t addObject(const MobObject& record,std::shared_ptr<const FigModel> model);
 bool moveObject(int64_t key,const Vec3& position);
 bool morphObject(int64_t key,float morph);
 bool removeObject(int64_t key);
 const std::map<int64_t,ObjectChange>& changes() const{return changes_;}
 void restoreChanges(const std::vector<ObjectChange>& changes);
 size_t floorCells() const{return floors_.size();}
 size_t objects() const{return objects_.size();}
 size_t objectRefreshes() const{return objectRefreshes_;}
private:
 struct Object {MobObject record;std::shared_ptr<const FigModel> model;std::optional<float> morph;};
 bool in(int cx,int cy) const{return cx>=0&&cy>=0&&cx<width_&&cy<height_;}
 void applyFloor(size_t index);
 void refreshObject(int64_t key,const Object& object);
 int width_=0,height_=0;
 int64_t nextKey_=-1;
 size_t objectRefreshes_=0;
 double altitude_=1;
 std::vector<float> baseHeight_;
 std::vector<int32_t> baseSteps_,steps_;
 struct FloorFace {
  Vec3 centre, origin, normal, axisA, axisB;
  float radius, lengthA, lengthB;
  size_t part;
  int face;
  bool contains(const Vec3& point) const;
  std::optional<float> heightAt(float x, float y) const;
 };
 std::map<int64_t,Object> objects_;
 std::map<int64_t,std::vector<FloorFace>> floorFaces_;
 uint64_t floorRevision_=0;
 std::map<int64_t,Footprint> footprints_;
 std::map<size_t,std::map<int64_t,int32_t>> floors_;
 std::map<int64_t,ObjectChange> changes_;
};
}
