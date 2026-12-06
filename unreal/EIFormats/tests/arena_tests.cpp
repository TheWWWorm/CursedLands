#include "../EIFormats_arena.h"
#include "ei_test.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <set>
#include <stdexcept>

namespace {
using namespace ei::arena;

// Explicit synthetic prototype dependency for state tests. No replacement
// content adapter is installed in production: databaseContent reads native DB.
Content ArenaTestContent(bool expansion = false) {
    return {[](const std::string& id) {
        Prototype p; p.exists=id!="missing";
        for (int f=0;f<int(families().size());++f) for (int rank=0;rank<3;++rank) if (prototype(f,rank)==id) {
            p.hasSpells=families()[f].role=="Magic"; p.attackRange=families()[f].role=="Ranged" ? 10 : 0;
            p.bow=families()[f].role=="Ranged"; p.baseLevel=f*3+rank; return p;
        }
        return p;
    },expansion};
}
std::vector<int> ArenaShopIds(const Run& r) { std::vector<int> out; for (auto& o:r.shop) out.push_back(o.family); return out; }
void ArenaOpeningArmy(Run& r) { for (int f:{0,3,4}) { r.shop[0]={f,0,false,true,{}}; CHECK(r.buy(0).empty()); } }
void ArenaSyntheticRound(Tournament& t) {
    t.stage="fight"; t.resolve(0,10,{20,10},{3,3});
    for (int i=0;i<int(t.pairings.size());++i) if (t.pairings[i].a!=0) t.recordDuel(i,0,{3,0});
}
Value ArenaPairValues(const Tournament& t) {
    Value::Array out; for (auto& p:t.pairings) out.push_back(Value::Array{p.a,p.b,p.ghost}); return out;
}
void ArenaRejectAtomic(Run& r,const Value& broken) { auto before=r.snapshot(); CHECK(!r.restore(broken)); CHECK(r.snapshot()==before); }
ei::Bytes ArenaDbField(uint8_t id,const ei::Bytes& body) {
    ei::Bytes out{id}; const uint32_t n=uint32_t(body.size()*2);
    if (n<256) out.push_back(uint8_t(n)); else for (int i=0;i<4;++i) out.push_back(uint8_t((n+1)>>(8*i)));
    out.insert(out.end(),body.begin(),body.end()); return out;
}
ei::Bytes ArenaDbInteger(int value) { ei::Bytes out; for (int i=0;i<4;++i) out.push_back(uint8_t(uint32_t(value)>>(8*i))); return out; }
ei::Bytes ArenaDbFloat(float value) { uint32_t bits; std::memcpy(&bits,&value,4); return ArenaDbInteger(int(bits)); }
ei::Bytes ArenaDbText(const std::string& text) { return ei::Bytes(text.begin(),text.end()); }
void ArenaDbAppend(ei::Bytes& out,const ei::Bytes& more) { out.insert(out.end(),more.begin(),more.end()); }
}

EI_TEST_CASE(testArenaEntryMode, "AUD-728cf56: Trials opens in the player's last mode and keeps its commander") {
    using namespace ei::arena;
    CHECK(entryMode(-1, 2, true) == 2);   // LiA Autochess again (before: Expedition)
    CHECK(entryMode(-1, 1, true) == 1 && entryMode(-1, 0, true) == 0);
    CHECK(entryMode(-1, 2, false) == 1);  // Lost in Astral gone: Autochess
    CHECK(entryMode(1, 2, true) == 1 && entryMode(2, 0, false) == 2);  // a caller's mode wins
    CHECK(entryMode(-1, 7, true) == 2 && entryMode(-1, -3, true) == 0 && entryMode(9, 0, true) == 2);
    // The commander is checked against the mode it opens in: a wrapped LiA hero stays in LiA Autochess.
    const std::string kept = validCommander("lia_hero:wrapped", true);
    CHECK(validCommander(kept, entryMode(-1, 2, true) == 2) == kept);
    CHECK(kept != "hero" && validCommander(kept, false) == "hero");  // in Expedition it became the hero
}

EI_TEST_CASE(testArenaLateCreepFormation, "AUD-713b068: late creep rounds keep the round-30 formation") {
    using namespace ei::arena;
    const auto content = ArenaTestContent();
    const auto same = [](const std::vector<Placement>& a, const std::vector<Placement>& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (a[i].id != b[i].id || a[i].point.x != b[i].point.x || a[i].point.y != b[i].point.y) return false;
        return true;
    };
    const auto round30 = enemies(30, 7191, content);
    CHECK(!round30.empty());
    CHECK(same(enemies(35, 7191, content), round30));  // an odd late round (before: seven creeps mirrored)
    CHECK(same(enemies(36, 7191, content), round30));  // an even one
    CHECK(!same(enemies(29, 7191, content), round30));  // the control: rounds up to 30 keep their own
}

EI_TEST_CASE(testArenaRules, "arena authored families, levels, damage and LiA opt-in") {
    using namespace ei::arena;
    CHECK(Version==17 && families().size()==39 && WaveCount==30 && MaxRounds==100);
    CHECK(prototype(28,2)=="orcmalef7" && prototype(38,2)=="orcfemalea7");
    CHECK(prototype(30,0)=="arena-lia/fox1" && families()[29].retired);
    auto base=activeFamilies(), lia=activeFamilies(true);
    CHECK(base.size()==30 && lia.size()==38 && std::find(base.begin(),base.end(),29)==base.end());
    CHECK(base.back()==38 && lia.back()==37 && std::find(base.begin(),base.end(),30)==base.end());
    CHECK(prototype(-1,0).empty() && prototype(39,0).empty() && prototype(0,3).empty());
    for (int f:lia) { CHECK(rankCopies(f,0)==1 && rankCopies(f,1)==3 && rankCopies(f,2)==9); CHECK(evolutionCopies(f,2)==0); CHECK(poolSize(f)==PoolCopies[families()[f].tier-1]); }
    for (int xp=0;xp<130;++xp) { int expected=3; while (expected<9 && xp>=LevelXp[expected+1]) ++expected; CHECK(levelForXp(xp)==expected); }
    const int expected[5][3]{{1,2,2},{1,2,3},{2,2,3},{2,3,3},{2,3,4}};
    for (int tier=1;tier<=5;++tier) for (int rank=0;rank<3;++rank) { int f=0; while (families()[f].tier!=tier) ++f; CHECK(playerDamage(f,rank)==expected[tier-1][rank]); CHECK(playerDamage(f,rank,true)==0); }
    CHECK(playerDamage(-1,0)==0 && playerDamage(40,0)==0 && playerDamage(0,3)==0);
    CHECK(preparationSeconds(0)==60 && preparationSeconds(1)==45 && preparationSeconds(2)==30);
    CHECK(near(float(starHealth(6,2)),5.4f) && near(float(starHealth(22,2)),4.6f));
    CHECK(near(float(starDamage(27,2)),4.48f) && near(float(starDamage(23,2)),3.68f));
    CHECK(savedFamilyCount(10)==40 && savedFamilyCount(12)==30 && savedFamilyCount(13)==28 && savedFamilyCount(14)==30 && savedFamilyCount(16)==38 && savedFamilyCount(17)==39);
    CHECK(savedPrototype(3,2,0)=="wolfgreyf1" && savedPrototype(11,3,1)=="orcfemalea5" && savedPrototype(12,3,1)=="orcfemalea5");
    CHECK(validCommander("hero:hadagan")=="hero" && validCommander("hero:jun")=="hero:jun");
    CHECK(validCommander("lia_hero:armored")=="lia_hero:unmasked" && validCommander("lia_hero",false)=="hero");
    CHECK(opponentCommanders("hero")[0]=="merc1" && opponentCommanders("hero",true)[0]=="lia_hero");
}

