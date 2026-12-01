#include "EIFormats_wikicut.h"
#include "EIFormats_shops.h"
#include <algorithm>
#include <filesystem>
#include <regex>

namespace ei::wiki::cut {
namespace {
struct FigureNote { const char* name; const char* title; const char* text; };
const FigureNote Figures[] = {
	{"unmoog", "Early ogre model", "An earlier ogre figure in an older model format, which the released game can still read. It matches the Gipath ogre except for its hips, which carry a skull on the belt. The remake gives this belt to the Gipath ogres."},
	{"unmoel1", "Lava elemental model", "The lava elemental figure. No creature of this campaign uses it."},
	{"unanwigi", "Unfinished beast model", "A large four-legged beast with a jaw, ears and a long tail. It has animations, but no creature record and no texture of its own, so it is shown untextured."},
};
const std::pair<const char*, const char*> Palettes[] = {{"lizardman02", "Black lizard"}, {"lizardman03", "Dark blue lizard"}};
const std::pair<const char*, const char*> Species[] = {{"Lizardman", "Lizard"}, {"Bat", "Foxbat"}, {"Boar", "Boar"}, {"Horse", "Horse"}};
const std::pair<const char*, const char*> ItemModels[] = {
	{"initqu0item", "Drawing compass"}, {"initqu1item", "Scissors"}, {"initqi22item", "Bundle of arrows"}, {"initqi23item", "Bundle of arrows"},
	{"initqi24item", "Bundle of arrows"}, {"initqi25item", "Bundle of arrows"}, {"initqi30item", "Lockpicks"}, {"initqi31item", "Lockpicks"},
	{"initqi32item", "Lockpicks"}, {"initqi33item", "Lockpicks"}, {"initqi34item", "File"}, {"initqi35item", "File"},
	{"initqi36item", "Crowbar"}, {"initqi37item", "Crowbar"}};
const std::pair<const char*, const char*> FaceModels[] = {{"unhufe", "f"}, {"unhuma", "m"}};
struct ItemTable { const char* table; const char* figure; const char* texture; const char* kind; };
const ItemTable ItemTables[] = {{"quest_items", "initqu", "quitem", "Quest item"}, {"quick_items", "initqi", "qitem", "Usable item"}, {"loot_items", "initlitr", "litem", "Trophy"}};

std::string low(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
	return s;
}
std::vector<std::string> stringsOf(const DbRow& row, const char* column) {
	const auto it = row.find(column);
	if (it == row.end()) return {};
	if (it->second.kind == DbValue::Kind::Strings) return it->second.strings;
	return it->second.kind == DbValue::Kind::String && !it->second.s.empty() ? std::vector<std::string>{it->second.s} : std::vector<std::string>();
}
const char* lookup(const std::pair<const char*, const char*>* begin, size_t count, const std::string& key) {
	for (size_t i = 0; i < count; ++i) if (key == begin[i].first) return begin[i].second;
	return nullptr;
}
template <size_t N> const char* lookup(const std::pair<const char*, const char*> (&table)[N], const std::string& key) { return lookup(table, N, key); }
const FigureNote* figureNote(const std::string& name) {
	for (const FigureNote& note : Figures) if (name == note.name) return &note;
	return nullptr;
}
// Items.info(Items.plain(parse_stack(spec)[0])).base
std::string baseOf(const std::string& spec) {
	const std::string key = itemKey(low(spec));
	return key.rfind("item/", 0) == 0 ? key.substr(5) : key;
}
std::string numbered(std::string pattern, const std::string& word, int number) {
	if (const auto p = pattern.find("%s"); p != std::string::npos) pattern.replace(p, 2, word);
	if (const auto p = pattern.find("%d"); p != std::string::npos) pattern.replace(p, 2, std::to_string(number));
	return pattern;
}
bool isDigits(const std::string& s) {
	return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}
}  // namespace

Data find(const GameData& game, const Catalog& pages) {
	Data out;
	if (!game.db || !game.figures || !game.textures) return out;
	const Database& db = *game.db;
	std::map<std::string, std::map<std::string, int>> counts, templates;  // prototype -> texture / figure -> placements
	std::set<std::string> placedItems;
	std::string scripts;
	std::error_code error;
	std::vector<std::filesystem::path> mobs;
	const std::u8string rootText(reinterpret_cast<const char8_t*>(game.root.data()), game.root.size());
	for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(rootText) / "maps", error))
		if (low(entry.path().extension().string()) == ".mob") mobs.push_back(entry.path());
	std::sort(mobs.begin(), mobs.end());
	for (const auto& path : mobs) {
		const Mob mob = Mob::load(game.readFile("maps/" + path.filename().string()));
		scripts += "\n" + low(mob.scriptText);
		const std::string mobName = low(path.stem().string());
		auto& mapRecord = out.maps[mobName];
		mapRecord.script = low(mob.scriptText);
		mapRecord.rawScript = mob.scriptText;
		for (const MobObject& unit : mob.objects) {
			const std::string proto = low(unit.prototype);
			if (unit.kind == "UNIT") mapRecord.units.push_back({unit.prototype, unit.name, unit.position.x, unit.position.y, unit.questItems, unit.quickItems});
			if (proto.empty()) continue;
			out.placed.insert(proto);
			if (!unit.templ.empty()) ++templates[proto][low(unit.templ)];
			for (const auto* list : {&unit.weapons, &unit.armors, &unit.questItems, &unit.quickItems})
				for (const std::string& spec : *list) placedItems.insert(baseOf(spec));
			if (!unit.texture.empty()) {
				++counts[proto][unit.texture];
				auto& seen = out.appearanceMobs[proto][unit.texture];
				if (std::find(seen.begin(), seen.end(), mobName) == seen.end()) seen.push_back(mobName);
			}
		}
	}
	out.counts = counts;
	out.scripts = scripts;
	const auto placed = [&](const std::string& proto) {
		return out.placed.count(proto) || scripts.find("\"" + proto + "\"") != std::string::npos || proto == "mainmenu" || proto == "human hero";
	};
	for (const DbRow& row : db.table("monster_prototypes")) {
		if (!placed(low(Database::text(row, "name")))) continue;
		for (const char* field : {"wears", "items"}) for (const std::string& spec : stringsOf(row, field)) placedItems.insert(baseOf(spec));
		for (const char* field : {"weapon", "second_weapon"}) if (const std::string spec = Database::text(row, field); !spec.empty()) placedItems.insert(baseOf(spec));
	}
	for (const DbRow& row : db.table("npcs"))
		for (const char* field : {"weapons", "quest_items"}) for (const std::string& spec : stringsOf(row, field)) placedItems.insert(baseOf(spec));

	out.placedItems = placedItems;
	// WikiCatalog._quest_zones: scripts name a quest's variable with its zone.
	for (size_t at = scripts.find("\"q."); at != std::string::npos; at = scripts.find("\"q.", at + 3)) {
		const size_t end = scripts.find('"', at + 3);
		if (end == std::string::npos) break;
		const std::string name = scripts.substr(at + 3, end - at - 3);
		const size_t dot = name.find('.');
		if (dot == std::string::npos) continue;
		const size_t tail = name.find('.', dot + 1);
		out.questZone.emplace(name.substr(dot + 1, tail == std::string::npos ? tail : tail - dot - 1), name.substr(0, dot));
	}
	// WikiCatalog.creature_appearance, WikiCut.template_for
	const auto mostUsed = [](const std::map<std::string, int>& per) {
		std::string best;
		int most = 0;
		for (const auto& [name, count] : per) if (count > most) { best = name; most = count; }
		return best;
	};
	for (const auto& [proto, per] : counts) out.skinOf[proto] = mostUsed(per);
	for (const auto& [proto, per] : templates) {
		const DbRow* row = db.find("monster_prototypes", proto);
		const DbRow* race = row ? db.find("race_models", Database::text(*row, "base_race")) : nullptr;
		const std::string best = mostUsed(per);
		if (!best.empty() && (!race || best != low(Database::text(*race, "mask")))) out.figureOf[proto] = best;
	}
	// _creature_races, _find_figures
	std::vector<const DbRow*> creatures;
	std::set<std::string> usedFigures;
	for (const DbRow& race : db.table("race_models")) {
		usedFigures.insert(low(Database::text(race, "mask")));
		if (int(Database::number(race, "type_id")) != 0x32) creatures.push_back(&race);
	}
	for (const auto& [proto, per] : templates) for (const auto& [figure, count] : per) usedFigures.insert(figure);
	const auto hasFigure = [&](const std::string& name) { return game.figures->has(name) || (game.menus && game.menus->has(name)); };
	for (const DbRow* race : creatures) {
		const std::string mask = low(Database::text(*race, "mask"));
		if (!hasFigure(mask + ".mod") && !stringsOf(*race, "textures").empty()) out.modelless.push_back(Database::text(*race, "name"));
	}
	for (const std::string& file : game.figures->namesWithSuffix(".mod")) {
		const std::string figure = file.substr(0, file.size() - 4);
		if (figure.rfind("unan", 0) != 0 && figure.rfind("unmo", 0) != 0) continue;
		if (usedFigures.count(figure) || figure == "unmobi") continue;
		out.figures.push_back(figure);
	}
	// _find_palettes
	std::set<std::string> usedTextures, palettesSeen;
	for (const auto& [proto, per] : counts) for (const auto& [texture, count] : per) usedTextures.insert(texture);
	const std::vector<std::string> allTextures = game.textures->namesWithSuffix(".mmp");
	const std::regex series("^(.*?)\\d+l?$");
	for (const DbRow* race : creatures) {
		const std::string mask = low(Database::text(*race, "mask"));
		if (!hasFigure(mask + ".mod")) continue;
		std::vector<std::string> listed;
		for (const std::string& texture : stringsOf(*race, "textures")) listed.push_back(low(texture));
		std::vector<std::string> protos;
		for (const DbRow& row : db.table("monster_prototypes")) if (Database::text(row, "base_race") == Database::text(*race, "name")) protos.push_back(low(Database::text(row, "name")));
		if (std::find(protos.begin(), protos.end(), "mainmenu") != protos.end()) continue;
		for (const std::string& proto : protos) {
			if (out.placed.count(proto) && !counts.count(proto)) {
				const DbRow* row = db.find("monster_prototypes", proto);
				const int skin = row ? int(Database::number(*row, "skin")) : 0;
				if (skin >= 0 && skin < int(listed.size())) usedTextures.insert(listed[size_t(skin)]);
			}
		}
		if (protos.empty()) continue;
		std::vector<std::string> candidates = listed;
		for (const std::string& texture : listed) {
			std::smatch found;
			if (!std::regex_search(texture, found, series)) continue;
			const std::string stem = found[1].str();
			for (const std::string& file : allTextures) {
				// ^<stem>\d\dl?\.mmp$
				if (file.rfind(stem, 0) != 0) continue;
				std::string rest = file.substr(stem.size(), file.size() - stem.size() - 4);
				if (!rest.empty() && rest.back() == 'l') rest.pop_back();
				const std::string name = file.substr(0, file.size() - 4);
				if (rest.size() == 2 && isDigits(rest) && std::find(candidates.begin(), candidates.end(), name) == candidates.end()) candidates.push_back(name);
			}
		}
		std::string best = protos[0];
		const auto colours = [&](const std::string& proto) { const auto it = counts.find(proto); return it == counts.end() ? size_t(0) : it->second.size(); };
		for (const std::string& proto : protos) if (colours(proto) > colours(best)) best = proto;
		for (const std::string& texture : candidates) {
			if (usedTextures.count(texture) || palettesSeen.count(texture) || !game.textures->has(texture + ".mmp")) continue;
			palettesSeen.insert(texture);
			out.palettes.push_back({texture, Database::text(*race, "name"), best});
		}
	}
	// _find_faces
	for (const auto& [mask, letter] : FaceModels) {
		std::set<int> used;
		std::string shown;
		for (const DbRow& row : db.table("monster_prototypes")) {
			const DbRow* race = db.find("race_models", Database::text(row, "base_race"));
			if (!race || low(Database::text(*race, "mask")) != mask) continue;
			used.insert(int(Database::number(row, "skin")));
			const std::string proto = low(Database::text(row, "name"));
			if (shown.empty() || (placed(proto) && !placed(shown))) shown = proto;
		}
		if (!game.redress) continue;
		std::vector<std::string> skins;
		const std::string prefix = std::string(mask) + "skin_";
		for (const std::string& file : game.redress->namesWithSuffix(".mmp"))
			if (file.rfind(prefix, 0) == 0 && isDigits(file.substr(prefix.size(), file.size() - prefix.size() - 4))) skins.push_back(file);
		std::sort(skins.begin(), skins.end());
		for (const std::string& file : skins) {
			const int skin = std::stoi(file.substr(prefix.size(), file.size() - prefix.size() - 4));
			if (used.count(skin) || shown.empty()) continue;
			char id[64], portrait[64];
			std::snprintf(id, sizeof id, "%s_%02d", mask, skin);
			std::snprintf(portrait, sizeof portrait, "face%s%02d.mmp", letter, skin);
			out.faces.push_back({id, mask, skin, shown, game.textures->has(portrait)});
		}
	}
	// _find_item_models
	for (const ItemTable& table : ItemTables) {
		std::set<int> used;
		for (const DbRow& row : db.table(table.table)) used.insert(int(Database::number(row, "texture1")));
		std::vector<int> found;
		const std::string prefix = table.figure;
		for (const std::string& file : game.figures->namesWithSuffix("item.fig")) {
			if (file.rfind(prefix, 0) != 0) continue;
			const std::string number = file.substr(prefix.size(), file.size() - prefix.size() - 8);
			if (isDigits(number) && !used.count(std::stoi(number))) found.push_back(std::stoi(number));
		}
		std::sort(found.begin(), found.end());
		for (const int n : found) {
			char texture[64];
			std::snprintf(texture, sizeof texture, "%s%04d", table.texture, n);
			out.itemModels.push_back({prefix + std::to_string(n) + "item", table.table, game.textures->has(std::string(texture) + ".mmp") ? texture : ""});
		}
	}
	// unplaced_creatures, equipment: obtainable()'s stock and reward links.
	std::set<std::string> provided = placedItems;
	// WikiKnowledge: a topic "b.<trader>.constr_<N>" in a map's script names the shop record.
	const shops::Edition edition = game.officialAstral ? shops::Edition::Astral : shops::Edition::Campaign;
	for (int id = 1; id <= 5; ++id) {
		const std::string number = std::to_string(id);
		if (scripts.find(".constr_" + number) == std::string::npos && scripts.find(".constr" + number) == std::string::npos) continue;
		if (!shops::sellsItems(id, edition)) continue;
		const shops::Lists lists = shops::lists(db, id, shops::Sold{}, edition);
		for (const DbRow* row : lists.weapons) if (shops::hasBlueprint("weapons", *row)) provided.insert(low(Database::text(*row, "name")));
		for (const DbRow* row : lists.armors) if (shops::hasBlueprint("armors", *row)) provided.insert(low(Database::text(*row, "name")));
	}
	for (const auto& [key, page] : pages) {
		if (key.rfind("creature/", 0) == 0) {
			if (!placed(key.substr(9))) out.unplaced.push_back(key);
		} else if (key.rfind("item/", 0) == 0 && page.listed) {
			const std::string base = key.substr(5);
			const bool gear = db.find("weapons", base) || db.find("armors", base);
			if (gear && !provided.count(base) && scripts.find("\"" + base + ".") == std::string::npos && scripts.find("\"" + base + "\"") == std::string::npos) out.equipment.push_back(key);
		}
	}
	return out;
}

