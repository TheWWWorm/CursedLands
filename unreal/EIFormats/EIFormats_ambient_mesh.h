#pragma once
#include "EIFormats_ambient.h"
#include <array>
#include <algorithm>
namespace ei::ambient_mesh {
constexpr int Slots=ambient::MaxParticles,DrawVertices=Slots*6,Vertices=DrawVertices+2;
struct Vertex {Vec3 anchor{0,0,0};Vec2 corner{0,0},seedKind{0,0},size{0,0};};
struct Buffer {
 std::array<Vertex,Vertices> vertices{};std::array<unsigned,DrawVertices> indices{};unsigned active=0;
 Buffer(){for(unsigned i=0;i<DrawVertices;i+=3){indices[i]=i;indices[i+1]=i+2;indices[i+2]=i+1;}}
 void fill(const std::vector<ambient::Record>& records,float scale){
  active=unsigned(std::min(records.size(),std::size_t(Slots)));
  constexpr Vec2 Corners[6]{{0,0},{1,0},{0,1},{0,1},{1,0},{1,1}};
  const Vec3 pad=active?records[active-1].point:Vec3{0,0,0};
  Vec3 low=active?records[0].point:pad,high=low;
  for(unsigned slot=0;slot<unsigned(Slots);++slot){
   const bool shown=slot<active;const auto point=shown?records[slot].point:pad;
   if(shown){low={std::min(low.x,point.x),std::min(low.y,point.y),std::min(low.z,point.z)};high={std::max(high.x,point.x),std::max(high.y,point.y),std::max(high.z,point.z)};}
   for(unsigned v=0;v<6;++v)vertices[slot*6+v]={point,Corners[v],shown?Vec2{records[slot].seed,float(records[slot].kind)}:Vec2{0,0},shown?Vec2{records[slot].size*scale,0}:Vec2{0,0}};
  }
  // Two unindexed bounds vertices: CPU adapter recomputes exact native float bounds after conversion.
  vertices[DrawVertices]={Vec3{low.x-1.5f,low.y-1.5f,low.z-.5f},{},{},{}};
  vertices[DrawVertices+1]={Vec3{high.x+1.5f,high.y+1.5f,high.z+4.f},{},{},{}};
 }
};
}
