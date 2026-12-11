// Traders (game/shops.gd Shops, items.gd deal prices). The PCG vector was
// printed by the remake (unreal/godot/ei_shop_dump.gd); the rest
// is worked out by hand from the GDScript.
#include "../EIFormats_camp.h"
#include "../EIFormats_shops.h"
#include "ei_test.h"

#include <cstring>
#include <optional>

using namespace ei;

namespace {
void put32(Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
Bytes node(int id, const Bytes& body) {
	Bytes b{uint8_t(id)};
	if (body.size() < 64) {
		b.push_back(uint8_t(body.size() * 2));
	} else {
		put32(b, uint32_t(body.size() * 2 + 1));
	}
	b.insert(b.end(), body.begin(), body.end());
	return b;
}
Bytes str(const char* s) { return Bytes(s, s + std::strlen(s) + 1); }
Bytes u32(uint32_t v) { Bytes b; put32(b, v); return b; }
Bytes f32(float v) { Bytes b(4); std::memcpy(b.data(), &v, 4); return b; }
Bytes cat(std::initializer_list<Bytes> parts) {
	Bytes b;
	for (const Bytes& p : parts) b.insert(b.end(), p.begin(), p.end());
	return b;
}
Bytes strs(std::initializer_list<const char*> l) {
	Bytes b;
	for (const char* s : l) {
		const Bytes e = node(0, str(s));
		b.insert(b.end(), e.begin(), e.end());
	}
	return b;
}

const char* const ProtoSpec = "SSSFIFIFFFFIIIIUSSIIbIXFFFFF";
const char* const ProtoCols = "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout";

// spells.sdb: heal (shop 2, price 50, complex 3) and bolt (sold only),
// runes e1 and r1 in shop 2, ic in none (the Gipath witch's), one heal
// template {e1} in shop 2.
Database spellDb() {
	auto proto = [](const char* code, const char* subtype, float price, uint32_t complex, uint32_t shops) {
		return node(0, cat({node(0, str(code)), node(1, str(code)), node(2, str(subtype)), node(3, f32(price)), node(5, f32(5)),
			node(21, u32(complex)), node(22, u32(shops))}));
	};
	auto mod = [](const char* code, float price, float value, uint32_t complex, uint32_t shops) {
		return node(0, cat({node(0, str(code)), node(1, str(code)), node(2, f32(price)), node(4, f32(1)), node(5, f32(value)),
			node(6, u32(complex)), node(8, u32(shops))}));
	};
	const Bytes protos = node(0, cat({proto("heal", "healing", 50, 3, 2), proto("bolt", "fire", 70, 4, 0)}));
	const Bytes mods = node(1, cat({mod("e1", 10, 0.5f, 2, 2), mod("r1", 20, 1, 1, 2), mod("ic", 30, 1, 1, 0)}));
	const Bytes templates = node(2, node(0, cat({node(1, str("Heal")), node(2, strs({"e1"})), node(3, Bytes{}), node(4, str("")), node(5, u32(2))})));
	Database db;
	db.parseFile(node(0, cat({protos, mods, templates})), {{"spell_prototypes", ProtoSpec, ProtoCols},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"},
		{"spell_templates", " SssSX", "prototype,required,optional,power,shops"}});
	return db;
}
}  // namespace

EI_TEST_CASE(testRuneIndices, "a spell's installed runes as modifier indices") {
	const Database db = spellDb();
	// e1 0, r1 1, ic 2: order and duplicates kept, any case, unknown -1.
	CHECK((spells::runeIndices(db, "heal {e1;R1;e1;zz;ic}") == std::vector<int>{0, 1, 0, -1, 2}));
	CHECK(spells::runeIndices(db, "heal").empty());
	// At most eight.
	CHECK(spells::runeIndices(db, "heal {e1;e1;e1;e1;e1;e1;e1;e1;r1}").size() == 8);
}

EI_TEST_CASE(testQuestCompletionRestock, "a completed quest restocks traders only outside the original multiplayer") {
	CHECK(shops::questCompletionRestocks(false) && !shops::questCompletionRestocks(true));
}

EI_TEST_CASE(testShopPcg, "trader random numbers as Godot's") {
	// RandomNumberGenerator.seed = 12345, then randi_range over these bounds
	// three times each, then randi() (the remake's print).
	shops::Pcg rng(12345);
	std::string v;
	const int r[][2] = {{0, 100}, {20, 50}, {0, 3}, {1, 100}, {0, 7}, {5, 5}, {40, 50}, {0, 29}};
	for (const auto& x : r)
		for (int k = 0; k < 3; ++k) v += std::to_string(rng.range(x[0], x[1])) + " ";
	v += std::to_string(rng.next());
	CHECK(v == "26 87 16 32 22 21 1 0 2 54 3 47 0 2 5 5 5 5 44 47 49 28 29 29 3404856275");
	// Equal bounds draw nothing; reversed bounds are the same range.
	shops::Pcg a(9), b(9);
	CHECK(a.range(4, 4) == 4 && a.range(3, 9) == b.range(9, 3));
}

EI_TEST_CASE(testShopRecords, "trader records and coefficients") {
	CHECK(shops::sellsItems(1) && !shops::sellsSpells(1) && !shops::sellsItems(2) && shops::sellsSpells(2));
	CHECK(shops::sellsItems(3) && shops::sellsSpells(4) && !shops::record(6) && !shops::record(0));
	CHECK(!shops::record(2, shops::Edition::Network) && shops::sellsSpells(1, shops::Edition::Network));
	// Record 5 deals for free in the campaign, not in LiA or the network game.
	const shops::Coef free = shops::coef(5);
	CHECK(free[shops::Buy] == 0 && free[shops::Repair] == 0 && shops::coef(5, shops::Edition::Astral)[shops::Buy] == 1.0);
	CHECK(shops::coef(1)[shops::Sell] == 0.5 && shops::coef(1)[shops::Repair] == 0.2 && shops::coef(1)[shops::SpellConstr] == 0.05);
}

// spellDb plus a sword (price 100, 4 components, durability 50) of bronze
// (price 10), the loot "material" row and a skin (loot, price 30).
Database itemDb() {
	Database db = spellDb();
	const Bytes materials = node(0, node(0, cat({node(0, str("Bronze")), node(1, str("metal")), node(4, f32(10)), node(8, f32(1))})));
	const Bytes weapons = node(1, node(0, cat({node(0, str("Sword")), node(1, str("Sword")), node(3, str("metal")), node(7, f32(100)),
		node(12, f32(50)), node(13, u32(4)), node(15, Bytes{1})})));
	const Bytes loot = node(2, cat({node(0, cat({node(0, str("material")), node(7, f32(1))})), node(0, cat({node(0, str("Skin")), node(7, f32(30))}))}));
	db.parseFile(node(0, cat({materials, weapons, loot})), {
		{"materials", "SSSIFFFIFIFfIX", "name,type,code,id,price,weight,mana,slots,durability,skill,damage,resist,unknown,shops"},
		{"weapons", "SSISIIIFFFFIFIXB     IHFFFfHHFF", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,actions,unknown2,range,min_damage,max_damage,damage,unknown3,unknown4,attack,defence"},
		{"loot_items", "SSISIIIFFFFIFIXB     IHI", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,item_id,unknown3,unknown4"}});
	return db;
}

// Belt items: a potion (item_id 8) with its own spell, a wand (item_id 5 of a
// material type) casting its enchantment, a plain stick (material type none).
Database beltDb() {
	Database db = spellDb();
	const Bytes materials = node(0, node(0, cat({node(0, str("Oak")), node(1, str("wood")), node(6, f32(6))})));
	auto quick = [](const char* name, const char* mat, float mana, uint32_t kind, const char* spell) {
		return node(0, cat({node(0, str(name)), node(1, str(name)), node(3, str(mat)), node(10, f32(mana)), node(21, u32(kind)),
			node(25, str(spell))}));
	};
	const Bytes quicks = node(1, cat({quick("Potion", "none", 0, 8, "Heal {E1}"), quick("Wand", "wood", 20, 5, ""),
		quick("Stick", "None ", 0, 5, "")}));
	db.parseFile(node(0, cat({materials, quicks})), {
		{"materials", "SSSIFFFIFIFfIX", "name,type,code,id,price,weight,mana,slots,durability,skill,damage,resist,unknown,shops"},
		{"quick_items", "SSISIIIFFFFIFIXB     IIFFSbH", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,item_id,graphics_level,damage,unknown3,spell,modifiers,unknown4"}});
	return db;
}

EI_TEST_CASE(testShopPricesFractional, "AUD-cb053cf: a fractional price is quoted from the float, as the original") {
	// An item at 64.5 (the Lost in Astral Highest Boots, Thin: base 64.5) with durability 100.
	Database db = spellDb();
	const Bytes materials = node(0, node(0, cat({node(0, str("Thin")), node(1, str("leather")), node(4, f32(0)), node(8, f32(1))})));
	const Bytes weapons = node(1, node(0, cat({node(0, str("Boots")), node(1, str("Boots")), node(3, str("leather")), node(7, f32(64.5f)),
		node(12, f32(100)), node(13, u32(0)), node(15, Bytes{1})})));
	db.parseFile(node(0, cat({materials, weapons})), {
		{"materials", "SSSIFFFIFIFfIX", "name,type,code,id,price,weight,mana,slots,durability,skill,damage,resist,unknown,shops"},
		{"weapons", "SSISIIIFFFFIFIXB     IHFFFfHHFF", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,actions,unknown2,range,min_damage,max_damage,damage,unknown3,unknown4,attack,defence"}});
	CHECK(shops::dealPrice(db, "boots.thin", shops::Buy) == 64 && shops::dealPrice(db, "boots.thin", shops::Sell) == 32);
	// One point worn: 64.5 - 0.129 and 32.25 - 0.129 (the truncated price gave 63 and 31).
	CHECK(shops::dealPrice(db, "boots.thin@1", shops::Buy) == 64 && shops::dealPrice(db, "boots.thin@1", shops::Sell) == 32);
	CHECK(shops::dealPrice(db, "boots.thin@1", shops::Repair) == 1);
	// Half worn: 64.5 - 6.45 = 58.05 (57 before); its repair 6.45 -> 6.
	CHECK(shops::dealPrice(db, "boots.thin@50", shops::Buy) == 58 && shops::dealPrice(db, "boots.thin@50", shops::Repair) == 6);
	// No wear, no repair; a free record asks nothing.
	CHECK(shops::dealPrice(db, "boots.thin", shops::Repair) == 0 && shops::dealPrice(db, "boots.thin@50", shops::Buy, shops::coef(5)) == 0);
}

EI_TEST_CASE(testBeltItems, "belt potions and wands") {
	const Database db = beltDb();
	CHECK(shops::quickKind(db, "potion") == 8 && shops::quickKind(db, "wand.oak|heal") == 5 && shops::quickKind(db, "sword") == -1);
	CHECK(shops::potionSpell(db, "Potion") == "heal{e1}" && shops::beltSpell(db, "potion") == "heal{e1}");
	CHECK(shops::isWand(db, "wand.oak|heal{e1}") && !shops::isWand(db, "stick") && !shops::isWand(db, "potion"));
	CHECK(shops::beltSpell(db, "wand.oak|heal{e1}@0~4") == "heal{e1}" && shops::beltSpell(db, "stick").empty());
	// Energy 20 + 6; spent 4 leaves 22; a full charge drops the mark, wear kept.
	CHECK(shops::energy(db, "wand.oak|heal") == 26.0f && shops::charge(db, "wand.oak|heal") == 26.0f);
	CHECK(shops::spentOf("wand.oak|heal@1.5~4") == 4.0 && shops::charge(db, "wand.oak|heal@0~4") == 22.0f);
	CHECK(shops::withCharge(db, "wand.oak|heal", 21.0f) == "wand.oak|heal@0~5.0");
	CHECK(shops::withCharge(db, "wand.oak|heal@1.5~4", 26.0f) == "wand.oak|heal@1.5");
	CHECK(shops::withCharge(db, "wand.oak|heal@0~4", 30.0f) == "wand.oak|heal" && shops::charge(db, "wand.oak|heal@0~40") == 0.0f);
	// Recharge: + 26 x 0.001 a tick; full again the mark goes; an unspent item stays.
	const std::string r = shops::recharge(db, "wand.oak|heal@0~5");
	CHECK(std::abs(shops::charge(db, r) - 21.026f) < 1e-4f && r.rfind("wand.oak|heal@0~", 0) == 0);
	CHECK(shops::recharge(db, "wand.oak|heal@0~0.01") == "wand.oak|heal" && shops::recharge(db, "wand.oak|heal") == "wand.oak|heal");
	// Port audit AUD-39f73d0: a zone entry fills the belt, the wear kept; an unspent item stays as it is.
	const std::vector<std::string> belt = shops::fillBelt(db, {"wand.oak|heal@0~26", "wand.oak|heal@1.5~4", "potion", "wand.oak|heal"});
	CHECK(belt.size() == 4 && belt[0] == "wand.oak|heal" && belt[1] == "wand.oak|heal@1.5" && belt[2] == "potion" && belt[3] == "wand.oak|heal");
	CHECK(shops::charge(db, belt[0]) == 26.0f);
}

// Charged gear: 25 spell prototypes (the 25th, index 24, Healing, duration
// 20, the others 2), runes e1, it and ic, an oak wand (energy 26) and an
// oak staff (mana 4: energy 10).
Database chargedDb() {
	auto proto = [](const std::string& code, float mana, uint32_t duration) {
		return node(0, cat({node(0, str(code.c_str())), node(1, str(code.c_str())), node(2, str("x")), node(5, f32(mana)), node(13, u32(duration))}));
	};
	auto mod = [](const char* code) {
		return node(0, cat({node(0, str(code)), node(1, str(code)), node(4, f32(1)), node(5, f32(1))}));
	};
	Bytes protoRows;
	for (int i = 0; i < 25; ++i) {
		const Bytes r = proto(i == 24 ? "healing" : "p" + std::to_string(i), i == 24 ? 6.0f : 5.0f, i == 24 ? 20 : 2);
		protoRows.insert(protoRows.end(), r.begin(), r.end());
	}
	const Bytes protos = node(0, protoRows);
	const Bytes mods = node(1, cat({mod("e1"), mod("it"), mod("ic")}));
	const Bytes materials = node(2, node(0, cat({node(0, str("Oak")), node(1, str("wood")), node(6, f32(6))})));
	auto quick = [](const char* name, float mana) {
		return node(0, cat({node(0, str(name)), node(1, str(name)), node(3, str("wood")), node(10, f32(mana)), node(21, u32(5))}));
	};
	const Bytes quicks = node(3, cat({quick("Wand", 20), quick("Staff", 4)}));
	Database db;
	db.parseFile(node(0, cat({protos, mods, materials, quicks})), {{"spell_prototypes", ProtoSpec, ProtoCols},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"},
		{"materials", "SSSIFFFIFIFfIX", "name,type,code,id,price,weight,mana,slots,durability,skill,damage,resist,unknown,shops"},
		{"quick_items", "SSISIIIFFFFIFIXB     IIFFSbH", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,item_id,graphics_level,damage,unknown3,spell,modifiers,unknown4"}});
	return db;
}

EI_TEST_CASE(testChargedGear, "enchanted gear casting from its charge") {
	const Database db = chargedDb();
	CHECK(shops::chargedSpell(db, "wand.oak|p3{it}") == "p3{it}" && shops::chargedSpell(db, "wand.oak|p3{e1}").empty());
	CHECK(shops::chargedSpell(db, "wand.oak|p3{e1,it}@2~4") == "p3{e1,it}" && shops::chargedSpell(db, "wand.oak").empty());
	// The "it" rune adds its own mana: 5 + 1.
	std::string w = "wand.oak|p3{it}";
	CHECK(shops::spendCharge(db, w, 6.0f) && w == "wand.oak|p3{it}@0~6.0" && shops::charge(db, w) == 20.0f);
	std::string s = "staff.oak|p3{it}";  // energy 10
	CHECK(shops::spendCharge(db, s, 6.0f) && !shops::spendCharge(db, s, 6.0f) && s == "staff.oak|p3{it}@0~6.0");
	CHECK(shops::spendCharge(db, s, 4.0f) && shops::charge(db, s) == 0.0f);
	std::string t = "staff.oak|p3{it}@1.5~6";  // 4 left: equal pays, strict refuses
	CHECK(!shops::spendCharge(db, t, 4.0f, true) && shops::spendCharge(db, t, 4.0f) && t == "staff.oak|p3{it}@1.5~10.0");
	CHECK(!shops::firesWhenStruck(db, "healing{it}") && shops::firesWhenStruck(db, "p3{it}") && shops::firesWhenStruck(db, "p24{it}"));
}

EI_TEST_CASE(testConstantGear, "ic gear casting on its own each tick") {
	const Database db = chargedDb();
	CHECK(shops::constantSpell(db, "wand.oak|p3{ic}") == "p3{ic}" && shops::constantSpell(db, "wand.oak|p3{it}").empty());
	// A wand (26), two healing wands, a staff with 6 left (equal to the cost: refused), an "it" wand (never).
	std::vector<std::string> gear = {"wand.oak|p3{ic}", "wand.oak|healing{ic}", "wand.oak|healing{ic}", "staff.oak|p3{ic}@1.5~4", "wand.oak|p3{it}"};
	std::map<std::string, int> cd;
	std::vector<int> fired;
	bool hurt = false;
	auto tick = [&] {
		fired.clear();
		shops::constantSpells(db, gear, cd, [&] { return hurt; }, [&](int i, const std::string&) { fired.push_back(i); });
	};
	tick();  // unhurt: no healing
	CHECK((fired == std::vector<int>{0}) && gear[0] == "wand.oak|p3{ic}@0~6.0" && gear[3] == "staff.oak|p3{ic}@1.5~4");
	CHECK(cd.size() == 4 && cd.at("wand.oak|p3{ic}#0") == 8 && cd.at("wand.oak|healing{ic}#0") == 0 && cd.at("wand.oak|healing{ic}#1") == 0
		&& cd.at("staff.oak|p3{ic}#0") == 0);
	hurt = true;
	tick();  // the first healing wand only; the first wand counts down
	CHECK((fired == std::vector<int>{1}) && gear[1] == "wand.oak|healing{ic}@0~7.0" && gear[2] == "wand.oak|healing{ic}");
	CHECK(cd.at("wand.oak|p3{ic}#0") == 7 && cd.at("wand.oak|healing{ic}#0") == 17);
	hurt = false;
	for (int i = 0; i < 7; ++i) {
		tick();
		CHECK(fired.empty());
	}
	tick();  // the countdown ran out: the wand pays again
	CHECK((fired == std::vector<int>{0}) && gear[0] == "wand.oak|p3{ic}@0~12.0");
	// AUD-2e2809b: removing an earlier piece leaves the later ones their countdowns (the original matches by item).
	gear.erase(gear.begin());
	tick();
	CHECK(cd.count("wand.oak|p3{ic}#0") == 0 && cd.at("wand.oak|healing{ic}#0") == 8 && cd.count("wand.oak|healing{ic}#1") == 1
		&& cd.count("staff.oak|p3{ic}#0") == 1 && fired.empty());
}

EI_TEST_CASE(testBeltTooltips, "spell and belt tooltip rows") {
	CHECK(shops::tipKey("Heal\nrow", "1") == "Heal  ( 1 )\nrow" && shops::tipKey("Heal", "P") == "Heal  ( P )");
	CHECK(shops::tipKey("", "P").empty() && shops::tipKey("Heal", "") == "Heal");
	const Database db = chargedDb();
	// Labels as "L<n>"; schools 0 named; the school of others missing ("Unknown").
	const shops::TextFn text = [](const std::string& key) {
		if (key == "string school_0") return std::string(" Fire \n");
		const std::string p = "string infoitem_";
		return key.rfind(p, 0) == 0 ? "L" + key.substr(p.size()) : std::string();
	};
	// p3{it}: stamina 5 + 1, effect 5, no speed, range 10, a unit spell (no area),
	// duration 2 (0.1 s), 1 target.
	const std::string rows = shops::spellRows(db, text, "Bolt", "p3{it}");
	CHECK(rows == "Bolt\nL7 6  L18 Fire\nL8 5  L9 L21\nL10 10L26  L11 L22\nL12 0.1L27  L13 1");
	CHECK(shops::spellRows(db, text, "Plain", "") == "Plain");
	CHECK(shops::potionRows(db, text, "Potion", "healing") == "Potion\nL8 5\nL12 1.3L27");
	// A wand's Stamina line: its spell's stamina, Energy and charge.
	CHECK(shops::beltTooltip(db, text, "Wand", "wand.oak|p3{it}@0~6.0") == "Wand\nL7 6/26 (20)\nL8 5  L9 L21\nL10 10L26  L11 L22\nL12 0.1L27  L13 1");
	CHECK(shops::beltTooltip(db, text, "Wand", "wand.oak|p3{it}", 3.0f).find("\nL7 6/26 (3)\n") != std::string::npos);
	CHECK(shops::beltTooltip(db, text, "Staff", "staff.oak") == "Staff");
}

EI_TEST_CASE(testShopPrices, "trader deal prices") {
	const Database db = itemDb();
	// 100 + 4 x 10; sold at half.
	CHECK(shops::price(db, "sword.bronze") == 140 && shops::dealPrice(db, "sword.bronze", shops::Buy) == 140);
	CHECK(shops::dealPrice(db, "sword.bronze", shops::Sell) == 70 && shops::dealPrice(db, "sword.bronze", shops::Repair) == 0);
	// Half worn: 140 x 0.2 x 0.5 = 14 off every deal, the repair costs it.
	CHECK(shops::wearOf("sword.bronze@25~3") == 25.0 && shops::wearOf("sword.bronze") == 0.0);
	CHECK(shops::dealPrice(db, "sword.bronze@25", shops::Buy) == 126 && shops::dealPrice(db, "sword.bronze@25", shops::Sell) == 56);
	CHECK(shops::dealPrice(db, "sword.bronze@25", shops::Repair) == 14 && shops::dealPrice(db, "sword.bronze@0.1", shops::Repair) == 1);
	// Spell pieces: the keystone with its runes, a rune's row (100 without one),
	// an enchanted item the item's plus its spell's, a blueprint its prototype's,
	// a material piece the material's.
	CHECK(shops::price(db, "spell:heal{e1}") == 60 && shops::price(db, "keystone:Heal") == 50);
	CHECK(shops::price(db, "rune:r1") == 20 && shops::price(db, "rune:z9") == 100);
	CHECK(shops::price(db, "sword.bronze|heal{e1}") == 200 && shops::price(db, "bp:sword") == 100);
	CHECK(shops::price(db, "material.bronze") == 10 && shops::price(db, "nothing") == 1);
	CHECK(shops::dealPrice(db, "spell:heal{e1}", shops::SpellSell) == 30);
	// A free record.
	CHECK(shops::dealPrice(db, "sword.bronze@25", shops::Buy, shops::coef(5)) == 0 && shops::dealPrice(db, "sword.bronze@25", shops::Repair, shops::coef(5)) == 0);
	// Blueprints only for deconstructable prototypes with a material type.
	CHECK(shops::hasBlueprint("weapons", *db.find("weapons", "sword")) && !shops::hasBlueprint("materials", *db.find("materials", "bronze")));
	CHECK(shops::learnsPrototype("spell_prototypes", *db.find("spell_prototypes", "heal")));
}

EI_TEST_CASE(testShopGenerate, "trader goods") {
	const Database db = spellDb();
	// Shop 2's lists: its own rows, the Gipath witch's ic rune (campaign
	// only), the prototypes sold here.
	const shops::Sold sold = {{"spell_prototypes", {"bolt"}}};
	const shops::Lists l = shops::lists(db, 2, sold);
	CHECK(l.idx == 1 && l.protos.size() == 2 && l.mods.size() == 3 && l.weapons.empty());
	CHECK(shops::lists(db, 2, {}, shops::Edition::Astral).mods.size() == 2 && shops::lists(db, 2, {}).protos.size() == 1);
	// Goods: ten passes of the template (one draw each: taken unless < 50;
	// one template never fills a list as long as the two keystones), the
	// last pass's list kept (GH-323, game.exe 0x69abe0: before, any pass's
	// spell was kept and a pass without the skip followed an empty run), the
	// keystones rand(1..3), the runes rand(20..50) each, in that order; the
	// template fits a healing knowledge of 5 (3 + 2).
	for (uint64_t seed = 1; seed <= 40; ++seed) {
		shops::Pcg rng(seed), mirror(seed);
		const shops::Goods goods = shops::generate(db, 2, sold, {{"healing", 5.0}}, rng);
		bool taken = false;
		for (int t = 0; t < 10; ++t) taken = mirror.range(0, 100) >= 50;
		shops::Goods want;
		if (taken) shops::addGoods(want, "spell:heal{e1}", 1);
		for (const char* k : {"keystone:heal", "keystone:bolt"}) shops::addGoods(want, k, mirror.range(1, 3));
		for (const char* r : {"rune:e1", "rune:r1", "rune:ic"}) shops::addGoods(want, r, mirror.range(20, 50));
		CHECK(goods == want);
	}
	// Round half to even (0x69a740 FISTP): 4.5 is a budget of 4, below the template's 5; 5.5 is 6.
	int half = 0, above = 0;
	for (uint64_t seed = 1; seed <= 40; ++seed) {
		shops::Pcg a(seed), b(seed);
		half += shops::goodsCount(shops::generate(db, 2, sold, {{"healing", 4.5}}, a), "spell:heal{e1}");
		above += shops::goodsCount(shops::generate(db, 2, sold, {{"healing", 5.5}}, b), "spell:heal{e1}");
	}
	CHECK(half == 0 && above > 0);
	shops::Pcg rng(5), mirror(5);
	const shops::Goods goods = shops::generate(db, 2, sold, {{"healing", 5.0}}, rng);
	bool taken = false;
	for (int t = 0; t < 10; ++t) taken = mirror.range(0, 100) >= 50;
	shops::Goods want;
	if (taken) shops::addGoods(want, "spell:heal{e1}", 1);
	for (const char* k : {"keystone:heal", "keystone:bolt"}) shops::addGoods(want, k, mirror.range(1, 3));
	for (const char* r : {"rune:e1", "rune:r1", "rune:ic"}) shops::addGoods(want, r, mirror.range(20, 50));
	CHECK(goods == want);
	// Below the template's complexity: no ready spell.
	shops::Pcg low(5);
	CHECK(shops::goodsCount(shops::generate(db, 2, sold, {{"healing", 4.0}}, low), "spell:heal{e1}") == 0);
	// An item record without item tables sells nothing; a missing record nothing.
	shops::Pcg none(5);
	CHECK(shops::generate(db, 1, {}, {}, none).empty() && shops::generate(db, 9, {}, {}, none).empty());
	// Goods keep their first position when added again.
	shops::Goods g;
	shops::addGoods(g, "a", 1);
	shops::addGoods(g, "b", 2);
	shops::addGoods(g, "a", 3);
	shops::addGoods(g, "c", 0);
	CHECK(g.size() == 2 && g[0].first == "a" && g[0].second == 4 && shops::goodsCount(g, "b") == 2 && shops::goodsCount(g, "c") == 0);
}

EI_TEST_CASE(testShopTrade, "trader buying and selling") {
	const Database db = itemDb();
	// Record 3 deals in items and spells: the worn sword sold (56: half its
	// price less the wear's repair share), a new one bought (140).
	shops::Shop shop;
	shops::addGoods(shop.goods, "sword.bronze", 2);
	shops::addGoods(shop.goods, "keystone:heal", 1);
	shops::Goods bag = {{"sword.bronze@25", 1}, {"skin", 1}};
	int money = 200;
	CHECK(shops::trade(db, 3, {"sword.bronze"}, {"sword.bronze@25"}, shop, bag, money));
	CHECK(money == 116 && shops::goodsCount(bag, "sword.bronze") == 1 && shops::goodsCount(bag, "sword.bronze@25") == 0);
	// The sold sword joins the goods unworn and teaches the record its prototype.
	CHECK(shops::goodsCount(shop.goods, "sword.bronze") == 2 && shop.sold.at("weapons") == std::vector<std::string>{"sword"});
	// Loot sold is destroyed; a keystone bought from the last one.
	CHECK(shops::trade(db, 3, {"keystone:heal"}, {"skin"}, shop, bag, money));
	CHECK(money == 116 + 15 - 50 && shops::goodsCount(shop.goods, "skin") == 0 && shops::goodsCount(shop.goods, "keystone:heal") == 0);
	CHECK(shops::goodsCount(bag, "keystone:heal") == 1 && shop.sold.count("spell_prototypes") == 0 && shop.sold.count("loot_items") == 0);
	// All or nothing: too little money, a piece the record does not deal in,
	// a missing sale, goods sold out, an empty deal.
	const shops::Shop before = shop;
	const shops::Goods bagBefore = bag;
	int poor = 10;
	CHECK(!shops::trade(db, 3, {"sword.bronze"}, {}, shop, bag, poor) && poor == 10);
	CHECK(!shops::trade(db, 1, {}, {"keystone:heal"}, shop, bag, money) && !shops::trade(db, 2, {"sword.bronze"}, {}, shop, bag, money));
	CHECK(!shops::trade(db, 3, {}, {"skin"}, shop, bag, money) && !shops::trade(db, 3, {"keystone:heal"}, {}, shop, bag, money));
	CHECK(!shops::trade(db, 3, {}, {}, shop, bag, money) && !shops::trade(db, 9, {}, {"sword.bronze"}, shop, bag, money));
	CHECK(shop.goods == before.goods && bag == bagBefore && money == 81);
	// Tradeable: not unknown or quest, blueprints of craftable prototypes only.
	CHECK(shops::tradeable(db, "bp:sword") && !shops::tradeable(db, "bp:skin") && !shops::tradeable(db, "nothing"));
	CHECK(!shops::tradeable(db, "sword.bronze", true) && shops::kind(db, "bp:sword") == "blueprint");
	// A charged item keeps its charge spent when sold.
	shops::Shop charged;
	shops::soldTo(db, charged, "sword.bronze@3~2");
	CHECK(shops::goodsCount(charged.goods, "sword.bronze@0~2") == 1);
	// The Gipath witch's runes, once, in the campaign only.
	shops::Shop witch;
	shops::addGoods(witch.goods, "rune:ic", 5);
	shops::migrateStock(2, witch);
	shops::migrateStock(2, witch);
	CHECK(shops::goodsCount(witch.goods, "rune:ic") == 5 && shops::goodsCount(witch.goods, "rune:it") == 20 && witch.gipatInfusions);
	shops::Shop astral;
	shops::migrateStock(2, astral, shops::Edition::Astral);
	shops::migrateStock(3, astral);
	CHECK(astral.goods.empty() && !astral.gipatInfusions);
}

// GitHub #138: the database's armour types, leggings spelt "leggings".
Database armourDb() {
	Database db;
	auto armour = [](const char* name, const char* type) { return node(0, cat({node(0, str(name)), node(1, str(type))})); };
	db.parseFile(node(0, node(0, cat({armour("Leggings", "leggings"), armour("Helm", "helm"), armour("Shirt", "shirt")}))),
		{{"armors", "SSISIIIFFFFIFIXB     ffBUHH", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,absorption,absorption2,apply_wounds,layer_order,unknown2,unknown3"}});
	return db;
}

EI_TEST_CASE(testBlueprintArmourFilters, "blueprint filters: leggings are heavy armour") {
	const Database db = armourDb();
	// Filters 1 / 2: "Blueprints: light armour" / "heavy armour". Before: leggings light, not heavy.
	CHECK(camp::goodsPasses(db, "bp:leggings", 2, false) && !camp::goodsPasses(db, "bp:leggings", 1, false));
	CHECK(camp::goodsPasses(db, "bp:helm", 2, false) && camp::goodsPasses(db, "bp:shirt", 1, false) && !camp::goodsPasses(db, "bp:shirt", 2, false));
	CHECK(play::upperArmorType("leggings") && play::upperArmorType("Leggins") && play::upperArmorType("plate") && !play::upperArmorType("boots"));
}

EI_TEST_CASE(testTradeScreen, "trade screen layout and rules") {
	const Database db = itemDb();
	// The goods row's filters.
	CHECK(camp::goodsPasses(db, "bp:sword", 0, false) && !camp::goodsPasses(db, "bp:sword", 1, false) && camp::goodsPasses(db, "material.bronze", 4, false));
	CHECK(camp::goodsPasses(db, "sword.bronze", 5, false) && camp::goodsPasses(db, "spell:heal", 5, false) && !camp::goodsPasses(db, "skin", 5, false));
	CHECK(camp::goodsPasses(db, "keystone:heal", 2, true) && !camp::goodsPasses(db, "keystone:heal", 0, true) && !camp::goodsPasses(db, "spell:heal", 2, true));
	CHECK(camp::goodsPasses(db, "rune:r1", 3, true) && !camp::goodsPasses(db, "rune:r1", 4, true) && camp::goodsPasses(db, "spell:heal", 5, true));
	// Rows, centre and piles.
	const std::vector<camp::Region> row = camp::goodsRow(0, 3, true);
	CHECK(row.size() == 15 && row[0].texture == "inventory02" && row[0].dest.y == 0 && row[9].uv.x == 2 + 84);
	const std::vector<camp::Region> centre = camp::tradeCentre();
	CHECK(centre.size() == 16 && centre[5].texture == "trade1" && centre[5].uv.x == 128 && centre[15].texture == "trade4");
	CHECK(centre[10].texture == "trade4" && centre[10].uv.x == 28 && centre[10].dest.y == 300);
	const hud::Rect sell5 = camp::pileRect(true, 5);
	CHECK(sell5.x == 300 && sell5.y == 400 && camp::pileRect(false, 3).x == 500 && camp::pileRect(false, 3).y == 100);
	// Side buttons, modes and help.
	CHECK((camp::traderSides("itemtrade", true, false) == std::vector<std::string>{"weapons", "spells", "itemtrade", "itemconstr", "repair", "exit", "accept", "cancel"}));
	// The dressing screen with an item trader: Accept / Cancel for "repair
	// all" (not with i.noconstr); the skills screen has no deal.
	CHECK((camp::traderSides("weapons", true, true) == std::vector<std::string>{"weapons", "spells", "itemtrade", "itemconstr", "repair", "spelltrade", "spellconstr", "exit", "accept", "cancel"}));
	CHECK((camp::traderSides("weapons", true, false, true) == std::vector<std::string>{"weapons", "spells", "itemtrade", "repair", "exit"}));
	CHECK((camp::traderSides("weapons", false, true) == std::vector<std::string>{"weapons", "spells", "spelltrade", "spellconstr", "exit"}));
	CHECK((camp::traderSides("spells", true, false) == std::vector<std::string>{"weapons", "spells", "itemtrade", "itemconstr", "repair", "exit"}));
	CHECK(camp::firstMode(true, true) == "itemtrade" && camp::firstMode(false, true) == "spelltrade" && camp::firstMode(false, false) == "weapons");
	CHECK(camp::tradeBagFilter("spelltrade") == 0 && camp::tradeBagFilter("itemtrade") == 5);
	CHECK(camp::tradeBagFilter("spells") == 0 && camp::tradeBagFilter("weapons") == camp::AllFilter);
	CHECK(camp::tradeAccepts("itemtrade", "weapon") && !camp::tradeAccepts("itemtrade", "rune") && !camp::tradeAccepts("itemtrade", "quest"));
	CHECK(camp::tradeAccepts("spelltrade", "keystone") && !camp::tradeAccepts("spelltrade", "weapon") && !camp::tradeAccepts("weapons", "weapon"));
	CHECK(camp::goodsHelp(true) == 24 && camp::pileHelp(false, false) == 11 && camp::pileHelp(true, true) == 18 && camp::modeHelp("spelltrade") == 101);
	// Piles: eight cells, a stack stays in its cell.
	std::vector<std::string> pile = {"a", "b", "a", "c", "d", "e", "f", "g", "h"};
	CHECK(camp::unique(pile).size() == 8 && camp::pileAccepts(pile, 9, "a") && !camp::pileAccepts(pile, 9, "z"));
	CHECK(!camp::pileAccepts({}, 4096, "a") && camp::pileAccepts({}, 0, "a"));
	// The deal widget: buys less sales, shown negated.
	const camp::TradeDeal d = camp::tradeDeal("itemtrade", {140, 50}, {56});
	CHECK(d.label == "camp_item_trade" && d.total == 134 && d.can && d.cancel && camp::dealAmount(d.total) == "-134");
	CHECK(camp::tradeDeal("spelltrade", {}, {30}).total == -30 && camp::dealAmount(-30) == "+30" && camp::dealAmount(0) == "0");
	CHECK(camp::tradeDeal("itemtrade", {}, {}).label.empty() && !camp::tradeDeal("weapons", {1}, {}).can);
	// The goods row's hit tests at y 0.
	CHECK(camp::filterAt(10, 40, 0) == 1 && camp::rowArrowAt(40, 50, 0) == -1 && camp::filterAt(10, 40) == -1);
}

EI_TEST_CASE(testShopRepair, "trader repairs") {
	const Database db = itemDb();
	// Items.with_wear(item, 0): the mark goes, a spent charge stays.
	CHECK(shops::repaired("sword.bronze@25") == "sword.bronze" && shops::repaired("sword.bronze@3~2") == "sword.bronze@0~2" && shops::repaired("skin") == "skin");
	// Script FixItems (bz13h): every list repaired, the bag's equal stacks merged.
	std::vector<std::string> gear{"sword.bronze@25", "helm.iron", "wand.wood@3~2"};
	CHECK(shops::fixItems(gear) == 2 && (gear == std::vector<std::string>{"sword.bronze", "helm.iron", "wand.wood@0~2"}));
	CHECK(shops::fixItems(gear) == 0);
	shops::Goods fixBag{{"helm.iron@40.5", 1}, {"skin", 3}, {"helm.iron", 2}, {"helm.iron@7", 1}};
	CHECK(shops::fixItems(fixBag) == 2 && (fixBag == shops::Goods{{"helm.iron", 4}, {"skin", 3}}));
	// The pile from the bag: two worn swords (14 each at record 3), all at once.
	shops::Goods bag = {{"sword.bronze@25", 2}, {"skin", 1}};
	int money = 100;
	CHECK(shops::repair(db, 3, {"sword.bronze@25", "sword.bronze@25"}, bag, money));
	CHECK(money == 72 && shops::goodsCount(bag, "sword.bronze") == 2 && shops::goodsCount(bag, "sword.bronze@25") == 0 && shops::goodsCount(bag, "skin") == 1);
	// All or nothing: unworn, not a weapon or armour, missing, too poor, a
	// record without items, an empty batch.
	shops::Goods worn = {{"sword.bronze@25", 1}};
	int poor = 13;
	CHECK(!shops::repair(db, 3, {"sword.bronze@25"}, worn, poor) && poor == 13 && shops::goodsCount(worn, "sword.bronze@25") == 1);
	int purse = 100;
	CHECK(!shops::repair(db, 3, {"sword.bronze"}, bag, purse) && !shops::repair(db, 3, {"skin"}, bag, purse));
	CHECK(!shops::repair(db, 3, {"sword.bronze@25", "sword.bronze@25"}, worn, purse) && !shops::repair(db, 2, {"sword.bronze@25"}, worn, purse));
	CHECK(!shops::repair(db, 3, {}, worn, purse) && purse == 100 && shops::goodsCount(worn, "sword.bronze@25") == 1);
	// AUD-2ca64bf: the world recharged the staged copy while the camp was open (its "~" part changed); the copy with
	// the same item and wear is repaired, keeping its current charge. Another wear is another copy.
	shops::Goods charged = {{"sword.bronze@25~1.5", 1}};
	int charges = 100;
	CHECK(shops::repair(db, 3, {"sword.bronze@25~2"}, charged, charges) && charges == 86 && shops::goodsCount(charged, "sword.bronze@0~1.5") == 1);
	shops::Goods full = {{"sword.bronze@25", 1}};
	CHECK(shops::repair(db, 3, {"sword.bronze@25~0.5"}, full, charges) && shops::goodsCount(full, "sword.bronze") == 1);
	shops::Goods other = {{"sword.bronze@10~1", 1}};
	CHECK(!shops::repair(db, 3, {"sword.bronze@25~1"}, other, charges) && shops::goodsCount(other, "sword.bronze@10~1") == 1);
	// AUD-85a25ee: a repair works on the bag's stacks, not on every copy: half a million unrelated copies are two rows,
	// and the result is the copy list's restacked (the first copy of the first matching stack repaired, stacks merged
	// in their first place, the exact copy before a recharged one).
	{
		const auto byCopies = [&db](const std::vector<std::string>& items, shops::Goods bag, int& purse) {
			std::vector<std::string> list;
			for (const auto& [item, n] : bag)
				for (int i = 0; i < n; ++i) list.push_back(item);
			if (!shops::repair(db, 3, items, {&list}, purse)) return std::optional<shops::Goods>();
			shops::Goods out;
			for (const std::string& item : list) shops::addGoods(out, item, 1);
			return std::optional<shops::Goods>(out);
		};
		const std::vector<std::pair<std::vector<std::string>, shops::Goods>> cases = {
			{{"sword.bronze@25"}, {{"skin", 3}, {"sword.bronze@25", 3}, {"sword.bronze", 1}}},
			{{"sword.bronze@25", "sword.bronze@25"}, {{"sword.bronze@25", 2}, {"skin", 1}}},
			{{"sword.bronze@25~1"}, {{"sword.bronze@25~2", 2}, {"sword.bronze@25~1", 1}}},
			{{"sword.bronze@25~2", "sword.bronze@25~2"}, {{"sword.bronze@25~1.5", 1}, {"skin", 1}, {"sword.bronze@25~2", 1}}},
			{{"sword.bronze@25", "sword.bronze@25"}, {{"sword.bronze@25", 1}}},
		};
		for (const auto& [items, start] : cases) {
			int a = 100, b = 100;
			shops::Goods bag = start;
			const std::optional<shops::Goods> want = byCopies(items, start, a);
			const bool done = shops::repair(db, 3, items, bag, b);
			CHECK(done == want.has_value() && a == b && (done ? bag == *want : bag == start));
		}
		shops::Goods big = {{"skin", 500000}, {"sword.bronze@25", 1}};
		int purse = 100;
		size_t rows = 0;
		CHECK(shops::repair(db, 3, {"sword.bronze@25"}, big, purse, shops::Edition::Campaign, &rows));
		CHECK(rows == 2 && purse == 86 && (big == shops::Goods{{"skin", 500000}, {"sword.bronze", 1}}));
	}
	// The exact copy before a recharged one.
	std::vector<std::string> pair{"sword.bronze@25~2", "sword.bronze@25~1"}, none;
	CHECK(shops::repair(db, 5, {"sword.bronze@25~1"}, {&pair, &none}, charges)
		&& (pair == std::vector<std::string>{"sword.bronze@25~2", "sword.bronze@0~1"}));
	// "Repair all": the hero's weapons then armour, each found copy in place;
	// the free record charges nothing.
	std::vector<std::string> weapons = {"sword.bronze", "sword.bronze@25"}, armors;
	CHECK(shops::repair(db, 5, {"sword.bronze@25"}, {&weapons, &armors}, purse) && purse == 100);
	CHECK((weapons == std::vector<std::string>{"sword.bronze", "sword.bronze"}));
	// The screen: the pile's cells, its accepts, the deals, the bag filter.
	const hud::Rect r5 = camp::repairRect(5);
	CHECK(r5.x == 300 && r5.y == 200 && camp::repairRect(15).x == 500 && camp::repairRect(15).y == 400);
	CHECK(camp::repairPileAccepts("sword.bronze@25", 15) && !camp::repairPileAccepts("sword.bronze@25", 16) && !camp::repairPileAccepts("sword.bronze", 0));
	const camp::TradeDeal all = camp::repairDeal(true, {14, 3});
	CHECK(all.label == "camp_repair_all" && all.total == 17 && all.can && !all.cancel);
	const camp::TradeDeal pile = camp::repairDeal(false, {14});
	CHECK(pile.label == "camp_item_repair" && pile.total == 14 && pile.can && pile.cancel && camp::repairDeal(false, {}).label.empty());
	CHECK(camp::tradeBagFilter("repair") == 2 && camp::filterKind(2, false, true) == "repairable" && camp::modeHelp("repair") == 104);
	CHECK(camp::passes("weapon", "sword.bronze@25", 2, false, true) && !camp::passes("weapon", "sword.bronze", 2, false, true));
	CHECK(!camp::passes("loot", "skin@1", 2, false, true) && camp::passes("weapon", "sword.bronze", 2));
	// The centre's tiles and the item group's script overrides.
	const std::vector<camp::Region> centre = camp::tradeCentre("repair");
	CHECK(centre.size() == 16 && centre[0].texture == "repair1" && centre[15].texture == "repair4");
	CHECK(camp::groupOffered(true, 0, 0) && !camp::groupOffered(true, 1, 0) && camp::groupOffered(false, 0, 1) && camp::groupOffered(false, 1, 1));
}

EI_TEST_CASE(testShopConstruct, "trader item constructor") {
	const Database db = itemDb();
	// The blueprint helpers: the sword's blueprint, its metal materials, four
	// components; a skin is neither craftable nor deconstructable.
	CHECK(shops::plain("sword.bronze|heal@25") == "sword.bronze" && shops::spellOf("sword.bronze|heal@25") == "heal" && shops::spellOf("sword.bronze").empty());
	CHECK(shops::blueprintOf(db, "sword.bronze@25") == "bp:sword" && shops::materialOf(db, "sword.bronze") == "bronze");
	CHECK(shops::validBlueprint(db, "bp:sword") && !shops::validBlueprint(db, "bp:skin") && !shops::validBlueprint(db, "sword"));
	CHECK((shops::materialsFor(db, "bp:sword") == std::vector<std::string>{"bronze"}) && shops::materialFits(db, "bp:sword", "Bronze") && !shops::materialFits(db, "bp:sword", "oak"));
	CHECK(shops::components(db, "bp:sword") == 4 && shops::components(db, "bp:skin") == 1);
	CHECK(shops::canDeconstruct(db, "sword.bronze@25") && !shops::canDeconstruct(db, "skin") && !shops::canDeconstruct(db, "sword"));
	// Prices at record 3: the finished sword at the Constr rate, the missing
	// pieces at their buy prices.
	const shops::Coef r3 = shops::coef(3);
	const int built = int(double(shops::price(db, "sword.bronze")) * r3[shops::Constr]);
	CHECK(shops::constructPrice(db, "bp:sword", "bronze", "", r3) == built);
	CHECK(shops::constrCost(db, "", "bp:sword", "bronze", "", {{"bp:sword", 1}, {"material.bronze", 4}}, r3) == built);
	const int unit = shops::buyPrice(db, "material.bronze", r3), plan = shops::buyPrice(db, "bp:sword", r3);
	CHECK(unit > 0 && plan > 0);
	CHECK(shops::constrCost(db, "", "bp:sword", "bronze", "", {{"material.bronze", 1}}, r3) == built + 3 * unit + plan);
	CHECK(shops::constrCost(db, "sword.bronze", "", "", "", {}, r3) == shops::deconstructPrice(db, "sword.bronze", r3));
	// GitHub #324 item 5: a trader's item costs its purchase and its take-apart together.
	CHECK(shops::constrCost(db, "sword.bronze", "", "", "", {}, r3, 0, false, true)
		== shops::deconstructPrice(db, "sword.bronze", r3) + shops::buyPrice(db, "sword.bronze", r3));
	CHECK(shops::constrCost(db, "", "bp:sword", "", "", {}, r3) == 0);
	// Built from the bag: blueprint and units used up, the sword added.
	shops::Shop shop;
	shops::Goods bag = {{"bp:sword", 1}, {"material.bronze", 5}};
	int money = 1000;
	CHECK(shops::construct(db, 3, "bp:sword", "bronze", "", shop, bag, nullptr, money));
	CHECK(money == 1000 - built && shops::goodsCount(bag, "sword.bronze") == 1 && shops::goodsCount(bag, "bp:sword") == 0 && shops::goodsCount(bag, "material.bronze") == 1);
	// The missing pieces come from the goods at their buy price.
	shops::Shop stocked;
	stocked.goods = {{"bp:sword", 1}, {"material.bronze", 9}};
	shops::Goods few = {{"material.bronze", 1}};
	int purse = 1000;
	CHECK(shops::construct(db, 3, "bp:sword", "bronze", "", stocked, few, nullptr, purse));
	CHECK(purse == 1000 - built - 3 * unit - plan && shops::goodsCount(stocked.goods, "material.bronze") == 6 && shops::goodsCount(stocked.goods, "bp:sword") == 0);
	CHECK(shops::goodsCount(few, "sword.bronze") == 1 && shops::goodsCount(few, "material.bronze") == 0);
	// All or nothing: too poor, pieces missing everywhere, a record without
	// items, a material of the wrong type.
	shops::Goods kept = {{"bp:sword", 1}, {"material.bronze", 4}};
	int poor = built - 1;
	CHECK(!shops::construct(db, 3, "bp:sword", "bronze", "", shop, kept, nullptr, poor) && poor == built - 1 && shops::goodsCount(kept, "bp:sword") == 1);
	shops::Goods none = {{"bp:sword", 1}};
	int rich = 100000;
	CHECK(!shops::construct(db, 3, "bp:sword", "bronze", "", shop, none, nullptr, rich) && rich == 100000 && shops::goodsCount(none, "bp:sword") == 1);
	CHECK(!shops::construct(db, 2, "bp:sword", "bronze", "", stocked, kept, nullptr, rich) && !shops::construct(db, 3, "bp:sword", "oak", "", stocked, kept, nullptr, rich));
	// A spell that does not fit (no "ic" / "it" rune for a weapon) leaves the
	// hero's spells and the bag alone.
	std::vector<std::string> known = {"heal"};
	CHECK(!shops::canEnchant(db, "sword.bronze", "heal") && !shops::construct(db, 3, "bp:sword", "bronze", "heal", shop, kept, &known, rich));
	CHECK(known.size() == 1 && shops::goodsCount(kept, "material.bronze") == 4 && rich == 100000);
	// Taken apart: the blueprint and four units back for the deconstruct price.
	shops::Goods ready = {{"sword.bronze@25", 1}};
	int fee = 1000;
	const int apart = shops::deconstructPrice(db, "sword.bronze@25", r3);
	CHECK(apart >= shops::deconstructPrice(db, "sword.bronze", r3));
	CHECK(shops::deconstruct(db, 3, "sword.bronze@25", ready, fee) && fee == 1000 - apart);
	CHECK(shops::goodsCount(ready, "sword.bronze@25") == 0 && shops::goodsCount(ready, "bp:sword") == 1 && shops::goodsCount(ready, "material.bronze") == 4);
	shops::Goods skin = {{"skin", 1}};
	CHECK(!shops::deconstruct(db, 3, "skin", skin, fee) && !shops::deconstruct(db, 3, "sword.bronze", skin, fee) && shops::goodsCount(skin, "skin") == 1);
	// AUD-2ca64bf: a copy the world recharged since it was staged is still taken apart.
	shops::Goods recharged = {{"sword.bronze@25~1", 1}};
	int apartFee = 1000;
	CHECK(shops::deconstruct(db, 3, "sword.bronze@25~2", recharged, apartFee) && shops::goodsCount(recharged, "sword.bronze@25~1") == 0 && apartFee < 1000);
	// GitHub #324 item 5: a trader's sword bought and taken apart in one deal, all or nothing.
	{
		shops::Shop stall;
		stall.goods = {{"sword.bronze", 1}};
		shops::Goods mine;
		const int both = shops::buyPrice(db, "sword.bronze", r3) + shops::deconstructPrice(db, "sword.bronze", r3);
		int poor = both - 1, purse = both + 5;
		CHECK(!shops::deconstructGoods(db, 3, "sword.bronze", stall, mine, poor) && poor == both - 1 && shops::goodsCount(stall.goods, "sword.bronze") == 1 && mine.empty());
		CHECK(shops::deconstructGoods(db, 3, "sword.bronze", stall, mine, purse) && purse == 5);
		CHECK(shops::goodsCount(stall.goods, "sword.bronze") == 0 && shops::goodsCount(mine, "bp:sword") == 1 && shops::goodsCount(mine, "material.bronze") == 4);
		int more = 100000;
		CHECK(!shops::deconstructGoods(db, 3, "sword.bronze", stall, mine, more) && more == 100000);
		shops::Shop skins;
		skins.goods = {{"skin", 1}};
		CHECK(!shops::deconstructGoods(db, 3, "skin", skins, mine, more));
	}

	// The screen (CampView "itemconstr"): cells, centre, help, side button.
	CHECK(camp::constrReadyRect().x == 200 && camp::constrReadyRect().y == 250 && camp::constrBpRect().x == 300 && camp::constrSpellRect().y == 300);
	const hud::Rect preview = camp::constrPreviewRect();
	CHECK(preview.x + preview.w < camp::constrBpRect().x && preview.y + preview.h < camp::constrReadyRect().y);
	CHECK(camp::constrMatRect(5).x == 500 && camp::constrMatRect(5).y == 200 && camp::constrMatRect(3).x == 400 && camp::constrMatRect(3).y == 400);
	const std::vector<camp::Region> centre = camp::constrCentre();
	CHECK(centre.size() == 4 && centre[3].texture == "constritem4" && centre[3].dest.x == 400 && centre[3].dest.y == 300 && centre[3].dest.w == 200);
	CHECK(camp::tradeBagFilter("itemconstr") == 0 && camp::modeHelp("itemconstr") == 102 && camp::ConstrMatHelp == 15);
	CHECK((camp::traderSides("itemconstr", true, false) == std::vector<std::string>{"weapons", "spells", "itemtrade", "itemconstr", "repair", "exit", "accept", "cancel"}));
	// Moves: a blueprint, then a material that fits; a skin is refused; a bag
	// item that comes apart replaces the pile; the cells give things back.
	camp::ConstrPile c;
	CHECK(!camp::constrTake(db, c, "skin", true) && c.empty());
	// GitHub #131 case 5: no material before a blueprint (before: it took a material cell).
	CHECK(!camp::constrTake(db, c, "material.bronze", false) && c.mat.empty() && c.empty());
	CHECK(camp::constrTake(db, c, "bp:sword", true) && c.bp == "bp:sword" && c.mat.empty());
	CHECK(camp::constrTake(db, c, "material.bronze", false) && c.mat == "bronze");
	camp::ConstrView v = camp::constrView(db, c);
	CHECK(v.result == "sword.bronze" && v.matUnit == "material.bronze" && v.mats == 4 && v.bp == "bp:sword");
	// GitHub #324 item 1: with 3 units in the bag and the goods together, 3 of the 4 cells fill (before: all 4).
	CHECK(camp::constrView(db, c, 3).mats == 3 && camp::constrView(db, c, 3).result == "sword.bronze");
	CHECK(camp::constrView(db, c, 9).mats == 4 && camp::constrView(db, c, 0).mats == 0);
	// GitHub #324: the cells left empty are the needed ones (before: no count, drawn as nothing).
	CHECK(camp::constrView(db, c, 3).needed == 1 && camp::constrView(db, c, 9).needed == 0 && camp::constrView(db, c, 0).needed == 4 && v.needed == 0);
	CHECK(camp::constrView(db, {"", "bp:sword", "", ""}).needed == 4 && camp::constrView(db, camp::ConstrPile{}).needed == 0);
	// GitHub #326: a blueprint piled with no material yet: its 4 cells are needed and the other 4 unused (before: the
	// view counted 4 filled cells, so the pulse lit cells 4..7, the ones the sword does not use).
	{
		const camp::ConstrView e = camp::constrView(db, {"", "bp:sword", "", ""});
		CHECK(e.mats == 0);
		for (int i = 0; i < camp::ConstrMatCells; ++i)
			CHECK(camp::constrCellState(e, i) == (i < 4 ? camp::ConstrCell::Needed : camp::ConstrCell::Unused));
		// 3 units held: 3 filled, 1 needed, 4 unused; all held: 4 filled, 4 unused; no blueprint: plain.
		const camp::ConstrView h = camp::constrView(db, c, 3);
		CHECK(camp::constrCellState(h, 2) == camp::ConstrCell::Filled && camp::constrCellState(h, 3) == camp::ConstrCell::Needed
			&& camp::constrCellState(h, 4) == camp::ConstrCell::Unused && camp::constrCellState(h, 7) == camp::ConstrCell::Unused);
		const camp::ConstrView f = camp::constrView(db, c, 9);
		CHECK(camp::constrCellState(f, 3) == camp::ConstrCell::Filled && camp::constrCellState(f, 4) == camp::ConstrCell::Unused);
		const camp::ConstrView n = camp::constrView(db, camp::ConstrPile{});
		CHECK(camp::constrCellState(n, 0) == camp::ConstrCell::Plain && camp::constrCellState(n, 7) == camp::ConstrCell::Plain
			&& camp::constrCellState(e, -1) == camp::ConstrCell::Plain && camp::constrCellState(e, 8) == camp::ConstrCell::Plain);
		// The pulse goes smoothly between 130/255 and 240/255 (before: a small sine on a red fill): no step over
		// 1/60 s is larger than the slope allows.
		CHECK(std::fabs(camp::constrPulse(0.0).alpha - 240.0f / 255.0f) < 1e-4f);
		CHECK(std::fabs(camp::constrPulse(3.14159265358979 / 5.0).alpha - 130.0f / 255.0f) < 1e-4f);
		float worst = 0.0f, lo = 1.0f, hi = 0.0f;
		for (int k = 1; k < 600; ++k) {
			const float a = camp::constrPulse(k / 60.0).alpha, b = camp::constrPulse((k - 1) / 60.0).alpha;
			worst = std::max(worst, std::fabs(a - b));
			lo = std::min(lo, a);
			hi = std::max(hi, a);
		}
		CHECK(worst < 0.04f && lo < 0.52f && hi > 0.93f);
		CHECK(std::fabs(camp::constrPulse(1e6).alpha - camp::constrPulse(1e6 + 2.0 * 3.14159265358979 / 5.0).alpha) < 1e-3f);
		// GitHub #326 item 3, the stall: Windows' FPlatformTime::Seconds (Slate's GetCurrentTime) starts at 2^24 s, where
		// the old pulse's float(time) moves in 2 s steps, so it stood still for 2 s and jumped. constrPulse takes the
		// double: at the real clock a frame's step stays small and the pulse moves every frame.
		constexpr double Clock = 16777216.0;
		int stuck = 0, oldStuck = 0;
		worst = 0.0f;
		for (int k = 1; k < 240; ++k) {
			const double t = Clock + 37.25 + k / 60.0, u = Clock + 37.25 + (k - 1) / 60.0;
			const float d = std::fabs(camp::constrPulse(t).alpha - camp::constrPulse(u).alpha);
			worst = std::max(worst, d);
			stuck += d == 0.0f ? 1 : 0;
			oldStuck += float(t) == float(u) ? 1 : 0;  // the old cast: the same time on most frames
		}
		CHECK(worst < 0.04f && stuck < 5);
		CHECK(oldStuck > 200);
	}
	CHECK(!camp::constrTake(db, c, "spell:heal", true) && c.spell.empty());
	// GitHub #324 item 5: a trader's item is piled to be bought and taken apart (before: refused from the goods).
	CHECK(camp::constrTake(db, c, "sword.bronze", false) && c.ready == "sword.bronze" && c.readyFromShop && c.bp.empty());
	CHECK(camp::constrGoodsUsed(db, c, "sword.bronze", 0, 1) == 1 && camp::constrBagLeft(db, c, "sword.bronze", 1) == 1);
	CHECK(camp::constrTake(db, c, "sword.bronze@25", true) && c.ready == "sword.bronze@25" && !c.readyFromShop && c.bp.empty() && c.mat.empty());
	v = camp::constrView(db, c);
	CHECK(v.result == "sword.bronze@25" && v.bp.empty() && v.matUnit.empty() && v.mats == 0);
	camp::constrDrop(c, "cready");
	CHECK(c.empty());
	c.mat = "bronze";
	CHECK(camp::constrView(db, c).mats == 1 && camp::constrView(db, c).result.empty() && !camp::constrReadyBuilds(c));
	c = {"", "bp:sword", "bronze", ""};
	// GitHub #131 case 4: a click on the preview builds it and keeps the material (before: cleared it).
	CHECK(camp::constrReadyBuilds(c));
	camp::constrDrop(c, "cready");
	CHECK(c.mat == "bronze" && c.bp == "bp:sword");
	CHECK(!camp::constrReadyBuilds({"sword.bronze@25", "", "", ""}) && !camp::constrReadyBuilds({"", "bp:sword", "", ""}));
	camp::constrDrop(c, "cspell");
	CHECK(c.bp == "bp:sword" && c.mat == "bronze");
	camp::constrDrop(c, "cmat");
	CHECK(c.mat.empty() && c.bp == "bp:sword");
	// Goods prices: a material for the blueprint while none is piled; a
	// blueprint or a ready item only into an empty pile; the bag never.
	CHECK(camp::constrAccepts(db, c, "material.bronze", true) && !camp::constrAccepts(db, c, "material.bronze", false) && !camp::constrAccepts(db, c, "bp:sword", true));
	CHECK(camp::constrAccepts(db, camp::ConstrPile{}, "bp:sword", true) && camp::constrAccepts(db, camp::ConstrPile{}, "sword.bronze", true) && !camp::constrAccepts(db, camp::ConstrPile{}, "skin", true));
	// Red rows (issue 125): a material the piled blueprint is not made of, in the bag as among the goods; every
	// material without a blueprint (GitHub #131 case 5); never the blueprint's own material or another kind of item.
	CHECK(camp::constrMaterialRefused(db, c, "material.oak") && !camp::constrMaterialRefused(db, c, "material.bronze") && !camp::constrMaterialRefused(db, c, "material.Bronze"));
	CHECK(camp::constrMaterialRefused(db, camp::ConstrPile{}, "material.oak") && camp::constrMaterialRefused(db, camp::ConstrPile{}, "material.bronze")
		&& !camp::constrMaterialRefused(db, c, "bp:sword") && !camp::constrMaterialRefused(db, c, "sword.bronze"));
	// GitHub #324 item 7: one refusal rule for the red rows and the cancel sound, spells included (before: only
	// materials were red, and a spell the pile could not take looked takeable).
	CHECK(camp::constrRefused(db, c, "material.oak") && !camp::constrRefused(db, c, "material.bronze") && !camp::constrRefused(db, c, "bp:sword"));
	CHECK(camp::constrRefused(db, c, "spell:heal") == !camp::spellFits(db, c, "spell:heal") && camp::constrRefused(db, camp::ConstrPile{}, "spell:heal"));
	CHECK(camp::constrRefused(db, camp::ConstrPile{}, "material.bronze") && !camp::constrRefused(db, camp::ConstrPile{}, "bp:sword"));
	// GitHub #324 item 4: a settled deal keeps its pieces in the pile (before: the pile emptied every time).
	{
		const camp::ConstrPile made = camp::constrAfterDeal(db, false, {"sword.bronze"});
		CHECK(made.ready == "sword.bronze" && made.bp.empty() && made.mat.empty());
		CHECK(camp::constrAfterDeal(db, false, {"skin"}).empty() && camp::constrAfterDeal(db, false, {}).empty());
		const camp::ConstrPile parts = camp::constrAfterDeal(db, true, {"bp:sword", "material.Bronze"});
		CHECK(parts.ready.empty() && parts.bp == "bp:sword" && parts.mat == "bronze" && parts.spell.empty() && camp::constrReadyBuilds(parts));
		CHECK(camp::constrAfterDeal(db, true, {"bp:sword", "material.oak"}).mat.empty());
	}
	// GitHub #324 item 6: a pile kept across shop pages drops what is no longer at hand.
	{
		std::map<std::string, int> bag, shop;
		const camp::HeldCount held = [&](const std::string& id, const std::string& from) {
			const auto& m = from == "shop" ? shop : bag;
			const auto it = m.find(id);
			return it == m.end() ? 0 : it->second;
		};
		camp::ConstrPile kept{"", "bp:sword", "bronze", ""};
		bag = {{"bp:sword", 1}};
		shop = {{"material.bronze", 4}};
		camp::constrKeepHeld(kept, held);
		CHECK(kept.bp == "bp:sword" && kept.mat == "bronze");
		shop.clear();
		camp::constrKeepHeld(kept, held);
		CHECK(kept.bp == "bp:sword" && kept.mat.empty());
		bag.clear();
		camp::constrKeepHeld(kept, held);
		CHECK(kept.empty());
		camp::ConstrPile ready{"sword.bronze@25", "", "", ""};
		camp::constrKeepHeld(ready, held);
		CHECK(ready.empty());
		camp::SpellPile s;
		s.spell = "heal";
		s.from = "bag";
		s.runes = {"rune:power", "rune:power"};
		s.runeFrom = {"bag", "shop"};
		bag = {{"keystone:heal", 1}, {"rune:power", 1}};
		camp::spellKeepHeld(s, held);
		CHECK(s.spell == "heal" && s.runes == std::vector<std::string>{"rune:power"} && s.runeFrom == std::vector<std::string>{"bag"});
		bag.clear();
		camp::spellKeepHeld(s, held);
		CHECK(s.empty() && s.runes.empty());
	}
	CHECK(camp::constrPasses(db, "bp:sword") && camp::constrPasses(db, "material.bronze") && camp::constrPasses(db, "sword.bronze@25") && camp::constrPasses(db, "spell:heal") && !camp::constrPasses(db, "skin"));
	// GitHub #136: the goods' "All items" in the constructor: made weapons and armour only (before: constrPasses).
	CHECK(camp::constrGoodsPasses(db, "sword.bronze@25") && !camp::constrGoodsPasses(db, "bp:sword") && !camp::constrGoodsPasses(db, "material.bronze"));
	CHECK(!camp::constrGoodsPasses(db, "spell:heal") && !camp::constrGoodsPasses(db, "skin"));
	// The pile's own copies leave the rows: the blueprint, the units it needs.
	c = {"", "bp:sword", "bronze", ""};
	CHECK(camp::constrBagLeft(db, c, "bp:sword", 1) == 0 && camp::constrBagLeft(db, c, "material.bronze", 9) == 5 && camp::constrBagLeft(db, c, "material.bronze", 2) == 0);
	CHECK(camp::constrGoodsUsed(db, c, "bp:sword", 1) == 0 && camp::constrGoodsUsed(db, c, "bp:sword", 0) == 1 && camp::constrGoodsUsed(db, c, "material.bronze", 1) == 3);
	CHECK(camp::constrBagLeft(db, c, "spell:heal", 0) == 1 && camp::constrBagLeft(db, {"", "bp:sword", "bronze", "spell:heal"}, "spell:heal", 1) == 0);
	CHECK(camp::constrBagLeft(db, c, "skin", 2) == 2 && camp::constrGoodsUsed(db, camp::ConstrPile{}, "material.bronze", 0) == 0);
	// The deals: construct / deconstruct with the cost given, Cancel while
	// anything is piled, nothing with only a blueprint.
	camp::TradeDeal d = camp::constrDeal(db, c, 40);
	CHECK(d.label == "camp_item_constr" && d.total == 40 && d.can && d.cancel);
	d = camp::constrDeal(db, {"sword.bronze", "", "", ""}, 7);
	CHECK(d.label == "camp_item_deconstr" && d.total == 7 && d.can && d.cancel);
	d = camp::constrDeal(db, {"", "bp:sword", "", ""}, 0);
	CHECK(d.label.empty() && !d.can && d.cancel && !camp::constrDeal(db, {}, 0).cancel);
	// GitHub #131 case 2: the sword takes 4 bronze; one unit left between the bag and the goods is no build to offer
	// (before: Accept stayed lit and the press was refused).
	CHECK(shops::constructStocked(db, "bp:sword", "bronze", {{"bp:sword", 1}, {"material.bronze", 3}}, {{"material.bronze", 1}}));
	CHECK(shops::constructStocked(db, "bp:sword", "Bronze", {}, {{"bp:sword", 1}, {"material.bronze", 4}}));
	CHECK(!shops::constructStocked(db, "bp:sword", "bronze", {{"bp:sword", 1}}, {{"material.bronze", 1}}));
	CHECK(!shops::constructStocked(db, "bp:sword", "bronze", {{"material.bronze", 4}}, {}));
	d = camp::constrDeal(db, c, 40, false);
	CHECK(d.label == "camp_item_constr" && !d.can && d.cancel);
	CHECK(camp::constrDeal(db, {"sword.bronze", "", "", ""}, 7, false).can);
	// deal_info's money check: outside the skills screen a deal costing more
	// than the purse cannot be accepted (sales give money back).
	camp::TradeDeal dear = camp::constrDeal(db, c, 40);
	camp::capDeal(dear, 39);
	CHECK(!dear.can);
	camp::TradeDeal fine = camp::constrDeal(db, c, 40);
	camp::capDeal(fine, 40);
	CHECK(fine.can);
	camp::TradeDeal sale = camp::tradeDeal("itemtrade", {}, {50});
	camp::capDeal(sale, 0);
	CHECK(sale.can && sale.total < 0);
}

namespace {
// spells.sdb for the spell constructor: heal (healing, price 50, stamina 5,
// complexity 3) takes range (type 0) and effect (type 3) runes, not
// targets (type 1); runes e1 (effect, price 10, stamina 1, complexity 2),
// r1 (range, 20, 1, 1), t1 (targets), m1 (a stamina rune, type 5) and m2
// (one lowering the stamina by 3).
Database constrSpellDb() {
	auto mod = [](const char* code, float price, uint32_t type, uint32_t complex, float mana = 1) {
		return node(0, cat({node(0, str(code)), node(1, str(code)), node(2, f32(price)), node(3, u32(type)), node(4, f32(mana)), node(5, f32(1)),
			node(6, u32(complex)), node(8, u32(2))}));
	};
	const Bytes protos = node(0, node(0, cat({node(0, str("heal")), node(1, str("heal")), node(2, str("healing")), node(3, f32(50)), node(5, f32(5)),
		node(20, Bytes{1, 0, 0, 1, 0}), node(21, u32(3)), node(22, u32(2))})));
	const Bytes mods = node(1, cat({mod("e1", 10, 3, 2), mod("r1", 20, 0, 1), mod("t1", 20, 1, 1), mod("m1", 5, 5, 1), mod("m2", 5, 5, 1, -3)}));
	Database db;
	db.parseFile(node(0, cat({protos, mods})), {{"spell_prototypes", ProtoSpec, ProtoCols},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"}});
	return db;
}
}  // namespace

EI_TEST_CASE(testSpellTextSkipsForbiddenRunes, "a spell's text skips the runes its prototype forbids (ACC-8375b38)") {
	const Database db = constrSpellDb();
	// Heal's "mods" flags allow range and effect runes, not targets (type 1). The original's text spells
	// (CreateSpellFromText -> AddModifier, refused by AllowsModifier) skip such a rune and still make the spell.
	const spells::Spell plain = spells::parse(db, "heal"), targets = spells::parse(db, "heal{t1}");
	CHECK(plain.proto && targets.proto);
	CHECK(targets.mana == plain.mana && targets.complex == plain.complex && targets.price == plain.price && targets.targets == plain.targets);
	const spells::Spell effect = spells::parse(db, "heal{e1}"), mixed = spells::parse(db, "heal{t1;e1;t1}");
	CHECK(effect.mana > plain.mana && effect.complex == plain.complex + 2);
	CHECK(mixed.mana == effect.mana && mixed.complex == effect.complex && mixed.price == effect.price && mixed.effect == effect.effect);
	// The text is kept as written (the wiki and the constructor read the runes themselves).
	CHECK(mixed.mods.size() == 3 && mixed.mods[0] == "t1");
	// Runes of type 5 and over (mana here) always apply, with no cap on the text's count.
	const spells::Spell many = spells::parse(db, "heal{m1;m1;m1;m1;m1;m1;m1;m1;m1}");
	CHECK(many.complex == plain.complex + 9);
}

EI_TEST_CASE(testConstructMaterialSource, "item constructor material source selection") {
	const Database db = itemDb();
	const std::string material = "material.bronze";
	const shops::Coef rates = shops::coef(3);
	const int unit = shops::buyPrice(db, material, rates);
	const int fee = shops::constructPrice(db, "bp:sword", "bronze", "", rates);
	camp::ConstrPile c;
	CHECK(camp::constrTake(db, c, "bp:sword", true));
	CHECK(camp::constrTake(db, c, material, true));
	CHECK(camp::constrTake(db, c, material, false));
	CHECK(!camp::constrTake(db, c, material, false));
	CHECK(camp::constrBagLeft(db, c, material, 4, 5) == 4 && camp::constrGoodsUsed(db, c, material, 4, 5) == 4);
	CHECK(camp::constrBagLeft(db, c, material, 3, 2) == 1 && camp::constrGoodsUsed(db, c, material, 3, 2) == 2);

	shops::Goods bag = {{c.bp, 1}, {material, 4}};
	shops::Shop shop;
	shop.goods = {{material, 5}};
	const int quote = shops::constrCost(db, c.ready, c.bp, c.mat, c.spell, bag, rates, 5, c.preferShopMaterials);
	CHECK(quote == fee + 4 * unit);
	int money = quote - 1;
	CHECK(!shops::construct(db, 3, c.bp, c.mat, c.spell, shop, bag, nullptr, money, shops::Edition::Campaign, c.preferShopMaterials));
	CHECK(money == quote - 1 && shops::goodsCount(bag, material) == 4 && shops::goodsCount(shop.goods, material) == 5);
	money = quote;
	CHECK(shops::construct(db, 3, c.bp, c.mat, c.spell, shop, bag, nullptr, money, shops::Edition::Campaign, c.preferShopMaterials));
	CHECK(money == 0 && shops::goodsCount(bag, material) == 4 && shops::goodsCount(shop.goods, material) == 1);
	CHECK(shops::goodsCount(bag, "sword.bronze") == 1);

	bag = {{c.bp, 1}, {material, 3}};
	shop.goods = {{material, 2}};
	money = shops::constrCost(db, c.ready, c.bp, c.mat, c.spell, bag, rates, 2, c.preferShopMaterials);
	CHECK(money == fee + 2 * unit);
	CHECK(shops::construct(db, 3, c.bp, c.mat, c.spell, shop, bag, nullptr, money, shops::Edition::Campaign, c.preferShopMaterials));
	CHECK(money == 0 && shops::goodsCount(bag, material) == 1 && shops::goodsCount(shop.goods, material) == 0);
	CHECK(camp::constrTake(db, c, material, true));
	CHECK(camp::constrBagLeft(db, c, material, 4, 5) == 0 && camp::constrGoodsUsed(db, c, material, 4, 5) == 0);
	camp::constrTake(db, c, material, false);
	camp::constrDrop(c, "cmat");
	CHECK(!c.preferShopMaterials && c.mat.empty());
}

EI_TEST_CASE(testSpellConstruct, "trader spell constructor") {
	const Database db = constrSpellDb();
	// Spells' constructor helpers: runes appended, the prototype's rune
	// types, the pile's sums, the party's limits, what the party can learn.
	CHECK(spells::withMod(db, "heal", "E1") == "heal{e1}" && spells::withMod(db, "heal{e1}", "r1") == "heal{e1;r1}");
	CHECK(spells::constrRuneFits(db, "heal", 0, "e1") && spells::constrRuneFits(db, "heal", 0, "r1") && !spells::constrRuneFits(db, "heal", 0, "t1"));
	CHECK(spells::constrRuneFits(db, "heal", 7, "m1") && !spells::constrRuneFits(db, "heal", 8, "m1") && !spells::constrRuneFits(db, "heal", 0, "zz"));
	const spells::Sums sums = spells::constrSums(db, "heal", {"rune:e1", "r1"});
	CHECK(sums.complex == 6 && sums.mana == 7);
	const spells::Limits party = spells::partyLimits({{5.6, 20.9f, 25.0f}, {3.0, 30.0f, 25.0f}});
	CHECK(party.know == 6 && party.stamina == 30 && spells::partyLimits({}).know == 0);
	// PAR-ca6c316 (0x60ffe0): each hero's stamina counts in mana units, maximum x Int / 25. A mage of Int 40 and 50
	// maximum builds a 70-mana spell (80 units; before: 50, refused); one of Int 15 does not reach 40 (30 units;
	// before: 50, accepted, and then no hero could cast it). Int 0 gives nothing.
	CHECK(spells::partyLimits({{0, 50.0f, 40.0f}}).stamina == 80);
	CHECK(spells::partyLimits({{0, 50.0f, 15.0f}}).stamina < 40 && spells::partyLimits({{0, 50.0f, 15.0f}}).stamina >= 29);
	CHECK(spells::partyLimits({{0, 50.0f, 0.0f}, {0, 10.0f, 25.0f}}).stamina == 10);
	CHECK(spells::partyLimits({{0, 50.0f, 15.0f}, {0, 40.0f, 50.0f}}).stamina == 80);
	// CL-350: the constructor's party is one rule on every seat: a pet and a script-steered unit are left out.
	CHECK(spells::constrMember(false, false) && !spells::constrMember(true, false) && !spells::constrMember(false, true));
	CHECK(spells::constrBuildable(db, party, "heal{e1;r1}") && !spells::constrBuildable(db, {5, 30}, "heal{e1;r1}") && !spells::constrBuildable(db, {6, 6}, "heal{e1;r1}"));

	// Built at record 2 (a spell trader): the keystone and e1 from the bag, r1
	// bought; the service on the whole spell plus the rune's price.
	const shops::Coef r2 = shops::coef(2);
	shops::Shop shop;
	shop.goods = {{"rune:r1", 2}};
	shops::Goods bag = {{"keystone:heal", 1}, {"rune:e1", 1}};
	int money = 1000;
	shops::SpellMade made;
	const int buildCost = shops::dealPrice(db, "spell:heal{e1;r1}", shops::SpellConstr, r2) + shops::dealPrice(db, "rune:r1", shops::SpellBuy, r2);
	CHECK(buildCost > 0);
	CHECK(shops::spellConstr(db, 2, {{"keystone:heal", "bag"}, {"rune:e1", "bag"}, {"rune:r1", "shop"}}, party, shop, bag, nullptr, money, made));
	CHECK(made.op == "build" && (made.items == std::vector<std::string>{"spell:heal{e1;r1}"}) && money == 1000 - buildCost);
	CHECK(shops::goodsCount(bag, "spell:heal{e1;r1}") == 1 && shops::goodsCount(bag, "keystone:heal") == 0 && shops::goodsCount(shop.goods, "rune:r1") == 1);
	// Taken apart: the keystone and the runes into the bag.
	int purse = 1000;
	CHECK(shops::spellConstr(db, 2, {{"spell:heal{e1;r1}", "bag"}}, party, shop, bag, nullptr, purse, made));
	CHECK(made.op == "take_apart" && (made.items == std::vector<std::string>{"keystone:heal", "rune:e1", "rune:r1"}));
	CHECK(purse == 1000 - shops::dealPrice(db, "spell:heal{e1;r1}", shops::SpellDeconstr, r2) && shops::goodsCount(bag, "rune:r1") == 1);
	// A hero's known spell taken apart leaves the hero.
	std::vector<std::string> known = {"heal{e1}", "heal"};
	shops::Goods empty;
	CHECK(shops::spellConstr(db, 2, {{"spell:heal{e1}", "known"}}, party, shop, empty, &known, purse, made));
	CHECK((known == std::vector<std::string>{"heal"}) && shops::goodsCount(empty, "keystone:heal") == 1 && shops::goodsCount(empty, "rune:e1") == 1);
	// All or nothing: runes with a ready spell, a keystone with runes, a rune
	// the keystone does not take, beyond the party, too poor, a missing piece,
	// a goods piece at an item trader, a keystone "known", an unknown spell.
	shops::Goods kept = {{"keystone:heal", 1}, {"rune:e1", 1}, {"rune:t1", 1}, {"spell:heal", 1}, {"keystone:heal{e1}", 1}};
	const shops::Goods before = kept;
	int rich = 100000;
	CHECK(!shops::spellConstr(db, 2, {{"spell:heal", "bag"}, {"rune:e1", "bag"}}, party, shop, kept, nullptr, rich, made));
	CHECK(!shops::spellConstr(db, 2, {{"keystone:heal{e1}", "bag"}}, party, shop, kept, nullptr, rich, made));
	CHECK(!shops::spellConstr(db, 2, {{"keystone:heal", "bag"}, {"rune:t1", "bag"}}, party, shop, kept, nullptr, rich, made));
	CHECK(!shops::spellConstr(db, 2, {{"keystone:heal", "bag"}, {"rune:e1", "bag"}}, {4, 30}, shop, kept, nullptr, rich, made));
	int poor = 0;
	CHECK(!shops::spellConstr(db, 2, {{"keystone:heal", "bag"}, {"rune:e1", "bag"}}, party, shop, kept, nullptr, poor, made));
	CHECK(!shops::spellConstr(db, 2, {{"keystone:heal", "bag"}, {"rune:r1", "bag"}}, party, shop, kept, nullptr, rich, made));
	CHECK(!shops::spellConstr(db, 1, {{"keystone:heal", "bag"}, {"rune:r1", "shop"}}, party, shop, kept, nullptr, rich, made));
	CHECK(!shops::spellConstr(db, 2, {{"keystone:heal", "known"}}, party, shop, kept, &known, rich, made));
	CHECK(!shops::spellConstr(db, 2, {{"spell:nope", "bag"}}, party, shop, kept, nullptr, rich, made));
	CHECK(kept == before && rich == 100000 && shops::goodsCount(shop.goods, "rune:r1") == 1);
	// A keystone alone builds a rune-less spell.
	CHECK(shops::spellConstr(db, 2, {{"keystone:heal", "bag"}}, party, shop, kept, nullptr, rich, made) && (made.items == std::vector<std::string>{"spell:heal"}));

	// The screen (CampView "spellconstr"): cells, centre, help, side button.
	CHECK(camp::spellReadyRect().x == 200 && camp::spellReadyRect().y == 250 && camp::spellKeyRect().x == 300 && camp::limitRect(true).y == 470);
	const std::vector<camp::Region> centre = camp::spellCentre();
	CHECK(centre.size() == 4 && centre[0].texture == "constrspell1" && centre[3].dest.x == 400);
	CHECK(camp::tradeBagFilter("spellconstr") == 0 && camp::modeHelp("spellconstr") == 103 && camp::SpellRuneHelp == 21);
	CHECK((camp::traderSides("spellconstr", false, true) == std::vector<std::string>{"weapons", "spells", "spelltrade", "spellconstr", "exit", "accept", "cancel"}));
	CHECK((camp::traderSides("spelltrade", false, true, true) == std::vector<std::string>{"weapons", "spells", "spelltrade", "exit", "accept", "cancel"}));
	// _spell_accepts and the moves: a rune needs a keystone; the keystone
	// within the limits; a ready spell alone.
	camp::SpellPile p;
	CHECK(!camp::spellAccepts(db, p, "rune:e1", party) && camp::spellAccepts(db, p, "spell:heal{e1}", party));
	CHECK(!camp::spellAccepts(db, p, "keystone:heal", {2, 30}) && !camp::spellAccepts(db, p, "keystone:heal{e1}", party));
	CHECK(camp::spellTake(db, p, "keystone:heal", "bag", party) && p.item() == "keystone:heal" && !p.ready);
	CHECK(!camp::spellTake(db, p, "keystone:heal", "bag", party) && !camp::spellAccepts(db, p, "rune:t1", party));
	CHECK(!camp::spellAccepts(db, p, "rune:e1", {4, 30}));
	CHECK(camp::spellTake(db, p, "rune:e1", "bag", party) && camp::spellTake(db, p, "rune:r1", "shop", party));
	CHECK(p.preview(db) == "heal{e1;r1}" && camp::spellResult(db, p) == "spell:heal{e1;r1}");
	// The limit lines' needs: the sums, the stamina at least the keystone's.
	CHECK(camp::spellNeeds(db, p).complex == 6 && camp::spellNeeds(db, p).mana == 7);
	camp::SpellPile low;
	low.spell = "heal";
	low.runes = {"rune:m2"};
	low.runeFrom = {"bag"};
	CHECK(spells::constrSums(db, "heal", low.runes).mana == 2 && camp::spellNeeds(db, low).mana == 5 && camp::spellNeeds(db, low).complex == 4);
	CHECK(camp::spellUsed(p, "rune:r1", "shop") == 1 && camp::spellUsed(p, "rune:r1", "bag") == 0 && camp::spellUsed(p, "keystone:heal", "bag") == 1);
	CHECK(camp::spellBagLeft(p, "keystone:heal", 1, false) == 0 && camp::spellBagLeft(p, "rune:e1", 3, false) == 2);
	// The deal: the build's service plus the bought rune; without the party's
	// knowledge no deal (Cancel stays).
	camp::TradeDeal d = camp::spellDeal(db, p, r2, party, true);
	CHECK(d.label == "camp_spell_constr" && d.total == buildCost && d.can && d.cancel);
	d = camp::spellDeal(db, p, r2, {5, 30}, true);
	CHECK(d.label.empty() && d.total == 0 && !d.can && d.cancel);
	CHECK(!camp::spellDeal(db, p, r2, party, false).can && !camp::spellDeal(db, camp::SpellPile{}, r2, party, true).cancel);
	// AUD-a9b1e0c: the staged shop rune r1 was the trader's last copy; once another player buys it the trader's count
	// less the pile is -1, so the pieces are no longer all there and Accept goes off. The bag pieces count the same way.
	{
		int shopR1 = 1, bagE1 = 1;
		auto bagLeft = [&](const std::string& id) {
			return (id == "rune:e1" ? bagE1 : id == "keystone:heal" ? 1 : 0) - camp::spellUsed(p, id, "bag"); };
		auto shopLeft = [&](const std::string& id) { return (id == "rune:r1" ? shopR1 : 0) - camp::spellUsed(p, id, "shop"); };
		CHECK(camp::spellStocked(p, bagLeft, shopLeft) && camp::spellDeal(db, p, r2, party, camp::spellStocked(p, bagLeft, shopLeft)).can);
		shopR1 = 0;
		CHECK(!camp::spellStocked(p, bagLeft, shopLeft) && !camp::spellDeal(db, p, r2, party, camp::spellStocked(p, bagLeft, shopLeft)).can);
		shopR1 = 1;
		bagE1 = 0;
		CHECK(!camp::spellStocked(p, bagLeft, shopLeft));
		CHECK(!camp::spellStocked(camp::SpellPile{}, bagLeft, shopLeft));
	}
	// A rune back takes only itself; the keystone takes the pile.
	camp::spellDrop(p, "srune", "rune:e1");
	CHECK((p.runes == std::vector<std::string>{"rune:r1"}) && (p.runeFrom == std::vector<std::string>{"shop"}));
	camp::spellDrop(p, "skey", "keystone:heal");
	CHECK(p.empty() && p.runes.empty());
	// A ready spell: from the hero; it lists once more than the bag holds.
	CHECK(camp::spellBagLeft(p, "spell:heal{e1}", 0, true) == 1);
	CHECK(camp::spellTake(db, p, "spell:heal{e1}", "known", party) && p.ready && !camp::spellAccepts(db, p, "rune:e1", party));
	CHECK(camp::spellBagLeft(p, "spell:heal{e1}", 0, true) == 0);
	d = camp::spellDeal(db, p, r2, party, true);
	CHECK(d.label == "camp_spell_deconstr" && d.total == shops::dealPrice(db, "spell:heal{e1}", shops::SpellDeconstr, r2) && d.can);
}

EI_TEST_CASE(testShopTradePurseOverflow, "AUD-68b1813: a sale that would pass the 32-bit purse is refused and changes nothing") {
	const Database db = itemDb();
	shops::Shop shop;
	shops::addGoods(shop.goods, "sword.bronze", 2);
	shops::Goods bag = {{"sword.bronze@25", 1}};
	int money = 2147483637;
	CHECK(!shops::trade(db, 3, {}, {"sword.bronze@25"}, shop, bag, money));
	CHECK(money == 2147483637 && shops::goodsCount(bag, "sword.bronze@25") == 1 && shops::goodsCount(shop.goods, "sword.bronze") == 2);
	money = 100;
	CHECK(shops::trade(db, 3, {}, {"sword.bronze@25"}, shop, bag, money) && money == 156);
}
EI_TEST_CASE(testTrainingDealShowsTheCost, "GitHub #292: the skills screen's deal names the staged training's experience") {
    const auto none = ei::camp::trainingDeal(0, false);
    CHECK(none.label == "camp_level_up" && none.total == 0 && !none.can && !none.cancel);
    const auto staged = ei::camp::trainingDeal(350, true);
    CHECK(staged.label == "camp_level_up" && staged.total == 350 && staged.can && staged.cancel);
    CHECK(ei::camp::dealAmount(staged.total) == "-350");
    // A refund (unlearning) gives experience back: shown as a gain.
    CHECK(ei::camp::dealAmount(ei::camp::trainingDeal(-120, true).total) == "+120");
}

EI_TEST_CASE(testConstantSpellsSameAfterOneParse, "shops constant spells give the same casts, charges and countdowns as their item tests (AUD-2f8aba7)") {
	using namespace ei;
	const Database db = chargedDb();
	// constantSpells against the per-item tests it is made of (constantSpell, firesWhenStruck, spendCharge), over
	// forty ticks of a mixed loadout, hurt on some ticks: plain gear, an "it" wand, a constant wand and two healing ones.
	std::vector<std::string> gear = {"staff.oak", "wand.oak|p3{it}", "wand.oak|p3{ic}", "wand.oak|healing{ic}", "wand.oak|healing{ic}"};
	std::vector<std::string> mirror = gear;
	std::map<std::string, int> cd, mirrorCd;
	for (int t = 0; t < 40; ++t) {
		const bool hurt = t % 3 != 0;
		std::vector<int> fired, expected;
		shops::constantSpells(db, gear, cd, [&] { return hurt; }, [&](int i, const std::string& sp) {
			fired.push_back(i);
			CHECK(sp == shops::constantSpell(db, gear[size_t(i)]));
		});
		std::map<std::string, int> next, copies;
		bool healed = false;
		for (size_t i = 0; i < mirror.size(); ++i) {
			const std::string sp = shops::constantSpell(db, mirror[i]);
			if (sp.empty()) continue;
			const std::string item = shops::unworn(mirror[i]);
			const std::string key = item + "#" + std::to_string(copies[item]++);
			const int n = mirrorCd.count(key) ? mirrorCd[key] : 0;
			if (n >= 1) { next[key] = n - 1; continue; }
			next[key] = n;
			const bool heal = !shops::firesWhenStruck(db, sp);
			if (heal && (healed || !hurt)) continue;
			const spells::Spell p = spells::parse(db, sp);
			if (!shops::spendCharge(db, mirror[i], float(p.mana), true)) continue;
			healed = healed || heal;
			next[key] = int(p.duration) - 3 < 1 ? 8 : int(p.duration) - 3;
			expected.push_back(int(i));
		}
		mirrorCd = next;
		CHECK(fired == expected);
		CHECK(gear == mirror);
		CHECK(cd == mirrorCd);
	}
	CHECK(gear[0] == "staff.oak" && gear[1] == "wand.oak|p3{it}");
}
