#include "EIFormats_arena_content.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>

size_t ei::Database::appendMissing(const std::string& tableName,const std::vector<DbRow>& source) {
    auto& rows=tables_[tableName];auto& index=index_[tableName];size_t added=0;
    for(const auto& row:source){auto name=lower(text(row,"name"));if(name.empty()||index.count(name))continue;index[name]=rows.size();rows.push_back(row);++added;}return added;
}
float ei::shops::Pcg::fraction() {
    // Arithmetic contract: godotengine/godot4.7 core/math/random_pcg.h
    // and random_number_generator.h. Portable leading-zero count avoids
    // platform intrinsics while retaining the identical PCG draw sequence.
    uint32_t exponent=next();if(!exponent)return 0;int zeros=0;
    while((exponent&0x80000000u)==0){++zeros;exponent<<=1;}
    return std::ldexp(float(next()|0x80000001u),-32-zeros);
}

namespace ei::arena {
namespace {
const std::vector<ItemRule> ArenaContentItems{
    {"vitality","Vitality Amulet","",1,{{"tier",1},{"health",40}}},
    {"blade","Iron Sword","",1,{{"tier",1},{"damage",5}}},
    {"haste","Swift Boots","",1,{{"tier",1},{"actions",3}}},
    {"mail","Iron Mail","",1,{{"tier",1},{"physical_armor",4}}},
    {"prism","Prismatic Gem","",1,{{"tier",1},{"elemental_armor",5}}},
    {"focus","Sage's Wand","",1,{{"tier",1},{"spell",8}}},
    {"fang","Vampiric Fang","fang",1,{{"tier",1},{"leech",4}}},
    {"venom","Venom Seal","venom",1,{{"tier",1},{"healing_reduction",0.5}}},
    {"greatblade","Steel Saber","",2,{{"tier",2},{"damage",10}}},
    {"ironheart","Amber Heart","",2,{{"tier",2},{"health",80}}},
    {"quicksilver","Mercury Gloves","",2,{{"tier",2},{"actions",5}}},
    {"runemail","Runic Mail","",2,{{"tier",2},{"physical_armor",8},{"elemental_armor",3}}},
    {"opal","Wisp Stone","",2,{{"tier",2},{"elemental_armor",10}}},
    {"staff","Seer Staff","",2,{{"tier",2},{"spell",16}}},
    {"ward","Ward Stone","ward",2,{{"tier",2},{"shield",60}}},
    {"thorn","Thorn Shell","thorn",2,{{"tier",2},{"reflect",8}}},
    {"warhammer","Stone Cleaver","",3,{{"tier",3},{"damage",18}}},
    {"bulwark","Sentinel Plate","",3,{{"tier",3},{"health",80},{"physical_armor",10}}},
    {"sage","Sage Tome","",3,{{"tier",3},{"spell",24}}},
    {"windrunner","Windrunner Boots","",3,{{"tier",3},{"actions",7}}},
    {"storm","Storm Shard","storm",3,{{"tier",3},{"storm_damage",25},{"storm_targets",1}}},
    {"guardian","Guardian Knot","guardian",3,{{"tier",3},{"shield",90}}},
    {"echo","Echo Rune","echo",3,{{"tier",3},{"echo_damage",30},{"echo_every",3}}},
    {"berserker","Berserker Charm","berserker",3,{{"tier",3},{"frenzy",10}}},
    {"bloodblade","Bloodfang","fang",4,{{"tier",4},{"damage",18},{"leech",8}}},
    {"stormheart","Storm Heart","storm",4,{{"tier",4},{"health",100},{"storm_damage",40},{"storm_targets",1}}},
    {"plague","Plague Sting","venom",4,{{"tier",4},{"damage",24},{"healing_reduction",0.75}}},
    {"aegis","Ancient Aegis","ward",4,{{"tier",4},{"health",100},{"shield",120}}},
    {"mirror","Spiked Mantle","thorn",4,{{"tier",4},{"physical_armor",10},{"reflect",16}}},
    {"archmage","Archmage Scepter","",4,{{"tier",4},{"spell",32},{"actions",3}}},
    {"titan","Titan Plate","",4,{{"tier",4},{"health",160},{"physical_armor",10}}},
    {"duelist","Duelist Blade","",4,{{"tier",4},{"damage",24},{"actions",4}}},
    {"sunblade","Sunblade","",5,{{"tier",5},{"damage",40}}},
    {"worldheart","Heart of the World","",5,{{"tier",5},{"health",280}}},
    {"crown","Dragon Scepter","",5,{{"tier",5},{"spell",50}}},
    {"starweave","Starweave","",5,{{"tier",5},{"spell",35},{"elemental_armor",16}}},
    {"bloodmoon","Blood Moon","fang",5,{{"tier",5},{"damage",24},{"leech",14}}},
    {"thunderbolt","Tempest Orb","storm",5,{{"tier",5},{"actions",6},{"storm_damage",50},{"storm_targets",2}}},
    {"covenant","Sacred Covenant","guardian",5,{{"tier",5},{"health",140},{"shield",180}}},
    {"chronicle","Echo Chronicle","echo",5,{{"tier",5},{"spell",24},{"echo_damage",60},{"echo_every",2}}},
};
const std::vector<AllianceRule> ArenaContentAlliances{
    {"beast","Beasts",{0,1,2,3,5,7,8,9,16,17,20,23,30,31,32,34},{2,4,6}},
    {"horde","Horde",{4,10,13,14,15,27,28,35,38},{2,4}},
    {"warrior","Warriors",{0,6,9,12,14,15,22,24,28,35,36},{2,4}},
    {"hunter","Hunters",{1,2,4,7,10,11,17,27,30,31,34,38},{2,4}},
    {"mage","Mages",{3,5,13,16,18,19,21,23,26,29,33,37},{2,4}},
    {"spirit","Spirits",{6,11,12,19,20,21,22,24,25,26,29,33,36,37},{2,4}},
};
struct ArenaExpansionRecruit { const char* key; const char* source; const char* texture; const char* title; };
const std::vector<ArenaExpansionRecruit> ArenaContentRecruits{
    {"fox1","zone31 Fox1","fox00","Young fox"},
    {"fox2","zone31 Fox2","fox00","Adult fox"},
    {"fox3","zone32 Fox2","fox00","Veteran fox"},
    {"leopard1","zone1 Leopard1","tiger02","Young leopard"},
    {"leopard2","zone1 Leopard2","tiger02","Adult leopard"},
    {"leopard3","zone3 Leopard2","tiger02","Veteran leopard"},
    {"popper1","zone32 Popper","hare02","Exploding hare"},
    {"popper2","zone32 Popper","hare02","Exploding hare"},
    {"popper3","zone32 Popper","hare02","Exploding hare"},
    {"deer1","zone32 DeadDeer","deer03","Undead stag"},
    {"deer2","zone34 DeadDeer","deer03","Undead stag"},
    {"deer3","zone35 DeadDeer","deer03","Undead stag"},
    {"jwolf1","zone31 WolfBraun","jwolf00","Jigran wolf"},
    {"jwolf2","zone33 WolfBraun","jwolf00","Jigran wolf"},
    {"jwolf3","zone35 WolfBlack","jwolf01","Black Jigran wolf"},
    {"jun1","zone11dun1 LizardMonstr","lizardman03","Jun lizard"},
    {"jun2","zone11dun1 LizardMonstr","lizardman03","Jun lizard"},
    {"jun3","zone11dun1 LizardMonstr","lizardman03","Jun lizard"},
    {"wight1","zone7 Undead Fighter M","","Undead warrior"},
    {"wight2","zone33 Undead Fighter1 M","","Undead warrior"},
    {"wight3","zone35 Undead Fighter2 M","","Undead warrior"},
    {"plague1","zone7 Undead Mage M","","Undead mage"},
    {"plague2","zone35 Undead Mage M","","Undead mage"},
    {"plague3","q21j Undead Mage M","","Undead mage"},
};
const std::map<std::string,std::string> ArenaContentCommanders{
    {"hero","human hero"},
    {"merc1","human mercenary warrior"},
    {"merc2","human mercenary bodyguard"},
    {"merc3","human mercenary thief"},
    {"merc4","human mercenary shaivar"},
    {"merc5","human mercenary kania thief"},
    {"merc6","human mercenary kania archer"},
    {"merc7","human mercenary hadagan warrior"},
    {"merc8","human mercenary hadagan thief"},
    {"merc9","human mercenary kania paladin"},
    {"nalo","human hadagan pretty"},
};
std::string ArenaContentLower(std::string s) { for (char& c:s) if (c>='A' && c<='Z') c+='a'-'A'; return s; }
template<class T> bool ArenaContentHas(const std::vector<T>& a,const T& value) { return std::find(a.begin(),a.end(),value)!=a.end(); }
const DbRow& ArenaContentRow(const DbRow* row) { static const DbRow empty; return row ? *row : empty; }
std::vector<std::string> ArenaContentStrings(const DbRow& row,const std::string& key) {
    auto it=row.find(key); if (it==row.end()) return {}; if (it->second.kind==DbValue::Kind::Strings) return it->second.strings;
    return it->second.kind==DbValue::Kind::String && !it->second.s.empty() ? std::vector<std::string>{it->second.s} : std::vector<std::string>{};
}
DbValue ArenaContentText(std::string text) { DbValue v; v.kind=DbValue::Kind::String; v.s=std::move(text); return v; }
DbValue ArenaContentNumber(double number) { DbValue v; v.kind=DbValue::Kind::Number; v.n=number; return v; }
DbValue ArenaContentList(std::vector<std::string> strings) { DbValue v; v.kind=DbValue::Kind::Strings; v.strings=std::move(strings); return v; }
bool ArenaContentApprox(double a,double b) { return a==b || std::abs(a-b)<std::max(1e-5,std::abs(a)*1e-5); }
int ArenaContentLevel(const AllianceLevels& levels,const std::string& key) { auto it=levels.find(key); return it==levels.end() ? 0 : it->second; }
} // namespace

double ItemRule::get(const std::string& key,double fallback) const { auto it=values.find(key); return it==values.end() ? fallback : it->second; }
const std::vector<ItemRule>& itemRules() { return ArenaContentItems; }
const ItemRule* itemRule(const std::string& kind) { for (auto& r:ArenaContentItems) if (r.kind==kind) return &r; return nullptr; }
const std::vector<AllianceRule>& allianceRules() { return ArenaContentAlliances; }
std::vector<std::string> traits(int family) { std::vector<std::string> out; for (auto& r:allianceRules()) if (ArenaContentHas(r.families,family)) out.push_back(r.key); return out; }
std::map<std::string,int> allianceCounts(const std::vector<Entry>& army) {
    std::set<int> deployed; for (auto& e:army) if (e.deployed && e.family>=0) deployed.insert(e.family);
    std::map<std::string,int> out; for (auto& r:allianceRules()) { int count=0; for (int f:r.families) count+=int(deployed.count(f)); out[r.key]=count; } return out;
}
int allianceRank(const std::string& key,int count) { for (auto& r:allianceRules()) if (r.key==key) return int(std::count_if(r.thresholds.begin(),r.thresholds.end(),[&](int n){return count>=n;})); return 0; }
int allianceTarget(const std::string& key,int count) { for (auto& r:allianceRules()) if (r.key==key) { for (int n:r.thresholds) if (count<n) return n; return r.thresholds.back(); } return 0; }
AllianceLevels allianceLevels(const std::vector<Entry>& army) { auto out=allianceCounts(army); for (auto& [key,n]:out) n=allianceRank(key,n); return out; }
int memberLevel(const AllianceLevels& levels,int family,const std::string& key) { return ArenaContentHas(traits(family),key) ? ArenaContentLevel(levels,key) : 0; }

ContentView::ContentView(const Database& db) : base(db) {}
const DbRow* ContentView::find(const std::string& table,const std::string& id) const {
    auto t=overlay.find(table); if (t!=overlay.end()) { auto it=t->second.find(ArenaContentLower(id)); if (it!=t->second.end()) return &it->second; } return base.find(table,id);
}
bool ContentView::mountExpansion(const Database& astral) {
    if (mounted) return true;
    auto next=overlay; std::vector<std::pair<std::string,std::string>> sources;
    for (auto& r:ArenaContentRecruits) sources.emplace_back(r.key,r.source);
    for (auto p:std::vector<std::pair<std::string,std::string>>{{"lia_hero","Hero4"},{"lia_merc2","merc2"},{"lia_merc8","merc8"},{"lia_merc10","bz2h Human Alija F"},{"lia_merc7","bz3h Human Sahilja F"},{"lia_hero_unmasked","Hero1"},{"lia_hero_wrapped","Hero2"}}) sources.push_back(p);
    for (auto& [key,source]:sources) {
        const auto* raw=astral.find("monster_prototypes",source); if (!raw) return false;
        const auto* nativeRace=astral.find("race_models",Database::text(*raw,"base_race")); if (!nativeRace) return false;
        auto proto=*raw,race=*nativeRace; const auto raceName="arena-lia/"+ArenaContentLower(Database::text(race,"name"));
        race["name"]=ArenaContentText(raceName); proto["name"]=ArenaContentText("arena-lia/"+key); proto["base_race"]=ArenaContentText(raceName);
        proto["_arena_assets"]=ArenaContentText("arena-lia/"); proto["_arena_commander"]=ArenaContentNumber(key.rfind("lia_",0)==0 ? 1 : 0);
        if (!base.find("monster_prototypes","arena-lia/"+key)) next["monster_prototypes"].emplace("arena-lia/"+key,std::move(proto));
        if (!base.find("race_models",raceName)) next["race_models"].emplace(raceName,std::move(race));
    }
    for (auto* table:{"weapons","armors","materials"}) for (auto& row:astral.table(table)) {
        auto id=ArenaContentLower(Database::text(row,"name")); if (!base.find(table,id)) next[table].emplace(id,row);
    }
    overlay=std::move(next); mounted=true; return true;
}
Content ContentView::stateContent() const {
    return {[this](const std::string& id) {
        Prototype p; const auto* row=find("monster_prototypes",id); if (!row) return p;
        p.exists=true; p.attackRange=Database::number(*row,"attack_range"); p.baseLevel=Database::number(*row,"base_level"); p.hasSpells=!ArenaContentStrings(*row,"spells").empty();
        int type=int(Database::number(*row,"weapon_type_id",-1)); if (type==8) { auto* w=find("weapons",gear::itemId(Database::text(*row,"weapon")).first); if (w) type=int(Database::number(*w,"type_id",-1)); } p.bow=type==5 || type==6; return p;
    },mounted};
}
Database ContentView::databaseCopy() const {
    Database out=base;for(const auto& table:overlay){std::vector<DbRow> rows;for(const auto& row:table.second)rows.push_back(row.second);out.appendMissing(table.first,rows);}return out;
}
uint64_t DatabaseLease::activate(const void* world,Pointer& live,Pointer merged) {
    if(!world||!merged)throw std::invalid_argument("Arena DB activation requires a world and owned view");
    if(!original)original=live;owner=world;live=std::move(merged);return ++serial;
}
bool DatabaseLease::release(const void* world,uint64_t token,Pointer& live) {
    if(world!=owner||token!=serial||!owner)return false;live=std::move(original);owner=nullptr;return true;
}
std::string ContentView::expansionTexture(const std::string& id) { if (id.rfind("arena-lia/",0)!=0) return ""; for (auto& r:ArenaContentRecruits) if (id.substr(10)==r.key) return r.texture; return ""; }
std::string ContentView::expansionTitleKey(const std::string& id) { if (id.rfind("arena-lia/",0)!=0) return ""; for (auto& r:ArenaContentRecruits) if (id.substr(10)==r.key) return r.title; return ""; }
std::string ContentView::commanderPrototype(const std::string& id) {
    auto valid=validCommander(id); if (valid=="hero") return "Human Hero"; if (valid=="hero:jun") return "Jun Male Hero";
    if (valid=="lia_hero:unmasked") return "arena-lia/lia_hero_unmasked"; if (valid=="lia_hero:wrapped") return "arena-lia/lia_hero_wrapped";
    if (valid.rfind("lia_",0)==0) return "arena-lia/"+valid;
    auto it=ArenaContentCommanders.find(valid); return it==ArenaContentCommanders.end() ? "" : it->second;
}

ContentRules::ContentRules(const ContentView& data) : content(data) {}
bool ContentRules::bowUser(const DbRow& row) const {
    int type=int(Database::number(row,"weapon_type_id",-1)); if (type==8) { auto* weapon=content.find("weapons",gear::itemId(Database::text(row,"weapon")).first); if (weapon) type=int(Database::number(*weapon,"type_id",-1)); } return type==5 || type==6;
}
std::string ContentRules::role(int family,int rank) const {
    const auto& row=ArenaContentRow(content.find("monster_prototypes",prototype(family,rank)));
    for (auto& spec:ArenaContentStrings(row,"spells")) if (spells::damageType(spells::parse(content.base,spec).code)>=0) return "Magic";
    return Database::number(row,"attack_range")>0 || bowUser(row) ? "Ranged" : "Melee";
}
double ContentRules::recruitHealth(int family,int rank,double nativeHealth) const {
    if (family<0 || family>=int(families().size())) return nativeHealth;
    const auto& row=ArenaContentRow(content.find("monster_prototypes",prototype(family,rank))); auto kind=role(family,rank);
    double body=bowUser(row) || kind=="Ranged" ? .9 : kind=="Magic" ? .78 : 1.;
    return std::ceil(std::array<double,5>{44,60,78,99,122}[families()[family].tier-1]*body*families()[family].health*starHealth(family,rank));
}
double ContentRules::spellTargetBudget(const spells::Spell& p) const {
    double area=p.area>0 ? 1.45 : 1.; if (ArenaContentHas(std::vector<std::string>{"firewall","litnwall","acid_fog","campfire"},p.code)) area*=.65;
    return area*(1.+std::max(0,p.targets-1)*.6);
}
TunedPrototype ContentRules::recruitPrototype(int family,int rank,const DbRow& proto) const {
    TunedPrototype out; out.row=proto; out.spells=ArenaContentStrings(proto,"spells");
    if (family<0 || family>=int(families().size())) return out;
    const auto& raw=ArenaContentRow(content.find("monster_prototypes",prototype(family,0))); out.spells=ArenaContentStrings(raw,"spells");
    if (family==20) out.spells.push_back("healing");
    const auto& f=families()[family]; double desired=(16.+(f.tier-1)*6.)*starDamage(family,rank)*f.damage;
    for (auto& spec:out.spells) {
        auto p=spells::parse(content.base,spec);
        if (p.code=="strength") { spec="strength{e0;d2}"; continue; }
        if (p.code=="speed" && family==26) { spec="speed{e1;e1;d2;ff;t2}"; continue; }
        if (spells::damageType(p.code)<0 && p.code!="healing") continue;
        std::vector<std::string> retained; for (auto& m:spells::modsOf(spec)) if (m.empty() || m[0]!='e') retained.push_back(m);
        double area=spellTargetBudget(p); if (p.code=="healing") area/=.5;
        double base=Database::number(ArenaContentRow(p.proto),"effect",1); double cut=Database::number(ArenaContentRow(spells::modRow(content.base,"e0")),"value",-.5f);
        double halfStep=std::max(.1,-base*cut),target=desired/area;
        if (spells::damageType(p.code)>=0 && area>1) target+=(3.+f.tier*2.)*(1.+rank*.15)*(1.-1./area);
        int halves=std::max(1,int(std::round(target/halfStep))); if (halves%2) retained.push_back("e0");
        for (int i=0;i<std::max(0,int(std::ceil(halves/2.))-1);++i) retained.push_back("e1");
        out.castRate=std::min(out.castRate,std::min(1.,target/halfStep)); spec=p.code+"{";
        for (size_t i=0;i<retained.size();++i) { if (i) spec+=';'; spec+=retained[i]; } spec+='}';
    }
    out.cacheKey=Database::text(proto,"name")+":trials:"+std::to_string(family)+":"+std::to_string(rank);
    out.row["spells"]=ArenaContentList(out.spells); out.row["_trials_cast_rate"]=ArenaContentNumber(out.castRate); out.row["_spell_cache_key"]=ArenaContentText(out.cacheKey); return out;
}
void ContentRules::recruitStats(int family,int rank,BudgetStats& stats) const {
    if (family<0 || family>=int(families().size())) return;
    const auto& f=families()[family]; const auto& proto=ArenaContentRow(content.find("monster_prototypes",prototype(family,rank)));
    const auto& race=ArenaContentRow(content.find("race_models",Database::text(proto,"base_race"))); auto kind=role(family,rank);
    double mean=std::array<double,5>{13,16,20,24,29}[f.tier-1]*starDamage(family,rank)*f.damage;
    if (kind!="Magic") { mean*=std::clamp(double(Database::number(proto,"tuning_actions",55))/55.,.85,2.5); mean*=kind=="Ranged" ? 1.3 : 1.15; }
    stats.minimum=mean*.73; stats.maximum=mean*1.27; stats.attack=28.+f.tier*4.+rank*8.+(kind=="Ranged" ? 14 : kind=="Melee" ? 6 : 0); stats.defense=18.+f.tier*3.+rank*4.;
    double nativeGeneral=std::max(1.,double(stats.armor[6])),growth=rank==2 && kind=="Melee" ? 1.65 : 1.+rank*.15;
    for (auto& value:stats.armor) value=float(std::clamp(double(value)/nativeGeneral,.6,1.8)*(3.+f.tier*2.)*f.armor*growth);
    stats.actions*=recruitPrototype(family,rank,proto).castRate; stats.healthRegen=std::min(double(Database::number(race,"health_regen")),.02)*.25; stats.trialsBudget=true;
    if (kind=="Ranged" || bowUser(proto)) stats.defense=0;
}
void ContentRules::creepStats(int wave,BudgetStats& s) const {
    s.attack=std::min(s.attack,30.+wave*1.4); s.defense=std::min(s.defense,20.+wave); double factor=std::min(1.,(10.+wave)/std::max(1.,double(s.armor[6])));
    for (auto& a:s.armor) a=float(a*factor); s.trialsBudget=true;
}
BudgetStats ContentRules::preview(const std::string& id,int family,int rank) const {
    const auto& row=ArenaContentRow(content.find("monster_prototypes",id)); const auto& race=ArenaContentRow(content.find("race_models",Database::text(row,"base_race")));
    BudgetStats s; s.hp=s.maxHp=int(Database::number(row,"hp")); s.attack=int(Database::number(row,"to_hit")); int type=int(Database::number(row,"weapon_type_id",-1)); s.defense=type==5 || type==6 ? 0 : int(Database::number(row,"parry"));
    s.minimum=int(Database::number(row,"damage_min")); s.maximum=s.minimum+int(Database::number(row,"damage_max")); auto armor=Database::floats(race,"defence"),types=Database::floats(race,"attack");
    for (int i=0;i<7;++i) { s.armor[i]=Database::number(row,"absorption")*(i<int(armor.size()) ? armor[i] : 1.f); s.types[i]=i<int(types.size()) ? types[i] : 0; }
    s.hp=s.maxHp=recruitHealth(family,rank,s.hp); s.healthRegen=Database::number(race,"health_regen"); recruitStats(family,rank,s); if (bowUser(row)) s.defense=0;
    s.regeneration=s.maxHp*s.healthRegen/(.055*15.); return s;
}
BudgetStats ContentRules::preview(int family,int rank) const { return preview(prototype(family,rank),family,rank); }
BudgetStats ContentRules::combatStats(const BudgetStats& base,const AllianceLevels& levels,int family,const std::string& item) const {
    BudgetStats s=base; const auto* gear=itemRule(item); auto get=[&](const std::string& key){return gear ? gear->get(key) : 0.;};
    double damage=memberLevel(levels,family,"beast")*.1; s.minimum=s.minimum*(1+damage)+get("damage"); s.maximum=s.maximum*(1+damage)+get("damage"); s.actions+=get("actions")+get("frenzy");
    for (int i=0;i<3;++i) s.armor[i]=float(s.armor[i]*(1+memberLevel(levels,family,"warrior")*.3)+get("physical_armor"));
    for (int i=3;i<6;++i) s.armor[i]=float(s.armor[i]+get("elemental_armor"));
    s.maxHp=base.maxHp*(1+memberLevel(levels,family,"horde")*.15)+get("health"); s.hp=s.maxHp; s.regeneration=base.regeneration*s.maxHp/std::max(1.,base.maxHp); s.castingDisabled=gear && gear->effect=="berserker"; return s;
}
std::vector<SpellPreview> ContentRules::damagingSpells(const TunedPrototype& row,double multiplier,double bonus) const {
    std::vector<SpellPreview> out; for (auto& spec:row.spells) { auto p=spells::parse(content.base,spec); int school=spells::damageType(p.code); if (school<0) continue;
        double damage=p.effect*multiplier+bonus; bool pulsed=int(p.duration)>1; if (pulsed) damage*=4./p.duration; out.push_back({p.code,school==3 ? "fire" : school==4 ? "acid" : "lightning",damage,pulsed}); } return out;
}
std::array<BudgetStats,3> ContentRules::rankValues(int family,const std::vector<Entry>& army,const std::string& item) const {
    std::array<BudgetStats,3> out; auto levels=allianceLevels(army); for (int r=0;r<3;++r) { auto base=preview(family,r); out[r]=combatStats(base,levels,family,item); out[r].hp=out[r].maxHp=std::ceil(out[r].maxHp); out[r].regeneration=base.regeneration*out[r].maxHp/std::max(1.,base.maxHp); out[r].minimum=int(out[r].minimum); out[r].maximum=int(out[r].maximum); } return out;
}
std::array<std::vector<SpellPreview>,3> ContentRules::rankSpells(int family,const std::vector<Entry>& army,const std::string& item) const {
    std::array<std::vector<SpellPreview>,3> out; if (family<0 || family>=int(families().size())) return out;
    auto levels=allianceLevels(army); const auto* gear=itemRule(item); const double bonus=gear ? gear->get("spell") : 0.;
    const double multiplier=1+memberLevel(levels,family,"mage")*.15;
    for (int r=0;r<3;++r) out[r]=damagingSpells(recruitPrototype(family,r,ArenaContentRow(content.find("monster_prototypes",prototype(family,r)))),multiplier,bonus);
    return out;
}
std::vector<SpellPreview> ContentRules::previewSpells(const std::string& id) const {
    TunedPrototype row; row.row=ArenaContentRow(content.find("monster_prototypes",id)); row.spells=ArenaContentStrings(row.row,"spells"); return damagingSpells(row);
}
void ContentRules::applyRecruit(int family,int rank,play::UnitStats& s) const {
    if (family<0 || family>=int(families().size())) return; BudgetStats b; b.hp=b.maxHp=recruitHealth(family,rank,s.hp); b.minimum=s.damageMin; b.maximum=s.damageMax; b.attack=s.toHit; b.defense=s.parry; b.actions=s.actions; b.armor=s.armour;
    recruitStats(family,rank,b); s.hp=float(b.maxHp); s.damageMin=float(b.minimum); s.damageMax=float(b.maximum); s.toHit=float(b.attack); s.parry=float(b.defense); s.actions=float(b.actions); s.armour=b.armor; s.healthRegen=float(b.healthRegen);
    auto tuned=recruitPrototype(family,rank,ArenaContentRow(content.find("monster_prototypes",prototype(family,rank)))); s.spells=tuned.spells; s.hasSpells=!s.spells.empty();
}

namespace {
struct ArenaContentProfile { int bank,level,rolls; double upgrades; };
const ArenaContentProfile ArenaContentProfiles[]={{50,0,2,1},{30,1,2,.85},{40,-1,7,1.5},{20,0,4,1.15}};
const char* ArenaContentStyles[]={"beast","horde","warrior","hunter","mage","spirit"};
int ArenaContentMod(int x,int n) { return (x%n+n)%n; }
}
BotPlanner::BotPlanner(const ContentRules& r):rules(r) {}
int BotPlanner::strategy(int player) const { return ArenaContentMod(player-1,4); }
double BotPlanner::power(int family,int rank) const {
    auto key=std::make_pair(family,rank); auto known=powers.find(key); if (known!=powers.end()) return known->second;
    if (family<0 || family>=int(families().size()) || rank<0 || rank>2) return 0;
    auto id=prototype(family,rank); auto row=rules.recruitPrototype(family,rank,ArenaContentRow(rules.content.find("monster_prototypes",id)));
    auto v=rules.preview(id,family,rank); double mean=(v.minimum+v.maximum)*.5,tier=families()[family].tier;
    double armor=(3+tier*2)*(1+rank*.15),defense=18+tier*3+rank*4;
    int needed=int(std::ceil((defense-v.attack+41)/2)); double hit=(41-std::clamp(needed,0,41))/41.;
    double interval=std::max(.6,Database::number(row.row,"tuning_actions",50)*.055*15/v.actions);
    double rate=std::max(mean*.2,mean-armor)*hit/interval;
    for (auto& spec:row.spells) { auto spell=spells::parse(rules.content.base,spec); if (spells::damageType(spell.code)<0) continue;
        double cast=std::max(.6,Database::number(ArenaContentRow(spell.proto),"actions",45)*.055*15/v.actions);
        rate=std::max(rate,std::max(spell.effect*.2,spell.effect-armor)*rules.spellTargetBudget(spell)/cast); }
    if (family==32) { double blast=std::array<double,3>{60,125,300}[rank]; rate=std::max(rate,std::max(blast*.2,blast-armor)*2/3); }
    double incoming=1; if (v.defense>0) { int roll=int(std::ceil((v.defense-(28+tier*4+rank*8)+41)/2)); incoming=.5+.5*(41-std::clamp(roll,0,41))/41.; }
    double value=std::sqrt(v.hp/incoming*rate)*10*(1+v.armor[6]/70.); if (rules.role(family,rank)!="Melee") value*=1.2;
    powers[key]=value; return value;
}
double BotPlanner::entryPower(const Entry& e) const { return e.family>=0 ? power(e.family,e.rank):1; }
int BotPlanner::reserve(const Run& bot,int player,int round,int hp) const {
    if (hp<=30 || round>=28) return 0; int target=std::min(ArenaContentProfiles[strategy(player)].bank,std::max(0,round-3)*10);
    if (hp<=50) target=std::min(target,10); else if (bot.history.size()>=3) { bool losses=true; for (size_t i=bot.history.size()-3;i<bot.history.size();++i) losses &= bot.history[i].get("winner").integer()!=0; if (losses) target=std::min(target,20); } return target;
}
EvolutionValue BotPlanner::evolutionValue(const Run& bot,int family,int rank,double weakest) const {
    EvolutionValue out; std::vector<const Entry*> owned; for (auto& e:bot.army) if (e.family==family) { if (e.rank==2) return out; owned.push_back(&e); } if (owned.empty()) return out;
    int required=1; for (int target=rank+1;target<3;++target) { required*=evolutionCopies(family,target-1); if (!required) break; int progress=0;
        for (auto e:owned) { if (e->rank<rank || e->rank>=target) continue; int copies=1; for (int r=rank;r<e->rank;++r) copies*=evolutionCopies(family,r); progress+=copies; }
        int missing=std::max(1,required-progress); double gain=std::max(0.,power(family,target)-std::max(weakest,power(family,rank)));
        out.score=std::max(out.score,gain/missing*(missing==1?2.5:.6)); out.completes|=missing==1 && gain>0; } return out;
}
void BotPlanner::step(Run& bot,int player,int round,int hp,BotPlan& plan) const {
    if (plan.done) return; if (++plan.actions>=40) { equip(bot); plan.done=true; return; }
    auto profile=ArenaContentProfiles[strategy(player)]; int bank=reserve(bot,player,round,hp); std::string style=ArenaContentStyles[ArenaContentMod(player-1,6)];
    arrange(bot,style); equip(bot); double weakest=std::numeric_limits<double>::infinity(); for (auto& e:bot.army) if (e.deployed) weakest=std::min(weakest,entryPower(e)); if (!std::isfinite(weakest)) weakest=0;
    bool empty=bot.deployedCount()<bot.capacity(); int best=-1; double bestScore=0;
    for (int i=0;i<int(bot.shop.size());++i) { if (!bot.purchaseError(i).empty()) continue; auto& offer=bot.shop[i]; double value=power(offer.family,offer.rank);
        auto future=evolutionValue(bot,offer.family,offer.rank,weakest); double score=(empty?value:std::max(0.,value-weakest))+future.score*profile.upgrades;
        if (ArenaContentHas(traits(offer.family),style)) score*=1.12; int cost=bot.offerCost(offer);
        if (bot.gold-cost<bank && !empty && !(future.completes && hp<65)) continue; if (score<std::max(6.,weakest*.04)) continue;
        score/=std::sqrt(double(cost)); if (score>bestScore) { best=i; bestScore=score; } }
    for (auto e:bot.army) { if (e.deployed) continue; int peers=0; bool higher=false; for (auto& o:bot.army) if (o.family==e.family) { peers+=o.rank==e.rank; higher|=o.rank>e.rank; }
        double potential=0; for (int r=e.rank+1;r<3;++r) potential=std::max(potential,power(e.family,r));
        if (potential<weakest*1.05 || (peers==1 && !higher && bot.benchCount()>=4 && entryPower(e)<weakest*.65)) { bot.sell(e.uid); bot.discardUndo(); return; } }
    if (best>=0) { bot.buy(best); arrange(bot,style); bot.discardUndo(); return; }
    int desired=std::clamp(3+round/2+profile.level,3,MaxArmy); if (strategy(player)==2) desired=std::clamp(3+round/4,3,round<24?7:9);
    if (bot.capacity()<desired && bot.gold-5>=bank && bot.train().empty()) { bot.discardUndo(); return; }
    int rolls=round>3?profile.rolls:1; if (hp<=30) rolls=12;
    if (plan.rerolls<rolls && bot.gold-bot.refreshCost()>=bank+3 && bot.refresh().empty()) ++plan.rerolls; else plan.done=true; bot.discardUndo();
}
void BotPlanner::shopFor(Run& bot,int player,int round,int hp) const { BotPlan plan; while (!plan.done) step(bot,player,round,hp,plan); }
void BotPlanner::bind(Tournament& t) const { t.botStep=[this](Run& b,int p,int r,int hp,BotPlan& plan){step(b,p,r,hp,plan);}; }
std::optional<Point> BotPlanner::formationPoint(const Run& bot,const std::map<int,FormationBody>& bodies,const std::vector<std::pair<Point,double>>& occupied,const Entry& e,bool ranged,bool compact) const {
    FormationBody body; auto found=bodies.find(e.uid); if (found!=bodies.end()) body=found->second;
    double preferred=ranged?(compact?24.25:22):27, spacing=compact?2.75:4; std::vector<Point> candidates;
    for (double x:{27.,24.25,21.5,29.75,22.,20.5}) for (int lane:{0,-1,1,-2,2,-3,3,-4,4}) candidates.push_back({x,32+lane*spacing});
    for (double x:{20.5,25.,29.5}) for (double y:{20.5,25.,29.5,34.,38.5,43.}) candidates.push_back({x,y});
    std::stable_sort(candidates.begin(),candidates.end(),[preferred](Point a,Point b){double sa=4*std::pow(a.x-preferred,2)+std::pow(a.y-32,2),sb=4*std::pow(b.x-preferred,2)+std::pow(b.y-32,2);return ArenaContentApprox(sa,sb)?a.y<b.y:sa<sb;});
    for (auto p:candidates) { if (!deployContains(p) || p.x<18.5+body.radius || p.x>=45.5-body.radius || p.y<18.5+body.radius || p.y>=45.5-body.radius) continue;
        bool overlap=false; for (auto& o:occupied) if (p.distance(o.first)<std::max(compact?2.5:4.,body.radius+o.second+.25)) { overlap=true; break; }
        if (!overlap && (!cellOpen || cellOpen(bot,p,body.movementClass))) return p; } return {};
}
void BotPlanner::arrange(Run& bot,const std::string& style) const {
    if (bot.stage!="prepare" || bot.preparingBattle) return; std::vector<Entry> remaining=bot.army,chosen; std::set<int> unique; std::map<std::string,int> counts;
    while (int(chosen.size())<bot.capacity() && !remaining.empty()) { size_t best=0; double value=-std::numeric_limits<double>::infinity();
        for (size_t i=0;i<remaining.size();++i) { auto& e=remaining[i]; double score=entryPower(e); if (!unique.count(e.family)) for (auto& key:traits(e.family)) { int count=counts[key]; if (allianceRank(key,count+1)>allianceRank(key,count)) score*=1.18; if (key==style) score*=1.08; }
            if (score>value) { best=i; value=score; } }
        chosen.push_back(remaining[best]); remaining.erase(remaining.begin()+best); auto& e=chosen.back(); if (unique.insert(e.family).second) for (auto& key:traits(e.family)) ++counts[key]; }
    bool compact=allianceRank("spirit",counts["spirit"])>0, guards=allianceRank("warrior",counts["warrior"])>0;
    for (auto& e:chosen) { auto item=itemRule(bot.itemFor(e.uid)); compact|=item && item->effect=="guardian"; }
    std::stable_sort(chosen.begin(),chosen.end(),[&](const Entry& a,const Entry& b){bool af=rules.role(a.family,a.rank)=="Melee",bf=rules.role(b.family,b.rank)=="Melee";if(af!=bf)return af;bool ag=guards&&ArenaContentHas(traits(a.family),std::string("warrior")),bg=guards&&ArenaContentHas(traits(b.family),std::string("warrior"));if(ag!=bg)return ag;return ArenaContentApprox(entryPower(a),entryPower(b))?a.uid<b.uid:entryPower(a)>entryPower(b);});
    auto bodies=formationBodies?formationBodies(bot):std::map<int,FormationBody>{}; std::vector<std::pair<Point,double>> occupied; const auto before=bot.army; for (auto& e:bot.army) e.deployed=false;
    for (auto& e:chosen) { auto point=formationPoint(bot,bodies,occupied,e,rules.role(e.family,e.rank)!="Melee",compact); if (!point) continue; auto actual=bot.unit(e.uid); actual->deployed=true; actual->point=*point; auto found=bodies.find(e.uid); occupied.push_back({*point,found==bodies.end()?2:found->second.radius}); }
    // AUD-ce9da59: units the navigation refused go to reserve; past the saved run's reserve the run could not
    // be read back, so the last formation stays (Godot shares the gap).
    if (bot.benchCount()>savedReserveLimit(std::find(bot.boons.begin(),bot.boons.end(),"reserve")!=bot.boons.end())) bot.army=before;
    bot.reserveSlots();
}
double BotPlanner::itemValue(const std::string& kind,const Entry& e) const {
    ++itemValueCalls; auto gear=itemRule(kind); if (e.family<0 || !gear) return 0; auto role=rules.role(e.family,e.rank); bool melee=role=="Melee",caster=role=="Magic";
    auto proto=rules.recruitPrototype(e.family,e.rank,ArenaContentRow(rules.content.find("monster_prototypes",prototype(e.family,e.rank)))); bool basic=int(Database::number(proto.row,"weapon_type_id"))!=16,hasSpells=!proto.spells.empty(); auto g=[gear](const char* k){return gear->get(k);};
    double weight=g("health")/160*(melee?1.2:.8)+(basic?g("damage")/25*(caster?.35:1.3):0)+g("actions")/15*1.6+g("physical_armor")/12*(melee?.6:.3)+g("elemental_armor")/12*.45+(hasSpells?g("spell")/30*(caster?1.4:.5):0);
    auto effect=gear->effect; if (effect=="fang" && basic) weight+=g("leech")/20*(melee?2:1.3);
    if(effect=="storm"&&basic)weight+=g("storm_damage")/100*g("storm_targets")*(caster?.7:3.2);
    if(effect=="venom"&&basic)weight+=g("healing_reduction")*(caster?.4:.9);
    if(effect=="ward")weight+=g("shield")/120*(melee?.8:.5); if(effect=="guardian")weight+=g("shield")/120*1.2;
    if(effect=="echo"&&hasSpells)weight+=g("echo_damage")/30/g("echo_every")*(caster?2:.5);
    if(effect=="thorn")weight+=g("reflect")/20*(melee?1.6:.3); if(effect=="berserker"&&basic&&!hasSpells)weight+=g("frenzy")/15*2; return weight;
}
void BotPlanner::equip(Run& bot) const {
    if(bot.stage!="prepare"||bot.preparingBattle)return; std::vector<Entry> deployed;for(auto& e:bot.army)if(e.deployed)deployed.push_back(e);
    if(!bot.pendingItems.empty()){int choice=0;double best=-std::numeric_limits<double>::infinity();for(int i=0;i<int(bot.pendingItems.size());++i){double value=0;for(auto&e:deployed)value=std::max(value,itemValue(bot.pendingItems[i],e));if(value>best){best=value;choice=i;}}bot.chooseItem(choice);}
    // AUD-9677d1e: each item and unit pair is scored once; the greedy match then takes the best pair left, in the
    // same item-then-unit order (the first of equal scores wins), as it did when it scored every pair on each pass.
    std::vector<std::pair<int,int>> assignments;
    const auto& items=bot.items;std::vector<std::vector<double>> score(items.size(),std::vector<double>(deployed.size()));
    for(size_t i=0;i<items.size();++i)for(size_t u=0;u<deployed.size();++u)score[i][u]=itemValue(items[i].kind,deployed[u]);
    std::vector<size_t> remaining(items.size()),open(deployed.size());for(size_t i=0;i<remaining.size();++i)remaining[i]=i;for(size_t u=0;u<open.size();++u)open[u]=u;
    while(!remaining.empty()&&!open.empty()){double best=-std::numeric_limits<double>::infinity();size_t bi=0,bu=0;for(size_t i=0;i<remaining.size();++i)for(size_t u=0;u<open.size();++u){double value=score[remaining[i]][open[u]];if(value>best){best=value;bi=i;bu=u;}}if(best<=0)break;assignments.push_back({items[remaining[bi]].uid,deployed[open[bu]].uid});remaining.erase(remaining.begin()+std::ptrdiff_t(bi));open.erase(open.begin()+std::ptrdiff_t(bu));}
    for(auto item:bot.items){int target=0;for(auto a:assignments)if(a.first==item.uid)target=a.second;if(item.unitUid!=target)bot.equipItem(item.uid,0);}for(auto a:assignments)bot.equipItem(a.first,a.second);bot.discardUndo();
}
} // namespace ei::arena
