#include "EIFormats_arena.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <sstream>

namespace ei::arena {
const std::array<int, 10> LevelXp{{0,0,0,0,6,18,36,55,80,110}};
const std::array<int, 5> PoolCopies{{45,30,25,20,10}};
namespace {
const std::vector<Family> ArenaFamilies{
    {"Boars","Melee",1,1,{"boarredf1","boarredf2","boarredf3"},1.25,0.85,1.2,false,false},
    {"Wolves","Melee",1,1,{"wolfgreyf1","wolfgreyf2","wolfgreyf3"},1.03,1.2,0.8,false,false},
    {"Rats","Melee",1,1,{"ratsmallf1","ratgiantf9","ratgiantf11"},1.0,1.32,0.6,false,false},
    {"Bats","Magic",1,1,{"batredm1","batredm3","batredm5"},0.9,1.05,0.7,false,false},
    {"Goblins","Ranged",1,1,{"goblina1","goblina2","goblina3"},1,1.1,1,false,false},
    {"Toads","Magic",1,1,{"toadm2","toadm4","toadm6"},1.12,0.92,0.85,false,false},
    {"Skeletons","Melee",1,1,{"skeletonf2","skeletonf3","skeletonwarriorf7"},1.05,1.05,1.1,false,false},
    {"Tigers","Melee",2,2,{"tigerredf2","tigerredf4","tigerredf6"},0.95,1.15,0.8,false,false},
    {"Spiders","Melee",2,2,{"spiderf10","spiderf13","spiderf15"},1.03,1.12,1,false,false},
    {"Armadillos","Melee",2,2,{"scrabbluef5","scrabgreyf5","scrabmotherpoisonedf6"},1.2,0.9,1.4,false,false},
    {"Lizardmen","Melee",2,2,{"dragonkinbeastmenf3","dragonkingreenf7","dragonkinjunf11"},1,1.05,1,false,false},
    {"Woodsfolk","Ranged",2,2,{"driadgreena7","driadgreena9","driadgreena11"},0.9,1.1,0.75,false,false},
    {"Zombies","Melee",2,2,{"zombiemalef10","zombiemalef12","zombiemalef16"},1.12,1.0,1.1,false,false},
    {"Orc shamans","Magic",3,3,{"orcfemalem3","orcfemalem5","orcfemalem7"},1.05,0.9,0.9,false,false},
    {"Trolls","Melee",3,3,{"trollbluef9","trollbluef11","trollbluef12"},1.15,1.0,1,false,false},
    {"Ogres","Melee",3,3,{"ogregipatf5","ogregipatf7","ogregipatf9"},1.05,1.05,1,false,false},
    {"Harpies","Magic",3,3,{"succubredm9","succubredm10","succubredm11"},0.9,0.96,0.8,false,false},
    {"Hyenas","Melee",3,3,{"hyenaf6","hyenaf6","hyenaf6"},1.08,1.38,0.75,false,false},
    {"Evileyes","Magic",4,4,{"evileyesimplem5","evileyesimplem6","evileyesimplem7"},0.9,1.08,0.8,false,false},
    {"Banshees","Magic",4,4,{"bansheedarkm12","bansheedarkm14","bansheedarkm16"},0.98,1.18,0.85,false,false},
    {"Unicorns","Magic",4,4,{"unicornwhitem15","unicornwhitem15","unicornwhitem15"},1.0,0.95,0.8,false,false},
    {"Wisps","Magic",4,4,{"willowispm1","willowispm3","willowispm5"},0.8,1.1,0.6,false,false},
    {"Elementals","Melee",4,4,{"elementalicef9","elementalicef11","elementalicef15"},1.4,0.85,1.2,false,false},
    {"Dragons","Magic",5,5,{"dragonbrownm16","dragonbrownm16","dragonbrownm16"},1.08,0.96,1,false,false},
    {"Golems","Melee",5,5,{"golemverticalf20","golemverticalf20","golemverticalf20"},1.3,1.1,1.45,false,false},
    {"Horrors","Magic",5,5,{"ancientcursem25","ancientcursem25","ancientcursem25"},1.05,1,0.75,false,false},
    {"Wormheads","Magic",5,5,{"octopuskaniam11","octopuskaniam12","octopuskaniam15"},1.0,1.02,0.8,false,false},
    {"Cyclopes","Ranged",5,5,{"cyclopsa16","cyclopsa18","cyclopsa20"},1.25,1.15,1,false,false},
    {"Orc warriors","Melee",2,2,{"orcmalef3","orcmalef5","orcmalef7"},1.05,1.0,1.05,false,false},
    {"Woodsfolk seers","Magic",3,3,{"driadgreenm7","driadsnowm9","driaddarkm11"},1.0,1.25,0.75,true,false},
    {"Foxes","Melee",1,1,{"arena-lia/fox1","arena-lia/fox2","arena-lia/fox3"},0.88,1.14,0.7,false,true},
    {"Leopards","Melee",2,2,{"arena-lia/leopard1","arena-lia/leopard2","arena-lia/leopard3"},1.0,1.1,0.8,false,true},
    {"Exploding hares","Melee",2,2,{"arena-lia/popper1","arena-lia/popper2","arena-lia/popper3"},0.6,0.15,0.6,false,true},
    {"Undead deer","Magic",3,3,{"arena-lia/deer1","arena-lia/deer2","arena-lia/deer3"},1.02,0.9,0.85,false,true},
    {"Jigran wolves","Melee",3,3,{"arena-lia/jwolf1","arena-lia/jwolf2","arena-lia/jwolf3"},1.08,1.32,0.8,false,true},
    {"Jun lizards","Melee",4,4,{"arena-lia/jun1","arena-lia/jun2","arena-lia/jun3"},1.45,0.86,1.2,false,true},
    {"Undead warriors","Melee",3,3,{"arena-lia/wight1","arena-lia/wight2","arena-lia/wight3"},1.13,0.96,1.1,false,true},
    {"Undead mages","Magic",4,4,{"arena-lia/plague1","arena-lia/plague2","arena-lia/plague3"},0.9,0.72,0.8,false,true},
    {"Orc archers","Ranged",3,3,{"orcfemalea3","orcfemalea5","orcfemalea7"},1.08,1.05,0.9,false,false},
};
const std::array<std::array<int,5>,7> ArenaOdds{{
    {{55,45,0,0,0}},{{55,45,0,0,0}},{{40,40,20,0,0}},{{30,35,27,8,0}},
    {{22,28,28,20,2}},{{15,20,25,30,10}},{{10,15,25,35,15}}
}};
const std::map<int,std::array<std::string,3>> ArenaLegacyForms{
    {0,{"boarredf1","boarredf3","boardarkf6"}},
    {1,{"goblinf1","orcmalef3","orcmalef5"}},
    {2,{"wolfgreyf1","wolfgreyf3","wolfwhitef6"}},
    {3,{"goblina1","goblina3","orcfemalea5"}},
    {4,{"batredm1","batredm3","batlightm7"}},
    {5,{"toadm2","toadm6","toadm6"}},
    {6,{"tigerwhitef6","tigerwhitef10","tigerwhitef10"}},
    {7,{"trollbluef9","trollbluef12","trollbluef12"}},
    {8,{"succubbluem10","succubbluem17","succubbluem17"}},
    {9,{"ogrehadaganf13","ogrehadaganf17","ogrehadaganf17"}},
    {10,{"spiderf10","spiderf15","spiderf15"}},
    {11,{"succubgreym13","succubgreym17","succubgreym20"}},
    {12,{"skeletonf2","skeletonf4","skeletonwarriorf7"}},
    {13,{"willowispm1","willowispm3","willowispm5"}},
    {14,{"tigerredf2","tigerredf4","tigerredf6"}},
    {15,{"bansheelightf2","bansheelightf4","bansheedarkf12"}},
    {16,{"dragonkinbeastmenf3","dragonkingreenf7","dragonkinjunf11"}},
    {17,{"orcfemalem3","orcfemalem5","orcfemalem7"}},
    {18,{"evileyesimplem5","evileyegreenm13","evileyegreenm17"}},
    {19,{"scrabbluef5","scrabmotherpoisonedf6","scrabmotherpoisonedf6"}},
    {20,{"driadgreena7","driadgreena9","driadgreena11"}},
    {21,{"ogregipatf5","ogregipatf7","ogregipatf9"}},
    {22,{"succubredm9","succubredm10","succubredm11"}},
    {23,{"octopuskaniam11","octopuskaniam12","octopuskaniam15"}},
    {24,{"human gipath brigand f1","human gipath brigand f3","human kania gang f8"}},
    {25,{"human gipath brigand a1","human gipath brigand a3","human kania citizen a7"}},
    {26,{"human hadagan students m10","human hadagan guards m14","human hadagan guards m17"}},
    {27,{"zombiemalef10","zombiefemalef14","zombiemalef16"}},
    {28,{"human kania police f10","human hadagan guards f14","human hadagan guards f17"}},
    {29,{"elementalicef9","elementalicef11","elementalicef15"}},
    {30,{"human hadagan peasants a1","human gipath npc wife m3","driaddarkm9"}},
    {31,{"doggreyf6","doggreyf8","dogredf14"}},
    {32,{"driadgreenm7","driaddarkm9","unicornwhitem15"}},
    {33,{"undeadf13","undeadf15","undeadf17"}},
    {34,{"evileyeredm12","evileyeredm14","evileyeredm16"}},
    {35,{"dragongreenm12","dragonbluem14","dragonbrownm16"}},
    {36,{"cyclopsa16","cyclopsa18","cyclopsa20"}},
    {37,{"shadowm13","shadowm17","shadowm20"}},
    {38,{"human hadagan guards a14","human hadagan guards a17","human hadagan guards a20"}},
    {39,{"bansheedarkm12","bansheedarkm14","bansheedarkm16"}},
};
const std::map<int,std::array<std::string,3>> ArenaPreviousForms{
    {3,{"goblina1","orcfemalea5","human mercenary kania archer"}},
    {7,{"driadsnowa7","driadsnowqm9","elementalicef15"}},
    {8,{"batdarkm12","succubgreym13","dragongreenm12"}},
    {13,{"driadgreena7","driadgreenm7","human kania npc sorceress m11"}},
};
const std::vector<std::array<std::string,3>> ArenaExperimentForms{
    {"boarredf1","trollbluef9","golemverticalf20"},
    {"goblinf1","orcmalef5","cyclopsa20"},
    {"wolfgreyf1","tigerwhitef10","unicornwhitem15"},
    {"human hadagan students a10","orcfemalea5","human mercenary kania archer"},
    {"batredm1","succubredm9","dragonbrownm16"},
    {"toadm2","scrabmotherpoisonedf6","elementalearthf8"},
    {"willowispm1","bansheedarkm12","dragonbluem14"},
    {"driadsnowa7","human hadagan students m10","elementalicef15"},
    {"evileyesimplem5","succubgreym13","dragongreenm12"},
    {"hyenaf6","ogrehadaganf17","golemhorizontalf20"},
    {"ratsmallf1","spiderf10","evileyeredm16"},
    {"orcfemalem3","succubbluem10","octopushadaganm17"},
    {"skeletonf2","bansheelightf4","shadowm20"},
    {"driadgreena7","human hadagan citizens a1","human kania npc sorceress m11"},
    {"doggreyf6","human kania hunter f7","human mercenary bodyguard"},
    {"human gipath warlord f2","human kania sorceress bodyguard f9","human mercenary kania paladin"},
    {"dragonkinbeastmenf3","ogregipatf9","trollblackslowf16"},
    {"human gipath brigand a1","human kania ranger f9","human mercenary hadagan rogue"},
    {"human hadagan guards m14","evileyegreenm17","ancientcursem25"},
    {"human gipath brigand f1","human kania gang f9","human mercenary hadagan warrior"},
    {"human kania police f8","human hadagan guards a14","human kania npc captain f14"},
    {"zombiemalef10","undeadf17","elementallavaf12"},
    {"human hadagan peasants a1","human gipath npc wife m3","human mercenary hadagan thief"},
    {"human kania citizen a7","driaddarka7","human mercenary thief"},
    {"human mercenary shaivar","driaddarkm9","human hadagan necromancer m17"},
    {"human gipath brigand deputy f1","human kania police karansul f8","human mercenary warrior"},
    {"human kania woodcutter f8","human kania police f10","human hadagan overseerba f14"},
    {"human kania goldminer f7","human hadagan students f10","human gipath npc expeditor f15"},
    {"human kania gang spear f10","human kania gang f11","human mercenary kania thief"},
    {"human kania police a8","human hadagan overseer f14","human hadagan npc lieutenant f15"},
};
const std::vector<std::vector<std::string>> ArenaWaves{
    {"First tracks","boarredf1"},
    {"The hunting pack","wolfgreyf1","wolfgreyf1"},
    {"Sling ambush","goblinf1","goblina1"},
    {"The old tusk","boarredf3","boarredf1","boarredf1"},
    {"Marsh guardians","goblinf2","goblinf2","toadm2","goblina1"},
    {"The tribal champion","orcmalef3","goblinf2","goblina1","goblina2"},
    {"White tracks","wolfgreyf3","wolfgreyf3","wolfgreyf2","goblina2"},
    {"The bone guard","skeletonf2","skeletonf2","goblina3","toadm2"},
    {"The seer's escort","orcmalef3","orcfemalem3","goblina3"},
    {"Black tusks","boardarkf5","boarredf3","boarredf3","toadm4"},
    {"The ridge hunters","tigerwhitef6","tigerwhitef6","wolfwhitef6","goblina3","goblina3"},
    {"The Ogre's court","ogregipatf9","wolfwhitef6","batlightm7","wolfwhitef6","goblina3"},
    {"The white pack","tigerwhitef8","tigerwhitef8","batlightm8","toadm6","goblina3"},
    {"The war council","trollbluef9","trollbluef9","tigerwhitef6","batlightm8"},
    {"The ancient guard","succubbluem10","tigerwhitef8","tigerwhitef8","batlightm8","wolfwhitef6"},
    {"The last hunt","trollbluef11","tigerwhitef10","batlightm10","orcfemalem7","batlightm8"},
    {"At the gates","spiderf10","spiderf10","trollbluef9","succubbluem10","wolfwhitef6"},
    {"The lord of the ruins","trollbluef12","tigerwhitef10","tigerwhitef10","succubbluem11","octopuskaniam12","goblina3"},
    {"Tracks in the snow","ogrehadaganf13","tigerwhitef10","batlightm10","trollbluef9","batlightm8","tigerwhitef8"},
    {"The frozen pass","spiderf13","spiderf13","succubbluem11","batlightm10","tigerwhitef10","trollbluef9"},
    {"Stone wings","ogrehadaganf13","spiderf14","succubgreym13","trollbluef9","spiderf10","batlightm10"},
    {"The silk road","spiderf13","spiderf13","tigerwhitef10","batlightm10","ogrehadaganf13","succubgreym13"},
    {"Desert raiders","ogrehadaganf13","spiderf13","succubgreym13","trollbluef12","spiderf13","succubgreym13"},
    {"The winter council","trollbluef12","ogrehadaganf13","succubbluem11","octopushadaganm13","spiderf14","succubbluem17"},
    {"Giants at dusk","ogrehadaganf15","ogrehadaganf15","spiderf14","succubgreym13","spiderf15","succubgreym15","tigerwhitef10"},
    {"The hollow voices","bansheedarkf14","bansheedarkf14","spiderf15","succubgreym15","trollbluef12","succubbluem17","tigerwhitef10"},
    {"The high priest","ogrehadaganf17","trollbluef12","succubgreym15","spiderf15","octopushadaganm15","ogrehadaganf15","succubgreym17"},
    {"Ash and ice","ogrehadaganf15","ogrehadaganf15","bansheedarkf16","succubgreym17","spiderf15","ogrehadaganf15","batlightm10"},
    {"The last watch","ogrehadaganf17","ogrehadaganf17","spiderf15","spiderf15","succubgreym15","octopushadaganm17","succubbluem17","tigerwhitef10"},
    {"The siege of winter","ogrehadaganf17","ogrehadaganf17","trollbluef12","succubgreym17","succubgreym17","bansheedarkf16","succubgreym20","octopushadaganm17"},
};
const std::vector<std::pair<std::string,int>> ArenaItems{
    {"vitality",1},
    {"blade",1},
    {"haste",1},
    {"mail",1},
    {"prism",1},
    {"focus",1},
    {"fang",1},
    {"venom",1},
    {"greatblade",2},
    {"ironheart",2},
    {"quicksilver",2},
    {"runemail",2},
    {"opal",2},
    {"staff",2},
    {"ward",2},
    {"thorn",2},
    {"warhammer",3},
    {"bulwark",3},
    {"sage",3},
    {"windrunner",3},
    {"storm",3},
    {"guardian",3},
    {"echo",3},
    {"berserker",3},
    {"bloodblade",4},
    {"stormheart",4},
    {"plague",4},
    {"aegis",4},
    {"mirror",4},
    {"archmage",4},
    {"titan",4},
    {"duelist",4},
    {"sunblade",5},
    {"worldheart",5},
    {"crown",5},
    {"starweave",5},
    {"bloodmoon",5},
    {"thunderbolt",5},
    {"covenant",5},
    {"chronicle",5},
};
bool ArenaNumber(const Value& v, double low, double high) {
    return v.isNumber() && std::isfinite(v.number()) && v.number() >= low && v.number() <= high;
}
bool ArenaInteger(const Value& v, int64_t low, int64_t high) {
    return ArenaNumber(v, double(low), double(high)) && std::floor(v.number()) == v.number();
}
bool ArenaSigned(const Value& v, int64_t& out) {
    if (!v.isString()) return false;
    const auto s = v.text();
    if (s.empty()) return false;
    size_t first = s[0] == '-' || s[0] == '+' ? 1 : 0;
    if (first == s.size() || s.find_first_not_of("0123456789", first) != std::string::npos) return false;
    try { size_t end = 0; out = std::stoll(s, &end); return end == s.size(); }
    catch (...) { return false; }
}
template<class T> bool ArenaHas(const std::vector<T>& a, const T& x) { return std::find(a.begin(), a.end(), x) != a.end(); }
template<class T> void ArenaErase(std::vector<T>& a, const T& x) { auto it = std::find(a.begin(), a.end(), x); if (it != a.end()) a.erase(it); }
template<class T> void ArenaShuffle(std::vector<T>& values, shops::Pcg& rng) {
    for (int i = int(values.size()) - 1; i > 0; --i) std::swap(values[i], values[rng.range(0, i)]);
}
Value ArenaPoint(Point p) { return Value::Array{p.x, p.y}; }
Value ArenaEntry(const Entry& e) {
    Value out = e.extra;
    out["uid"] = e.uid; out["family"] = e.family; out["rank"] = e.rank;
    out["prototype"] = e.prototype; out["investment"] = e.investment;
    out["deployed"] = e.deployed; out["point"] = ArenaPoint(e.point);
    if (e.benchSlot) out["bench_slot"] = *e.benchSlot; else out.object().erase("bench_slot");
    if (!e.item.empty()) out["item"] = e.item; else out.object().erase("item");
    return out;
}
Value ArenaOffer(const Offer& o) {
    Value out = o.extra;
    out["family"] = o.family; out["locked"] = o.locked;
    if (o.hasRank) out["rank"] = o.rank; else out.object().erase("rank");
    return out;
}
Value ArenaItem(const Item& i) { Value out=i.extra; out["uid"]=i.uid; out["kind"]=i.kind; out["unit_uid"]=i.unitUid; return out; }
Value ArenaStrings(const std::vector<std::string>& values) { Value::Array out; for (auto& v : values) out.emplace_back(v); return out; }
Value ArenaInts(const std::vector<int>& values) { Value::Array out; for (int v : values) out.emplace_back(v); return out; }
Value ArenaResult(int wave, int winner, double seconds, std::array<double,2> damage) {
    return Value::Object{{"wave",wave},{"winner",winner},{"seconds",seconds},{"damage",Value::Array{damage[0],damage[1]}},{"gold",0}};
}
std::vector<std::string> ArenaStringVector(const Value& v) {
    std::vector<std::string> out; if (v.isArray()) for (auto& e : v.array()) out.push_back(e.text()); return out;
}
std::string ArenaLower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 'a'-'A'; return s; }
} // namespace

