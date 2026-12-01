#include "../EIFormats_arena_surround.h"
#include "arena_surround_golden.h"
#include "ei_test.h"
EI_TEST_CASE(testArenaSurroundGodot,"arena snow surround matches actual Godot64 and192metre meshes") {
 for(bool overview:{false,true}){auto mesh=ei::arena::snowSurround(overview);CHECK(mesh.vertices.size()==size_t(overview?5376:1792));CHECK(mesh.indices.size()==size_t(overview?27648:9216));if(mesh.vertices.size()!=size_t(overview?5376:1792)||mesh.indices.size()!=size_t(overview?27648:9216))continue;
 for(const auto& g:SurroundVertices)if(g.overview==overview){const auto& v=mesh.vertices[g.index];CHECK(std::abs(v.x-g.point[0])<.0002);CHECK(std::abs(v.y-g.point[1])<.0002);CHECK(std::abs(v.z-g.point[2])<.0002);}
 for(const auto& g:SurroundFaces)if(g.overview==overview)for(unsigned i=0;i<6;++i)CHECK(mesh.indices[g.offset+i]==g.indices[i]);
 }
}
EI_TEST_CASE(testArenaSurroundSeam,"arena snow surround retains quantized snow seam and complete outer boundary") {
 for(bool overview:{false,true}){auto mesh=ei::arena::snowSurround(overview);const unsigned extent=overview?192:64,count=4*extent;CHECK(mesh.vertices.size()==7*count);if(mesh.vertices.size()!=7*count)continue;
 for(unsigned i=0;i<count;++i){const auto& v=mesh.vertices[i];CHECK(v.x==0||v.y==0||v.x==extent||v.y==extent);CHECK(std::abs(v.z-3.2)<.00001);}
 for(unsigned index:mesh.indices)CHECK(index<mesh.vertices.size());
 CHECK(mesh.vertices[6*count].x==-512&&mesh.vertices[6*count].y==-512);
 CHECK(mesh.vertices[6*count+extent].x==extent+512&&mesh.vertices[6*count+extent].y==-512);
 }
}
