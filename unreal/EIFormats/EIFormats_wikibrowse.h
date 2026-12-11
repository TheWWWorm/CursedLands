#pragma once
#include <map>
#include "EIFormats_wiki.h"
#include "EIFormats_wikinavigation.h"
#include "EIFormats_wikisearch.h"

namespace ei::wiki::browse {
std::string runeTitle(const GameData& game,const std::string& code);
using Aliases=std::map<std::string,std::vector<std::string>>;
std::string itemSubcategory(const Database& database,const std::string& specification);
// subtitles: the result rows' second lines by page key; WikiCatalog searches them too (PAR-1e19291).
std::vector<search::Document> documents(const Catalog& pages,const GameData& game,const Aliases& aliases={},const std::map<std::string,std::string>& subtitles={});
// A context carries the selected inventory specification separately from its
// family page. Constructed spells are validated by the ordinary constructor.
struct Context {std::string key,variant,spell;};
Context itemContext(const Database& database,const std::string& specification);
// WikiKnowledge.subtitles: the second line of a result row. The category; an item's
// type; a creature's health; a map's purpose and island; a quest's map (quest -> zone).
std::map<std::string,std::string> subtitles(const Catalog& pages,const GameData& game,const std::map<std::string,std::string>& questZones={});
// Adds only a validated transient spell page. Context variants never become
// ordinary search results and never change the loaded installation or globals.
bool addContext(Catalog& pages,const GameData& game,const Context& context);
}
