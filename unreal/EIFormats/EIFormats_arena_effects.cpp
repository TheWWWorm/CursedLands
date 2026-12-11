#include "EIFormats_arena_effects.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace ei::arena {
namespace {
bool ArenaEffectsApprox(double a,double b){return a==b||std::abs(a-b)<std::max(1e-5,std::abs(a)*1e-5);}
double ArenaEffectsReach(const EffectActor& a,const EffectActor& b){return a.ranged?a.reach:a.radius+b.radius+std::max(a.controller>=0&&b.controller>=0?.2:.6,a.range);}
double ArenaEffectsEdge(const EffectActor& a,const EffectActor& b){return std::max(0.,a.point.distance(b.point)-b.radius);}
}
EffectActor* EffectWorld::actor(int uid) const {for(auto a:actors)if(a&&a->uid==uid)return a;return nullptr;}
bool EffectWorld::enemy(const EffectActor& a,const EffectActor& b) const {return hostile?hostile(a,b):a.team!=b.team;}
bool CombatEffects::alive(const EffectActor* a){return a&&a->valid&&!a->dead&&!play::dyingHp(float(a->stats.hp));}
CombatEffects::CombatEffects(EffectWorld& w,const ContentRules& r,const std::vector<Entry>& army,const std::vector<Entry>& opponents,bool preview):active(!preview),world(w),rules(r){
    levels={allianceLevels(army),allianceLevels(opponents)};
    for(auto u:world.actors){if(!u||!u->valid)continue;Row row;row.team=std::clamp(u->team,0,1);row.family=u->family;row.item=itemRule(u->item)?u->item:"";rows[u->uid]=row;rowOrder.push_back(u->uid);
        if(!u->combatBase)u->combatBase=u->stats;u->stats=rules.combatStats(*u->combatBase,levels[row.team],row.family,row.item);u->stats.castingDisabled=u->combatBase->castingDisabled;
        if(!preview&&effect(*u)=="berserker"){u->arenaBerserker=true;notice("berserker",*u);}}
}
int CombatEffects::team(const EffectActor& u)const{auto i=rows.find(u.uid);return i==rows.end()?u.team:i->second.team;}
int CombatEffects::member(const EffectActor& u,const std::string& key)const{auto i=rows.find(u.uid);return i==rows.end()?0:memberLevel(levels[i->second.team],i->second.family,key);}
const ItemRule* CombatEffects::gear(const EffectActor& u)const{auto i=rows.find(u.uid);return i==rows.end()?nullptr:itemRule(i->second.item);}
std::string CombatEffects::effect(const EffectActor& u)const{auto g=gear(u);return g?g->effect:"";}
double CombatEffects::spellDamageMultiplier(const EffectActor* u)const{return active&&u&&u->valid&&rows.count(u->uid)?1+member(*u,"mage")*.15:1;}
double CombatEffects::spellDamageBonus(const EffectActor* u)const{auto g=u&&u->valid?gear(*u):nullptr;return active&&g?g->get("spell"):0;}
void CombatEffects::notice(const std::string& key,const EffectActor& u,double amount,const EffectActor* source){++totals[key];auto gate=key+":"+std::to_string(u.uid);auto i=notices.find(gate);if(i!=notices.end()&&world.time<i->second)return;notices[gate]=world.time+.8;if(world.notice)world.notice({key,u.uid,source&&source->valid?source->uid:0,amount,false});}
void CombatEffects::shield(EffectActor& u,double amount,const std::string& key){double remaining=shieldLeft(u);if(!shields.count(u.uid))shieldOrder.push_back(u.uid);shields[u.uid]={std::max(remaining,amount),world.time+5};notice(key,u,amount);}
void CombatEffects::endShield(int uid,bool broken){shields.erase(uid);shieldOrder.erase(std::remove(shieldOrder.begin(),shieldOrder.end(),uid),shieldOrder.end());if(world.notice)world.notice({"shield_end",uid,0,0,broken});}
double CombatEffects::shieldLeft(const EffectActor& u)const{auto i=shields.find(u.uid);return i!=shields.end()&&world.time<i->second.until?i->second.amount:0;}
std::vector<ShieldVisual> CombatEffects::shieldVisualState()const{std::vector<ShieldVisual> out;if(active)for(int uid:shieldOrder){auto i=shields.find(uid);if(i!=shields.end()&&alive(world.actor(uid))&&world.time<i->second.until)out.push_back({uid,i->second.until-world.time});}return out;}
void CombatEffects::stop(){auto order=shieldOrder;for(int uid:order)endShield(uid);active=false;for(auto u:world.actors)if(u)u->arenaBerserker=false;}
std::vector<EffectActor*> CombatEffects::near(const EffectActor& origin,bool allies,double radius,const EffectActor* except)const{
    std::vector<EffectActor*> out;for(auto u:world.actors)if(u!=&origin&&u!=except&&alive(u)&&world.enemy(origin,*u)!=allies&&origin.point.distance(u->point)<=radius)out.push_back(u);
    std::stable_sort(out.begin(),out.end(),[&](auto a,auto b){double da=std::pow(origin.point.distance(a->point),2),db=std::pow(origin.point.distance(b->point),2);return ArenaEffectsApprox(da,db)?a->uid<b->uid:da<db;});return out;
}
std::vector<EffectActor*> CombatEffects::nearBodies(const EffectActor& origin,double radius)const{
    std::vector<EffectActor*> out;for(auto u:world.actors)if(u!=&origin&&alive(u)&&world.enemy(origin,*u)&&ArenaEffectsEdge(origin,*u)<=radius)out.push_back(u);
    std::stable_sort(out.begin(),out.end(),[&](auto a,auto b){double da=ArenaEffectsEdge(origin,*a),db=ArenaEffectsEdge(origin,*b);return ArenaEffectsApprox(da,db)?a->uid<b->uid:da<db;});return out;
}
void CombatEffects::tick(){if(!active)return;for(int uid:rowOrder){auto& row=rows.at(uid);if(row.family!=32||row.exploded)continue;auto rabbit=world.actor(uid);if(!alive(rabbit))continue;if(row.fuse){if(world.time>=*row.fuse){if(!world.die)throw std::logic_error("arena native die hook required");world.die(*rabbit);}}else if(!nearBodies(*rabbit,2).empty()){row.fuse=world.time+.6;notice("popper_armed",*rabbit,.6);}}
    auto order=shieldOrder;for(int uid:order)if(world.time>=shields.at(uid).until||!alive(world.actor(uid)))endShield(uid);
    std::vector<int> expired;for(auto [uid,until]:echoes)if(world.time>=until)expired.push_back(uid);for(int uid:expired){echoes.erase(uid);auto u=world.actor(uid);if(alive(u)){if(!world.die)throw std::logic_error("arena native die hook required");world.die(*u);}}
}
EffectActor* CombatEffects::redirectStrike(const EffectActor& u)const{if(!active||!alive(&u)||!rows.count(u.uid))return nullptr;EffectActor* best=nullptr;double distance=std::numeric_limits<double>::infinity();for(auto v:world.actors){if(v==&u||!alive(v)||v->hidden||!world.enemy(u,*v))continue;double d=u.point.distance(v->point);if(d>ArenaEffectsReach(u,*v))continue;if(d<distance||(ArenaEffectsApprox(d,distance)&&best&&v->uid<best->uid)){best=v;distance=d;}}return best;}
double CombatEffects::beforeDamage(EffectActor& target,double amount,int part){if(!active||amount<=0||!alive(&target))return amount;double scale=1,cap=std::numeric_limits<double>::infinity();if(part>=0&&part<int(target.parts.size())){auto& p=target.parts[part];scale=p.lethal*target.stats.maxHp/std::max(.001,p.maximum);cap=std::max(0.,p.current)*scale;if(p.state<2||scale<=0)return amount;}
    double left=amount*scale,exposed=std::max(0.,left-shieldLeft(target));if(exposed>0&&target.stats.hp-std::min(exposed,cap)<=target.stats.maxHp*.35){auto g=gear(target);if(effect(target)=="ward"&&!rows.at(target.uid).used&&g->get("shield")>shieldLeft(target)){rows.at(target.uid).used=true;shield(target,g->get("shield"),"ward");}
        for(auto ally:near(target,true,5)){exposed=std::max(0.,left-shieldLeft(target));if(exposed<=0||target.stats.hp-std::min(exposed,cap)>target.stats.maxHp*.35)break;auto ag=gear(*ally);if(effect(*ally)=="guardian"&&!rows.at(ally->uid).used&&ag->get("shield")>shieldLeft(target)){rows.at(ally->uid).used=true;shield(target,ag->get("shield"),"guardian");break;}}}
    auto i=shields.find(target.uid);if(i!=shields.end()&&world.time<i->second.until){double absorbed=std::min(left,i->second.amount);i->second.amount-=absorbed;left-=absorbed;if(i->second.amount<=0)endShield(target.uid,true);}return std::max(0.,left/scale);
}
double CombatEffects::healingMultiplier(const EffectActor& u)const{double result=1;auto i=venom.find(u.uid);if(active&&i!=venom.end())for(auto [mult,until]:i->second)if(world.time<until)result=std::min(result,mult);return result;}
void CombatEffects::packet(EffectActor& source,EffectActor* target,double amount,int school,const std::string& key,bool deathEffect){if(!source.valid||(!deathEffect&&!alive(&source))||!alive(target)||amount<=0)return;
    if(!world.absorb||!world.damage)throw std::logic_error("arena native absorption/damage hooks required");std::array<float,7> types{};if(school<0)types=source.stats.types;else types[std::clamp(school,0,6)]=1;
    double reduced=world.absorb(*target,amount,types);if(school>=3&&school<=5){if(!world.protection||!world.armorMinimum||!world.absorptionDifficulty)throw std::logic_error("arena native elemental protection hooks required");reduced=std::max(world.armorMinimum(*target,amount),reduced-world.protection(*target,school)*world.absorptionDifficulty(*target));}
    notice(key,*target,reduced,&source);world.damage({source.uid,target->uid,school,school==5?4:0,reduced,true,"effect"});
}
bool CombatEffects::reactsToDamage(double actual,const DamageContext& context)const{return active&&actual>0&&!context.proc;}
void CombatEffects::afterDamage(EffectActor& target,EffectActor* source,double actual,const DamageContext& context){if(!reactsToDamage(actual,context)||!alive(source)||!world.enemy(*source,target))return;bool basic=context.kind=="attack";if(basic&&rows.count(source->uid)){auto& row=rows.at(source->uid);++row.hits;auto g=gear(*source);auto key=effect(*source);if(key=="fang"){if(!world.heal)throw std::logic_error("arena native heal hook required");double before=source->stats.hp;world.heal(*source,g->get("leech"));if(source->stats.hp>before)notice("fang",*source,source->stats.hp-before);}
        if(key=="storm"&&row.hits%3==0){auto nearby=near(*source,false,4,&target);for(size_t i=0;i<nearby.size()&&i<size_t(g->get("storm_targets"));++i)packet(*source,nearby[i],g->get("storm_damage"),5,"storm");}
        if(key=="venom"){venom[target.uid][1-g->get("healing_reduction")]=world.time+5;notice("venom",target);}}
    if(basic&&!context.ranged&&alive(&target)&&effect(target)=="thorn"){auto& row=rows.at(target.uid);if(world.time>=row.thornAt){row.thornAt=world.time+1;packet(target,source,gear(target)->get("reflect"),2,"thorn");}}
}
void CombatEffects::onCast(EffectActor& caster,const std::string& spec,EffectActor* target,Point point){if(!active||!alive(&caster))return;auto spell=spells::parse(rules.content.base,spec);if(!spell.proto)return;for(int t=0;t<2;++t)if(levels[t].at("hunter")>0&&team(caster)!=t){marks[t]={caster.uid,world.time+3};notice("marked",caster);}int school=spells::damageType(spell.code);if(school<0)return;
    if(!target||!target->valid){auto candidates=near(caster,false,spell.range);std::stable_sort(candidates.begin(),candidates.end(),[&](auto a,auto b){double da=std::pow(a->point.distance(point),2),db=std::pow(b->point.distance(point),2);return ArenaEffectsApprox(da,db)?a->uid<b->uid:da<db;});target=candidates.empty()?nullptr:candidates.front();}
    if(effect(caster)=="echo"){auto& row=rows.at(caster.uid);if(++row.casts%int(gear(caster)->get("echo_every"))==0)packet(caster,target,gear(caster)->get("echo_damage"),school,"echo");}
}
bool CombatEffects::anyLiveMark(double now)const{if(!active)return false;for(const auto& [team,mark]:marks)if(now<mark.until)return true;return false;}
double CombatEffects::targetBonus(const EffectActor& u,const EffectActor& candidate,int type,double range)const{if(!active||!alive(&candidate)||!rows.count(u.uid))return 0;double reach=type==0?ArenaEffectsReach(u,candidate):range;if(u.point.distance(candidate.point)>reach)return 0;int t=team(u);auto mark=marks.find(t);if(mark!=marks.end()&&mark->second.uid==candidate.uid&&world.time<mark->second.until&&(levels[t].at("hunter")>=2||member(u,"hunter")>0))return 1000;return 0;}
void CombatEffects::onDeath(EffectActor& fallen){if(!active||!rows.count(fallen.uid))return;auto& row=rows.at(fallen.uid);if(row.family==32&&!row.exploded){row.exploded=true;double blast=std::array<double,3>{60,125,300}[std::clamp(fallen.rank,0,2)];notice("popper_blast",fallen,blast);auto victims=nearBodies(fallen,2.5);for(size_t i=0;i<victims.size()&&i<3;++i)packet(fallen,victims[i],blast,3,"popper_hit",true);}
    int t=team(fallen),level=member(fallen,"spirit");if(level>0&&!spiritUsed[t]){spiritUsed[t]=true;int helped=0;for(auto ally:near(fallen,true,5)){if(ally->stats.hp>=ally->stats.maxHp)continue;if(!world.heal)throw std::logic_error("arena native heal hook required");double before=ally->stats.hp;world.heal(*ally,fallen.stats.maxHp*.12);notice("spirit",*ally,ally->stats.hp-before,&fallen);if(++helped>=level)break;}if(level>=2)spawnEcho(fallen);}
}
void CombatEffects::spawnEcho(EffectActor& fallen){if(!world.spawn)return;Placement p;p.id="willowispm1";p.team=team(fallen);p.family=-1;p.point=fallen.point;auto u=world.spawn(p,true);if(!u||!u->valid)return;echoLook(rules,fallen.stats.maxHp*.2,u->stats,u->prototype);echoes[u->uid]=world.time+6;notice("spirit_echo",*u);}
} // namespace ei::arena