void append(Catalog& pages, const GameData& text, const Data& data) {
	const auto t = [&](const char* english) { return text.remake(english); };
	const std::string cut = t("Cut content");
	const auto add = [&](const std::string& key, const std::string& title, std::string body) {
		pages.emplace(key, Article{key, "Cut content", title, std::move(body), {"cut/overview"}});
	};
	std::string overview = t("These original models, colours, creatures and equipment are in the installed game data, but this campaign does not use them. The lists are calculated from the loaded databases, archives and map records, including active data mods. They describe the authored maps and scripts; they do not prove what the developers planned.");
	std::vector<std::string> related;
	const auto section = [&](const char* heading, const char* description, const std::vector<std::string>& rows) {
		if (rows.empty()) return;
		overview += "\n\n" + t(heading) + "\n" + t(description);
		for (const std::string& row : rows) overview += "\n" + row;
	};
	std::vector<std::string> rows;
	int order = 0;
	for (const std::string& figure : data.figures) {
		++order;
		const FigureNote* note = figureNote(figure);
		const std::string title = note ? t(note->title) : numbered(t("Unused creature model %d"), "", order);
		add("cut/figure/" + figure, title, note ? t(note->text) : t("No creature record or map uses this model."));
		rows.push_back(title);
		related.push_back("cut/figure/" + figure);
	}
	section("Unused creature models", "No creature record, map or game effect uses these models.", rows);
	rows.clear();
	std::map<std::string, int> paletteSeries;
	for (const Palette& palette : data.palettes) {
		const int series = ++paletteSeries[palette.race];
		std::string title;
		if (const char* name = lookup(Palettes, palette.texture)) title = t(name);
		else {
			const char* species = lookup(Species, palette.race);
			std::string word = species ? t(species) : text.unitTitle(palette.prototype);
			if (word.empty() || word == palette.prototype) word = t("Creature");
			title = numbered(t("%s: unused colour %d"), word, series);
		}
		std::string body = t("This colour is in the texture archive, but no map of this campaign places a creature with it.");
		add("cut/palette/" + palette.texture, title, std::move(body));
		if (auto page = pages.find("cut/palette/" + palette.texture); page != pages.end() && pages.count("creature/" + palette.prototype)) page->second.related.push_back("creature/" + palette.prototype);
		rows.push_back(title);
		related.push_back("cut/palette/" + palette.texture);
	}
	section("Unused colours", "These creature textures have no map placement in this campaign.", rows);
	rows.clear();
	std::map<std::string, int> faceSeries;
	for (const Face& face : data.faces) {
		const std::string title = numbered(t(face.mask == "unhufe" ? "Unused female face %d" : "Unused male face %d"), "", ++faceSeries[face.mask]);
		add("cut/face/" + face.id, title, t("This skin is in the archives, but no character record of this campaign selects it. The preview shows it on a character of the same build.") + "\n\n" + t(face.portrait ? "A matching portrait is in the archives as well." : "There is no matching portrait."));
		rows.push_back(title + ": " + t(face.portrait ? "Portrait present" : "No portrait"));
		related.push_back("cut/face/" + face.id);
	}
	section("Unused faces", "No character record selects these skins and portraits.", rows);
	rows.clear();
	const auto modelName = [&](const std::string& model) { const char* name = lookup(ItemModels, model); return std::string(name ? name : ""); };
	for (const ItemModel& model : data.itemModels) {
		const std::string own = modelName(model.model);
		int same = 0, index = 0;
		for (const ItemModel& other : data.itemModels) if (modelName(other.model) == own) { ++same; if (other.model == model.model) index = same; }
		const std::string name = own.empty() ? t("Unused item model") : t(own.c_str());
		const std::string title = same > 1 ? numbered(t("%s (variant %d)"), name, index) : name;
		std::string body = t("No item record uses this inventory model, so the game never shows it.");
		if (!own.empty()) {
			std::string apparent = t("Apparent object: %s.");
			if (const auto p = apparent.find("%s"); p != std::string::npos) apparent.replace(p, 2, t(own.c_str()));
			body = apparent + " " + body;
		}
		if (model.texture.empty()) body += "\n\n" + t("It has no texture, so it cannot be shown.");
		add("cut/item/" + model.model, title, std::move(body));
		const char* kind = "";
		for (const ItemTable& table : ItemTables) if (model.table == table.table) kind = table.kind;
		rows.push_back(title + ": " + t(kind) + (model.texture.empty() ? "; " + t("no texture") : std::string()));
		related.push_back("cut/item/" + model.model);
	}
	section("Unused item models", "No item record uses these inventory models.", rows);
	rows.clear();
	int variant = 0;
	for (const std::string& race : data.modelless) {
		++variant;
		std::string title = race.rfind("Fungus", 0) == 0 ? t("Mushroom creature") : t("Creature");
		if (data.modelless.size() > 1) title = numbered(t("%s (variant %d)"), title, variant);
		rows.push_back(title + ": " + t("Textures and a creature type exist; the model is missing."));
	}
	section("Creature types without a model", "These creature types have textures, but their model is absent from the archives.", rows);
	rows.clear();
	for (const std::string& key : data.unplaced) {
		const auto page = pages.find(key);
		if (page == pages.end()) continue;
		rows.push_back(page->second.title);
		related.push_back(key);
		page->second.body += "\n\n" + t("No map in this campaign places this creature variant.");
		page->second.related.push_back("cut/overview");
	}
	section("Creatures that never appear", "No map of this campaign places these creature variants, and no map script names them.", rows);
	rows.clear();
	for (const std::string& key : data.equipment) {
		const auto page = pages.find(key);
		if (page == pages.end()) continue;
		rows.push_back(page->second.title);
		related.push_back(key);
		page->second.body += "\n\n" + t("Nothing in this campaign provides this item: no trader, map, creature, script or quest reward.");
		page->second.related.push_back("cut/overview");
	}
	section("Equipment that cannot be obtained", "No trader, map record, placed creature, script or quest reward provides these weapons and armour.", rows);
	pages.emplace("cut/overview", Article{"cut/overview", "Cut content", cut, std::move(overview), std::move(related)});
}
}  // namespace ei::wiki::cut
