#include "../EIFormats_arena_effects.h"
#include "ei_test.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <stdexcept>

namespace {
using namespace ei;
using namespace ei::arena;
#include "arena_budget_golden.h"
Bytes ArenaBudgetField(int id,const Bytes& body){Bytes out{uint8_t(id)};uint32_t n=uint32_t(body.size()*2);if(n<256)out.push_back(uint8_t(n));else for(int i=0;i<4;++i)out.push_back(uint8_t((n+1)>>(8*i)));out.insert(out.end(),body.begin(),body.end());return out;}
Bytes ArenaBudgetInt(int v){Bytes out;for(int i=0;i<4;++i)out.push_back(uint8_t(uint32_t(v)>>(8*i)));return out;}
Bytes ArenaBudgetFloat(float v){uint32_t n;std::memcpy(&n,&v,4);return ArenaBudgetInt(int(n));}
Bytes ArenaBudgetText(const std::string& s){return Bytes(s.begin(),s.end());}
void ArenaBudgetAdd(Bytes& out,const Bytes& more){out.insert(out.end(),more.begin(),more.end());}
void ArenaBudgetColumn(Bytes& row,int col,const Bytes& body){ArenaBudgetAdd(row,ArenaBudgetField(col,body));}
void ArenaBudgetTable(Database& db,const char* table,const char* spec,const char* columns,const std::vector<Bytes>& rows){Bytes body;for(auto& row:rows)ArenaBudgetAdd(body,ArenaBudgetField(0,row));db.parseFile(ArenaBudgetField(0,ArenaBudgetField(0,body)),{{table,spec,columns}});}
// Authored synthetic input only. Original archive rows never enter Git.
Database ArenaBudgetDatabase(int caster=-1){Database db;std::vector<Bytes> rows;std::set<std::string> names;
    for(int f=0;f<int(families().size());++f)for(int r=0;r<3;++r){auto id=prototype(f,r);if(!names.insert(id).second)continue;Bytes row;
        ArenaBudgetColumn(row,0,ArenaBudgetText(id));ArenaBudgetColumn(row,1,ArenaBudgetText("fixture"));
        for(auto pair:std::vector<std::pair<int,float>>{{2,100},{3,40},{4,30},{5,10},{6,8},{7,20},{8,float(55+r*10)},{9,f==3?12.f:0.f}})ArenaBudgetColumn(row,pair.first,ArenaBudgetFloat(pair.second));
        ArenaBudgetColumn(row,10,ArenaBudgetInt(f==3?5:0));Bytes list;if(f==10||f==caster)list=ArenaBudgetField(0,ArenaBudgetText("fireball{a1;e1}"));if(f==26)list=ArenaBudgetField(0,ArenaBudgetText("speed"));ArenaBudgetColumn(row,11,list);rows.push_back(row);}
    ArenaBudgetTable(db,"monster_prototypes","SSFFFFFFFFIs","name,base_race,hp,to_hit,parry,damage_min,damage_max,absorption,tuning_actions,attack_range,weapon_type_id,spells",rows);
    Bytes race;ArenaBudgetColumn(race,0,ArenaBudgetText("fixture"));Bytes factors,types;for(float f:{.5f,1.f,2.f,1.f,1.f,1.f,1.f})ArenaBudgetAdd(factors,ArenaBudgetFloat(f));for(float f:{0.f,0.f,1.f,0.f,0.f,0.f,0.f})ArenaBudgetAdd(types,ArenaBudgetFloat(f));ArenaBudgetColumn(race,1,factors);ArenaBudgetColumn(race,2,types);ArenaBudgetColumn(race,3,ArenaBudgetFloat(.04f));ArenaBudgetTable(db,"race_models","SffF","name,defence,attack,health_regen",{race});
    rows.clear();for(auto code:{"fireball","healing","speed","scouting"}){Bytes row;ArenaBudgetColumn(row,0,ArenaBudgetText(code));ArenaBudgetColumn(row,1,ArenaBudgetText(code));ArenaBudgetColumn(row,2,ArenaBudgetText(code==std::string("fireball")?"fire":"healing"));ArenaBudgetColumn(row,3,ArenaBudgetFloat(20));ArenaBudgetColumn(row,4,ArenaBudgetFloat(code==std::string("fireball")?4.f:0.f));ArenaBudgetColumn(row,5,ArenaBudgetFloat(12));ArenaBudgetColumn(row,6,ArenaBudgetInt(1));ArenaBudgetColumn(row,7,ArenaBudgetInt(1));ArenaBudgetColumn(row,8,ArenaBudgetInt(45));rows.push_back(row);}
    ArenaBudgetTable(db,"spell_prototypes","SSSFFFIII","name,code,subtype,effect,area,range,targets,duration,actions",rows);
    rows.clear();for(auto pair:std::vector<std::pair<std::string,float>>{{"e0",-.5f},{"e1",1},{"a1",1},{"d2",1},{"t2",2}}){Bytes row;ArenaBudgetColumn(row,0,ArenaBudgetText(pair.first));ArenaBudgetColumn(row,1,ArenaBudgetText(pair.first));ArenaBudgetColumn(row,2,ArenaBudgetFloat(pair.second));rows.push_back(row);}ArenaBudgetTable(db,"spell_modifiers","SSF","name,code,value",rows);return db;
}
Entry ArenaBudgetEntry(int uid,int f,int rank=0){Entry e;e.uid=uid;e.family=f;e.rank=rank;e.prototype=prototype(f,rank);e.deployed=true;return e;}
struct ArenaEffectsFixture {
    Database db=ArenaBudgetDatabase();ContentView view{db};ContentRules rules{view};EffectWorld world;
    std::vector<std::unique_ptr<EffectActor>> owned;std::vector<EffectPacket> packets;std::vector<EffectNotice> messages;CombatEffects* fx=nullptr;
    ArenaEffectsFixture(){world.absorb=[](const EffectActor&,double a,const std::array<float,7>&){return a;};world.armorMinimum=[](const EffectActor&,double a){return a*.2;};world.absorptionDifficulty=[](const EffectActor&){return 1.;};world.protection=[](const EffectActor&,int){return 0.;};world.notice=[this](const EffectNotice& n){messages.push_back(n);};
        world.heal=[this](EffectActor& a,double amount){a.stats.hp=std::min(a.stats.maxHp,a.stats.hp+amount*(fx?fx->healingMultiplier(a):1));};
        world.damage=[this](const EffectPacket& p){packets.push_back(p);auto target=world.actor(p.target);auto source=world.actor(p.source);double amount=fx?fx->beforeDamage(*target,p.amount):p.amount;double before=target->stats.hp;target->stats.hp=std::max(0.,before-amount);if(fx)fx->afterDamage(*target,source,before-target->stats.hp,{p.kind,p.proc,false});if(!CombatEffects::alive(target)&&!target->dead)world.die(*target);};
        world.die=[this](EffectActor& a){a.dead=true;a.stats.hp=0;if(fx)fx->onDeath(a);};
        world.spawn=[this](const Placement& p,bool echo){CHECK(echo&&p.id=="willowispm1"&&p.family==-1&&p.rank==0&&p.item.empty());auto& a=add(100+int(owned.size()),p.team,p.family);a.point=p.point;return &a;};}
    EffectActor& add(int uid,int team,int family=-1,const std::string& item=""){auto a=std::make_unique<EffectActor>();a->uid=uid;a->team=team;a->family=family;a->item=item;a->stats.hp=a->stats.maxHp=100;a->stats.minimum=10;a->stats.maximum=20;a->stats.armor.fill(10);a->stats.types[2]=1;a->radius=.5;a->range=.6;auto raw=a.get();owned.push_back(std::move(a));world.actors.push_back(raw);return *raw;}
};
}

