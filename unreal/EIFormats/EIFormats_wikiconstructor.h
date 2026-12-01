#pragma once
#include "EIFormats_wikivariants.h"

namespace ei::wiki::constructor {
enum class Mode { None, Item, Spell };
enum class Result { Applied, InvalidDraft, InvalidMaterial, UnknownSpell, IncompatibleRune, InvalidIndex };
struct Draft { Mode mode=Mode::None;std::string page,item,spell; };
struct Choice {std::string id,title;bool enabled=true;};
struct Inspection {
 bool valid=false,applicable=false;
 std::string result;
 int components=0,baseValue=0,baseConstruction=0,value=0,construction=0;
 variants::ItemNumbers item;
 variants::SpellNumbers baseSpell,draftSpell;
};
// Reference-only constructor: no inventory/shop/global/state/renderer ownership.
bool craftable(const GameData& game,const std::string& key);
Draft open(const GameData& game,const std::string& key,const std::string& selected={});
std::vector<Choice> materials(const Catalog& pages,const GameData& game,const Draft& draft);
std::vector<Choice> spells(const Catalog& pages,const GameData& game);
std::vector<Choice> runes(const Catalog& pages,const GameData& game,const Draft& draft);
Result selectMaterial(const GameData& game,Draft& draft,const std::string& item);
Result selectSpell(const GameData& game,Draft& draft,const std::string& spell);
Result addRune(const GameData& game,Draft& draft,const std::string& rune);
Result removeRune(const GameData& game,Draft& draft,int index);
Result resetRunes(const GameData& game,Draft& draft);
Inspection inspect(const GameData& game,const Draft& draft);
}
