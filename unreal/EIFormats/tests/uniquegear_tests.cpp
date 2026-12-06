// GH-313: a unique enchanted weapon (a prototype's weapon such as Harad's spear, "spear.mithrill[lightning {...}]")
// was kept in the database's raw form, so its title read 'Spear "Deadly Lightning" (Mithrill[lightning', its material
// row the raw spec, its spell was lost and its view had no enchanted pulse. The kit now takes the remake's
// enchanted form (Items.canonical_equipment). Skips without game data.
#include "../EIFormats.h"
#include "../EIFormats_camp.h"
#include "../EIFormats_shops.h"
#include "ei_test.h"

#include <cstdio>
#include <cstdlib>

using namespace ei;

EI_TEST_CASE(testUniqueGearIsEnchanted, "GH-313 unique gear: a prototype's '[spell {..}]' weapon is an enchanted item with a plain title") {
	const char* env = std::getenv("EI_TRANSITIONS_GAME");
	const std::string root = env ? env : "C:/projects/local/runtime/reference/evil-islands-en-native";
	GameData game;
	if (!game.open(root) || !game.db) {
		std::printf("  SKIP game data absent at %s\n", root.c_str());
		return;
	}
	const Database& db = *game.db;
	int checked = 0;
	for (const DbRow& proto : db.table("monster_prototypes")) {
		const std::string raw = Database::text(proto, "weapon");
		if (raw.find('[') == std::string::npos) continue;
		const std::string name = Database::text(proto, "name");
		const play::MapUnitKit kit = play::mapUnitKit(db, name, {}, {}, false);
		CHECK(kit.found && !kit.weapons.empty());
		if (!kit.found || kit.weapons.empty()) continue;
		const std::string& id = kit.weapons[0];
		CHECK(play::unitStats(db, name).weapon == id);  // a unit spawned without a map kit takes the same id
		// Before: the raw '[...]' id, no spell, no pulse, the spec in the title.
		CHECK(id.find('[') == std::string::npos && id.find('|') != std::string::npos);
		CHECK(!shops::spellOf(id).empty());
		CHECK(camp::itemPulse(db, id) >= 0);
		const std::string title = play::itemTitle(game, id);
		// An enchanted item's title names its spell as ' [Lightning]'; never the raw spec ('Mithrill[lightning', '{it;').
		CHECK(!title.empty() && title.find('{') == std::string::npos && title.find('|') == std::string::npos
			&& lower(title).find("mithrill[") == std::string::npos && lower(title).find(" (mithrill") == std::string::npos);
		const play::ItemText text = play::itemText(game, id);
		CHECK(!text.tail.empty());  // the spell's lines, as an enchanted item's
		for (const std::string& row : text.rows) CHECK(row.find('{') == std::string::npos && lower(row).find("mithrill[") == std::string::npos);
		if (++checked == 1) std::printf("  %s: %s -> %s, '%s'\n", name.c_str(), raw.c_str(), id.c_str(), title.c_str());
	}
	std::printf("  %d unique weapons\n", checked);
	CHECK(checked > 0);
	// Anything else keeps its id: no spell, an unknown spell or material, an id already in the remake's form.
	CHECK(play::canonicalEquipment(db, "spear.mithrill") == "spear.mithrill");
	CHECK(play::canonicalEquipment(db, "spear.mithrill[nosuchspell {it}]") == "spear.mithrill[nosuchspell {it}]");
	CHECK(play::canonicalEquipment(db, "spear.mithrill|lightning{it}") == "spear.mithrill|lightning{it}");
}
