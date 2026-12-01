#pragma once
#include "EIFormats_wiki.h"
#include <optional>

namespace ei::wiki::variants {
// Numerical reference views use only the selected source. UI formatting and
// captions stay separate, so original/Godot vectors can compare every field.
struct ItemNumbers {
 bool valid=false,blueprint=false,weapon=false,armor=false;
 std::string base,material,spell;
 double minimum=0,maximum=0,attack=0,defence=0,range=0;
 double weight=0,value=0,durability=0,slots=0,energy=0,components=0;
 std::array<float,7> primary{},secondary{},damageTypes{};
};
ItemNumbers itemNumbers(const GameData& game,const std::string& specification);
// Mirrors WikiCatalog._prepare_items' first fixed/craftable family choice.
std::string defaultItem(const GameData& game,const std::string& prototype);
struct SpellNumbers {
 bool valid=false,point=false;
 std::string code,school;
 std::vector<std::string> runes;
 double power=0,stamina=0,complexity=0,range=0,area=0,radius=0,duration=0,value=0;
 int targets=0;
 uint32_t flags=0,filter=0;
};
SpellNumbers spellNumbers(const GameData& game,const std::string& specification);
struct MaterialNumbers {
 bool valid=false;
 double damage=0,weight=0,durability=0,value=0,energy=0,slots=0,skill=0;
 std::array<float,7> resist{};
};
MaterialNumbers materialNumbers(const GameData& game,const std::string& material);
std::string text(const std::string& key,const std::string& language);
// WikiCatalog.display_item_title: selected variants use safe family captions,
// authored material names and validated rune titles, never gameplay ID fallback.
std::string caption(const Catalog& pages,const GameData& game,const std::string& key,
 const std::string& specification,const std::string& language={});
// Rebuild from archive prose and typed calculations; never strip label-looking
// lines from mod prose or append selected values to an old generated body.
std::optional<std::string> body(const GameData& game,const std::string& key,
 const std::string& selected={},const std::string& language={});
void replaceComputed(Catalog& pages,const GameData& game,const std::string& language={});
}