EI_TEST_CASE(testArenaContentBudgets,"arena content cadence, native ratios, roles, runes and preview budgets") {
    auto db=ArenaBudgetDatabase();ContentView view(db);ContentRules rules(view);auto original=*db.find("monster_prototypes",prototype(10,2));
    CHECK(rules.role(0,0)=="Melee"&&rules.role(3,0)=="Ranged"&&rules.role(10,0)=="Magic"&&rules.role(26,0)=="Melee");
    auto v=rules.preview(0,0);CHECK(v.hp==std::ceil(44*families()[0].health));CHECK(near(float(v.minimum),float(13*families()[0].damage*1.15*.73)));CHECK(v.attack==38&&v.defense==21&&near(v.armor[0],3*float(families()[0].armor))&&near(v.armor[2],9*float(families()[0].armor)));
    CHECK(near(float(v.healthRegen),.005f)&&v.trialsBudget&&v.actions==15);CHECK(rules.preview(3,2).defense==0);
    auto caster=rules.recruitPrototype(10,2,original);CHECK(caster.spells.size()==1&&caster.spells[0].find("a1")!=std::string::npos);CHECK(Database::text(original,"name")==Database::text(*db.find("monster_prototypes",prototype(10,2)),"name"));
    auto spell=spells::parse(db,caster.spells[0]);CHECK(spell.effect>20&&near(float(rules.spellTargetBudget(spell)),1.45f));CHECK(rules.damagingSpells(caster).size()==1);
    CHECK(rules.recruitPrototype(26,0,*db.find("monster_prototypes",prototype(26,0))).spells[0]=="speed{e1;e1;d2;ff;t2}");
    CHECK(rules.recruitPrototype(20,0,*db.find("monster_prototypes",prototype(20,0))).spells.size()==1);
    auto creep=v;creep.attack=100;creep.defense=100;creep.armor.fill(100);rules.creepStats(5,creep);CHECK(creep.attack==37&&creep.defense==25&&creep.armor[6]==15);
    play::UnitStats unit;unit.hp=100;unit.actions=15;unit.armour.fill(20);unit.reach=7;unit.range=3;rules.applyRecruit(10,2,unit);CHECK(unit.hp==rules.preview(10,2).hp&&unit.hasSpells&&unit.reach==7&&unit.range==3);
    CHECK(ContentView::commanderPrototype("hero")=="Human Hero"&&ContentView::commanderPrototype("hero:jun")=="Jun Male Hero"&&ContentView::commanderPrototype("lia_hero:armored")=="arena-lia/lia_hero_unmasked");
    CHECK(ContentView::expansionTexture("arena-lia/popper1")=="hare02"&&ContentView::expansionTitleKey("arena-lia/plague3")=="Undead mage");auto existing=view.find("monster_prototypes","arena-lia/fox1");CHECK(!view.mountExpansion(Database{})&&!view.expansionMounted()&&view.find("monster_prototypes","arena-lia/fox1")==existing);
}