EI_TEST_CASE(testArenaGodotRandomVectors, "arena Godot seeded opening, refresh and equipment vectors") {
    using namespace ei::arena;
    // Captured from current ArenaRun/ArenaItems, Godot4.7 native Windows.
    // local/validation/unreal-arena-core-20261102/godot/ contains raw command/log.
    struct Golden { int seed; std::vector<int> opening, refresh; const char* openingState; const char* refreshState; };
    const std::vector<Golden> vectors{
        {31,{2,0,4,11,9,3},{3,5,4,28,28},"5494394493435483292","2734023230466003318"},
        {8123,{9,0,10,4,8,5},{7,3,3,5,12},"8470201390681211096","1179139652611628946"},
        {7191,{8,0,1,11,7,6},{11,9,4,12,5},"-6298020127690892332","3501073775677280878"},
        {8341,{8,7,28,3,12,1},{1,8,3,6,1},"6699312823670263586","5505016694783557676"},
    };
    for (auto& v:vectors) {
        Run r(ArenaTestContent()); r.begin(v.seed); CHECK(r.army.empty() && r.gold==10 && r.nextUid==1);
        CHECK(ArenaShopIds(r)==v.opening); CHECK(r.snapshot().get("rng").text()==v.openingState);
        Run copy(ArenaTestContent()); CHECK(copy.restore(r.snapshot())); CHECK(copy.snapshot()==r.snapshot());
        CHECK(r.refresh().empty() && copy.refresh().empty()); CHECK(ArenaShopIds(r)==v.refresh); CHECK(r.snapshot().get("rng").text()==v.refreshState); CHECK(r.snapshot()==copy.snapshot());
    }
    const std::vector<std::vector<std::string>> old{{"fang","guardian","berserker"},{"fang","echo","berserker"},{"thorn","fang","echo"},{"storm","thorn","berserker"}};
    const std::vector<std::vector<std::string>> current{{"vitality","prism","venom"},{"greatblade","staff","thorn"},{"covenant","sunblade","thunderbolt"},{"worldheart","covenant","chronicle"}};
    const int rounds[]{3,5,20,100}; for (int i=0;i<4;++i) { CHECK(itemOffers(31,rounds[i],1)==old[i]); CHECK(itemOffers(31,rounds[i],2)==current[i]); }
}

EI_TEST_CASE(testArenaNativeContent, "arena original database adapter and material weapon identities") {
    using namespace ei::arena;
    ei::Database db; ei::Bytes rows;
    auto row=[&](const std::string& name,int type,const std::string& weapon,float range,bool spells) {
        ei::Bytes body;
        ArenaDbAppend(body,ArenaDbField(0,ArenaDbText(name))); ArenaDbAppend(body,ArenaDbField(1,ArenaDbInteger(type)));
        ArenaDbAppend(body,ArenaDbField(2,ArenaDbText(weapon))); ArenaDbAppend(body,ArenaDbField(3,ArenaDbFloat(range)));
        ArenaDbAppend(body,ArenaDbField(4,spells ? ArenaDbField(0,ArenaDbText("scouting")) : ei::Bytes{}));
        ArenaDbAppend(body,ArenaDbField(5,ArenaDbFloat(17))); ArenaDbAppend(rows,ArenaDbField(0,body));
    };
    row("human bow",8,"Test bow.bronze@4|fireball",0,false); row("human seer",0,"",0,true); row("natural bow",5,"",10,false);
    db.parseFile(ArenaDbField(0,ArenaDbField(0,rows)),{{"monster_prototypes","SISFsF","name,weapon_type_id,weapon,attack_range,spells,base_level"}});
    ei::Bytes weapon; ArenaDbAppend(weapon,ArenaDbField(0,ArenaDbText("test bow"))); ArenaDbAppend(weapon,ArenaDbField(1,ArenaDbInteger(6)));
    db.parseFile(ArenaDbField(0,ArenaDbField(0,ArenaDbField(0,weapon))),{{"weapons","SI","name,type_id"}});
    auto content=databaseContent(db,true); auto bow=content.lookup("human bow"),seer=content.lookup("human seer"),natural=content.lookup("natural bow");
    CHECK(content.expansionMounted && bow.exists && bow.bow && !bow.hasSpells && bow.baseLevel==17);
    CHECK(!bow.ranged() && seer.ranged() && seer.hasSpells && natural.ranged() && natural.bow);
    CHECK(!content.lookup("missing").exists && migratedFamily("human bow",content)==11 && migratedFamily("human seer",content)==13);
}

EI_TEST_CASE(testArenaVoidRound, "a round whose board could not be set up does not count (Q-49)") {
    using namespace ei::arena;
    // Expedition: no life lost, no gold, and the same wave is played again (before: a failed board left the fight
    // stage running for ever, and a missing side decided the round).
    Run r(ArenaTestContent()); r.begin(31); ArenaOpeningArmy(r);
    CHECK(r.startBattle().empty() && r.stage=="fight");
    const int lives=r.lives, gold=r.gold, wave=r.wave;
    r.voidRound();
    CHECK(r.stage=="result" && r.lives==lives && r.gold==gold && r.lastResult.get("void").boolean());
    CHECK(r.lastResult.get("health_lost").integer()==0 && r.lastResult.get("winner").integer()==-1);
    r.advance();
    CHECK(r.stage=="prepare" && r.wave==wave && r.startBattle().empty());
    r.resolve(0,10,{20,4}); CHECK(r.stage=="result" && !r.lastResult.get("void").boolean()); r.advance(); CHECK(r.wave==wave+1);
    // Tournament with live boards: a voided board costs its player nothing, the others settle as before.
    Tournament t(ArenaTestContent()); t.begin(7191); t.wave=4; t.choosePairings(); t.liveBoards=true; t.stage="fight";
    std::vector<int> before; for (int p=0;p<9;++p) before.push_back(t.health(p));
    t.voidBoard(1); CHECK(t.stage=="fight" && t.company(1).lastResult.get("void").boolean());
    for (int p=2;p<9;++p) t.recordBoard(p,0,{3,0});
    t.resolve(0,5,{0,0},{3,0});
    CHECK(t.stage=="result" && t.health(1)==before[1]);
    // A void for seat zero settles too.
    Tournament u(ArenaTestContent()); u.begin(7191); u.wave=4; u.choosePairings(); u.liveBoards=true; u.stage="fight";
    const int seat=u.health(0); for (int p=1;p<9;++p) u.recordBoard(p,0,{3,0}); u.voidRound();
    CHECK(u.stage=="result" && u.health(0)==seat && u.lastResult.get("void").boolean());
}

