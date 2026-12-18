// The camp screen's dressing mode (camp_view.gd CampView) against values
// worked out by hand from the GDScript.
#include "../EIFormats_camp.h"
#include "../EIFormats_revive.h"
#include "../EIFormats_spells.h"
#include "ei_test.h"

#include <cstring>
#include <memory>

using namespace ei;

namespace {
void put32(Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
// An EIDatabase node: id, then the length x 2 (a byte, or odd: a u32).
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
Bytes cat(std::initializer_list<Bytes> parts) {
	Bytes b;
	for (const Bytes& p : parts) b.insert(b.end(), p.begin(), p.end());
	return b;
}
Bytes cstr(const char* s) { return Bytes(s, s + std::strlen(s) + 1); }
Bytes num(uint32_t v) { Bytes b; put32(b, v); return b; }

// armors.db: a cap (helm, type 0), mail (cuirass, 1) and boots (5); a sword in weapons.
Database campDb() {
	auto row = [](const char* name, uint32_t type, uint32_t tex) {
		return node(0, cat({node(0, cstr(name)), node(2, num(type)), node(5, num(tex))}));
	};
	Database db;
	const Bytes armors = node(0, cat({row("Cap", 0, 2), row("Mail", 1, 3), row("Boots", 5, 1)}));
	const Bytes materials = node(0, cat({node(0, cat({node(0, cstr("Iron")), node(1, cstr("Metal")), node(2, cstr("ir"))}))}));
	db.parseFile(node(0, cat({armors, materials})), {{"armors", "SSISIIIFFFFIFIXB     ffBUHH", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,absorption,absorption2,apply_wounds,layer_order,unknown2,unknown3"},
		{"materials", "SSSIFFFIFIFfIX", "name,type,code,id,price,weight,mana,slots,durability,skill,damage,resist,unknown,shops"}});
	return db;
}
}  // namespace

EI_TEST_CASE(testCampLayout, "camp dressing layout") {
	// _slot_rect: top cell 5, armour slot 6 (gloves at 550,250), bag cell 3.
	const hud::Rect t = camp::topRect(5), a = camp::armorRect(6), b = camp::bagRect(3);
	CHECK(near(t.x, 500) && near(t.y, 0) && near(a.x, 500) && near(a.y, 200) && near(b.x, 350) && near(b.y, 500));
	// _draw_backdrop: 32 tiles, then per column 8 edges and 4 borders, then 6 dividers.
	const std::vector<camp::Region> bd = camp::backdrop();
	CHECK(bd.size() == 32 + 4 * 12 + 6);
	CHECK(bd[32].texture == "campinfo" && near(bd[32].uv.x, 254) && near(bd[32].uv.w, -21));
	CHECK(near(bd.back().dest.x, 300) && near(bd.back().dest.y, 280) && near(bd.back().uv.x, 154));
	// The dressing frames: weapons crossed swords, the belt a helmet; camp3 at (200, 300).
	const std::vector<camp::Region> dr = camp::dressing();
	CHECK(dr.size() == 12 && near(dr[3].uv.x, 14) && near(dr[4].uv.x, 142) && dr[10].texture == "camp3");
	CHECK(near(dr[10].dest.x, 200) && near(dr[10].dest.y, 300) && near(dr[10].uv.w, 200));
	// The bag row: the right cap's arrow shaded while it can scroll right, the
	// left one mirrored and shaded once scrolled; the bag's filter icons at U + 168.
	std::vector<camp::Region> row = camp::bagRow(0, 9);
	CHECK(row.size() == 7 + 2 + 6 && near(row[7].uv.x, 192) && near(row[7].uv.w, -50) && near(row[8].uv.x, 192) && near(row[8].uv.w, 50));
	row = camp::bagRow(2, 9);
	CHECK(near(row[7].uv.x, 242) && near(row[8].uv.x, 142));
	CHECK(near(row[9].uv.x, 170) && near(row[9].dest.y, 505) && near(row[14].dest.x, 770) && near(row[14].uv.y, 214));
	const camp::Region in = camp::filledInset(1);
	CHECK(in.texture == "campslots" && near(in.dest.x, 165) && near(in.dest.y, 515) && near(in.uv.x, 157));
	// Side buttons: weapons, spells and Exit; Exit at (740, 460).
	CHECK(camp::sideAt(camp::dressingSides(), 750, 470) == "exit" && camp::sideAt(camp::dressingSides(), 670, 440).empty());
	CHECK(camp::sideAt(camp::dressingSides(), 630, 465) == "spells");
	// A figure: 37.5 px a unit at depth 400 / K / 37.5; armour views 70 wide.
	const talk::Frame f = talk::fitFrame(1920, 1080);
	const hud::ItemPlace p = camp::slotPlace(camp::armorRect(0), true, f);
	CHECK(near(p.sx, 250) && near(p.sy, 150) && near(p.depth, 400.0f / 0.48157462f / 37.5f, 1e-3f));
	CHECK(near(p.view.x, 215) && near(p.view.w, 70) && near(p.pixels.x, 240 + 215 * 1.8f) && near(p.pixels.w, 126));
	CHECK(near(camp::slotPlace(camp::bagRect(0), false, f).view.w, 240) && !camp::slotPlace(camp::bagRect(0), false, f).fit);
	// item_icon_fit: an 80-point view (armour keeps 70), the turn's axis by kind.
	const hud::ItemPlace fw = camp::slotPlace(camp::bagRect(0), false, f, true, "weapon");
	CHECK(fw.fit && near(fw.view.w, 80) && near(fw.view.x, 50 + 10) && near(fw.spin.x, 0.70710678f) && near(fw.spin.y, 0.70710678f));
	CHECK(near(camp::slotPlace(camp::armorRect(0), true, f, true, "armor").view.w, 70) && near(camp::slotPlace(camp::bagRect(0), false, f, true, "armor").spin.y, 1));
	const hud::ItemPlace fs = camp::slotPlace(camp::bagRect(0), false, f, true, "keystone");
	CHECK(near(fs.spin.x, 0) && near(fs.spin.y, 0) && near(camp::slotPlace(camp::bagRect(0), false, f, true, "blueprint").spin.y, 0));
	// Unfitted cells turn too (ItemView._axis does not depend on the fit).
	CHECK(near(camp::slotPlace(camp::bagRect(0), false, f, false, "weapon").spin.x, 0.70710678f) && near(camp::slotPlace(camp::bagRect(0), false, f).spin.y, 1));
	// Spell pieces turn pi about z (x and y negated, the card's face kept);
	// other items pi about x (y and z negated).
	float x = 1, y = 2, z = 3;
	hud::quatRotate(fs.turn, x, y, z);
	CHECK(near(x, -1, 1e-5f) && near(y, -2, 1e-5f) && near(z, 3, 1e-5f));
	x = 1, y = 2, z = 3;
	hud::quatRotate(fw.turn, x, y, z);
	CHECK(near(x, 1, 1e-5f) && near(y, -2, 1e-5f) && near(z, -3, 1e-5f));
	// The info widgets' figure (info_placement): centre (0.2, -0.1), max (1.5, 2).
	FigModel model;
	model.parts.emplace_back();
	model.parts[0].hasFig = true;
	model.parts[0].fig.n = 1;
	model.parts[0].fig.data.assign(80, 0);
	auto put = [&](size_t at, float v) { std::memcpy(model.parts[0].fig.data.data() + at, &v, 4); };
	put(40, 0.2f);
	put(44, -0.1f);
	put(64, 1.5f);
	put(68, 2.0f);
	hud::ItemPlace info;
	CHECK(camp::infoPlace(&model, 600, f, "weapon", info));
	const float scale = 120 * 0.48157462f * 3 * 0.00125f / 2;
	CHECK(near(info.sx, 700 - 12) && near(info.sy, 300 - 6) && near(info.depth, 3 / scale, 1e-3f) && !info.fit && near(info.spin.y, 0) && near(info.angle, 0));
	CHECK(near(info.view.x, 600) && near(info.view.y, 100) && near(info.view.w, 200) && near(info.view.h, 300) && near(info.pixels.w, 360));
	x = 1, y = 2, z = 3;
	hud::quatRotate(info.turn, x, y, z);
	CHECK(near(y, -2, 1e-5f) && near(z, -3, 1e-5f));
	CHECK(camp::infoPlace(&model, 0, f, "rune", info) && near(info.sx, 88) && near(info.view.x, 0));
	// No figure, two parts, no extent: not drawn.
	CHECK(!camp::infoPlace(nullptr, 0, f, "weapon", info));
	put(64, 0.0f);
	put(68, -1.0f);
	CHECK(!camp::infoPlace(&model, 0, f, "weapon", info));
	put(68, 2.0f);
	model.parts.push_back(model.parts[0]);
	CHECK(!camp::infoPlace(&model, 0, f, "weapon", info));
	// _fpx: font 0 is 13 px at k 1 and 24 px at 1.8 (not 14 / 25); font 1 at 2560 x 1440 (k 2.4) 35 px.
	CHECK(camp::fontPx(0, 1) == 13 && camp::fontPx(0, 1.8f) == 24 && camp::fontPx(1, 2.4f) == 35 && camp::fontPx(2, 0.1f) == 6);
}

EI_TEST_CASE(testCampWornIdentity, "camp cells name their own copy of a duplicate item (AUD-7c914c6, AUD-0d67cf3)") {
	// Two swords worn 25 and 10 with an axe between: the third cell shows "sword@10.0" and its press finds that copy.
	const std::vector<std::string> weapons{"sword", "axe", "sword"};
	const std::vector<float> wear{25.0f, 0.0f, 10.0f};
	CHECK(camp::withWear(weapons[2], wear[2]) == "sword@10.0");
	CHECK(camp::findWorn(weapons, wear, "sword@10.0") == 2);
	CHECK(camp::findWorn(weapons, wear, "sword@25.0") == 0);
	CHECK(camp::findWorn(weapons, wear, "axe") == 1);
	// The old lookup on the plain entry took the active copy.
	CHECK(camp::findEntry(weapons, "sword") == 0);
	// No exact wear: still the same item, whichever copy.
	CHECK(camp::findWorn(weapons, wear, "sword@3.0") == 0);
	CHECK(camp::findWorn(weapons, wear, "bow") == -1);
	// A discharged piece keeps its charge beside the wear; the card reads the wear from the entry itself.
	CHECK(camp::withWear("blade|x@0~5", 7.0f) == "blade|x@7.0~5");
	CHECK(camp::wearOf(camp::withWear("blade|x@0~5", 7.0f)) == 7.0f);
	CHECK(camp::findWorn({"ring", "blade|x@0~5"}, {0.0f, 7.0f}, "blade|x@7.0~5") == 1);
	// A pristine bag copy reads no wear (before: the worn equipped copy's).
	CHECK(camp::wearOf("sword") == 0.0f);
}

EI_TEST_CASE(testCampDressing, "camp dressing cells and presses") {
	// PAR-130178b: a right press selects a weapon cell below 4 and below the hero's weapon count.
	CHECK(camp::weaponCellSelects(1, 2) && !camp::weaponCellSelects(2, 2) && !camp::weaponCellSelects(4, 6) && !camp::weaponCellSelects(-1, 3));
	const Database db = campDb();
	CHECK(camp::armorType(db, "mail.iron@1.5") == 1 && camp::armorType(db, "boots") == 5 && camp::armorType(db, "sword") == -1);
	// Weapons from the left, the belt from the right cell leftwards, armour by type.
	const camp::Dressing d = camp::dress(db, {"sword", "bow"}, {"potion1", "potion2"}, {"Mail.iron", "cap", "boots"});
	CHECK(d.top[0] == "sword" && d.top[1] == "bow" && d.top[2].empty() && d.top[3].empty());
	CHECK(d.top[7] == "potion1" && d.top[6] == "potion2" && d.top[5].empty() && d.top[4].empty());
	CHECK(d.armor[0] == "cap" && d.armor[1] == "Mail.iron" && d.armor[5] == "boots" && d.armor[6].empty());
	// _press: put on from the bag, take off from the hero.
	using camp::Press;
	CHECK(camp::press("weapon", true, false, false, 3, 0) == Press::Equip && camp::press("weapon", true, false, false, 4, 0) == Press::Full);
	CHECK(camp::press("armor", true, false, false, 0, 0) == Press::Equip && camp::press("armor", true, true, false, 0, 0) == Press::Refuse);
	CHECK(camp::press("quick", true, true, false, 0, 3) == Press::GiveQuick && camp::press("quick", true, false, false, 0, 4) == Press::Full);
	CHECK(camp::press("loot", true, false, false, 0, 0) == Press::Refuse && camp::press("quest", true, false, false, 0, 0) == Press::Refuse);
	CHECK(camp::press("weapon", false, false, false, 1, 0) == Press::Unequip && camp::press("quick", false, false, true, 0, 1) == Press::TakeQuick);
	// "unequip": the active sword off; the cell at its place (the bow) becomes active.
	std::vector<std::string> slots = {"axe", "sword", "bow"};
	std::vector<int> order = camp::unequipWeapon({"sword", "axe", "bow"}, slots, 0);
	CHECK((slots == std::vector<std::string>{"axe", "bow"}) && (order == std::vector<int>{2, 1}));
	// The last cell's weapon off while active: the cell before it (clamped) takes over.
	slots = {"axe", "bow"};
	order = camp::unequipWeapon({"bow", "axe"}, slots, 0);
	CHECK((slots == std::vector<std::string>{"axe"}) && (order == std::vector<int>{1}));
	// A carried, not active one: the rest keep their order.
	slots = {"axe", "sword", "bow"};
	order = camp::unequipWeapon({"sword", "axe", "bow"}, slots, 2);
	CHECK((slots == std::vector<std::string>{"axe", "sword"}) && (order == std::vector<int>{0, 1}));
	// Items.with_wear: snapped to 0.001, Godot's float text.
	CHECK(camp::withWear("mail.iron", 0) == "mail.iron" && camp::withWear("mail.iron@2", 1.5f) == "mail.iron@1.5");
	CHECK(camp::withWear("cap", 2.0f) == "cap@2.0" && camp::withWear("cap", 0.12345f) == "cap@0.123");
	// AUD-661b457: a wear that stores as none is not worn for a repair (before: 0.0004 entered Repair All as "cap").
	CHECK(!camp::wornForRepair(0.0004f) && !camp::wornForRepair(0.0f) && camp::wornForRepair(0.0006f) && camp::wornForRepair(1.5f));
	CHECK(camp::withWear("cap", 0.0004f) == "cap");
	CHECK(near(camp::wearOf("cap@2.0"), 2) && near(camp::wearOf("cap"), 0) && camp::unworn("cap@2.0") == "cap");
	// The armour's figure: "initar<code><texture1>armor".
	const hud::ItemLook l = hud::itemLook(db, nullptr, nullptr, "mail.iron");
	CHECK(l.model == "initarpl3armor" && l.layer == "pl_03.ir.0" && l.texture.empty());
	CHECK(hud::itemLook(db, nullptr, nullptr, "boots").model == "initarbt1armor");
}

EI_TEST_CASE(testCampDoll, "camp hero figure and turn arrows") {
	// Paperdoll._camp_transform: the figure at pixel (400, 440), depth 6.
	const hud::CamPoint p = camp::dollPoint();
	CHECK(near(p.x, 0) && near(p.y, 1.0113066f) && near(p.z, 6));
	CHECK(near(camp::dollPoint(500).x, 0.25f * camp::ItemViewK * 6));
	// At angle 0 EI up is the screen's up (-y) and the front (EI -y) faces the
	// viewer (-z); the left arrow's quarter turn takes the front to the left.
	auto rotated = [](const hud::Quat& q, float x, float y, float z) {
		hud::quatRotate(q, x, y, z);
		return hud::CamPoint{x, y, z};
	};
	hud::CamPoint up = rotated(camp::dollTurn(0), 0, 0, 1), front = rotated(camp::dollTurn(0), 0, -1, 0);
	CHECK(near(up.x, 0) && near(up.y, -1) && near(up.z, 0) && near(front.x, 0) && near(front.y, 0) && near(front.z, -1));
	front = rotated(camp::dollTurn(1.5707963f), 0, -1, 0);
	CHECK(near(front.x, -1) && near(front.y, 0) && near(front.z, 0));
	// TURN_RECTS (end exclusive) and the held turn, signed like C fmod.
	CHECK(camp::turnAt(310, 480) == 1 && camp::turnAt(480, 480) == -1 && camp::turnAt(330, 480) == 0 && camp::turnAt(400, 480) == 0);
	CHECK(near(camp::turned(0, 1, 0.5f), 1) && near(camp::turned(6, 1, 0.5f), 0.7168147f) && near(camp::turned(-6, -1, 0.5f), -0.7168147f));
	// timeGetTime / 1024 x 15 frames of 55 ms a millisecond.
	CHECK(near(camp::DollClipRate, 0.8056641f));
	// The six clip rects lie inside the doll's view.
	for (const hud::Rect& r : camp::DollClip)
		CHECK(r.x >= camp::DollRect.x && r.y >= camp::DollRect.y && r.x + r.w <= camp::DollRect.x + camp::DollRect.w &&
			r.y + r.h <= camp::DollRect.y + camp::DollRect.h);
}

EI_TEST_CASE(testCampHeroRows, "camp hero widget rows") {
	auto str = [](const std::string& k) { return "<" + k + ">"; };
	camp::HeroInfo h;
	h.armour = {0.5f, 0, 0, 0, 0, 0, 9};
	h.worn[1] = {{1, 2.5f, 0, 0, 0, 0, 0}};                     // torso: a shirt
	h.worn[2] = {{1, 1.5f, 0, 0, 0, 0, 0}, {0, 1.0f, 0, 0, 0, 0, 0}};  // arms: shirt and gloves
	h.worn[3] = {{0, 0, 5, 0, 0, 0, 0}};
	h.armed = true;
	h.toHit = 20.7f;
	h.parry = 15;
	h.damageMin = 9.9f;
	h.damageMax = 13;
	h.damageTypes = {0, 0, 1, 0, 0, 0, 0};
	h.load = 60;
	h.maxLoad = 276;
	h.knowledge = {3.9f, 1, 2, 0, -2};
	auto perk = [](const std::string& code) { return std::make_pair(code == "encumbrance" ? std::string("Load") : "P:" + code, "about " + code); };
	const std::vector<camp::HeroRow> r = camp::heroRows(h, str, perk);
	CHECK(r.size() == 14);
	// Natural 0.5 + worn per type, the best of types 0..5 (the seventh's 9 is not counted).
	CHECK(r[0].label == "<infoitem_25>" && r[1].label == "<hl_skull>" && r[1].value == "0.5");
	CHECK(r[2].label == "<hl_arms>" && r[2].value == "2.5" && r[3].label == "<hl_torso>" && r[3].value == "2.5");
	CHECK(r[4].label == "<hl_legs>" && r[4].value == "5.0" && r[5].label.empty());
	CHECK(r[6].label == "<infounit_14>" && r[7].label == "     <infounit_3>" && r[7].value == "20" && r[8].value == "15");
	CHECK(r[9].label == "     <infounit_9> <damage_2>" && r[9].value == "9-13" && r[10].label.empty());
	CHECK(r[11].label == "Load" && r[11].value == "60/276" && r[12].value.empty() && r[12].red);
	CHECK(r.back().label == "<magic_skills>");
	// The rows' help: the part's "<key>_desc", the attack's, the perk's text,
	// the knowledge list after the magic help; none for the headings.
	CHECK(r[1].helpTitle == "<hl_skull>" && r[1].helpText == "<hl_skull_desc>" && r[0].helpTitle.empty() && r[6].helpTitle.empty());
	CHECK(r[7].helpTitle == "<attack>" && r[8].helpText == "<defense_desc>" && r[9].helpTitle == "<camp_damage>");
	CHECK(r[11].helpTitle == "Load" && r[11].helpText == "about encumbrance" && r[12].helpTitle.empty());
	CHECK(r[13].helpText == "<magic_skills_desc>\n<infoitem_40> 3, <infoitem_41> 1, <infoitem_42> 2, <infoitem_43> 0, <infoitem_44> -2");
	// A part's help lists its armour per damage type, the first six (GitHub #132): arms 1 + 1.5 + 1 slashing.
	CHECK(r[2].helpLines.size() == 7 && r[2].helpLines[0].first == "<infoitem_25>" && r[2].helpLines[0].second.empty());
	CHECK(r[2].helpLines[1].first == "   <damage_0>:" && r[2].helpLines[1].second == "1.5" && r[2].helpLines[2].second == "2.5");
	CHECK(r[2].helpLines[6].first == "   <damage_5>:" && r[2].helpLines[6].second == "0.0" && r[4].helpLines[3].second == "5.0");
	CHECK(r[1].helpLines[1].second == "0.5" && r[7].helpLines.empty() && r[11].helpLines.empty());
	CHECK(camp::partArmourOf(h.armour, h.worn[2], 1) == 2.5f && camp::partArmourOf(h.armour, h.worn[2], 9) == 0.0f);
	// _hero_desc: rows 15 apart from 165 inside 0..200 x 100..400.
	CHECK(camp::heroRowAt(50, 166, 14) == 0 && camp::heroRowAt(50, 179.9f, 14) == 0 && camp::heroRowAt(50, 180, 14) == 1);
	CHECK(camp::heroRowAt(50, 160, 14) == -1 && camp::heroRowAt(250, 170, 14) == -1 && camp::heroRowAt(50, 390, 14) == -1);
	// Unarmed: four blank rows instead; overloaded: the red line.
	h.armed = false;
	h.load = 300;
	const std::vector<camp::HeroRow> u = camp::heroRows(h, str, perk);
	CHECK(u.size() == 13 && u[6].label.empty() && u[9].label.empty() && u[10].value == "300/276" && u[11].value == "<infounit_17>" && u[11].red);
	// The plate, its arrows with another hero, and their click rects.
	CHECK(camp::heroPlate(false).size() == 2 && camp::heroPlate(true).size() == 4 && camp::heroPlate(true)[3].uv.w < 0);
	CHECK(camp::heroStepAt(10, 130) == -1 && camp::heroStepAt(190, 130) == 1 && camp::heroStepAt(100, 130) == 0 && camp::heroStepAt(10, 150) == 0);
}

namespace {
Bytes resArchive(const std::vector<std::pair<std::string, std::string>>& files) {
	// A texts.res: header, the files, then the name table.
	Bytes b;
	auto u16 = [&b](uint32_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); };
	put32(b, ResArchive::MAGIC);
	put32(b, uint32_t(files.size()));
	put32(b, 0);
	put32(b, 0);
	std::vector<uint32_t> offsets;
	for (const auto& f : files) {
		offsets.push_back(uint32_t(b.size()));
		b.insert(b.end(), f.second.begin(), f.second.end());
	}
	const uint32_t table = uint32_t(b.size());
	std::string names;
	for (size_t i = 0; i < files.size(); ++i) {
		put32(b, 0);
		put32(b, uint32_t(files[i].second.size()));
		put32(b, offsets[i]);
		put32(b, 0);
		u16(uint32_t(files[i].first.size()));
		put32(b, uint32_t(names.size()));
		names += files[i].first;
	}
	b.insert(b.end(), names.begin(), names.end());
	const uint32_t namesLen = uint32_t(names.size());
	std::memcpy(&b[8], &table, 4);
	std::memcpy(&b[12], &namesLen, 4);
	return b;
}
Bytes f32s(std::initializer_list<float> v) {
	Bytes b;
	for (float f : v) {
		uint32_t u;
		std::memcpy(&u, &f, 4);
		put32(b, u);
	}
	return b;
}
}  // namespace

EI_TEST_CASE(testCampItemInfo, "camp item info and help") {
	// items.idb with the real column layouts: a sword, a shirt, a potion, a skin
	// and the bronze / wool materials.
	auto field = [](int id, const Bytes& b) { return node(id, b); };
	auto fields = [&](std::initializer_list<std::pair<int, Bytes>> f) {
		Bytes b;
		for (const auto& [id, v] : f) {
			const Bytes n = field(id, v);
			b.insert(b.end(), n.begin(), n.end());
		}
		return node(0, b);
	};
	Database db;
	const Bytes materials = node(0, cat({fields({{0, cstr("Bronze")}, {1, cstr("metal")}, {5, f32s({1.5f})}, {6, f32s({2})}, {7, num(1)},
		{8, f32s({2})}, {10, f32s({1.25f})}, {11, f32s({1, 1, 1, 1, 1, 1, 1})}}),
		fields({{0, cstr("Wool")}, {1, cstr("cloth")}, {5, f32s({1})}, {8, f32s({1})}, {11, f32s({1, 1, 1, 0.5f, 1, 1, 1})}})}));
	const Bytes weapons = node(0, fields({{0, cstr("Sword")}, {1, cstr("Sword")}, {2, num(0)}, {3, cstr("metal")}, {8, f32s({2})}, {10, f32s({3})},
		{11, num(2)}, {12, f32s({50})}, {13, num(4)}, {15, Bytes{1}}, {21, num(30)}, {24, f32s({4})}, {25, f32s({6})},
		{26, f32s({0, 1, 0, 0, 0, 0, 0})}, {29, f32s({7})}, {30, f32s({3})}}));
	const Bytes armors = node(0, fields({{0, cstr("Shirt")}, {1, cstr("Shirt")}, {2, num(3)}, {3, cstr("cloth")}, {8, f32s({1})}, {12, f32s({20})},
		{13, num(2)}, {15, Bytes{1}}, {21, f32s({2, 1, 1, 1, 1, 0.5f, 1, 1})}}));
	const Bytes quick = node(0, fields({{0, cstr("Potion")}, {3, cstr("None")}, {8, f32s({0.5f})}}));
	const Bytes quest = node(0, fields({{0, cstr("Key")}}));
	const Bytes loot = node(0, fields({{0, cstr("Skin")}, {8, f32s({3})}}));
	db.parseFile(node(0, cat({materials, weapons, armors, quick, quest, loot})), {
		{"materials", "SSSIFFFIFIFfIX", "name,type,code,id,price,weight,mana,slots,durability,skill,damage,resist,unknown,shops"},
		{"weapons", "SSISIIIFFFFIFIXB     IHFFFfHHFF", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,actions,unknown2,range,min_damage,max_damage,damage,unknown3,unknown4,attack,defence"},
		{"armors", "SSISIIIFFFFIFIXB     ffBUHH", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,absorption,absorption2,apply_wounds,layer_order,unknown2,unknown3"},
		{"quick_items", "SSISIIIFFFFIFIXB     IIFFSbH", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,item_id,graphics_level,damage,unknown3,spell,modifiers,unknown4"},
		{"quest_items", "SSISIIIFFFFIFIXB     Is", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,script_id,unknown3"},
		{"loot_items", "SSISIIIFFFFIFIXB     IHI", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,item_id,unknown3,unknown4"}});
	std::vector<std::pair<std::string, std::string>> texts = {
		{"weapon sword bronze", "Bronze sword\nA bronze blade.\n\nHeavy."},
		{"armor shirt", "Shirt\nWoven."},
		{"qitem potion", "Potion\nRestores."},
		{"litem skin", "Skin\nA hide."},
		{"matshort bronze", "brz"},
		{"camphelp 105", "Dressing\r\nPut items on\n and off."},
	};
	texts.push_back({"string format_item1", "%s: %s"});
	texts.push_back({"instr sword", "Sword plan\r\n Forge it.\n\nWell. "});
	for (const char* k : {"item_weapon", "item_armor_lower", "item_potion", "item_loot", "loot_item", "dmg_3", "dmg_4", "damage_1", "item_weapon_shape",
			"item_armor_shape_lower", "mattype_metal", "mattype_cloth"})
		texts.push_back({std::string("string ") + k, std::string("[") + k + "]"});
	for (int n : {0, 1, 2, 3, 6, 10, 14, 15, 20, 24, 25, 37, 38, 39})
		texts.push_back({"string infoitem_" + std::to_string(n), "L" + std::to_string(n)});
	GameData g;
	g.db = std::make_shared<Database>(std::move(db));
	std::vector<std::pair<std::string, std::string>> res;
	for (const auto& [k, v] : texts) res.push_back({k, v});
	g.texts = ResArchive::fromBytes(resArchive(res));
	g.codePage = 1252;
	CHECK(g.texts != nullptr);
	if (!g.texts) return;
	// A weapon worn 12.5 of 100: material, weight, energy, complexity,
	// durability, damage (4 x 1.25 = 5, + 6 x 1.25), actions, attack, defence.
	const play::ItemText w = play::itemText(g, "sword.bronze@12.5", 12.5f);
	CHECK(w.name == "Bronze sword" && w.desc == "A bronze blade. Heavy." && w.lines == 4 && w.tail.empty() && w.wrap.empty());
	const std::vector<std::string> wr = {"L37 [item_weapon]", "L1 brz x 4", "L0 3", "L2 5", "L14 0/3", "L3 87/100", "L15 5-12 [damage_1]",
		"L20 30", "L38 7", "L39 3"};
	CHECK(w.rows == wr);
	// Armour (wool: half the thermal resist): absorption 2 x factor x resist,
	// general 2.0; the thermal and chemical types below it are the vulnerability.
	const play::ItemText a = play::itemText(g, "shirt.wool");
	const std::vector<std::string> ar = {"L37 [item_armor_lower]", "L1 Wool x 2", "L0 1", "L2 0", "L14 0/0", "L3 20/20", "L25 2.0",
		"L24 [dmg_3], [dmg_4]"};
	CHECK(a.rows == ar && a.desc == "Woven.");
	// A potion without a spell: type only, no gap, 8 lines; loot: weight, 7 lines.
	const play::ItemText q = play::itemText(g, "potion");
	CHECK(q.rows.size() == 1 && q.gap == 0 && q.lines == 8 && q.desc == "Restores.");
	const play::ItemText l = play::itemText(g, "skin");
	// PAR-75c4e7f: the flavour text, then the edition's "for sale only" note (before: the flavour text alone).
	CHECK((l.rows == std::vector<std::string>{"L37 [item_loot]", "L0 3"}) && l.lines == 7 && l.desc == "A hide. [loot_item]");
	CHECK(q.desc == "Restores.");  // only loot carries the note
	// An enchanted weapon: its spell's title and "(CTRL - view)" after the text.
	CHECK(play::itemText(g, "sword.bronze|fireball").tail.size() == 2);
	// Blueprints (_item_info): "instr <prototype>" names it (else the
	// prototype's title), the prototype's own figures without a material.
	const play::ItemText bw = play::itemText(g, "bp:sword");
	const std::vector<std::string> bwr = {"L37 [item_weapon_shape]", "L1 [mattype_metal] x 4", "L0 2", "L2 3", "L14 2", "L3 50",
		"L15 4-10 [damage_1]", "L20 30", "L38 7", "L39 3"};
	CHECK(bw.name == "Sword plan" && bw.rows == bwr && bw.desc == "Forge it. Well.");
	CHECK(play::itemTitle(g, "bp:sword") == "[item_weapon_shape]: Sword plan" && play::itemTypeText(g, "bp:sword") == "[item_weapon_shape]");
	CHECK(play::itemLogText(g, "bp:sword") == "[item_weapon_shape]: Sword plan");
	const play::ItemText ba = play::itemText(g, "bp:shirt");
	const std::vector<std::string> bar = {"L37 [item_armor_shape_lower]", "L1 [mattype_cloth] x 2", "L0 1", "L2 0", "L14 0", "L3 20",
		"L25 20.0", "L24 [dmg_4]"};
	CHECK(ba.name == "Shirt" && ba.rows == bar && ba.desc.empty());
	// Their figures: the prototype's in its plain skin; a material unit's
	// "initlimt<row>item" with "material%04d".
	const hud::ItemLook bl = hud::itemLook(*g.db, nullptr, nullptr, "bp:sword");
	CHECK(bl.model == "initwesw0weapon" && bl.texture == "sw_00.0" && bl.layer.empty());
	CHECK(hud::itemLook(*g.db, nullptr, nullptr, "bp:shirt").texture == "sh_00.0");
	const hud::ItemLook ml = hud::itemLook(*g.db, nullptr, nullptr, "material.wool");
	CHECK(ml.model == "initlimt1item" && ml.texture == "material0001" && hud::itemLook(*g.db, nullptr, nullptr, "material.oak").model.empty());
	// camphelp ids and the info widget's line budget.
	CHECK(camp::buttonHelp("weapons") == 105 && camp::buttonHelp("exit") == 107 && camp::buttonHelp("x") == -1);
	CHECK(camp::topHelp(3) == 2 && camp::topHelp(4) == 3 && camp::armorHelp(6) == 10 && camp::armorHelp(7) == -1);
	const camp::InfoBudget b = camp::infoBudget(370, 13, 2, 4);
	CHECK(b.tail == 2 && b.desc == 0);
	const camp::InfoBudget c = camp::infoBudget(300, 13, 0, 4);
	CHECK(c.tail == 0 && c.desc == 4 && camp::infoBudget(395, 13, 2, 4).tail == 0);
	// A spell's rune line: at most three lines, before the description's.
	const camp::InfoBudget d = camp::infoBudget(300, 13, 2, 4, 5);
	CHECK(d.tail == 2 && d.wrap == 3 && d.desc == 2);
	const camp::InfoBudget e = camp::infoBudget(370, 13, 1, 4, 2);
	CHECK(e.tail == 1 && e.wrap == 1 && e.desc == 0);
}

EI_TEST_CASE(testCampFilters, "camp bag filters") {
	// _passes for the bag set (make, runes, ready, loot, quest, all).
	CHECK(camp::passes("material", "material.thick", 0) && camp::passes("blueprint", "bp:sword", 0) && !camp::passes("loot", "skin", 0));
	CHECK(camp::passes("rune", "rune:e1", 1) && !camp::passes("keystone", "keystone:x", 1));
	CHECK(camp::passes("weapon", "sword", 2) && camp::passes("armor", "cap", 2) && camp::passes("quick", "potion", 2));
	CHECK(camp::passes("spell", "spell:fireball", 2) && !camp::passes("loot", "skin", 2) && !camp::passes("quest", "key", 2));
	CHECK(camp::passes("loot", "skin", 3) && camp::passes("quest", "key", 4) && !camp::passes("weapon", "sword", 4));
	CHECK(camp::passes("keystone", "keystone:x", 5) && camp::passes("", "anything", 5));
	// _row_hit: filters 0..2 on the left, 3..5 on the right; the arrows.
	CHECK(camp::filterAt(15, 520) == 0 && camp::filterAt(15, 550) == 1 && camp::filterAt(15, 590) == 2);
	CHECK(camp::filterAt(785, 520) == 3 && camp::filterAt(785, 594) == 5 && camp::filterAt(15, 502) == -1 && camp::filterAt(40, 520) == -1);
	CHECK(camp::rowArrowAt(31, 540) == -1 && camp::rowArrowAt(769, 564) == 1 && camp::rowArrowAt(62, 540) == 0 && camp::rowArrowAt(31, 534) == 0);
	// _bag_received: a shirt arriving under "loot" switches to "ready"; under
	// "all" or a filter that shows it nothing changes; with the option off it stays.
	CHECK(camp::receivedFilter(3, "armor", "shirt", true) == 2 && camp::receivedFilter(5, "armor", "shirt", true) == 5);
	CHECK(camp::receivedFilter(2, "weapon", "sword", true) == 2 && camp::receivedFilter(3, "armor", "shirt", false) == 3);
	CHECK(camp::receivedFilter(0, "keystone", "keystone:x", true) == 0);  // only "all" shows it
	// Through a screen's own set: the item constructor's filter 0 shows a
	// built item, so a received one keeps it; else the first that shows it.
	CHECK(camp::receivedFilter(0, [](int f) { return f == 0 || f == 2; }) == 0 && camp::receivedFilter(1, [](int f) { return f == 2; }) == 2);
	CHECK(camp::receivedFilter(1, [](int f) { return f == 5; }) == 1 && camp::receivedFilter(1, [](int f) { return f == 2; }, false) == 1);
	// ...and scrolls its cell into the seven shown.
	CHECK(camp::scrollTo(9, 0) == 3 && camp::scrollTo(2, 4) == 2 && camp::scrollTo(5, 0) == 0 && camp::scrollTo(-1, 3) == 3);
}

EI_TEST_CASE(testCampTips, "camp tooltips") {
	// _get_tooltip: the shown side buttons' tips (a hidden trader mode has none),
	// the row's arrows (20400) and filter buttons (21100 + i); cells have none.
	const std::vector<std::string> sides = camp::dressingSides();
	CHECK(camp::tipAt(sides, 640, 445) == 20100 && camp::tipAt(sides, 640, 475) == 20101 && camp::tipAt(sides, 760, 475) == 20107);
	CHECK(camp::tipAt(sides, 680, 445) == 0 && camp::tipAt(sides, 400, 300) == 0 && camp::tipAt(sides, 100, 550) == 0);
	CHECK(camp::tipAt(sides, 31, 540) == camp::RowArrowTip && camp::tipAt(sides, 769, 564) == 20400);
	CHECK(camp::tipAt(sides, 15, 520) == 21100 && camp::tipAt(sides, 785, 520) == 21103 && camp::tipAt(sides, 785, 594) == 21105);
	// A cell: the item's title, the count after it for a stack.
	CHECK(camp::cellTip("Shirt", 1) == "Shirt" && camp::cellTip("Arrows", 12) == "Arrows x12" && camp::cellTip("Arrows", 0) == "Arrows");
	// TipLayer: font 0 at the width; the box past the pointer, kept inside.
	CHECK(hud::tipFontPx(1920) == 33 && hud::tipFontPx(800) == 14 && hud::tipFontPx(200) == 6);
	hud::Rect r = hud::tipBox(100, 100, 50, 20, 800, 600);
	CHECK(near(r.x, 124) && near(r.y, 124) && near(r.w, 62) && near(r.h, 28));
	r = hud::tipBox(1800, 1000, 200, 40, 1920, 1080);
	CHECK(near(r.x, 1691.2f, 0.01f) && near(r.y, 945.6f, 0.01f) && near(r.w, 228.8f, 0.01f) && near(r.h, 54.4f, 0.01f));
	r = hud::tipBox(10, 10, 100, 700, 800, 600);
	CHECK(near(r.y, 0) && near(r.x, 34));
	// Its timing: shown after the pointer rests 0.5 s; moving while shown keeps
	// it and a new text lays it out again; hidden by an empty text, a move
	// then restarts the wait; a press hides it and restarts the wait.
	hud::TipTimer t;
	CHECK(!t.update(0.0, 10, 10, "A") && !t.update(0.3, 10, 10, "A") && t.update(0.5, 10, 10, "A") && t.shown);
	CHECK(!t.update(0.6, 20, 20, "A") && t.shown && t.update(0.7, 20, 20, "B") && t.text == "B");
	CHECK(!t.update(0.8, 20, 20, " ") && !t.shown);
	CHECK(!t.update(0.9, 30, 30, "B") && !t.update(1.3, 30, 30, "B") && t.update(1.45, 30, 30, "B"));
	t.press(1.5);
	CHECK(!t.shown && !t.update(1.6, 30, 30, "B") && t.update(2.1, 30, 30, "B"));
	t.delay = 0.0f;
	CHECK(!t.update(9.0, 30, 30, "B") && !t.shown);
}

namespace {
void spellPut32(Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
Bytes spellNode(int id, const Bytes& body) {
	Bytes b{uint8_t(id)};
	if (body.size() < 64) {
		b.push_back(uint8_t(body.size() * 2));
	} else {
		spellPut32(b, uint32_t(body.size() * 2 + 1));
	}
	b.insert(b.end(), body.begin(), body.end());
	return b;
}
Bytes spellStr(const char* s) { return Bytes(s, s + std::strlen(s) + 1); }
Bytes spellNum(uint32_t v) { Bytes b; spellPut32(b, v); return b; }
Bytes spellJoin(std::initializer_list<Bytes> parts) {
	Bytes b;
	for (const Bytes& p : parts) b.insert(b.end(), p.begin(), p.end());
	return b;
}
}  // namespace

EI_TEST_CASE(testHeroSpells, "hero spells and spell pieces") {
	// spells.sdb: two prototypes (pictures 7 and 3), two modifiers.
	Bytes protos, mods;
	auto proto = [&protos](const char* name, const char* code, uint32_t texture) {
		const Bytes r = spellNode(0, spellJoin({spellNode(0, spellStr(name)), spellNode(1, spellStr(code)), spellNode(18, spellNum(texture))}));
		protos.insert(protos.end(), r.begin(), r.end());
	};
	auto mod = [&mods](const char* name, const char* code) {
		const Bytes r = spellNode(0, spellJoin({spellNode(0, spellStr(name)), spellNode(1, spellStr(code))}));
		mods.insert(mods.end(), r.begin(), r.end());
	};
	proto("Healing", "Heal", 7);
	proto("Eagle Eye", "EagleEye", 3);
	mod("Damage", "e1");
	mod("Area", "a1");
	Database db;
	db.parseFile(spellNode(0, spellJoin({spellNode(0, protos), spellNode(1, mods)})), {
		{"spell_prototypes", "SSSFIFIFFFFIIIIUSSIIbIXFFFFF", "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout"},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"}});
	// The monster prototype's spells (field 31, a string list).
	db.parseFile(spellNode(0, spellNode(0, spellNode(0, spellJoin({spellNode(0, spellStr("Zak")),
		spellNode(31, spellJoin({spellNode(0, spellStr("Heal")), spellNode(0, spellStr("EagleEye{a1} "))}))})))),
		{{"monster_prototypes", "SSIUIFFFSFFFFFFFFFUFFFFFFff33sfssSFFFFFUFUSF",
		  "name,base_race,unknown,skin,hair,complexion_x,complexion_y,complexion_z,unknown2,hp,mana,absorption,tuning_actions,tuning_move,attack_range,to_hit,parry,weapon_weight,weapon_type_id,damage_min,damage_max,general_skills,steal_skills,tame_skills,peripheral_skills,senses,detection,loot,rare_loot,items,skills,spells,wears,weapon,info_scale,altitude,random_hit,dialog_cam_distance,dialog_cam_height,real_weapon_type_id,detonation,base_level,second_weapon,experience"}});
	CHECK((play::heroSpells(db, "zak") == std::vector<std::string>{"heal", "eagleeye{a1}"}) && play::heroSpells(db, "nobody").empty());
	CHECK(play::spellPrototype(db, " EagleEye {e1}") && !play::spellPrototype(db, "fireball"));
	CHECK(play::spellPieceTexture(db, "spell:heal") == 7 && play::spellPieceTexture(db, "keystone:eagleeye{a1}") == 3);
	CHECK(play::spellPieceTexture(db, "rune:a1") == 1 && play::spellPieceTexture(db, "rune:x9") == -1 && play::spellPieceTexture(db, "spell:fireball") == -1);
	CHECK(play::spellPieceTexture(db, "sword") == -1);
	hud::ItemLook l = hud::itemLook(db, nullptr, nullptr, "spell:heal");
	CHECK(l.model == "initqi1item" && l.texture == "spell0007" && l.layer.empty());
	CHECK(hud::itemLook(db, nullptr, nullptr, "keystone:eagleeye").texture == "prototype0003");
	CHECK(hud::itemLook(db, nullptr, nullptr, "rune:e1").texture == "modifier0000" && hud::itemLook(db, nullptr, nullptr, "spell:nope").model.empty());
	// AUD-e8c6166: the native loot name "rune.e1" is the rune piece of code e1; an unknown code, a material-like
	// suffix and other items stay as they are.
	CHECK(spells::canonicalRune(db, "rune.e1") == "rune:e1" && spells::canonicalRune(db, " Rune.A1 ") == "rune:a1");
	CHECK(spells::canonicalRune(db, "rune.x9") == "rune.x9" && spells::canonicalRune(db, "rune.") == "rune.");
	CHECK(spells::canonicalRune(db, "rune:e1") == "rune:e1" && spells::canonicalRune(db, "sword.steel") == "sword.steel");
	CHECK(play::spellPieceTexture(db, spells::canonicalRune(db, "rune.e1")) == 0);
}

EI_TEST_CASE(testSpellParse, "spell parsing and learning") {
	auto f32 = [](float v) { Bytes b(4); std::memcpy(b.data(), &v, 4); return b; };
	const Bytes heal = spellNode(0, spellJoin({spellNode(0, spellStr("Healing")), spellNode(1, spellStr("Heal")), spellNode(2, spellStr("Healing")),
		spellNode(3, f32(50)), spellNode(5, f32(5)), spellNode(9, f32(4)), spellNode(10, f32(10)), spellNode(11, spellNum(117)),
		spellNode(12, spellNum(1)), spellNode(13, spellNum(20)), spellNode(18, spellNum(7)), spellNode(21, spellNum(3))}));
	Bytes mods;
	auto mod = [&](const char* code, float value, float mana, uint32_t complex, float price) {
		const Bytes r = spellNode(0, spellJoin({spellNode(0, spellStr(code)), spellNode(1, spellStr(code)), spellNode(2, f32(price)),
			spellNode(4, f32(mana)), spellNode(5, f32(value)), spellNode(6, spellNum(complex))}));
		mods.insert(mods.end(), r.begin(), r.end());
	};
	mod("E1", 0.5f, 2, 2, 10);
	mod("a1", 1.0f, 1, 1, 5);
	mod("d1", 0.25f, 0, 0, 0);
	Database db;
	db.parseFile(spellNode(0, spellJoin({spellNode(0, heal), spellNode(1, mods)})), {
		{"spell_prototypes", "SSSFIFIFFFFIIIIUSSIIbIXFFFFF", "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout"},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"}});
	// Each rune scales the prototype's own number and adds its costs.
	const spells::Spell p = spells::parse(db, " Heal{e1;A1,d1;x9} ");
	CHECK(p.id == "heal{e1;a1,d1;x9}" && p.code == "heal" && p.proto && p.subtype == "healing" && p.name == "Healing");
	CHECK((p.mods == std::vector<std::string>{"e1", "a1", "d1", "x9"}) && near(float(p.effect), 15) && near(float(p.area), 8));
	CHECK(near(float(p.duration), 25) && p.targets == 1 && near(float(p.range), 10) && near(float(p.mana), 8));
	CHECK(near(float(p.complex), 6) && near(float(p.price), 65) && near(float(p.radius), 1.5957691f) && p.flags == 0x10000000u && !p.point);
	const spells::Spell plain = spells::parse(db, "heal");
	CHECK(near(float(plain.mana), 5) && near(float(plain.complex), 3) && plain.mods.empty() && near(float(plain.radius), 1.1283792f));
	const spells::Spell none = spells::parse(db, "fireball{e1}");
	CHECK(!none.proto && none.name == "Fireball" && near(float(none.mana), 12) && near(float(none.complex), 2));
	CHECK(spells::modRow(db, "e1") && !spells::modRow(db, "z1"));
	// Skills.SCHOOL and the knowledge a spell needs.
	CHECK(spells::school("acid") == "elemental" && spells::school("divination") == "sense" && spells::school("domination") == "astral");
	CHECK(spells::school("astral") == "astral");
	play::Training t;
	t.skills[5] = 4;
	CHECK(near(float(spells::knowledge(db, t, 30, "healing")), 9) && near(float(spells::knowledge(db, t, 30, "fire")), 5));
	// Stamina: the cast cost (mana 8 x 25 / 30 = 6.67, truncated to 6) against the truncated maximum (GitHub #321).
	CHECK(spells::usableBy(db, t, 30, 6, "heal{e1;a1}") && !spells::usableBy(db, t, 30, 5.9f, "heal{e1;a1}"));
	// The reverse case of #321: the base mana 8 over a maximum of 7, but the cost at intelligence 30 fits.
	CHECK(spells::usableBy(db, t, 30, 7, "heal{e1;a1}"));
	CHECK(!spells::usableBy(db, t, 26, 8, "heal{e1;a1}") && spells::usableBy(db, t, 26, 8, "heal") && !spells::usableBy(db, t, 99, 99, "fireball"));
	// ACC-8375b38: the school check rounds the knowledge half to even, as the original's (int)ROUND (fistp):
	// heal needs 3 (astral 4 + intelligence - 25); 2.6 rounds to 3 (before: 2.6 < 3), 2.5 to 2; heal{e1;a1}
	// needs 6: 5.5 rounds to 6, 5.4 to 5.
	CHECK(spells::schoolSkill(2.5) == 2 && spells::schoolSkill(3.5) == 4 && spells::schoolSkill(2.6) == 3 && spells::schoolSkill(-0.5) == 0);
	CHECK(spells::usableBy(db, t, 23.6f, 99, "heal") && spells::unmet(db, t, 23.6f, 99, "heal").empty());
	CHECK(!spells::usableBy(db, t, 23.5f, 99, "heal"));
	// Lua affects the selected school before rounding, never the stamina cost.
	{
		const std::array<float, 3> boosts{2.25f, -3.25f, 0.5f};
		CHECK(spells::knowledge(db, t, 25, "acid", boosts) == 2.25);
		CHECK(spells::knowledge(db, t, 25, "divination", boosts) == -3.25);
		CHECK(spells::knowledge(db, t, 25, "domination", boosts) == 4.5);
		CHECK(!spells::usableBy(db, t, 23, 99, "heal", boosts));
		CHECK(spells::usableBy(db, t, 23.1f, 99, "heal", boosts));
		const auto need = spells::unmet(db, t, 23, 99, "heal", boosts);
		CHECK(need.size() == 1 && need[0].skill == "astral" && need[0].have == 2);
		CHECK(!spells::usableBy(db, t, 30, 5.9f, "heal{e1;a1}", boosts));
		CHECK(t.skills[5] == 4);
	}
	{
		const auto half = spells::unmet(db, t, 23.5f, 99, "heal");
		CHECK(half.size() == 1 && half[0].have == 2 && half[0].need == 3);
	}
	CHECK(spells::usableBy(db, t, 26.5f, 99, "heal{e1;a1}") && !spells::usableBy(db, t, 26.4f, 99, "heal{e1;a1}"));
	// Spells.unmet: the school's knowledge (rounded as above) against the rounded-up complexity, then stamina.
	CHECK(spells::unmet(db, t, 30, 8, "heal{e1;a1}").empty() && spells::unmet(db, t, 99, 99, "fireball").empty());
	const auto lack = spells::unmet(db, t, 26, 6.5f, "heal{e1;a1}");
	CHECK(lack.size() == 2 && lack[0].skill == "astral" && lack[0].have == 5 && lack[0].need == 6);
	// 8 x 25 / 26 = 7.69: the need is the cast cost, truncated.
	CHECK(lack[1].skill.empty() && lack[1].have == 6 && lack[1].need == 7);
	const auto stamina = spells::unmet(db, t, 30, 5, "heal{e1;a1}");
	CHECK(stamina.size() == 1 && stamina[0].skill.empty() && stamina[0].need == 6);
	CHECK(spells::unmet(db, t, 30, 7, "heal{e1;a1}").empty());
	// GitHub #321: intelligence 24 (knowledge 19 with astral 20), healing of complexity 19 and mana 50, a maximum of
	// 51 stamina. The base mana fits; the cast costs 50 x 25 / 24 = 52.08, so the spell is not usable.
	play::Training astral;
	astral.skills[5] = 20;
	CHECK(near(float(spells::knowledge(db, astral, 24, "healing")), 19));
	const Bytes heal50 = spellNode(0, spellJoin({spellNode(0, spellStr("Healing")), spellNode(1, spellStr("Heal")), spellNode(2, spellStr("Healing")),
		spellNode(3, f32(50)), spellNode(5, f32(50)), spellNode(9, f32(4)), spellNode(10, f32(10)), spellNode(11, spellNum(117)),
		spellNode(12, spellNum(1)), spellNode(13, spellNum(20)), spellNode(18, spellNum(7)), spellNode(21, spellNum(19))}));
	Database big;
	big.parseFile(spellNode(0, spellJoin({spellNode(0, heal50)})), {
		{"spell_prototypes", "SSSFIFIFFFFIIIIUSSIIbIXFFFFF", "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout"},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"}});
	CHECK(!spells::usableBy(big, astral, 24, 51, "heal"));
	const auto cost = spells::unmet(big, astral, 24, 51, "heal");
	CHECK(cost.size() == 1 && cost[0].skill.empty() && cost[0].have == 51 && cost[0].need == 52);
	CHECK(spells::usableBy(big, astral, 24, 52, "heal"));
	// GitHub #319: a school-1 (type_id 1, senses) cast draws no notice; the others do, and so does no prototype.
	CHECK(spells::castNoticed(spells::parse(big, "heal")) && spells::castNoticed(spells::parse(big, "nothing")));
	const Bytes sense = spellNode(0, spellJoin({spellNode(0, spellStr("Eagle Eye")), spellNode(1, spellStr("Eagle")), spellNode(2, spellStr("divination")),
		spellNode(3, f32(50)), spellNode(4, spellNum(1)), spellNode(5, f32(10)), spellNode(21, spellNum(3))}));
	Database senses;
	senses.parseFile(spellNode(0, spellJoin({spellNode(0, sense)})), {
		{"spell_prototypes", "SSSFIFIFFFFIIIIUSSIIbIXFFFFF", "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout"},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"}});
	CHECK(spells::parse(senses, "eagle").proto && !spells::castNoticed(spells::parse(senses, "eagle")));
}

EI_TEST_CASE(testUseKneels, "a lever use, theft or crawling loot kneels first") {
	// AUD-59ddebe (unit.gd _do_use): a lever use or theft kneels from standing or crawling, a loot only from a crawl.
	CHECK(revive::useKneels(false, false, false, true) && revive::useKneels(false, false, true, true));
	CHECK(!revive::useKneels(false, true, false, true) && !revive::useKneels(false, false, false, false));
	CHECK(revive::useKneels(true, false, true, true) && !revive::useKneels(true, false, false, true));
	CHECK(!revive::useKneels(true, true, false, true) && !revive::useKneels(true, false, true, false));
}

EI_TEST_CASE(testSpellCasting, "spell cost, cast timing, damage and slots") {
	auto f32 = [](float v) { Bytes b(4); std::memcpy(b.data(), &v, 4); return b; };
	// Prototype rows: 0 lightning (offensive by row), 1-8 fillers, 9 curse_magic
	// (offensive by code), 10 healing (row 10 is not in OFFENSIVE).
	Bytes protos;
	auto proto = [&](const char* code, float mana, uint32_t actions, uint32_t texture) {
		const Bytes r = spellNode(0, spellJoin({spellNode(0, spellStr(code)), spellNode(1, spellStr(code)), spellNode(5, f32(mana)),
			spellNode(14, spellNum(actions)), spellNode(18, spellNum(texture))}));
		protos.insert(protos.end(), r.begin(), r.end());
	};
	proto("lightning", 20, 30, 4);
	for (int i = 1; i <= 8; ++i) proto(("x" + std::to_string(i)).c_str(), 1, 1, 0);
	proto("curse_magic", 10, 15, 9);
	proto("healing", 5, 15, 7);
	Database db;
	db.parseFile(spellNode(0, spellJoin({spellNode(0, protos), spellNode(1, Bytes())})), {
		{"spell_prototypes", "SSSFIFIFFFFIIIIUSSIIbIXFFFFF", "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout"},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"}});
	CHECK(spells::offensive(db, "lightning") && spells::offensive(db, "curse_magic") && !spells::offensive(db, "healing"));
	CHECK(spells::offensive(db, "x1") && !spells::offensive(db, "nothing"));
	// _spell_cost: mana x 25 / Int for the party; others free; no Int never.
	CHECK(near(spells::castCost(20, 50, true), 10) && spells::castCost(20, 50, false) == 0.0f && std::isinf(spells::castCost(20, 0, true)));
	// _cast_plan: C = round(30 x 15 / 15) = 30 against a 20-frame clip hit at 8:
	// held 10 ticks, the effect at 8 + 10. A 40-frame clip: no hold, at 8.
	const spells::CastPlan held = spells::castPlan(30, 15, 20, 8, 1, 1.0f);
	CHECK(held.fire == 18 && held.hold == 10);
	const spells::CastPlan plain = spells::castPlan(30, 15, 40, 8, 1, 2.0f);
	CHECK(plain.fire == 8 && plain.hold == 0);
	// Cast animation speed 2 halves L and H; wounded arms (actions 7.5) double C.
	const spells::CastPlan fast = spells::castPlan(15, 7.5f, 40, 9, 2, 2.0f);
	CHECK(fast.fire == 4 + 30 - 20 && fast.hold == 10);
	// No hit frame: half the clip (1.1 s -> 10 ticks), at least 1.
	CHECK(spells::castPlan(30, 15, -1, -1, 1, 1.1f).fire == 10 && spells::castPlan(30, 15, -1, -1, 1, 0.0f).fire == 1);
	CHECK(spells::castPlan(0, 15, 20, 0, 1, 1.0f).fire == 1);
	// Damage types and delivery by code.
	CHECK(spells::damageType("lightning") == 5 && spells::damageType("curse_magic") == 5 && spells::damageType("rick_magic") == 3);
	CHECK(spells::damageType("acid_fog") == 4 && spells::damageType("arrow") == 3 && spells::damageType("healing") == -1);
	CHECK(spells::delivery("lightning") == spells::Delivery::Instant && spells::delivery("curse_magic") == spells::Delivery::Instant);
	CHECK(spells::delivery("arrow") == spells::Delivery::Missile && spells::delivery("acid_ray") == spells::Delivery::Missile);
	CHECK(spells::delivery("fireball") == spells::Delivery::Area && spells::delivery("campfire") == spells::Delivery::Lasting);
	CHECK(spells::delivery("healing") == spells::Delivery::Effect);
	// _spell_damage: duration 1 keeps power and af; 8 gives af 0.5.
	const spells::SpellHit a = spells::spellHit(30, 1, 10, 0, 1);
	CHECK(near(a.power, 30) && near(a.af, 1) && near(a.damage, 20));
	const spells::SpellHit b = spells::spellHit(30, 8, 10, 4, 0.33f);
	CHECK(near(b.af, 0.5f) && near(b.power, 15) && near(b.damage, 15 - 14 * 0.5f * 0.33f));
	CHECK(spells::spellHit(5, 1, 10, 0, 1).damage == 0.0f && near(spells::spellHit(5, 1, 10, 0, 1, 0.2f).damage, 1));
	// The layers: outer first, x af, never below the minimum.
	const std::vector<std::array<float, 7>> layers{{0, 0, 0, 0, 0, 4, 0}, {0, 0, 0, 0, 0, 10, 0}};
	CHECK(near(spells::spellLayers(20, layers, 5, 1), 6) && near(spells::spellLayers(20, layers, 5, 0.5f), 13));
	CHECK(near(spells::spellLayers(10, layers, 5, 1), 0) && near(spells::spellLayers(10, layers, 5, 1, 2), 2));
	CHECK(near(spells::spellLayers(20, layers, 3, 1), 20));
	spells::Spell one = spells::parse(db, "lightning");
	CHECK(spells::directCast(one));
	one.filter = 2;
	CHECK(!spells::directCast(one));
	one.filter = 0;
	one.targets = 3;
	CHECK(!spells::directCast(one));
	// The column at 1920 x 1080: s = 144, cells 72 wide from x 1848, the
	// bottom at 1080 - 162 = 918; of three, cell 0 at 702..774, 2 at 846..918.
	const hud::Rect c0 = hud::spellCell(0, 3, 1920, 1080), c2 = hud::spellCell(2, 3, 1920, 1080);
	CHECK(near(c0.x, 1850) && near(c0.y, 704) && near(c0.w, 68) && near(c2.y, 848) && near(c2.h, 68));
	const hud::Rect pk = hud::spellCell(2, 3, 1920, 1080, true);
	CHECK(near(pk.w, 68 * 1.15f) && near(pk.x + pk.w * 0.5f, c2.x + c2.w * 0.5f));
	CHECK(hud::spellCellAt(1880, 850, 3, 1920, 1080) == 2 && hud::spellCellAt(1880, 700, 3, 1920, 1080) == -1);
	CHECK(hud::spellCellAt(1847, 850, 3, 1920, 1080) == -1 && hud::spellCellAt(1919, 702, 3, 1920, 1080) == 0);
	// body_damage with layers: equal amounts share out as the plain whole-body
	// damage; a part whose layers stopped its share loses nothing.
	play::Body body, same;
	body.empty = false;
	body.maxHp = 100;
	const float lethal[6] = {0.5f, 1, 0.3f, 0.3f, 0.4f, 0.4f}, maxes[6] = {20, 40, 10, 10, 15, 15};
	for (size_t i = 0; i < 6; ++i) {
		body.parts[i].lethal = lethal[i];
		body.parts[i].max = body.parts[i].cur = maxes[i];
		body.parts[i].state = 3;
	}
	same = body;
	play::bodyDamage(same, 12);
	play::bodyDamageParts(body, {12, 12, 12, 12, 12, 12});
	bool equal = true;
	for (size_t i = 0; i < 6; ++i) equal &= near(body.parts[i].cur, same.parts[i].cur);
	CHECK(equal && near(play::bodyHp(body), play::bodyHp(same)));
	play::bodyDamageParts(body, {0, 12, 0, 0, 0, 0});
	CHECK(near(body.parts[0].cur, same.parts[0].cur) && body.parts[1].cur < same.parts[1].cur);
	// fireball_ticks: 20 m at range 10 -> 30; 7 m at 20 -> 5.25 -> 5; 0.5 ties
	// to even (range 30: 1 m -> 0.5 -> 0, at least 1; 5 m -> 2.5 -> 2; 7 m -> 3.5 -> 4);
	// no range: 5 m.
	CHECK(spells::fireballTicks(20, 10) == 30 && spells::fireballTicks(7, 20) == 5 && spells::fireballTicks(1, 30) == 1);
	CHECK(spells::fireballTicks(5, 30) == 2 && spells::fireballTicks(7, 30) == 4 && spells::fireballTicks(5, 0) == 15);
	CHECK(spells::fireballTicks(0, 10) == 1);
	// passes_filter: no mask passes all; 1 spares hostiles, 2 friends; race bits by figure.
	CHECK(spells::passesFilter(0x10000, true, true, "unhuma") && !spells::passesFilter(1, true, true, "unmogo"));
	CHECK(spells::passesFilter(1, true, false, "unmogo") && !spells::passesFilter(2, true, false, "unmogo"));
	CHECK(spells::passesFilter(1, false, true, "unmogo") && !spells::passesFilter(4, false, false, "UNHUFE"));
	CHECK(!spells::passesFilter(8, true, true, "unmogo") && spells::passesFilter(8, true, false, "unmoli") && !spells::passesFilter(0x20, false, false, "unmoli"));
	CHECK(!spells::passesFilter(0x10, false, false, "unorfe") && spells::passesFilter(0x10, false, false, "unhuma"));
	CHECK(spells::areaFlyer(0, 0.5f) && !spells::areaFlyer(0, 0.4f) && !spells::areaFlyer(1, 3.0f));
	// Lasting spells: a wall of duration 5 strikes on counters 4 and 0 (the
	// ticks 2 and 6 after the cast), the second without an attacker, and ends on
	// the 7th tick; the campfire counts up from its duration and never ends.
	{
		// _spell_damage's wearing walk: 10 through fire 3, 4, 5 at share 0.5 wears
		// 3.5 and 1.5 (the damage left after each) and the last nothing; 5 absorbed.
		{
			std::vector<std::array<float, 7>> ls(3);
			ls[0][3] = 3;
			ls[1][3] = 4;
			ls[2][3] = 5;
			std::vector<float> wear;
			float absorbed = 0.0f;
			CHECK(spells::spellLayersWear(10, ls, 3, 1, 0.5f, wear, absorbed) == 0.0f && absorbed == 5.0f);
			CHECK(wear.size() == 3 && wear[0] == 3.5f && wear[1] == 1.5f && wear[2] == 0.0f);
			absorbed = 0.0f;
			CHECK(spells::spellLayersWear(10, ls, 3, 1, 0.5f, wear, absorbed, 1.0f) == 1.0f && absorbed == 4.5f && wear[2] == 0.5f);
			ls[0][3] = 20;  // the first stops it: the rest are not reached
			absorbed = 0.0f;
			CHECK(spells::spellLayersWear(10, ls, 3, 1, 1.0f, wear, absorbed) == 0.0f && wear[0] == 0.0f && wear[1] == 0.0f && absorbed == 10.0f);
			CHECK(spells::spellLayers(10, ls, 3, 1) == 0.0f);
		}
		// _cast_pick: the target while a candidate, else the living one nearest
		// the point in 3D; dead ones never.
		std::vector<spells::CastCandidate> pool(4);
		pool[0] = {1.0f, 0.0f, 0.0f, true, false};
		pool[1] = {0.0f, 3.0f, 0.0f, false, false};
		pool[2] = {2.0f, 0.0f, 2.5f, false, false};  // 2 m away but 2.5 m up
		pool[3] = {9.0f, 9.0f, 0.0f, false, true};
		CHECK(spells::castPick(pool, 0, 0, 0) == 3);
		pool[3].target = false;
		CHECK(spells::castPick(pool, 0, 0, 0) == 1);
		pool[1].dead = pool[2].dead = pool[3].dead = true;
		CHECK(spells::castPick(pool, 0, 0, 0) == -1);
		spells::Spell pt;
		pt.flags = 0x20000000u;
		pt.targets = 2;
		CHECK(spells::castFirstAtPoint(pt) && !spells::directCast(pt));
		pt.flags |= 0x20000u;
		CHECK(!spells::castFirstAtPoint(pt));
		pt.targets = 1;
		pt.filter = 2;
		CHECK(!spells::directCast(pt));
		// PAR-b7f5d71: the zone loader's campfire, a flame on the ground (object height + flame offset under 0.7 m).
		CHECK(spells::mapCampfire(0.0f, 0.3f) && spells::mapCampfire(-0.2f, 0.6f));
		CHECK(!spells::mapCampfire(2.0f, 0.3f) && !spells::mapCampfire(0.4f, 0.3f));
		spells::Lasting w = spells::lastingStart("firewall", 5);
		CHECK(w.counter == 5 && w.left == -1 && !w.hit);
		std::string seen;
		bool strike = false, owner = false;
		int ticks = 0;
		CHECK(spells::lastingTicksLeft(w) == 6);
		while (spells::lastingTick(w, strike, owner) && ticks < 20) {
			++ticks;
			seen += strike ? (owner ? 'o' : 'S') : '.';
			CHECK(spells::lastingTicksLeft(w) == 6 - ticks);
		}
		CHECK(seen == ".S...o" && ticks == 6 && spells::lastingTicksLeft(w) == 0);
		spells::Lasting c = spells::lastingStart("campfire", 2);
		CHECK(c.left == -2 && spells::lastingTicksLeft(c) == -1);
		seen.clear();
		for (int i = 0; i < 12 && spells::lastingTick(c, strike, owner); ++i) seen += strike ? (owner ? 'o' : 'S') : '.';
		CHECK(seen == "..S...S...S." && c.counter == 14 && !c.hit);
		spells::Lasting old;  // an older save's finite count
		old.counter = 4; old.left = 2;
		CHECK(spells::lastingTicksLeft(old) == 2);
		CHECK(spells::lastingTick(old, strike, owner) && strike && !owner && spells::lastingTick(old, strike, owner) && !spells::lastingTick(old, strike, owner));
	}
	{
		const auto d = spells::wallDirection(3, -4);
		CHECK(std::fabs(d[0] - 0.6f) < 1e-6f && std::fabs(d[1] + 0.8f) < 1e-6f);
		const auto e = spells::wallDirection(0, 0);
		CHECK(e[0] == 1.0f && e[1] == 0.0f);
		CHECK(spells::inWallStrip(0.0f, 3.0f, 1.0f, 0.0f) && spells::inWallStrip(0.5f, -2.0f, 1.0f, 0.0f) && !spells::inWallStrip(0.51f, 0.0f, 1.0f, 0.0f));
	}
	{
		// ParticleFx.strength: (effect / prototype effect) clamped to 1..8, ^0.33 - 0.2.
		DbRow proto;
		DbValue v;
		v.kind = DbValue::Kind::Number;
		v.n = 4.0;
		proto["effect"] = v;
		spells::Spell p;
		p.proto = &proto;
		p.effect = 4.0;
		CHECK(std::fabs(spells::strength(p) - 0.8f) < 1e-6f);
		p.effect = 32.0;
		CHECK(std::fabs(spells::strength(p) - 1.78618f) < 1e-4f);
		p.effect = 400.0;
		CHECK(std::fabs(spells::strength(p) - 1.78618f) < 1e-4f);
		p.effect = 1.0;
		CHECK(std::fabs(spells::strength(p) - 0.8f) < 1e-6f);
		p.proto = nullptr;
		CHECK(spells::strength(p) == 1.0f);
	}
	{
		// fireball_size: radius 2.8209 (area 25 m^2) over an area of 25 -> 1 -> 0.8; over 5 -> 5 -> 1.5008;
		// the strength wins when larger; no prototype area with a radius -> 8.
		CHECK(std::fabs(spells::fireballSize(2.8209479177387813, 25.0, 0.5f) - 0.8f) < 1e-4f);
		CHECK(std::fabs(spells::fireballSize(2.8209479177387813, 5.0, 0.5f) - 1.50083f) < 1e-4f);
		CHECK(spells::fireballSize(2.8209479177387813, 25.0, 1.2f) == 1.2f);
		CHECK(std::fabs(spells::fireballSize(1.0, 0.0, 0.0f) - 1.78618f) < 1e-4f && std::fabs(spells::fireballSize(0.0, 0.0, 0.0f) - 0.8f) < 1e-6f);
		// The speed is range / 15 a tick whatever the distance; 5 m without a range.
		CHECK(std::fabs(spells::fireballSpeed(30.0f, 40.0f, 15.0f) - 1.0f) < 1e-5f && std::fabs(spells::fireballSpeed(3.0f, 0.0f, 0.0f) - 0.333333f) < 1e-5f);
		CHECK(spells::fireballSpeed(0.0f, 0.0f, 15.0f) == 0.0f);
		CHECK(std::fabs(spells::launchClearance(3.0f, 1.0f) - 1.0f) < 1e-6f && std::fabs(spells::launchClearance(1.0f, 1.0f) - 0.05f) < 1e-6f);
		const spells::GroundFn flat = [](float, float) { return 2.0f; };
		const spells::GroundFn hill = [](float x, float) { return x >= 1.0f ? 4.0f : 2.0f; };
		// A unit along x at 1 m a tick, the height in proportion; then up the hill
		// to min(the target's 1 m over its ground, the 0.5 m clearance) over it.
		Vec3 s = spells::fireballStep({0, 0, 3}, {4, 0, 3}, 1.0f, 1.0f, flat);
		CHECK(std::fabs(s.x - 1.0f) < 1e-6f && s.y == 0.0f && std::fabs(s.z - 3.0f) < 1e-6f);
		s = spells::fireballStep({0, 0, 3}, {4, 0, 5}, 1.0f, 0.5f, hill);
		CHECK(std::fabs(s.x - 1.0f) < 1e-6f && std::fabs(s.z - 4.5f) < 1e-6f);
		s = spells::fireballStep({3.5f, 0, 3}, {4, 0, 3}, 1.0f, 1.0f, flat);
		CHECK(s.x == 4.0f && s.z == 3.0f);
		bool arrived = false, expired = false;
		Vec3 m = spells::missileFlight({0, 0, 3}, {3, 4, 3}, 1, 1.0f, flat, arrived, expired);
		CHECK(!arrived && !expired && std::fabs(m.x - 0.40002f) < 1e-5f && std::fabs(m.y - 0.53336f) < 1e-5f && m.z == 3.0f);
		m = spells::missileFlight({0, 0, 2.2f}, {6, 0, 2.2f}, 1, 1.0f, flat, arrived, expired);
		CHECK(!arrived && !expired && std::fabs(m.z - 3.0f) < 1e-6f);
		m = spells::missileFlight({2.5f, 0, 3}, {3, 0.2f, 3}, 5, 1.0f, flat, arrived, expired);
		CHECK(arrived && !expired && m.x == 3.0f && m.y == 0.2f);
		// ACC-8375b38: the original's counter (150 at the cast, 0x67f830) ends a missile that has
		// not arrived on its 152nd update (0x681b70) where it is, with no hit; the port hit at 400.
		m = spells::missileFlight({0, 0, 3}, {30, 0, 3}, 151, 1.0f, flat, arrived, expired);
		CHECK(!arrived && !expired && std::fabs(m.x - 0.6667f) < 1e-5f);
		m = spells::missileFlight({0, 0, 3}, {30, 0, 3}, 152, 1.0f, flat, arrived, expired);
		CHECK(!arrived && expired && m.x == 0.0f && m.z == 3.0f);
		m = spells::missileFlight({0, 0, 3}, {30, 0, 3}, 401, 1.0f, flat, arrived, expired);
		CHECK(!arrived && expired && m.x == 0.0f);
		// Arrival is tested first: within a step on that update it still hits.
		m = spells::missileFlight({29.5f, 0, 3}, {30, 0, 3}, 152, 1.0f, flat, arrived, expired);
		CHECK(arrived && !expired && m.x == 30.0f);
		CHECK(!spells::missileExpired(151) && spells::missileExpired(152));
		// A target running away at the missile's own speed is never reached: it is gone at 152.
		{
			Vec3 at{0, 0, 3}, target{2, 0, 3};
			int ended = 0;
			for (int update = 1; update <= 400 && !ended; ++update) {
				target.x += spells::MissileStep;
				at = spells::missileFlight(at, target, update, 1.0f, flat, arrived, expired);
				CHECK(!arrived);
				if (expired) ended = update;
			}
			CHECK(ended == 152);
		}
	}
	{
		// SpellSounds.spell: folders and how each plays.
		using L = spells::SpellSoundPlan::Loop;
		const spells::SpellSoundPlan arrow = spells::spellSoundPlan("arrow"), rick = spells::spellSoundPlan("rick_magic");
		CHECK(arrow.dir == "Firearrow" && rick.dir == "Firearrow" && arrow.start && !arrow.startAtPoint && arrow.end && arrow.loop == L::Missile);
		CHECK(spells::spellSoundPlan("acid_ray").dir == "Acidray" && spells::spellSoundPlan("curse_magic").dir == "lightning");
		// AUD-6700645: Field of Vision's cue plays at its target, for any caster (case 0x17).
		const spells::SpellSoundPlan vision = spells::spellSoundPlan("vision_fog");
		CHECK(vision.dir == "VisionFog" && vision.targets && !vision.start && vision.loop == spells::SpellSoundPlan::Loop::None);
		const spells::SpellSoundPlan inv = spells::spellSoundPlan("inv_lit");
		CHECK(inv.dir == "InvokeLight" && inv.startAtPoint && inv.minM == 1000.0f && inv.maxM == 1000.0f && inv.loop == L::None);
		const spells::SpellSoundPlan lw = spells::spellSoundPlan("litnwall"), fog = spells::spellSoundPlan("acid_fog");
		CHECK(lw.dir == "Lightwall" && !lw.start && !lw.end && lw.loop == L::Lasting);
		CHECK(fog.dir == "poison" && fog.start && fog.end && fog.startAtPoint && fog.loop == L::Lasting);
		CHECK(spells::spellSoundPlan("fireball").loop == L::Line && spells::spellSoundPlan("healing").targets);
		// AUD-76717a7: before, Charm had no folder and a successful charm was silent.
		const spells::SpellSoundPlan charm = spells::spellSoundPlan("charm");
		CHECK(charm.dir == "Charm" && charm.targets && !charm.start && !charm.end && charm.loop == L::None);
		CHECK(spells::spellSoundPlan("campfire").dir.empty() && spells::spellSoundPlan("eagle_sight").dir.empty());
		// 19.105 m at range 15: round(19.105) - 2 = 17 ticks; 1 m: max(1, 1 - 2) = 1;
		// 1.25 x 0.0667 x 15 = 1.25 m is the shortest flight with a loop.
		CHECK(spells::fireballSoundTicks(19.105f, 15.0f) == 17 && spells::fireballSoundTicks(1.0f, 15.0f) == 1);
		CHECK(spells::fireballSoundTicks(5.0f, 0.0f) == 73);
		CHECK(spells::fireballSoundLoops(1.26f, 15.0f) && !spells::fireballSoundLoops(1.24f, 15.0f));
	}
	{
		// Magic effects (Spells._buff): data, readers and the countdown.
		spells::Buffs b;
		std::string name;
		spells::Buff x;
		CHECK(spells::buffOf("strength", 50.0f, 100, false, name, x) && name == "strength" && std::fabs(x.dmgMul - 1.15f) < 1e-6f
			&& std::fabs(x.hpMul - 1.25f) < 1e-6f && x.ticks == 100);
		b[name] = x;
		CHECK(spells::buffOf("weak", 50.0f, 40, false, name, x) && std::fabs(x.dmgMul - 1.0f / 1.15f) < 1e-6f);
		b[name] = x;
		CHECK(std::fabs(spells::buffDamageMul(b) - 1.0f) < 1e-6f && std::fabs(spells::buffHpMul(b) - 1.0f) < 1e-6f);
		CHECK(spells::buffOf("speed", 6.0f, 10, false, name, x) && x.actionsAdd == 6.0f);
		b[name] = x;
		CHECK(spells::buffOf("slow", 4.0f, 10, false, name, x) && x.actionsAdd == -4.0f);
		b[name] = x;
		CHECK(spells::buffActionsAdd(b) == 2.0f);
		CHECK(spells::buffOf("regeneration", 3.0f, 10, false, name, x));
		b[name] = x;
		CHECK(spells::buffRegenMul(b) == 3.0f);
		// PAR-7750584: a power-0 Regeneration leaves the natural rate (before: the factor 0 stopped it).
		{
			spells::Buffs zero;
			std::string zn;
			spells::Buff zx;
			CHECK(spells::buffOf("regeneration", 0.0f, 10, false, zn, zx));
			zero[zn] = zx;
			CHECK(spells::buffRegenMul(zero) == 1.0f);
		}
		CHECK(spells::buffOf("prot_fire", 20.0f, 10, false, name, x) && x.resist == "fire" && x.armor == 20.0f);
		b[name] = x;
		CHECK(spells::buffOf("antimagic", 8.0f, 10, false, name, x) && x.resist == "all");
		b[name] = x;
		CHECK(spells::buffProtection(b, "fire") == 20.0f && spells::buffProtection(b, "acid") == 8.0f);
		CHECK(spells::buffOf("feeblemind", 1.0f, 10, true, name, x) && !x.noCast);
		CHECK(spells::buffOf("feeblemind", 1.0f, 10, false, name, x) && x.noCast);
		b[name] = x;
		CHECK(spells::buffNoCast(b));
		CHECK(spells::buffOf("invisibility", 150.0f, 10, false, name, x) && name == "invisible" && x.detect == 0 && std::fabs(x.detectAdd + 1.5f) < 1e-6f);
		b[name] = x;
		CHECK(spells::buffOf("stench", 5.0f, 10, false, name, x) && x.detect == 4);
		b[name] = x;
		CHECK(spells::buffOf("silence", 2.0f, 10, false, name, x) && x.detect == 3);
		b[name] = x;
		CHECK(spells::buffDetect(b, 0) == -1.5f && spells::buffDetect(b, 4) == 5.0f && spells::buffDetect(b, 3) == -2.0f && spells::buffDetect(b, 2) == 0.0f);
		CHECK(spells::buffOf("eagle_sight", 10.0f, 10, false, name, x) && x.sense == 0);
		b[name] = x;
		CHECK(spells::buffOf("detect_life", 30.0f, 10, false, name, x) && x.sense == 2);
		b[name] = x;
		CHECK(spells::buffSense(b, 0) == 10.0f && spells::buffSense(b, 2) == 30.0f && spells::buffSense(b, 1) == 0.0f);
		CHECK(!spells::buffOf("fireball", 1.0f, 10, false, name, x) && name.empty());
		CHECK(spells::buffOf("stun", 1.0f, 10, false, name, x) && x.dmgMul == 1.0f);
		// The countdown: weak (40) ends after 40 ticks, the 10s after 10.
		int tick = 0;
		std::vector<std::string> ended;
		while (!b.empty() && tick < 200) {
			++tick;
			for (const std::string& e : spells::tickBuffs(b)) ended.push_back(e + "@" + std::to_string(tick));
		}
		CHECK(tick == 100 && ended.back() == "strength@100");
		CHECK(std::find(ended.begin(), ended.end(), "weak@40") != ended.end() && std::find(ended.begin(), ended.end(), "speed@10") != ended.end());
		spells::Buffs z;
		z["stun"].ticks = 0;  // a zero counter ends on the next tick
		CHECK(spells::tickBuffs(z).size() == 1 && z.empty());
		CHECK(spells::magicFxType("prot_fire") == 0x2017 && spells::magicFxType("slow") == 0x204a && spells::magicFxType("invisibility") == 0);
		CHECK(spells::magicEffectShown("invisibility") && spells::magicEffectShown("speed") && !spells::magicEffectShown("healing"));
		CHECK(spells::effectSoundDir("prot_electro") == "Lightsheild" && spells::effectSoundDir("feeblemind") == "FeebleMind" && spells::effectSoundDir("healing").empty());
		// The end warning: named units only, under 30 ticks left.
		CHECK(spells::effectWarns(29, true) && !spells::effectWarns(30, true) && !spells::effectWarns(5, false));
		// The figure's build: strength muscle only on a character, also the height
		// on a creature; enlarge every axis; both add up; shrink floors at 0.
		{
			const Vec3 base{0.5f, 0.5f, 0.5f};
			auto near3 = [](Vec3 v, float x, float y, float z) {
				return std::abs(v.x - x) < 1e-5f && std::abs(v.y - y) < 1e-5f && std::abs(v.z - z) < 1e-5f;
			};
			spells::Buffs none, str{{"strength", {}}}, weak{{"weak", {}}}, big{{"enlarge", {}}}, small{{"shrink", {}}};
			spells::Buffs both{{"strength", {}}, {"enlarge", {}}}, even{{"enlarge", {}}, {"shrink", {}}};
			CHECK(near3(spells::buffComplexion(base, true, none), 0.5f, 0.5f, 0.5f));
			CHECK(near3(spells::buffComplexion(base, true, str), 0.5f, 0.9f, 0.5f));
			CHECK(near3(spells::buffComplexion(base, false, str), 0.5f, 0.9f, 0.9f));
			CHECK(near3(spells::buffComplexion(base, true, weak), 0.5f, 0.1f, 0.5f));
			CHECK(near3(spells::buffComplexion(base, true, big), 0.9f, 0.9f, 0.9f));
			CHECK(near3(spells::buffComplexion(base, true, both), 1.3f, 1.3f, 1.3f));
			CHECK(near3(spells::buffComplexion(base, true, small), 0.1f, 0.1f, 0.1f));
			CHECK(near3(spells::buffComplexion({0.2f, 0.3f, 0.1f}, true, small), 0.0f, 0.0f, 0.0f));
			CHECK(near3(spells::buffComplexion(base, true, even), 0.5f, 0.5f, 0.5f));
			CHECK(near3(spells::effectComplexion(base, true, 0.5f, 0), 0.5f, 0.7f, 0.5f));
			CHECK(near3(spells::effectComplexion(base, false, 0.5f, 0), 0.5f, 0.7f, 0.7f));
			CHECK(near3(spells::effectComplexion(base, true, 0.5f, 1), 1.1f, 1.1f, 1.1f));
			CHECK(near3(spells::effectComplexion(base, false, 1, -1), 0.5f, 0.5f, 0.5f));
			CHECK(near3(spells::effectComplexion(base, false, -2, 0), 0.5f, 0.f, 0.f));
		}
		// Invisibility at power 100: sight detectability -1 (a 1.0 unit becomes 0, unseen by sight).
		{
			std::string nm;
			spells::Buff inv;
			CHECK(spells::buffOf("invisibility", 100.0f, 600, false, nm, inv) && nm == "invisible" && inv.detect == 0 && inv.detectAdd == -1.0f);
			spells::Buffs bi{{nm, inv}};
			CHECK(std::max(0.0f, 1.0f + spells::buffDetect(bi, 0)) == 0.0f && std::max(0.0f, 1.0f + spells::buffDetect(bi, 2)) == 1.0f);
			// The figure's screen door: half the pixels of every 4 x 4 block, none without the effect.
			CHECK(spells::figureStealth(bi) == 0.5f && spells::figureStealth({}) == 0.0f);
			int dropped = 0, droppedRow = 0;
			for (int y = 0; y < 4; ++y)
				for (int x = 0; x < 4; ++x) {
					dropped += spells::stealthDrops(x + 8, y + 4, 0.5f) ? 1 : 0;
					droppedRow += y == 0 && spells::stealthDrops(x, y, 0.5f) ? 1 : 0;
				}
			CHECK(dropped == 8 && droppedRow == 2 && spells::stealthDrops(0, 0, 0.5f) && !spells::stealthDrops(1, 0, 0.5f));
			CHECK(!spells::stealthDrops(0, 0, 0.0f) && spells::stealthDrops(3, 3, 1.0f) && !spells::stealthDrops(3, 3, 0.25f));
		}
	}
	// 3840 x 2160: everything doubles.
	CHECK(near(hud::spellCell(2, 3, 3840, 2160).y, 1694) && near(hud::spellCell(2, 3, 3840, 2160).w, 140));
}

EI_TEST_CASE(testSpellLights, "spell light colours, profiles and climb") {
	auto f32 = [](float v) { Bytes b(4); std::memcpy(b.data(), &v, 4); return b; };
	// Rows: code (0), area (9), duration (13), red / green / blue (23-25),
	// light_radius (26), fadeout (27).
	Bytes protos;
	auto proto = [&](const char* code, float area, float duration, float r, float g, float b, float radius, float fadeout) {
		const Bytes row = spellNode(0, spellJoin({spellNode(0, spellStr(code)), spellNode(1, spellStr(code)), spellNode(9, f32(area)),
			spellNode(13, spellNum(uint32_t(duration))), spellNode(23, f32(r)), spellNode(24, f32(g)), spellNode(25, f32(b)),
			spellNode(26, f32(radius)), spellNode(27, f32(fadeout))}));
		protos.insert(protos.end(), row.begin(), row.end());
	};
	proto("fireball", 0, 0, 1.0f, 0.5f, 0.0f, 6, 20);
	proto("lightning", 0, 0, 0.6f, 0.6f, 1.0f, 8, 0.5f);
	proto("firewall", 12.566371f, 40, 1.0f, 0.4f, 0.0f, 5, 10);
	proto("rick_magic", 0, 0, 0, 0, 0, 4, 1);
	proto("clairvoyence", 28.274334f, 30, 0.2f, 0.2f, 0.2f, 2, 1);
	proto("strength", 0, 0, 1, 1, 1, 3, 1);
	Database db;
	db.parseFile(spellNode(0, spellJoin({spellNode(0, protos), spellNode(1, Bytes())})), {
		{"spell_prototypes", "SSSFIFIFFFFIIIIUSSIIbIXFFFFF", "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout"},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"}});
	// _spell_light: the colour and radius; the climb over max(fadeout, 1).
	const spells::SpellLight fl = spells::spellLight(spells::parse(db, "fireball"));
	CHECK(fl.on() && near(fl.r, 1) && near(fl.g, 0.5f) && fl.b == 0.0f && near(fl.radius, 6) && near(fl.rise, 0.3f));
	CHECK(near(spells::spellLight(spells::parse(db, "lightning")).rise, 8));
	CHECK(!spells::spellLight(spells::parse(db, "rick_magic")).on() && !spells::spellLight(spells::parse(db, "nothing")).on());
	// SpellFx.profile: lightning at the target, climbing from tick 9.
	const spells::LightProfile lp = spells::lightProfile(spells::parse(db, "lightning"));
	CHECK(lp.valid() && lp.life == 90 && lp.move == 9 && lp.centre && near(lp.radius, 8) && near(lp.speed, 8));
	CHECK(spells::lightHeight(lp, 1, 8) == 1.0f && near(spells::lightHeight(lp, 1, 9), 9) && near(spells::lightHeight(lp, 1, 11), 25));
	// The wall: duration + 83 / + 3, 1 m up, its radius (2 m) added.
	const spells::LightProfile wl = spells::lightProfile(spells::parse(db, "firewall"));
	CHECK(wl.life == 123 && wl.move == 43 && near(wl.dz, 1) && near(wl.radius, 7, 1e-3f) && near(wl.speed, 0.5f));
	// Clairvoyance never climbs; its radius alone (3 m).
	const spells::LightProfile cl = spells::lightProfile(spells::parse(db, "clairvoyence"));
	CHECK(cl.life == 32 && cl.move < 0 && near(cl.radius, 3, 1e-3f) && spells::lightHeight(cl, 2, 20) == 2.0f);
	// No light creator: other codes.
	CHECK(!spells::lightProfile(spells::parse(db, "strength")).valid() && !spells::lightProfile(spells::parse(db, "fireball")).valid());
	// _hit_light's lifetimes.
	CHECK(spells::hitLightTicks("arrow") == 37 && spells::hitLightTicks("acid_ray") == 37 && spells::hitLightTicks("fireball") == 38);
	CHECK(spells::hitLightTicks("rick_magic") == 0);
}

EI_TEST_CASE(testSpellItemText, "spell, rune and enchantment item info") {
	auto f32 = [](float v) { Bytes b(4); std::memcpy(b.data(), &v, 4); return b; };
	// Heal: a unit spell (target 117) whose mods list takes no effect runes;
	// Bolt: a point spell of area 2, speed 3 and duration 1 tick.
	const Bytes heal = spellNode(0, spellJoin({spellNode(0, spellStr("Healing")), spellNode(1, spellStr("Heal")), spellNode(2, spellStr("Healing")),
		spellNode(4, spellNum(2)), spellNode(5, f32(5)), spellNode(7, f32(0.5f)), spellNode(9, f32(4)), spellNode(10, f32(10)),
		spellNode(11, spellNum(117)), spellNode(12, spellNum(1)), spellNode(13, spellNum(20)), spellNode(20, Bytes{1, 1, 1, 0}),
		spellNode(21, spellNum(3))}));
	const Bytes bolt = spellNode(0, spellJoin({spellNode(0, spellStr("Bolt")), spellNode(1, spellStr("Bolt")), spellNode(2, spellStr("Fire")),
		spellNode(5, f32(8)), spellNode(7, f32(3)), spellNode(9, f32(2)), spellNode(10, f32(7)), spellNode(11, spellNum(116)),
		spellNode(12, spellNum(2)), spellNode(13, spellNum(1)), spellNode(20, Bytes{1, 1, 1, 1}), spellNode(21, spellNum(4))}));
	Bytes mods;
	auto mod = [&](const char* code, float value, float mana, uint32_t complex) {
		const Bytes r = spellNode(0, spellJoin({spellNode(0, spellStr(code)), spellNode(1, spellStr(code)),
			spellNode(4, f32(mana)), spellNode(5, f32(value)), spellNode(6, spellNum(complex))}));
		mods.insert(mods.end(), r.begin(), r.end());
	};
	mod("e1", 0.5f, 2, 2);
	mod("a1", 1.0f, 1, 1);
	Database db;
	db.parseFile(spellNode(0, spellJoin({spellNode(0, spellJoin({heal, bolt})), spellNode(1, mods)})), {
		{"spell_prototypes", "SSSFIFIFFFFIIIIUSSIIbIXFFFFF", "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout"},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"}});
	// A sword with two slots and a potion of Heal{E1} (Items.potion_spell
	// drops the spaces).
	const Bytes sword = spellNode(0, spellJoin({spellNode(0, spellStr("Sword")), spellNode(1, spellStr("Sword")), spellNode(11, spellNum(2))}));
	const Bytes potion = spellNode(0, spellJoin({spellNode(0, spellStr("Potion")), spellNode(3, spellStr("None")), spellNode(25, spellStr("Heal {E1}"))}));
	const Bytes wand = spellNode(0, spellJoin({spellNode(0, spellStr("Wand")), spellNode(3, spellStr("None"))}));
	db.parseFile(spellNode(0, spellJoin({spellNode(0, sword), spellNode(1, Bytes{}), spellNode(2, spellJoin({potion, wand}))})), {
		{"weapons", "SSISIIIFFFFIFIXB     IHFFFfHHFF", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,actions,unknown2,range,min_damage,max_damage,damage,unknown3,unknown4,attack,defence"},
		{"armors", "SSISIIIFFFFIFIXB     ffBUHH", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,absorption,absorption2,apply_wounds,layer_order,unknown2,unknown3"},
		{"quick_items", "SSISIIIFFFFIFIXB     IIFFSbH", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,item_id,graphics_level,damage,unknown3,spell,modifiers,unknown4"}});
	std::vector<std::pair<std::string, std::string>> texts = {
		{"spell heal", "Healing\nMends wounds.\n\nFast."},
		{"modifier e1", "Power\nMore effect.\nPow"},
		{"weapon sword", "Sword\nSharp."},
		{"qitem potion", "Potion\nDrink."},
		{"qitem wand", "Wand\nZap."},
	};
	for (const char* k : {"item_spell", "item_prototype", "item_modifier", "item_potion", "item_weapon", "school_0", "school_2"})
		texts.push_back({std::string("string ") + k, std::string("[") + k + "]"});
	for (int n : {5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 18, 19, 21, 22, 26, 27, 28, 37})
		texts.push_back({"string infoitem_" + std::to_string(n), "L" + std::to_string(n)});
	GameData g;
	g.db = std::make_shared<Database>(std::move(db));
	g.texts = ResArchive::fromBytes(resArchive(texts));
	g.codePage = 1252;
	CHECK(g.texts != nullptr && g.db->table("weapons").size() == 1 && g.db->table("quick_items").size() == 2);
	if (!g.texts) return;
	// Spells.title / mods_of / mod_title / mod_short_title.
	CHECK((spells::modsOf(" Heal{E1; a1 ,e1} ") == std::vector<std::string>{"e1", "a1", "e1"}) && spells::modsOf("heal").empty());
	CHECK(spells::modTitle(g, "E1") == "Power" && spells::modTitle(g, "a1") == "a1" && spells::modTitle(g, "z9") == "z9");
	CHECK(spells::modShortTitle(g, "e1") == "Pow" && spells::modShortTitle(g, "a1") == "A1");
	CHECK(spells::title(g, "heal{e1;a1;e1}") == "Healing (Power x2, a1)" && spells::title(g, "bolt") == "Bolt");
	// A spell container: Stamina 5 + 2 + 1 + 2, Complexity 3 + 2 + 1 + 2,
	// a constant effect, "Immediately" below speed 1, "Target", 20 ticks.
	const play::ItemText s = play::itemText(g, "spell:Heal{e1;a1;e1}");
	const std::vector<std::string> sr = {"L37 [item_spell]", "L7 10", "L14 8", "L18 [school_2]", "L8 L28", "L9 L21", "L10 10L26", "L11 L22",
		"L12 1.3L27", "L13 1"};
	CHECK(s.name == "Healing" && s.rows == sr && s.desc == "Mends wounds. Fast." && s.wrap == "L19 Pow, A1, Pow." && s.tail.empty());
	CHECK(play::itemTitle(g, "spell:heal{e1;a1;e1}") == "Spell: Healing (Power x2, a1)");
	// A keystone: the effect, speed, the area pi r^2 = 2, "Immediately".
	const play::ItemText k = play::itemText(g, "keystone:bolt");
	const std::vector<std::string> kr = {"L37 [item_prototype]", "L7 8", "L14 4", "L18 [school_0]", "L8 7", "L9 3", "L10 10L26", "L11 2.0L26",
		"L12 L21", "L13 2"};
	CHECK(k.name == "Bolt" && k.rows == kr && k.desc.empty() && k.wrap.empty() && play::itemTitle(g, "keystone:bolt") == "Spell: Bolt");
	// A rune: Stamina and Complexity, eight lines of text; the title prefix
	// through the front end's RemakeText.
	const play::ItemText r = play::itemText(g, "rune:E1");
	CHECK(r.name == "Power" && (r.rows == std::vector<std::string>{"L37 [item_modifier]", "L7 2", "L14 2"}) && r.desc == "More effect. Pow" && r.lines == 8);
	CHECK(play::itemTitle(g, "rune:e1") == "Rune: Power");
	// CL-796: a standalone title keeps its kind. Pickup lines already have a kind slot.
	CHECK(play::itemLogText(g, "spell:heal") == "Spell: Healing");
	texts.push_back({"string format_item1", "%s \"%s\""});
	texts.push_back({"string format_item2", "%s \"%s\" (%d)"});
	g.texts = ResArchive::fromBytes(resArchive(texts));
	CHECK(play::itemLogText(g, "spell:heal{e1;a1;e1}") == "[item_spell] \"Healing (Power x2, a1)\"");
	CHECK(play::itemLogText(g, "keystone:bolt") == "[item_prototype] \"Bolt\"");
	CHECK(play::itemLogText(g, "rune:e1", 3) == "[item_modifier] \"Power\" (3)");
	// A potion's spell: Effect and Duration, then the usual gap.
	const play::ItemText q = play::itemText(g, "potion");
	CHECK((q.rows == std::vector<std::string>{"L37 [item_potion]", "L8 L28", "L12 1.3L27"}) && q.gap == 15 && q.lines == 8 && q.desc == "Drink.");
	// An enchanted (and worn) weapon: the spell's complexity of the slots, its
	// title and "(CTRL - view)" after the text, "[<spell>]" in the item title.
	const play::ItemText w = play::itemText(g, "sword|bolt{a1}@3", 3);
	CHECK(w.rows.size() > 4 && w.rows[4] == "L14 5/2" && (w.tail == std::vector<std::string>{"L5 Bolt", "L6"}));
	CHECK(play::itemTitle(g, "sword|bolt{a1}@3") == "Sword [Bolt]" && play::itemText(g, "sword").rows[4] == "L14 0/2");
	// PAR-13d9e84: GetItemTexts names a wand "<wand>: <spell>" (before: "Wand [Bolt]"); other items keep the brackets.
	CHECK(play::itemTitle(g, "wand|bolt{a1}") == "Wand: Bolt" && play::itemTitle(g, "potion|bolt{a1}") == "Potion [Bolt]");
	g.remakeText = [](const std::string& en) { return "<" + en + ">"; };
	CHECK(play::itemTitle(g, "rune:e1") == "<Rune: >Power" && play::itemTitle(g, "spell:bolt") == "<Spell: >Bolt");
}

EI_TEST_CASE(testCampHeldMoves, "camp shift moves, held arrows and transfers") {
	auto near = [](float a, float b, float e = 1e-4f) { return std::fabs(a - b) <= e; };
	// _scroll_list: a step within the list, Shift to its start or end.
	CHECK(camp::scrollTarget(3, 1, 10, false) == 4 && camp::scrollTarget(10, 1, 10, false) == 10 && camp::scrollTarget(0, -1, 10, false) == 0);
	CHECK(camp::scrollTarget(3, 1, 10, true) == 10 && camp::scrollTarget(3, -1, 10, true) == 0 && camp::scrollTarget(3, 1, -2, true) == 0);
	// scroll_repeat.gd: nothing for 0.4 s, then 0.18 s apart, quickening to 0.055 s.
	camp::ScrollRepeat r;
	CHECK(!r.active() && r.advance(1.0f) == 0);
	r.begin(-1);
	CHECK(r.active() && r.advance(0.39f) == 0 && r.advance(0.02f) == -1);
	CHECK(near(r.due, 0.58f, 1e-3f) && r.advance(0.16f) == 0 && r.advance(0.02f) == -1);
	r.begin(1);
	r.advance(2.0f);
	const float late = r.due;
	CHECK(r.advance(0.01f + late - 2.0f) == 1 && near(r.due, late + 0.055f, 1e-3f));
	// A long stall gives at most 32 steps.
	r.begin(1);
	CHECK(r.advance(1000.0f) == 32 && near(r.due, 1000.055f, 1e-2f));
	r.stop();
	CHECK(!r.active() && r.advance(1.0f) == 0);
	// GitHub #193: the original's sliding rows (game.exe 0x620a10 / 0x620fd0) at 60 frames a second. Before, the row
	// jumped a whole cell at the press. A tap slides one cell and settles at 0.67 s, never faster than 3.75 cells/s.
	auto glide = [](float holdFor, int last, float& stop, float& top, float& midway) {
		camp::RowGlide g;
		g.press(1);
		float t = 0;
		bool released = false;
		stop = -1;
		top = 0;
		midway = -1;
		for (int f = 0; f < 600; ++f) {
			if (!released && t >= holdFor) {
				g.release();
				released = true;
			}
			g.tick(1.0f / 60, last);
			t += 1.0f / 60;
			top = std::max(top, g.speed);
			if (midway < 0 && g.frac() > 0.1f && g.frac() < 0.9f) midway = g.pos;
			if (released && stop < 0 && !g.moving()) stop = t;
		}
		return g.pos;
	};
	float stop = 0, top = 0, midway = 0;
	CHECK(glide(0.03f, 100, stop, top, midway) == 1.0f && near(stop, 0.67f, 0.02f) && near(top, 3.75f, 0.05f) && midway > 0 && midway < 1);
	// Held 0.3 s: two cells; held a second: the 7 cells/s ceiling, then the next whole cell.
	CHECK(glide(0.3f, 100, stop, top, midway) == 2.0f && near(stop, 0.85f, 0.02f));
	const float far = glide(1.0f, 100, stop, top, midway);
	CHECK(near(top, 7.0f) && far >= 6.0f && far <= 7.0f && far == std::trunc(far));
	// The row's end holds it.
	CHECK(glide(1.0f, 3, stop, top, midway) == 3.0f);
	// Release: the whole queued cells are dropped, the next cell at least half ahead is kept.
	camp::RowGlide g;
	g.pending = 2.7f;
	g.hold = 1;
	g.release();
	CHECK(near(g.pending, 0.7f) && g.hold == 0);
	g.pending = 2.3f;
	g.release();
	CHECK(near(g.pending, 1.3f));
	g.pending = -0.2f;
	g.release();
	CHECK(near(g.pending, -1.2f));
	// Leftwards from 5, and a jump stands still at once.
	g = camp::RowGlide{};
	g.jump(5);
	g.press(-1);
	g.tick(1.0f / 60, 100);
	CHECK(g.pos < 5.0f && g.pos > 4.0f && g.first() == 4);
	g.jump(2);
	CHECK(g.pos == 2.0f && !g.moving() && g.speed == 0 && g.frac() == 0);
	// GitHub #278: wheel notches glide too: one notch a cell, three in a row three cells, back the other way; the end holds.
	auto wheel = [](std::initializer_list<int> notches, int last, float& midway) {
		camp::RowGlide w;
		w.jump(4);
		for (int n : notches) w.nudge(n);
		midway = -1;
		for (int f = 0; f < 600; ++f) {
			w.tick(1.0f / 60, last);
			if (midway < 0 && w.frac() > 0.1f && w.frac() < 0.9f) midway = w.pos;
		}
		CHECK(!w.moving() && w.frac() == 0 && w.hold == 0);
		return w.pos;
	};
	float mid = 0;
	CHECK(wheel({1}, 100, mid) == 5.0f && mid > 4.0f && mid < 5.0f);
	CHECK(wheel({1, 1, 1}, 100, mid) == 7.0f);
	CHECK(wheel({-1, -1}, 100, mid) == 2.0f && mid > 2.0f && mid < 4.0f);
	CHECK(wheel({1, 1, 1}, 5, mid) == 5.0f);
	CHECK(wheel({-1, -1, -1, -1, -1, -1}, 100, mid) == 0.0f);
	// _move's count: one copy, Shift the whole stack (up to 4096 in both piles).
	CHECK(camp::stackCount(false, true, 10, 0) == 1 && camp::stackCount(true, true, 10, 0) == 10 && camp::stackCount(true, true, 10, 4090) == 6);
	CHECK(camp::stackCount(true, true, 10, 4096) == 0 && camp::stackCount(true, true, 0, 0) == 0 && camp::stackCount(false, true, 0, 0) == 0);
	CHECK(camp::stackCount(true, false, 7, 100) == 7 && camp::stackCount(false, false, 7, 100) == 1 && camp::stackCount(true, false, 0, 0) == 0);
	// The transfer hold: 0.5 s, then a copy every 0.075 s, one a tick.
	camp::TransferHold h;
	CHECK(!h.step(1.0f));
	h.start();
	CHECK(!h.step(0.49f) && h.step(0.02f) && !h.step(0.07f) && h.step(0.01f));
	CHECK(h.step(5.0f) && !h.step(0.0f));
	h.stop();
	CHECK(!h.on && !h.step(1.0f));
}

EI_TEST_CASE(testCampEnchantPulse, "camp enchanted item pulse") {
	// ItemView.PULSE by the spell prototype's subtype_id; weapons and armour only.
	CHECK(camp::pulseIndex("weapon", true, 2) == 2 && camp::pulseIndex("armor", true, 7) == 7);
	CHECK(camp::pulseIndex("weapon", false, 2) == -1 && camp::pulseIndex("quick", true, 2) == -1);
	CHECK(camp::pulseIndex("weapon", true, 8) == -1 && camp::pulseIndex("armor", true, -1) == -1);
	// The phase wraps at 2 pi; at pi / 2 the peak 0.3 x 255 = 76 (trunc), at
	// 3 pi / 2 nothing, at 0 trunc(38.25) = 38.
	CHECK(near(camp::pulseStep(6.2f, 0.1f), 6.2f + 0.5f - 6.28318531f, 1e-5f) && near(camp::pulseStep(0, 0.2f), 1.0f));
	const Color peak = camp::pulseColor(1, 1.5707963f);
	CHECK(peak.r == 0.0f && near(peak.g, 76.0f / 255.0f) && near(peak.b, 76.0f / 255.0f));
	const Color mid = camp::pulseColor(5, 0.0f);
	CHECK(near(mid.r, 38.0f / 255.0f) && mid.g == 0.0f && near(mid.b, 38.0f / 255.0f));
	const Color low = camp::pulseColor(0, 4.712389f);
	CHECK(low.r == 0.0f && camp::pulseColor(-1, 1.0f).r == 0.0f && camp::pulseColor(8, 1.0f).b == 0.0f);
	// The lookup: an enchanted sword (|spell) and a plain one.
	auto field = [](int id, const Bytes& b) { return node(id, b); };
	auto fields = [&](std::initializer_list<std::pair<int, Bytes>> f) {
		Bytes b;
		for (const auto& [id, v] : f) {
			const Bytes n = field(id, v);
			b.insert(b.end(), n.begin(), n.end());
		}
		return node(0, b);
	};
	Database db;
	const Bytes materials = node(0, fields({{0, cstr("Bronze")}, {1, cstr("metal")}}));
	const Bytes weapons = node(0, fields({{0, cstr("Sword")}, {1, cstr("Sword")}, {2, num(0)}, {3, cstr("metal")}}));
	const Bytes armors = node(0, fields({{0, cstr("Shirt")}, {1, cstr("Shirt")}, {2, num(3)}, {3, cstr("cloth")}}));
	const Bytes quick = node(0, fields({{0, cstr("Potion")}, {3, cstr("None")}}));
	db.parseFile(node(0, cat({materials, weapons, armors, quick, node(0, {}), node(0, {})})), {
		{"materials", "SSSIFFFIFIFfIX", "name,type,code,id,price,weight,mana,slots,durability,skill,damage,resist,unknown,shops"},
		{"weapons", "SSISIIIFFFFIFIXB     IHFFFfHHFF", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,actions,unknown2,range,min_damage,max_damage,damage,unknown3,unknown4,attack,defence"},
		{"armors", "SSISIIIFFFFIFIXB     ffBUHH", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,absorption,absorption2,apply_wounds,layer_order,unknown2,unknown3"},
		{"quick_items", "SSISIIIFFFFIFIXB     IIFFSbH", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,item_id,graphics_level,damage,unknown3,spell,modifiers,unknown4"},
		{"quest_items", "SSISIIIFFFFIFIXB     Is", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,script_id,unknown3"},
		{"loot_items", "SSISIIIFFFFIFIXB     IHI", "name,type,unknown,material_type,unknown2,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,item_id,unknown3,unknown4"}});
	const Bytes acid = spellNode(0, spellJoin({spellNode(0, spellStr("Acid")), spellNode(1, spellStr("acid_ray")), spellNode(19, spellNum(2))}));
	const Bytes odd = spellNode(0, spellJoin({spellNode(0, spellStr("Odd")), spellNode(1, spellStr("odd")), spellNode(19, spellNum(9))}));
	db.parseFile(spellNode(0, spellJoin({spellNode(0, cat({acid, odd})), spellNode(1, Bytes())})), {
		{"spell_prototypes", "SSSFIFIFFFFIIIIUSSIIbIXFFFFF", "name,code,subtype,price,type_id,mana,slots,speed,range,area,effect,target,targets,duration,actions,require_trace,buildin_mods,special_mods,texture_type,subtype_id,mods,complex,shops,red,green,blue,light_radius,fadeout"},
		{"spell_modifiers", "SSFIFFISX", "name,code,price,type,mana,value,complex,allod,shops"}});
	CHECK(camp::itemPulse(db, "sword.bronze|acid_ray{it}") == 2 && camp::itemPulse(db, "shirt.wool|acid_ray") == 2);
	CHECK(camp::itemPulse(db, "sword.bronze") == -1 && camp::itemPulse(db, "sword.bronze|odd") == -1);
	CHECK(camp::itemPulse(db, "potion|acid_ray") == -1 && camp::itemPulse(db, "sword.bronze|nothing") == -1);
}

EI_TEST_CASE(testCampSideLit, "camp mode buttons light the open mode") {
	// GitHub #124: with ui_active_buttons on every shown mode stayed bright; only the open one is, Exit with the option.
	CHECK(camp::sideLit(true, true) && camp::sideLit(true, false));
	CHECK(!camp::sideLit(false, true) && !camp::sideLit(false, false));
	CHECK(camp::sideLit(false, true, true) && !camp::sideLit(false, false, true));
}

EI_TEST_CASE(testCampRefundPlace, "camp reset skills button clears accept, cancel and the experience line") {
	// GitHub #200: the skills screen shows accept and cancel again, and "Reset skills..." at (20,462) covered both.
	const hud::Rect r = camp::RefundButton{}.rect;
	const auto overlaps = [](const hud::Rect& a, const hud::Rect& b) {
		return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
	};
	int sides = 0;
	for (const camp::SideButton& b : camp::sideButtons()) {
		if (b.id != "accept" && b.id != "cancel") continue;
		++sides;
		CHECK(!overlaps(r, b.dest));
	}
	CHECK(sides == 2);
	// Above the experience line (0, 410) 200 x 20, below the unlearn note (12, 300, three lines), inside the panel.
	CHECK(r.y + r.h <= 410.0f && r.y >= 345.0f && r.x >= 0.0f && r.x + r.w <= 200.0f);
}

EI_TEST_CASE(testCampPressSounds, "camp press sounds: one rule for the host and a guest, with the armour swap's put_off") {
    // CL-349: a guest's screen played put_on for every press from the bag and so missed the swap's second put_off.
    using ei::camp::Press; using ei::camp::pressSounds;
    const auto names=[](Press p,bool swap){std::string out;for(const char* s:pressSounds(p,swap)){out+=s;out+=";";}return out;};
    CHECK(names(Press::Equip,true)=="buttons\\camp\\put_on.wav;buttons\\camp\\put_off.wav;");
    CHECK(names(Press::Equip,false)=="buttons\\camp\\put_on.wav;");
    CHECK(names(Press::GiveQuick,false)=="buttons\\camp\\put_on.wav;" && names(Press::Full,false)==names(Press::GiveQuick,false));
    CHECK(names(Press::Unequip,false)=="buttons\\camp\\put_off.wav;" && names(Press::TakeQuick,false)==names(Press::Unequip,false));
    CHECK(names(Press::Refuse,false)=="buttons\\messbox\\cancel.wav;");
}

EI_TEST_CASE(testCampSpellPress, "camp spell press: refusal, eight hands full, learn and unlearn, with one sound each") {
    // CL-348: a guest's screen pressed a full hand silently; the host plays put_on before keeping it in the bag.
    using ei::camp::SpellPress; using ei::camp::spellPress; using ei::camp::spellPressSound;
    CHECK(spellPress(true,false,0)==SpellPress::Refuse && spellPress(true,false,8)==SpellPress::Refuse);
    CHECK(spellPress(true,true,7)==SpellPress::Learn && spellPress(true,true,8)==SpellPress::Full);
    CHECK(spellPress(false,false,8)==SpellPress::Unlearn && spellPress(false,true,3)==SpellPress::Unlearn);
    CHECK(std::string(spellPressSound(SpellPress::Full))=="buttons\\camp\\put_on.wav");
    CHECK(std::string(spellPressSound(SpellPress::Learn))==spellPressSound(SpellPress::Full));
    CHECK(std::string(spellPressSound(SpellPress::Unlearn))=="buttons\\camp\\put_off.wav");
    CHECK(std::string(spellPressSound(SpellPress::Refuse))=="buttons\\messbox\\cancel.wav");
}

EI_TEST_CASE(testCampStepMember, "camp member step: wraps both ways, starts from no member, none for an empty list") {
    // CL-351: the host's heroes and a guest's own units step through this one rule.
    using ei::camp::stepMember; using ei::camp::canStepMember;
    CHECK(stepMember(0,-1,1)==-1 && stepMember(0,0,-1)==-1);
    CHECK(stepMember(3,0,1)==1 && stepMember(3,2,1)==0 && stepMember(3,0,-1)==2);
    CHECK(stepMember(3,-1,1)==0 && stepMember(3,-1,-1)==1);
    CHECK(stepMember(1,0,1)==0);
    CHECK(!canStepMember(0) && !canStepMember(1) && canStepMember(2));
}


EI_TEST_CASE(testCampDealSettledSound, "CL-505 camp deal: a settled deal plays buy.wav, a refused one nothing, on every seat") {
	CHECK(std::string(ei::camp::dealSettledSound(true)) == "buttons\\camp\\buy.wav");
	CHECK(std::string(ei::camp::dealSettledSound(false)).empty());  // before: the guest's refusal played cancel.wav
}

EI_TEST_CASE(testCampCentreByMode, "GH-301 camp centre: the swap screen is its name row and trade centre, never the dressing's art") {
	auto has = [](const std::vector<camp::Region>& rs, const std::string& tex) {
		for (const camp::Region& r : rs) if (r.texture == tex) return true;
		return false;
	};
	const std::vector<camp::Region> swap = camp::centre("swap");
	// Before: the swap screen fell into the dressing branch, its campslots frames and camp1..camp4 paperdoll under the piles.
	for (const char* tex : {"campslots", "camp1", "camp2", "camp3", "camp4"}) CHECK(!has(swap, tex));
	CHECK(swap.size() == camp::swapRow().size() + 16);
	for (const char* tex : {"inventorym01", "trade1", "trade2", "trade3", "trade4"}) CHECK(has(swap, tex));
	CHECK(camp::centre("weapons").size() == camp::dressing().size() && has(camp::centre("weapons"), "camp3"));
	CHECK(camp::centre("spells").size() == camp::skillsTop().size());
	CHECK(has(camp::centre("itemtrade"), "trade1") && !has(camp::centre("itemtrade"), "camp1") && !has(camp::centre("itemtrade"), "inventorym01"));
	CHECK(has(camp::centre("repair"), "repair1"));
	CHECK(camp::centre("itemconstr").size() == camp::constrCentre().size());
	CHECK(camp::centre("spellconstr").size() == camp::spellCentre().size());
}