EI_TEST_CASE(testArenaAlliancesItems,"arena unique deployed alliances, complete equipment and idempotent preview") {
    CHECK(itemRules().size()==40&&allianceRules().size()==6);for(auto& item:itemRules())CHECK(validItem(item.kind)&&itemRule(item.kind)==&item);
    std::vector<Entry> army;for(int f=0;f<39;++f)army.push_back(ArenaBudgetEntry(f+1,f));auto levels=allianceLevels(army);CHECK(levels["beast"]==3&&levels["warrior"]==2&&levels["hunter"]==2);
    auto duplicate=army;duplicate.push_back(army[0]);duplicate.back().uid=100;CHECK(allianceCounts(army)==allianceCounts(duplicate));for(auto& e:duplicate)e.deployed=false;for(auto [key,count]:allianceCounts(duplicate))CHECK(count==0);
    ArenaEffectsFixture f;auto& u=f.add(1,0,0,"vitality");auto base=u.stats;CombatEffects preview(f.world,f.rules,army,{},true);double expected=base.maxHp*(1+memberLevel(levels,0,"horde")*.15)+40;CHECK(u.stats.maxHp==expected&&!u.arenaBerserker&&!preview.active);CombatEffects bell(f.world,f.rules,army,{});CHECK(u.stats.maxHp==expected);CHECK(f.packets.empty());
    auto rows=f.rules.rankValues(0,army,"vitality");for(auto& r:rows)CHECK(r.hp==r.maxHp&&r.maxHp==std::ceil(r.maxHp)&&r.minimum==int(r.minimum));
}

EI_TEST_CASE(testArenaExpansionOverlay,"arena LiA mount is atomic namespaced and preserves native crafting rows") {
    Database base,lia;std::vector<Bytes> rows;std::set<std::string> names;
    const std::vector<std::string> sources={"zone31 Fox1","zone31 Fox2","zone32 Fox2","zone1 Leopard1","zone1 Leopard2","zone3 Leopard2","zone32 Popper","zone32 DeadDeer","zone34 DeadDeer","zone35 DeadDeer","zone31 WolfBraun","zone33 WolfBraun","zone35 WolfBlack","zone11dun1 LizardMonstr","zone7 Undead Fighter M","zone33 Undead Fighter1 M","zone35 Undead Fighter2 M","zone7 Undead Mage M","zone35 Undead Mage M","q21j Undead Mage M","Hero4","merc2","merc8","bz2h Human Alija F","bz3h Human Sahilja F","Hero1","Hero2"};
    for(auto& id:sources){Bytes row;ArenaBudgetColumn(row,0,ArenaBudgetText(id));ArenaBudgetColumn(row,1,ArenaBudgetText("lia fixture"));ArenaBudgetColumn(row,2,ArenaBudgetFloat(123));rows.push_back(row);}ArenaBudgetTable(lia,"monster_prototypes","SSF","name,base_race,hp",rows);
    Bytes race;ArenaBudgetColumn(race,0,ArenaBudgetText("lia fixture"));ArenaBudgetTable(lia,"race_models","S","name",{race});
    auto weapon=[](const std::string& name,int type){Bytes row;ArenaBudgetColumn(row,0,ArenaBudgetText(name));ArenaBudgetColumn(row,1,ArenaBudgetInt(type));return row;};ArenaBudgetTable(base,"weapons","SI","name,type_id",{weapon("shared",1)});ArenaBudgetTable(lia,"weapons","SI","name,type_id",{weapon("shared",6),weapon("lia only",5)});
    ContentView view(base);CHECK(!view.mountExpansion(Database{})&&!view.expansionMounted());CHECK(view.mountExpansion(lia)&&view.expansionMounted());CHECK(view.mountExpansion(Database{}));
    auto fox=view.find("monster_prototypes","arena-lia/fox1");CHECK(fox&&Database::number(*fox,"hp")==123&&Database::text(*fox,"base_race")=="arena-lia/lia fixture");CHECK(!base.find("monster_prototypes","arena-lia/fox1")&&!lia.find("monster_prototypes","arena-lia/fox1"));
    CHECK(Database::number(*view.find("weapons","shared"),"type_id")==1&&Database::number(*view.find("weapons","lia only"),"type_id")==5&&!base.find("weapons","lia only"));CHECK(view.stateContent().expansionMounted&&view.stateContent().lookup("arena-lia/plague3").exists);
    auto merged=view.databaseCopy();CHECK(merged.find("monster_prototypes","arena-lia/fox1")&&merged.find("weapons","lia only"));CHECK(Database::number(*merged.find("weapons","shared"),"type_id")==1&&!base.find("weapons","lia only"));
}