EI_TEST_CASE(testArenaEconomy, "arena battle savings, income streaks, training and undo") {
    using namespace ei::arena;
    Run r(ArenaTestContent()); r.begin(31); ArenaOpeningArmy(r);
    for (int bank:{0,9,10,19,20,29,30,39,40,49,50,59,99}) { r.gold=bank; CHECK(r.incomePreview().interest==std::min(5,bank/10)); CHECK(r.incomePreview().total()==6+std::min(5,bank/10)); }
    r.gold=50; CHECK(r.startBattle().empty()); r.gold=0; r.resolve(0,12,{20,4}); CHECK(r.gold==11 && r.lastResult.get("income").get("interest").integer()==5);
    r.resolve(0,12,{20,4}); CHECK(r.gold==11);
    for (int i=0;i<5;++i) { r.advance(); if (r.stage=="reward") CHECK(r.chooseReward(0).empty()); r.gold=0; CHECK(r.startBattle().empty()); r.resolve(0,10,{20,4}); CHECK(r.lastResult.get("income").get("streak").integer()==(i==4 ? 2 : i>=1 ? 1 : 0)); }
    r.advance(); if (r.stage=="reward") CHECK(r.chooseReward(0).empty()); int bank=r.gold; CHECK(r.startBattle().empty()); r.resolve(1,10,{4,20}); r.advance();
    CHECK(r.gold==bank+5+std::min(5,bank/10) && r.incomePreview().streak==0 && r.wave==8);
    for (int threshold:{6,18,36,55,80,110}) {
        r.begin(34); r.gold=30; r.training=threshold-1; auto before=r.snapshot(); int level=r.capacity();
        CHECK(r.levelNeeded()-r.levelProgress()==1); CHECK(r.train().empty() && r.capacity()==level+1 && r.gold==25);
        r.undo(); CHECK(r.snapshot()==before);
    }
    r.begin(35); r.gold=30; r.training=109; CHECK(r.train().empty() && r.training==110 && r.capacity()==9); auto capped=r.gold; CHECK(!r.train().empty() && r.gold==capped);
    for (int xp:{110,115,126}) { auto saved=r.snapshot(); saved["training"]=xp; Run copy(ArenaTestContent()); CHECK(copy.restore(saved)); CHECK(copy.training==xp && copy.experience()==110 && copy.levelProgress()==0 && copy.levelNeeded()==0); CHECK(!copy.train().empty()); CHECK(copy.restore(copy.snapshot())); }
    r.begin(6200); CHECK(r.train().empty()); CHECK(!r.train().empty() && r.gold==5);
}

EI_TEST_CASE(testArenaRecruitsAndFormation, "arena purchases, stable merges, sales, formation and reserves") {
    using namespace ei::arena;
    Run r(ArenaTestContent()); r.begin(8341); r.gold=100;
    for (int i=0;i<9;++i) { r.shop[0]={0,0,false,true,{}}; CHECK(r.buy(0).empty()); }
    CHECK(r.army.size()==1 && r.army[0].uid==1 && r.army[0].rank==2 && r.army[0].investment==9 && r.army[0].deployed);
    int uid=r.army[0].uid; auto point=r.army[0].point; CHECK(r.saleValue(r.army[0])==6);
    r.undo(); CHECK(r.army.size()==4 && r.gold==92); CHECK(r.unit(uid)->rank==1 && r.unit(uid)->point.distance(point)==0);
    r.begin(7319); int a=r.recruit(0,0,1),b=r.recruit(1,0,1); r.reserveSlots(); auto original=r.snapshot(); int bank=r.gold;
    CHECK(r.bench(a,6).empty() && r.unit(a)->benchSlot==6); CHECK(r.reserveSlots()[0]==0 && r.reserveSlots()[6]==a);
    CHECK(r.bench(a,1).empty() && r.unit(b)->benchSlot==6 && r.gold==bank); r.undo(); CHECK(r.unit(a)->benchSlot==6 && r.unit(b)->benchSlot==1); r.undo(); CHECK(r.snapshot()==original);
    CHECK(r.deploy(a,{20,20}).empty()); auto before=r.snapshot(); CHECK(!r.deploy(b,{22.49,20}).empty() && r.snapshot()==before); CHECK(r.deploy(b,{22.5,20}).empty());
    CHECK(!r.deploy(a,{30.5,20}).empty() && !r.deploy(a,{20,44}).empty());
    CHECK(!r.deploy(a,{std::numeric_limits<double>::quiet_NaN(),30}).empty());
    int c=r.recruit(3,0,1); r.reserveSlots(); auto slot=r.unit(c)->benchSlot; CHECK(r.swapFromBench(c,a).empty() && r.unit(c)->deployed && !r.unit(a)->deployed && r.unit(a)->benchSlot==slot);
    r.stage="fight"; CHECK(!r.bench(c).empty() && !r.sell(c).empty()); CHECK(r.bench(a,4).empty() && r.sell(a).empty());
    auto combatGold=r.gold; r.shop[0]={4,0,false,true,{}}; CHECK(r.buy(0).empty()); CHECK(r.gold==combatGold-1 && !r.army.back().deployed && !r.canUndo());
    r.stage="prepare"; r.preparingBattle=true; auto locked=r.snapshot(); CHECK(!r.bench(b).empty() && !r.deploy(b,{25,32}).empty() && !r.buy(0).empty() && r.snapshot()==locked);
    r.preparingBattle=false; r.army.clear(); r.training=110;
    for (int f:{0,1,2,3,4,6,7,9,11}) r.recruit(f,1,5); r.arrange(); CHECK(r.deployedCount()==9);
    auto friendly=formationFor(r.army,0), enemy=formationFor(r.army,1); CHECK(friendly.size()==9 && enemy.size()==9);
    for (int i=0;i<9;++i) { CHECK(enemy[i].point.x==64-friendly[i].point.x && enemy[i].point.y==friendly[i].point.y && enemy[i].uid==friendly[i].uid); for (int j=0;j<i;++j) CHECK(friendly[i].point.distance(friendly[j].point)>=2.5); }
}

