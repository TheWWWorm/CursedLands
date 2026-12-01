#include "EIFormats_arena_terrain.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>

namespace ei::arena {
namespace {
void ArenaTerrainU16(Bytes& b,size_t p,uint16_t v){b[p]=uint8_t(v);b[p+1]=uint8_t(v>>8);}
void ArenaTerrainU32(Bytes& b,size_t p,uint32_t v){for(int i=0;i<4;++i)b[p+i]=uint8_t(v>>(i*8));}
void ArenaTerrainPush32(Bytes& b,uint32_t v){auto p=b.size();b.resize(p+4);ArenaTerrainU32(b,p,v);}
Bytes ArenaTerrainArchive(const std::vector<std::pair<std::string,Bytes>>& files){
    Bytes bytes(16,0);ArenaTerrainU32(bytes,0,ResArchive::MAGIC);ArenaTerrainU32(bytes,4,uint32_t(files.size()));std::vector<uint32_t> offsets;
    for(const auto& file:files){offsets.push_back(uint32_t(bytes.size()));bytes.insert(bytes.end(),file.second.begin(),file.second.end());}
    ArenaTerrainU32(bytes,8,uint32_t(bytes.size()));std::string names;
    for(size_t i=0;i<files.size();++i){ArenaTerrainPush32(bytes,0);ArenaTerrainPush32(bytes,uint32_t(files[i].second.size()));ArenaTerrainPush32(bytes,offsets[i]);ArenaTerrainPush32(bytes,0);auto p=bytes.size();bytes.resize(p+2);ArenaTerrainU16(bytes,p,uint16_t(files[i].first.size()));ArenaTerrainPush32(bytes,uint32_t(names.size()));names+=files[i].first;}
    ArenaTerrainU32(bytes,12,uint32_t(names.size()));bytes.insert(bytes.end(),names.begin(),names.end());return bytes;
}
const std::vector<Scenery> ArenaScenery{
    {"stst13","columnruins01",15.5,17,-.35,.4,.85},{"stst13","columnruins01",48,46.5,-.5,-.5,.8},
    {"nast15","stone03",13.5,25,-.4,.5,.85},{"nast16","stone03",49.5,37,-.45,2,.8},
    {"nast8","stone03",22,48.5,-.3,1,.8},{"nast7","stone03",38,15,-.2,2.2,1.1},
    {"nast6","stone03",45,15.5,-.3,.6,1},{"nast9","stone03",15.5,39,-.3,1.3,.7},
    {"nafltr59","tree03",14,31,-.15,1.1,.8},{"nafltr56","tree03",12.5,35.5,-.15,2.8,.8},
    {"nafltr57","tree03",14.5,44,-.15,3,.75},{"nafltr59","tree03",46.8,22.5,-.15,.5,.5},
    {"nafltr56","tree03",50.2,28,-.15,2,.6},{"nafltr69","tree03",47.8,42,-.15,1.4,.6},
    {"nafltr57","tree03",29,13.5,-.15,1.9,.85},{"nafltr70","tree03",35,49.5,-.15,.5,.7},
    {"nafltr69","tree03",40,51,-.15,1.8,.8},{"naflbu6","tree03",17,27,0,.2,.85},
    {"naflbu6","tree03",47,40.5,0,2.2,.9},{"naflbu9","tree03",25,16,-.15,.8,.8},
    {"naflbu9","tree03",29,47.5,-.15,1.1,.65}
};
}
double snowHeight(double x,double y){
    double rim=std::max(std::abs(x-32),std::abs(y-32)),edge=std::max(0.,rim-15.5),drift=.65+.25*std::sin(x*.31+y*.17)+.1*std::cos(y*.55);
    double t=std::clamp((rim-29)/3.,0.,1.);t=t*t*(3-2*t);return std::min(3.2,edge*edge*.032*drift)*(1-t)+3.2*t;
}
std::unique_ptr<Terrain> courtyard(const ResArchive& source,bool meshes){
    return courtyardHeader(source.read("zone11.mp"),meshes);
}
std::unique_ptr<Terrain> courtyardHeader(Bytes header,bool meshes){
    if(header.size()<38||u32(header,0)!=Terrain::MP_MAGIC)return nullptr;
    ArenaTerrainU32(header,8,2);ArenaTerrainU32(header,12,2);float altitude=8;uint32_t raw;std::memcpy(&raw,&altitude,4);ArenaTerrainU32(header,4,raw);
    std::vector<std::pair<std::string,Bytes>> files{{"zone11.mp",std::move(header)}};
    for(int sy=0;sy<2;++sy)for(int sx=0;sx<2;++sx){Bytes data(5+33*33*8+16*16*2,0);ArenaTerrainU32(data,0,Terrain::SEC_MAGIC);
        for(int y=0;y<33;++y)for(int x=0;x<33;++x){size_t p=5+(y*33+x)*8;ArenaTerrainU16(data,p+2,uint16_t(snowHeight(sx*32+x,sy*32+y)/8*65535));ArenaTerrainU32(data,p+4,(1000u<<22)|(1000u<<11)|1000u);}
        for(int y=0;y<16;++y)for(int x=0;x<16;++x){int gx=sx*16+x,gy=sy*16+y;uint16_t code=uint16_t((gx*3+gy*7)%2|(((gx*7+gy*3)%4)<<14));ArenaTerrainU16(data,5+33*33*8+(y*16+x)*2,code);}
        char name[64];std::snprintf(name,sizeof name,"zone11%03d%03d.sec",sx,sy);files.push_back({name,std::move(data)});}
    auto archive=ResArchive::fromBytes(ArenaTerrainArchive(files));return archive?Terrain::load(*archive,"zone11",meshes):nullptr;
}
const std::vector<Scenery>& scenery(){return ArenaScenery;}
Point boardOrigin(int player){const std::array<int,9> seats{1,2,3,4,0,5,6,7,8};auto found=std::find(seats.begin(),seats.end(),player);int cell=found==seats.end()?4:int(found-seats.begin());return {double(cell%3)*64,double(cell/3)*64};}
int boardAt(Point world){if(!world.finite()||world.x<0||world.y<0||world.x>=192||world.y>=192)return -1;const std::array<int,9> seats{1,2,3,4,0,5,6,7,8};return seats[size_t(int(world.x/64)+3*int(world.y/64))];}
Point boardWorld(int player,Point local){auto o=boardOrigin(player);return {local.x+o.x,local.y+o.y};}
Point boardLocal(int player,Point world){auto o=boardOrigin(player);return {world.x-o.x,world.y-o.y};}
bool insideBoard(Point p,double radius){return p.finite()&&p.x>=18.5+radius&&p.x<45.5-radius&&p.y>=18.5+radius&&p.y<45.5-radius;}
double figureFit(double width,double depth,double top){return std::min(1.,std::min(5.5/std::max(.1,std::max(width,depth)),3.6/std::max(.1,top)));}
} // namespace ei::arena
