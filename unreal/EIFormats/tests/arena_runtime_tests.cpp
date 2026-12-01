#include "../EIFormats_arena_terrain.h"
#include "../EIFormats_aiopts.h"
#include "ei_test.h"
#include <cstring>
#include <set>

namespace {
void ArenaRuntimeU32(ei::Bytes& b,size_t p,uint32_t v){for(int i=0;i<4;++i)b[p+i]=uint8_t(v>>(i*8));}
ei::Bytes ArenaRuntimeHeader(){ei::Bytes b(38,0);ArenaRuntimeU32(b,0,ei::Terrain::MP_MAGIC);float height=100;uint32_t bits;std::memcpy(&bits,&height,4);ArenaRuntimeU32(b,4,bits);ArenaRuntimeU32(b,8,1);ArenaRuntimeU32(b,12,1);ArenaRuntimeU32(b,16,2);ArenaRuntimeU32(b,20,256);ArenaRuntimeU32(b,24,16);ArenaRuntimeU32(b,28,64);b[32]=1;return b;}
}
EI_TEST_CASE(testArenaCourtyard,"arena courtyard is immutable authored snow terrain with native collision meshes") {
    using namespace ei::arena;auto header=ArenaRuntimeHeader(),before=header;auto ground=courtyardHeader(header);CHECK(header==before&&ground&&ground->sectorsX==2&&ground->sectorsY==2&&ground->gridWidth()==65&&ground->sectors.size()==4);
    if(!ground)return;CHECK(ground->prefix=="zone11"&&ground->maxAltitude==8&&ground->textureSize==256&&ground->texturesCount==2);CHECK(ground->missingSectors==0&&ground->heightAt(32,32)==0);
    for(int y=19;y<=45;++y)for(int x=19;x<=45;++x)CHECK(ground->heightAt(float(x),float(y))==0);
    for(auto p:std::vector<ei::arena::Point>{{0,0},{64,64},{0,32},{32,0}})CHECK(near(ground->heightAt(float(p.x),float(p.y)),3.2f,.001f));
    for(auto& sector:ground->sectors)CHECK(!sector.land.empty()&&sector.water.empty());CHECK(scenery().size()==21&&scenery()[0].model=="stst13"&&scenery()[0].scale==.85);
    CHECK(!courtyardHeader(ei::Bytes(37,0)));auto headless=courtyardHeader(header,false);CHECK(headless&&headless->heightAt(32,32)==0);
}
EI_TEST_CASE(testArenaBoardCoordinates,"arena nine home board origins and fitted-body boundary remain explicit") {
    using namespace ei::arena;std::set<std::pair<int,int>> origins;for(int player=0;player<9;++player){auto origin=boardOrigin(player);origins.insert({int(origin.x),int(origin.y)});auto local=boardLocal(player,boardWorld(player,{27,32}));CHECK(local.x==27&&local.y==32);CHECK(insideBoard(local,2));}
    CHECK(origins.size()==9&&boardOrigin(0).x==64&&boardOrigin(0).y==64);for(int player=0;player<9;++player)CHECK(boardAt(boardWorld(player,{32,32}))==player&&boardAt(boardWorld(player,{.5,63.5}))==player);CHECK(boardAt({96,96})==0&&boardAt({10,10})==1&&boardAt({191.9,191.9})==8&&boardAt({-1,5})==-1&&boardAt({192,5})==-1);CHECK(insideBoard({20.5,20.5},2)&&!insideBoard({45.5,32})&&!insideBoard({44,32},2));CHECK(figureFit(2,2,3)==1&&near(float(figureFit(11,4,3)),.5f)&&near(float(figureFit(1,1,7.2)),.5f));
}
EI_TEST_CASE(testArenaCombatRandom,"arena combat float draws and states match Godot4.7 native RNG") {
    struct Golden{uint64_t seed;int64_t state;std::array<float,8> values;};
    const std::vector<Golden> rows{
        {31,-6384472288284784491ll,{.243127956986427f,.945137441158295f,.0949756056070328f,.0989664942026138f,.761149346828461f,.358921438455582f,.449737578630447f,.373745322227478f}},
        {7191,-6485904060738424531ll,{.232007086277008f,.911003947257996f,.550104677677155f,.337312191724777f,.335253149271011f,.234031513333321f,.42610028386116f,.699025213718414f}},
        {8123,-161259366688326143ll,{.20805387198925f,.703422367572784f,.869480967521667f,.943877696990967f,.196459203958511f,.334479093551636f,.583294272422791f,.117797836661339f}},
        {1337,-3182522540056783705ll,{.404458850622177f,.721849620342255f,.631100177764893f,.734276115894318f,.359831243753433f,.173913165926933f,.488316059112549f,.534710943698883f}}
    };
    for(const auto& row:rows){ei::shops::Pcg rng(row.seed);for(float expected:row.values)CHECK(rng.fraction()==expected);CHECK(int64_t(rng.state)==row.state);}
    ei::shops::Pcg zero(1);zero.state=0;CHECK(zero.fraction()==0&&zero.state==zero.inc);
}
EI_TEST_CASE(testArenaHunterChoice,"arena Hunter bonus enters native scoring before threshold without bypassing reach") {
    using namespace ei::aiopts;Caster caster;caster.hp=caster.maxHp=100;Candidate a;a.id=1;a.hp=100;a.healMax=100;Candidate b=a;b.id=2;b.pos={2,0};Option weapon;weapon.type=0;weapon.v[2]=10;Options options;options.a={weapon};Current current;current.target=a;
    auto safe=[](const Option&,const Candidate&){return true;};auto ignore=[](const Candidate&){};auto mark=[](const Option&,const Candidate& c){return c.id==2?1000.f:0.f;};
    CHECK(choose(options,caster,{a,b},{},current,false,safe,safe,ignore).target==1);CHECK(choose(options,caster,{a,b},{},current,false,safe,safe,ignore,mark).target==2);
    auto reach=[](const Option&,const Candidate& c){return c.id!=2;};CHECK(choose(options,caster,{a,b},{},current,false,safe,reach,ignore,mark).target==1);
    Option lasting=weapon;lasting.type=3;b.walking=true;CHECK(score(caster,b,lasting,{a,b},false,100,1000)==NoScore);
}