EI_TEST_CASE(testArenaShopRecovery, "arena sixth-slot locks, recoverable openings and revealed randomness") {
    using namespace ei::arena;
    Run r(ArenaTestContent()); r.begin(6199); r.lockOffer(5); int held=r.shop[5].family; CHECK(r.refresh().empty()); CHECK(r.shop.size()==6 && r.shop[5].locked && r.shop[5].family==held);
    r.lockOffer(5); CHECK(r.refresh().empty() && r.shop.size()==5);
    r.begin(6100); while (r.spendingError(r.refreshCost()).empty()) CHECK(r.refresh().empty()); CHECK(r.gold>=1 && r.army.empty());
    bool affordable=false; for (int i=0;i<int(r.shop.size());++i) if (r.purchaseError(i).empty()) { affordable=true; CHECK(r.buy(i).empty()); break; } CHECK(affordable && r.deployedCount()==1);
    CHECK(r.canUndo()); r.freeRefresh=true; CHECK(r.refresh().empty() && !r.canUndo());
    for (int i=0;i<int(r.shop.size());++i) if (r.shop[i].family>=0 && !r.shop[i].locked) r.lockOffer(i); auto before=r.snapshot(); CHECK(!r.refresh().empty() && r.snapshot()==before);
    r.begin(6202); r.gold=100; r.deploymentCheck=[](Point){return false;};
    for (int i=0;i<8;++i) { r.shop[0]={i%2,2,false,true,{}}; CHECK(r.buy(0).empty()); }
    CHECK(r.benchCount()==8); r.shop[0]={2,0,false,true,{}}; CHECK(!r.buy(0).empty());
    r.army.clear(); for (int i=0;i<6;++i) r.recruit(3,2,9); r.recruit(2,0,1); r.recruit(2,0,1); r.reserveSlots(); CHECK(r.buy(0).empty() && r.benchCount()==7);
}

EI_TEST_CASE(testArenaEquipmentState, "arena deterministic equipment ownership, rewards and merge returns") {
    using namespace ei::arena;
    Run r(ArenaTestContent()); r.begin(31); ArenaOpeningArmy(r); auto shopState=r.rng.state;
    r.offerItemsAfter(3); CHECK(r.pendingItems==itemOffers(31,3) && r.rng.state==shopState); auto offers=r.pendingItems;
    r.offerItemsAfter(3); CHECK(r.pendingItems==offers && r.items.empty());
    CHECK(r.chooseItem(1).empty()); int unit=r.army[0].uid; CHECK(r.equipItem(1,unit).empty() && r.itemFor(unit)==offers[1]);
    r.offerItemsAfter(5); auto later=r.pendingItems; r.offerItemsAfter(10); CHECK(r.items.size()==2 && r.items.back().kind==later[0]);
    r.settleItemChoice(); CHECK(r.items.size()==3 && r.pendingItems.empty());
    r.items.push_back({r.nextItemUid++,0,"blade"}); int otherItem=r.items.back().uid; CHECK(r.equipItem(otherItem,unit).empty() && r.items[0].unitUid==0 && r.itemFor(unit)=="blade");
    int consumed=r.recruit(0,0,1); r.items.push_back({r.nextItemUid++,consumed,"mail"}); r.recruit(0,0,1); r.combineReady(); CHECK(r.unit(unit)->rank==1 && r.itemFor(unit)=="blade" && r.items.back().unitUid==0);
    {
        // AUD-2870034: a claimed camp companion completing its family's copies evolves at once (before: only after
        // the next purchase, as combineReady ran while the stage was still "reward").
        Run c(ArenaTestContent()); c.begin(31);
        const int need=evolutionCopies(13,1);
        if (need>1) {
            for (int i=0;i<need-1;++i) c.recruit(13,1,1);
            auto count=[&c](int rank){int n=0;for (auto& u:c.army) n+=u.family==13 && u.rank==rank;return n;};
            const int before=count(2);
            c.stage="reward"; c.rewards={Value::Object{{"kind","companion"},{"prototype",prototype(13,1)}}};
            CHECK(c.chooseReward(0).empty() && c.stage=="prepare");
            CHECK(count(1)==0 && count(2)==before+1);
            Run back(ArenaTestContent()); CHECK(back.restore(c.snapshot()) && back.snapshot()==c.snapshot());
        }
    }
    CHECK(r.sell(unit).empty() && r.items[3].unitUid==0); auto saved=r.snapshot(); Run copy(ArenaTestContent()); CHECK(copy.restore(saved) && copy.snapshot()==saved);
    auto extended=saved; extended["items"].array()[0]["note"]="preserved metadata"; extended["army"].array()[0]["custom_number"]=2.5;
    CHECK(copy.restore(extended) && copy.snapshot()==extended);
    auto malformed=saved; malformed["items"].array()[0]["kind"]="not-an-item"; ArenaRejectAtomic(copy,malformed);
    malformed=saved; malformed["items"].array()[0]["unit_uid"]=9999; ArenaRejectAtomic(copy,malformed);
    malformed=saved; malformed["item_offers"]=Value::Array{"blade","blade","blade"}; ArenaRejectAtomic(copy,malformed);
}

