#include "EIFormats_navheight.h"
#include "EIFormats_astralscript.h"
#include <fstream>
#include <cstdio>

namespace {
using D=ei::astralscript::Data;
void HeightRow(const ei::navheight::Grid& grid,const std::string& key,const std::vector<ei::Vec2>& points,std::ofstream& output){
 std::string bytes;bytes.reserve(size_t(grid.width())*size_t(grid.height())*4);
 for(int y=0;y<grid.height();++y)for(int x=0;x<grid.width();++x){const uint32_t step=uint32_t(grid.steps(x,y));for(int k=0;k<4;++k)bytes+=char(step>>(8*k));}
 std::vector<D> queries;for(const auto& p:points)queries.push_back(D::a({D::f(p.x),D::f(p.y),D::f(grid.query(p.x,p.y))}));
 output<<ei::astralscript::json(D::o({{"key",D::s(key)},{"width",D::i(grid.width())},{"height",D::i(grid.height())},{"floor_cells",D::i(grid.floorCells())},{"steps",D::s(ei::astralscript::digest(bytes))},{"queries",D::a(std::move(queries))}}))<<'\n';
}
}
int main(int argc,char** argv){
 if(argc<4)return 2;ei::GameData game;std::string error;if(!game.open(argv[1],&error)){std::fprintf(stderr,"%s\n",error.c_str());return 3;}
 std::ofstream output(std::string(argv[2])+"/rows.jsonl",std::ios::binary);
 for(int at=3;at<argc;++at){
  const std::string map=argv[at];const auto archive=ei::ResArchive::open(game.findFile("maps/"+map+".mpr"));if(!archive)return 4;
  const auto terrain=ei::Terrain::load(*archive,map,false);if(!terrain)return 5;
  const auto mob=ei::Mob::load(game.readFile("maps/"+map+".mob"));ei::navheight::Grid grid;if(!grid.build(*terrain))return 6;
  std::map<std::string,std::shared_ptr<ei::FigModel>> models;
  struct Candidate{int index,rank;ei::MobObject record;std::shared_ptr<const ei::FigModel> model;};std::vector<Candidate> candidates;
  for(size_t i=0;i<mob.objects.size();++i){const auto& record=mob.objects[i];if(record.kind=="UNIT"||record.templ.empty())continue;
   auto& model=models[record.templ];if(!model)model=std::make_shared<ei::FigModel>(game.model(record.templ));
   if((record.kind=="LEVER"||record.templ=="stbr6")&&!ei::navheight::floorBoxes(*model,record).empty())candidates.push_back({int(i),record.templ=="stbr6"?0:record.templ=="stst83"?1:record.templ=="stbr9"?2:3,record,model});
  }
  std::sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& b){return std::pair(a.rank,a.index)<std::pair(b.rank,b.index);});if(candidates.size()>2)candidates.resize(2);
  std::vector<ei::Vec2> points{{0,0},{-0.01f,0.25f},{0.5f,0.5f},{0.50001f,0.50001f},{1,1},{float(terrain->sectorsX*32),float(terrain->sectorsY*32)}};
  for(const auto& candidate:candidates){const auto& p=candidate.record.position;points.push_back({p.x,p.y});points.push_back({p.x+0.25f,p.y+0.25f});points.push_back({p.x+3.25f,p.y+1.25f});}
  for(const auto& record:mob.objects)if(record.nid>=1000000&&record.nid<=1000007)points.push_back({record.position.x,record.position.y});
  HeightRow(grid,map+"/base",points,output);
  for(const auto& record:mob.objects)if(record.kind!="UNIT"&&!record.templ.empty())grid.addObject(record,models.at(record.templ));
  HeightRow(grid,map+"/placed",points,output);
  for(size_t index=0;index<candidates.size();++index){const auto& candidate=candidates[index];const auto& record=candidate.record;const std::string key=map+"/"+std::to_string(record.nid);
   for(float t:{0.f,1.f,0.375f}){grid.morphObject(record.nid,t);HeightRow(grid,key+"/morph-"+(t==0?std::string("0"):t==1?std::string("1"):std::string("0.375")),points,output);}
   grid.morphObject(record.nid,record.complexion.x);HeightRow(grid,key+"/original",points,output);
   const ei::Vec3 moved{record.position.x+3,record.position.y+1,record.position.z+2};grid.moveObject(record.nid,moved);HeightRow(grid,key+"/move",points,output);
   grid.removeObject(record.nid);HeightRow(grid,key+"/remove",points,output);
   auto added=record;added.nid=9900000+uint32_t(index);added.position=moved;grid.addObject(added,candidate.model);HeightRow(grid,key+"/add",points,output);
   grid.removeObject(added.nid);grid.addObject(record,candidate.model);HeightRow(grid,key+"/restored",points,output);
  }
  std::printf("HEIGHT %s %dx%d %zu mechanisms\n",map.c_str(),grid.width(),grid.height(),candidates.size());std::fflush(stdout);
 }
}