bool Value::isNumber() const { return std::holds_alternative<int64_t>(data) || std::holds_alternative<double>(data); }
bool Value::empty() const {
    if (isObject()) return object().empty(); if (isArray()) return array().empty();
    if (isString()) return text().empty(); return std::holds_alternative<std::monostate>(data);
}
double Value::number(double fallback) const {
    if (auto p = std::get_if<int64_t>(&data)) return double(*p);
    if (auto p = std::get_if<double>(&data)) return *p;
    return fallback;
}
int64_t Value::integer(int64_t fallback) const {
    if (auto p = std::get_if<int64_t>(&data)) return *p;
    if (auto p = std::get_if<double>(&data); p && std::isfinite(*p) && *p >= double(INT64_MIN) && *p < double(INT64_MAX)) return int64_t(*p);
    return fallback;
}
std::string Value::text(const std::string& fallback) const { auto p = std::get_if<std::string>(&data); return p ? *p : fallback; }
bool Value::boolean(bool fallback) const { auto p = std::get_if<bool>(&data); return p ? *p : fallback; }
const Value& Value::get(const std::string& key) const {
    static const Value ArenaNull;
    if (auto p = std::get_if<Object>(&data)) { auto it = p->find(key); if (it != p->end()) return it->second; }
    return ArenaNull;
}
bool Value::has(const std::string& key) const { auto p = std::get_if<Object>(&data); return p && p->count(key); }
Value& Value::operator[](const std::string& key) { if (!isObject()) data = Object{}; return object()[key]; }
bool Value::operator==(const Value& other) const {
    if (isNumber() && other.isNumber()) {
        if (auto a = std::get_if<int64_t>(&data)) if (auto b = std::get_if<int64_t>(&other.data)) return *a == *b;
        return number() == other.number();
    }
    return data == other.data;
}

const std::vector<Family>& families() { return ArenaFamilies; }
const std::array<int,5>& shopOdds(int level) { return ArenaOdds[std::clamp(level,3,9)-3]; }
std::vector<int> activeFamilies(bool expansion) {
    std::vector<int> out; for (int i=0;i<=28;++i) out.push_back(i); out.push_back(38);
    if (expansion) for (int i=30;i<=37;++i) out.push_back(i); return out;
}
std::vector<int> recruitPool(int level, bool expansion) {
    auto out = activeFamilies(expansion); const auto& odds = shopOdds(level);
    out.erase(std::remove_if(out.begin(),out.end(),[&](int f){return odds[ArenaFamilies[f].tier-1] == 0;}),out.end()); return out;
}
std::string prototype(int family, int rank) {
    return family >= 0 && family < int(ArenaFamilies.size()) && rank >= 0 && rank < 3 ? ArenaFamilies[family].forms[rank] : "";
}
int evolutionCopies(int family, int rank) { return prototype(family,rank+1).empty() || rank < 0 ? 0 : families()[family].copies[rank]; }
int rankCopies(int family, int rank) { int n=1; for (int i=0;i<rank;++i) n*=evolutionCopies(family,i); return n; }
int poolSize(int family) { return family >= 0 && family < int(ArenaFamilies.size()) ? PoolCopies[ArenaFamilies[family].tier-1] : 0; }
int playerDamage(int family, int rank, bool echo) { return echo || family<0 || family>=int(ArenaFamilies.size()) || rank<0 || rank>2 ? 0 : 1+(ArenaFamilies[family].tier+2*rank)/3; }
int levelForXp(int xp) { int level=3; while (level<MaxArmy && xp>=LevelXp[level+1]) ++level; return level; }
double preparationSeconds(int challenge) { return std::array<double,3>{60,45,30}[std::clamp(challenge,0,2)]; }
double starHealth(int family, int rank) { return std::array<double,3>{1,2.1,5}[std::clamp(rank,0,2)]*(rank==2 && family==6 ? 1.08 : rank==2 && family==22 ? .92 : 1); }
double starDamage(int family, int rank) { return std::array<double,3>{1,1.75,4}[std::clamp(rank,0,2)]*(rank==2 && family==27 ? 1.12 : rank==2 && family==23 ? .92 : 1); }
int savedFamilyCount(int version) { return version<11 ? 40 : version<13 ? 30 : version==13 ? 28 : version<16 ? 30 : version==16 ? 38 : 39; }
std::string savedPrototype(int version, int family, int rank) {
    if (rank<0 || rank>2 || family<0 || family>=savedFamilyCount(version)) return "";
    if (version<11) return ArenaLegacyForms.at(family)[rank];
    if (version==11 && ArenaPreviousForms.count(family)) return ArenaPreviousForms.at(family)[rank];
    return version<13 ? ArenaExperimentForms[family][rank] : prototype(family,rank);
}
Content databaseContent(const Database& db, bool expansionMounted) {
    return {[&db](const std::string& id) {
        Prototype p; const DbRow* row=db.find("monster_prototypes",id); if (!row) return p;
        p.exists=true; p.attackRange=Database::number(*row,"attack_range"); p.baseLevel=Database::number(*row,"base_level");
        auto s=row->find("spells"); p.hasSpells=s!=row->end() && (!s->second.strings.empty() || (s->second.kind==DbValue::Kind::String && !s->second.s.empty()));
        int type=int(Database::number(*row,"weapon_type_id",-1));
        if (type==8) { const auto spec=gear::itemId(Database::text(*row,"weapon")).first; if (const auto* w=db.find("weapons",spec)) type=int(Database::number(*w,"type_id",-1)); }
        p.bow=type==5 || type==6; return p;
    },expansionMounted};
}
int migratedFamily(const std::string& id, const Content& content, int fallback) {
    const auto key=ArenaLower(id);
    const std::vector<std::pair<std::string,int>> prefixes{{"boar",0},{"wolf",1},{"dog",1},{"rat",2},{"bat",3},{"goblin",4},{"toad",5},{"skeleton",6},{"tiger",7},{"spider",8},{"scrab",9},{"dragonkin",10},{"driad",11},{"zombie",12},{"undead",12},{"orc",13},{"troll",14},{"ogre",15},{"succub",16},{"hyena",17},{"evileye",18},{"banshee",19},{"unicorn",20},{"willowisp",21},{"elemental",22},{"dragon",23},{"golem",24},{"ancientcurse",25},{"shadow",25},{"octopus",26},{"cyclops",27}};
    for (auto& p:prefixes) if (key.rfind(p.first,0)==0) return p.second;
    if (key.rfind("human",0)==0) { auto p=content.lookup(key); return p.hasSpells ? 13 : p.bow ? 11 : 10; }
    return std::clamp(fallback,0,int(ArenaFamilies.size())-1);
}
std::string completionKey(const Run& run) {
    return run.stage + ":" + std::to_string(run.runSeed) + ":" + std::to_string(run.challenge) + ":" + std::to_string(run.wave) + ":" +
        std::to_string(run.history.size());
}