EI_TEST_CASE(testArenaSnapshotValidation, "arena strict atomic saves, interrupted fights and legacy migration") {
    using namespace ei::arena;
    Run r(ArenaTestContent()); r.begin(31); ArenaOpeningArmy(r); auto saved=r.snapshot(); Run copy(ArenaTestContent()); CHECK(copy.restore(saved) && copy.snapshot()==saved);
    for (auto* key:{"training","battle_savings","gold","next_uid"}) for (Value bad:{Value(-1),Value(1.5),Value("3"),Value(true)}) { auto v=saved; v[key]=bad; ArenaRejectAtomic(copy,v); }
    for (Value bad:{Value("NaN"),Value("9223372036854775808"),Value(31),Value("")}) { auto v=saved; v["rng"]=bad; ArenaRejectAtomic(copy,v); }
    auto v=saved; v["army"].array()[1]["uid"]=v["army"].array()[0].get("uid"); ArenaRejectAtomic(copy,v);
    v=saved; v["army"].array()[0]["prototype"]="missing"; ArenaRejectAtomic(copy,v);
    v=saved; v["army"].array()[0]["point"].array()[0]=std::numeric_limits<double>::infinity(); ArenaRejectAtomic(copy,v);
    v=saved; v["army"].array()[1]["point"]=v["army"].array()[0].get("point"); ArenaRejectAtomic(copy,v);
    v=saved; v["shop"].array()[0]["locked"]=1; ArenaRejectAtomic(copy,v);
    v=saved; v["shop"].array()[0]["family"]=-1; v["shop"].array()[0]["locked"]=true; ArenaRejectAtomic(copy,v);
    v=saved; v["boons"]=Value::Array{"reserve","reserve"}; ArenaRejectAtomic(copy,v);
    v=saved; v["stage"]="won"; ArenaRejectAtomic(copy,v);
    v=saved; v["training"]=5.0; CHECK(copy.restore(v) && copy.training==5); // JSON integral floats are valid
    v=saved; v["army"].array()[0]["item"]="chronicle"; CHECK(copy.restore(v) && copy.itemFor(copy.army[0].uid).empty() && copy.snapshot().get("army").array()[0].get("item").empty());
    {
        // CL-347: one countdown for both seats: the preparation's as elapsePreparation, the result's clamped at 0.
        Run clock(ArenaTestContent()); clock.begin(5); float result=1.5f;
        const double prep=clock.preparationLeft;
        CHECK(clock.stage=="prepare" && !clock.elapseStage(1, result) && clock.preparationLeft==prep-1 && result==1.5f);
        clock.stage="result";
        CHECK(!clock.elapseStage(1, result) && result==0.5f && clock.elapseStage(1, result) && result==0.f);
        clock.stage="fight"; result=2.f;
        CHECK(!clock.elapseStage(1, result) && result==2.f);
    }
    CHECK(r.startBattle().empty()); r.elapsePreparation(100); auto fight=r.snapshot(); CHECK(copy.restore(fight) && copy.stage=="prepare" && copy.preparationLeft==60 && copy.gold==r.gold);
    r.begin(32); int uid=r.recruit(0,0,1); r.army[0].deployed=true; r.army[0].point={28,32}; auto legacy=r.snapshot(); legacy["version"]=3; legacy["preparation_left"]=45; legacy["pact"]=""; legacy["pact_rank"]=0; legacy["shop"]=Value::Array{};
    for (int i=0;i<5;++i) legacy["shop"].array().push_back(Value::Object{{"family",i},{"rank",0},{"locked",false}});
    legacy.object().erase("training"); legacy.object().erase("battle_savings"); CHECK(copy.restore(legacy) && copy.training==0 && copy.unit(uid)->prototype==prototype(0,0));
    Run retired(ArenaTestContent()); retired.begin(32); retired.recruit(29,0,3); auto old=retired.snapshot(); CHECK(copy.restore(old) && copy.army[0].family==29);
    old["version"]=14; old["shop"].array()[0]["family"]=29; CHECK(copy.restore(old) && copy.shop[0].family==-1);
    old["version"]=13; ArenaRejectAtomic(copy,old);
    Run expanded(ArenaTestContent(true)); expanded.expansion=true; expanded.begin(8123); expanded.recruit(30,0,1); auto lia=expanded.snapshot(); CHECK(!copy.restore(lia));
    Run liaison(ArenaTestContent(true)); CHECK(liaison.restore(lia) && liaison.expansion && liaison.army[0].prototype=="arena-lia/fox1");
    lia["version"]=15; ArenaRejectAtomic(liaison,lia);
}

EI_TEST_CASE(testArenaSharedPool, "arena shared finite pool reservation, exhaustion, merging and elimination") {
    using namespace ei::arena;
    Run unlimited(ArenaTestContent()); unlimited.begin(4411); CHECK(!unlimited.sharesPool() && unlimited.poolLeft().empty());
    Tournament t(ArenaTestContent()); t.begin(8123); auto left=t.poolLeft(); std::map<int,int> held;
    for (int p=0;p<9;++p) { CHECK(t.company(p).sharesPool()); for (auto& o:t.company(p).shop) if (o.family>=0) held[o.family]+=rankCopies(o.family,o.rank); }
    for (int f:activeFamilies()) CHECK(left.at(f)==poolSize(f)-held[f]); CHECK(t.company(3).poolLeft()==left);
    for (int p=0;p<9;++p) { t.company(p).training=110; t.company(p).wave=20; }
    std::map<int,int> bought;
    for (int pass=0;pass<60;++pass) for (int p=0;p<9;++p) {
        auto& c=t.company(p); c.gold=1000; for (auto& o:c.shop) if (o.family>=0) { ++bought[o.family]; c.recruit(o.family,0,1); o=Offer{}; }
        c.rollShop(false); for (auto& [family,count]:t.poolLeft()) CHECK(count>=0);
    }
    for (int f:activeFamilies()) { CHECK(bought[f]<=poolSize(f)); if (families()[f].tier==5) CHECK(t.poolLeft().at(f)==0); }
    auto& c=t.company(0); auto before=t.poolLeft(); c.combineReady(); CHECK(t.poolLeft()==before);
    if (!c.army.empty()) { auto e=c.army[0]; int count=rankCopies(e.family,e.rank),bank=t.poolLeft().at(e.family); c.army.erase(c.army.begin()); CHECK(t.poolLeft().at(e.family)==bank+count); }
    auto alive=t.poolLeft(); std::map<int,int> returned; auto& rival=t.company(4); for (auto& e:rival.army) returned[e.family]+=rankCopies(e.family,e.rank); for (auto& o:rival.shop) if (o.family>=0) returned[o.family]+=rankCopies(o.family,o.rank);
    t.rivalHealth[3]=0; auto after=t.poolLeft(); for (auto& [f,n]:returned) CHECK(after.at(f)==alive.at(f)+n);
    // AUD-61e1fa2: a rival a finished board eliminates mid-fight keeps its copies until the round settles (the
    // fight's snapshot restores it), so shopping during combat cannot overdraw the pool on Continue.
    {
        Tournament f(ArenaTestContent()); f.begin(7191); f.wave=4; f.choosePairings(); f.liveBoards=true; f.stage="fight"; f.rivalHealth[0]=1;
        std::map<int,int> back; for (auto& e:f.company(1).army) back[e.family]+=rankCopies(e.family,e.rank); for (auto& o:f.company(1).shop) if (o.family>=0) back[o.family]+=rankCopies(o.family,o.rank);
        const auto fighting=f.poolLeft(); f.recordBoard(1,1,{0,3}); CHECK(f.health(1)==0 && f.poolLeft()==fighting);
        Tournament copy(ArenaTestContent()); CHECK(copy.restore(f.snapshot()) && copy.health(1)==1 && copy.poolLeft()==fighting);
        f.recordBoard(2,1,{0,3}); for (int p=3;p<9;++p) f.recordBoard(p,0,{3,0}); f.resolve(0,5,{0,0},{3,0});
        CHECK(f.stage=="result"); const auto settled=f.poolLeft(); for (auto& [family,n]:back) CHECK(settled.at(family)>=fighting.at(family)+n);
    }
    // Tier exhaustion falls back lower before higher, weighted by copies.
    std::map<int,int> one; for (int f:activeFamilies()) one[f]=0; one[0]=1; CHECK(c.draw(5,one)==0); one[0]=0; one[23]=1; CHECK(c.draw(1,one)==23); one[23]=0; CHECK(c.draw(3,one)==-1);
}