EI_TEST_CASE(testArenaDatabaseLease,"arena DB ownership ignores stale world cleanup and preserves true original") {
    auto original=std::make_shared<Database>(ArenaBudgetDatabase());auto live=original;DatabaseLease lease;int oldWorld=1,newWorld=2;
    auto oldView=std::make_shared<Database>(*original);auto oldToken=lease.activate(&oldWorld,live,oldView);CHECK(live==oldView&&lease.base(live)==original);
    auto newView=std::make_shared<Database>(*lease.base(live));auto token=lease.activate(&newWorld,live,newView);CHECK(lease.base(live)==original&&live==newView);CHECK(!lease.release(&oldWorld,oldToken,live)&&live==newView);
    auto restarted=std::make_shared<Database>(*original);auto restartedToken=lease.activate(&newWorld,live,restarted);CHECK(!lease.release(&newWorld,token,live)&&live==restarted);CHECK(lease.release(&newWorld,restartedToken,live)&&live==original&&!lease.active());
    bool rejected=false;try{lease.activate(&oldWorld,live,nullptr);}catch(const std::invalid_argument&){rejected=true;}CHECK(rejected&&live==original&&!lease.active());CHECK(!lease.release(&oldWorld,oldToken,live)&&live==original);
}

EI_TEST_CASE(testArenaPlannerPolicy,"arena planner personalities, final evolution investment and public spending") {
    auto db=ArenaBudgetDatabase();ContentView view(db);ContentRules rules(view);BotPlanner planner(rules);Run bot(view.stateContent());bot.begin(7319);
    CHECK(planner.strategy(1)==0&&planner.strategy(4)==3&&planner.strategy(0)==3);CHECK(planner.reserve(bot,1,20,100)==50&&planner.reserve(bot,1,20,40)==10&&planner.reserve(bot,1,20,30)==0&&planner.reserve(bot,1,28,100)==0);
    bot.history={Value::Object{{"winner",1}},Value::Object{{"winner",-1}},Value::Object{{"winner",1}}};CHECK(planner.reserve(bot,1,20,100)==20);
    int family=-1,filler=-1;for(int f:activeFamilies())for(int g:activeFamilies())if(family<0&&planner.power(g,2)>planner.power(f,1)*1.2&&planner.power(g,2)<planner.power(f,2)*.7){family=f;filler=g;}CHECK(family>=0&&filler>=0);
    if(family>=0)for(int player=1;player<=4;++player){bot.begin(7319);bot.wave=20;bot.training=MaxTraining;bot.army.clear();for(int i=0;i<9;++i)bot.recruit(filler,2,1);for(int i=0;i<2;++i)bot.recruit(family,1,6);for(int i=0;i<2;++i)bot.recruit(family,0,2);bot.gold=60;bot.shop={{family,0,false,true,{}}};planner.arrange(bot,"");auto evolution=planner.evolutionValue(bot,family,0,planner.power(filler,2));CHECK(evolution.completes&&evolution.score>0);int cost=bot.offerCost(bot.shop[0]);BotPlan plan;planner.step(bot,player,20,20,plan);CHECK(bot.gold==60-cost&&!bot.canUndo());CHECK(std::count_if(bot.army.begin(),bot.army.end(),[&](auto& e){return e.family==family&&e.rank==2&&e.deployed;})==1);}
    bot.begin(31);bot.gold=100;planner.shopFor(bot,1,1,100);CHECK(bot.gold<100&&!bot.canUndo()&&bot.deployedCount()<=bot.capacity());
    BotPlan limit;limit.actions=39;planner.step(bot,1,1,100,limit);CHECK(limit.done&&limit.actions==40);
}

EI_TEST_CASE(testArenaEquipScoresOnce,"arena bot equipment scores each item and unit pair once and matches as before (AUD-9677d1e)") {
    auto db=ArenaBudgetDatabase();ContentView view(db);ContentRules rules(view);BotPlanner planner(rules);Run bot(view.stateContent());bot.begin(31);bot.training=MaxTraining;bot.army.clear();for(int i=0;i<9;++i)bot.recruit(0,0,1);planner.arrange(bot,"");CHECK(bot.deployedCount()==9);
    int uid=1;for(auto& rule:itemRules()){if(uid>8)break;bot.items.push_back({uid++,0,rule.kind});}
    CHECK(bot.items.size()==8);
    // The match as it was: every pair scored again on each pass.
    std::vector<Entry> deployed;for(auto& e:bot.army)if(e.deployed)deployed.push_back(e);
    auto remaining=bot.items;std::map<int,int> expected;int oldCalls=0;
    while(!remaining.empty()&&!deployed.empty()){double best=-1e300;size_t bi=0,bu=0;for(size_t i=0;i<remaining.size();++i)for(size_t u=0;u<deployed.size();++u){++oldCalls;double value=planner.itemValue(remaining[i].kind,deployed[u]);if(value>best){best=value;bi=i;bu=u;}}if(best<=0)break;expected[remaining[bi].uid]=deployed[bu].uid;remaining.erase(remaining.begin()+std::ptrdiff_t(bi));deployed.erase(deployed.begin()+std::ptrdiff_t(bu));}
    CHECK(!expected.empty());
    planner.itemValueCalls=0;planner.equip(bot);
    for(auto& item:bot.items){auto found=expected.find(item.uid);CHECK(item.unitUid==(found==expected.end()?0:found->second));}
    // Before: as many as the old match (240 for 8 items and 9 units).
    CHECK(planner.itemValueCalls==8*9);CHECK(oldCalls>planner.itemValueCalls);
}