Value settleProfile(Value profile, const Run& run) {
    const bool won = run.stage == "won";
    const int best = won || run.lastResult.get("winner").integer(-1) == 0 ? run.wave : run.wave - 1;
    profile["best_wave"] = std::max<int64_t>(profile.get("best_wave").integer(), best);
    if (won) {
        const std::string key = completionKey(run);
        if (profile.get("settled").text() != key) {
            profile["wins"] = std::min<int64_t>(2147483647, profile.get("wins").integer() + 1);
            profile["challenge"] = std::min<int64_t>(2, std::max<int64_t>(profile.get("challenge").integer(), run.challenge + 1));
            profile["settled"] = key;
        }
    }
    return profile;
}

std::string validCommander(const std::string& value, bool expansion) {
    std::string id=value;
    if (id=="hero:hadagan") id="hero"; else if (id=="lia_hero:armored") id="lia_hero:unmasked"; else if (id=="lia_merc2:armored") id="lia_merc2";
    const auto who=id.substr(0,id.find(':'));
    const std::vector<std::string> base{"hero","merc1","merc2","merc3","merc4","merc5","merc6","merc7","merc8","merc9","nalo"};
    const std::vector<std::string> extra{"lia_hero","lia_merc2","lia_merc8","lia_merc10","lia_merc7"};
    if (!ArenaHas(base,who) && !(expansion && ArenaHas(extra,who))) return "hero";
    if (id==who || (who=="hero" && id=="hero:jun") || (who=="lia_hero" && (id=="lia_hero:unmasked" || id=="lia_hero:wrapped"))) return id;
    return who;
}
std::vector<std::string> opponentCommanders(const std::string& chosen, bool expansion) {
    std::vector<std::string> out=expansion ? std::vector<std::string>{"lia_hero","lia_merc2","lia_merc8","lia_merc10","lia_merc7"} : std::vector<std::string>{};
    for (auto* id:{"hero","merc1","merc2","merc3","merc4","merc5","merc6","merc7","merc8","merc9","nalo"}) out.emplace_back(id);
    const auto who=validCommander(chosen).substr(0,validCommander(chosen).find(':')); ArenaErase(out,who); out.resize(8); return out;
}
bool itemRewardRound(int n) { return n==3 || (n>=5 && n%5==0); }
int itemOfferTier(int n) { return std::clamp(n/5+1,1,5); }
bool validItem(const std::string& kind) { for (auto& item:ArenaItems) if (item.first==kind) return true; return false; }
std::vector<std::string> itemOffers(int64_t seed, int completedRound, int poolVersion) {
    std::vector<std::string> choices;
    if (poolVersion==1) choices={"fang","storm","venom","ward","guardian","echo","thorn","berserker"};
    else for (auto& item:ArenaItems) if (item.second==itemOfferTier(completedRound)) choices.push_back(item.first);
    shops::Pcg random(uint64_t(seed)*15485863ull+uint64_t(completedRound)*32452843ull+49979687ull); ArenaShuffle(choices,random); choices.resize(3); return choices;
}
double Point::distance(const Point& p) const { return std::hypot(x-p.x,y-p.y); }
bool Point::finite() const { return std::isfinite(x) && std::isfinite(y); }
bool deployContains(Point p) { return p.finite() && p.x>=20 && p.y>=20 && p.x<30.5 && p.y<44; }
Value Income::value() const { return Value::Object{{"base",base},{"victory",victory},{"interest",interest},{"streak",streak},{"total",total()}}; }
std::vector<Placement> enemies(int wave, int64_t seed, const Content& content, int challenge) {
    // arena_tournament_run.gd creeps: ArenaRules.enemies(mini(wave, WAVE_COUNT), run_seed). The capped wave decides the
    // roster and the lane mirroring alike; AUD-713b068: past round 30 the mirroring followed the real round, so an odd
    // late round put seven of eight creeps on the other side of the centreline.
    wave=std::clamp(wave,1,30);
    auto ids=ArenaWaves[wave-1]; ids.erase(ids.begin());
    if (challenge>0 && wave>=3) ids.push_back(wave>=25 ? "ogrehadaganf17" : wave>=19 ? "trollbluef12" : wave>12 ? "tigerwhitef10" : wave>6 ? "orcmalef5" : "goblinf2");
    if (challenge>1 && wave>=6) ids.push_back(wave>=25 ? "succubgreym17" : wave>=19 ? "succubbluem17" : wave>12 ? "batlightm10" : wave>9 ? "toadm6" : "goblina3");
    if (challenge<2 && wave>=6 && (challenge==1 || wave<19)) ids.push_back(wave>=25 ? "ogrehadaganf15" : wave>=19 ? "trollbluef12" : wave>=15 ? "tigerwhitef10" : wave>=11 ? "wolfwhitef6" : wave>=9 ? "orcmalef5" : "goblinf2");
    int front=0,back=0,flip=(seed+wave)%2 ? -1 : 1; std::vector<Placement> out;
    for (auto& id:ids) { bool ranged=content.lookup(id).ranged(); int i=ranged ? back++ : front++; double lane=std::array<double,5>{0,-4,4,-8,8}[i%5]+(i>=5 ? 2 : 0); out.push_back({id,"",1,-1,0,0,{(ranged ? 40.5 : 36.5)+(i>=5 ? 3 : 0),32+flip*lane}}); } return out;
}
std::vector<Placement> formationFor(const std::vector<Entry>& army, int team) {
    std::vector<Placement> out; for (auto& e:army) if (e.deployed) out.push_back({e.prototype,e.item,team,e.family,e.rank,e.uid,{team==1 ? 64-e.point.x : e.point.x,e.point.y}}); return out;
}