EI_TEST_CASE(testArenaTournamentPairings, "arena Godot nine-company shops, pairings and ghost ownership") {
    using namespace ei::arena;
    Tournament t(ArenaTestContent()),copy(ArenaTestContent()); t.begin(8123); copy.begin(8123); CHECK(t.snapshot()==copy.snapshot()); CHECK(t.lives==100 && t.rivals.size()==8 && t.alivePlayers().size()==9);
    {
        // AUD-063119e: a watched rival that falls hands the view to the player's own board, else the first living one.
        Tournament w(ArenaTestContent()); w.begin(8123);
        CHECK(w.watchable(5)==5);
        w.rivalHealth[4]=0; CHECK(w.watchable(5)==0);
        w.lives=0; w.rivalHealth[0]=0; CHECK(w.watchable(5)==2 && w.watchable(0)==2 && w.watchable(3)==3);
    }
    {
        // AUD-754298f: past round 30 a rival's wave stays 30; its board seed still follows the round (before: seat 1
        // got the same seed at rounds 31 and 32). Up to 30 and on the player's board the seed is battleSeed().
        Tournament s(ArenaTestContent()); s.begin(7191);
        s.wave=12; s.rivals[0].wave=12; CHECK(s.boardSeed(1)==s.rivals[0].battleSeed() && s.boardSeed(0)==s.battleSeed());
        s.rivals[0].wave=30; s.wave=31; const auto r31=s.boardSeed(1); s.wave=32; const auto r32=s.boardSeed(1);
        CHECK(r31!=r32 && r32-r31==104729);
        s.wave=31; CHECK(s.boardSeed(1)==r31);  // the same round (a reload) gives the same seed again
    }
    {
        // AUD-759a24b: past round 30 a rival's result carried its capped wave (30), so the standings read a newly
        // finished board as unresolved in round 31 and every result as stale from round 32. Results now carry the
        // tournament's round.
        Tournament s(ArenaTestContent()); s.begin(7191);
        for (const int round : {31, 32}) {
            s.wave=round; s.stage="fight"; s.boardResults.clear(); for (auto& r:s.rivals) r.wave=30;
            CHECK(s.standingResult(1,false)==-2 || Tournament::resultRound(s.company(1).lastResult)==round-1);
            s.recordBoard(1,1,{0,3});
            CHECK(Tournament::resultRound(s.company(1).lastResult)==round && s.company(1).lastResult.get("wave").integer()==30);
            CHECK(s.standingResult(1,false)==1);  // the finished board's colour in its battle (before: none)
            s.stage="result"; CHECK(s.standingResult(1,false)==1);  // after settlement too
        }
        // A result from an earlier round does not colour this round's fight.
        s.wave=33; s.stage="fight"; CHECK(s.standingResult(1,false)==-2 && s.standingResult(1,true)==1);
        // A saved result with no round reads its wave, as before.
        Value old=s.company(1).lastResult; old.object().erase("round"); CHECK(Tournament::resultRound(old)==30);
    }
    const std::vector<std::vector<int>> shops{{9,0,10,4,8,5},{9,0,12,8,2,5},{2,7,5,3,9,1},{3,1,9,8,12,2},{5,2,6,28,12,1},{9,5,3,28,1,11},{9,1,10,2,8,3},{9,5,8,7,1,3},{2,12,4,11,1,5}};
    for (int p=0;p<9;++p) CHECK(ArenaShopIds(t.company(p))==shops[p]); CHECK(t.pairings.size()==9 && t.isCreepRound());
    t.wave=4; t.choosePairings(); Value expected=Value::Array{Value::Array{0,3,false},Value::Array{4,2,false},Value::Array{7,6,false},Value::Array{1,8,false},Value::Array{5,4,true}}; CHECK(ArenaPairValues(t)==expected);
    t.wave=6; t.choosePairings(); expected=Value::Array{Value::Array{0,4,false},Value::Array{8,2,false},Value::Array{3,6,false},Value::Array{5,7,false},Value::Array{1,7,true}}; CHECK(ArenaPairValues(t)==expected && t.previousOpponent==4);
    for (auto& pair:t.pairings) if (pair.ghost) pair.b=0;
    CHECK(copy.restore(t.snapshot())); t.stage="fight"; t.resolve(0,1,{1,0},{3,0});
    for (int i=0;i<int(t.pairings.size());++i) if (t.pairings[i].a!=0) t.recordDuel(i,t.pairings[i].ghost ? 1 : 0,{3,3});
    CHECK(t.lives==100 && t.stage=="result"); auto bank=t.gold; t.resolve(1,10,{1,1},{0,9}); t.recordDuel(0,1,{0,9}); CHECK(t.gold==bank && t.lives==100);
    CHECK(copy.restore(t.snapshot()) && copy.snapshot()==t.snapshot());
}