EI_TEST_CASE(testArenaPlannerBodies,"arena planner guardian equipment and fitted body formation clearance") {
    auto db=ArenaBudgetDatabase();ContentView view(db);ContentRules rules(view);BotPlanner planner(rules);Run bot(view.stateContent());bot.begin(31);bot.training=MaxTraining;bot.army.clear();for(int i=0;i<9;++i)bot.recruit(0,0,1);planner.arrange(bot,"");CHECK(bot.deployedCount()==9);
    for(auto& a:bot.army)for(auto& b:bot.army)if(a.uid!=b.uid&&a.deployed&&b.deployed)CHECK(a.point.distance(b.point)>=4.25);
    bot.items={{1,0,"guardian"},{2,0,"blade"}};planner.formationBodies=[](const Run& b){std::map<int,FormationBody> out;for(auto& e:b.army)out[e.uid]={.5,3};return out;};int navCalls=0;planner.cellOpen=[&](const Run& company,Point,int movement){++navCalls;CHECK(movement==3);CHECK(&company==&bot);return true;};planner.equip(bot);CHECK(std::count_if(bot.items.begin(),bot.items.end(),[](auto& i){return i.unitUid>0;})==2);planner.arrange(bot,"");CHECK(navCalls>0&&bot.deployedCount()==9);double nearest=100;for(auto&a:bot.army)for(auto&b:bot.army)if(a.uid!=b.uid)nearest=std::min(nearest,a.point.distance(b.point));CHECK(nearest>=2.5&&nearest<4);
    planner.cellOpen=[](const Run&,Point,int){return false;};planner.arrange(bot,"");CHECK(bot.deployedCount()==0);
}

EI_TEST_CASE(testArenaEffectsShield,"arena shields use whole HP part caps and one-use guardian remainders") {
    ArenaEffectsFixture f;auto& target=f.add(1,0,-1,"ward");auto& guardian=f.add(2,0,-1,"guardian");guardian.point={23,32};auto& enemy=f.add(3,1);CombatEffects fx(f.world,f.rules,{},{});f.fx=&fx;target.stats.hp=30;
    CHECK(fx.beforeDamage(target,20)==0&&fx.totals["ward"]==1);CHECK(fx.shieldVisualState().size()==1&&fx.shieldVisualState()[0].seconds==5);CHECK(fx.beforeDamage(target,1000)>0&&fx.totals["guardian"]==1);CHECK(fx.beforeDamage(target,20)==20);CHECK(fx.shieldVisualState().empty());
    ArenaEffectsFixture p;auto& head=p.add(1,0,-1,"ward");head.parts={{2,10,.5,2}};CombatEffects pf(p.world,p.rules,{},{});head.stats.hp=50;CHECK(pf.beforeDamage(head,10,0)==10);CHECK(pf.totals["ward"]==0);head.parts[0].current=10;CHECK(pf.beforeDamage(head,10,0)==0&&pf.totals["ward"]==1);p.world.time=5;pf.tick();CHECK(pf.shieldVisualState().empty());(void)enemy;
}

EI_TEST_CASE(testArenaEffectsItems,"arena fang storm venom thorn and echo preserve proc and cooldown bounds") {
    ArenaEffectsFixture f;auto& source=f.add(1,0,-1,"storm");auto& target=f.add(2,1);auto& near=f.add(3,1);auto& far=f.add(4,1);target.point={23,32};near.point={24,32};far.point={30,32};CombatEffects fx(f.world,f.rules,{},{});f.fx=&fx;
    for(int i=0;i<3;++i)fx.afterDamage(target,&source,1,{"attack",false,false});CHECK(f.packets.size()==1&&f.packets[0].target==3&&f.packets[0].flags==4&&f.packets[0].proc);fx.afterDamage(target,&source,1,{"effect",true,false});CHECK(f.packets.size()==1);
    // AUD-9990909: the gate the port's AfterDamage copies the board behind; a proc packet or no damage reacts to nothing.
    CHECK(fx.reactsToDamage(1,{"attack",false,false})&&fx.reactsToDamage(1,{"spell",false,true})&&!fx.reactsToDamage(1,{"effect",true,false})&&!fx.reactsToDamage(0,{"attack",false,false}));
    ArenaEffectsFixture v;auto& venom=v.add(1,0,-1,"venom");auto& victim=v.add(2,1);CombatEffects vf(v.world,v.rules,{},{});v.fx=&vf;vf.afterDamage(victim,&venom,1,{"attack",false,false});CHECK(vf.healingMultiplier(victim)==.5);v.world.time=5;CHECK(vf.healingMultiplier(victim)==1);
    ArenaEffectsFixture t;auto& thorn=t.add(1,1,-1,"thorn");auto& attacker=t.add(2,0,-1,"fang");CombatEffects tf(t.world,t.rules,{},{});t.fx=&tf;attacker.stats.hp=50;tf.afterDamage(thorn,&attacker,1,{"attack",false,false});CHECK(tf.totals["fang"]==1&&t.packets.size()==1);tf.afterDamage(thorn,&attacker,1,{"attack",false,false});CHECK(t.packets.size()==1);t.world.time=1;tf.afterDamage(thorn,&attacker,1,{"attack",false,true});CHECK(t.packets.size()==1);tf.afterDamage(thorn,&attacker,1,{"attack",false,false});CHECK(t.packets.size()==2);
    ArenaEffectsFixture e;auto& caster=e.add(1,0,-1,"echo");auto& first=e.add(3,1);auto& tie=e.add(2,1);first.point={23,32};tie.point=first.point;CombatEffects ef(e.world,e.rules,{},{});e.fx=&ef;for(int i=0;i<3;++i)ef.onCast(caster,"fireball",nullptr,first.point);CHECK(e.packets.size()==1&&e.packets[0].target==2);ef.onCast(caster,"scouting",&first,first.point);CHECK(e.packets.size()==1);
}

