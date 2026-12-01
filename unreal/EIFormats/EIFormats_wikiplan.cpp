#include "EIFormats_wikiplan.h"
#include "EIFormats_wikibrowse.h"
#include "EIFormats_wikiconstructor.h"
#include <algorithm>
#include <cmath>

namespace ei::wiki::plan {
const std::array<const char*,6> Skills={"melee","archery","science","elemental","sense","astral"};
const std::array<const char*,23> Slots={"weapon1","weapon2","weapon3","weapon4","quick1","quick2","quick3","quick4","helm","plate","leggins","shirt","pants","gloves","boots","spell1","spell2","spell3","spell4","spell5","spell6","spell7","spell8"};
namespace {
size_t planCharacters(const std::string& text){return size_t(std::count_if(text.begin(),text.end(),[](unsigned char c){return (c&0xc0)!=0x80;}));}
bool planNumber(const Value& input,int minimum,int maximum,int& output) {
 if(!input.isNumber())return false;const double number=input.number();
 if(!std::isfinite(number)||number<minimum||number>maximum)return false;output=int(number);return true;
}
bool planString(const Value& object,const char* name,size_t maximum,std::string& output) {
 if(!object.has(name)){output.clear();return true;}
 const auto& value=object.get(name);if(!value.isString())return false;output=value.text();return planCharacters(output)<=maximum;
}
bool planSlot(const std::string& slot){return std::find(Slots.begin(),Slots.end(),slot)!=Slots.end();}
void planQuote(std::string& out,const std::string& input) {
 constexpr char Hex[]="0123456789abcdef";out+='"';
 for(unsigned char c:input){switch(c){case '"':out+="\\\"";break;case '\\':out+="\\\\";break;case '\b':out+="\\b";break;case '\f':out+="\\f";break;case '\n':out+="\\n";break;case '\r':out+="\\r";break;case '\t':out+="\\t";break;default:if(c<32){out+="\\u00";out+=Hex[c>>4];out+=Hex[c&15];}else out+=char(c);}}
 out+='"';
}
void planJson(std::string& out,const Value& value) {
 if(value.isString())planQuote(out,value.text());
 else if(value.isNumber())out+=std::to_string(value.integer());
 else if(value.isArray()){out+='[';bool comma=false;for(const auto& row:value.array()){if(comma)out+=',';comma=true;planJson(out,row);}out+=']';}
 else if(value.isObject()){out+='{';bool comma=false;for(const auto& [key,row]:value.object()){if(comma)out+=',';comma=true;planQuote(out,key);out+=':';planJson(out,row);}out+='}';}
 else out+="null";
}
std::string planRawJson(const Plan& value){std::string text;planJson(text,document(value));return text;}
constexpr char PlanAlphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
std::string planBase64(const std::string& input) {
 std::string out;unsigned bits=0;int count=0;for(unsigned char byte:input){bits=(bits<<8)|byte;count+=8;while(count>=6){count-=6;out+=PlanAlphabet[(bits>>count)&63];}}if(count)out+=PlanAlphabet[(bits<<(6-count))&63];return out;
}
double planPool(const reg::File& ai,int experience,int attribute,bool stamina) {
 std::array<double,5> v{25,30,50,1.1,1.61};for(size_t i=0;i<v.size();++i)v[i]=reg::value(ai,"RPG",std::string(stamina?"MP":"HP")+" Val "+std::to_string(i+1),v[i]);
 return double(attribute)/v[0]*v[1]*std::pow(double(v[3]),std::log(double(std::max(experience,1))/v[2])/std::log(double(v[4])));
}
}
Plan blank(std::string campaign){Plan out;out.campaign=std::move(campaign);return out;}
Value document(const Plan& input) {
 Value::Object skills;for(size_t i=0;i<Skills.size();++i)skills.emplace(Skills[i],input.skills[i]);
 Value::Array rows;for(const auto& entry:input.entries){Value::Array runes;for(const auto& rune:entry.runes)runes.emplace_back(rune);
  Value row=Value::Object{{"key",entry.key},{"variant",entry.variant},{"spell",entry.spell},{"runes",runes},{"count",entry.count}};if(entry.slot)row["slot"]=*entry.slot;rows.push_back(std::move(row));}
 return Value::Object{{"v",Version},{"campaign",input.campaign},{"strength",input.strength},{"dexterity",input.dexterity},{"intelligence",input.intelligence},{"experience",input.experience},{"skills",skills},{"entries",rows}};
}
std::optional<Plan> validate(const Value& input) {
 if(!input.isObject() || !input.get("v").isNumber() || input.get("v").number()!=Version || !input.get("campaign").isString())return {};
 const auto campaign=input.get("campaign").text();if(campaign!="cursed_lands" && campaign!="lost_in_astral")return {};
 auto out=blank(campaign);for(const auto& field:std::array<std::pair<const char*,int*>,4>{{{"strength",&out.strength},{"dexterity",&out.dexterity},{"intelligence",&out.intelligence},{"experience",&out.experience}}})
  if(input.has(field.first) && !planNumber(input.get(field.first),std::string(field.first)=="experience"?0:1,std::string(field.first)=="experience"?1000000000:100,*field.second))return {};
 const auto& skills=input.get("skills");const auto& entries=input.get("entries");if(!skills.isObject()||!entries.isArray()||entries.array().size()>Limit)return {};
 for(size_t i=0;i<Skills.size();++i)if(skills.has(Skills[i])&&!planNumber(skills.get(Skills[i]),0,100,out.skills[i]))return {};
 std::set<std::string> used;for(const auto& entry:entries.array()){
  if(!entry.isObject())return {};Entry row;
  if(!planString(entry,"key",512,row.key)||!planString(entry,"variant",512,row.variant)||!planString(entry,"spell",512,row.spell))return {};
  if(row.key.rfind("item/",0)!=0&&row.key.rfind("spell/",0)!=0)return {};
  if(entry.has("runes")){const auto& runes=entry.get("runes");if(!runes.isArray()||runes.array().size()>size_t(spells::MaxMods))return {};
   for(const auto& rune:runes.array()){if(!rune.isString()||planCharacters(rune.text())>32)return {};row.runes.push_back(rune.text());}}
  if(row.spell.empty()&&!row.runes.empty())return {};
  if(entry.has("count")&&!planNumber(entry.get("count"),1,99,row.count))return {};
  if(entry.has("slot")){const auto& slot=entry.get("slot");if(!slot.isString())return {};row.slot=slot.text();if(!row.slot->empty()&&(!planSlot(*row.slot)||!used.insert(*row.slot).second))return {};}
  out.entries.push_back(std::move(row));
 }
 if(planRawJson(out).size()>MaxLink*3/4)return {};return out;
}
std::string json(const Plan& input){const auto clean=validate(document(input));return clean?planRawJson(*clean):std::string();}
std::string encode(const Plan& input){return planBase64(json(input));}
std::optional<Plan> decode(std::string text,const JsonReader& parse) {
 if(const auto at=text.find("#build=");at!=std::string::npos){text.erase(0,at+7);if(const auto next=text.find("#build=");next!=std::string::npos)text.erase(next);}
 if(text.empty()||text.size()>MaxLink||text.size()%4==1||!parse)return {};
 std::string raw;unsigned bits=0;int count=0;for(char c:text){const auto found=std::find(std::begin(PlanAlphabet),std::end(PlanAlphabet)-1,c);if(found==std::end(PlanAlphabet)-1)return {};bits=(bits<<6)|unsigned(found-PlanAlphabet);count+=6;if(count>=8){count-=8;raw+=char((bits>>count)&255);}}
 const auto value=parse(raw);return value?validate(*value):std::nullopt;
}
// AUD-6bd9588: a plan past the payload budget encodes to nothing; its link would open an empty build, so there is
// none (the callers say the build is too large to share instead of copying a dead link).
std::string url(const Plan& value,const std::string& language){const auto payload=encode(value);if(payload.empty())return {};return "https://cursedlands.wwworm.com/wiki/?lang="+language+"&campaign="+value.campaign+"&page=mechanics%2Fplanning#build="+payload;}
std::string spell(const Entry& row){std::string out=row.spell;if(!row.runes.empty()){out+='{';for(size_t i=0;i<row.runes.size();++i){if(i)out+=';';out+=row.runes[i];}out+='}';}return out;}
std::string slotType(std::string slot){slot.erase(slot.find_last_not_of("12345678")+1);return slot;}
std::string articleKey(const Catalog& pages,const std::string& legacy) {
 if(pages.count(legacy))return legacy;auto key=browse::uriDecode(legacy);if(pages.count(key))return key;
 if(key.rfind("item/material.",0)==0){key="material/"+key.substr(14);if(pages.count(key))return key;}return {};
}
std::string entryType(const GameData& game,const Catalog& pages,const Entry& row) {
 if(articleKey(pages,row.key).empty())return {};if(row.key.rfind("spell/",0)==0)return "spell";if(!game.db)return {};
 const auto base=gear::itemId(play::parseStack(row.variant).id).first;
 if(game.db->find("weapons",base))return "weapon";
 if(const auto* armor=game.db->find("armors",base)){auto type=lower(Database::text(*armor,"type"));return type=="leggings"?"leggins":type;}
 return game.db->find("quick_items",base)?"quick":std::string();
}
void autoSlot(const GameData& game,const Catalog& pages,const Plan& plan,Entry& row) {
 row.slot="";const auto type=entryType(game,pages,row);for(const auto* slot:Slots){if(slotType(slot)!=type)continue;bool used=false;for(const auto& other:plan.entries)if(other.slot&&*other.slot==slot){used=true;break;}if(!used){row.slot=slot;return;}}
}
bool assignSlot(const GameData& game,const Catalog& pages,Plan& plan,int index,const std::string& slot) {
 if(index<0||size_t(index)>=plan.entries.size())return false;
 if(!slot.empty()&&(!planSlot(slot)||slotType(slot)!=entryType(game,pages,plan.entries[size_t(index)])))return false;
 if(!slot.empty())for(auto& row:plan.entries)if(row.slot&&*row.slot==slot)row.slot="";
 plan.entries[size_t(index)].slot=slot;return true;
}
Totals totals(const GameData& game,const Catalog& pages,const Plan& plan) {
 Totals out;out.health=planPool(game.ai,plan.experience,plan.strength,false);out.stamina=planPool(game.ai,plan.experience,plan.dexterity,true);out.capacity=plan.strength*12;
 const double skillVal1=reg::value(game.ai,"RPG","Skill Val 1",50),skillVal2=reg::value(game.ai,"RPG","Skill Val 2",5);
 for(int skill:plan.skills)out.training+=int(skillVal1*std::pow(1.61,double(skill)/skillVal2)-skillVal1);
 for(const auto& row:plan.entries){Row data;data.key=row.key;data.count=row.count;data.title=game.remake("Page unavailable");const auto key=articleKey(pages,row.key);
  const auto finish=[&]{out.rows.push_back(data);};
  if(key.empty() || (row.slot&&!row.slot->empty()&&slotType(*row.slot)!=entryType(game,pages,row))){finish();continue;}
  data.title=pages.at(key).title;const auto magic=spell(row);const auto parsed=variants::spellNumbers(game,magic);
  if(!magic.empty()&&(!parsed.valid||pages.count("spell/"+parsed.code)==0)){finish();continue;}
  if(row.key.rfind("item/",0)==0){
   if(!game.db||row.variant.rfind("bp:",0)==0){finish();continue;}
   const auto base=browse::uriDecode(row.key.substr(5));const bool craftable=constructor::craftable(game,row.key);bool allowed=false;
   if(craftable){const auto draft=constructor::open(game,row.key,row.variant);allowed=draft.mode==constructor::Mode::Item&&draft.item==row.variant;}
   else allowed=row.variant==variants::defaultItem(game,base);
   if(!allowed){finish();continue;}std::string id=row.variant;
   if(!magic.empty()){auto draft=constructor::open(game,row.key,row.variant);if(draft.mode!=constructor::Mode::Item||constructor::selectSpell(game,draft,magic)!=constructor::Result::Applied){finish();continue;}const auto result=constructor::inspect(game,draft);if(!result.applicable){finish();continue;}id=result.result;}
   data.title=variants::caption(pages,game,key,id,game.language);data.ready=true;out.weight+=play::itemWeight(*game.db,id)*row.count;out.value+=int64_t(shops::price(*game.db,id))*row.count;
   if(craftable){out.construction+=int64_t(int(shops::price(*game.db,id)*shops::DefaultCoef[shops::Constr]))*row.count;const auto material=gear::itemId(id).second;const auto materialKey="material/"+material;const auto found=pages.find(materialKey);
    if(found!=pages.end()){const auto legacyMaterial="item/"+browse::uriEncode("material."+material);auto existing=std::find_if(out.materials.begin(),out.materials.end(),[&](const auto& m){return m.key==legacyMaterial;});if(existing==out.materials.end()){out.materials.push_back({legacyMaterial,found->second.title,0});existing=out.materials.end()-1;}existing->count+=shops::components(*game.db,"bp:"+gear::itemId(id).first)*row.count;}}
  }else{
   if(magic.empty() || parsed.code!=browse::uriDecode(row.key.substr(6)).substr(0,browse::uriDecode(row.key.substr(6)).find('{'))){finish();continue;}
   const auto school=std::find(Skills.begin(),Skills.end(),parsed.school);const int skill=school==Skills.end()?0:plan.skills[size_t(school-Skills.begin())];data.ready=skill+plan.intelligence-25>=parsed.complexity&&out.stamina>=parsed.stamina;out.value+=int64_t(int(parsed.value))*row.count;
   auto context=browse::itemContext(*game.db,"spell:"+magic);Catalog one;const auto base=pages.find("spell/"+parsed.code);if(base!=pages.end())one.emplace(*base);if(browse::addContext(one,game,context))data.title=one.at(context.key).title;
  }
  data.valid=true;finish();
 }
 return out;
}
}
