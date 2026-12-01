// Initial native assembly compatibility oracle against the pre-ownership
// EIMapActor.cpp loop. This is not an original executable/GPU comparison.
#include "EIFormats_scenery.h"
#include "EIFormats_astralscript.h"
#include "EIFormats_contact.h"
#include "EIFormats_gfx.h"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <cstdio>
#include <filesystem>
#include <cmath>
#include <cctype>
#include <set>

namespace {
void Legacy(ei::scenery::Geometry& into,const ei::FigMesh& source,const ei::PlacedPart& part,bool sway,float stiffness,bool groundContact){
 auto& dst=into.Mesh;const uint32_t base=uint32_t(dst.positions.size());
 for(size_t i=0;i<source.positions.size();++i){const ei::Vec3 r=ei::rotate(part.rotation,source.positions[i]);dst.positions.push_back({r.x+part.position.x,r.y+part.position.y,r.z+part.position.z});dst.normals.push_back(ei::rotate(part.rotation,source.normals[i]));dst.uv.push_back(source.uv[i]);
  if(sway){into.Root.push_back({part.objectPosition.x,-part.objectPosition.y});into.Height.push_back({std::max(0.0f,part.partOffset.z+source.positions[i].z),stiffness});}
 }
 ei::Vec3 lo{INFINITY,INFINITY,INFINITY},hi{-INFINITY,-INFINITY,-INFINITY};
 for(const auto& v:source.positions){lo={std::min(lo.x,v.x),std::min(lo.y,v.y),std::min(lo.z,v.z)};hi={std::max(hi.x,v.x),std::max(hi.y,v.y),std::max(hi.z,v.z)};}
 const float band=source.positions.empty()?0.f:ei::contact::band({hi.x-lo.x,hi.y-lo.y,hi.z-lo.z},part.rotation);
 into.Contact.insert(into.Contact.end(),source.positions.size(),{groundContact?band:0.f,ei::contact::floorPart(part.part)?1.f:0.f});for(uint32_t index:source.indices)dst.indices.push_back(base+index);
}
template<class T> void Bytes(std::string& out,const std::vector<T>& values){const uint64_t count=values.size();out.append(reinterpret_cast<const char*>(&count),sizeof count);if(!values.empty())out.append(reinterpret_cast<const char*>(values.data()),values.size()*sizeof(T));}
std::string Digest(const ei::scenery::Geometry& geometry){std::string out;Bytes(out,geometry.Mesh.positions);Bytes(out,geometry.Mesh.normals);Bytes(out,geometry.Mesh.uv);Bytes(out,geometry.Mesh.indices);Bytes(out,geometry.Root);Bytes(out,geometry.Height);Bytes(out,geometry.Contact);return ei::astralscript::digest(out);}
}
int MergeProbeMain(const std::vector<std::string>& argv,const std::filesystem::path& filename){
 const int argc=int(argv.size());
 if(argc<4)return 2;ei::GameData game;std::string error;if(!game.open(argv[1],&error)){std::fprintf(stderr,"%s\n",error.c_str());return 3;}
 std::ofstream output(filename,std::ios::binary);if(!output)return 4;
 for(int at=3;at<argc;++at){const std::string map=argv[at];const auto archive=ei::ResArchive::open(game.findFile("maps/"+map+".mpr"));if(!archive)return 5;
  const auto terrain=ei::Terrain::load(*archive,map,false);if(!terrain)return 6;const auto mob=ei::Mob::load(game.readFile("maps/"+map+".mob"));
  std::vector<std::shared_ptr<ei::FigModel>> models;int missing=0;std::vector<ei::PlacedUnit> units;const auto parts=ei::placeObjects(game,*terrain,mob,models,&missing,&units);
  const auto keys=ei::scenery::recordKeys(mob);std::set<int64_t> owners;std::set<uint32_t> publicIds;size_t records=0,zeros=0,shadows=0;
  for(size_t i=0;i<mob.objects.size();++i)if(mob.objects[i].kind!="UNIT"){++records;owners.insert(keys[i]);if(!mob.objects[i].nid)++zeros;else if(!publicIds.insert(mob.objects[i].nid).second)++shadows;}
  if(records!=owners.size())return 9;
  output<<"{\"key\":\""<<map<<"/record-owners\",\"records\":"<<records<<",\"zero_records\":"<<zeros<<",\"duplicate_records\":"<<shadows<<",\"before\":\""<<ei::astralscript::digest(std::to_string(records))<<"\",\"after\":\""<<ei::astralscript::digest(std::to_string(owners.size()))<<"\"}\n";
  for(bool sway:{false,true})for(bool contact:{false,true}){
   ei::scenery::Geometry old,now;size_t count=0;
   for(const auto& part:parts){if(part.isUnit || !part.fig || part.object<0 || mob.objects[size_t(part.object)].kind=="LEVER")continue;
    auto source=ei::fig::build(*part.fig,part.complexion);ei::gfx::alignNormals(source.positions,source.normals,source.indices);
    const auto& name=mob.objects[size_t(part.object)].name;std::string lower=name;for(auto& c:lower)c=char(std::tolower(uint8_t(c)));const float stiffness=lower.rfind("cactus",0)==0?1.f:0.f;
    Legacy(old,source,part,sway,stiffness,contact);ei::scenery::append(now,source,part,sway,stiffness,contact);++count;
   }
   const auto before=Digest(old),after=Digest(now);if(before!=after){std::fprintf(stderr,"Initial geometry changed %s wind=%d contact=%d\n",map.c_str(),sway,contact);return 7;}
   output<<"{\"key\":\""<<map<<"/wind-"<<sway<<"/contact-"<<contact<<"\",\"parts\":"<<count<<",\"vertices\":"<<now.Mesh.positions.size()<<",\"indices\":"<<now.Mesh.indices.size()<<",\"before\":\""<<before<<"\",\"after\":\""<<after<<"\"}\n";
  }std::printf("INITIAL SCENERY %s matches4channel modes\n",map.c_str());std::fflush(stdout);
 }
 output.flush();return output?0:8;
}

#ifdef _WIN32
int wmain(int argc,wchar_t** argv){
 if(argc<4)return 2;std::vector<std::string> args;
 for(int i=0;i<argc;++i){const auto utf8=std::filesystem::path(argv[i]).u8string();args.emplace_back(utf8.begin(),utf8.end());}
 return MergeProbeMain(args,std::filesystem::path(argv[2]));
}
#else
int main(int argc,char** argv){
 if(argc<4)return 2;return MergeProbeMain(std::vector<std::string>(argv,argv+argc),std::filesystem::path(argv[2]));
}
#endif