Run::Run(Content data) : content(std::move(data)) {
    if (!content.lookup) throw std::invalid_argument("Arena state requires an original-prototype content adapter");
}
void Run::begin(int64_t seed, int chosenStarter, int difficulty) {
    preparingBattle=false; runSeed=std::max<int64_t>(1,seed); starter=std::clamp(chosenStarter,0,2); challenge=std::clamp(difficulty,0,2);
    wave=1; waveLimit=roundLimit(); gold=OpeningGold; lives=lifeLimit(); stage="prepare"; nextUid=1;
    army.clear(); shop.clear(); boons.clear(); rewards.clear(); history.clear(); undoStates.clear();
    items.clear(); pendingItems.clear(); nextItemUid=1; itemRewardRound=0; itemOfferVersion=2;
    lastResult=Value::Object{}; freeRefresh=false; training=0; battleSavings=0; preparationLeft=preparationSeconds(challenge); lastEvolutions.clear();
    rng.reseed(uint64_t(runSeed)); auto pool=recruitPool(capacity(),expansion); ArenaShuffle(pool,rng);
    auto opening=pool; while (opening.size()<6) opening.push_back(pool[rng.range(0,int(pool.size())-1)]);
    for (bool melee:{true,false}) {
        bool found=false; for (int i=0;i<6;++i) if ((families()[opening[i]].role=="Melee")==melee) found=true;
        if (!found) for (int f:pool) if ((families()[f].role=="Melee")==melee) { opening[5]=f; break; }
    }
    for (int i=0;i<6;++i) shop.push_back({opening[i],0,false,true,{}}); touch();
}
int Run::experience() const { return std::min(MaxTraining,wave-1+training); }
int Run::capacity() const { return levelForXp(experience()); }
int Run::levelProgress() const { return experience()-LevelXp[capacity()]; }
int Run::levelNeeded() const { return capacity()==MaxArmy ? 0 : LevelXp[capacity()+1]-LevelXp[capacity()]; }
std::string Run::train() {
    if (!canShop()) return "Finish the current encounter first.";
    if (experience()>=MaxTraining) return "Your army is at full strength.";
    auto error=spendingError(5); if (!error.empty()) return error;
    checkpoint(); gold-=5; training+=std::min(5,MaxTraining-experience()); touch(); return "";
}
int Run::winStreak() const { int n=0; for (auto it=history.rbegin();it!=history.rend() && it->get("winner").integer()==0;++it) ++n; return n; }
Income Run::incomePreview(int savings,bool won) const {
    int bank=savings<0 ? gold : savings, streak=winStreak()+1;
    return {5,won ? 1 : 0,std::min(5,std::max(0,bank)/10),won ? (streak>=6 ? 2 : streak>=3 ? 1 : 0) : 0};
}
int Run::benchLimit() const { return ArenaHas(boons,std::string("reserve")) ? 11 : 8; }
int Run::deployedCount() const { return int(std::count_if(army.begin(),army.end(),[](const Entry& e){return e.deployed;})); }
int Run::benchCount() const { return int(army.size())-deployedCount(); }
Entry* Run::unit(int uid) { for (auto& e:army) if (e.uid==uid) return &e; return nullptr; }
const Entry* Run::unit(int uid) const { for (auto& e:army) if (e.uid==uid) return &e; return nullptr; }
std::vector<int> Run::reserveSlots() {
    std::vector<int> slots(std::max(benchLimit(),benchCount()),0), unplaced;
    for (auto& e:army) if (!e.deployed) {
        int slot=e.benchSlot.value_or(-1);
        if (slot>=0 && slot<int(slots.size()) && slots[slot]==0) slots[slot]=e.uid; else unplaced.push_back(e.uid);
    }
    for (int uid:unplaced) for (int i=0;i<int(slots.size());++i) if (slots[i]==0) { unit(uid)->benchSlot=i; slots[i]=uid; break; }
    return slots;
}
int Run::recruit(int family,int rank,int investment,const std::string& special) {
    Entry e; e.uid=nextUid++; e.family=family; e.rank=rank; e.investment=investment; e.prototype=special.empty() ? prototype(family,rank) : special; army.push_back(e); return e.uid;
}
bool Run::shopCompletesUpgrade(int index) const {
    if (index<0 || index>=int(shop.size()) || shop[index].family<0) return false;
    const auto o=shop[index]; const int needed=evolutionCopies(o.family,o.rank); if (!needed) return false;
    int n=0; for (auto& e:army) if (e.family==o.family && e.rank==o.rank) ++n; for (auto& e:shop) if (e.family==o.family && e.rank==o.rank) ++n; return n>=needed;
}
int Run::refreshCost() const { return freeRefresh ? 0 : ArenaHas(boons,std::string("merchant")) ? 1 : 2; }
std::string Run::spendingError(int cost) const {
    if (gold<cost) return "Not enough gold.";
    return army.empty() && gold-cost<1 ? "Recruit a creature before spending the rest of your gold." : "";
}
int Run::offerCost(const Offer& offer) const { return families().at(offer.family).cost*rankCopies(offer.family,offer.rank); }
std::string Run::purchaseError(int index) const {
    if (!canShop()) return "Finish the current encounter first.";
    if (index<0 || index>=int(shop.size()) || shop[index].family<0) return "This offer has already been recruited.";
    const auto& o=shop[index]; if (!ArenaHas(activeFamilies(expansion),o.family)) return "Retired from recruitment";
    if (gold<offerCost(o)) return "Not enough gold.";
    int matching=0; for (auto& e:army) if (e.family==o.family && e.rank==o.rank) ++matching;
    int needed=evolutionCopies(o.family,o.rank);
    return benchCount()>=benchLimit() && (!needed || matching+1<needed) && !recruitPoint(o.family) ? "Reserves full. Deploy or sell a creature first." : "";
}
std::string Run::buy(int index) {
    auto error=purchaseError(index); if (!error.empty()) return error;
    auto offer=shop[index]; int cost=offerCost(offer); checkpoint(); gold-=cost;
    int uid=recruit(offer.family,offer.rank,cost); shop[index]=Offer{}; combineReady();
    if (unit(uid)) autoDeploy(uid); else for (int evolved:lastEvolutions) if (unit(evolved)) autoDeploy(evolved);
    touch(); return "";
}
std::optional<Point> Run::recruitPoint(int family) const {
    if (stage!="prepare" || deployedCount()>=capacity()) return std::nullopt;
    bool ranged=content.lookup(prototype(family,0)).ranged();
    for (double x:(ranged ? std::array<double,3>{22,25,28} : std::array<double,3>{28,25,22})) for (double y:{32.,28.,36.,24.,40.,21.,43.}) {
        Point p{x,y}; bool blocked=false; for (auto& e:army) if (e.deployed && p.distance(e.point)<DeploySpacing) { blocked=true; break; }
        if (!blocked && (!deploymentCheck || deploymentCheck(p))) return p;
    }
    return std::nullopt;
}
void Run::autoDeploy(int uid) { auto* e=unit(uid); if (!e || e->deployed) return; auto p=recruitPoint(e->family); if (p) { e->deployed=true; e->point=*p; } }
void Run::combineReady() {
    lastEvolutions.clear(); if (!canShop()) return;
    for (int f=0;f<int(families().size());++f) for (int rank=0;rank<2;++rank) {
        int needed=evolutionCopies(f,rank); if (!needed) continue;
        for (;;) {
            std::vector<int> matching; for (auto& e:army) if (e.family==f && e.rank==rank) matching.push_back(e.uid);
            if (int(matching.size())<needed) break;
            int kept=matching[0]; for (int uid:matching) if (unit(uid)->deployed) { kept=uid; break; }
            merge(kept); lastEvolutions.push_back(kept);
        }
    }
}
std::string Run::refresh() {
    if (!canShop()) return "Finish the current encounter first.";
    if (std::all_of(shop.begin(),shop.end(),[](const Offer& o){return o.locked;})) return "Unlock an offer before refreshing.";
    auto error=spendingError(refreshCost()); if (!error.empty()) return error;
    gold-=refreshCost(); freeRefresh=false; undoStates.clear(); rollShop(true); touch(); return "";
}
void Run::lockOffer(int index) { if (!canShop() || index<0 || index>=int(shop.size()) || shop[index].family<0) return; shop[index].locked=!shop[index].locked; touch(); }
void Run::rollShop(bool keepLock) {
    auto old=shop; int slots=ArenaHas(boons,std::string("scout")) ? 6 : 5;
    if (keepLock) for (int i=slots;i<int(old.size());++i) if (old[i].locked) slots=i+1;
    shop.clear(); std::vector<int> open;
    for (int i=0;i<slots;++i) { if (keepLock && i<int(old.size()) && old[i].locked && old[i].family>=0) shop.push_back(old[i]); else { shop.emplace_back(); open.push_back(i); } }
    auto left=poolLeft(); const auto& odds=shopOdds(capacity());
    for (int i:open) {
        int roll=rng.range(0,99),tier=1; for (int weight:odds) { if (roll<weight) break; roll-=weight; ++tier; }
        int f=draw(tier,left); if (f<0) continue; shop[i]={f,0,false,true,{}}; if (left.count(f)) --left[f];
    }
    bool affordable=false; for (auto& o:shop) if (o.family>=0 && offerCost(o)<=1) affordable=true;
    if (army.empty() && !affordable) for (int i=0;i<int(shop.size());++i) if (!shop[i].locked) {
        std::vector<int> candidates; for (int f:recruitPool(capacity(),expansion)) if (families()[f].cost<=1 && (left.empty() || left[f]>0 || f==shop[i].family)) candidates.push_back(f);
        if (candidates.empty()) break; shop[i]={candidates[rng.range(0,int(candidates.size())-1)],0,false,true,{}}; break;
    }
}
int Run::draw(int tier,const std::map<int,int>& left) {
    auto active=activeFamilies(expansion);
    if (left.empty()) { std::vector<int> candidates; for (int f:active) if (families()[f].tier==tier) candidates.push_back(f); return candidates.at(rng.range(0,int(candidates.size())-1)); }
    std::vector<int> order; for (int t=tier;t>0;--t) order.push_back(t); for (int t=tier+1;t<=5;++t) order.push_back(t);
    for (int t:order) { int total=0; for (int f:active) if (families()[f].tier==t) total+=std::max(0,left.at(f)); if (!total) continue;
        int ticket=rng.range(0,total-1); for (int f:active) if (families()[f].tier==t) { ticket-=std::max(0,left.at(f)); if (ticket<0) return f; }
    } return -1;
}
std::map<int,int> Run::poolLeft() const {
    if (!poolOwner) return {};
    if (!poolOwner->shownPool.empty()) return poolOwner->shownPool;  // a seat's view: the host's count (CL-583)
    std::map<int,int> left; for (int f:activeFamilies(expansion)) left[f]=poolSize(f);
    for (const Run* c:poolOwner->poolHolders()) { for (auto& e:c->army) if (left.count(e.family)) left[e.family]-=rankCopies(e.family,e.rank); for (auto& o:c->shop) if (left.count(o.family)) left[o.family]-=rankCopies(o.family,o.rank); } return left;
}
std::string Run::spacingError(int uid,Point p) const { for (auto& e:army) if (e.uid!=uid && e.deployed && p.distance(e.point)<DeploySpacing) return "Leave more space between creatures."; return ""; }
std::string Run::deploy(int uid,Point p) {
    if (preparingBattle) return "Finish the current encounter first.";
    if (stage!="prepare") return "Arrange your army between battles.";
    auto* e=unit(uid); if (!e) return "Choose a creature from your army.";
    if (!deployContains(p)) return "Deploy inside the blue half of the battlefield.";
    if (!e->deployed && deployedCount()>=capacity()) return "Army full. Upgrade your company or withdraw a creature.";
    auto error=spacingError(uid,p); if (!error.empty()) return error;
    checkpoint(); e->deployed=true; e->point=p; touch(); return "";
}
std::string Run::bench(int uid,int slot) {
    if (!canShop()) return "Finish the current encounter first.";
    auto* e=unit(uid); if (!e) return "Choose a creature from your army.";
    if (!e->deployed) {
        auto slots=reserveSlots(); if (slot==-1 || slot==e->benchSlot.value_or(-1)) return "";
        if (slot<0 || slot>=benchLimit()) return "Choose a reserve slot.";
        checkpoint(); if (slots[slot]) unit(slots[slot])->benchSlot=e->benchSlot; e->benchSlot=slot; touch(); return "";
    }
    if (stage!="prepare") return "Arrange your army between battles.";
    if (benchCount()>=benchLimit()) return "Bench full. Deploy, evolve or sell a creature first.";
    auto slots=reserveSlots(); if (slot<0) for (int i=0;i<int(slots.size());++i) if (!slots[i]) { slot=i; break; }
    if (slot<0 || slot>=benchLimit() || slots[slot]) return "Choose an empty reserve slot.";
    checkpoint(); e->deployed=false; e->benchSlot=slot; touch(); return "";
}
std::string Run::swapFromBench(int uid,int deployedUid) {
    if (stage!="prepare") return "Arrange your army between battles.";
    auto* in=unit(uid); auto* out=unit(deployedUid);
    if (!in || !out || in->deployed || !out->deployed) return "Select a reserve, then click one of your deployed creatures to swap them.";
    reserveSlots(); checkpoint(); out->benchSlot=in->benchSlot; in->deployed=true; in->point=out->point; out->deployed=false; touch(); return "";
}
std::string Run::sell(int uid) {
    if (!canShop()) return "Finish the current encounter first.";
    auto* e=unit(uid); if (!e) return "Choose a creature from your army.";
    if (stage!="prepare" && e->deployed) return "Only reserves can be sold during battle.";
    checkpoint(); gold+=saleValue(*e); returnItem(uid); army.erase(std::remove_if(army.begin(),army.end(),[&](const Entry& a){return a.uid==uid;}),army.end()); touch(); return "";
}
int Run::saleValue(const Entry& e) const { return e.family<0 ? e.investment/3 : e.rank==0 ? e.investment : std::min(families()[e.family].cost*rankCopies(e.family,e.rank),e.investment*2/3); }
std::vector<int> Run::copies(int uid) const { std::vector<int> out; auto* e=unit(uid); if (e && e->family>=0) for (auto& o:army) if (o.family==e->family && o.rank==e->rank) out.push_back(o.uid); return out; }
std::string Run::evolutionError(int uid) const {
    if (stage!="prepare" || preparingBattle) return "Evolve between battles.";
    auto* e=unit(uid); if (!e) return "Choose a creature from your army.";
    int needed=evolutionCopies(e->family,e->rank); if (!needed) return "This creature has reached its final form.";
    return int(copies(uid).size())<needed ? "Collect "+std::to_string(needed)+" copies of this form to evolve." : "";
}
std::string Run::evolve(int uid) { auto error=evolutionError(uid); if (!error.empty()) return error; checkpoint(); merge(uid); touch(); return ""; }
void Run::merge(int uid) {
    auto* kept=unit(uid); if (!kept) return; int needed=evolutionCopies(kept->family,kept->rank),investment=kept->investment,consumed=0;
    for (int other:copies(uid)) if (other!=uid) { investment+=unit(other)->investment; returnItem(other); army.erase(std::remove_if(army.begin(),army.end(),[&](const Entry& e){return e.uid==other;}),army.end()); if (++consumed==needed-1) break; }
    kept=unit(uid); kept->investment=investment; ++kept->rank; kept->prototype=prototype(kept->family,kept->rank);
}
bool Run::elapsePreparation(double seconds) { if (stage!="prepare") return false; preparationLeft=std::max(0.,preparationLeft-std::max(0.,seconds)); return preparationLeft<=0; }
bool Run::elapseStage(double seconds, float& resultLeft) {
    if (stage=="prepare") return elapsePreparation(seconds);
    if (stage!="result") return false;
    resultLeft=std::max(0.f,resultLeft-float(std::max(0.,seconds)));
    return resultLeft<=0;
}
std::string Run::startBattle(bool timedOut) {
    if (stage!="prepare") return "Finish the current encounter first.";
    if (deployedCount()==0 && !(timedOut && preparationLeft<=0)) return "Deploy at least one creature before starting.";
    settleItemChoice(); battleSavings=gold; stage="fight"; undoStates.clear(); touch(); return "";
}
void Run::arrangeForStart() { if (deployedCount()==0 && !army.empty()) arrange(); }
void Run::arrange() {
    if (stage!="prepare" || preparingBattle) return; checkpoint(); std::vector<int> order; for (auto& e:army) order.push_back(e.uid);
    std::stable_sort(order.begin(),order.end(),[&](int a,int b){return content.lookup(unit(a)->prototype).baseLevel>content.lookup(unit(b)->prototype).baseLevel;});
    for (auto& e:army) e.deployed=false; int front=0,back=0;
    for (int i=0;i<std::min(capacity(),int(order.size()));++i) { auto* e=unit(order[i]); bool ranged=content.lookup(e->prototype).ranged(); int n=ranged ? back++ : front++;
        e->deployed=true; e->point={n<5 ? (ranged ? 22. : 27.) : 24.,32+std::array<double,5>{0,-4,4,-8,8}[n%5]+(n>=5 ? 2 : 0)};
    } touch();
}
int64_t Run::battleSeed() const { int attempts=0; for (auto& r:history) if (r.get("wave").integer()==wave && r.get("winner").integer()!=0) ++attempts; return runSeed*7919+int64_t(wave)*104729+challenge*31+int64_t(attempts)*15485863; }
void Run::resolve(int winner,double seconds,std::array<double,2> damage,std::array<int,2>) {
    if (stage!="fight") return; lastResult=ArenaResult(wave,winner,seconds,damage); if (!deployedCount()) lastResult["empty_army"]=true;
    auto income=incomePreview(battleSavings,winner==0); gold+=income.total(); lastResult["gold"]=income.total(); lastResult["income"]=income.value();
    if (winner!=0) { --lives; freeRefresh=true; } lastResult["health_lost"]=winner!=0 ? 1 : 0; history.push_back(lastResult);
    stage=lives<=0 ? "lost" : wave==waveLimit ? "won" : "result"; touch();
}
void Run::voidRound() {
    if (stage!="fight") return; lastResult=ArenaResult(wave,-1,0,{0,0}); lastResult["void"]=true; lastResult["gold"]=0;
    lastResult["health_lost"]=0; stage="result"; touch();
}
void Run::advance() {
    if (stage!="result") return;
    // A void round (Q-49) plays the same wave again, with the army and shop as they were.
    if (lastResult.get("void").boolean()) { stage="prepare"; preparationLeft=preparationSeconds(challenge); undoStates.clear(); touch(); return; }
    if (wave%5==0) { stage="reward"; makeRewards(); } else nextWave(); touch();
}
void Run::nextWave() { ++wave; stage="prepare"; preparationLeft=preparationSeconds(challenge); undoStates.clear(); rollShop(true); }
void Run::makeRewards() {
    rewards.clear(); rewards.push_back(experience()<MaxTraining ? Value(Value::Object{{"kind","experience"}}) : Value(Value::Object{{"kind","companion"},{"prototype",prototype(13,1)}}));
    std::vector<std::string> choices; for (auto* k:{"merchant","reserve","scout"}) if (!ArenaHas(boons,std::string(k))) choices.emplace_back(k);
    if (!choices.empty()) rewards.push_back(Value::Object{{"kind",choices[rng.range(0,int(choices.size())-1)]}}); else rewards.push_back(Value::Object{{"kind","companion"},{"prototype",prototype(13,1)}});
    if (rewards[0]==rewards[1]) rewards.erase(rewards.begin()+1); rewards.push_back(Value::Object{{"kind",lives<3 ? "life" : "purse"}});
}
std::string Run::chooseReward(int index) {
    if (stage!="reward" || index<0 || index>=int(rewards.size())) return "Choose one of the offered rewards.";
    auto kind=rewards[index].get("kind").text(); if (kind=="companion" && benchCount()>benchLimit()) return "Your reserves already hold an extra ally. Choose another reward.";
    if (kind=="experience") training+=std::min(10,MaxTraining-experience());
    else if (kind=="companion") recruit(13,1,families()[13].cost*3);
    else if (kind=="purse") gold+=8; else if (kind=="supplies") gold+=6; else if (kind=="life") lives=std::min(3,lives+1); else boons.push_back(kind);
    rewards.clear(); nextWave();
    // AUD-2870034: the companion evolves with its copies once the shop is open again; combineReady refused under
    // the "reward" stage (canShop), so the claimed ally waited for the next purchase.
    if (kind=="companion") combineReady();
    touch(); return "";
}
bool Run::canUndo() const { return stage=="prepare" && !preparingBattle && !undoStates.empty(); }
bool Run::canShop() const { return lives>0 && !preparingBattle && (stage=="prepare" || stage=="fight" || stage=="result"); }
std::string Run::itemFor(int uid) const { if (uid>0) for (auto& i:items) if (i.unitUid==uid) return i.kind; return ""; }
void Run::returnItem(int uid) { for (auto& i:items) if (i.unitUid==uid) i.unitUid=0; }
void Run::syncItems() { for (auto& e:army) e.item=itemFor(e.uid); }
void Run::touch() { reserveSlots(); syncItems(); }
std::string Run::equipItem(int itemUid,int unitUid) {
    if (stage!="prepare" || preparingBattle) return "Change equipment between battles.";
    Item* selected=nullptr; for (auto& i:items) if (i.uid==itemUid) { selected=&i; break; }
    if (!selected) return "Choose an item from your inventory.";
    if (unitUid<0 || (unitUid>0 && !unit(unitUid))) return "Choose a creature from your army.";
    if (selected->unitUid==unitUid) return ""; checkpoint(); if (unitUid>0) returnItem(unitUid); selected->unitUid=unitUid; touch(); return "";
}
void Run::claimItem(int index) { items.push_back({nextItemUid++,0,pendingItems.at(index)}); pendingItems.clear(); }
std::string Run::chooseItem(int index) {
    if (stage!="prepare" || preparingBattle) return "Choose equipment between battles.";
    if (index<0 || index>=int(pendingItems.size())) return "Choose one of the offered items.";
    checkpoint(); claimItem(index); touch(); return "";
}
void Run::offerItemsAfter(int n) { if (n<=itemRewardRound || n>100 || !arena::itemRewardRound(n)) return; if (!pendingItems.empty()) claimItem(0); itemRewardRound=n; itemOfferVersion=2; pendingItems=itemOffers(runSeed,n); }
void Run::settleItemChoice() { if (!pendingItems.empty()) claimItem(0); }

