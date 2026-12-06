#include "../EIFormats_arena.h"
#include "../EIFormats_arena_appearance.h"
#include "../EIFormats_arena_scenery.h"
#include "../EIFormats_music.h"
#include "ei_test.h"
#include "arena_presentation_golden.h"
#include <cstdlib>
#include <cstring>

namespace {
ei::Fig ArenaSceneryFigure(){
    ei::Fig f;f.n=1;f.vblocks=f.nblocks=f.comps=f.uvs=1;f.vOff=80;f.nOff=128;f.uvOff=192;f.iOff=200;f.cOff=200;f.data.resize(206);
    const float bounds[10]={0,0,0,-2,-1,-1,2,1,1,3};std::memcpy(f.data.data()+40,bounds,sizeof(bounds));
    const float vertex[12]={2,0,0,0,1,0,0,0,1,0,0,0};std::memcpy(f.data.data()+80,vertex,sizeof(vertex));return f;
}
std::unique_ptr<ei::Terrain> ArenaSceneryTerrain(){ei::Bytes h(38,0);auto put=[&](int p,uint32_t v){for(int i=0;i<4;++i)h[p+i]=uint8_t(v>>(i*8));};put(0,ei::Terrain::MP_MAGIC);float altitude=8;uint32_t bits;std::memcpy(&bits,&altitude,4);put(4,bits);put(8,2);put(12,2);put(16,2);put(20,256);put(24,16);put(28,64);h[32]=1;return ei::arena::courtyardHeader(h,false);}
struct ArenaMusicDeck : ei::music::Deck {
    std::string track;bool on=false;int starts=0;int64_t at=0;
    bool playing()const override{return on;}int64_t position()const override{return at;}
    bool start(const std::string& t,float& rate)override{track=t;on=true;++starts;rate=44100;return true;}
    void stop()override{on=false;track.clear();}void seekStart()override{at=0;}void setVolume(float)override{}
};
}
EI_TEST_CASE(testArenaRankAppearance,"arena palette and localized variant selection preserves recruit-only ownership") {
    using namespace ei::arena;
    CHECK(appearance("DRIADSNOWM9").texture=="driad01l");CHECK(appearance("driadsnowa9").texture=="driad01");
    CHECK(appearance("boarredf6",0,2,false).texture=="boar00");
    auto boar=appearance("boarredf6",0,2,true);CHECK(boar.texture=="boar01"&&boar.titlePrototype=="boardarkf6");
    auto ogre=appearance("ogregipatf17",15,2,true);CHECK(ogre.texture=="ogre02"&&ogre.lookRace=="OgreHadagan"&&ogre.titlePrototype=="ogrehadaganf17");
    CHECK(appearance("elementalicef8",22,0,true).lookRace=="Elemental Earth");CHECK(appearance("elementalicef8",22,2,true).lookRace.empty());
    CHECK(appearance("custom_mod",15,2,false).texture.empty()&&appearance("custom_mod",15,2,false).lookRace.empty());
    CHECK(appearance("dragonbrownm15",23,3,true).texture=="dragon02");
    // AUD-ff18c86: all three dragon ranks share dragonbrownm16 and the unicorn ranks unicornwhitem15; only the palette
    // tells them apart, so the inspector's slot-figure key (AEIPortraits::DollLook: the spawn texture) must see it.
    CHECK(prototype(23,0)==prototype(23,2)&&prototype(20,0)==prototype(20,2));
    CHECK(appearance(prototype(23,0),23,0,true).texture=="dragon00"&&appearance(prototype(23,1),23,1,true).texture=="dragon01"
        &&appearance(prototype(23,2),23,2,true).texture=="dragon02");
    CHECK(appearance(prototype(20,0),20,0,true).texture=="unicorn00"&&appearance(prototype(20,2),20,2,true).texture=="unicorn01");
}
EI_TEST_CASE(testArenaSceneryOwnership,"arena scenery scales owned render and collision geometry and preserves authored sources") {
    using namespace ei;auto mob=arena::sceneryMob();CHECK(mob.objects.size()==21&&mob.objects[0].templ=="stst13"&&mob.objects[20].texture=="tree03");
    Fig original=ArenaSceneryFigure();const Bytes before=original.data;auto terrain=ArenaSceneryTerrain();CHECK(terrain!=nullptr);if(!terrain)return;PlacedPart p;p.object=0;p.fig=&original;p.complexion={.5f,.5f,.5f};p.rotation=mob.objects[0].rotation;
    std::vector<PlacedPart> parts{p};std::vector<std::shared_ptr<FigModel>> keep;arena::prepareScenery(mob,*terrain,parts,keep);
    CHECK(original.data==before&&keep.size()==1&&parts[0].fig!=&original&&parts[0].fig==&keep[0]->parts[0].fig);
    // Godot Transform3D max(1,scale) box clearance, source candidate order.
    CHECK(near(mob.objects[0].position.x,14.26846f,.0001f)&&mob.objects[0].position.y==17);
    auto box=sight::figBox(*parts[0].fig,p.complexion);CHECK(near(box.max.x,1.7f)&&near(box.max.y,.85f));
    auto mesh=fig::build(*parts[0].fig,p.complexion);CHECK(mesh.positions.size()==1&&near(mesh.positions[0].x,1.7f)&&near(mesh.positions[0].y,.85f));
    CHECK(near(parts[0].objectPosition.x,mob.objects[0].position.x));
    auto other=arena::sceneryMob();std::vector<PlacedPart> again{p};arena::prepareScenery(other,*terrain,again,keep);CHECK(again[0].fig!=parts[0].fig&&parts[0].fig->data==again[0].fig->data&&original.data==before);
}
EI_TEST_CASE(testArenaMusicPlaylist,"arena combat playlist cuts at the bell and empty playlist retains campaign markers") {
    using namespace ei;ArenaMusicDeck deck;music::System m;m.deck=&deck;m.random=[](){return 1;};m.exists=[](const std::string&){return true;};
    reg::Value calm;calm.list=true;calm.strings={"calm"};m.table["Gipat"]["CalmOpen"]=calm;reg::Value fight=calm;fight.strings={"campaign"};m.table["Gipat"]["Combat"]=fight;
    reg::Value marks;marks.list=true;marks.numbers={30000};m.streams["calm.mp3"]["Markers1"]=marks;
    m.setZone("gipat",false);m.hold=false;m.tick(0,1000);CHECK(m.current()=="calm");
    m.combatTracks={"rage","fight"};m.tick(2,1100);CHECK(m.current()=="fight"&&deck.starts==2&&!m.hasPending());m.tick(2,1200);CHECK(deck.starts==2);
    m.combatTracks.clear();m.setZone("gipat",false);m.hold=false;m.tick(0,2000);m.tick(2,2100);CHECK(m.current()=="calm"&&m.hasPending()&&m.pending()=="campaign");
}

