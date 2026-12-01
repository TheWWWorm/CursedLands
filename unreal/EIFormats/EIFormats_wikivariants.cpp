#include "EIFormats_wikivariants.h"
#include "EIFormats_shops.h"
#include "EIFormats_wikinavigation.h"
#include "EIFormats_wikibrowse.h"
#include "EIFormats_wikivariants_text.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace ei::wiki::variants {
ItemNumbers itemNumbers(const GameData& game,const std::string& specification) {
 ItemNumbers out;if(!game.db)return out;
 const auto& db=*game.db;std::string id=play::parseStack(specification).id;
 out.blueprint=id.rfind("bp:",0)==0;if(out.blueprint)id.erase(0,3);
 const auto parts=gear::itemId(id);out.base=parts.first;out.material=parts.second;
 const DbRow* prototype=nullptr;
 for(const char* table:{"weapons","armors","quick_items","quest_items","loot_items"})
  if((prototype=db.find(table,out.base))) {out.weapon=std::string(table)=="weapons";out.armor=std::string(table)=="armors";break;}
 if(!prototype)return out;out.valid=true;
 out.spell=shops::spellOf(id);
 out.components=shops::components(db,"bp:"+out.base);
 if(out.blueprint)return out;
 out.weight=play::itemWeight(db,id);out.value=shops::price(db,id);
 out.durability=play::itemMaxDurability(db,id);out.slots=shops::slots(db,id);out.energy=shops::energy(db,id);
 if(out.weapon) {
  const auto* material=db.find("materials",out.material);
  const double multiplier=material?Database::number(*material,"damage",1):1;
  const double minimum=Database::number(*prototype,"min_damage",1)*multiplier;
  out.minimum=float(minimum); // Godot Items.damage returns a float32 Vector2.
  out.maximum=float(minimum+Database::number(*prototype,"max_damage",1)*multiplier);
  out.attack=Database::number(*prototype,"attack");out.defence=Database::number(*prototype,"defence");out.range=Database::number(*prototype,"range");
  const auto types=Database::floats(*prototype,"damage");
  for(size_t type=0;type<types.size() && type<7;++type)out.damageTypes[type]=types[type];
 }
 if(out.armor){out.primary=play::armorLayer(db,id,0);out.secondary=play::armorLayer(db,id,1);}
 return out;
}
namespace {
std::string variantTrim(const std::string& value) {
 const auto begin=value.find_first_not_of(" \r\n\t"),end=value.find_last_not_of(" \r\n\t");
 return begin==std::string::npos?std::string():value.substr(begin,end-begin+1);
}
std::string variantArchiveName(std::string id){std::replace(id.begin(),id.end(),' ','_');return id;}
std::string variantFirstLine(const std::string& value){return variantTrim(value.substr(0,value.find('\n')));}
std::string variantProse(const std::string& value) {
 const auto at=value.find('\n');return at==std::string::npos?std::string():variantTrim(value.substr(at+1));
}
std::string variantNumber(double value) {
 std::ostringstream out;out.imbue(std::locale::classic());out<<std::fixed<<std::setprecision(3)<<value;
 std::string result=out.str();while(!result.empty() && result.back()=='0')result.pop_back();
 if(!result.empty() && result.back()=='.')result.pop_back();return result=="-0"?"0":result;
}
}
std::string defaultItem(const GameData& game,const std::string& prototype) {
 if(!game.db)return {};const auto base=gear::itemId(prototype).first;const auto& db=*game.db;
 const DbRow* row=nullptr;std::string table,prefix;
 for(const auto& pair:std::vector<std::pair<const char*,const char*>>{{"weapons","weapon"},{"armors","armor"},
  {"quick_items","qitem"},{"quest_items","questitem"},{"loot_items","litem"}})
  if((row=db.find(pair.first,base))){table=pair.first;prefix=pair.second;break;}
 if(!row)return {};
 std::vector<std::string> family;
 for(const auto& material:shops::materialsFor(db,"bp:"+base))family.push_back(base+"."+material);
 if(family.empty())family.push_back(base);
 const auto recipe=variantFirstLine(game.text("instr "+variantArchiveName(base)));
 if(shops::hasBlueprint(table,*row) && !recipe.empty() && recipe.find('_')==std::string::npos)return family.front();
 // Fixed story equipment: first authored material caption, then the first
 // canonical version worn by a database creature, then the first material.
 for(const auto& choice:family) {
  const auto parts=gear::itemId(choice);
  for(const auto& key:{prefix+" "+variantArchiveName(base)+" "+variantArchiveName(parts.second),prefix+" "+variantArchiveName(base)}) {
   const auto name=variantFirstLine(game.text(key));if(!name.empty() && name.find('_')==std::string::npos)return choice;
  }
 }
 for(const auto& creature:db.table("monster_prototypes")) {
  const auto wears=creature.find("wears");if(wears==creature.end())continue;
  for(const auto& raw:wears->second.strings) {
   const auto worn=shops::plain(play::parseStack(raw).id);
   if(gear::itemId(worn).first==base)return worn;
  }
 }
 return family.front();
}
SpellNumbers spellNumbers(const GameData& game,const std::string& specification) {
 SpellNumbers out;if(!game.db)return out;
 std::string id=specification;
 if(id.rfind("spell:",0)==0 || id.rfind("keystone:",0)==0)id.erase(0,id.find(':')+1);
 const auto spell=spells::parse(*game.db,id);
 if(!spell.proto || spell.mods.size()>size_t(spells::MaxMods))return out;
 int installed=0;
 for(const auto& rune:spell.mods)if(!spells::constrRuneFits(*game.db,spell.code,installed++,rune))return out;
 out.valid=true;out.code=spell.code;out.school=spells::school(spell.subtype);out.runes=spell.mods;
 out.power=spell.effect;out.stamina=spell.mana;out.complexity=spell.complex;
 out.range=spell.range;out.area=spell.area;out.radius=spell.radius;out.duration=spell.duration;
 out.value=spell.price;out.targets=spell.targets;out.point=spell.point;out.flags=spell.flags;out.filter=spell.filter;
 return out; // No pointer to a borrowed database row escapes this view.
}
MaterialNumbers materialNumbers(const GameData& game,const std::string& material) {
 MaterialNumbers out;if(!game.db)return out;
 const auto* row=game.db->find("materials",material);if(!row)return out;out.valid=true;
 out.damage=Database::number(*row,"damage");out.weight=Database::number(*row,"weight");
 out.durability=Database::number(*row,"durability");out.value=Database::number(*row,"price");
 out.energy=Database::number(*row,"mana");out.slots=Database::number(*row,"slots");out.skill=Database::number(*row,"skill");
 const auto values=Database::floats(*row,"resist");for(size_t at=0;at<7 && at<values.size();++at)out.resist[at]=values[at];
 return out;
}
std::string text(const std::string& key,const std::string& language) {
 for(const auto& row:detail::VariantTexts)if(key==row.key)return language=="ru"?row.ru:language=="de"?row.de:key;
 return key;
}
std::string caption(const Catalog& pages,const GameData& game,const std::string& key,const std::string& specification,const std::string& language) {
 const auto page=pages.find(key);if(page==pages.end())return {};
 if(key.rfind("item/",0)!=0 || !game.db)return page->second.title;
 const auto lang=language.empty()?game.language:language;
 const auto numbers=itemNumbers(game,specification);if(!numbers.valid)return page->second.title;
 if(numbers.blueprint) {
  std::string result=text("Blueprint: %s",lang);const auto at=result.find("%s");
  if(at!=std::string::npos)result.replace(at,2,page->second.title);return result;
 }
 const auto& db=*game.db;const DbRow* row=nullptr;std::string table,prefix;
 for(const auto& entry:std::vector<std::pair<const char*,const char*>>{{"weapons","weapon"},{"armors","armor"},{"quick_items","qitem"},{"quest_items","questitem"},{"loot_items","litem"}})
  if((row=db.find(entry.first,numbers.base))){table=entry.first;prefix=entry.second;break;}
 const auto recipe=variantFirstLine(game.text("instr "+variantArchiveName(numbers.base)));
 const bool craftable=row && shops::hasBlueprint(table,*row) && !recipe.empty() && recipe.find('_')==std::string::npos;
 std::string result=page->second.title;
 if(craftable) {
  for(const auto& archiveKey:{prefix+" "+variantArchiveName(numbers.base)+" "+variantArchiveName(numbers.material),prefix+" "+variantArchiveName(numbers.base)}) {
   const auto authored=variantFirstLine(game.text(archiveKey));if(!authored.empty()){result=authored;break;}
  }
  if(!numbers.material.empty()) {
   const auto material=pages.find("material/"+numbers.material);
   const auto name=material==pages.end()?text("Material",lang):material->second.title;
   if(search::normalize(result).find(search::normalize(name))==std::string::npos)result+=" · "+name;
  }
 }
 if(!numbers.spell.empty()) {
  const auto context=browse::itemContext(db,"spell:"+numbers.spell);
  const auto code=numbers.spell.substr(0,numbers.spell.find('{'));
  if(const auto base=pages.find("spell/"+code);base!=pages.end()) {
   Catalog spellPages;spellPages.emplace(base->first,base->second);
   if(browse::addContext(spellPages,game,context))result+=" · "+spellPages.at(context.key).title;
  }
 }
 return result;
}
std::optional<std::string> body(const GameData& game,const std::string& key,const std::string& selected,const std::string& language) {
 const auto slash=key.find('/');if(slash==std::string::npos)return {};
 const std::string kind=key.substr(0,slash),value=browse::uriDecode(key.substr(slash+1)),lang=language.empty()?game.language:language;
 std::string out;
 const auto row=[&](const char* name,double number){if(!out.empty())out+='\n';out+=text(name,lang)+": "+variantNumber(number);};
 const auto section=[&](const char* name,const std::array<float,7>& values,bool percentage=false) {
  if(!out.empty())out+="\n\n";out+=text(name,lang);
  const char* types[]={"Piercing","Slashing","Crushing","Fire","Acid","Lightning","General"};
  for(size_t at=0;at<7;++at)if(std::fabs(values[at])>=.00001f){row(types[at],values[at]*(percentage?100:1));if(percentage)out+='%';}
 };
 if(kind=="item") {
  const std::string id=selected.empty()?defaultItem(game,value):selected;const auto numbers=itemNumbers(game,id);
  if(!numbers.valid)return {};out=play::itemFlavor(game,id);
  if(numbers.blueprint){row("Components",numbers.components);return out;}
  if(numbers.weapon) {
   if(!out.empty())out+='\n';out+=text("Damage",lang)+": "+variantNumber(numbers.minimum)+"–"+variantNumber(numbers.maximum);
   row("Attack rating",numbers.attack);row("Defense rating",numbers.defence);row("Range",numbers.range);
  }
  row("Weight",numbers.weight);row("Base value",numbers.value);row("Durability",numbers.durability);
  row("Rune slots",numbers.slots);row("Charge capacity",numbers.energy);
  if(numbers.weapon)section("Damage types",numbers.damageTypes,true);
  if(numbers.armor){section("Armor: primary coverage",numbers.primary);section("Armor: secondary coverage",numbers.secondary);}
  return out;
 }
 if(kind=="spell") {
  const auto numbers=spellNumbers(game,selected.empty()?value:selected);if(!numbers.valid)return {};
  out=variantProse(game.text("spell "+numbers.code));
  row("Power",numbers.power);row("Stamina cost",numbers.stamina);row("Complexity",numbers.complexity);
  row("Range",numbers.range);row("Area",numbers.area);row("Radius",numbers.radius);row("Duration (ticks)",numbers.duration);
  row("Targets",numbers.targets);row("Base value",numbers.value);return out;
 }
 if(kind=="material") {
  const auto numbers=materialNumbers(game,value);if(!numbers.valid)return {};
  out=variantProse(game.text("material "+variantArchiveName(value)));
  row("Damage multiplier",numbers.damage);row("Weight multiplier",numbers.weight);row("Durability multiplier",numbers.durability);
  row("Base value",numbers.value);row("Charge capacity",numbers.energy);row("Rune slots",numbers.slots);row("Required skill",numbers.skill);
  section("Resistance multipliers",numbers.resist);return out;
 }
 return {};
}
void replaceComputed(Catalog& pages,const GameData& game,const std::string& language) {
 for(auto& [key,page]:pages)if(auto rendered=body(game,key,{},language))page.body=std::move(*rendered);
}
}
