#include "../EIFormats_coop_hud.h"
#include "../EIFormats_coop_views.h"
#include <limits>
#include "ei_test.h"

namespace {
ei::unitview::Record coopHudRecord(uint64_t entity,int owner) {
    ei::unitview::Record value;value.identity={entity,2,1,owner};value.party=value.alive=value.visible=true;
    value.health=30;value.maxHealth=60;value.stamina=12;value.maxStamina=24;value.enabledActions=15;
    value.name={ei::unitview::NameKind::Literal,"localized name"};value.spells={{"heal",true},{"unusable",false}};return value;
}
}
EI_TEST_CASE(coopHudFaces,"Coop normal HUD separates own roster cells and foreign hero inspection") {
    auto a=coopHudRecord(20,1),b=coopHudRecord(21,1),controlled=coopHudRecord(22,1),other=coopHudRecord(10,0),npc=coopHudRecord(12,0),dead=coopHudRecord(11,0);dead.alive=false;
    std::vector<ei::coophud::Subject> subjects{{&other,true,0},{&a,true,1},{&b,true,0},{&controlled,false,2},{&npc,false,1},{&dead,true,2}};
    const auto cells=ei::coophud::faces(subjects,{2,1,true});CHECK(cells.size()==4);
    CHECK(cells[0].entity==21 && cells[1].entity==20 && cells[2].entity==22 && cells[3].entity==10);
    CHECK(cells[0].own && !cells[3].own);CHECK(near(cells[0].cell.x,296));CHECK(near(cells[0].cell.w,56));
    CHECK(near(cells[3].cell.x,464));CHECK(near(cells[3].cell.y,522));CHECK(near(cells[3].cell.w,40));CHECK(near(cells[3].cell.h,78));
    const auto px=ei::coophud::pixels(cells[3].cell,3840,2160);CHECK(near(px.x,2150.4f,.001f));CHECK(near(px.y,1879.2f,.001f));CHECK(near(px.w,144));
    CHECK(ei::coophud::contains(px,px.x+px.w*.5f,px.y+px.h*.5f));CHECK(!ei::coophud::contains(px,px.x+px.w,px.y));
    CHECK(ei::coophud::faces(subjects,{2,-1,false}).empty());CHECK(ei::coophud::faces(subjects,{3,1,true}).empty());
}
EI_TEST_CASE(coopHudFrameSelection,"Coop frame selection filters ownership and world then merges without toggling") {
    auto a=coopHudRecord(20,1),b=coopHudRecord(21,1),foreign=coopHudRecord(22,2),dead=coopHudRecord(23,1),old=coopHudRecord(24,1);
    dead.alive=false;old.identity.epoch=1;
    const auto read=[&](uint64_t id)->const ei::unitview::Record* {for(const auto* v:{&a,&b,&foreign,&dead,&old})if(v->identity.entity==id)return v;return nullptr;};
    ei::coophud::Selection s;s.prepare({2,1,true});s.select(a);
    s.assign(std::vector<uint64_t>{20,22,23,24},read);CHECK(s.selected()==std::vector<uint64_t>({20}));
    s.assign(ei::controls::frameSelection(s.selected(),{20,21,21,22},true),read);CHECK(s.selected()==std::vector<uint64_t>({20,21}));
    s.assign(ei::controls::frameSelection(s.selected(),{21},false),read);CHECK(s.selected()==std::vector<uint64_t>({21}));
    s.assign(ei::controls::frameSelection(s.selected(),{},false),read);CHECK(s.selected()==std::vector<uint64_t>({21}));
    s.prepare({3,1,true});s.assign(std::vector<uint64_t>{20,21},read);CHECK(s.selected().empty());
}
EI_TEST_CASE(coopHudHostCompanionFaces,"Coop guest strip shows the host's companions after the host's hero, for quick heals") {
    // Owner report 2026-11-15: a guest saw the host's hero (Kir) but not its companions (Kel).
    auto own=coopHudRecord(20,1),host=coopHudRecord(10,0),kel=coopHudRecord(13,-1),third=coopHudRecord(30,2),pet=coopHudRecord(11,-1);
    std::vector<ei::coophud::Subject> subjects{{&third,true,0},{&kel,true,1},{&host,true,2},{&own,true,3},{&pet,true,4}};
    const auto cells=ei::coophud::faces(subjects,{2,1,true});CHECK(cells.size()==5);
    CHECK(cells[0].entity==20 && cells[1].entity==10 && cells[2].entity==13 && cells[3].entity==11 && cells[4].entity==30);
    CHECK(near(cells[2].cell.w,40) && near(cells[2].cell.y,522) && !cells[2].own);
    // Not flagged (a stray party unit), or on the host itself: no face for an ownerless unit.
    std::vector<ei::coophud::Subject> unflagged{{&own,true,0},{&kel,false,1}};CHECK(ei::coophud::faces(unflagged,{2,1,true}).size()==1);
    auto hostOwn=coopHudRecord(10,0);std::vector<ei::coophud::Subject> onHost{{&hostOwn,true,0},{&kel,true,1}};CHECK(ei::coophud::faces(onHost,{2,0,true}).size()==1);
    // A heal armed on the own hero targets the companion's face.
    ei::coophud::Selection ui;ui.prepare({2,1,true});ui.select(own);CHECK(ui.arm(own,"heal"));
    const auto heal=ui.request(own,ei::coop::Action::Cast,&kel);CHECK(heal && heal->target==13);
}
EI_TEST_CASE(coopHudFacesFit,"Coop face strip scales down to its room, never below 0.4") {
    std::vector<ei::unitview::Record> units;units.reserve(12);
    units.push_back(coopHudRecord(20,1));for(uint64_t i=0;i<11;++i)units.push_back(coopHudRecord(40+i,-1));
    std::vector<ei::coophud::Subject> subjects;for(size_t i=0;i<units.size();++i)subjects.push_back({&units[i],true,int(i)});
    const auto wide=ei::coophud::faces(subjects,{2,1,true});CHECK(near(wide.back().cell.x+wide.back().cell.w-wide.front().cell.x,56+11*40));
    const auto fit=ei::coophud::faces(subjects,{2,1,true},248);const float span=fit.back().cell.x+fit.back().cell.w-fit.front().cell.x;
    CHECK(near(span,248,.01f));CHECK(near(fit.front().cell.x+span*.5f,400,.01f));CHECK(near(fit.front().cell.y+fit.front().cell.h,600));
    CHECK(near(fit[1].cell.y+fit[1].cell.h,600));CHECK(near(fit.front().cell.h,90*248.f/496.f,.01f));
    const auto floor=ei::coophud::faces(subjects,{2,1,true},50);CHECK(near(floor.front().cell.w,56*.4f,.01f));
    // The room between the weapon bar and the belt: 1920x1080 with a 135 px dial and four weapons.
    const float room=ei::coophud::faceRoom(1920,1080,135,4);CHECK(near(room,2*std::min(960-(135*3+4.f),1920-135*3.5f-4-960)/1.8f,.01f));
    CHECK(ei::coophud::faceRoom(0,1080,135,4)==0);
}
EI_TEST_CASE(coopHudOwnership,"Coop normal HUD foreign inspection never grants command selection") {
    auto own=coopHudRecord(20,1),other=coopHudRecord(10,0);ei::coophud::Selection ui;ui.prepare({2,1,true});
    CHECK(ui.select(own));CHECK(!ui.select(other));CHECK(ui.selected()==std::vector<uint64_t>{20});
    CHECK(ui.inspect(other));CHECK(ui.inspected()==10);CHECK(ui.follow(other));CHECK(ui.followed()==10);
    CHECK(!ui.request(other,ei::coop::Action::Move,nullptr,1,2));
    CHECK(ui.request(own,ei::coop::Action::Move,nullptr,1,2));CHECK(ui.request(own,ei::coop::Action::Stop));
    CHECK(ui.request(own,ei::coop::Action::Attack,&other));CHECK(!ui.request(own,ei::coop::Action::Attack,&own));
    own.enabledActions=ei::unitview::bit(ei::unitview::Action::Stop);
    CHECK(!ui.request(own,ei::coop::Action::Move,nullptr,1,2));CHECK(ui.request(own,ei::coop::Action::Stop));
    own.alive=false;CHECK(!ui.request(own,ei::coop::Action::Stop));
}
EI_TEST_CASE(coopHudInspectionLoss,"Coop panel, inspection and follow agree after losing sight") {
    for (int player : {0, 1}) {
        const ei::coophud::Context ctx{2, player, true};
        auto unit=coopHudRecord(10,1-player);
        ei::coophud::Selection ui;
        ui.prepare(ctx);
        CHECK(ui.inspect(unit)); CHECK(ui.follow(unit)); CHECK(ei::coophud::panel(&unit,ctx).present);
        unit.visible=false;
        ui.refresh([&](uint64_t id){return id==10 ? &unit : nullptr;});
        CHECK(!ui.inspected()); CHECK(!ui.followed()); CHECK(!ei::coophud::panel(&unit,ctx).present);
        CHECK(!ui.inspect(unit)); CHECK(!ui.follow(unit));
        unit.visible=true;
        ui.refresh([&](uint64_t id){return id==10 ? &unit : nullptr;});
        CHECK(!ui.inspected()); CHECK(!ui.followed());
        unit.alive=false;
        CHECK(!ui.inspect(unit)); CHECK(!ui.follow(unit)); CHECK(!ei::coophud::panel(&unit,ctx).present);
    }
}
EI_TEST_CASE(coopHudKeepSelection,"A hidden companion stays selected until command, life or world changes") {
    for (int player : {0, 1}) {
        auto hero=coopHudRecord(20,player),hire=coopHudRecord(21,player);
        ei::coophud::Selection ui;
        ui.prepare({2,player,true});
        const auto read=[&](uint64_t id){return id==20?&hero:id==21?&hire:nullptr;};
        CHECK(ui.select(hero));CHECK(ui.select(hire,true));
        hero.visible=false;
        ui.refresh(read);
        const std::vector<uint64_t> both{20,21};
        CHECK(ui.selected()==both);
        CHECK(!ui.select(hero));CHECK(!ui.request(hero,ei::coop::Action::Stop));
        CHECK(ui.request(hire,ei::coop::Action::Stop));
        hero.visible=true;
        ui.refresh(read);
        CHECK(ui.selected()==both);CHECK(ui.request(hero,ei::coop::Action::Stop));
        hire.visible=false;hire.identity.owner=1-player;
        ui.refresh(read);
        hire.visible=true;hire.identity.owner=player;
        ui.refresh(read);
        CHECK(ui.selected()==std::vector<uint64_t>{20});
        hero.alive=false;ui.refresh(read);
        hero.alive=true;ui.refresh(read);CHECK(ui.selected().empty());
        CHECK(ui.select(hero));hero.identity.epoch=3;ui.refresh(read);CHECK(ui.selected().empty());
    }
}
EI_TEST_CASE(coopHudSelectedCast,"Coop uses the current living selection for a learned cast") {
    auto first=coopHudRecord(20,1),second=coopHudRecord(21,1),target=coopHudRecord(10,0);
    ei::coophud::Selection ui;ui.prepare({2,1,true});
    CHECK(ui.select(first));CHECK(ui.arm(first,"heal"));CHECK(ui.select(second));
    CHECK(!ui.request(first,ei::coop::Action::Cast,&target));
    const auto cast=ui.request(second,ei::coop::Action::Cast,&target);
    CHECK(cast && cast->actor==21 && cast->target==10 && cast->spell=="heal");
    second.enabledActions=0;
    CHECK(!ui.request(second,ei::coop::Action::Cast,&target));
    CHECK(!ui.arm(target,"heal"));
    second.identity.epoch=1;CHECK(!ui.arm(second,"heal"));
}
EI_TEST_CASE(coopHudPortraitCast,"Coop normal HUD portrait cast preserves actor selection and rejects unknown spell") {
    auto own=coopHudRecord(20,1),other=coopHudRecord(10,0);ei::coophud::Selection ui;ui.prepare({2,1,true});ui.select(own);
    CHECK(!ui.arm(own,"unknown"));CHECK(!ui.arm(own,"unusable"));CHECK(ui.arm(own,"heal"));
    const auto request=ui.request(own,ei::coop::Action::Cast,&other);CHECK(request);CHECK(request->actor==20 && request->target==10 && request->spell=="heal");
    CHECK(ui.selected()==std::vector<uint64_t>{20});CHECK(!ui.select(other));CHECK(ui.selected()==std::vector<uint64_t>{20});
    auto old=other;old.identity.epoch=1;CHECK(!ui.request(own,ei::coop::Action::Cast,&old));CHECK(ui.pendingSpell()=="heal");
    ui.cancel();CHECK(ui.pendingSpell().empty());CHECK(!ui.request(own,ei::coop::Action::Cast,&other));
    ui.arm(own,"heal");ui.prepare({3,1,true});CHECK(ui.selected().empty() && ui.pendingSpell().empty() && ui.inspected()==0);
    ui.prepare({2,1,true});ui.select(own);ui.arm(own,"heal");own.identity.owner=0;
    ui.refresh([&](uint64_t id)->const ei::unitview::Record* {return id==20?&own:id==10?&other:nullptr;});
    CHECK(ui.selected().empty() && !ui.request(own,ei::coop::Action::Cast,&other));
    // Losing the selection does not consume Game.pending_spell. A world or player change does.
    CHECK(ui.pendingSpell()=="heal");ui.prepare({2,0,true});CHECK(ui.pendingSpell().empty());
}
EI_TEST_CASE(coopHudBody,"Coop normal HUD uses actual maximum pools and signed body values without mutation") {
    auto own=coopHudRecord(20,1);own.hasBody=true;own.body[0].current=-4;own.body[0].maximum=10;own.body[0].state=1;
    const auto panel=ei::coophud::panel(&own,{2,1,true});CHECK(panel.present && panel.party);CHECK(near(panel.health,.5f) && near(panel.stamina,.5f));
    CHECK(panel.lost[0] && near(panel.fraction[0],0));CHECK(near(own.body[0].current,-4));CHECK(!ei::coophud::panel(&own,{3,1,true}).present);
}
EI_TEST_CASE(coopHudDisplayScale,"Coop panel display scale is versioned metadata and preserves current pose") {
    ei::coopview::Metadata meta;meta.epoch=1;meta.entity=20;meta.version=1;meta.owner=1;meta.party=true;
    meta.maxHealth=60;meta.maxStamina=24;meta.hasPanelScale=true;meta.infoScale=1.37f;meta.altitude=.42f;
    ei::coopview::Motion motion;motion.epoch=1;motion.entity=20;motion.serial=1;motion.metadata=1;motion.health=30;motion.stamina=12;motion.alive=motion.visible=true;motion.feet={123,-456,789};
    ei::coopview::Stream stream;CHECK(stream.prepare(1));CHECK(stream.baseline(meta,motion));
    CHECK(stream.read()->hasPanelScale && near(stream.read()->infoScale,1.37f) && near(stream.read()->altitude,.42f));
    meta.version=2;meta.infoScale=1.71f;CHECK(stream.metadata(meta)==ei::coopview::Decision::Accepted);
    CHECK(near(stream.read()->infoScale,1.71f) && stream.read()->feet==motion.feet && stream.read()->health==30 && stream.motionSerial()==1);
    meta.version=3;meta.infoScale=0;CHECK(stream.metadata(meta)==ei::coopview::Decision::Invalid);CHECK(stream.metadataVersion()==2);
    meta.infoScale=std::numeric_limits<float>::infinity();CHECK(stream.metadata(meta)==ei::coopview::Decision::Invalid);
    meta.infoScale=1;meta.altitude=std::numeric_limits<float>::quiet_NaN();CHECK(stream.metadata(meta)==ei::coopview::Decision::Invalid);
    meta.hasPanelScale=false;meta.infoScale=1;meta.altitude=0;CHECK(stream.metadata(meta)==ei::coopview::Decision::Accepted);CHECK(!stream.read()->hasPanelScale);
    const ei::coop::Manifest old{3,"game","content","native-coop-views-v3"},now{3,"game","content",ei::coopview::Rules};
    CHECK(ei::coop::compatible(old,now)!=ei::coop::Compatibility::Match);CHECK(ei::coopview::Protocol==3);
}
EI_TEST_CASE(coopHudSwarmAndFollowRequests,"Coop guest HUD respects the script-block Follow exemption for a living owned follower") {
    auto own=coopHudRecord(20,1),other=coopHudRecord(10,0);ei::coophud::Selection ui;ui.prepare({2,1,true});
    CHECK(ui.select(own));
    const auto swarm=ui.request(own,ei::coop::Action::Swarm,nullptr,4,5,true,3);
    CHECK(swarm && swarm->action==ei::coop::Action::Swarm && swarm->aim==3 && swarm->run && swarm->x==4);
    const auto follow=ui.request(own,ei::coop::Action::Follow,&other);
    CHECK(follow && follow->target==10);
    const auto formation=ui.request(own,ei::coop::Action::FormationFollow,&other);
    CHECK(formation && formation->action==ei::coop::Action::FormationFollow && formation->target==10);
    CHECK(!ui.request(own,ei::coop::Action::Follow,nullptr));
    // PAR-f32faf8: Follow on the unit itself is the leader release game.exe sends the clicked selected unit (0x5d3de0);
    // a formation follow still needs another unit.
    const auto release=ui.request(own,ei::coop::Action::Follow,&own);
    CHECK(release && release->target==20);CHECK(!ui.request(own,ei::coop::Action::FormationFollow,&own));
    // A script block disables Move and Swarm but permits Follow.
    own.enabledActions=0;
    CHECK(!ui.request(own,ei::coop::Action::Swarm,nullptr,4,5));
    for (auto action : {ei::coop::Action::Follow, ei::coop::Action::FormationFollow}) {
        CHECK(ui.request(own,action,&other));
        auto foreign=own;foreign.identity.owner=0;CHECK(!ui.request(foreign,action,&other));
        auto hidden=own;hidden.visible=false;CHECK(!ui.request(hidden,action,&other));
        auto dead=own;dead.alive=false;CHECK(!ui.request(dead,action,&other));
    }
    auto fallen=other;fallen.alive=false;own.enabledActions=15;
    CHECK(!ui.request(own,ei::coop::Action::Follow,&fallen));
}

