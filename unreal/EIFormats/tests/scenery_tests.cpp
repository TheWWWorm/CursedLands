#include "../EIFormats_scenery.h"
#include "../EIFormats_navheight.h"
#include "../EIFormats_ambient.h"
#include "../EIFormats_cover.h"
#include "../EIFormats_sight.h"
#include "../EIFormats_surface.h"
#include "ei_test.h"
#include <cstring>

using namespace ei;

EI_TEST_CASE(testSceneryRecordAliases,"scenery zero and duplicate NIDs retain independent static cache owners"){
 Mob mob;for(uint32_t id:{0u,17u,0u,17u,23u}){MobObject object;object.nid=id;object.kind="OBJECT";mob.objects.push_back(object);}
 const auto keys=scenery::recordKeys(mob);CHECK(keys==std::vector<int64_t>({-1,-2,-3,17,23}));
 cover::Trees trees;ambient::Scenery scenery;scenery::CoverLayers cover;cover.reset(8);
 for(size_t i=0;i<keys.size();++i){trees.add(keys[i],{float(i)*16,0},1);scenery.addTree(keys[i],{float(i)*16,0});cover.put(keys[i],i,float(i)+1);}
 CHECK(trees.count()==5 && scenery.trees()==5 && cover.owners()==5);
 trees.erase(17);scenery.eraseObject(17);cover.erase(17);
 CHECK(trees.count()==4 && scenery.trees()==4 && cover.values()[3]==surface::Uncovered);
 CHECK(trees.influence({16,0}).x==1 && scenery.leafy({16,0}) && cover.values()[1]==2);
 CHECK(trees.influence({0,0}).x==1 && scenery.leafy({32,0}) && cover.values()[0]==1 && cover.values()[2]==3);
}

EI_TEST_CASE(testSceneryChannels,"scenery merge preserves rotated geometry wind and BASE contact channels"){
 FigMesh source;source.positions={{0,0,0},{2,0,0},{0,2,0}};source.normals={{0,0,1},{0,0,1},{0,0,1}};source.uv={{.1f,.2f},{.3f,.4f},{.5f,.6f}};source.indices={0,1,2};
 PlacedPart part;part.part="base_deck";part.rotation={std::sqrt(.5f),0,0,std::sqrt(.5f)};part.position={8,21,4};part.objectPosition={10,20,3};part.partOffset={1,2,1};
 scenery::Geometry merged;const auto bounds=scenery::append(merged,source,part,true,1,true);
 CHECK(bounds.valid && bounds.low.x==0 && bounds.high.y==2);
 CHECK(near(merged.Mesh.positions[1].x,8) && near(merged.Mesh.positions[1].y,23));
 CHECK(merged.Root[0].x==10 && merged.Root[0].y==-20 && merged.Height[0].x==1 && merged.Height[0].y==1);
 CHECK(near(merged.Contact[0].x,.01f) && merged.Contact[0].y==1);
 CHECK(std::memcmp(merged.Mesh.uv.data(),source.uv.data(),source.uv.size()*sizeof(Vec2))==0);
 const auto moved=scenery::placedAt(part,{15,18,10});scenery::append(merged,source,moved,true,1,true);
 CHECK(near(merged.Mesh.positions[3].x,13) && near(merged.Mesh.positions[3].y,19) && near(merged.Mesh.positions[3].z,11));
 CHECK(merged.Root[3].x==15 && merged.Root[3].y==-18 && merged.Height[3].x==merged.Height[0].x);
 CHECK(merged.Mesh.indices==std::vector<uint32_t>({0,1,2,3,4,5}));
 CHECK(std::memcmp(&part.rotation,&moved.rotation,sizeof(Quat))==0 && moved.partOffset.z==part.partOffset.z);
 const auto local=scenery::localAt(part,{.0001f,18,10});
 CHECK(local.objectPosition.x==.0001f && near(local.position.x,-2) && near(local.position.y,1));
 const auto distant=scenery::placedAt(part,{.0001f,18,10});
 CHECK(distant.position.x==.0001f+local.position.x);
}

