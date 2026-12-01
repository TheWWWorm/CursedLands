#include "EIFormats_wikinavigation.h"
#include <algorithm>
#include <cmath>

namespace ei::wiki::browse {
const std::vector<std::string>& categories() {
 static const std::vector<std::string> values={"All pages","Getting started","Characters","Allods","Maps","Quests","Items","Spells","Creatures","Materials","Runes","Game mechanics","Cut content"};
 return values;
}
const std::vector<Choice>& itemTypes() {
 static const std::vector<Choice> values={
  {"","All items"},{"weapon_sword","Swords"},{"weapon_axe","Axes"},{"weapon_dagger","Daggers"},
  {"weapon_spear","Spears"},{"weapon_hammer","Hammers"},{"weapon_bow","Bows"},{"weapon_crossbow","Crossbows"},
  {"armor_helm","Helmets"},{"armor_plate","Chest armour"},{"armor_leggins","Leggings"},
  {"armor_shirt","Shirts"},{"armor_pants","Trousers"},{"armor_gloves","Gloves"},{"armor_boots","Boots"},
  {"quest","Quest items"},{"wand","Wands"},{"potion","Potions"},{"loot","Trophies and valuables"},{"other","Other items"}};
 return values;
}
std::string subcategory(const ItemDescriptor& item) {
 if(item.table=="armors")return "armor_"+(item.armorSlot=="leggings"?"leggins":item.armorSlot);
 if(item.table=="weapons") {
  constexpr const char* types[]={"sword","axe","dagger","spear","hammer","bow","crossbow"};
  return item.weaponType>=0 && item.weaponType<7?std::string("weapon_")+types[item.weaponType]:"other";
 }
 if(item.table=="quest_items")return "quest";
 if(item.table=="loot_items")return "loot";
 if(item.wand)return "wand";
 return item.table=="quick_items"?"potion":"other";
}
std::string uriEncode(std::string_view value) {
 constexpr char hex[]="0123456789ABCDEF";std::string out;
 for(unsigned char c:value) {
  if((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='_' || c=='-' || c=='.' || c=='~')out+=char(c);
  else {out+='%';out+=hex[c>>4];out+=hex[c&15];}
 }
 return out;
}
std::string uriDecode(std::string_view value) {
 const auto digit=[](char c)->int {return c>='0' && c<='9'?c-'0':c>='A' && c<='F'?c-'A'+10:c>='a' && c<='f'?c-'a'+10:-1;};
 std::string out;
 for(size_t i=0;i<value.size();++i) {
  if(value[i]=='%' && i+2<value.size() && digit(value[i+1])>=0 && digit(value[i+2])>=0) {
   out+=char(digit(value[i+1])*16+digit(value[i+2]));i+=2;
  } else out+=value[i];
 }
 return out;
}
Route route(std::string_view value) {
 if(value.rfind("wiki://",0)==0)value.remove_prefix(7);
 else if(value.find("://")!=std::string_view::npos)return {};
 for(char c:value)if(c=='[' || c==']' || c=='\"' || c=='\'' || c=='<' || c=='>' || c=='\\' || static_cast<unsigned char>(c)<=32)return {};
 if(value.find("..")!=std::string_view::npos || value.empty())return {};
 const size_t split=value.find('?');
 Route out{std::string(value.substr(0,split)),{}};
 if(split!=std::string_view::npos) {
  const auto tail=value.substr(split+1);
  if(tail.rfind("version=",0)!=0 || tail.find('&')!=std::string_view::npos)return {};
  out.variant=uriDecode(tail.substr(8));
 }
 return out;
}
bool Filter::selectCategory(const std::string& value,bool clearQuery) {
 if(std::find(categories().begin(),categories().end(),value)==categories().end())return false;
 category=value;subcategory.clear();if(clearQuery)query.clear();return true;
}
bool Filter::selectSubcategory(const std::string& value) {
 if(category!="Items" || std::none_of(itemTypes().begin(),itemTypes().end(),[&](const Choice& row){return value==row.id;}))return false;
 subcategory=value;return true;
}
bool Filter::follow(const Route& destination) {
 return destination.key.rfind("category/",0)==0 && selectCategory(uriDecode(destination.key.substr(9)),true);
}
const Visit* History::current() const {return position>=0 && size_t(position)<visits.size()?&visits[size_t(position)]:nullptr;}
const Visit* History::navigate(std::string key,std::string variant,double currentScroll) {
 if(key.empty())return current();
 if(position>=0)visits[size_t(position)].scroll=std::isfinite(currentScroll)?std::max(0.0,currentScroll):0;
 if(!current() || current()->key!=key) {
  visits.resize(size_t(position+1));visits.push_back({std::move(key),std::move(variant),0});
  if(visits.size()>100)visits.erase(visits.begin());position=int(visits.size())-1;
 } else visits[size_t(position)].variant=std::move(variant);
 return current();
}
const Visit* History::step(int direction,double currentScroll) {
 if((direction!=-1 && direction!=1) || position+direction<0 || size_t(position+direction)>=visits.size())return nullptr;
 visits[size_t(position)].scroll=std::isfinite(currentScroll)?std::max(0.0,currentScroll):0;
 position+=direction;return current();
}
void History::clear(){visits.clear();position=-1;}
}
