#pragma once
// WikiCut.gd: models, colours, creatures and equipment present in the loaded data but not used by
// the campaign's maps. Every list is calculated from the installed archives and map records.
#include "EIFormats_wiki.h"
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ei::wiki::cut {
struct Palette { std::string texture, race, prototype; };
struct Face { std::string id, mask; int skin = 0; std::string prototype; bool portrait = false; };
struct ItemModel { std::string model, table, texture; };
struct Data {
	std::vector<std::string> figures;     // figure names, archive order
	std::vector<Palette> palettes;
	std::vector<Face> faces;
	std::vector<ItemModel> itemModels;
	std::vector<std::string> modelless;   // race names
	std::vector<std::string> unplaced;    // creature keys ("creature/<id>") no map or script names
	std::vector<std::string> equipment;   // item keys no trader, map, creature, script or reward provides
	std::set<std::string> placed;         // prototypes a map record places
	std::map<std::string, std::string> skinOf;    // prototype -> the colour maps give it most
	std::map<std::string, std::string> figureOf;  // prototype -> the figure maps give it, when not its race's
	std::map<std::string, std::string> questZone; // quest -> the zone its "q.<zone>.<quest>" variable names first
	// What the wiki's pages read of every map (WikiCatalog.map_records, WikiCut._counts and appearances).
	std::map<std::string, std::map<std::string, int>> counts;  // prototype -> texture -> placements
	std::map<std::string, std::map<std::string, std::vector<std::string>>> appearanceMobs;  // prototype -> texture -> maps, first seen first
	std::set<std::string> placedItems;
	std::set<std::string> obsoleteFigures;  // an old .mod format that EIFigure.get_model cannot read
	std::string scripts;                    // every map's script, lower case
	struct Unit { std::string prototype, name; float x = 0, y = 0; std::vector<std::string> questItems, quickItems; };
	struct MapRecord { std::string script, rawScript; std::vector<Unit> units; };
	std::map<std::string, MapRecord> maps;  // lower-case .mob name
};
// `game` needs its figure and texture archives; `pages` the built catalog's keys.
Data find(const GameData& game, const Catalog& pages);
// Adds "cut/overview" and a page per entry, and the two remarks on creature and item pages.
void append(Catalog& pages, const GameData& text, const Data& data);
}  // namespace ei::wiki::cut
