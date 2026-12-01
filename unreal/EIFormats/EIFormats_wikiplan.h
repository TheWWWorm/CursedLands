#pragma once
#include "EIFormats_arena.h"
#include "EIFormats_wiki.h"
#include <string_view>

namespace ei::wiki::plan {
// The JSON adapter preserves types using the existing structured value model.
// No input JSON is evaluated and no campaign save data is acquired.
using Value=arena::Value;
constexpr int Version=1,Limit=32,MaxLink=24000;
extern const std::array<const char*,6> Skills;
extern const std::array<const char*,23> Slots;
struct Entry {
 std::string key,variant,spell;std::vector<std::string> runes;
 int count=1;std::optional<std::string> slot;
};
struct Plan {
 std::string campaign;
 int strength=25,dexterity=25,intelligence=25,experience=50000;
 std::array<int,6> skills{};std::vector<Entry> entries;
};
Plan blank(std::string campaign);
std::optional<Plan> validate(const Value& document);
Value document(const Plan& plan);
std::string json(const Plan& plan);
std::string encode(const Plan& plan);
using JsonReader=std::function<std::optional<Value>(std::string_view)>;
std::optional<Plan> decode(std::string text,const JsonReader& parse);
std::string url(const Plan&,const std::string& language);
std::string spell(const Entry&);
std::string slotType(std::string slot);
// Legacy Godot links use encoded item/material.*; native article keys remain
// stable. Resolve them at the read-only catalog boundary rather than rewriting
// an imported document or changing existing article/history keys.
std::string articleKey(const Catalog&,const std::string& legacyKey);
std::string entryType(const GameData&,const Catalog&,const Entry&);
void autoSlot(const GameData&,const Catalog&,const Plan&,Entry&);
bool assignSlot(const GameData&,const Catalog&,Plan&,int index,const std::string& slot);
struct Row {std::string key,title;int count=1;bool valid=false,ready=false;};
struct Material {std::string key,title;int count=0;};
struct Totals {
 double weight=0,health=0,stamina=0;int capacity=0;
 int64_t value=0,construction=0,training=0;
 std::vector<Row> rows;std::vector<Material> materials;
};
Totals totals(const GameData&,const Catalog&,const Plan&);
}