EI_TEST_CASE(testSceneryCoverOwnership,"scenery cover removal reveals lower owner and repeated moves keep bounded ownership"){
 scenery::CoverLayers layers;layers.reset(64);layers.put(10,9,2);layers.put(11,9,5);layers.put(11,9,3);layers.put(12,10,7);
 CHECK(layers.values()[9]==5 && layers.owners()==3 && layers.dirtyCells().size()==2);layers.clearDirty();layers.erase(11);CHECK(layers.values()[9]==2 && layers.values()[10]==7 && layers.dirtyCells()==std::set<size_t>({9}));
 layers.clearDirty();layers.put(13,10,3);CHECK(layers.dirtyCells().empty());layers.erase(13);CHECK(layers.dirtyCells().empty());
 for(int i=0;i<2000;++i){layers.erase(10);layers.put(10,size_t(i%8),3);CHECK(layers.owners()==2);}
 layers.erase(10);CHECK(layers.values()[7]==surface::Uncovered && layers.values()[10]==7);layers.erase(12);CHECK(layers.owners()==0);
}

EI_TEST_CASE(testSceneryCoverSamples,"scenery sparse rain samples preserve dense coverage and overlapping roofs"){
 scenery::CoverLayers layers;layers.reset(16);const auto ground=[](float,float){return 0.f;};
 std::vector<float> dense(16,surface::Uncovered);surface::rasterizeCover({0,0,2},{4,0,2},{0,4,2},4,4,ground,dense);
 int count=0;surface::rasterizeCoverSamples({0,0,2},{4,0,2},{0,4,2},4,4,ground,[&](size_t cell,float h){++count;layers.put(1,cell,h);});
 CHECK(count==10 && layers.values()==dense);
 surface::rasterizeCoverSamples({0,0,1},{4,0,1},{0,4,1},4,4,ground,[&](size_t cell,float h){layers.put(2,cell,h);});
 layers.erase(1);CHECK(layers.values()[0]==1 && layers.values()[15]==surface::Uncovered);layers.erase(2);CHECK(layers.values()[0]==surface::Uncovered);
 int invalid=0;surface::rasterizeCoverSamples({0,0,2},{0,0,5},{0,4,2},4,4,ground,[&](size_t,float){++invalid;});CHECK(invalid==0);
}

EI_TEST_CASE(testSceneryAmbientOwnership,"scenery habitat owners move remove overlap and reuse box storage"){
 ambient::Scenery scene;scene.addBox(10,{8,8,0},{},{-1,-1,0},{1,1,2});scene.addBox(11,{8,8,0},{},{-1,-1,0},{1,1,2});scene.addTree(10,{8,8});scene.addTree(11,{8,8});
 CHECK(scene.boxes()==2 && scene.trees()==2 && !scene.clearAt({8,8},0));scene.eraseObject(10);CHECK(!scene.clearAt({8,8},0) && scene.leafy({8,8}));
 scene.eraseObject(11);CHECK(scene.clearAt({8,8},0) && !scene.leafy({8,8}) && scene.boxes()==0 && scene.trees()==0);
 for(int i=0;i<2000;++i){scene.eraseObject(10);scene.addBox(10,{float(i),16,0},{},{-1,-1,0},{1,1,2});CHECK(scene.boxes()==1);}
 CHECK(scene.clearAt({8,8},0) && !scene.clearAt({1999,16},0));scene.eraseObject(10);CHECK(scene.clearAt({1999,16},0));
}