EI_TEST_CASE(testArenaTournamentRoundLimit, "arena round 100 ends the tournament: the healthiest wins, ties to the player") {
    // AUD-5c34365: several companies alive after round 100 went on to round 101, which no save restores.
    using namespace ei::arena;
    for (int rival:{50,60}) {
        Tournament t(ArenaTestContent()); t.begin(7191); t.wave=MaxRounds; t.choosePairings();
        t.lives=50; std::fill(t.rivalHealth.begin(),t.rivalHealth.end(),40); t.rivalHealth[3]=rival; t.rivalHealth[5]=30;
        ArenaSyntheticRound(t);
        const bool tie=rival==50;
        CHECK(t.stage==(tie ? "won" : "lost") && t.alivePlayers().size()==1);
        CHECK(t.placements[tie ? 0 : 4]==1 && t.placements[tie ? 4 : 0]==2 && t.placements[6]==9);
        CHECK(t.lives==(tie ? 50 : 0) && t.health(4)==(tie ? 0 : 60));
        Tournament copy(ArenaTestContent()); CHECK(copy.restore(t.snapshot()) && copy.stage==t.stage);
        t.advance(); CHECK(t.wave==MaxRounds);
    }
}
EI_TEST_CASE(testArenaTournamentSettlement, "arena immediate health, joint income, draws and elimination placement") {
    using namespace ei::arena;
    for (bool live:{false,true}) {
        Tournament t(ArenaTestContent()); t.begin(7191); t.wave=11; t.choosePairings(); t.stage="fight"; t.liveBoards=live;
        // Human results enter through resolve; raw recordBoard alone has no
        // authoritative human recap to save, as in ArenaTournamentRun.
        t.resolve(1,15,{0,100},{0,7}); CHECK(t.lives==92 && t.lastResult.get("health_lost").integer()==(live ? 8 : 0));
        if (live) t.recordBoard(0,1,{0,7}); else t.recordDuel(t.humanPair(),1,{0,7}); CHECK(t.lives==92);
        Tournament copy(ArenaTestContent()); auto saved=t.snapshot(); CHECK(saved.get("lives").integer()==100 && copy.restore(saved) && copy.lives==100 && copy.stage=="prepare");
        t.rollbackRoundHealth(); CHECK(t.lives==100);
    }
    Tournament t(ArenaTestContent()); t.begin(7191); t.wave=4; t.choosePairings(); t.liveBoards=true; t.stage="fight"; t.rivalHealth[0]=1; t.rivalHealth[1]=2;
    int bank=t.gold; t.recordBoard(1,1,{0,3}); CHECK(t.health(1)==0 && t.placements[1]==0 && t.gold==bank); t.recordBoard(2,1,{0,3});
    for (int p=3;p<9;++p) t.recordBoard(p,0,{3,0}); t.resolve(0,5,{0,0},{3,0});
    CHECK(t.stage=="result" && t.placements[1]==9 && t.placements[2]==8 && t.gold>bank);
    t.begin(7192); t.wave=4; t.choosePairings(); t.liveBoards=true; t.stage="fight"; t.lives=1; std::fill(t.rivalHealth.begin(),t.rivalHealth.end(),1);
    t.resolve(-1,5,{0,0},{3,3}); for (int p=1;p<9;++p) t.recordBoard(p,-1,{3,3}); CHECK(t.stage=="won" && t.lives==1 && t.placements[0]==1 && t.alivePlayers().size()==1);
    for (int p=1;p<9;++p) CHECK(t.placements[p]==p+1);
    {
        // AUD-93510e5: a rival pair, one mirror won and the other drew: both take the draw and lose the win income, and
        // the winner's recap (standings, portrait) shows the draw (before: winner 0, health_lost 0, at 90 HP).
        Tournament d(ArenaTestContent()); d.begin(7191); d.wave=11; d.choosePairings(); d.liveBoards=true; d.stage="fight";
        int a=-1,b=-1; for (auto& pair:d.pairings) if (pair.a>0 && pair.b>0 && !pair.ghost) { a=pair.a; b=pair.b; break; }
        CHECK(a>0 && b>0);
        if (a>0 && b>0) {
            d.recordBoard(a,0,{3,0}); CHECK(d.company(a).lastResult.get("winner").integer()==0);
            d.recordBoard(b,-1,{2,2});
            for (int p:d.alivePlayers()) if (p!=0 && p!=a && p!=b) d.recordBoard(p,0,{3,0});
            d.resolve(0,5,{0,0},{3,0});
            CHECK(d.health(a)==100-d.drawDamage() && d.health(b)==100-d.drawDamage());
            CHECK(d.company(a).lastResult.get("winner").integer()==-1 && d.company(a).lastResult.get("health_lost").integer()==d.drawDamage());
            CHECK(d.company(a).history.back().get("winner").integer()!=0);
        }
    }
    for (int wave:{1,2,3,5,10,15,30}) { t.wave=wave; CHECK(t.defeatDamage(7)==0 && t.drawDamage()==0); }
    for (int wave:{4,9,11,19,21,29,31,41,99}) { t.wave=wave; CHECK(t.defeatDamage(7)==7+wave/10 && t.drawDamage()==10); }
    for (bool win:{false,true}) {
        t.begin(7193); t.wave=11; t.lives=1; for (int i=0;i<8;++i) { t.rivalHealth[i]=0; t.placements[i+1]=i+2; } t.rivalHealth[0]=1; t.placements[1]=0; t.choosePairings(); t.stage="fight"; t.liveBoards=false;
        t.resolve(win ? 0 : 1,10,{10,10},{3,3}); CHECK(t.stage==(win ? "won" : "lost") && t.placements[0]==(win ? 1 : 2)); Tournament copy(ArenaTestContent()); CHECK(copy.restore(t.snapshot()));
    }
}

