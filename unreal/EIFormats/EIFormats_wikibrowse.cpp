#include "EIFormats_wikibrowse.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include <algorithm>
#include <iomanip>
#include <locale>
#include <sstream>

namespace ei::wiki::browse {
namespace {
std::string wikiBrowseNumber(double value){std::ostringstream stream;stream.imbue(std::locale::classic());stream<<std::setprecision(6)<<value;return stream.str();}
std::string wikiBrowseRuneTitle(const GameData& game,const std::string& code) {
 std::string title=game.text("modifier "+code);title=title.substr(0,title.find('\n'));
 const auto first=title.find_first_not_of(" \r\t"),last=title.find_last_not_of(" \r\t");
 if(first!=std::string::npos)return title.substr(first,last-first+1);
 const auto* row=spells::modRow(*game.db,code);
 const auto formatted=[&](const char* key,const std::string& value){std::string out=game.remake(key);const auto at=out.find('%');if(at!=std::string::npos)out.replace(at,2,value);return out;};
 if(code.rfind("ee",0)==0)return formatted("Scripted power modifier (%s)",wikiBrowseNumber(row?Database::number(*row,"value"):0));
 if(code.size()>1 && code[0]=='c' && std::all_of(code.begin()+1,code.end(),[](char c){return c>='0' && c<='9';}))
  return formatted("Scripted target modifier (%s)",wikiBrowseNumber(row?Database::number(*row,"value"):0));
 const auto name=row?Database::text(*row,"name"):std::string();
 // These are the unnamed original constructor runes whose database names
 // WikiCatalog recognizes through RemakeText. A translated mod name also
 // qualifies; arbitrary raw modifier IDs never become a display caption.
 const std::vector<std::string> known={"Cut Effect","Cut Duration","Effect 1","Effect 2","Effect 3","Effect 4","Effect 5","Color 1","Color 2","Color 3","Color 4","Color 5"};
 if(!name.empty() && (game.remake(name)!=name || std::find(known.begin(),known.end(),name)!=known.end()))return game.remake(name);
 int ordinal=1;for(const auto& candidate:game.db->table("spell_modifiers")){if(&candidate==row)break;++ordinal;}
 return formatted("Rune %d",std::to_string(ordinal));
}
}
std::string runeTitle(const GameData& game,const std::string& code){return wikiBrowseRuneTitle(game,code);}
std::string itemSubcategory(const Database& database,const std::string& specification) {
 std::string id=play::parseStack(specification).id;
 if(id.rfind("bp:",0)==0)id.erase(0,3);
 const auto base=gear::itemId(id).first;
 for(const char* table:{"weapons","armors","quick_items","quest_items","loot_items"}) {
  if(const auto* row=database.find(table,base))return subcategory({table,lower(Database::text(*row,"type")),
   int(Database::number(*row,"type_id",-1)),shops::isWand(database,id)});
 }
 return "other";
}
std::vector<search::Document> documents(const Catalog& pages,const GameData& game,const Aliases& aliases,const std::map<std::string,std::string>& subtitles) {
 std::vector<search::Document> out;out.reserve(pages.size());
 for(const auto& [key,page]:pages) {
  const auto split=key.find('/');const std::string kind=key.substr(0,split),value=uriDecode(split==std::string::npos?std::string():key.substr(split+1));
  search::Document row{key,page.title,page.body+" "+game.remake(page.category),page.category,"",kind,{},page.listed};
  if(const auto line=subtitles.find(key);line!=subtitles.end())row.text+=" "+line->second;  // wiki_catalog.gd: title + subtitle
  if(game.db && kind=="item") {
   row.subcategory=itemSubcategory(*game.db,value);
   for(const auto& choice:itemTypes())if(row.subcategory==choice.id)row.text+=" "+game.remake(choice.label);
   for(const auto& material:shops::materialsFor(*game.db,"bp:"+value))row.text+=" "+play::itemTitle(game,value+"."+material);
  }
  if(const auto found=aliases.find(key);found!=aliases.end())row.aliases=found->second;
  out.push_back(std::move(row));
 }
 return out;
}
std::map<std::string,std::string> subtitles(const Catalog& pages,const GameData& game,const std::map<std::string,std::string>& questZones) {
 std::map<std::string,std::string> out;
 const auto campaign=daylight::parseCampaign(game.text("map.txt"));
 const std::string dot=" \xc2\xb7 ";
 for(const auto& [key,page]:pages) {
  const auto split=key.find('/');const std::string kind=key.substr(0,split),value=uriDecode(split==std::string::npos?std::string():key.substr(split+1));
  std::string line=game.remake(page.category);
  if(game.db && kind=="item") {
   const std::string type=itemSubcategory(*game.db,value);
   line=game.remake("Other items");
   for(const auto& choice:itemTypes())if(type==choice.id)line=game.remake(choice.label);
  } else if(game.db && kind=="creature") {
   if(const auto* row=game.db->find("monster_prototypes",value)) {
    line+=dot+game.remake("Health")+" "+wikiBrowseNumber(Database::number(*row,"hp",0));
   }
  } else if(kind=="map") {
   if(const auto* zone=campaign.zone(value)) {
    line+=dot+game.remake(zone->type=="brief"?"Camp":"Exploration");
    if(!zone->allod.empty()) {
     const std::string island=game.text("allod "+zone->allod);
     if(!island.empty())line+=dot+island.substr(0,island.find('\n'));
    }
   }
  }
  out[key]=std::move(line);
 }
 for(const auto& [quest,zone]:questZones) {
  const std::string key="quest/"+quest;
  const auto map=pages.find("map/"+zone);
  if(out.count(key) && map!=pages.end()) out[key]=game.remake("Quests")+dot+map->second.title;
 }
 return out;
}
Context itemContext(const Database& database,const std::string& specification) {
 std::string id=specification;
 if(id.rfind("belt:",0)==0)id.erase(0,5);
 id=play::parseStack(id).id;
 if(id.rfind("spell:",0)==0 || id.rfind("keystone:",0)==0) {
  const auto magic=id.substr(id.find(':')+1);const auto code=magic.substr(0,magic.find('{'));
  if(!play::spellPrototype(database,code))return {};
  const auto mods=spells::modsOf(magic);if(mods.size()>size_t(spells::MaxMods))return {};
  std::string built=code;
  for(const auto& rune:mods) {
   if(!spells::constrRuneFits(database,code,int(spells::modsOf(built).size()),rune))return {};
   built=spells::withMod(database,built,rune);
  }
  // Native catalog keys historically keep the readable code unescaped. The
  // transient key is encoded consistently with Godot; the base remains stable.
  return {mods.empty()?"spell/"+code:"spell/"+uriEncode(built),{},built};
 }
 if(id.rfind("rune:",0)==0)return spells::modRow(database,id.substr(5))?Context{"rune/"+id.substr(5),{},{}}:Context{};
 const std::string key=itemKey(id);
 return {key,id,{}};
}
bool addContext(Catalog& pages,const GameData& game,const Context& context) {
 if(context.key.empty())return false;
 if(context.spell.empty())return pages.count(context.key)!=0;
 if(!game.db)return false;
 const auto validated=itemContext(*game.db,"spell:"+context.spell);
 if(validated.key!=context.key || validated.spell!=context.spell)return false;
 if(pages.count(context.key))return true;
 const auto magic=spells::parse(*game.db,context.spell);
 const auto base=pages.find("spell/"+magic.code);
 if(base==pages.end())return false;
 Article page=base->second;page.key=context.key;page.listed=false;
 page.title=base->second.title;
 std::vector<std::pair<std::string,int>> names;
 for(const auto& rune:magic.mods) {
  const auto title=wikiBrowseRuneTitle(game,rune);
  auto found=std::find_if(names.begin(),names.end(),[&](const auto& row){return row.first==title;});
  if(found==names.end())names.push_back({title,1});else ++found->second;
 }
 if(!names.empty()) {
  page.title+=" (";bool first=true;
  for(const auto& [name,count]:names){if(!first)page.title+=", ";page.title+=name;if(count>1)page.title+=" ×"+std::to_string(count);first=false;}
  page.title+=")";
 }
 page.body+="\n\n"+game.remake("Stamina cost")+": "+wikiBrowseNumber(magic.mana)+"\n"+game.remake("Range")+": "+wikiBrowseNumber(magic.range)
  +"\n"+game.remake("Complexity")+": "+wikiBrowseNumber(magic.complex);
 page.related.push_back(base->first);pages.emplace(page.key,std::move(page));return true;
}
}