EI_TEST_CASE(testArenaEffectsHunterSpirit,"arena hunter reach gates, spirit one-shot healing and echo expiry") {
    ArenaEffectsFixture f;std::vector<Entry> army;for(int family:allianceRules()[3].families)army.push_back(ArenaBudgetEntry(family+1,family)); // select by key below, independent of rule order
    army.clear();for(auto& r:allianceRules())if(r.key=="hunter")for(int family:r.families)army.push_back(ArenaBudgetEntry(family+1,family));
    auto& hunter=f.add(1,0,army[0].family);auto& caster=f.add(2,1);caster.point={23,32};CombatEffects fx(f.world,f.rules,army,{});CHECK(!fx.anyLiveMark(f.world.time)&&fx.targetBonus(hunter,caster,0,0)==0);fx.onCast(caster,"scouting",nullptr,caster.point);CHECK(fx.anyLiveMark(f.world.time));CHECK(fx.targetBonus(hunter,caster,0,0)==1000);caster.point={40,32};CHECK(fx.targetBonus(hunter,caster,0,0)==0&&fx.targetBonus(hunter,caster,1,20)==1000);f.world.time=3;CHECK(fx.targetBonus(hunter,caster,1,20)==0);CHECK(!fx.anyLiveMark(f.world.time));  // AUD-735abed: no live mark, no bonus anywhere
    ArenaEffectsFixture s;army.clear();for(auto&r:allianceRules())if(r.key=="spirit")for(int family:r.families)army.push_back(ArenaBudgetEntry(family+1,family));auto& fallen=s.add(1,0,army[0].family);auto& ally=s.add(2,0);auto& ally2=s.add(3,0);CombatEffects sf(s.world,s.rules,army,{});s.fx=&sf;ally.stats.hp=ally2.stats.hp=10;s.world.die(fallen);CHECK(ally.stats.hp==22&&ally2.stats.hp==22&&sf.totals["spirit_echo"]==1);size_t actors=s.world.actors.size();sf.onDeath(fallen);CHECK(s.world.actors.size()==actors);auto echo=s.world.actors.back();CHECK(echo->family==-1&&echo->stats.maxHp==20);s.world.time=6;sf.tick();CHECK(echo->dead);sf.stop();CHECK(sf.spellDamageMultiplier(&ally)==1);
}

EI_TEST_CASE(testArenaEffectsPopper,"arena popper body-edge fuse and bounded one-shot death packets") {
    ArenaEffectsFixture f;auto& rabbit=f.add(1,0,32);rabbit.rank=2;for(int i=0;i<4;++i){auto& enemy=f.add(2+i,1);enemy.point={26,32};enemy.radius=2;enemy.stats.hp=enemy.stats.maxHp=1000;}CombatEffects fx(f.world,f.rules,{},{});f.fx=&fx;fx.tick();CHECK(fx.totals["popper_armed"]==1&&!rabbit.dead);f.world.time=.59;fx.tick();CHECK(!rabbit.dead);f.world.time=.6;fx.tick();CHECK(rabbit.dead&&f.packets.size()==3&&f.packets[0].target==2&&f.packets[0].amount==300);fx.onDeath(rabbit);CHECK(f.packets.size()==3);
}

EI_TEST_CASE(testArenaEffectsProtection,"arena elemental procs delegate native armor, protection and minimum damage") {
    ArenaEffectsFixture f;auto& source=f.add(1,0,-1,"storm");auto& struck=f.add(2,1);auto& splash=f.add(3,1);splash.stats.armor[5]=25;
    int absorbed=0;f.world.absorb=[&](const EffectActor& target,double amount,const std::array<float,7>& types){++absorbed;CHECK(types[5]==1&&types[2]==0);return play::absorb(float(amount),types,target.stats.armor,{},.2f);};f.world.protection=[](const EffectActor&,int school){CHECK(school==5);return 100.;};f.world.absorptionDifficulty=[](const EffectActor&){return .5;};CombatEffects fx(f.world,f.rules,{},{});f.fx=&fx;
    for(int i=0;i<3;++i)fx.afterDamage(struck,&source,1,{"attack",false,false});CHECK(absorbed==1&&f.packets.size()==1);CHECK(near(float(f.packets[0].amount),float(itemRule("storm")->get("storm_damage")*.2)));
    source.ranged=true;source.reach=3;struck.point={23,32};splash.point={23,32};struck.hidden=true;CHECK(fx.redirectStrike(source)==&splash);splash.stats.hp=.5;CHECK(fx.redirectStrike(source)==nullptr);
    ArenaEffectsFixture b;auto& berserker=b.add(1,0,-1,"berserker");CombatEffects preview(b.world,b.rules,{}, {},true);CHECK(!berserker.arenaBerserker&&!berserker.stats.castingDisabled);double actions=berserker.stats.actions;CombatEffects bell(b.world,b.rules,{},{});CHECK(berserker.arenaBerserker&&berserker.stats.actions==actions);bell.stop();CHECK(!berserker.arenaBerserker);
}