EI_TEST_CASE(testMusicFailedTrack,"music: a track whose decode failed is not left current") {
    // AUD-697f911: the deck took "dungeon" and its worker could not decode it. The rules held it as current, so a
    // second request kept "playing" the silent deck and the zone never scheduled another track.
    using namespace ei;ArenaMusicDeck deck;music::System m;m.deck=&deck;m.random=[](){return 1;};m.exists=[](const std::string&){return true;};
    m.setZone("gipat",false);m.hold=false;
    m.request("dungeon",music::NOW);CHECK(m.current()=="dungeon"&&deck.starts==1);
    m.deckFailed("other");CHECK(m.current()=="dungeon");  // a replaced track's late failure changes nothing
    m.deckFailed("dungeon");CHECK(m.current().empty()&&!deck.on);
    m.request("dungeon",music::NOW);CHECK(m.current()=="dungeon"&&deck.starts==2);
}

EI_TEST_CASE(testArenaAppearanceGodot,"arena appearance matches original Godot active recruits and mixed-case defaults") {
    for(const auto& v:arena_presentation_golden::appearances){auto a=ei::arena::appearance(v.id,v.family,v.rank,v.family>=0);CHECK(a.texture==v.texture&&a.lookRace==v.race&&a.titlePrototype==v.title);}
}
EI_TEST_CASE(testArenaSceneryGodot,"arena installed courtyard decorations match original Godot clearing placements") {
    const char* root=std::getenv("EI_ARENA_PRESENTATION_ROOT");if(!root||!*root)return;ei::GameData data;CHECK(data.open(root));if(!data.figures)return;
    auto archive=ei::ResArchive::open(data.findFile("maps/zone11.mpr"));CHECK(archive!=nullptr);if(!archive)return;auto terrain=ei::arena::courtyard(*archive);CHECK(terrain!=nullptr);if(!terrain)return;
    auto mob=ei::arena::sceneryMob();std::vector<std::shared_ptr<ei::FigModel>> keep;int missing=0;auto parts=ei::placeObjects(data,*terrain,mob,keep,&missing);CHECK(missing==0&&!parts.empty());
    ei::arena::prepareScenery(mob,*terrain,parts,keep);CHECK(mob.objects.size()==std::size(arena_presentation_golden::scenery));
    for(size_t i=0;i<mob.objects.size();++i){const auto& v=arena_presentation_golden::scenery[i];const auto& a=mob.objects[i];std::printf("SCENERY %zu %.9g %.9g expected %.9g %.9g\n",i,double(a.position.x),double(a.position.y),v.x,v.y);CHECK(a.templ==v.model&&near(a.position.x,float(v.x),.0002f)&&near(a.position.y,float(v.y),.0002f)&&near(a.position.z,float(v.z),.00001f));}
}