EI_TEST_CASE(testSceneryTreeOwnership,"scenery tree kind owners update without stale old influence"){
 cover::Trees trees;trees.add(10,{8,8},1);trees.add(11,{8,8},2);CHECK(trees.count()==2 && trees.influence({8,8}).x==1 && trees.influence({8,8}).y==1);
 trees.add(10,{32,8},3);CHECK(trees.count()==2 && trees.count(1)==0 && trees.influence({8,8}).x==0 && trees.influence({32,8}).z==1);
 trees.erase(11);CHECK(trees.influence({8,8}).y==0 && trees.count()==1);trees.erase(10);CHECK(trees.count()==0 && trees.influence({32,8}).z==0);
}

EI_TEST_CASE(testScenerySightOwnership,"scenery crown owners preserve overlapping blockers after move and middle removal"){
 sight::Spans spans;const std::vector<sight::PartBox> crown{{{-1,-1,2},{1,1,4},sight::KindCrown}};
 spans.addObject(10,crown,{}, {10,10,0});spans.addObject(11,crown,{}, {10,10,0});spans.addObject(12,crown,{}, {10,10,0});CHECK(spans.at(20,20)->size()==3);
 spans.eraseObject(11);CHECK(spans.at(20,20)->size()==2 && spans.objects()==2);
 spans.addObject(12,crown,{}, {30,10,0});CHECK(spans.at(20,20)->size()==1 && spans.at(60,20)->size()==1 && spans.objects()==2);
 spans.eraseObject(10);CHECK(spans.at(20,20)==nullptr && spans.ray({5,10,3},{15,10,3})==1 && spans.ray({25,10,3},{35,10,3})<1);
 spans.eraseObject(12);CHECK(spans.cells()==0 && spans.objects()==0);
}

EI_TEST_CASE(testSceneryAdmissionInvalidation,"scenery mutation invalidates only affected cached habitat cells at same focus"){
 ambient::Admission admission;bool blocked=false;int calls=0;
 const ambient::HabitatAt habitat=[&](Vec2){++calls;ambient::Habitat h;h.valid=true;h.clear=!blocked;h.area="grass";return h;};
 CHECK(admission.rebuild({16,16},7,"outdoor","gipat",habitat));const auto before=admission.cachedCells();const int oldCalls=calls;
 CHECK(!admission.rebuild({16,16},7,"outdoor","gipat",habitat) && calls==oldCalls);
 blocked=true;admission.invalidate({16,16},{16,16});CHECK(admission.rebuild({16,16},7,"outdoor","gipat",habitat));CHECK(calls==oldCalls+ambient::Lanes && admission.cachedCells()==before);
 CHECK(!admission.rebuild({16,16},7,"outdoor","gipat",habitat));admission.invalidate({400,400},{408,408});CHECK(!admission.rebuild({16,16},7,"outdoor","gipat",habitat));
}

EI_TEST_CASE(testScenerySamePositionQuery,"scenery same-position SetCP preserves memento without rerasterizing quantized BASE"){
 navheight::Grid grid;CHECK(grid.build(8,8,9,8,std::vector<float>(81,0)));
 auto model=std::make_shared<FigModel>();FigModel::Part part;part.name="base_deck";part.hasFig=true;part.fig.n=1;part.fig.data.resize(80,0);
 const float box[9]={0,0,0,-.8f,-.8f,0,.8f,.8f,1};std::memcpy(part.fig.data.data()+40,box,sizeof box);model->parts.push_back(part);
 MobObject object;object.nid=71;object.kind="OBJECT";object.templ="deck";object.position={2,2,0};grid.addObject(object,model);
 const auto before=grid.objectRefreshes();const double height=grid.query(2.25,2.25);CHECK(height>0);
 for(int i=0;i<1000;++i)CHECK(grid.moveObject(71,object.position));
 CHECK(grid.objectRefreshes()==before && grid.query(2.25,2.25)==height && grid.changes().at(71).position->x==2);
 CHECK(grid.moveObject(71,{6,2,0}) && grid.objectRefreshes()==before+1 && grid.query(2.25,2.25)==0 && grid.query(6.25,2.25)==height);
}