namespace {
Entry ArenaReadEntry(const Value& v) {
    Entry e; e.extra=v.object(); e.uid=int(v.get("uid").integer()); e.family=int(v.get("family").integer()); e.rank=int(v.get("rank").integer());
    e.investment=int(v.get("investment").integer()); e.prototype=v.get("prototype").text(); e.deployed=v.get("deployed").boolean();
    e.point={v.get("point").array()[0].number(),v.get("point").array()[1].number()};
    if (v.has("bench_slot")) e.benchSlot=int(v.get("bench_slot").integer()); e.item=v.get("item").text(); return e;
}
Offer ArenaReadOffer(const Value& v) { return {int(v.get("family").integer()),int(v.get("rank").integer()),v.get("locked").boolean(),v.has("rank"),v.object()}; }
Item ArenaReadItem(const Value& v) { return {int(v.get("uid").integer()),int(v.get("unit_uid").integer()),v.get("kind").text(),v.object()}; }
}
void Run::checkpoint() {
    if (stage!="prepare") return;
    Value::Array rows,offers,gear; for (auto& e:army) rows.push_back(ArenaEntry(e)); for (auto& o:shop) offers.push_back(ArenaOffer(o)); for (auto& i:items) gear.push_back(ArenaItem(i));
    undoStates.emplace_back(Value::Object{{"army",rows},{"shop",offers},{"gold",gold},{"next_uid",nextUid},{"training",training},{"items",gear},{"item_offers",ArenaStrings(pendingItems)},{"next_item_uid",nextItemUid},{"item_offer_version",itemOfferVersion}});
    if (undoStates.size()>30) undoStates.erase(undoStates.begin());
}
void Run::undo() {
    if (!canUndo()) return; auto previous=undoStates.back(); undoStates.pop_back(); army.clear(); shop.clear(); items.clear();
    for (auto& e:previous.get("army").array()) army.push_back(ArenaReadEntry(e));
    for (auto& o:previous.get("shop").array()) shop.push_back(ArenaReadOffer(o));
    for (auto& i:previous.get("items").array()) items.push_back(ArenaReadItem(i));
    gold=int(previous.get("gold").integer()); nextUid=int(previous.get("next_uid").integer()); training=int(previous.get("training").integer());
    pendingItems=ArenaStringVector(previous.get("item_offers")); nextItemUid=int(previous.get("next_item_uid").integer()); itemOfferVersion=int(previous.get("item_offer_version").integer()); touch();
}
Value Run::snapshot() const {
    Value::Array rows,offers,gear;
    for (auto e:army) { e.item=itemFor(e.uid); rows.push_back(ArenaEntry(e)); }
    for (auto& o:shop) offers.push_back(ArenaOffer(o)); for (auto& i:items) gear.push_back(ArenaItem(i));
    return Value::Object{{"version",Version},{"seed",std::to_string(runSeed)},{"rng",std::to_string(int64_t(rng.state))},
        {"commander",commander},{"expansion",expansion},{"challenge",challenge},{"starter",starter},{"wave",wave},{"wave_limit",waveLimit},{"gold",gold},{"lives",lives},
        {"stage",stage},{"preparation_left",preparationLeft},{"army",rows},{"shop",offers},{"boons",ArenaStrings(boons)},{"rewards",rewards},{"history",history},{"free_refresh",freeRefresh},
        {"training",training},{"battle_savings",battleSavings},{"last_result",lastResult},{"next_uid",nextUid},{"items",gear},{"item_offers",ArenaStrings(pendingItems)},
        {"next_item_uid",nextItemUid},{"item_reward_round",itemRewardRound},{"item_offer_version",itemOfferVersion}};
}
bool Run::validResult(const Value& v,int limit) {
    if (!v.isObject() || !ArenaInteger(v.get("wave"),1,limit) || !ArenaInteger(v.get("winner"),-1,1) || !ArenaNumber(v.get("seconds"),0,301) || !ArenaInteger(v.get("gold"),0,15)) return false;
    if (v.has("income")) {
        const auto& income=v.get("income"); if (!income.isObject()) return false;
        for (auto* key:{"base","victory","interest","streak","total"}) if (!ArenaInteger(income.get(key),0,15)) return false;
        if (income.get("total").integer()!=v.get("gold").integer() || income.get("base").integer()+income.get("victory").integer()+income.get("interest").integer()+income.get("streak").integer()!=income.get("total").integer()) return false;
    }
    const auto& damage=v.get("damage"); return damage.isArray() && damage.array().size()==2 && ArenaNumber(damage.array()[0],0,10000000) && ArenaNumber(damage.array()[1],0,10000000);
}
bool Run::validTerminal(const Value& d,int limit) const {
    return !(d.get("stage").text()=="won" && (d.get("wave").integer()!=limit || (d.get("version").integer()<10 && d.get("last_result").get("winner").integer()!=0)))
        && ((d.get("stage").text()=="lost")== (d.get("lives").integer()==0));
}
void Run::adopt(Run&& other) {
    const auto* owner=poolOwner; auto check=deploymentCheck; Run::operator=(std::move(other)); poolOwner=owner; deploymentCheck=std::move(check);
}
bool Run::restore(const Value& saved) {
    if (!saved.isObject()) return false; Value d=saved;
    if (!ArenaInteger(d.get("version"),1,Version)) return false; const int version=int(d.get("version").integer());
    if (d.has("expansion") && !d.get("expansion").isBool()) return false;
    const bool expanded=d.get("expansion").boolean(); if (expanded && (version<16 || !content.expansionMounted)) return false;
    auto allowed=activeFamilies(expanded); const auto stageName=d.get("stage").text();
    if (!ArenaHas(std::vector<std::string>{"prepare","fight","result","reward","won","lost"},stageName)) return false;
    for (auto* key:{"army","shop","boons","rewards","history"}) if (!d.get(key).isArray()) return false;
    int64_t seed=0,state=0; if (!ArenaSigned(d.get("seed"),seed) || !ArenaSigned(d.get("rng"),state) || seed<1 || seed>99999999) return false;
    if (!ArenaInteger(d.get("wave"),1,roundLimit()) || !ArenaInteger(d.get("gold"),0,100000) || !ArenaInteger(d.get("lives"),0,lifeLimit()) || !ArenaInteger(d.get("challenge"),0,2) || !ArenaInteger(d.get("starter"),0,2) || !ArenaInteger(d.get("next_uid"),1,100000)) return false;
    if (version>=2 && version<8 && (!d.has("pact") || !d.has("pact_rank"))) return false;
    if (d.has("free_refresh") && !d.get("free_refresh").isBool()) return false;
    Value pact=version>1 ? (d.has("pact") ? d.get("pact") : Value("")) : Value("");
    Value pactRank=version>1 ? (d.has("pact_rank") ? d.get("pact_rank") : Value(0)) : Value(0);
    double savedPreparation=version>=9 ? preparationSeconds(int(d.get("challenge").integer())) : 45;
    const auto preparation=d.has("preparation_left") ? d.get("preparation_left") : Value(savedPreparation);
    if (!ArenaNumber(preparation,0,version>=9 ? PreparationSeconds : 45)) return false;
    for (auto pair:std::vector<std::pair<std::string,int>>{{"shop_level",2},{"training",MaxSavedTraining},{"battle_savings",100000}}) if (d.has(pair.first) && !ArenaInteger(d.get(pair.first),0,pair.second)) return false;
    if (!pact.isString() || !ArenaHas(std::vector<std::string>{"","hunt","tribe","vanguard"},pact.text()) || !ArenaInteger(pactRank,0,2)) return false;
    const int waveNumber=int(d.get("wave").integer());
    if ((pact.empty() && pactRank.integer()!=0) || (!pact.empty() && waveNumber<4) || (pactRank.integer()>0 && waveNumber<(pactRank.integer()==1 ? 10 : 16))) return false;
    if (d.get("army").array().size()>21 || d.get("boons").array().size()>3 || d.get("history").array().size()>size_t(roundLimit()+16)) return false;
    std::set<int> seen; std::vector<Point> points; int deployed=0;
    for (auto& e:d["army"].array()) {
        if (!e.isObject() || !e.get("point").isArray() || e.get("point").array().size()!=2) return false;
        if (!ArenaInteger(e.get("uid"),1,100000) || seen.count(int(e.get("uid").integer())) || !e.get("deployed").isBool() || !e.get("prototype").isString()) return false;
        if (!ArenaInteger(e.get("family"),-1,savedFamilyCount(version)-1) || !ArenaInteger(e.get("rank"),0,2) || !ArenaInteger(e.get("investment"),1,10000)) return false;
        if (e.has("bench_slot") && !ArenaInteger(e.get("bench_slot"),0,ReserveSlotLimit-1)) return false;
        int f=int(e.get("family").integer()),rank=int(e.get("rank").integer());
        if (f>=0) {
            if (e.get("prototype").text()!=savedPrototype(version,f,rank)) return false;
            if (version<13) { f=migratedFamily(e.get("prototype").text(),content); e["family"]=f; e["prototype"]=prototype(f,rank); }
            else if (!ArenaHas(allowed,f) && !families()[f].retired) return false;
        } else {
            if (!ArenaHas(std::vector<std::string>{"orcfemalem3","orcfemalem5","octopuskaniam12","octopushadaganm15"},e.get("prototype").text()) || rank!=0) return false;
            f=migratedFamily(e.get("prototype").text(),content); e["family"]=f; e["prototype"]=prototype(f,0);
        }
        if (!content.lookup(e.get("prototype").text()).exists) return false;
        for (auto& value:e.get("point").array()) if (!ArenaNumber(value,0,64)) return false;
        Point p{e.get("point").array()[0].number(),e.get("point").array()[1].number()};
        if (e.get("deployed").boolean()) { if (!deployContains(p)) return false; for (auto& other:points) if (p.distance(other)<2.49) return false; points.push_back(p); ++deployed; }
        seen.insert(int(e.get("uid").integer()));
    }
    int equipmentFields=0; for (auto* key:{"items","item_offers","next_item_uid","item_reward_round"}) equipmentFields+=d.has(key);
    if ((equipmentFields>0 && equipmentFields!=4) || (version>=14 && equipmentFields!=4)) return false;
    if (!equipmentFields) { d["items"]=Value::Array{}; d["item_offers"]=Value::Array{}; d["next_item_uid"]=1; d["item_reward_round"]= (stageName=="result" || stageName=="reward" || stageName=="won" || stageName=="lost") ? waveNumber : waveNumber-1; }
    if (!d.get("items").isArray() || !d.get("item_offers").isArray() || d.get("items").array().size()>32 || !ArenaInteger(d.get("next_item_uid"),1,100000) || !ArenaInteger(d.get("item_reward_round"),0,100)) return false;
    std::set<int> itemIds,carriers;
    for (auto& i:d["items"].array()) {
        if (!i.isObject() || !ArenaInteger(i.get("uid"),1,100000) || itemIds.count(int(i.get("uid").integer())) || !i.get("kind").isString() || !validItem(i.get("kind").text()) || !ArenaInteger(i.get("unit_uid"),0,100000)) return false;
        const int carrier=int(i.get("unit_uid").integer()); if (carrier>0) { if (!seen.count(carrier) || carriers.count(carrier)) return false; carriers.insert(carrier); }
        itemIds.insert(int(i.get("uid").integer()));
    }
    Value offerVersion=d.has("item_offer_version") ? d.get("item_offer_version") : Value(version<15 ? 1 : 0);
    if (!ArenaInteger(offerVersion,1,2)) return false;
    if (!d.get("item_offers").empty()) {
        if (d.get("item_offers").array().size()!=3 || !arena::itemRewardRound(int(d.get("item_reward_round").integer()))) return false;
        if (d.get("item_offers")!=ArenaStrings(itemOffers(seed,int(d.get("item_reward_round").integer()),int(offerVersion.integer())))) return false;
    }
    int trainingValue=int(d.get("training").integer());
    int capacityAtWave=version>=8 ? levelForXp(waveNumber-1+trainingValue) : std::min(MaxArmy,3+(waveNumber-1+trainingValue)/3);
    if (deployed>capacityAtWave) return false;
    std::set<std::string> savedBoons;
    for (auto& b:d.get("boons").array()) { if (!b.isString() || !ArenaHas(std::vector<std::string>{"merchant","reserve","scout"},b.text()) || savedBoons.count(b.text())) return false; savedBoons.insert(b.text()); }
    if (int(d.get("army").array().size())-deployed>savedReserveLimit(savedBoons.count("reserve")>0)) return false;
    bool opening=version>=5 && waveNumber==1 && d.get("shop").array().size()==6; int baseSlots=savedBoons.count("scout") ? 6 : 5;
    if (!opening && d.get("shop").array().size()!=size_t(baseSlots) && (version<10 || d.get("shop").array().size()!=6)) return false;
    int locks=0;
    for (auto& o:d["shop"].array()) {
        if (!o.isObject() || !ArenaInteger(o.get("family"),-1,savedFamilyCount(version)-1) || !o.get("locked").isBool()) return false;
        if (o.has("rank") && !ArenaInteger(o.get("rank"),0,2)) return false;
        int f=int(o.get("family").integer());
        if (f>=0) {
            if (version<13) o["family"]=migratedFamily(savedPrototype(version,f,0),content);
            else if (!ArenaHas(allowed,f)) { if (version<15 && families()[f].retired) { o["family"]=-1; o["locked"]=false; } else return false; }
        }
        if (o.get("locked").boolean()) { if (o.get("family").integer()<0) return false; ++locks; }
    }
    if (version<10 && locks>1) return false;
    if (stageName=="reward") {
        if (waveNumber%(version>=8 ? 5 : 3)!=0 || waveNumber>=WaveCount) return false;
        size_t n=d.get("rewards").array().size(); if (n!=3 && !(n==2 && savedBoons.size()==3)) return false;
    } else if (!d.get("rewards").empty()) return false;
    std::set<std::string> rewardKinds;
    for (auto& r:d["rewards"].array()) {
        auto kind=r.get("kind").text();
        if (!r.isObject() || !r.get("kind").isString() || (!ArenaHas(std::vector<std::string>{"merchant","reserve","purse","life","scout","companion","experience","supplies"},kind) && !(version<8 && (kind=="pact" || kind=="pact_upgrade")))) return false;
        if (kind=="companion") {
            std::string expected=version<11 ? std::vector<std::string>{"orcfemalem3","orcfemalem5","octopuskaniam12","octopushadaganm15"}[std::clamp(waveNumber/6-1,0,3)] : version<13 ? "succubbluem10" : prototype(13,1);
            if (r.get("prototype").text()!=expected) return false; r["prototype"]=prototype(13,1);
        }
        if (kind=="pact") { auto k=r.get("pact").text(); if (!pact.empty() || waveNumber%6!=3 || !ArenaHas(std::vector<std::string>{"hunt","tribe","vanguard"},k) || rewardKinds.count(k)) return false; rewardKinds.insert(k); }
        else if (kind=="pact_upgrade" && (pact.empty() || pactRank.integer()>=2 || waveNumber<9 || waveNumber%6!=3)) return false;
        if ((kind=="supplies" && waveNumber<6) || savedBoons.count(kind)) return false;
    }
    if (!rewardKinds.empty() && rewardKinds.size()!=3) return false;
    for (auto& r:d.get("history").array()) if (!validResult(r,roundLimit()) || r.get("wave").integer()>waveNumber) return false;
    if (!d.get("last_result").isObject() || (!d.get("last_result").empty() && !validResult(d.get("last_result"),roundLimit()))) return false;
    if ((stageName=="result" || stageName=="reward" || stageName=="won" || stageName=="lost") && d.get("last_result").empty()) return false;
    Value limit=d.has("wave_limit") ? d.get("wave_limit") : Value(version<=4 && stageName=="won" ? 18 : WaveCount);
    if (!ArenaInteger(limit,18,roundLimit()) || (limit.integer()!=18 && limit.integer()!=roundLimit()) || waveNumber>limit.integer() || !validTerminal(d,int(limit.integer()))) return false;
    Run next(content); next.runSeed=seed; next.rng.reseed(uint64_t(seed)); next.rng.state=uint64_t(state);
    next.expansion=expanded; next.commander=validCommander(d.get("commander").text("hero"),expanded); next.challenge=int(d.get("challenge").integer()); next.starter=int(d.get("starter").integer());
    next.wave=waveNumber; next.waveLimit=int(limit.integer()); next.gold=int(d.get("gold").integer()); next.lives=int(d.get("lives").integer());
    next.stage=stageName=="fight" ? "prepare" : stageName; next.preparationLeft=stageName=="fight" ? preparationSeconds(next.challenge) : preparation.number();
    for (auto& e:d.get("army").array()) next.army.push_back(ArenaReadEntry(e)); for (auto& o:d.get("shop").array()) next.shop.push_back(ArenaReadOffer(o));
    next.boons=ArenaStringVector(d.get("boons")); for (auto& i:d.get("items").array()) next.items.push_back(ArenaReadItem(i)); next.pendingItems=ArenaStringVector(d.get("item_offers"));
    next.nextItemUid=int(d.get("next_item_uid").integer()); next.itemRewardRound=int(d.get("item_reward_round").integer()); next.itemOfferVersion=int(offerVersion.integer());
    for (int id:itemIds) next.nextItemUid=std::max(next.nextItemUid,id+1);
    next.freeRefresh=d.get("free_refresh").boolean(); next.training=trainingValue; next.battleSavings=int(d.get("battle_savings").integer()); next.rewards=d.get("rewards").array(); next.history=d.get("history").array(); next.lastResult=d.get("last_result");
    next.nextUid=int(d.get("next_uid").integer()); for (int id:seen) next.nextUid=std::max(next.nextUid,id+1);
    if (version<8) {
        next.training=std::max(next.training,LevelXp[capacityAtWave]-(waveNumber-1)); next.training+=std::array<int,3>{0,10,28}[int(d.get("shop_level").integer())];
        if (!pact.empty()) next.training+=5+int(pactRank.integer())*5; next.training=std::min(next.training,MaxTraining);
        if (next.stage=="reward") { next.rewards.clear(); next.nextWave(); }
    }
    next.combineReady(); next.reserveSlots(); next.syncItems(); adopt(std::move(next)); return true;
}

