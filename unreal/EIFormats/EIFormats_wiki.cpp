#include "EIFormats_wiki.h"
#include "EIFormats_spells.h"
#include "EIFormats_transitions.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace ei::wiki {
namespace {
std::string wikiArchiveName(std::string id) {
	id = lower(id);
	std::replace(id.begin(), id.end(), ' ', '_');
	return id;
}

std::string wikiTrim(const std::string& text) {
	const auto a = text.find_first_not_of(" \r\n\t");
	return a == std::string::npos ? std::string() : text.substr(a, text.find_last_not_of(" \r\n\t") - a + 1);
}

std::pair<std::string, std::string> wikiText(const GameData& game, const std::string& key) {
	const std::string text = wikiTrim(game.text(key));
	const auto split = text.find('\n');
	return {wikiTrim(text.substr(0, split)), split == std::string::npos ? std::string() : wikiTrim(text.substr(split + 1))};
}

void wikiParagraph(std::string& page, const std::string& text) {
	if (text.empty()) return;
	if (!page.empty()) page += "\n\n";
	page += text;
}

void wikiNumber(std::string& page, const GameData& game, const char* label, double value) {
	char text[48];
	std::snprintf(text, sizeof(text), "%.6g", value);
	if (!page.empty()) page += '\n';
	page += game.remake(label) + ": " + text;
}

void wikiField(std::string& page, const GameData& game, const DbRow& row, const char* field, const char* label) {
	if (row.count(field)) wikiNumber(page, game, label, Database::number(row, field));
}

void wikiLink(Catalog& pages, const std::string& a, const std::string& b) {
	auto left = pages.find(a), right = pages.find(b);
	if (a == b || left == pages.end() || right == pages.end()) return;
	auto add = [](Article& page, const std::string& key) {
		if (std::find(page.related.begin(), page.related.end(), key) == page.related.end()) page.related.push_back(key);
	};
	add(left->second, b);
	add(right->second, a);
}
}

std::string fingerprint(std::string_view text) {
 const auto digest = transitions::sha256(reinterpret_cast<const uint8_t*>(text.data()), text.size());
 std::string out;
 constexpr char hex[] = "0123456789abcdef";
 for (uint8_t byte : digest) { out += hex[byte >> 4]; out += hex[byte & 15]; }
 return out;
}

std::string itemKey(const std::string& specification) {
	std::string id = lower(play::parseStack(specification).id);
	id = id.substr(0, id.find_first_of("|@"));
	if (id.rfind("bp:", 0) == 0) id.erase(0, 3);
	if (id.rfind("spell:", 0) == 0 || id.rfind("keystone:", 0) == 0)
		return "spell/" + id.substr(id.find(':') + 1, id.find('{') - id.find(':') - 1);
	if (id.rfind("rune:", 0) == 0) return "rune/" + id.substr(5);
	if (id.rfind("material.", 0) == 0) return "material/" + id.substr(9);
	return "item/" + id.substr(0, id.find('.'));
}

