// Actual immutable-data oracle consumer. No engine, GPU or original EXE claim.
#include "EIFormats_catacomb.h"
#include "EIFormats_navheight.h"
#include "EIFormats_astralscript.h"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>

namespace {
const std::set<uint32_t> LayoutIds{2240358,338779,1357456,1983521,2251725,2040961,2069726,2098507,2127311,2251724,2251726,2251727,2280587,2309456,2338345,2338355,1052297,2338351,2338352,2171692,2206284,2338348};
ei::MobObject& Object(ei::Mob& mob,uint32_t id){for(auto& object:mob.objects)if(object.nid==id)return object;throw std::runtime_error("missing actual authored record");}
void Vector(const ei::Vec3& p){std::cout<<'['<<double(p.x)<<','<<double(p.y)<<','<<double(p.z)<<']';}
void Records(const ei::Mob& mob,const std::string& name){for(const auto& o:mob.objects)if(LayoutIds.count(o.nid)){std::cout<<"{\"case\":\""<<name<<"\",\"nid\":"<<o.nid<<",\"position\":";Vector(o.position);std::cout<<",\"complexion\":";Vector(o.complexion);std::cout<<"}\n";}}
}
int LayoutProbeMain(const std::string& root,const std::filesystem::path& samples)
{
 std::cout<<std::setprecision(17);ei::GameData game;std::string error;if(!game.open(root,&error)||!game.officialAstral){std::cerr<<error;return 3;}
 const auto bytes=game.readFile("maps/zone1dun2.mob");auto archive=ei::ResArchive::open(game.findFile("maps/zone1dun2.mpr"));if(!archive)return 4;auto terrain=ei::Terrain::load(*archive,"zone1dun2",false);if(!terrain)return 5;
 const auto raw=ei::Mob::load(bytes);auto mob=raw;const auto relocated=ei::catacomb::apply(true,"zone1dun2","zone1dun2",mob,*terrain);Records(mob,"after");
 for(const auto& pair:relocated)
 {
  const auto& move=pair.second;const std::vector<ei::Vec3> inputs{move.before,move.after,{move.before.x,move.before.y,7.25f},{move.before.x+.01f,move.before.y+.02f,move.before.z},{move.before.x+.000001f,move.before.y,move.before.z}};
  for(size_t i=0;i<inputs.size();++i){const auto out=ei::catacomb::movedPosition(relocated,pair.first,inputs[i]);std::cout<<"{\"conversion\":"<<i<<",\"nid\":"<<pair.first<<",\"input\":";Vector(inputs[i]);std::cout<<",\"output\":";Vector(out);std::cout<<",\"twice\":";Vector(ei::catacomb::movedPosition(relocated,pair.first,out));std::cout<<"}\n";}
 }
 const auto again=ei::catacomb::apply(true,"zone1dun2","zone1dun2",mob,*terrain);std::cout<<"{\"second_apply_changed\":"<<(again.empty()?"false":"true")<<"}\n";Records(mob,"second_apply");
 for(const std::string mode:{"wrong_map","wrong_mob","base_campaign","already_widened","moved_switch","changed_frame","missing_cargo","unrelated_custom_object"})
 {
  auto sample=raw;std::string mapName="zone1dun2",mobName=mapName;if(mode=="wrong_map")mapName="zone1dun1";else if(mode=="wrong_mob")mobName="custom";else if(mode=="already_widened")Object(sample,2240358).complexion={0,2.1f,0};else if(mode=="moved_switch")Object(sample,338779).position.x+=.01f;else if(mode=="changed_frame")Object(sample,1983521).templ="custom";
  else if(mode=="missing_cargo"){for(auto it=sample.objects.begin();it!=sample.objects.end();++it)if(it->nid==2338355){sample.objects.erase(it);break;}}
  else if(mode=="unrelated_custom_object")for(auto& object:sample.objects)if(!LayoutIds.count(object.nid)){object.name="oracle custom record";break;}
  const auto before=sample;const auto changed=ei::catacomb::apply(mode!="base_campaign",mapName,mobName,sample,*terrain);bool unchanged=before.scriptText==sample.scriptText&&before.objects.size()==sample.objects.size();
  for(size_t i=0;i<before.objects.size()&&i<sample.objects.size();++i)if(!LayoutIds.count(before.objects[i].nid)){const auto& a=before.objects[i];const auto& b=sample.objects[i];unchanged=unchanged&&a.name==b.name&&a.position.x==b.position.x&&a.position.y==b.position.y&&a.position.z==b.position.z&&a.complexion.x==b.complexion.x&&a.complexion.y==b.complexion.y&&a.complexion.z==b.complexion.z;}
  std::cout<<"{\"gate\":\""<<mode<<"\",\"applied\":"<<(changed.empty()?"false":"true")<<",\"unrelated_records_preserved\":"<<(unchanged?"true":"false")<<"}\n";Records(sample,mode);
 }
 ei::navheight::Grid grid;if(!grid.build(*terrain))return 6;std::map<std::string,std::shared_ptr<const ei::FigModel>> models;
 for(const auto& record:mob.objects)if(record.kind!="UNIT"&&!record.templ.empty()){auto& model=models[record.templ];if(!model)model=std::make_shared<ei::FigModel>(game.model(record.templ));grid.addObject(record,model);}
 std::ifstream input(samples);if(!input)return 7;double x,y;while(input>>x>>y)std::cout<<"{\"query\":["<<x<<','<<y<<','<<grid.query(x,y)<<"]}\n";
 return input.eof()?0:8;
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv){if(argc!=3)return 2;const auto root=std::filesystem::path(argv[1]).u8string();return LayoutProbeMain(std::string(root.begin(),root.end()),std::filesystem::path(argv[2]));}
#else
int main(int argc,char** argv){if(argc!=3)return 2;return LayoutProbeMain(argv[1],std::filesystem::path(argv[2]));}
#endif