EI_TEST_CASE(testArenaNativeContentGolden,"arena optional installed-original stat and bot golden vectors") {
    const char* path=std::getenv("EI_ARENA_REFERENCE_DATABASE");if(!path||!*path)return;auto archive=ResArchive::open(path);CHECK(archive!=nullptr);if(!archive)return;auto db=Database::load(*archive);ContentView view(db);const char* liaPath=std::getenv("EI_ARENA_LIA_DATABASE");if(liaPath&&*liaPath){auto liaArchive=ResArchive::open(liaPath);CHECK(liaArchive!=nullptr);if(!liaArchive)return;auto lia=Database::load(*liaArchive);CHECK(view.mountExpansion(lia));if(!view.expansionMounted())return;}ContentRules rules(view);BotPlanner planner(rules);
    for(int family:activeFamilies(view.expansionMounted()))for(int rank=0;rank<3;++rank){auto v=rules.preview(family,rank);auto tuned=rules.recruitPrototype(family,rank,*view.find("monster_prototypes",prototype(family,rank)));std::printf("ARENA_NATIVE %d %d %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g",family,rank,v.hp,v.minimum,v.maximum,v.attack,v.defense,v.actions,v.armor[6],planner.power(family,rank));for(auto& spell:tuned.spells)std::printf(" |%s",spell.c_str());std::puts("");}
    for(int p=1;p<=4;++p){Run bot(view.stateContent());bot.expansion=view.expansionMounted();bot.begin(7319);bot.gold=60;bot.wave=12;planner.shopFor(bot,p,12,55);std::printf("ARENA_PLAN %d %d %d %d",p,bot.gold,bot.training,bot.capacity());for(auto& e:bot.army)std::printf(" |%d,%d,%d,%.8g,%.8g",e.family,e.rank,int(e.deployed),e.point.x,e.point.y);std::puts("");}
}

EI_TEST_CASE(testArenaGodotBudgetGolden,"arena all base-family synthetic Godot stat spell power and spending vectors") {
    auto db=ArenaBudgetDatabase();ContentView view(db);ContentRules rules(view);BotPlanner planner(rules);
    CHECK(ArenaBudgetGolden.size()==90&&ArenaBudgetPlans.size()==4);
    for(auto& golden:ArenaBudgetGolden){auto v=rules.preview(golden.family,golden.rank);std::array<double,8> actual{v.hp,v.minimum,v.maximum,v.attack,v.defense,v.actions,v.armor[6],planner.power(golden.family,golden.rank)};for(size_t i=0;i<actual.size();++i){bool same=std::abs(actual[i]-golden.values[i])<=std::max(1e-5,std::abs(golden.values[i])*1e-6);if(!same)std::printf("BUDGET_MISMATCH %d %d %zu actual %.15g expected %.15g\n",golden.family,golden.rank,i,actual[i],golden.values[i]);CHECK(same);}auto tuned=rules.recruitPrototype(golden.family,golden.rank,*view.find("monster_prototypes",prototype(golden.family,golden.rank)));CHECK(tuned.spells==golden.spells);}
    for(auto& expected:ArenaBudgetPlans){Run bot(view.stateContent());bot.begin(7319);bot.gold=60;bot.wave=12;planner.shopFor(bot,expected.player,12,55);CHECK(bot.gold==expected.gold&&bot.training==expected.training&&bot.capacity()==expected.capacity&&bot.army.size()==expected.army.size());for(size_t i=0;i<std::min(bot.army.size(),expected.army.size());++i){auto& e=bot.army[i];auto& g=expected.army[i];CHECK(e.family==g[0]&&e.rank==g[1]&&int(e.deployed)==g[2]&&e.point.x==g[3]&&e.point.y==g[4]);}}
}