Catalog build(const GameData& game, const std::vector<sidequests::Quest>& sideQuests) {
	Catalog out;
	if (!game.db || !game.textArchive()) return out;
	const Database& db = *game.db;
	auto add = [&](const std::string& key, const char* category, const std::string& title, std::string body) {
		if (!title.empty()) out.emplace(key, Article{key, category, title, std::move(body), {}});
	};
	int unnamed = 0;
	for (auto [table, prefix] : {std::pair{"weapons","weapon"}, {"armors","armor"}, {"quick_items","qitem"},
			{"quest_items","questitem"}, {"loot_items","litem"}}) {
		for (const DbRow& row : db.table(table)) {
			const std::string id = lower(Database::text(row, "name"));
			if (id.empty() || id == "material") continue;
			auto [title, body] = wikiText(game, std::string(prefix) + " " + wikiArchiveName(id));
            bool listed = true;
            if (title.empty()) {
                const std::string recipe = wikiText(game, "instr " + wikiArchiveName(id)).first;
                if (!recipe.empty() && recipe.find('_') == std::string::npos) title = recipe;
                else {
                    title = play::itemTitle(game, id);
                    const bool internal = wikiArchiveName(title) == wikiArchiveName(id);
                    std::string type = play::itemTypeText(game, id);
                    if (internal || title.empty() || title == type) {
                        // WikiCatalog.item_title / _prepare_items: incomplete
                        // recipe records keep safe deep links, outside search.
                        if (type.empty()) type = game.remake("Item");
                        title = game.remake("%s (variant %d)");
                        if (const auto p = title.find("%s"); p != std::string::npos) title.replace(p, 2, type);
                        if (const auto p = title.find("%d"); p != std::string::npos) title.replace(p, 2, std::to_string(++unnamed));
                        listed = false;
                    }
                }
            }
            // WikiCatalog._quest_name: only these two original translator
            // placeholders are renamed. Authored/modded captions take precedence.
            if (title == "[Must be, but need no translation]" || title == "[Must be, but needs no translation]") {
                if (id == "voodoowand") title = game.remake("Doll");
                if (id == "dragonwand") title = game.remake("Horn");
            }
			wikiField(body, game, row, "weight", "Weight");
			wikiField(body, game, row, "price", "Price");
            wikiField(body, game, row, "min_damage", "Minimum damage");
            wikiField(body, game, row, "max_damage", "Maximum damage");
            wikiField(body, game, row, "range", "Range");
            wikiField(body, game, row, "attack", "Attack");
            wikiField(body, game, row, "defence", "Defence");
			add(itemKey(id), "Items", title, std::move(body));
            out.at(itemKey(id)).listed = listed;
		}
	}
	for (auto [table, field, prefix, kind, category] : {std::array<const char*,5>{"materials","name","material ","material/","Materials"},
			{"spell_prototypes","code","spell ","spell/","Spells"}, {"spell_modifiers","code","modifier ","rune/","Runes"}}) {
		for (const DbRow& row : db.table(table)) {
			const std::string id = lower(Database::text(row, field));
			auto [title, body] = wikiText(game, std::string(prefix) + wikiArchiveName(id));
			if (id.empty() || title.empty()) continue;
			if (std::string_view(kind) == "spell/") {
				const auto spell = spells::parse(db, id);
				wikiNumber(body, game, "Stamina cost", spell.mana);
				wikiNumber(body, game, "Range", spell.range);
			} else wikiField(body, game, row, "price", "Price");
			add(std::string(kind) + id, category, title, std::move(body));
		}
	}
	for (const DbRow& row : db.table("monster_prototypes")) {
		const std::string id = lower(Database::text(row, "name")), title = game.unitTitle(id);
		auto [unused, body] = wikiText(game, "unit " + wikiArchiveName(id));
		wikiField(body, game, row, "hp", "Health");
		wikiField(body, game, row, "attack", "Attack");
		wikiField(body, game, row, "defence", "Defence");
		if (!id.empty() && lower(title) != id) add("creature/" + id, "Creatures", title, std::move(body));
	}
	const auto campaign = daylight::parseCampaign(game.text("map.txt"));
	for (const auto& zone : campaign.zones) {
		if (zone.type == "edge" || zone.mpr.empty()) continue;
		auto [title, body] = wikiText(game, "zone " + zone.id);
		add("map/" + lower(zone.id), "Maps", title, std::move(body));
	}
	auto quest = [&](const std::string& id, const play::QuestDoc& doc) {
		std::string body = doc.text;
		for (const auto& [number, objective] : doc.objectives) {
			wikiParagraph(body, objective.title);
			if (!objective.text.empty()) body += "\n" + objective.text;
		}
		if (const auto* row = db.find("quests", id)) wikiField(body, game, *row, "experience", "Experience");
		add("quest/" + id, "Quests", doc.title, std::move(body));
	};
	for (const auto& [name, extent] : game.textArchive()->entries()) {
		if (name.rfind("quest ", 0) == 0) quest(name.substr(6), play::parseQuestDoc(game.text(name)));
        // Characters are the reviewed WikiLore records, not every pers entry:
        // the latter includes raw editor/prototype labels in the original data.
        if (name.rfind("allod ", 0) == 0) {
            auto [title, body] = wikiText(game, name);
            add("allod/" + name.substr(6), "Allods", title, std::move(body));
        }
	}
	for (const auto& q : sideQuests) {
        const std::string Text=game.text("quest " + q.id);
        quest(q.id, Text.empty()?q.document:play::parseQuestDoc(Text));
		for (const auto& z : campaign.zones) if (lower(z.mpr) == q.mpr) wikiLink(out, "map/" + lower(z.id), "quest/" + q.id);
	}
	for (const auto& z : campaign.zones) for (const auto& exit : z.exits) {
		// A travel edge is a separate map.txt record. Follow it to the connected map.
		const auto* edge = campaign.zone(exit.to);
		if (edge && edge->type == "edge") {
			for (const auto& next : edge->exits) wikiLink(out, "map/" + lower(z.id), "map/" + lower(next.to));
		} else wikiLink(out, "map/" + lower(z.id), "map/" + lower(exit.to));
	}
	for (const DbRow& row : db.table("monster_prototypes")) {
		const std::string key = "creature/" + lower(Database::text(row, "name"));
		for (auto f : {"weapon","second_weapon"}) wikiLink(out, key, itemKey(Database::text(row,f)));
		for (auto f : {"wears","items","spells"}) {
			auto it = row.find(f);
			if (it == row.end()) continue;
			for (const auto& value : it->second.strings) {
				wikiLink(out, key, std::string_view(f) == "spells" ? "spell/" + lower(value.substr(0,value.find('{'))) : itemKey(value));
			}
		}
	}
	return out;
}
} // namespace ei::wiki
