#include "EIFormats_camp.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ei {
namespace camp {

hud::Rect topRect(int i) { return {float(i) * 100, 0, 100, 100}; }

hud::Rect armorRect(int i) { return {ArmorCenter[i][0] - 50, ArmorCenter[i][1] - 50, 100, 100}; }

hud::Rect bagRect(int i) { return {50 + float(i) * 100, 500, 100, 100}; }

std::vector<Region> backdrop() {
	std::vector<Region> out;
	// The 100 x 100 tile (UV 14,14-114,114), 8 x 4 times.
	for (int xi = 0; xi < 8; ++xi)
		for (int yi = 0; yi < 4; ++yi)
			out.push_back({"campinfo", {float(xi) * 100, 100 + float(yi) * 100, 100, 100}, {14, 14, 100, 100}});
	// Each column's side edges, top and bottom borders.
	for (float x : {0.0f, 200.0f, 400.0f, 600.0f}) {
		for (int yi = 0; yi < 4; ++yi) {
			out.push_back({"campinfo", {x, 100 + float(yi) * 100, 21, 100}, {254, 76, -21, 100}});
			out.push_back({"campinfo", {x + 179, 100 + float(yi) * 100, 21, 100}, {233, 76, 21, 100}});
		}
		out.push_back({"campinfo", {x, 100, 100, 30}, {254, 2, -100, 30}});
		out.push_back({"campinfo", {x, 470, 100, 30}, {254, 32, -100, -30}});
		out.push_back({"campinfo", {x + 100, 100, 100, 30}, {154, 2, 100, 30}});
		out.push_back({"campinfo", {x + 100, 470, 100, 30}, {154, 32, 100, -30}});
	}
	// The dividers over the side widgets and the centre.
	for (const auto& xy : {std::pair<float, float>{0.0f, 380.0f}, {600.0f, 380.0f}, {200.0f, 280.0f}}) {
		out.push_back({"campinfo", {xy.first, xy.second, 100, 40}, {254, 34, -100, 40}});
		out.push_back({"campinfo", {xy.first + 100, xy.second, 100, 40}, {154, 34, 100, 40}});
	}
	return out;
}

std::vector<Region> dressing() {
	std::vector<Region> out;
	for (int i = 0; i < TopCells; ++i)
		out.push_back({"campslots", topRect(i), i < 4 ? hud::Rect{14, 14, 100, 100} : hud::Rect{142, 14, 100, 100}});
	for (int q = 0; q < 4; ++q)
		out.push_back({"camp" + std::to_string(q + 1), {200 + float(q % 2) * 200, 100 + float(q / 2) * 200, 200, 200}, {28, 28, 200, 200}});
	return out;
}

std::vector<Region> skillsTop() {
	std::vector<Region> out;
	for (int i = 0; i < TopCells; ++i) out.push_back({"campslots", topRect(i), {14, 142, 100, 100}});
	return out;
}

namespace {
// _row_end_uv: the right cap shows its shaded arrow while the row can scroll
// right, the left one while it can scroll left (the next 50-pixel strip).
hud::Rect rowEnd(int scroll, int count, bool right) {
	const bool arrow = right ? scroll < count - BagCells : scroll > 0;
	const float u = (right ? 142.0f : 192.0f) + (arrow ? 50.0f : 0.0f);
	return {u, 14, right ? 50.0f : -50.0f, 100};
}

const hud::Rect FilterRects[6] = {{0, 5, 30, 30}, {0, 35, 30, 30}, {0, 65, 30, 30}, {770, 5, 30, 30}, {770, 35, 30, 30}, {770, 65, 30, 30}};
const hud::Rect FilterUV[6] = {{2, 130, 40, 40}, {2, 172, 40, 40}, {2, 214, 40, 40}, {44, 130, 40, 40}, {44, 172, 40, 40}, {44, 214, 40, 40}};
}  // namespace

hud::Rect filterRect(int i) { return FilterRects[i]; }

std::string bagKind(const Database& db, const std::string& id) {
	return lower(id).rfind("bp:", 0) == 0 ? "blueprint" : play::itemKind(db, id);
}

std::string filterKind(int f, bool spells, bool repair) {
	if (repair && f == 2) return "repairable";
	if (spells && f == 0) return "spell_goods";
	if (spells && f == 2) return "ready_spell";
	return f >= 0 && f < 6 ? BagFilters[f] : "all";
}

bool passes(const std::string& kind, const std::string& id, int f, bool spells, bool repair) {
	const std::string filter = filterKind(f, spells, repair);
	const std::string l = lower(id);
	if (filter == "repairable") return (kind == "weapon" || kind == "armor" || kind == "quick") && wearOf(id) > 0.0f;
	if (filter == "spell_goods") return l.rfind("spell:", 0) == 0 || l.rfind("keystone:", 0) == 0 || l.rfind("rune:", 0) == 0;
	if (filter == "ready_spell") return l.rfind("spell:", 0) == 0;
	if (filter == "make") return kind == "blueprint" || kind == "material";
	if (filter == "runes") return kind == "rune";
	if (filter == "ready") return kind == "weapon" || kind == "armor" || kind == "quick" || lower(id).rfind("spell:", 0) == 0;
	if (filter == "loot") return kind == "loot";
	if (filter == "quest") return kind == "quest";
	return true;
}

int filterAt(float x, float y, float y0) {
	for (int i = 0; i < 6; ++i) {
		const hud::Rect r{FilterRects[i].x, FilterRects[i].y + y0, FilterRects[i].w, FilterRects[i].h};
		if (r.contains(x, y)) return i;
	}
	return -1;
}

int scrollTarget(int current, int delta, int last, bool edge) {
	last = std::max(0, last);
	if (edge) return delta < 0 ? 0 : last;
	return std::clamp(current + delta, 0, last);
}

void ScrollRepeat::begin(int step) {
	direction = step;
	elapsed = 0;
	due = 0.4f;
}

int ScrollRepeat::advance(float dt) {
	if (!active()) return 0;
	elapsed += std::max(0.0f, dt);
	int steps = 0;
	while (elapsed >= due) {
		++steps;
		due += 0.18f + (0.055f - 0.18f) * std::clamp((elapsed - 0.4f) / 1.6f, 0.0f, 1.0f);
		if (steps >= 32) {
			due = elapsed + 0.055f;
			break;
		}
	}
	return steps * direction;
}

void RowGlide::press(int direction) {
	hold = direction < 0 ? -1 : 1;
	// The original queues the first cell on the first update after the press; here at the press, so a click released
	// before the next frame still moves one cell.
	pending += float(hold);
	held = 0.001f;
}

void RowGlide::release() {
	// 0x620fd0: the whole queued cells are dropped; the row stops at the next whole cell at least half a cell ahead.
	if (pending < 0) {
		pending -= std::trunc(pending);
		if (pending > -0.5f) pending -= 1;
	} else if (pending > 0) {
		pending -= std::trunc(pending);
		if (pending < 0.5f) pending += 1;
	}
	hold = 0;
	held = 0;
}

void RowGlide::nudge(int direction) {
	if (direction != 0) pending += direction < 0 ? -1.0f : 1.0f;
}

void RowGlide::jump(int first) {
	pos = float(std::max(0, first));
	pending = speed = held = 0;
	hold = 0;
}

void RowGlide::tick(float dt, int last) {
	if (dt <= 0) return;
	if (hold != 0) {
		int n = 0;
		if (held == 0) {
			n = 1;
			held = 0.001f;
		} else {
			held += dt;
			while (held > 0.1f) {
				held -= 0.1f;
				++n;
			}
		}
		pending += float(hold * n);
	}
	if (pending != 0) {
		if (std::fabs(pending) > 0.5f) {
			if (pending > 0) {
				speed = std::min(speed + 15 * dt, 7.0f);
				speed = (std::min(speed, (pending - 0.5f) / dt) + speed) * 0.5f;
			} else {
				speed = std::max(speed - 15 * dt, -7.0f);
				speed = (std::max(speed, (pending + 0.5f) / dt) + speed) * 0.5f;
			}
		} else {
			speed = (pending > 0 ? 1.0f : -1.0f) * std::sqrt(std::fabs(pending) * 0.5f) / 0.25f;
		}
		float step = speed * dt;
		if (std::fabs(pending) < std::fabs(step)) step = pending;
		pos += step;
		pending -= step;
		const float whole = std::trunc(pos), f = pos - whole;
		if (f < 0.01f && std::fabs(pending) < 0.02f) {
			pos = whole;
			pending = 0;
		} else if (f > 0.99f && std::fabs(pending) < 0.02f) {
			pos = whole + 1;
			pending = 0;
		}
	}
	if (pending == 0) speed = 0;
	if (pos > float(std::max(0, last))) {
		pos = float(std::max(0, last));
		pending = speed = 0;
	}
	if (pos < 0) {
		pos = 0;
		pending = speed = 0;
	}
}

int stackCount(bool whole, bool toPile, int have, size_t bothPiles) {
	if (have <= 0) return 0;
	if (!toPile) return whole ? have : 1;
	const int room = shops::MaxTradeItems - int(std::min(bothPiles, size_t(shops::MaxTradeItems)));
	return std::max(0, std::min(whole ? have : 1, room));
}

bool TransferHold::step(float dt) {
	if (!on) return false;
	t += dt;
	if (t < 0) return false;
	t = -TransferInterval;
	return true;
}

int rowArrowAt(float x, float y, float y0) {
	if (hud::Rect{30, y0 + 35, 32, 30}.contains(x, y)) return -1;
	if (hud::Rect{738, y0 + 35, 32, 30}.contains(x, y)) return 1;
	return 0;
}

int tipAt(const std::vector<std::string>& shown, float x, float y) {
	const std::string side = sideAt(shown, x, y);
	if (!side.empty())
		for (const SideButton& b : sideButtons())
			if (b.id == side) return b.tip;
	if (rowArrowAt(x, y)) return RowArrowTip;
	const int f = filterAt(x, y);
	return f >= 0 ? BagFilterTip + f : 0;
}

std::string cellTip(const std::string& title, int count) {
	return count > 1 ? title + " x" + std::to_string(count) : title;
}

bool goodsPasses(const Database& db, const std::string& id, int f, bool spellShop) {
	const std::string filter = f >= 0 && f < 6 ? (spellShop ? SpellGoodsFilters[f] : ItemGoodsFilters[f]) : "all";
	const std::string l = lower(id);
	const std::string k = bagKind(db, l);
	if (filter == "bp_weapon" || filter == "bp_light" || filter == "bp_heavy" || filter == "potions") {
		if (k != "blueprint") return filter == "potions" && k == "quick";
		const std::string base = gear::itemId(l.substr(3)).first;
		std::string table;
		const DbRow* row = nullptr;
		for (const char* t : {"weapons", "armors", "quick_items", "quest_items", "loot_items"})
			if ((row = db.find(t, base))) {
				table = t;
				break;
			}
		const std::string type = row ? lower(Database::text(*row, "type")) : std::string();
		const bool heavy = play::upperArmorType(type);
		if (filter == "bp_weapon") return table == "weapons";
		if (filter == "bp_light") return table == "armors" && !heavy;
		if (filter == "bp_heavy") return table == "armors" && heavy;
		return table == "quick_items";
	}
	if (filter == "materials") return k == "material";
	if (filter == "ready") return k == "weapon" || k == "armor" || k == "quick" || l.rfind("spell:", 0) == 0;
	if (filter == "elemental" || filter == "sense" || filter == "astral") {
		if (l.rfind("keystone:", 0) != 0) return false;
		return spells::school(spells::parse(db, l.substr(9)).subtype) == filter;
	}
	if (filter == "rune_basic" || filter == "rune_special") {
		if (k != "rune") return false;
		const DbRow* row = spells::modRow(db, l.substr(5));
		const bool special = row && int(Database::number(*row, "type", 0)) == 6;
		return special == (filter == "rune_special");
	}
	if (filter == "ready_spell") return l.rfind("spell:", 0) == 0;
	return true;
}

std::vector<Region> goodsRow(int scroll, int count, bool spellShop) {
	std::vector<Region> out;
	for (int i = 0; i < BagCells; ++i) out.push_back({"inventory02", {50 + float(i) * 100, 0, 100, 100}, {14, 14, 100, 100}});
	out.push_back({"inventory02", {0, 0, 50, 100}, rowEnd(scroll, count, false)});
	out.push_back({"inventory02", {750, 0, 50, 100}, rowEnd(scroll, count, true)});
	for (int i = 0; i < 6; ++i) {
		hud::Rect uv = FilterUV[i];
		uv.x += spellShop ? 84 : 0;
		out.push_back({"inventory02", FilterRects[i], uv});
	}
	return out;
}

std::vector<Region> swapRow() {
	std::vector<Region> out;
	for (int i = 0; i < BagCells; ++i) out.push_back({"inventorym01", {50 + float(i) * 100, 0, 100, 100}, {14, 14, 100, 100}});
	out.push_back({"inventorym01", {0, 0, 50, 100}, rowEnd(0, 0, false)});
	out.push_back({"inventorym01", {750, 0, 50, 100}, rowEnd(0, 0, true)});
	return out;
}

std::vector<std::string> swapSides() { return {"accept", "cancel", "exit"}; }

int swapTip(const std::string& side) { return side == "accept" ? 41000 : side == "cancel" ? 41001 : side == "exit" ? 41003 : 0; }

hud::Rect repairRect(int i) { return {200 + float(i % 4) * 100, 100 + float(i / 4) * 100, 100, 100}; }

bool repairPileAccepts(const std::string& id, size_t pile) { return wearOf(id) > 0.0f && pile < size_t(RepairCells); }

TradeDeal repairDeal(bool all, const std::vector<int>& prices) {
	TradeDeal d;
	if (prices.empty()) return d;
	d.label = all ? "camp_repair_all" : "camp_item_repair";
	d.can = true;
	d.cancel = !all;
	for (int p : prices) d.total += p;
	return d;
}

void capDeal(TradeDeal& d, int money) {
	if (d.total > money) d.can = false;
}

hud::Rect constrReadyRect() { return {200, 250, 100, 100}; }
hud::Rect constrPreviewRect() { return {202, 120, 96, 110}; }
hud::Rect constrBpRect() { return {300, 200, 100, 100}; }
hud::Rect constrSpellRect() { return {300, 300, 100, 100}; }
hud::Rect constrMatRect(int i) { return {400 + float(i / 4) * 100, 100 + float(i % 4) * 100, 100, 100}; }

std::vector<Region> constrCentre(const std::string& base) {
	std::vector<Region> out;
	for (int q = 0; q < 4; ++q)
		out.push_back({base + std::to_string(q + 1), {200 + float(q % 2) * 200, 100 + float(q / 2) * 200, 200, 200}, {28, 28, 200, 200}});
	return out;
}

bool spellFits(const Database& db, const ConstrPile& c, const std::string& spell) {
	if (c.bp.empty() || c.mat.empty() || !c.spell.empty() || !c.ready.empty()) return false;
	const std::string code = lower(spell).rfind("spell:", 0) == 0 ? spell.substr(6) : spell;
	return shops::canEnchant(db, c.bp.substr(3) + "." + c.mat, code);
}

bool constrTake(const Database& db, ConstrPile& c, const std::string& id, bool fromBag) {
	const ConstrPile before = c;
	const std::string k = bagKind(db, id);
	if (k == "blueprint") {
		c.ready.clear();
		c.bp = id;
		if (!c.mat.empty() && !shops::materialFits(db, c.bp, c.mat)) {
			c.mat.clear();
			c.preferShopMaterials = false;
		}
	} else if (k == "material") {
		// The original takes a material only for a piled blueprint it fits (GitHub #131, case 5).
		const std::string m = lower(id).substr(9);
		if (!c.bp.empty() && shops::materialFits(db, c.bp, m)) {
			c.ready.clear();
			c.mat = m;
			c.preferShopMaterials = !fromBag;
		}
	} else if (lower(id).rfind("spell:", 0) == 0 && spellFits(db, c, id)) {
		c.spell = id;
	} else if (shops::canDeconstruct(db, id)) {
		// GitHub #324 item 5: a trader's item too, bought and taken apart in one deal (before: the bag's only).
		c = ConstrPile{};
		c.ready = id;
		c.readyFromShop = !fromBag;
	}
	return !(c == before);
}

void constrDrop(ConstrPile& c, const std::string& cell) {
	if (cell == "cready") {
		// GitHub #131 case 4: the preview is built by its click (constrReadyBuilds), not undone; before, the
		// click cleared the material.
		c.ready.clear();
	} else if (cell == "cbp") {
		c.bp.clear();
		c.ready.clear();
	} else if (cell == "cmat") {
		c.mat.clear();
		c.preferShopMaterials = false;
		c.ready.clear();
	} else if (cell == "cspell") {
		c.spell.clear();
	}
}

bool constrReadyBuilds(const ConstrPile& c) { return c.ready.empty() && !c.bp.empty() && !c.mat.empty(); }

ConstrPile constrAfterDeal(const Database& db, bool deconstructed, const std::vector<std::string>& made) {
	ConstrPile c;
	if (!deconstructed) {
		if (!made.empty() && shops::canDeconstruct(db, made.front())) c.ready = made.front();
		return c;
	}
	for (const std::string& piece : made) {
		const std::string id = lower(piece);
		if (id.rfind("spell:", 0) == 0) c.spell = id;
		else if (id.rfind("material.", 0) == 0) c.mat = id.substr(9);
		else if (bagKind(db, id) == "blueprint") c.bp = id;
	}
	if (c.bp.empty() || (!c.mat.empty() && !shops::materialFits(db, c.bp, c.mat))) c.mat.clear();
	if (!c.spell.empty() && !shops::canEnchant(db, c.bp.empty() || c.mat.empty() ? std::string() : c.bp.substr(3) + "." + c.mat, c.spell.substr(6))) c.spell.clear();
	return c;
}

void constrKeepHeld(ConstrPile& c, const HeldCount& held) {
	auto anywhere = [&held](const std::string& id) { return held(id, "bag") + held(id, "shop"); };
	if (!c.ready.empty() && held(c.ready, c.readyFromShop ? "shop" : "bag") < 1) c = ConstrPile{};
	if (!c.bp.empty() && anywhere(c.bp) < 1) {
		c.bp.clear();
		c.mat.clear();
		c.spell.clear();
		c.preferShopMaterials = false;
	}
	if (!c.mat.empty() && anywhere("material." + c.mat) < 1) {
		c.mat.clear();
		c.preferShopMaterials = false;
		c.spell.clear();
	}
	if (!c.spell.empty() && anywhere(c.spell) < 1) c.spell.clear();
}

ConstrView constrView(const Database& db, const ConstrPile& c, int held) {
	ConstrView v;
	if (!c.ready.empty()) {
		v.result = c.ready;
		return v;
	}
	v.result = constrReadyBuilds(c) ? c.bp.substr(3) + "." + c.mat : std::string();
	const std::string code = lower(c.spell).rfind("spell:", 0) == 0 ? c.spell.substr(6) : c.spell;
	if (!code.empty() && shops::canEnchant(db, v.result, code)) v.result += "|" + code;
	v.bp = c.bp;
	v.spell = c.spell;
	v.matUnit = c.mat.empty() ? std::string() : "material." + c.mat;
	// GitHub #326: a blueprint with no material yet fills no cell (before: its component count, so the needed
	// cells were drawn after them, over the cells the blueprint does not use).
	v.mats = c.mat.empty() ? 0 : (!c.bp.empty() ? shops::components(db, c.bp) : 1);
	if (held >= 0 && !c.bp.empty()) v.mats = std::min(v.mats, c.mat.empty() ? 0 : held);
	if (!c.bp.empty()) v.needed = std::max(0, std::min(shops::components(db, c.bp), ConstrMatCells) - (c.mat.empty() ? 0 : v.mats));
	return v;
}

TradeDeal constrDeal(const Database& db, const ConstrPile& c, int cost, bool stocked) {
	TradeDeal d;
	d.cancel = !c.empty();
	if (!c.ready.empty()) {
		d.label = "camp_item_deconstr";
		d.can = true;
		d.total = cost;
	} else if (!c.bp.empty() && !c.mat.empty()) {
		d.label = "camp_item_constr";
		const std::string code = lower(c.spell).rfind("spell:", 0) == 0 ? c.spell.substr(6) : c.spell;
		d.can = stocked && (code.empty() || shops::canEnchant(db, c.bp.substr(3) + "." + c.mat, code));
		d.total = cost;
	}
	return d;
}

bool constrAccepts(const Database& db, const ConstrPile& c, const std::string& id, bool goods) {
	if (!goods) return false;
	if (lower(id).rfind("spell:", 0) == 0) return spellFits(db, c, id);
	const std::string k = bagKind(db, id);
	const bool empty = c.bp.empty() && c.mat.empty() && c.ready.empty();
	if (k == "blueprint" || shops::canDeconstruct(db, id)) return empty;
	if (k == "material") return !c.bp.empty() && c.mat.empty() && shops::materialFits(db, c.bp, lower(id).substr(9));
	return false;
}

ConstrCell constrCellState(const ConstrView& v, int i) {
	if (i < 0 || i >= ConstrMatCells) return ConstrCell::Plain;
	if (i < v.mats) return ConstrCell::Filled;
	if (v.bp.empty()) return ConstrCell::Plain;
	return i < v.mats + v.needed ? ConstrCell::Needed : ConstrCell::Unused;
}

ConstrPulse constrPulse(double t) {
	ConstrPulse c;
	c.p = float((std::cos(std::fmod(t, 2.0 * 3.14159265358979323846 / 5.0) * 5.0) + 1.0) * 0.5);
	c.alpha = (130.0f * (1.0f - c.p) + 240.0f * c.p) / 255.0f;
	return c;
}

bool constrMaterialRefused(const Database& db, const ConstrPile& c, const std::string& id) {
	// Every material is red until a blueprint is piled, then those it is not made of (GitHub #131 case 5, #125).
	return bagKind(db, id) == "material" && (c.bp.empty() || !shops::materialFits(db, c.bp, lower(id).substr(9)));
}

bool constrRefused(const Database& db, const ConstrPile& c, const std::string& id) {
	if (lower(id).rfind("spell:", 0) == 0) return !spellFits(db, c, id);
	return constrMaterialRefused(db, c, id);
}

bool constrGoodsPasses(const Database& db, const std::string& id) {
	const std::string k = bagKind(db, id);
	return (k == "weapon" || k == "armor") && shops::canDeconstruct(db, id);
}

bool constrPasses(const Database& db, const std::string& id) {
	const std::string k = bagKind(db, id);
	return k == "blueprint" || k == "material" || shops::canDeconstruct(db, id) || lower(id).rfind("spell:", 0) == 0;
}

int constrBagLeft(const Database& db, const ConstrPile& c, const std::string& id, int inBag, int inShop) {
	if (lower(id).rfind("spell:", 0) == 0) return id == c.spell ? 0 : 1;
	int used = (id == c.ready && !c.readyFromShop) || id == c.bp ? 1 : 0;
	if (!c.mat.empty() && id == "material." + c.mat && !c.bp.empty()) {
		used = shops::components(db, c.bp) - constrGoodsUsed(db, c, id, inBag, inShop);
	}
	return inBag - used;
}

int constrGoodsUsed(const Database& db, const ConstrPile& c, const std::string& id, int inBag, int inShop) {
	if (c.readyFromShop && id == c.ready) return 1;
	if (c.bp.empty()) return 0;
	int used = id == c.bp && inBag == 0 ? 1 : 0;
	if (!c.mat.empty() && id == "material." + c.mat) {
		used = shops::constructMaterialPurchase(shops::components(db, c.bp), inBag, inShop, c.preferShopMaterials);
	}
	return used;
}

hud::Rect spellReadyRect() { return {200, 250, 100, 100}; }
hud::Rect spellKeyRect() { return {300, 250, 100, 100}; }
hud::Rect limitRect(bool stamina) { return {200, stamina ? 470.0f : 450.0f, 200, 20}; }
std::vector<Region> spellCentre() { return constrCentre("constrspell"); }

std::string SpellPile::item() const { return spell.empty() ? std::string() : (ready ? "spell:" : "keystone:") + spell; }

std::string SpellPile::preview(const Database& db) const {
	std::string sp = spell;
	for (const std::string& r : runes) sp = spells::withMod(db, sp, r.substr(5));
	return sp;
}

bool spellAccepts(const Database& db, const SpellPile& s, const std::string& id, const spells::Limits& party) {
	const std::string l = lower(id);
	const bool container = l.rfind("spell:", 0) == 0, keystone = l.rfind("keystone:", 0) == 0;
	if (container || keystone) {
		if (!s.spell.empty()) return false;
		if (container) return true;
		const std::string sp = l.substr(9);
		if (!spells::modsOf(sp).empty()) return false;
		const spells::Sums need = spells::constrSums(db, sp, {});
		return int(need.mana) <= party.stamina && int(need.complex) <= party.know;
	}
	if (l.rfind("rune:", 0) != 0 || s.spell.empty() || s.ready) return false;
	if (!spells::constrRuneFits(db, s.spell, int(s.runes.size()), l.substr(5))) return false;
	std::vector<std::string> runes = s.runes;
	runes.push_back(l);
	const spells::Sums need = spells::constrSums(db, s.spell, runes);
	return int(need.complex) <= party.know && int(need.mana) <= party.stamina;
}

bool spellTake(const Database& db, SpellPile& s, const std::string& id, const std::string& from, const spells::Limits& party) {
	if (!spellAccepts(db, s, id, party)) return false;
	const std::string l = lower(id);
	if (l.rfind("spell:", 0) == 0 || l.rfind("keystone:", 0) == 0) {
		s.ready = l.rfind("spell:", 0) == 0;
		s.spell = l.substr(s.ready ? 6 : 9);
		s.from = from;
	} else {
		s.runes.push_back(l);
		s.runeFrom.push_back(from);
	}
	return true;
}

void spellDrop(SpellPile& s, const std::string& cell, const std::string& id) {
	if (cell == "srune") {
		for (size_t i = s.runes.size(); i-- > 0;) {
			if (s.runes[i] != id) continue;
			s.runes.erase(s.runes.begin() + std::ptrdiff_t(i));
			s.runeFrom.erase(s.runeFrom.begin() + std::ptrdiff_t(i));
			break;
		}
	} else if (cell == "sready" || cell == "skey") {
		s = SpellPile{};
	}
}

void spellKeepHeld(SpellPile& s, const HeldCount& held) {
	if (s.spell.empty()) return;
	if (held(s.item(), s.from) < 1) {
		s = SpellPile{};
		return;
	}
	std::vector<std::string> runes, from;
	for (size_t i = 0; i < s.runes.size(); ++i) {
		int used = 0;
		for (size_t k = 0; k < runes.size(); ++k) used += runes[k] == s.runes[i] && from[k] == s.runeFrom[i] ? 1 : 0;
		if (used < held(s.runes[i], s.runeFrom[i])) {
			runes.push_back(s.runes[i]);
			from.push_back(s.runeFrom[i]);
		}
	}
	s.runes = runes;
	s.runeFrom = from;
}

int spellUsed(const SpellPile& s, const std::string& id, const std::string& from) {
	int n = !s.spell.empty() && s.item() == id && s.from == from ? 1 : 0;
	for (size_t i = 0; i < s.runes.size(); ++i)
		if (s.runes[i] == id && s.runeFrom[i] == from) ++n;
	return n;
}

int spellBagLeft(const SpellPile& s, const std::string& id, int inBag, bool known) {
	if (lower(id).rfind("spell:", 0) == 0) return inBag + (known ? 1 : 0) - spellUsed(s, id, "bag") - spellUsed(s, id, "known");
	return inBag - spellUsed(s, id, "bag");
}

TradeDeal spellDeal(const Database& db, const SpellPile& s, const shops::Coef& rates, const spells::Limits& party, bool ok) {
	TradeDeal d;
	if (s.spell.empty()) return d;
	d.cancel = true;
	int total = 0;
	if (s.from == "shop") total += shops::dealPrice(db, s.item(), shops::SpellBuy, rates);
	for (size_t i = 0; i < s.runes.size(); ++i)
		if (s.runeFrom[i] == "shop") total += shops::dealPrice(db, s.runes[i], shops::SpellBuy, rates);
	if (s.ready) {
		d.label = "camp_spell_deconstr";
		d.total = total + shops::dealPrice(db, s.item(), shops::SpellDeconstr, rates);
		d.can = ok;
		return d;
	}
	const std::string built = s.preview(db);
	if (!spells::constrBuildable(db, party, built)) return d;
	d.label = "camp_spell_constr";
	d.total = total + shops::dealPrice(db, "spell:" + built, shops::SpellConstr, rates);
	d.can = ok;
	return d;
}

bool spellStocked(const SpellPile& s, const std::function<int(const std::string&)>& bagLeft,
	const std::function<int(const std::string&)>& shopLeft) {
	if (s.spell.empty()) return false;
	auto there = [&](const std::string& id, const std::string& from) { return (from == "shop" ? shopLeft(id) : bagLeft(id)) >= 0; };
	if (!there(s.item(), s.from)) return false;
	for (size_t i = 0; i < s.runes.size(); ++i)
		if (i >= s.runeFrom.size() || !there(s.runes[i], s.runeFrom[i])) return false;
	return true;
}

spells::Sums spellNeeds(const Database& db, const SpellPile& s) {
	spells::Sums need = spells::constrSums(db, s.spell, s.runes);
	need.mana = std::max(need.mana, spells::constrSums(db, s.spell, {}).mana);
	return need;
}

std::string spellResult(const Database& db, const SpellPile& s) { return s.spell.empty() ? std::string() : "spell:" + s.preview(db); }

bool groupOffered(bool sells, float offVar, float onVar) {
	if (std::fabs(offVar - 1.0f) < 1e-5f) sells = false;
	if (std::fabs(onVar - 1.0f) < 1e-5f) sells = true;
	return sells;
}

std::vector<Region> tradeCentre(const std::string& base) {
	std::vector<Region> out;
	for (int yi = 0; yi < 4; ++yi)
		for (int xi = 0; xi < 4; ++xi)
			out.push_back({base + std::to_string((xi < 2 ? 1 : 2) + (yi < 2 ? 0 : 2)), {200 + float(xi) * 100, 100 + float(yi) * 100, 100, 100},
				{xi % 2 == 0 ? 28.0f : 128.0f, yi % 2 == 0 ? 28.0f : 128.0f, 100, 100}});
	return out;
}

std::vector<Region> centre(const std::string& mode) {
	if (mode == "swap") {
		std::vector<Region> out = swapRow();
		for (const Region& r : tradeCentre("trade")) out.push_back(r);
		return out;
	}
	if (mode == "itemtrade" || mode == "spelltrade") return tradeCentre("trade");
	if (mode == "repair") return tradeCentre("repair");
	if (mode == "itemconstr") return constrCentre();
	if (mode == "spellconstr") return spellCentre();
	return mode == "spells" ? skillsTop() : dressing();
}

hud::Rect pileRect(bool sell, int i) { return {200 + float(i % 4) * 100, (sell ? 300 : 100) + float(i / 4) * 100, 100, 100}; }

std::vector<std::string> traderSides(const std::string& mode, bool items, bool spells, bool noconstr, bool pendingTraining) {
	std::vector<std::string> out;
	for (const SideButton& b : sideButtons()) {
		if (b.id == "exit" || b.id == "weapons" || b.id == "spells") out.push_back(b.id);
		else if ((b.id == "itemtrade" || b.id == "repair") && items) out.push_back(b.id);
		else if (b.id == "itemconstr" && items && !noconstr) out.push_back(b.id);
		else if (b.id == "spellconstr" && spells && !noconstr) out.push_back(b.id);
		else if (b.id == "spelltrade" && spells) out.push_back(b.id);
		// The skills screen trains at once (no deal); the dressing screen's
		// deal is "repair all" with an item trader.
		else if ((b.id == "accept" || b.id == "cancel") && (mode != "spells" || pendingTraining) && (mode != "weapons" || (items && !noconstr))) out.push_back(b.id);
	}
	return out;
}

std::string firstMode(bool items, bool spells) { return items ? "itemtrade" : spells ? "spelltrade" : "weapons"; }

int tradeBagFilter(const std::string& mode) {
	return mode == "spelltrade" || mode == "spells" || mode == "itemconstr" || mode == "spellconstr" ? 0 : mode == "repair" ? 2 : AllFilter;
}

bool tradeAccepts(const std::string& mode, const std::string& kind) {
	const bool spellish = kind == "spell" || kind == "keystone" || kind == "rune";
	if (mode == "spelltrade") return spellish;
	if (mode == "itemtrade") return !spellish && kind != "quest";
	return false;
}

int goodsHelp(bool spells) { return spells ? 24 : 23; }

int pileHelp(bool sell, bool spells) { return sell ? (spells ? 18 : 12) : (spells ? 17 : 11); }

int modeHelp(const std::string& mode) {
	return mode == "itemtrade" ? 100 : mode == "spelltrade" ? 101 : mode == "itemconstr" ? 102 : mode == "spellconstr" ? 103 : mode == "repair" ? 104 : -1;
}

std::vector<std::string> unique(const std::vector<std::string>& pile) {
	std::vector<std::string> out;
	for (const std::string& s : pile)
		if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
	return out;
}

bool pileAccepts(const std::vector<std::string>& pile, size_t bothPiles, const std::string& id) {
	return bothPiles < 4096 && (std::find(pile.begin(), pile.end(), id) != pile.end() || unique(pile).size() < size_t(PileCells));
}

TradeDeal tradeDeal(const std::string& mode, const std::vector<int>& buyPrices, const std::vector<int>& sellPrices) {
	TradeDeal d;
	if ((mode != "itemtrade" && mode != "spelltrade") || (buyPrices.empty() && sellPrices.empty())) return d;
	d.label = mode == "itemtrade" ? "camp_item_trade" : "camp_spell_trade";
	d.can = d.cancel = true;
	for (int p : buyPrices) d.total += p;
	for (int p : sellPrices) d.total -= p;
	return d;
}

TradeDeal trainingDeal(int cost, bool pending) {
	TradeDeal d;
	d.label = "camp_level_up";
	d.total = pending ? cost : 0;
	d.can = d.cancel = pending;
	return d;
}

std::string dealAmount(int total) {
	if (total == 0) return "0";
	char b[24];
	std::snprintf(b, sizeof b, "%+d", -total);
	return b;
}

int receivedFilter(int filter, const std::string& kind, const std::string& id, bool switchFilters) {
	return receivedFilter(filter, [&](int f) { return passes(kind, id, f); }, switchFilters);
}

int receivedFilter(int filter, const std::function<bool(int)>& shows, bool switchFilters) {
	if (filter == AllFilter || !switchFilters || shows(filter)) return filter;
	for (int f = 0; f < 6; ++f)
		if (f != AllFilter && shows(f)) return f;
	return filter;
}

int scrollTo(int index, int scroll) {
	if (index < 0) return scroll;
	if (index - (BagCells - 1) > scroll) return index - (BagCells - 1);
	return index < scroll ? index : scroll;
}

std::vector<Region> bagRow(int scroll, int count) {
	std::vector<Region> out;
	for (int i = 0; i < BagCells; ++i) out.push_back({"inventory01", bagRect(i), {14, 14, 100, 100}});
	out.push_back({"inventory01", {0, 500, 50, 100}, rowEnd(scroll, count, false)});
	out.push_back({"inventory01", {750, 500, 50, 100}, rowEnd(scroll, count, true)});
	for (int i = 0; i < 6; ++i) {
		hud::Rect uv = FilterUV[i];
		uv.x += 168;  // the bag's icons
		out.push_back({"inventory01", {FilterRects[i].x, FilterRects[i].y + 500, FilterRects[i].w, FilterRects[i].h}, uv});
	}
	return out;
}

Region filledInset(int cell) {
	const hud::Rect r = bagRect(cell);
	return {"campslots", {r.x + 15, r.y + 15, 70, 70}, {157, 157, 70, 70}};
}

const std::vector<SideButton>& sideButtons() {
	static const std::vector<SideButton> Buttons = {
		{"weapons", {620, 430, 40, 30}, {2, 193, 40, 30}, 20100},
		{"spells", {620, 460, 40, 30}, {2, 224, 40, 30}, 20101},
		{"itemtrade", {660, 430, 40, 30}, {43, 193, 40, 30}, 20102},
		{"itemconstr", {700, 430, 40, 30}, {84, 193, 40, 30}, 20103},
		{"repair", {740, 430, 40, 30}, {125, 193, 40, 30}, 20104},
		{"spelltrade", {660, 460, 40, 30}, {43, 224, 40, 30}, 20105},
		{"spellconstr", {700, 460, 40, 30}, {84, 224, 40, 30}, 20106},
		{"exit", {740, 460, 40, 30}, {125, 224, 40, 30}, 20107},
		{"accept", {12, 450, 40, 40}, {165, 172, 40, 40}, 20200},
		{"cancel", {148, 450, 40, 40}, {165, 214, 40, 40}, 20201},
	};
	return Buttons;
}

std::vector<std::string> dressingSides() { return {"weapons", "spells", "exit"}; }

std::string sideAt(const std::vector<std::string>& shown, float x, float y) {
	for (const SideButton& b : sideButtons())
		for (const std::string& s : shown)
			if (s == b.id && b.dest.contains(x, y)) return b.id;
	return {};
}

hud::ItemPlace slotPlace(const hud::Rect& slot, bool armour, const talk::Frame& frame, bool fit, const std::string& kind) {
	hud::ItemPlace p;
	p.sx = slot.x + slot.w * 0.5f;
	p.sy = slot.y + slot.h * 0.5f;
	p.depth = 400.0f / ItemViewK / 37.5f;
	const float extent = std::min(armour ? 70.0f : 240.0f, fit ? FitCell : 240.0f);
	p.fit = fit;
	if (kind == "weapon") p.spin = {0.70710678f, 0.70710678f, 0};
	else if (kind != "spell" && kind != "keystone" && kind != "rune" && kind != "blueprint") p.spin = {0, 1, 0};
	p.view = {p.sx - extent * 0.5f, p.sy - extent * 0.5f, extent, extent};
	p.pixels = {frame.x(p.view.x), frame.y(p.view.y), extent * frame.k, extent * frame.k};
	p.turn = campTurn(kind);
	return p;
}

hud::Quat campTurn(const std::string& kind) {
	const bool piece = kind == "spell" || kind == "keystone" || kind == "rune";
	return piece ? hud::quatAxis(0, 0, 1, 3.14159265f) : hud::quatAxis(1, 0, 0, 3.14159265f);
}

int pulseIndex(const std::string& kind, bool enchanted, int subtypeId) {
	return (kind == "weapon" || kind == "armor") && enchanted && subtypeId >= 0 && subtypeId < 8 ? subtypeId : -1;
}

int itemPulse(const Database& db, const std::string& id) {
	const std::string spell = shops::spellOf(id);
	if (spell.empty()) return -1;
	const spells::Spell p = spells::parse(db, spell);
	return pulseIndex(shops::kind(db, id), true, p.proto ? int(Database::number(*p.proto, "subtype_id", 8)) : 8);
}

float pulseStep(float phase, float dt) { return std::fmod(phase + dt * 5.0f, 6.28318531f); }

Color pulseColor(int index, float phase) {
	static const float Pulse[8][3] = {{1, 0, 0}, {0, 1, 1}, {0, 1, 0}, {1, 1, 0}, {1, 1, 0}, {1, 0, 1}, {1, 0, 1}, {0, 0, 1}};
	if (index < 0 || index >= 8) return {0, 0, 0, 0};
	const float v = (std::sin(phase) + 1.0f) * 0.15f * 255.0f;
	auto c = [v](float k) { return float(int(k * v)) / 255.0f; };
	return {c(Pulse[index][0]), c(Pulse[index][1]), c(Pulse[index][2]), 0};
}

bool infoPlace(const FigModel* model, float x0, const talk::Frame& frame, const std::string& kind, hud::ItemPlace& out) {
	if (!model || model->parts.size() != 1 || !model->parts[0].hasFig) return false;
	const Fig& f = model->parts[0].fig;
	const size_t n = size_t(f.n);
	if (n == 0 || f.data.size() < 40 + n * 40) return false;
	const float cx = f32(f.data, 40), cy = f32(f.data, 44);
	const float extent = std::max(f32(f.data, 40 + n * 24), f32(f.data, 44 + n * 24));
	if (!(extent > 0)) return false;
	constexpr float Width = 120, Depth = 3;
	const float scale = Width * ItemViewK * Depth * 0.00125f / extent;
	out = hud::ItemPlace();
	out.sx = x0 + 100 - cx * Width * 0.5f;
	out.sy = 300 + cy * Width * 0.5f;
	out.depth = Depth / scale;
	out.view = {x0 + InfoModelRect.x, InfoModelRect.y, InfoModelRect.w, InfoModelRect.h};
	out.pixels = {frame.x(out.view.x), frame.y(out.view.y), out.view.w * frame.k, out.view.h * frame.k};
	out.turn = campTurn(kind);
	return true;
}

hud::CamPoint dollPoint(float px) {
	return hud::interfacePoint(px, DollY, DollDepth);
}

hud::Quat dollTurn(float angle) {
	return hud::quatMul(hud::quatAxis(0, 1, 0, angle), hud::quatAxis(1, 0, 0, 3.14159265f * 0.5f));
}

int turnAt(float x, float y) {
	for (int i = 0; i < 2; ++i) {
		if (TurnRects[i].contains(x, y)) return i == 0 ? 1 : -1;
	}
	return 0;
}

float turned(float angle, int dir, float dt) {
	return std::fmod(angle + float(dir) * TurnSpeed * dt, 6.28318531f);
}

std::vector<Region> heroPlate(bool canStep) {
	std::vector<Region> out = {{"campinfo", {14, 110, 86, 50}, {231, 76, -86, 60}}, {"campinfo", {100, 110, 86, 50}, {145, 76, 86, 60}}};
	if (canStep) {
		out.push_back({"campinfo", {176, 125, 16, 20}, {2, 129, 16, 20}});
		out.push_back({"campinfo", {8, 125, 16, 20}, {18, 129, -16, 20}});
	}
	return out;
}

int heroStepAt(float x, float y) {
	return HeroStepRects[0].contains(x, y) ? -1 : HeroStepRects[1].contains(x, y) ? 1 : 0;
}

float partArmour(const std::array<float, 7>& natural, const std::vector<std::array<float, 7>>& layers) {
	// part_armor sums the layers per type; _hero_rows keeps the best of the
	// first six types (natural + worn).
	float best = 0;
	for (int t = 0; t < 6; ++t) best = std::max(best, partArmourOf(natural, layers, t));
	return best;
}

float partArmourOf(const std::array<float, 7>& natural, const std::vector<std::array<float, 7>>& layers, int type) {
	if (type < 0 || type >= 7) return 0;
	float v = natural[size_t(type)];
	for (const std::array<float, 7>& l : layers) v += l[size_t(type)];
	return v;
}

std::vector<HeroRow> heroRows(const HeroInfo& h, const std::function<std::string(const std::string&)>& str, const PerkText& perk) {
	char buf[64];
	std::vector<HeroRow> out;
	out.push_back({str("infoitem_25"), ""});
	// HL_PARTS: skull (head), arms, torso, legs; worn groups are head, torso, arms, legs.
	const std::pair<const char*, int> parts[4] = {{"hl_skull", 0}, {"hl_arms", 2}, {"hl_torso", 1}, {"hl_legs", 3}};
	for (const auto& [key, group] : parts) {
		std::snprintf(buf, sizeof buf, "%.1f", double(partArmour(h.armour, h.worn[size_t(group)])));
		HeroRow row{str(key), buf, false, str(key), str(std::string(key) + "_desc")};
		// The part's help lists its armour per damage type (GitHub #132), as the original's does.
		row.helpLines.push_back({str("infoitem_25"), ""});
		for (int t = 0; t < 6; ++t) {
			std::snprintf(buf, sizeof buf, "%.1f", double(partArmourOf(h.armour, h.worn[size_t(group)], t)));
			row.helpLines.push_back({"   " + str("damage_" + std::to_string(t)) + ":", buf});
		}
		out.push_back(std::move(row));
	}
	out.push_back({"", ""});
	if (h.armed) {
		out.push_back({str("infounit_14"), ""});
		out.push_back({"     " + str("infounit_3"), std::to_string(int(h.toHit)), false, str("attack"), str("attack_desc")});
		out.push_back({"     " + str("infounit_4"), std::to_string(int(h.parry)), false, str("defense"), str("defense_desc")});
		std::string type;
		for (int t = 0; t < 7; ++t) {
			if (h.damageTypes[size_t(t)] != 0) {
				type = str("damage_" + std::to_string(t));
				break;
			}
		}
		out.push_back({"     " + str("infounit_9") + " " + type, std::to_string(int(h.damageMin)) + "-" + std::to_string(int(h.damageMax)), false,
			str("camp_damage"), str("camp_damage_desc")});
		out.push_back({"", ""});
	} else {
		for (int i = 0; i < 4; ++i) out.push_back({"", ""});
	}
	const auto [encTitle, encText] = perk("encumbrance");
	out.push_back({encTitle, std::to_string(int(h.load)) + "/" + std::to_string(int(h.maxLoad)), false, encTitle, encText});
	out.push_back({"", h.load > h.maxLoad ? str("infounit_17") : "", true});
	// The magic heading's help ends with the knowledge rows of 0x5f1590 mode 6: "infoitem_40".."infoitem_44" (Fire,
	// Lightning, Acid, Sensory and Astral magic), each the truncated 0x527eb0 value (GitHub #135).
	std::string know;
	for (size_t k = 0; k < 5; ++k) {
		know += (k ? ", " : "") + str("infoitem_" + std::to_string(40 + k)) + " " + std::to_string(int(h.knowledge[k]));
	}
	out.push_back({str("magic_skills"), "", false, str("magic_skills"), str("magic_skills_desc") + "\n" + know});
	return out;
}

std::vector<HeroRow> attributeRows(const HeroInfo& h, const std::function<std::string(const std::string&)>& str, const PerkText& perk) {
	std::vector<HeroRow> out;
	auto row = [&](const char* code, float v) {
		const auto [title, text] = perk(code);
		out.push_back({title, std::to_string(int(v)), false, title, text});
	};
	// The info widget's attribute help (LiA game.exe 0x52c360, mode 0): two "%s %d" lines from "infoskill_N", then the
	// text (GitHub #371). Strength and Dexterity are the pools' own factors (0x4a6d20, 0x4a6d30: the attribute over HP /
	// MP Val 1), Intelligence the experience factor 1.04 ^ (Int - 25) and the spells' stamina price 25 / Int (0x4a6d40).
	auto effect = [&](size_t at, int label, double value, bool percent) {
		std::string name = str("infoskill_" + std::to_string(label));
		name = name.substr(0, name.find_first_of("\r\n"));
		if (!std::isfinite(value)) return;
		// Truncated like the original's, but 29 / 25 is 116 %, not the 115 its last bit makes of it.
		out[at].helpLines.push_back({name + " " + std::to_string(int(value * (percent ? 100.0 : 1.0) + 1e-3)) + (percent ? "%" : ""), ""});
	};
	row("strength", h.str);
	effect(0, 0, double(h.str) / double(play::tuning().hpVal[0]), true);
	effect(0, 1, double(h.maxLoad), false);
	row("dexterity", h.dex);
	effect(1, 2, double(h.dex) / double(play::tuning().mpVal[0]), true);
	effect(1, 3, double(h.actions), false);
	row("intelligence", h.intel);
	effect(2, 4, std::pow(1.04, double(h.intel) - 25.0), true);
	effect(2, 24, 25.0 / double(h.intel), true);
	out.push_back({"", ""});
	row("health", h.maxHp);
	row("mana", h.maxMana);
	row("actions", h.actions);
	row("experience", h.totalExperience);
	const auto [encTitle, encText] = perk("encumbrance");
	out.push_back({encTitle, std::to_string(int(h.load)) + "/" + std::to_string(int(h.maxLoad)), false, encTitle, encText});
	out.push_back({"", h.load > h.maxLoad ? str("infounit_17") : "", true});
	return out;
}

SkillsView skillsView(training::Perks& perks, const play::Training& t, float exp, bool atCamp, bool mine, int knownScroll, int availScroll,
		const std::array<float, 3>* attributes) {
	SkillsView v;
	static const float Ys[play::SkillCount] = {35, 50, 65, 95, 110, 125};
	for (int k = 0; k < play::SkillCount; ++k) {
		SkillLine l;
		l.kind = SkillLine::Skill;
		l.rect = {215, 100 + Ys[k], 165, 15};
		l.hit = {215, 100 + Ys[k], 175, 15};
		l.code = l.target = play::SkillList[k];
		l.level = t.skills[size_t(k)];
		l.cost = training::skillCost(t, k);
		l.plate = l.cost > 0;
		l.affordable = double(exp) >= double(l.cost);
		if (atCamp && l.plate && l.affordable) l.command = "train";
		l.removable = atCamp && l.level > 0;
		l.refund = training::rankValue(perks, t, false, l.code);
		l.minus = !l.plate && l.removable;
		v.lines.push_back(l);
	}
	// Known abilities: each family once, at its highest rank, in learning order.
	std::vector<std::string> fams;
	std::map<std::string, int> rank;
	for (const std::string& code : t.perks) {
		const std::string fam = training::family(code);
		const int n = code.size() > fam.size() ? std::atoi(code.c_str() + fam.size()) : 1;
		if (!rank.count(fam)) fams.push_back(fam);
		rank[fam] = std::max(rank[fam], n);
	}
	v.knownCount = int(fams.size());
	v.knownScroll = std::clamp(knownScroll, 0, std::max(0, v.knownCount - 10));
	float y = 330;
	for (int i = v.knownScroll; i < std::min(v.knownCount, v.knownScroll + 10); ++i, y += 15) {
		SkillLine l;
		l.kind = SkillLine::Known;
		l.rect = {215, y, 165, 15};
		l.hit = {215, y, 175, 15};
		l.level = rank[fams[size_t(i)]];
		l.code = fams[size_t(i)] + std::to_string(l.level);
		const std::string next = fams[size_t(i)] + std::to_string(l.level + 1);
		if (l.level < 3 && perks.row(next)) {
			l.plate = true;
			l.cost = perks.cost(t.perks, next);
			l.affordable = double(exp) >= double(l.cost);
			l.target = next;
			if (atCamp && l.affordable) l.command = "perk";
		}
		l.refund = training::rankValue(perks, t, true, l.code);
		l.removable = atCamp && l.refund > 0.0;
		l.minus = !l.plate && l.removable;
		v.lines.push_back(l);
	}
	// Available abilities: the families not begun (their first ranks).
	std::vector<std::string> avail;
	for (const std::string& code : perks.available(t, attributes))
		if (!code.empty() && code.back() == '1') avail.push_back(code);
	v.availCount = int(avail.size());
	v.availScroll = std::clamp(availScroll, 0, std::max(0, v.availCount - 23));
	y = 135;
	for (int i = v.availScroll; i < std::min(v.availCount, v.availScroll + 23); ++i, y += 15) {
		SkillLine l;
		l.kind = SkillLine::Available;
		l.rect = l.hit = {415, y, 165, 15};
		l.code = l.target = avail[size_t(i)];
		l.plate = true;
		l.cost = perks.cost(t.perks, l.code);
		l.affordable = double(exp) >= double(l.cost);
		if (mine && l.affordable) l.command = "perk";
		v.lines.push_back(l);
	}
	const hud::Rect up{130, 3, 20, 10}, down{130, 13, 20, -10};
	if (v.knownScroll > 0) v.arrows.push_back({{360, 320, 20, 10}, up, true, -1});
	if (v.knownScroll < v.knownCount - 10) v.arrows.push_back({{360, 480, 20, 10}, down, true, 1});
	if (v.availScroll > 0) v.arrows.push_back({{560, 125, 20, 10}, up, false, -1});
	if (v.availScroll < v.availCount - 23) v.arrows.push_back({{560, 480, 20, 10}, down, false, 1});
	return v;
}

int skillListAt(float x, float y) {
	if (hud::Rect{210, 320, 180, 170}.contains(x, y)) return 1;
	if (hud::Rect{410, 125, 180, 365}.contains(x, y)) return 2;
	return 0;
}

hud::Rect unlearnArea(const SkillLine& l) { return {350, l.rect.y, 40, 15}; }

RefundButton refundButton(training::Perks& p, const play::Training& t, float exp, const play::Training* baseline,
		bool mine, bool dead, bool atCamp) {
	RefundButton b;
	const bool any = training::refundReason(p, t, exp, baseline, true).empty() ||
		training::refundReason(p, t, exp, baseline, false).empty();
	b.enabled = mine && atCamp && !dead && any;
	b.help = training::refundReason(p, t, exp, baseline, true);
	if (any) {
		if (!mine)
			b.help = "You can only refund your own character's points.";
		else if (dead)
			b.help = "A dead character cannot refund points.";
		else if (!atCamp)
			b.help = "Points can be refunded in a village or camp.";
		else
			b.help = "Choose whether to restore starting skills or refund every skill and ability.";
	}
	return b;
}

std::vector<DialogRow> resetDialogRows(const std::string& partialReason, const std::string& fullReason) {
	std::vector<DialogRow> rows;
	rows.push_back({DialogRow::Title, "Reset skills"});
	rows.push_back({DialogRow::Note, "Base attributes, equipment and earned XP stay unchanged."});
	rows.push_back({DialogRow::Button, "Restore starting skills", 0, partialReason.empty()});
	rows.push_back({DialogRow::Label, "Keep the character's original skills and abilities. Refund points spent beyond those starting ranks."});
	if (!partialReason.empty()) rows.push_back({DialogRow::Note, partialReason});
	rows.push_back({DialogRow::Button, "Full reset", 1, fullReason.empty()});
	rows.push_back({DialogRow::Label, "Set every skill and ability to zero and refund all their points, including starting ranks and skill gifts."});
	if (!fullReason.empty()) rows.push_back({DialogRow::Note, fullReason});
	rows.push_back({DialogRow::Button, "Cancel", 2});
	return rows;
}

int resetDialogFocus(const std::vector<DialogRow>& rows) {
	for (int action : {0, 1})
		for (size_t i = 0; i < rows.size(); ++i)
			if (rows[i].kind == DialogRow::Button && rows[i].action == action && rows[i].enabled) return int(i);
	// Both choices disabled: the full reset's button keeps the focus.
	for (size_t i = 0; i < rows.size(); ++i)
		if (rows[i].action == 1) return int(i);
	return -1;
}

float dialogScale(float w, float h) { return std::clamp(std::min((w - 32.0f) / 1248.0f, (h - 32.0f) / 768.0f), 1.0f, 3.0f); }

int heroRowAt(float x, float y, int rows) {
	if (!(x >= 0 && x < 200 && y >= 100 && y < 400)) return -1;
	const int row = int(std::floor((y - HeroRowsTop) / HeroRowStep));
	return row >= 0 && row < rows ? row : -1;
}

int buttonHelp(const std::string& id) {
	static const std::pair<const char*, int> help[] = {{"weapons", 105}, {"spells", 106}, {"exit", 107}, {"itemtrade", 100},
		{"spelltrade", 101}, {"itemconstr", 102}, {"spellconstr", 103}, {"repair", 104}};
	for (const auto& [b, h] : help)
		if (id == b) return h;
	return -1;
}

int topHelp(int cell) { return cell < 4 ? 2 : 3; }

int armorHelp(int slot) { return slot >= 0 && slot < ArmorSlots ? 4 + slot : -1; }

InfoBudget infoBudget(float y, float h, int tail, int lines, int wrap) {
	InfoBudget b;
	const int remaining = h > 0 ? std::max(0, int(std::floor((InfoBottom - y) / h))) : 0;
	b.tail = std::min(tail, remaining);
	b.wrap = std::min(std::min(3, wrap), remaining - b.tail);
	b.desc = std::min(lines, remaining - b.tail - b.wrap);
	return b;
}

int armorType(const Database& db, const std::string& id) {
	const DbRow* row = db.find("armors", gear::itemId(id).first);
	return row ? int(Database::number(*row, "type_id", -1)) : -1;
}

Dressing dress(const Database& db, const std::vector<std::string>& weaponCells, const std::vector<std::string>& quick,
		const std::vector<std::string>& armors) {
	Dressing d;
	for (int i = 0; i < TopCells; ++i) {
		if (i < 4)
			d.top[i] = i < int(weaponCells.size()) ? weaponCells[size_t(i)] : std::string();
		else if (7 - i < int(quick.size()))
			d.top[i] = quick[size_t(7 - i)];
	}
	for (const std::string& a : armors) {
		const int t = armorType(db, a);
		if (t >= 0 && t < ArmorSlots) d.armor[t] = a;
	}
	return d;
}

Press press(const std::string& kind, bool fromBag, bool broken, bool belt, int weapons, int quick) {
	if (!fromBag) return belt ? Press::TakeQuick : Press::Unequip;
	if (kind != "weapon" && kind != "armor" && kind != "quick") return Press::Refuse;
	if (kind != "quick" && broken) return Press::Refuse;
	if (kind == "weapon") return weapons > 3 ? Press::Full : Press::Equip;
	if (kind == "armor") return Press::Equip;
	return quick >= BeltSlots ? Press::Full : Press::GiveQuick;
}

std::vector<int> unequipWeapon(const std::vector<std::string>& weapons, std::vector<std::string>& slots, int wi) {
	std::vector<int> order;
	if (wi < 0 || wi >= int(weapons.size())) {
		for (int i = 0; i < int(weapons.size()); ++i) order.push_back(i);
		return order;
	}
	int si = -1;
	for (int i = 0; i < int(slots.size()); ++i)
		if (slots[size_t(i)] == weapons[size_t(wi)]) {
			si = i;
			break;
		}
	if (si >= 0) slots.erase(slots.begin() + si);
	for (int i = 0; i < int(weapons.size()); ++i)
		if (i != wi) order.push_back(i);
	if (wi == 0 && !slots.empty()) {
		const int at = si < 0 ? 0 : si >= int(slots.size()) ? int(slots.size()) - 1 : si;
		const std::string& active = slots[size_t(at)];
		for (size_t n = 1; n < order.size(); ++n)
			if (weapons[size_t(order[n])] == active) {
				const int moved = order[n];
				order.erase(order.begin() + long(n));
				order.insert(order.begin(), moved);
				break;
			}
	}
	return order;
}

int fontPx(int fi, float k) {
	static const int Tenths[3] = {104, 112, 144};
	const int tenths = int(k * float(Tenths[fi < 0 ? 0 : fi > 2 ? 2 : fi]));
	const int px = int(float(tenths) * 96.0f / 720.0f);
	return px < 6 ? 6 : px;
}

std::string unworn(const std::string& id) { return id.substr(0, id.find('@')); }

float wearOf(const std::string& id) {
	const size_t at = id.find('@');
	return at == std::string::npos ? 0.0f : std::strtof(id.c_str() + at + 1, nullptr);
}

bool wornForRepair(float lost) { return std::round(lost * 1000.0f) / 1000.0f > 0.0f; }

std::string withWear(const std::string& id, float lost) {
	const std::string base = unworn(id);
	const size_t at = id.find('@');
	const size_t used = at == std::string::npos ? std::string::npos : id.find('~', at);
	const std::string spent = used == std::string::npos ? std::string() : id.substr(used);
	lost = std::round(lost * 1000.0f) / 1000.0f;
	if (lost <= 0.0f) return spent.empty() ? base : base + "@0" + spent;
	// Godot's str(float): the shortest form, ".0" kept on whole numbers.
	char buf[32];
	std::snprintf(buf, sizeof(buf), "%.3f", double(lost));
	std::string s = buf;
	while (s.back() == '0') s.pop_back();
	if (s.back() == '.') s += '0';
	return base + "@" + s + spent;
}

int findEntry(const std::vector<std::string>& list, const std::string& item) {
	const auto fold = [](std::string s) {
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		return s;
	};
	const std::string whole = fold(item), base = fold(unworn(item));
	for (size_t i = 0; i < list.size(); ++i)
		if (fold(list[i]) == whole) return int(i);
	for (size_t i = 0; i < list.size(); ++i)
		if (fold(unworn(list[i])) == base) return int(i);
	return -1;
}

int findWorn(const std::vector<std::string>& items, const std::vector<float>& wear, const std::string& pressed) {
	std::vector<std::string> packed;
	packed.reserve(items.size());
	for (size_t i = 0; i < items.size(); ++i) packed.push_back(withWear(items[i], i < wear.size() ? wear[i] : 0.0f));
	return findEntry(packed, pressed);
}

}  // namespace camp
}  // namespace ei