EI_TEST_CASE(coopHudFacesAreTheHostStrip,"ONE-c51fa46: a guest's faces and the host's strip are one layout (hud::faceStrip)") {
    auto a=coopHudRecord(20,1),b=coopHudRecord(21,1),other=coopHudRecord(10,0);
    std::vector<ei::coophud::Subject> subjects{{&a,true,0},{&b,true,1},{&other,true,2}};
    for(const float room:{0.f,140.f}) {
        const auto guest=ei::coophud::faces(subjects,{2,1,true},room);
        const auto host=ei::hud::faceStrip({true,true,false},room);
        CHECK(guest.size()==3 && host.size()==3);
        for(size_t i=0;i<host.size();++i)
            CHECK(near(guest[i].cell.x,host[i].x) && near(guest[i].cell.y,host[i].y) && near(guest[i].cell.w,host[i].w) && near(guest[i].cell.h,host[i].h));
    }
    // Own cells 56 x 90, the other players' 40 x 78, bottoms on the screen's edge; a narrow room scales the strip.
    const auto cells=ei::hud::faceStrip({true,false});
    CHECK(near(cells[0].w,56) && near(cells[0].h,90) && near(cells[1].w,40) && near(cells[1].h,78) && near(cells[1].y,522));
    const auto fitted=ei::hud::faceStrip({true,false},48);
    CHECK(near(fitted[0].w,56*.5f) && near(fitted[0].y,600-90*.5f));
    ei::hud::Layout layout;layout.width=800;layout.height=600;
    CHECK(ei::hud::faceStripAt(layout,cells,cells[1].x+1,599)==1 && ei::hud::faceStripAt(layout,cells,10,10)==-1);
}
EI_TEST_CASE(coopHudStripMembersOneChoice,"CL-515: every seat's face strip chooses and orders its units through stripMembers") {
    using M=ei::coophud::StripMember;
    // The host (player 0): its party, then the guests' living heroes in this world, grouped by player.
    std::vector<M> host{{0,2,true,true,true,true,0},{1,0,true,true,false,true,1},{2,1,true,true,true,true,2},
                        {3,0,true,false,false,true,3},{4,0,true,true,false,true,4},{5,1,true,true,true,false,5},{6,3,true,false,true,true,6}};
    const auto onHost=ei::coophud::stripMembers(host,0);
    CHECK(onHost.size()==4);
    CHECK(onHost[0].entity==1 && onHost[1].entity==4 && onHost[2].entity==2 && onHost[3].entity==0);
    // A guest (player 1): its own first, then the host's hero and shown companions, then player 2's hero.
    std::vector<M> guest{{30,2,true,true,true,true,0},{13,-1,true,true,true,true,1},{10,0,true,true,true,true,2},
                         {20,1,true,true,false,true,3},{14,-1,true,true,false,true,4},{21,1,true,false,false,true,5}};
    const auto onGuest=ei::coophud::stripMembers(guest,1);
    CHECK(onGuest.size()==4);
    CHECK(onGuest[0].entity==20 && onGuest[1].entity==10 && onGuest[2].entity==13 && onGuest[3].entity==30);
    // faces() is the same choice over the seat's views.
    auto own=coopHudRecord(20,1),hostHero=coopHudRecord(10,0),kel=coopHudRecord(13,-1),third=coopHudRecord(30,2);
    std::vector<ei::coophud::Subject> subjects{{&third,true,0},{&kel,true,1},{&hostHero,true,2},{&own,false,3}};
    const auto cells=ei::coophud::faces(subjects,{2,1,true});
    CHECK(cells.size()==4 && cells[0].entity==20 && cells[1].entity==10 && cells[2].entity==13 && cells[3].entity==30);
}
