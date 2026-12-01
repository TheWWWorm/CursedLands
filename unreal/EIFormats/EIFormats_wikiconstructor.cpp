#include "EIFormats_wikiconstructor.h"
#include "EIFormats_wikibrowse.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include <algorithm>

namespace ei::wiki::constructor {
namespace {
std::string constructorFirstLine(const std::string& text) {
 auto line=text.substr(0,text.find('\n'));const auto first=line.find_first_not_of(" \r\t"),last=line.find_last_not_of(" \r\t");
 return first==std::string::npos?std::string():line.substr(first,last-first+1);
}
std::string constructorMagic(std::string specification) {
 if(specification.rfind("spell:",0)==0 || specification.rfind("keystone:",0)==0)specification.erase(0,specification.find(':')+1);
 return lower(specification);
}
bool constructorItemFits(const GameData& game,const std::string& key,const std::string& item) {
 if(!craftable(game,key) || item.rfind("bp:",0)==0 || item!=shops::plain(item))return false;
 const auto parts=gear::itemId(item);
 return browse::uriDecode(itemKey(item))==browse::uriDecode(key) && shops::materialFits(*game.db,"bp:"+parts.first,parts.second);
}
std::string constructorMaterialTitle(const Catalog& pages,const GameData& game,const std::string& material) {
 if(const auto page=pages.find("material/"+material);page!=pages.end())return page->second.title;
 std::string name=material;std::replace(name.begin(),name.end(),' ','_');
 const auto authored=constructorFirstLine(game.text("material "+name));if(!authored.empty())return authored;
 if(material=="troll_green2" || material=="troll_blue2" || material=="tiger_hide2") {
  const auto parent=constructorFirstLine(game.text("material "+name.substr(0,name.size()-1)));
  if(!parent.empty()){auto label=game.remake("%s (variant %d)");const auto text=label.find("%s");if(text!=std::string::npos)label.replace(text,2,parent);const auto number=label.find("%d");if(number!=std::string::npos)label.replace(number,2,"2");return label;}
 }
 return variants::text("Material",game.language);
}
void constructorSort(std::vector<Choice>& choices) {
 std::stable_sort(choices.begin(),choices.end(),[](const auto& a,const auto& b){return search::naturalCompare(a.title,b.title)<0;});
}
}
bool craftable(const GameData& game,const std::string& key) {
 if(!game.db || key.rfind("item/",0)!=0)return false;
 const auto base=browse::uriDecode(key.substr(5));
 if(!shops::validBlueprint(*game.db,"bp:"+base))return false;
 std::string archive=base;std::replace(archive.begin(),archive.end(),' ','_');
 const auto recipe=constructorFirstLine(game.text("instr "+archive));
 return !recipe.empty() && recipe.find('_')==std::string::npos;
}
Draft open(const GameData& game,const std::string& key,const std::string& selected) {
 if(!game.db)return {};
 if(key.rfind("item/",0)==0) {
  if(!craftable(game,key))return {};
  const auto value=selected.empty()?variants::defaultItem(game,browse::uriDecode(key.substr(5))):play::parseStack(selected).id;
  const auto plain=shops::plain(value);if(!constructorItemFits(game,key,plain))return {};
  const auto magic=shops::spellOf(value);
  if(!magic.empty() && !variants::spellNumbers(game,magic).valid)return {};
  return {Mode::Item,key,plain,magic};
 }
 if(key.rfind("spell/",0)==0) {
  const auto magic=constructorMagic(selected.empty()?browse::uriDecode(key.substr(6)):selected);
  if(!variants::spellNumbers(game,magic).valid)return {};
  return {Mode::Spell,key,{},magic};
 }
 return {};
}
std::vector<Choice> materials(const Catalog& pages,const GameData& game,const Draft& draft) {
 std::vector<Choice> out;if(draft.mode!=Mode::Item || !craftable(game,draft.page))return out;
 const auto base=browse::uriDecode(draft.page.substr(5));
 for(const auto& material:shops::materialsFor(*game.db,"bp:"+base)) {
  out.push_back({base+"."+material,constructorMaterialTitle(pages,game,material),true});
 }
 return out;
}
std::vector<Choice> spells(const Catalog& pages,const GameData& game) {
 std::vector<Choice> out;
 for(const auto& [key,page]:pages)if(key.rfind("spell/",0)==0 && page.listed) {
  const auto id=browse::uriDecode(key.substr(6));
  if(id.find('{')==std::string::npos && variants::spellNumbers(game,id).valid)out.push_back({id,page.title,true});
 }
 constructorSort(out);return out;
}
std::vector<Choice> runes(const Catalog& pages,const GameData& game,const Draft& draft) {
 std::vector<Choice> out;if(!game.db || draft.mode==Mode::None)return out;
 const bool validSpell=variants::spellNumbers(game,draft.spell).valid;const int installed=int(ei::spells::modsOf(draft.spell).size());
 for(const auto& [key,page]:pages)if(key.rfind("rune/",0)==0 && page.listed) {
  const auto code=browse::uriDecode(key.substr(5));
  if(game.text("modifier "+code).empty() || !ei::spells::modRow(*game.db,code))continue;
  out.push_back({code,page.title,validSpell && ei::spells::constrRuneFits(*game.db,draft.spell,installed,code)});
 }
 constructorSort(out);return out;
}
Result selectMaterial(const GameData& game,Draft& draft,const std::string& item) {
 if(draft.mode!=Mode::Item)return Result::InvalidDraft;
 if(!constructorItemFits(game,draft.page,item))return Result::InvalidMaterial;
 draft.item=item;return Result::Applied;
}
Result selectSpell(const GameData& game,Draft& draft,const std::string& specification) {
 if(draft.mode==Mode::None)return Result::InvalidDraft;
 const auto magic=constructorMagic(specification);
 if(magic.empty() && draft.mode!=Mode::Item)return Result::UnknownSpell;
 if(!magic.empty() && !variants::spellNumbers(game,magic).valid)return Result::UnknownSpell;
 draft.spell=magic;return Result::Applied;
}
Result addRune(const GameData& game,Draft& draft,const std::string& rune) {
 if(draft.mode==Mode::None || draft.spell.empty() || !game.db)return Result::InvalidDraft;
 if(!variants::spellNumbers(game,draft.spell).valid || !ei::spells::constrRuneFits(*game.db,draft.spell,int(ei::spells::modsOf(draft.spell).size()),rune))return Result::IncompatibleRune;
 draft.spell=ei::spells::withMod(*game.db,draft.spell,rune);return Result::Applied;
}
Result removeRune(const GameData& game,Draft& draft,int index) {
 if(draft.mode==Mode::None || !variants::spellNumbers(game,draft.spell).valid)return Result::InvalidDraft;
 auto runes=ei::spells::modsOf(draft.spell);if(index<0 || size_t(index)>=runes.size())return Result::InvalidIndex;
 runes.erase(runes.begin()+index);std::string magic=draft.spell.substr(0,draft.spell.find('{'));
 if(!runes.empty()){magic+='{' ;for(size_t at=0;at<runes.size();++at){if(at)magic+=';';magic+=runes[at];}magic+='}';}
 draft.spell=magic;return Result::Applied;
}
Result resetRunes(const GameData& game,Draft& draft) {
 if(draft.mode==Mode::None)return Result::InvalidDraft;
 if(draft.spell.empty() && draft.mode==Mode::Item)return Result::Applied;
 if(!variants::spellNumbers(game,draft.spell).valid)return Result::UnknownSpell;
 draft.spell=draft.spell.substr(0,draft.spell.find('{'));return Result::Applied;
}
Inspection inspect(const GameData& game,const Draft& draft) {
 Inspection out;if(!game.db || draft.mode==Mode::None)return out;
 if(!draft.spell.empty()) {
  out.draftSpell=variants::spellNumbers(game,draft.spell);if(!out.draftSpell.valid)return out;
  out.baseSpell=variants::spellNumbers(game,draft.spell.substr(0,draft.spell.find('{')));
 }
 if(draft.mode==Mode::Spell) {
  if(!out.draftSpell.valid)return out;out.valid=out.applicable=true;out.result=draft.spell;out.baseValue=int(out.baseSpell.value);out.value=int(out.draftSpell.value);return out;
 }
 if(!constructorItemFits(game,draft.page,draft.item))return out;
 out.valid=true;out.item=variants::itemNumbers(game,draft.item);out.components=out.item.components;
 out.applicable=draft.spell.empty() || shops::canEnchant(*game.db,draft.item,draft.spell);
 out.result=out.applicable?draft.item+(draft.spell.empty()?std::string():"|"+draft.spell):std::string();
 out.baseValue=shops::price(*game.db,draft.item);out.baseConstruction=int(double(out.baseValue)*shops::DefaultCoef[shops::Constr]);
 if(out.applicable){out.value=shops::price(*game.db,out.result);out.construction=int(double(out.value)*shops::DefaultCoef[shops::Constr]);}return out;
}
}