EI_TEST_CASE(testArenaArrangeForStart, "arena a round start arranges an undeployed company, offline and online alike") {
    using namespace ei::arena;
    // CL-491 (owner, Q-70): one rule for every start. Before, the offline start arranged only when the timer ran out.
    Run r(ArenaTestContent()); r.begin(31); ArenaOpeningArmy(r);
    for (auto& e:r.army) e.deployed=false;
    CHECK(r.deployedCount()==0 && !r.army.empty());
    r.arrangeForStart();
    CHECK(r.deployedCount()==int(std::min<size_t>(r.army.size(),size_t(r.capacity()))));
    // A company already deployed keeps its formation.
    r.army[0].deployed=false; const int kept=r.deployedCount();
    r.arrangeForStart(); CHECK(r.deployedCount()==kept && !r.army[0].deployed);
    // No recruits: nothing to arrange; the timer's start still begins the round.
    Run empty(ArenaTestContent()); empty.begin(32); empty.arrangeForStart(); CHECK(empty.deployedCount()==0);
    CHECK(r.startBattle(false).empty() && r.stage=="fight");
    // A pressed Start with nothing deployed is still refused (both Godot screens).
    Run idle(ArenaTestContent()); idle.begin(33); ArenaOpeningArmy(idle); for (auto& e:idle.army) e.deployed=false;
    CHECK(idle.startBattle(false)=="Deploy at least one creature before starting.");
}
EI_TEST_CASE(testArenaOfflineRivalHistory, "arena offline rivals record draws and health lost like online ones") {
    using namespace ei::arena;
    // CL-492 (owner, Q-69): before, an offline rival's history said 0 or 1 only, with no health_lost; online games
    // recorded draws and the round's loss. One rule now, for both the live boards and the duel results.
    for (bool live:{true,false}) {
        Tournament d(ArenaTestContent()); d.begin(7191); d.wave=11; d.choosePairings(); d.liveBoards=live; d.stage="fight";
        CHECK(d.humans.empty());
        int drawA=-1,drawB=-1,lostA=-1,wonB=-1,drawPair=-1,lostPair=-1;
        for (int i=0;i<int(d.pairings.size());++i) {
            const auto& pair=d.pairings[i];
            if (pair.a<=0 || pair.b<=0 || pair.ghost) continue;
            if (drawA<0) { drawA=pair.a; drawB=pair.b; drawPair=i; }
            else if (lostA<0) { lostA=pair.a; wonB=pair.b; lostPair=i; }
        }
        CHECK(drawA>0 && lostA>0);
        if (drawA<0 || lostA<0) continue;
        d.resolve(0,5,{0,0},{3,0});
        if (live) {
            for (int p:d.alivePlayers()) {
                if (p==0) continue;
                if (p==drawA || p==drawB) d.recordBoard(p,-1,{2,2});
                else if (p==lostA) d.recordBoard(p,1,{0,3});
                else d.recordBoard(p,0,{3,0});
            }
        } else {
            for (int i=0;i<int(d.pairings.size());++i)
                d.recordDuel(i,i==drawPair ? -1 : i==lostPair ? 1 : 0,i==drawPair ? std::array<int,2>{2,2} : i==lostPair ? std::array<int,2>{0,3} : std::array<int,2>{3,0});
        }
        CHECK(d.stage=="result");
        for (int p:{drawA,drawB}) {
            const auto& last=d.company(p).history.back();
            CHECK(last.get("winner").integer()==-1);
            CHECK(last.get("health_lost").integer()==d.drawDamage());
        }
        CHECK(d.company(lostA).history.back().get("winner").integer()==1);
        CHECK(d.company(lostA).history.back().get("health_lost").integer()==d.defeatDamage(3));
        CHECK(d.company(wonB).history.back().get("winner").integer()==0);
        CHECK(d.company(wonB).history.back().get("health_lost").integer()==0);
    }
}
EI_TEST_CASE(testArenaTournamentSaves, "arena atomic tournament saves, ten-seat migration and late-round history") {
    using namespace ei::arena;
    Tournament t(ArenaTestContent()),copy(ArenaTestContent()); t.begin(7191); auto saved=t.snapshot(); CHECK(copy.restore(saved) && copy.snapshot()==saved);
    for (auto* field:{"rivals","rival_health","placements","pairings"}) { auto broken=saved; broken[field]=Value::Array{}; ArenaRejectAtomic(copy,broken); }
    auto broken=saved; broken["rival_health"].array()[0]=-1; ArenaRejectAtomic(copy,broken);
    broken=saved; broken["placements"].array()[0]=2; broken["placements"].array()[1]=2; ArenaRejectAtomic(copy,broken);
    broken=saved; broken["pairings"].array()[0]["ghost"]=1; ArenaRejectAtomic(copy,broken);
    broken=saved; broken["rivals"].array()[0]["gold"]="100"; ArenaRejectAtomic(copy,broken);
    broken=saved; broken["bot_plans"].array()[0]["wait"]="bad"; CHECK(copy.restore(broken) && copy.botPlans[0].wait==.5 && !copy.botPlans[0].done);
    auto old=saved; old["rivals"].array().push_back(old["rivals"].array()[0]); old["rival_health"].array().push_back(100); old["placements"].array().push_back(0); old["bot_plans"].array().push_back(old["bot_plans"].array()[0]); old["pairings"].array().push_back(Value::Object{{"a",9},{"b",-1},{"ghost",false}});
    CHECK(copy.restore(old) && copy.rivals.size()==8 && copy.lives==100 && copy.gold==t.gold && copy.army.size()==t.army.size());
    t.begin(7192);
    for (int turn=0;turn<46;++turn) { t.lives=100; std::fill(t.rivalHealth.begin(),t.rivalHealth.end(),100); ArenaSyntheticRound(t); CHECK(t.stage=="result"); CHECK(copy.restore(t.snapshot())); if (turn<45) t.advance(); }
    for (auto& c:t.rivals) CHECK(c.history.size()<=36 && c.wave<=30); CHECK(t.wave==46);
    // A planner dependency must be supplied explicitly; there is no fake bot
    // shop policy that would silently change recruitment/economy semantics.
    t.begin(7193); bool unavailable=false; try { t.finishPreparation(); } catch (const std::logic_error&) { unavailable=true; } CHECK(unavailable);
    t.botStep=[](Run&,int,int,int,BotPlan& plan){++plan.actions;plan.done=true;}; t.finishPreparation(); CHECK(std::all_of(t.botPlans.begin(),t.botPlans.end(),[](const BotPlan& p){return p.done && p.actions==1;}));
}

EI_TEST_CASE(testArenaSettleOnce, "arena a won run counts once in the profile (AUD-c7b6640)") {
    using namespace ei::arena;
    Run r(ArenaTestContent()); r.begin(31); r.stage="won"; r.wave=12; r.challenge=0;
    Value p=settleProfile(Value::Object{}, r); CHECK(p.get("wins").integer()==1 && p.get("challenge").integer()==1 && p.get("best_wave").integer()==12);
    // The same run settled again (Continue on a won save, a retried result screen) is not another win.
    p=settleProfile(p, r); CHECK(p.get("wins").integer()==1 && p.get("challenge").integer()==1);
    // A different run (another seed) counts.
    Run other(ArenaTestContent()); other.begin(32); other.stage="won"; other.wave=12; other.challenge=1;
    p=settleProfile(p, other); CHECK(p.get("wins").integer()==2 && p.get("challenge").integer()==2);
    // A lost run never adds a win.
    other.stage="lost"; p=settleProfile(p, other); CHECK(p.get("wins").integer()==2);
}

EI_TEST_CASE(testArenaRankUpRespawnsKeptFighter, "CL-476 arena: a fighter kept from preparation is replaced when its rank changes under the same id") {
    using namespace ei::arena;
    // A family whose ranks share one prototype id (hyenaf6 and four others).
    int shared = -1;
    for (int f = 0; f < 64 && shared < 0; ++f)
        if (!prototype(f, 0).empty() && prototype(f, 0) == prototype(f, 1)) shared = f;
    CHECK(shared >= 0);
    Placement before;
    before.family = shared;
    before.rank = 0;
    before.uid = 7;
    before.id = prototype(shared, 0);
    Placement merged = before;  // Run::merge: the deployed uid, forms[newRank]
    merged.rank = 1;
    merged.id = prototype(shared, 1);
    CHECK(merged.id == before.id);
    CHECK(!keepsFighter(before, merged));  // before: kept at rank 0's stats
    CHECK(keepsFighter(before, before));
    Placement moved = before;  // the same creature moved to another slot keeps its body
    moved.point = {before.point.x + 2, before.point.y};
    CHECK(keepsFighter(before, moved));
}

EI_TEST_CASE(testArenaAutosaveOnlyPrepares, "arena the 5 s autosave runs only while preparing (AUD-5888554)") {
    float wait = 0;
    int saves = 0;
    for (int i = 0; i < 120; ++i) saves += autosaveDue("fight", wait, 0.05f) ? 1 : 0;  // 6 s of fight
    CHECK(saves == 0);
    for (const char* stage : {"result", "won", "lost"}) {
        for (int i = 0; i < 120; ++i) saves += autosaveDue(stage, wait, 0.05f) ? 1 : 0;
    }
    CHECK(saves == 0);  // before: one save every 5 s in every stage
    CHECK(wait == 0);   // the other stages do not run the clock up
    for (int i = 0; i < 100; ++i) saves += autosaveDue("prepare", wait, 0.05f) ? 1 : 0;  // 5 s of preparation
    CHECK(saves == 1);
    for (int i = 0; i < 99; ++i) saves += autosaveDue("prepare", wait, 0.05f) ? 1 : 0;
    CHECK(saves == 1);
    CHECK(autosaveDue("prepare", wait, 0.06f));
}