EI_TEST_CASE(testArenaPlannerKeepsReadableFormation,"arena planner keeps the last formation when a refused one overfills the reserve") {
    // AUD-ce9da59: 13 units, the board's navigation refusing every spot: all 13 went to reserve (slot 12 used, more
    // than a saved run holds) and the saved run no longer restored. Two of a family at most: nothing combines.
    auto db=ArenaBudgetDatabase();ContentView view(db);ContentRules rules(view);BotPlanner planner(rules);
    const auto company=[&](int n){Run r(view.stateContent());r.begin(31);r.training=MaxTraining;r.army.clear();for(int i=0;i<n;++i)r.recruit(i/2,0,1);return r;};
    Run bot=company(13);
    planner.arrange(bot,"");CHECK(bot.deployedCount()==9);
    {Run back(view.stateContent());CHECK(back.restore(bot.snapshot())&&back.deployedCount()==9);}
    std::map<int,Point> placed;for(auto& e:bot.army)if(e.deployed)placed[e.uid]=e.point;
    planner.cellOpen=[](const Run&,Point,int){return false;};planner.arrange(bot,"");
    CHECK(bot.deployedCount()==9);  // before: 0, with 13 in reserve
    for(auto& e:bot.army)if(e.deployed){CHECK(placed.count(e.uid)==1);CHECK(placed.count(e.uid)&&placed[e.uid].distance(e.point)<1e-9);}
    for(auto& e:bot.army)if(!e.deployed)CHECK(e.benchSlot.has_value()&&*e.benchSlot<ReserveSlotLimit);
    {Run back(view.stateContent());CHECK(back.restore(bot.snapshot()));CHECK(back.deployedCount()==9&&back.army.size()==13);}
    // A refusal that still fits the reserve is taken as before (nine refused of nine: all in reserve).
    Run small=company(9);
    planner.cellOpen=nullptr;planner.arrange(small,"");CHECK(small.deployedCount()==9);
    planner.cellOpen=[](const Run&,Point,int){return false;};planner.arrange(small,"");CHECK(small.deployedCount()==0);
    {Run back(view.stateContent());CHECK(back.restore(small.snapshot())&&back.army.size()==9);}
}

EI_TEST_CASE(testArenaSpiritOneEcho,"arena spirit alliance: two spirit deaths before the echo expires make one echo") {
    // AUD-1e6514b: the alliance promises one echo, on the first Spirit death (arena_alliances.gd); Godot's scripted
    // on_death reaches the summon for every Spirit death. The native board keeps the one.
    std::vector<Entry> army;for(auto& r:allianceRules())if(r.key=="spirit")for(int family:r.families)army.push_back(ArenaBudgetEntry(family+1,family));
    CHECK(army.size()>=2);
    ArenaEffectsFixture s;auto& first=s.add(1,0,army[0].family);auto& second=s.add(2,0,army[1].family);auto& ally=s.add(3,0);
    CombatEffects sf(s.world,s.rules,army,{});s.fx=&sf;ally.stats.hp=10;
    s.world.die(first);const size_t actors=s.world.actors.size();CHECK(sf.totals["spirit_echo"]==1);
    s.world.time=2;s.world.die(second);
    CHECK(sf.totals["spirit_echo"]==1);CHECK(s.world.actors.size()==actors);
    int echoes=0;for(auto& a:s.world.actors)if(a->uid>=100&&a->family==-1&&!a->dead)++echoes;CHECK(echoes==1);  // the fixture spawns at uid 100+
}

EI_TEST_CASE(testArenaRankSpells,"arena tooltip spells per rank with the Mages alliance and the item's spell bonus (CL-584)") {
    auto db=ArenaBudgetDatabase();ContentView view(db);ContentRules rules(view);
    const auto plain=rules.rankSpells(10,{},"");
    for(int r=0;r<3;++r){auto row=rules.recruitPrototype(10,r,*db.find("monster_prototypes",prototype(10,r)));auto own=rules.damagingSpells(row);
        CHECK(plain[r].size()==1&&own.size()==1&&plain[r][0].code==own[0].code&&near(float(plain[r][0].damage),float(own[0].damage)));}
    CHECK(rules.rankSpells(0,{},"")[0].empty()&&rules.rankSpells(-1,{},"")[2].empty());
    std::vector<Entry> army;for(int f=0;f<39;++f)army.push_back(ArenaBudgetEntry(f+1,f));
    CHECK(memberLevel(allianceLevels(army),10,"mage")==0);const auto outside=rules.rankSpells(10,army,"");for(int r=0;r<3;++r)CHECK(near(float(outside[r][0].damage),float(plain[r][0].damage)));
    // A Mages member (family 3, given the fixture's fireball): x0.15 a level of the deployed alliance.
    auto mdb=ArenaBudgetDatabase(3);ContentView mview(mdb);ContentRules mrules(mview);const int mage=memberLevel(allianceLevels(army),3,"mage");CHECK(mage>0);
    const auto alone=mrules.rankSpells(3,{},""),allied=mrules.rankSpells(3,army,"");for(int r=0;r<3;++r)CHECK(alone[r].size()==1&&near(float(allied[r][0].damage),float(alone[r][0].damage*(1+mage*.15))));
    const ItemRule* focus=nullptr;for(auto& item:itemRules())if(item.get("spell")>0){focus=&item;break;}
    CHECK(focus!=nullptr);if(focus){const auto bonus=rules.rankSpells(10,{},focus->kind);for(int r=0;r<3;++r)CHECK(near(float(bonus[r][0].damage),float(plain[r][0].damage+focus->get("spell"))));}
    CHECK(rules.previewSpells(prototype(10,2)).size()==1&&rules.previewSpells(prototype(0,0)).empty());
}