Tournament::Tournament(Content data) : Run(std::move(data)) {}
void Tournament::begin(int64_t seed,int chosenStarter,int) {
    rivals.clear(); rivalHealth.clear(); placements.clear(); pairings.clear(); results.clear(); boardResults.clear(); roundHealth.clear(); humanResult=Value::Object{}; previousOpponent=-1;
    Run::begin(seed,chosenStarter,0); placements.assign(PlayerCount,0); auto identities=opponentCommanders(commander,expansion);
    rivals.reserve(8); for (int i=0;i<8;++i) { rivals.emplace_back(content); auto& r=rivals.back(); r.expansion=expansion; r.commander=identities[i]; r.begin(1+(runSeed*37+int64_t(i)*7919)%99999998); rivalHealth.push_back(100); }
    sharePool(); prepareRound(); touch();
}
bool Tournament::isCreepRound() const { return wave<=3 || wave%5==0; }
int Tournament::health(int player) const { return player==0 ? lives : rivalHealth.at(player-1); }
Run& Tournament::company(int player) { return player==0 ? static_cast<Run&>(*this) : rivals.at(player-1); }
const Run& Tournament::company(int player) const { return player==0 ? static_cast<const Run&>(*this) : rivals.at(player-1); }
int64_t Tournament::boardSeed(int player) const { const Run& c=company(player); return c.battleSeed()+int64_t(wave-c.wave)*104729; }
int Tournament::watchable(int viewed) const { if (viewed>=0 && viewed<PlayerCount && health(viewed)>0) return viewed; for (int p=0;p<PlayerCount;++p) if (health(p)>0) return p; return 0; }
std::vector<int> Tournament::alivePlayers() const { std::vector<int> out; for (int p=0;p<PlayerCount;++p) if (health(p)>0) out.push_back(p); return out; }
int Tournament::humanPair() const { for (int i=0;i<int(pairings.size());++i) if (pairings[i].a==0) return i; return -1; }
int Tournament::resultRound(const Value& r) { return int(r.has("round") ? r.get("round").number(-1) : r.get("wave").number(-1)); }
int Tournament::standingResult(int player, bool staging) const {
    if (player<0 || player>int(rivals.size())) return -2;
    const Value& r=company(player).lastResult; if (!r.has("winner")) return -2;
    const int round=resultRound(r); if (round<wave-1) return -2;
    if (stage=="fight" && round!=wave && !staging) return -2;
    return int(r.get("winner").number(-1));
}
int Tournament::opponentFor(int player) const { for (auto& pair:pairings) { if (pair.a==player) return pair.b; if (pair.b==player && !pair.ghost) return pair.a; } return -1; }
// AUD-61e1fa2: during a fight the holders are the companies the round's snapshot restores (its saved pre-fight
// health), so a rival a finished board eliminates gives its copies back only when the round settles: buying them
// mid-fight and then Continue overdrew the pool.
std::vector<const Run*> Tournament::poolHolders() const {
    std::vector<const Run*> out;
    const bool fighting=stage=="fight" && roundHealth.size()==rivals.size()+1;
    for (int p=0;p<=int(rivals.size());++p) if ((fighting ? roundHealth[p] : health(p))>0) out.push_back(&company(p));
    return out;
}
void Tournament::sharePool() { poolOwner=this; for (auto& r:rivals) r.poolOwner=this; }
void Tournament::prepareRound() {
    results.clear(); boardResults.clear(); humanResult=Value::Object{}; botPlans.clear(); roundHealth.clear();
    for (int i=0;i<int(rivals.size());++i) {
        botPlans.push_back({0,0,.4+i*.13,false}); if (rivalHealth[i]<=0) continue;
        auto& r=rivals[i]; r.stage="prepare"; r.wave=std::min(wave,WaveCount); if (wave>WaveCount) r.training=std::min(MaxTraining,r.training+1); if (wave>1) r.rollShop(true);
        if (humans.count(i+1)) { r.combineReady(); r.discardUndo(); }  // ArenaOnlineTournament._prepare_round
    }
    choosePairings();
}
void Tournament::choosePairings() {
    pairings.clear(); auto alive=alivePlayers(); if (isCreepRound()) { for (int p:alive) pairings.push_back({p,-1,false}); return; }
    shops::Pcg random(uint64_t(runSeed)*104729ull+uint64_t(wave)*7919ull); ArenaShuffle(alive,random);
    if (ArenaHas(alive,0) && alive.size()>1) {
        ArenaErase(alive,0); std::vector<int> candidates; for (int p:alive) if (p!=previousOpponent) candidates.push_back(p);
        int opponent=candidates.empty() ? alive[0] : candidates[0]; ArenaErase(alive,opponent); pairings.push_back({0,opponent,false}); previousOpponent=opponent;
    }
    while (alive.size()>=2) { int a=alive.back(); alive.pop_back(); int b=alive.back(); alive.pop_back(); pairings.push_back({a,b,false}); }
    if (!alive.empty()) { int p=alive[0]; auto donors=alivePlayers(); ArenaErase(donors,p); if (!donors.empty()) pairings.push_back({p,donors[random.range(0,int(donors.size())-1)],true}); }
}
namespace {
// AUD-5ccc10a: what a company's preparation board shows: its fighters (where they stand, their gear) and its items
// and boons. A planner step that changes none of it (a shop look, a reroll it did not buy from) needs no rebuild.
bool ArenaSameFighter(const Entry& a,const Entry& b) {
    return a.uid==b.uid&&a.family==b.family&&a.rank==b.rank&&a.investment==b.investment&&a.prototype==b.prototype&&a.item==b.item
        &&a.deployed==b.deployed&&a.point.x==b.point.x&&a.point.y==b.point.y&&a.benchSlot==b.benchSlot;
}
bool ArenaSameBoard(const std::vector<Entry>& army,const std::vector<Item>& items,const std::vector<std::string>& boons,const Run& now) {
    if (army.size()!=now.army.size()||items.size()!=now.items.size()||boons!=now.boons) return false;
    for (size_t i=0;i<army.size();++i) if (!ArenaSameFighter(army[i],now.army[i])) return false;
    for (size_t i=0;i<items.size();++i) if (items[i].uid!=now.items[i].uid||items[i].unitUid!=now.items[i].unitUid||items[i].kind!=now.items[i].kind) return false;
    return true;
}
}
std::vector<int> Tournament::advanceBots(double dt) {
    std::vector<int> changed; if (stage!="prepare") return changed;
    for (int i=0;i<int(rivals.size());++i) {
        auto& plan=botPlans.at(i); if (rivalHealth[i]<=0 || plan.done || humans.count(i+1)) continue; plan.wait-=dt; if (plan.wait>0) continue;
        if (!botStep) throw std::logic_error("ArenaBotPlanner adapter is required for computer preparation");
        const auto army=rivals[i].army; const auto items=rivals[i].items; const auto boons=rivals[i].boons;
        plan.wait+=.8+(i%4)*.18; botStep(rivals[i],i+1,wave,rivalHealth[i],plan);
        if (!ArenaSameBoard(army,items,boons,rivals[i])) changed.push_back(i+1);
    } return changed;
}
void Tournament::finishPreparation() {
    for (int i=0;i<int(rivals.size());++i) if (rivalHealth[i]>0 && !humans.count(i+1)) while (!botPlans.at(i).done) {
        if (!botStep) throw std::logic_error("ArenaBotPlanner adapter is required for computer preparation");
        botStep(rivals[i],i+1,wave,rivalHealth[i],botPlans[i]);
    }
}
std::string Tournament::startBattle(bool timedOut) {
    if (stage=="prepare") finishPreparation(); auto error=Run::startBattle(timedOut); if (error.empty()) for (int p:alivePlayers()) company(p).settleItemChoice(); return error;
}
void Tournament::rememberRoundHealth() { if (roundHealth.empty()) { roundHealth.push_back(lives); roundHealth.insert(roundHealth.end(),rivalHealth.begin(),rivalHealth.end()); } }
std::vector<int> Tournament::roundPlayers() const { std::vector<int> out; for (int p=0;p<PlayerCount;++p) if ((roundHealth.empty() ? health(p) : roundHealth[p])>0) out.push_back(p); return out; }
void Tournament::applyRoundLoss(int p,int loss) { int remaining=std::max(0,roundHealth.at(p)-loss); if (p==0) lives=remaining; else rivalHealth.at(p-1)=remaining; }
void Tournament::rollbackRoundHealth() { if (roundHealth.empty()) return; lives=roundHealth[0]; for (int i=0;i<int(rivalHealth.size());++i) rivalHealth[i]=roundHealth[i+1]; roundHealth.clear(); }
void Tournament::showRound(const Value& project) {
    const Value& rows=project.get("round_results"); const Value& now=project.get("round_health");
    if (!rows.isArray() || !now.isArray() || now.array().size()!=size_t(PlayerCount)) return;
    for (auto& hp:now.array()) if (!ArenaInteger(hp,0,100)) return;
    std::map<int,BoardResult> shown;
    for (auto& row:rows.array()) {
        if (!row.isArray() || row.array().size()!=3 || !ArenaInteger(row.array()[0],0,PlayerCount-1) || !ArenaInteger(row.array()[1],-1,1) || !row.array()[2].isBool()) return;
        shown[int(row.array()[0].integer())]={int(row.array()[1].integer()),{0,0},row.array()[2].boolean()};
    }
    rememberRoundHealth(); boardResults=std::move(shown);
    lives=int(now.array()[0].integer()); for (size_t i=0;i<rivalHealth.size();++i) rivalHealth[i]=int(now.array()[i+1].integer());
}
int Tournament::drawDamage() const { return isCreepRound() ? 0 : 10; }
int Tournament::defeatDamage(int survivingDamage) const { return isCreepRound() ? 0 : wave/10+std::max(0,survivingDamage); }
void Tournament::recordBoard(int player,int winner,std::array<int,2> survivors) {
    if (stage!="fight" || boardResults.count(player)) return;
    if (!humans.empty() && lives<=0 && humanResult.empty()) humanResult=ArenaResult(wave,-1,0,{0,0});  // seat zero is out; the room plays on
    rememberRoundHealth(); boardResults[player]={winner,survivors}; int loss=winner==0 ? 0 : winner==-1 ? drawDamage() : defeatDamage(survivors[1]); applyRoundLoss(player,loss);
    auto result=player==0 ? humanResult : ArenaResult(company(player).wave,winner,0,{0,0}); result["health_lost"]=loss; result["round"]=wave; company(player).lastResult=result;
    if (boardResults.size()==roundPlayers().size() && !humanResult.empty()) settleRound(); else touch();
}
void Tournament::recordDuel(int index,int winner,std::array<int,2> survivors) {
    if (stage!="fight" || index<0 || index>=int(pairings.size()) || results.count(index)) return;
    rememberRoundHealth(); results[index]={winner,survivors}; const auto pair=pairings[index];
    applyRoundLoss(pair.a,winner==0 ? 0 : winner==-1 ? drawDamage() : defeatDamage(survivors[1]));
    if (pair.b>=0 && !pair.ghost) applyRoundLoss(pair.b,winner==1 ? 0 : winner==-1 ? drawDamage() : defeatDamage(survivors[0]));
    if (results.size()==pairings.size() && !humanResult.empty()) settleRound(); else touch();
}
void Tournament::voidBoard(int player) {
    if (stage!="fight" || boardResults.count(player)) return;
    if (player==0 && humanResult.empty()) { humanResult=ArenaResult(wave,-1,0,{0,0}); humanResult["void"]=true; }
    rememberRoundHealth(); boardResults[player]={-1,{0,0},true};
    auto result=player==0 ? humanResult : ArenaResult(company(player).wave,-1,0,{0,0}); result["void"]=true; result["health_lost"]=0; result["round"]=wave;
    company(player).lastResult=result;
    if (boardResults.size()==roundPlayers().size() && !humanResult.empty()) settleRound(); else touch();
}
void Tournament::voidRound() {
    if (stage!="fight" || !humanResult.empty()) return;
    if (liveBoards) { voidBoard(0); return; }
    humanResult=ArenaResult(wave,-1,0,{0,0}); humanResult["void"]=true; rememberRoundHealth();
    const int index=humanPair(); if (index>=0 && index<int(pairings.size()) && !results.count(index)) results[index]={-1,{0,0},true};
    if (results.size()==pairings.size()) settleRound(); else touch();
}
void Tournament::resolve(int winner,double seconds,std::array<double,2> damage,std::array<int,2> survivors) {
    if (stage!="fight" || !humanResult.empty()) return; humanResult=ArenaResult(wave,winner,seconds,damage); if (!deployedCount()) humanResult["empty_army"]=true;
    if (liveBoards) recordBoard(0,winner,survivors); else recordDuel(humanPair(),winner,survivors);
}
void Tournament::settleRound() {
    rememberRoundHealth(); const auto alive=roundPlayers(); std::map<int,int> losses; std::map<int,bool> victories, drawn;
    if (!liveBoards) for (int i=0;i<int(pairings.size());++i) {
        const auto p=pairings[i]; const auto r=results.at(i); victories[p.a]=r.winner==0;
        if (r.voided) { victories[p.a]=false; if (p.b>=0 && !p.ghost) victories[p.b]=false; continue; }  // Q-49: no cost
        if (r.winner==-1) { drawn[p.a]=true; if (p.b>=0 && !p.ghost) drawn[p.b]=true; }
        if (r.winner!=0) losses[p.a]=r.winner==-1 ? drawDamage() : defeatDamage(r.survivors[1]);
        if (p.b>=0 && !p.ghost) { victories[p.b]=r.winner==1; if (r.winner!=1) losses[p.b]=r.winner==-1 ? drawDamage() : defeatDamage(r.survivors[0]); }
    }
    if (liveBoards) {
        for (auto& [p,r]:boardResults) { victories[p]=r.winner==0; if (r.voided) continue; drawn[p]=r.winner==-1; if (r.winner!=0) losses[p]=r.winner==-1 ? drawDamage() : defeatDamage(r.survivors[1]); }
        // A mirrored pair that drew is a draw for both; a voided board (Q-49) costs its own player nothing.
        for (auto& pair:pairings) if (pair.b>=0 && !pair.ghost && (boardResults.at(pair.a).winner==-1 || boardResults.at(pair.b).winner==-1)) {
            for (int p:{pair.a,pair.b}) { victories[p]=false; if (!boardResults.at(p).voided) { losses[p]=drawDamage(); drawn[p]=true; } }
        }
    }
    std::map<int,int> remaining; std::vector<int> eliminated;
    for (int p:alive) { remaining[p]=roundHealth[p]-(losses.count(p) ? losses[p] : 0); if (p==0) lives=std::max(0,remaining[p]); else rivalHealth[p-1]=std::max(0,remaining[p]); if (health(p)==0) eliminated.push_back(p); }
    std::sort(eliminated.begin(),eliminated.end(),[&](int a,int b){return remaining[a]!=remaining[b] ? remaining[a]<remaining[b] : a>b;});
    if (eliminated.size()==alive.size() && !eliminated.empty()) { int champion=eliminated.back(); eliminated.pop_back(); if (champion==0) lives=1; else rivalHealth[champion-1]=1; }
    for (int i=0;i<int(eliminated.size());++i) placements[eliminated[i]]=int(alive.size())-i;
    for (int p:alive) {
        auto& c=company(p); if (health(p)>0) c.offerItemsAfter(wave); bool won=victories.count(p) && victories[p];
        auto income=c.incomePreview(p==0 ? battleSavings : humans.count(p) ? c.battleSavings : c.gold); if (!won) { income.victory=0; income.streak=0; } c.gold+=income.total();
        if (p==0) { lastResult=humanResult; if (liveBoards && !won && lastResult.get("winner").integer()==0) lastResult["winner"]=-1; lastResult["gold"]=income.total(); lastResult["income"]=income.value(); lastResult["health_lost"]=losses.count(0) ? losses[0] : 0; }
        else {
            // ArenaOnlineTournament._settle_round: a mirrored board that drew, or won into a joint draw, is a draw,
            // and its loss is the whole round's (AUD-2e8f602). CL-492 (owner, Q-69): one rule offline and online, so
            // an offline rival's history shows its draws and health lost too (Godot's offline class wrote 0 or 1).
            const auto board=boardResults.find(p); const bool online=!humans.empty() && liveBoards && board!=boardResults.end();
            const bool drew=!won && drawn.count(p) && drawn[p];
            auto result=ArenaResult(c.wave,won ? 0 : drew ? -1 : 1,0,{0,0}); result["gold"]=income.total(); result["round"]=wave;
            result["health_lost"]=roundHealth[p]-health(p);
            c.history.push_back(result); if (c.history.size()>36) c.history.erase(c.history.begin());
            if (humans.count(p)) { auto shown=result; if (!online) shown["health_lost"]=c.lastResult.get("health_lost").integer(); c.lastResult=shown; }
            // AUD-93510e5: an offline rival whose board won into its mirror's draw lost the round's draw damage and
            // its win income; its recap (standings, portrait) says so too, as the player's own does above.
            else if (liveBoards && !won && c.lastResult.get("winner").integer()==0) { c.lastResult["winner"]=-1; c.lastResult["health_lost"]=losses.count(p) ? losses[p] : 0; }
        }
    }
    // AUD-5c34365 (owner, Q-48): round 100 is the last one a save holds, so it ends the tournament. The healthiest
    // company wins, ties going to the player and then to the lower seat; the others place by their health.
    if (wave>=MaxRounds) {
        auto standing=alivePlayers();
        std::stable_sort(standing.begin(),standing.end(),[&](int a,int b){ return health(a)!=health(b) ? health(a)>health(b) : a<b; });
        for (int i=0;i<int(standing.size());++i) placements[standing[i]]=i+1;
        for (size_t i=1;i<standing.size();++i) { if (standing[i]==0) lives=0; else rivalHealth[standing[i]-1]=0; }
    }
    if (humans.empty() || ArenaHas(alive,0)) history.push_back(lastResult); auto survivors=alivePlayers(); if (survivors.size()==1) placements[survivors[0]]=1;
    stage=survivors.size()==1 ? "won" : lives<=0 ? "lost" : "result"; if (lives<=0) stage="lost"; if (!humans.empty()) stage=survivors.size()==1 ? "won" : "result"; touch();
}
void Tournament::advance() { if (stage!="result") return; nextWave(); prepareRound(); touch(); }
Value Tournament::snapshot() const {
    auto d=Run::snapshot(); d["mode"]="autochess"; Value::Array companies,pairs,plans;
    for (auto& r:rivals) companies.push_back(r.snapshot());
    for (auto& p:pairings) pairs.push_back(Value::Object{{"a",p.a},{"b",p.b},{"ghost",p.ghost}});
    for (auto& p:botPlans) plans.push_back(Value::Object{{"actions",p.actions},{"rerolls",p.rerolls},{"wait",p.wait},{"done",p.done}});
    d["rivals"]=companies; d["rival_health"]=ArenaInts(rivalHealth); d["placements"]=ArenaInts(placements); d["pairings"]=pairs; d["previous_opponent"]=previousOpponent; d["bot_plans"]=plans;
    if (stage=="fight" && !roundHealth.empty()) { d["lives"]=roundHealth[0]; d["rival_health"]=ArenaInts(std::vector<int>(roundHealth.begin()+1,roundHealth.end())); } return d;
}
bool Tournament::validTerminal(const Value& d,int) const {
    int alive=d.get("lives").integer()>0 ? 1 : 0; if (!d.get("rival_health").isArray()) return false;
    for (auto& hp:d.get("rival_health").array()) if (hp.integer()>0) ++alive; if (!alive) return false;
    if (d.get("lives").integer()==0) return d.get("stage").text()=="lost";
    return alive==1 ? d.get("stage").text()=="won" : ArenaHas(std::vector<std::string>{"prepare","fight","result"},d.get("stage").text());
}
bool Tournament::restore(const Value& d) {
    if (!d.isObject()) return false;
    bool oldPreview=d.get("rivals").isArray() && d.get("rivals").array().size()==9; int seats=oldPreview ? 10 : PlayerCount;
    if (d.get("mode").text()!="autochess" || !ArenaInteger(d.get("wave"),1,MaxRounds) || d.get("stage").text()=="reward" || !d.get("rivals").isArray() || d.get("rivals").array().size()!=size_t(seats-1)) return false;
    if (!d.get("rival_health").isArray() || d.get("rival_health").array().size()!=size_t(seats-1) || !d.get("placements").isArray() || d.get("placements").array().size()!=size_t(seats) || !ArenaInteger(d.get("previous_opponent"),-1,seats-1)) return false;
    std::vector<Run> loaded; loaded.reserve(seats-1); std::vector<int> hp,places; std::vector<Pairing> pairs;
    for (int i=0;i<seats-1;++i) {
        const auto& state=d.get("rivals").array()[i]; const auto& healthValue=d.get("rival_health").array()[i]; if (!ArenaInteger(healthValue,0,100) || !state.isObject()) return false;
        Run r(content); if (!r.restore(state) || r.stage!="prepare" || r.expansion!=d.get("expansion").boolean()) return false;
        if (!state.has("commander")) r.commander=opponentCommanders(d.get("commander").text("hero"))[i%8];
        if (state.get("version").integer()<14 && !state.has("items")) r.itemRewardRound=int(d.get("wave").integer())- (ArenaHas(std::vector<std::string>{"result","won","lost"},d.get("stage").text()) ? 0 : 1);
        loaded.push_back(std::move(r)); hp.push_back(int(healthValue.integer()));
    }
    std::set<int> ranked; for (auto& rank:d.get("placements").array()) { if (!ArenaInteger(rank,0,seats)) return false; int n=int(rank.integer()); if (n>0 && !ranked.insert(n).second) return false; places.push_back(n); }
    if (!d.get("pairings").isArray() || d.get("pairings").empty() || d.get("pairings").array().size()>size_t(seats)) return false;
    std::set<int> owners; int waveNumber=int(d.get("wave").integer()); bool creep=waveNumber<=3 || waveNumber%5==0;
    for (auto& pair:d.get("pairings").array()) {
        if (!pair.isObject() || !ArenaInteger(pair.get("a"),0,seats-1) || !ArenaInteger(pair.get("b"),-1,seats-1) || !pair.get("ghost").isBool()) return false;
        Pairing p{int(pair.get("a").integer()),int(pair.get("b").integer()),pair.get("ghost").boolean()};
        if (p.a==p.b || !owners.insert(p.a).second || ((p.b==-1)!=creep) || (creep && p.ghost) || (p.b==0 && !p.ghost)) return false;
        if (p.b>=0 && !p.ghost && !owners.insert(p.b).second) return false; pairs.push_back(p);
    }
    if (!owners.count(0)) return false;
    if (d.get("stage").text()=="prepare" || d.get("stage").text()=="fight") {
        for (int p=0;p<seats;++p) if (((p==0 ? d.get("lives").integer() : hp[p-1])>0)!=bool(owners.count(p))) return false;
        for (auto& p:pairs) if (p.ghost && p.b>0 && hp[p.b-1]<=0) return false;
    }
    std::vector<BotPlan> plans;
    for (int i=0;i<seats-1;++i) {
        BotPlan plan{0,0,.5+i*.1,false}; const auto& saved=d.get("bot_plans");
        if (saved.isArray() && saved.array().size()==size_t(seats-1)) { const auto& p=saved.array()[i]; if (p.isObject() && ArenaInteger(p.get("actions"),0,40) && ArenaInteger(p.get("rerolls"),0,12) && p.get("done").isBool() && ArenaNumber(p.get("wait"),-10,10)) plan={int(p.get("actions").integer()),int(p.get("rerolls").integer()),p.get("wait").number(),p.get("done").boolean()}; }
        plans.push_back(plan);
    }
    // An old ten-seat file whose sole survivor is removed must contain a
    // recoverable placement for a retained company; reject corrupt previews
    // atomically instead of indexing an absent champion.
    if (oldPreview && d.get("lives").integer()==0 && std::none_of(hp.begin(),hp.end()-1,[](int x){return x>0;})) {
        int removed=places.back(); bool retainedChampion=false; for (int i=0;i<seats-1;++i) { int rank=places[i]; if (rank>0 && (removed==0 || rank>removed)) --rank; if (rank==1) retainedChampion=true; } if (!retainedChampion) return false;
    }
    if (!Run::restore(d)) return false;
    rivals=std::move(loaded); rivalHealth=std::move(hp); placements=std::move(places); pairings=std::move(pairs); previousOpponent=int(d.get("previous_opponent").integer()); botPlans=std::move(plans);
    results.clear(); boardResults.clear(); humanResult=Value::Object{}; roundHealth.clear(); sharePool();
    shownPool.clear();
    if (const Value& pool=d.get("pool_left"); pool.isArray())
        for (const Value& row:pool.array())
            if (row.isObject() && ArenaInteger(row.get("family"),0,1000) && ArenaInteger(row.get("left"),-1000,1000))
                shownPool[int(row.get("family").integer())]=int(row.get("left").integer());
    if (oldPreview) {
        int removed=placements.back(); placements.pop_back(); rivals.pop_back(); rivalHealth.pop_back(); botPlans.pop_back();
        for (int& rank:placements) if (rank>0 && (removed==0 || rank>removed)) --rank;
        if (previousOpponent>=PlayerCount) previousOpponent=-1; auto alive=alivePlayers();
        if (alive.empty()) { auto it=std::find(placements.begin(),placements.end(),1); int champion=int(it-placements.begin()); if (champion==0) lives=1; else rivalHealth[champion-1]=1; alive.push_back(champion); }
        if (alive.size()==1) { placements[alive[0]]=1; stage=alive[0]==0 ? "won" : "lost"; }
        if (stage!="won" && stage!="lost") choosePairings(); else pairings={{0,isCreepRound() ? -1 : std::max(1,alive[0]),false}};
    }
    return true;
}
} // namespace ei::arena
