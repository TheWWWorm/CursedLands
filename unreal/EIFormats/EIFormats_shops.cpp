#include "EIFormats_shops.h"

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "EIFormats_spells.h"

namespace ei {
namespace shops {

namespace {
const uint64_t PcgInc = 1442695040888963407ull;  // PCG_DEFAULT_INC_64

const std::map<int, Record>& records(Edition e) {
	static const std::map<int, Record> campaign = {
		{1, {true, false, false}}, {2, {false, true, false}}, {3, {true, true, false}}, {4, {true, true, false}}, {5, {true, true, true}}};
	static const std::map<int, Record> network = {
		{1, {true, true, false}}, {3, {true, true, false}}, {4, {true, true, false}}, {5, {true, true, false}}};
	static const std::map<int, Record> astral = {
		{1, {true, false, false}}, {2, {false, true, false}}, {3, {true, true, false}}, {4, {true, true, false}}, {5, {true, true, false}}};
	return e == Edition::Network ? network : e == Edition::Astral ? astral : campaign;
}

// Shops._lc: lower case (no trimming).
std::string lc(const std::string& s) { return lower(s); }

// Items._in_shop: the row's "shops" mask bit idx.
bool inShop(const DbRow& row, int idx) {
	const auto it = row.find("shops");
	if (it == row.end() || it->second.kind != DbValue::Kind::Number || idx < 0 || idx > 62) return false;
	return ((static_cast<uint64_t>(it->second.n) >> idx) & 1u) == 1u;
}

std::vector<std::string> rowStrings(const DbRow& row, const std::string& col) {
	const auto it = row.find(col);
	if (it == row.end()) return {};
	if (it->second.kind == DbValue::Kind::Strings) return it->second.strings;
	if (it->second.kind == DbValue::Kind::String && !it->second.s.empty()) return {it->second.s};
	return {};
}

double num(const DbRow& row, const char* col, double fallback) { return double(Database::number(row, col, float(fallback))); }

struct Info {
	std::string base, material, table;
	const DbRow* row = nullptr;
	const DbRow* mat = nullptr;
};

Info info(const Database& db, const std::string& id) {
	Info i;
	const auto [base, material] = gear::itemId(id);
	i.base = base;
	i.material = material;
	for (const char* t : {"weapons", "armors", "quick_items", "quest_items", "loot_items"}) {
		if (const DbRow* r = db.find(t, base)) {
			i.table = t;
			i.row = r;
			break;
		}
	}
	if (!material.empty()) i.mat = db.find("materials", material);
	return i;
}

double rawPrice(const Database& db, const std::string& id) {
	if (id.find('@') != std::string::npos) return rawPrice(db, unworn(id));
	const std::string l = lower(id);
	if (l.rfind("spell:", 0) == 0) return spells::parse(db, l.substr(6)).price;
	if (l.rfind("keystone:", 0) == 0) return spells::parse(db, l.substr(9)).price;
	if (l.rfind("rune:", 0) == 0) {
		const DbRow* r = spells::modRow(db, l.substr(5));
		return r ? num(*r, "price", 100) : 100.0;
	}
	if (l.rfind("bp:", 0) == 0) {
		const Info i = info(db, l.substr(3));
		return i.row ? num(*i.row, "price", 1) : 1.0;
	}
	if (const size_t bar = l.find('|'); bar != std::string::npos)
		return rawPrice(db, l.substr(0, bar)) + rawPrice(db, "spell:" + l.substr(bar + 1));
	const Info i = info(db, l);
	double p = i.row ? num(*i.row, "price", 1) : 1.0;
	if (i.base == "material" && i.mat) return num(*i.mat, "price", 1);
	if (i.mat) p = p + num(i.row ? *i.row : DbRow(), "components", 0) * num(*i.mat, "price", 0);
	return p;
}

double wornFraction(const Database& db, const std::string& id) {
	const std::string plain = unworn(lower(id));
	const std::string kind = play::itemKind(db, plain);
	const double m = double(play::itemMaxDurability(db, plain.substr(0, plain.find('|'))));
	return m > 0.0 && (kind == "weapon" || kind == "armor") ? std::clamp(wearOf(id) / m, 0.0, 1.0) : 0.0;
}

int rand(Pcg& rng, int lo, int hi) { return lo < hi ? rng.range(lo, hi) : hi; }

template <typename T>
std::vector<T> shuffled(Pcg& rng, std::vector<T> b) {
	for (int i = int(b.size()) - 1; i > 0; --i) {
		const int j = rng.range(0, i);
		std::swap(b[size_t(i)], b[size_t(j)]);
	}
	return b;
}

std::string runeKey(const std::string& code) {
	const std::string c = lower(code);
	if (c.empty()) return {};
	return c[0] == 'f' || c[0] == 'i' ? c.substr(0, 2) : c.substr(0, 1);
}

// Shops._best_runes: a, d, e, m, r, t by the first letter keeping the
// highest value, f* / i* by the first two letters (the last one).
std::map<std::string, const DbRow*> bestRunes(const std::vector<const DbRow*>& mods) {
	std::map<std::string, const DbRow*> out;
	for (const DbRow* r : mods) {
		const std::string c = lc(Database::text(*r, "code"));
		if (c.empty()) continue;
		switch (c[0]) {
		case 'a': case 'd': case 'e': case 'm': case 'r': case 't': {
			const std::string k = c.substr(0, 1);
			auto it = out.find(k);
			if (it == out.end() || num(*it->second, "value", 0) < num(*r, "value", 0)) out[k] = r;
			break;
		}
		case 'f': case 'i': out[c.substr(0, 2)] = r; break;
		default: break;
		}
	}
	return out;
}

struct Template {
	std::string proto, power;
	std::vector<std::string> required, optional;
};

std::vector<Template> templates(const Database& db, const std::string& table, const Lists& l) {
	std::vector<std::string> have;
	for (const DbRow* r : l.protos) have.push_back(lc(Database::text(*r, "code")));
	std::vector<Template> out;
	for (const DbRow& t : db.table(table)) {
		const std::string proto = lc(Database::text(t, "prototype"));
		if (std::find(have.begin(), have.end(), proto) == have.end() || !inShop(t, l.idx)) continue;
		out.push_back({proto, lc(Database::text(t, "power")), rowStrings(t, "required"), rowStrings(t, "optional")});
	}
	return out;
}

// Shops._template_spells.
std::vector<std::string> templateSpells(const Database& db, const std::vector<Template>& ts, const std::map<std::string, const DbRow*>& runes,
		const std::map<std::string, double>& schoolMax, int skip, Pcg& rng) {
	auto rune = [&runes](const std::string& code) -> const DbRow* {
		const auto it = runes.find(runeKey(code));
		return it == runes.end() ? nullptr : it->second;
	};
	std::vector<std::string> out;
	for (const Template& t : ts) {
		if (rng.range(0, 100) < skip) continue;
		const spells::Spell proto = spells::parse(db, t.proto);
		if (!proto.proto) continue;
		const auto any = schoolMax.find("*");
		const auto own = schoolMax.find(proto.subtype);
		const double cap = own != schoolMax.end() ? own->second : any != schoolMax.end() ? any->second : 0.0;
		// game.exe 0x69a740 (0x69a828 FISTP, no FLDCW): the FPU's round half to even, as spells::schoolSkill
		// (GH-323: a budget of 4.5 stocked complexity-5 spells the hero cannot cast).
		const long long limit = (long long)(std::nearbyint(cap));
		long long cx = (long long)(num(*proto.proto, "complex", 0));
		const double baseMana = num(*proto.proto, "mana", 0);
		double mana = baseMana;
		std::vector<std::string> mods;
		for (const std::string& r : t.required) {
			if (const DbRow* rr = rune(r)) {
				mods.push_back(lc(Database::text(*rr, "code")));
				mana += num(*rr, "mana", 0);
				cx += (long long)(num(*rr, "complex", 0));
			}
		}
		if (cx > limit || mods.size() >= 9) continue;
		for (const std::string& r : t.optional) {
			if (mods.size() > 7) break;
			if (rng.range(0, 100) > 49) {
				const DbRow* rr = rune(r);
				if (rr && cx + (long long)(num(*rr, "complex", 0)) <= limit) {
					mods.push_back(lc(Database::text(*rr, "code")));
					mana += num(*rr, "mana", 0);
					cx += (long long)(num(*rr, "complex", 0));
				}
			}
		}
		const DbRow* pw = rune(t.power);
		if (pw && cx + (long long)(num(*pw, "complex", 0)) <= limit) {
			const std::string code = lc(Database::text(*pw, "code"));
			const bool isM = code.rfind('m', 0) == 0;
			const long long pc = (long long)(num(*pw, "complex", 0));
			while (mods.size() < 8) {
				mods.push_back(code);
				cx += pc;
				if (isM) mana += num(*pw, "value", 0) * baseMana;
				mana += num(*pw, "mana", 0);
				if ((isM && mana <= baseMana) || limit < cx + pc) break;
			}
		}
		std::string s = t.proto;
		if (!mods.empty()) {
			s += "{";
			for (size_t k = 0; k < mods.size(); ++k) s += (k ? ";" : "") + mods[k];
			s += "}";
		}
		out.push_back(s);
	}
	return out;
}

struct PoolEntry {
	const DbRow* row;
	int n;
};

// Shops._gen_ready.
void genReady(const Database& db, Goods& goods, const std::vector<const DbRow*>& protos, std::vector<PoolEntry>& pool,
		const std::vector<Template>& ts, const std::map<std::string, const DbRow*>& runes, Pcg& rng, bool enchant) {
	const int n = rand(rng, 40, 50);
	std::vector<const DbRow*> pick = protos;
	if (n < int(protos.size())) {
		pick = shuffled(rng, protos);
		pick.resize(size_t(n));
	}
	for (const DbRow* p : pick) {
		if (lc(Database::text(*p, "type")) == "wand") continue;
		const auto mtIt = p->find("material_type");
		const std::string mt = mtIt == p->end() ? std::string("none") : lc(Database::text(*p, "material_type"));
		const DbRow* mat = nullptr;
		if (mt != "none" && !mt.empty()) {
			const int comps = std::max(1, int(num(*p, "components", 1)));
			std::vector<size_t> cands;
			for (size_t k = 0; k < pool.size(); ++k)
				if (lc(Database::text(*pool[k].row, "type")) == mt && pool[k].n >= comps) cands.push_back(k);
			if (cands.empty()) continue;
			const float pr = float(num(*p, "price", 0));
			long long chosen = -1;
			for (size_t k : cands) {
				const int chance = materialChance(pr, float(num(*pool[k].row, "price", 0)));
				if (rng.range(1, 100) < chance) {
					chosen = (long long)(k);
					break;
				}
			}
			if (chosen < 0) chosen = (long long)(shuffled(rng, cands)[0]);
			pool[size_t(chosen)].n -= comps;
			mat = pool[size_t(chosen)].row;
		}
		std::string item = lc(Database::text(*p, "name")) + (mat ? "." + lc(Database::text(*mat, "name")) : std::string());
		if (enchant && mat && rng.range(0, 100) < 50 && !ts.empty()) {
			const double cap = num(*p, "slots", 0) + num(*mat, "slots", 0);
			const std::vector<std::string> sp = templateSpells(db, ts, runes, {{"*", cap}}, 0, rng);
			if (!sp.empty()) {
				const std::string& s = sp.size() >= 2 ? sp[size_t(rng.range(0, int(sp.size()) - 1))] : sp[0];
				if (spells::parse(db, s).mana <= num(*p, "mana", 0) + num(*mat, "mana", 0)) item += "|" + s;
			}
		}
		int count = 1;
		if (int(num(*p, "item_id", -1)) == 8) count = 20 + rng.range(0, 29);
		addGoods(goods, item, count);
	}
}
}  // namespace

void Pcg::reseed(uint64_t seed) {
	// pcg32_srandom_r(seed, PcgInc).
	state = 0;
	inc = (PcgInc << 1u) | 1u;
	next();
	state += seed;
	next();
}

uint32_t Pcg::next() {
	const uint64_t old = state;
	state = old * 6364136223846793005ull + inc;
	const uint32_t xorshifted = uint32_t(((old >> 18u) ^ old) >> 27u);
	const uint32_t rot = uint32_t(old >> 59u);
	return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
}

uint32_t Pcg::bounded(uint32_t bound) {
	if ((bound & (bound - 1u)) == 0u) return next() & (bound - 1u);
	const uint32_t threshold = (0u - bound) % bound;
	for (;;) {
		const uint32_t r = next();
		if (r >= threshold) return r % bound;
	}
}

int Pcg::range(int from, int to) {
	if (from == to) return from;
	return int(bounded(uint32_t(std::abs(from - to)) + 1u)) + std::min(from, to);
}

const Record* record(int id, Edition e) {
	const auto& r = records(e);
	const auto it = r.find(id);
	return it == r.end() ? nullptr : &it->second;
}

bool sellsItems(int id, Edition e) {
	const Record* r = record(id, e);
	return r && r->items;
}

bool sellsSpells(int id, Edition e) {
	const Record* r = record(id, e);
	return r && r->spells;
}

Coef coef(int id, Edition e) {
	const Record* r = record(id, e);
	return r && r->free ? Coef{} : DefaultCoef;
}

double wearOf(const std::string& id) {
	const size_t at = id.find('@');
	if (at == std::string::npos) return 0.0;
	const std::string s = id.substr(at + 1, id.find('~', at + 1) == std::string::npos ? std::string::npos : id.find('~', at + 1) - at - 1);
	return std::strtod(s.c_str(), nullptr);
}

int price(const Database& db, const std::string& id) { return std::max(1, int(rawPrice(db, id))); }

// AUD-cb053cf: the original's quote (game.exe 0x60fa70) works from the item's float price, not a truncated one: the
// wear fraction 1 - durability / max and the discount price x repair rate x wear are single floats, the deal is
// price x rate - discount, truncated (_ftol); a repair is the discount truncated, at least 1, none unworn. The port
// truncated the price first: a 64.5 item lightly worn was 63 to buy and 31 to sell where the original asks 64 and 32.
int dealPrice(const Database& db, const std::string& id, Deal mode, const Coef& rates) {
	const float p = float(std::max(1.0, rawPrice(db, id)));
	float wear = 0.0f;
	const std::string plain = unworn(lower(id));
	const std::string kind = play::itemKind(db, plain);
	if (kind == "weapon" || kind == "armor") {
		const float most = play::itemMaxDurability(db, plain.substr(0, plain.find('|')));
		if (most > 0.0f) {
			const float left = float(std::clamp(double(most) - wearOf(id), 0.0, double(most)));
			wear = float(1.0 - double(left) / double(most));
		}
	}
	const float repair = float(rates[Repair]);
	const float worn = float(double(p) * double(repair) * double(wear));
	if (mode == Repair) return wear == 0.0f || repair == 0.0f ? 0 : std::max(1, int(worn));
	return std::max(0, int(double(p) * double(float(rates[size_t(mode)])) - double(worn)));
}

bool hasBlueprint(const std::string& table, const DbRow& row) {
	if (table != "weapons" && table != "armors" && table != "quick_items") return false;
	const auto mt = row.find("material_type");
	const std::string m = mt == row.end() ? std::string("none") : lower(Database::text(row, "material_type"));
	return num(row, "deconstructable", 0) != 0 && !m.empty() && m != "none";
}

bool learnsPrototype(const std::string& table, const DbRow& row) {
	return (table != "weapons" && table != "armors" && table != "quick_items") || hasBlueprint(table, row);
}

void addGoods(Goods& goods, const std::string& id, int n) {
	if (n <= 0) return;
	for (auto& g : goods)
		if (g.first == id) {
			g.second += n;
			return;
		}
	goods.push_back({id, n});
}

int goodsCount(const Goods& goods, const std::string& id) {
	for (const auto& g : goods)
		if (g.first == id) return g.second;
	return 0;
}

Lists lists(const Database& db, int id, const Sold& sold, Edition e) {
	Lists out;
	out.idx = id - 1;
	const bool gipat = id == 2 && e == Edition::Campaign;
	const std::pair<const char*, std::vector<const DbRow*>*> tables[] = {{"weapons", &out.weapons}, {"armors", &out.armors},
		{"quick_items", &out.quick}, {"materials", &out.materials}, {"spell_prototypes", &out.protos}, {"spell_modifiers", &out.mods}};
	for (const auto& [t, rows] : tables) {
		const std::string table = t;
		const char* key = table.rfind("spell", 0) == 0 ? "code" : "name";
		std::vector<std::string> seen;
		for (const DbRow& row : db.table(table)) {
			const std::string k = lc(Database::text(row, key));
			if (inShop(row, out.idx) || (gipat && table == "spell_modifiers" && (k == "ic" || k == "it"))) {
				rows->push_back(&row);
				seen.push_back(k);
			}
		}
		const auto s = sold.find(table);
		if (s == sold.end()) continue;
		for (const std::string& n : s->second) {
			if (std::find(seen.begin(), seen.end(), n) != seen.end()) continue;
			for (const DbRow& row : db.table(table)) {
				if (lc(Database::text(row, key)) == n && learnsPrototype(table, row)) {
					rows->push_back(&row);
					seen.push_back(n);
					break;
				}
			}
		}
	}
	return out;
}

void migrateStock(int id, Shop& shop, Edition e) {
	if (id != 2 || e != Edition::Campaign || shop.gipatInfusions) return;
	for (const char* code : {"rune:ic", "rune:it"})
		if (goodsCount(shop.goods, code) == 0) addGoods(shop.goods, code, 20);
	shop.gipatInfusions = true;
}

std::string kind(const Database& db, const std::string& id) {
	return lower(id).rfind("bp:", 0) == 0 ? "blueprint" : play::itemKind(db, id);
}

bool tradeable(const Database& db, const std::string& id, bool questItem) {
	const std::string k = kind(db, id);
	if (k.empty() || k == "quest" || questItem) return false;
	if (k != "blueprint") return true;
	const Info i = info(db, lower(id).substr(3));
	return i.row && hasBlueprint(i.table, *i.row);
}

void soldTo(const Database& db, Shop& shop, const std::string& item) {
	const std::string plain = unworn(lower(item));
	const std::string k = kind(db, plain);
	if (k == "loot") return;
	addGoods(shop.goods, repaired(lower(item)), 1);
	std::string table, key;
	if (plain.rfind("spell:", 0) == 0 || plain.rfind("keystone:", 0) == 0) {
		table = "spell_prototypes";
		key = spells::parse(db, plain.substr(plain.find(':') + 1)).code;
	} else if (plain.rfind("rune:", 0) == 0) {
		table = "spell_modifiers";
		key = plain.substr(5);
	} else if (plain.rfind("bp:", 0) == 0) {
		const Info i = info(db, plain.substr(3));
		table = i.table;
		key = i.base;
	} else if (k == "weapon" || k == "armor" || (k == "quick" && info(db, plain).mat)) {
		const Info i = info(db, plain);
		table = i.table;
		key = i.base;
	}
	if (key.empty() || (table != "weapons" && table != "armors" && table != "quick_items" && table != "spell_prototypes" && table != "spell_modifiers"))
		return;
	if (table == "weapons" || table == "armors" || table == "quick_items") {
		const DbRow* row = db.find(table, key);
		if (row && !learnsPrototype(table, *row)) return;
	}
	std::vector<std::string>& l = shop.sold[table];
	if (std::find(l.begin(), l.end(), key) == l.end()) l.push_back(key);
}

std::string repaired(const std::string& item) {
	std::string kept = unworn(item);
	if (const size_t at = item.find('@'); at != std::string::npos)
		if (const size_t used = item.find('~', at); used != std::string::npos) kept += "@0" + item.substr(used);
	return kept;
}

int fixItems(std::vector<std::string>& items) {
	int changed = 0;
	for (std::string& item : items) {
		std::string fixed = repaired(item);
		if (fixed != item) {
			item = std::move(fixed);
			++changed;
		}
	}
	return changed;
}

int fixItems(Goods& bag) {
	int changed = 0;
	Goods out;
	for (const auto& [item, n] : bag) {
		const std::string fixed = repaired(item);
		changed += fixed != item ? 1 : 0;
		auto it = std::find_if(out.begin(), out.end(), [&](const auto& s) { return s.first == fixed; });
		if (it != out.end())
			it->second += n;
		else
			out.emplace_back(fixed, n);
	}
	bag = std::move(out);
	return changed;
}

// AUD-2ca64bf: the item a staged id names after the world recharged it ("<item>@<wear>~<spent>": the spent charge
// changes the id, a full one drops the "~", a whole full one the "@0"). The exact copy first, else one with the same
// item and wear whatever its charge.
static std::string chargeless(const std::string& id) {
	std::string out = id.substr(0, id.find('~'));
	if (out.size() > 2 && out.compare(out.size() - 2, 2, "@0") == 0) out.resize(out.size() - 2);
	return out;
}

template <class It, class Key>
static It findStaged(It first, It last, const std::string& item, Key key) {
	if (It at = std::find_if(first, last, [&](const auto& x) { return key(x) == item; }); at != last) return at;
	const std::string want = chargeless(item);
	return std::find_if(first, last, [&](const auto& x) { return chargeless(key(x)) == want; });
}

bool repair(const Database& db, int id, const std::vector<std::string>& items, const std::vector<std::vector<std::string>*>& lists, int& money,
		Edition e) {
	if (!sellsItems(id, e) || items.empty() || items.size() > size_t(MaxTradeItems)) return false;
	std::vector<std::vector<std::string>> copies;
	for (const std::vector<std::string>* l : lists) copies.push_back(l ? *l : std::vector<std::string>());
	const Coef rates = coef(id, e);
	int cost = 0;
	for (const std::string& item : items) {
		const std::string k = kind(db, unworn(item));
		if (wearOf(item) <= 0.0 || (k != "weapon" && k != "armor")) return false;
		bool found = false;
		std::string held = item;
		for (std::vector<std::string>& l : copies) {
			const auto at = findStaged(l.begin(), l.end(), item, [](const std::string& x) -> const std::string& { return x; });
			if (at == l.end()) continue;
			held = *at;  // the copy as the list holds it now, with its current charge
			*at = repaired(held);
			found = true;
			break;
		}
		if (!found) return false;
		cost += dealPrice(db, held, Repair, rates);
	}
	if (cost > money) return false;
	money -= cost;
	for (size_t i = 0; i < lists.size(); ++i)
		if (lists[i]) *lists[i] = copies[i];
	return true;
}

bool repair(const Database& db, int id, const std::vector<std::string>& items, Goods& bag, int& money, Edition e, size_t* rows) {
	// The bag as the remake's item list (each stack's copies in its place), kept as runs of equal copies: the list's
	// first matching copy is the first copy of the first matching run, and its repaired copy is split off in front of
	// the rest of that run. Restacking the runs gives what restacking the copies gave (AUD-85a25ee).
	if (rows) *rows = 0;
	if (!sellsItems(id, e) || items.empty() || items.size() > size_t(MaxTradeItems)) return false;
	Goods runs;
	for (const auto& [item, n] : bag)
		if (n > 0) runs.emplace_back(item, n);
	const Coef rates = coef(id, e);
	int cost = 0;
	for (const std::string& item : items) {
		const std::string k = kind(db, unworn(item));
		if (wearOf(item) <= 0.0 || (k != "weapon" && k != "armor")) return false;
		const auto at = findStaged(runs.begin(), runs.end(), item, [](const std::pair<std::string, int>& r) -> const std::string& { return r.first; });
		if (at == runs.end()) return false;
		const std::string held = at->first;  // the copy as the bag holds it now, with its current charge
		cost += dealPrice(db, held, Repair, rates);
		if (at->second == 1)
			at->first = repaired(held);
		else {
			--at->second;
			runs.insert(at, {repaired(held), 1});
		}
		if (rows) *rows = std::max(*rows, runs.size());
	}
	if (cost > money) return false;
	money -= cost;
	Goods out;
	for (const auto& [item, n] : runs) addGoods(out, item, n);
	bag = out;
	return true;
}

std::string plain(const std::string& id) {
	const std::string u = unworn(id);
	return u.substr(0, u.find('|'));
}

std::string spellOf(const std::string& id) {
	const std::string u = unworn(id);
	const size_t bar = u.find('|');
	return bar == std::string::npos ? std::string() : u.substr(bar + 1);
}

std::string blueprintOf(const Database& db, const std::string& id) { return "bp:" + info(db, lower(plain(id))).base; }

std::string materialOf(const Database& db, const std::string& id) { return info(db, lower(plain(id))).material; }

bool validBlueprint(const Database& db, const std::string& bp) {
	if (lower(bp).rfind("bp:", 0) != 0) return false;
	const Info i = info(db, lower(bp).substr(3));
	return i.row && hasBlueprint(i.table, *i.row);
}

std::vector<std::string> materialsFor(const Database& db, const std::string& bp) {
	std::vector<std::string> out;
	const Info i = info(db, lower(bp).substr(std::min<size_t>(3, bp.size())));
	const std::string mt = i.row ? lower(Database::text(*i.row, "material_type")) : std::string();
	if (mt.empty() || mt == "none") return out;
	for (const DbRow& m : db.table("materials"))
		if (lower(Database::text(m, "type")) == mt) out.push_back(lower(Database::text(m, "name")));
	return out;
}

bool materialFits(const Database& db, const std::string& bp, const std::string& mat) {
	const std::vector<std::string> mats = materialsFor(db, bp);
	return std::find(mats.begin(), mats.end(), lower(mat)) != mats.end();
}

int components(const Database& db, const std::string& bp) {
	const Info i = info(db, lower(bp).substr(std::min<size_t>(3, bp.size())));
	return std::max(1, i.row ? int(num(*i.row, "components", 1)) : 1);
}

bool canDeconstruct(const Database& db, const std::string& id) {
	const Info i = info(db, lower(plain(id)));
	if (!i.row || !i.mat || num(*i.row, "deconstructable", 0) == 0) return false;
	if (i.table == "weapons" || i.table == "armors") return true;
	const std::string mt = lower(Database::text(*i.row, "material_type"));
	return i.table == "quick_items" && mt != "none";
}

int slots(const Database& db, const std::string& id) {
	const Info i = info(db, lower(plain(id)));
	return (i.row ? int(num(*i.row, "slots", 0)) : 0) + (i.mat ? int(num(*i.mat, "slots", 0)) : 0);
}

float energy(const Database& db, const std::string& id) {
	const Info i = info(db, lower(plain(id)));
	return float((i.row ? num(*i.row, "mana", 0) : 0.0) + (i.mat ? num(*i.mat, "mana", 0) : 0.0));
}

int quickKind(const Database& db, const std::string& id) {
	const Info i = info(db, lower(plain(id)));
	return i.row && i.table == "quick_items" ? int(num(*i.row, "item_id", -1)) : -1;
}

std::string potionSpell(const Database& db, const std::string& id) {
	const Info i = info(db, lower(plain(id)));
	std::string s = i.row ? Database::text(*i.row, "spell") : std::string();
	s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
	return lower(s);
}

bool isWand(const Database& db, const std::string& id) {
	const Info i = info(db, lower(plain(id)));
	if (!i.row || i.table != "quick_items" || int(num(*i.row, "item_id", 0)) != 5) return false;
	std::string m = Database::text(*i.row, "material_type");
	m.erase(0, m.find_first_not_of(" \t"));
	m.erase(m.find_last_not_of(" \t") + 1);
	return lower(m.empty() ? std::string("none") : m) != "none";
}

std::string beltSpell(const Database& db, const std::string& id) {
	const std::string p = potionSpell(db, id);
	return p.empty() ? spellOf(id) : p;
}

double spentOf(const std::string& id) {
	const size_t at = id.find('@');
	const size_t used = at == std::string::npos ? std::string::npos : id.find('~', at + 1);
	return used == std::string::npos ? 0.0 : std::strtod(id.c_str() + used + 1, nullptr);
}

float charge(const Database& db, const std::string& id) {
	return std::max(0.0f, float(energy(db, id) - spentOf(id)));
}

namespace {
// GDScript str(float): a whole number keeps ".0".
std::string gdNum(double v) {
	char b[40];
	std::snprintf(b, sizeof b, "%.14g", v);
	std::string s = b;
	if (s.find_first_of(".e") == std::string::npos) s += ".0";
	return s;
}
}  // namespace

std::string withCharge(const Database& db, const std::string& id, float c) {
	const float e = energy(db, id);
	const std::string base = unworn(id);
	const double lost = wearOf(id);
	const double used = c < e ? double(e) - double(std::clamp(c, 0.0f, e)) : 0.0;
	if (used <= 0.0) return lost <= 0.0 ? base : base + "@" + gdNum(lost);
	return base + "@" + (lost > 0.0 ? gdNum(lost) : std::string("0")) + "~" + gdNum(used);
}

std::string chargedSpell(const Database& db, const std::string& id) {
	const std::string sp = spellOf(id);
	return !sp.empty() && (spells::parse(db, sp).flags & 0x10000u) ? sp : std::string();
}

bool spendCharge(const Database& db, std::string& id, float cost, bool strict) {
	const float cur = charge(db, id);
	if (cur < cost || (strict && cur <= cost)) return false;
	id = withCharge(db, id, cur - cost);
	return true;
}

namespace {
// firesWhenStruck for a spell already parsed.
bool firesWhenStruckParsed(const Database& db, const spells::Spell& p) {
	const std::vector<DbRow>& rows = db.table("spell_prototypes");
	return !(p.proto && !rows.empty() && p.proto - rows.data() == 24);
}
}

bool firesWhenStruck(const Database& db, const std::string& spell) {
	return firesWhenStruckParsed(db, spells::parse(db, spell));
}

std::string tipKey(const std::string& tip, const std::string& key) {
	if (tip.empty() || key.empty()) return tip;
	const size_t i = tip.find('\n');
	return i == std::string::npos ? tip + "  ( " + key + " )" : tip.substr(0, i) + "  ( " + key + " )" + tip.substr(i);
}

namespace {
std::string stripped(std::string s) {
	const char* ws = " \t\r\n";
	s.erase(0, s.find_first_not_of(ws));
	const size_t e = s.find_last_not_of(ws);
	s.erase(e == std::string::npos ? 0 : e + 1);
	return s;
}
std::string label(const TextFn& text, int n) { return stripped(text("string infoitem_" + std::to_string(n))); }
std::string fmt1(double v) {
	char b[48];
	std::snprintf(b, sizeof b, "%.1f", v);
	return b;
}
// Effect: Constant for a prototype taking no effect runes, else the effect.
std::string effectText(const spells::Spell& p, const TextFn& text) {
	return spells::constantEffect(p) ? label(text, 8) + " " + label(text, 28) : label(text, 8) + " " + std::to_string(int(p.effect));
}
// Duration: Immediately below 2 ticks, else ticks / 15 seconds.
std::string durationText(const spells::Spell& p, const TextFn& text) {
	return p.duration < 2.0 ? label(text, 12) + " " + label(text, 21) : label(text, 12) + " " + fmt1(p.duration / 15.0) + label(text, 27);
}
}  // namespace

std::string spellRows(const Database& db, const TextFn& text, const std::string& title, const std::string& spell) {
	if (spell.empty()) return title;
	const spells::Spell p = spells::parse(db, spell);
	std::string school = p.proto ? stripped(text("string school_" + std::to_string(int(Database::number(*p.proto, "type_id", 0))))) : std::string();
	if (school.empty()) school = "Unknown";
	const double speed = p.proto ? Database::number(*p.proto, "speed", 0) : 0.0;
	const std::string area = (p.flags & 0x10000000u) ? label(text, 11) + " " + label(text, 22)
		: label(text, 11) + " " + fmt1(3.14159265358979323846 * p.radius * p.radius) + label(text, 26);
	return title + "\n" + label(text, 7) + " " + std::to_string(int(p.mana)) + "  " + label(text, 18) + " " + school
		+ "\n" + effectText(p, text) + "  " + label(text, 9) + " " + (speed >= 1.0 ? std::to_string(int(speed)) : label(text, 21))
		+ "\n" + label(text, 10) + " " + std::to_string(int(p.range)) + label(text, 26) + "  " + area
		+ "\n" + durationText(p, text) + "  " + label(text, 13) + " " + std::to_string(p.targets);
}

std::string potionRows(const Database& db, const TextFn& text, const std::string& title, const std::string& spell) {
	if (spell.empty()) return title;
	const spells::Spell p = spells::parse(db, spell);
	return title + "\n" + effectText(p, text) + "\n" + durationText(p, text);
}

std::string beltTooltip(const Database& db, const TextFn& text, const std::string& title, const std::string& item, float charge) {
	if (const std::string sp = potionSpell(db, item); !sp.empty()) return potionRows(db, text, title, sp);
	const std::string sp = spellOf(item);
	std::string out = spellRows(db, text, title, sp);
	if (isWand(db, item) && !sp.empty()) {
		const size_t a = out.find('\n');
		const size_t b = out.find('\n', a + 1);
		out = out.substr(0, a + 1) + label(text, 7) + " " + std::to_string(int(spells::parse(db, sp).mana)) + "/" + std::to_string(int(energy(db, item)))
			+ " (" + std::to_string(int(charge < 0.0f ? shops::charge(db, item) : charge)) + ")" + out.substr(b);
	}
	return out;
}

std::string constantSpell(const Database& db, const std::string& id) {
	const std::string sp = spellOf(id);
	return !sp.empty() && (spells::parse(db, sp).flags & 0x20000u) ? sp : std::string();
}

void constantSpells(const Database& db, std::vector<std::string>& gear, std::map<std::string, int>& countdowns,
	const std::function<bool()>& hurt, const std::function<void(int, const std::string&)>& cast) {
	std::map<std::string, int> next;
	std::map<std::string, int> copies;
	bool healed = false;
	for (size_t i = 0; i < gear.size(); ++i) {
		// constantSpell, keeping its parse for the cast below (AUD-2f8aba7: a ready entry parsed its spell three times).
		const std::string sp = spellOf(gear[i]);
		if (sp.empty()) continue;
		const spells::Spell p = spells::parse(db, sp);
		if (!(p.flags & 0x20000u)) continue;
		const std::string item = unworn(gear[i]);
		const std::string key = item + "#" + std::to_string(copies[item]++);
		const auto it = countdowns.find(key);
		const int n = it == countdowns.end() ? 0 : it->second;
		if (n >= 1) {
			next[key] = n - 1;
			continue;
		}
		next[key] = n;
		const bool heal = !firesWhenStruckParsed(db, p);
		if (heal && (healed || !hurt())) continue;
		if (!spendCharge(db, gear[i], float(p.mana), true)) continue;
		healed = healed || heal;
		next[key] = int(p.duration) - 3 < 1 ? 8 : int(p.duration) - 3;
		cast(int(i), sp);
	}
	countdowns = std::move(next);
}

std::vector<std::string> fillBelt(const Database& db, const std::vector<std::string>& quick) {
	std::vector<std::string> out;
	out.reserve(quick.size());
	for (const std::string& q : quick) out.push_back(q.find('~') == std::string::npos ? q : withCharge(db, q, energy(db, q)));
	return out;
}

std::string recharge(const Database& db, const std::string& id) {
	if (id.find('~') == std::string::npos || spentOf(id) <= 0.0) return id;
	const float e = energy(db, id);
	return withCharge(db, id, std::min(e, float(charge(db, id) + e * 0.001f)));
}

bool canEnchant(const Database& db, const std::string& id, const std::string& spell) {
	const spells::Spell p = spells::parse(db, spell);
	const std::string k = kind(db, plain(id));
	if (!p.proto || !spellOf(id).empty() || k == "spell" || k == "keystone" || k == "rune") return false;
	if (k != "weapon" && k != "armor" && k != "quick") return false;
	if (k != "quick") {
		const std::vector<std::string> mods = spells::modsOf(spell);
		if (std::find(mods.begin(), mods.end(), "ic") == mods.end() && std::find(mods.begin(), mods.end(), "it") == mods.end()) return false;
	}
	return int(p.complex) <= slots(db, id) && p.mana <= double(energy(db, id));
}

int constructPrice(const Database& db, const std::string& bp, const std::string& mat, const std::string& spell, const Coef& rates) {
	std::string item = lower(bp).substr(std::min<size_t>(3, bp.size())) + "." + lower(mat);
	const std::string sp = lower(spell).rfind("spell:", 0) == 0 ? lower(spell).substr(6) : lower(spell);
	if (!sp.empty()) item += "|" + sp;
	return int(double(price(db, item)) * rates[Constr]);
}

int deconstructPrice(const Database& db, const std::string& id, const Coef& rates) {
	const double p = double(price(db, id));
	return std::max(0, int(p * rates[Deconstr] + p * rates[Repair] * wornFraction(db, id)));
}

int buyPrice(const Database& db, const std::string& id, const Coef& rates) {
	const std::string k = kind(db, id);
	return dealPrice(db, id, k == "spell" || k == "keystone" || k == "rune" ? SpellBuy : Buy, rates);
}

int constructMaterialPurchase(int needed, int inBag, int inShop, bool preferShop) {
	return std::max(needed - inBag, preferShop ? std::min(needed, inShop) : 0);
}

int constrCost(const Database& db, const std::string& ready, const std::string& bp, const std::string& mat, const std::string& spell,
		const Goods& bag, const Coef& rates, int materialInShop, bool preferShopMaterials, bool readyFromShop) {
	if (!ready.empty()) return deconstructPrice(db, ready, rates) + (readyFromShop ? buyPrice(db, ready, rates) : 0);
	if (bp.empty() || mat.empty()) return 0;
	const std::string unit = "material." + lower(mat);
	int cost = constructPrice(db, bp, mat, spell, rates);
	cost += constructMaterialPurchase(components(db, bp), goodsCount(bag, unit), materialInShop, preferShopMaterials) * buyPrice(db, unit, rates);
	if (goodsCount(bag, bp) == 0) cost += buyPrice(db, bp, rates);
	return cost;
}

bool constructStocked(const Database& db, const std::string& bpIn, const std::string& matIn, const Goods& bag, const Goods& goods) {
	const std::string bp = lower(bpIn), unit = "material." + lower(matIn);
	return goodsCount(bag, bp) + goodsCount(goods, bp) >= 1 && goodsCount(bag, unit) + goodsCount(goods, unit) >= components(db, bp);
}

namespace {
// Takes n of `id` from the stacks (false when fewer are there).
bool takeGoods(Goods& goods, const std::string& id, int n) {
	if (n <= 0) return true;
	for (auto at = goods.begin(); at != goods.end(); ++at) {
		if (at->first != id) continue;
		if (at->second < n) return false;
		at->second -= n;
		if (at->second == 0) goods.erase(at);
		return true;
	}
	return false;
}
}  // namespace

bool construct(const Database& db, int id, const std::string& bpIn, const std::string& matIn, const std::string& spellIn, Shop& shop, Goods& bag,
		std::vector<std::string>* known, int& money, Edition e, bool preferShopMaterials) {
	if (!sellsItems(id, e)) return false;
	const std::string bp = lower(bpIn), mat = lower(matIn), spell = lower(spellIn);
	if (!validBlueprint(db, bp) || !tradeable(db, bp) || !materialFits(db, bp, mat)) return false;
	const Coef rates = coef(id, e);
	const std::string unit = "material." + mat;
	const std::vector<std::pair<std::string, int>> need = {{bp, 1}, {unit, components(db, bp)}};
	int cost = constructPrice(db, bp, mat, spell, rates);
	Goods items = bag, goods = shop.goods;
	for (const auto& [piece, n] : need) {
		const int missing = constructMaterialPurchase(n, goodsCount(items, piece), goodsCount(goods, piece), piece == unit && preferShopMaterials);
		if (missing > 0) {
			if (!takeGoods(goods, piece, missing)) return false;
			cost += missing * buyPrice(db, piece, rates);
		}
		takeGoods(items, piece, n - missing);
	}
	std::string item = bp.substr(3) + "." + mat;
	std::vector<std::string> spells = known ? *known : std::vector<std::string>();
	if (!spell.empty()) {
		if (spell.rfind("spell:", 0) != 0) {
			const auto at = known ? std::find(spells.begin(), spells.end(), spell) : spells.end();
			if (at == spells.end()) return false;
			spells.erase(at);
		} else if (!takeGoods(items, spell, 1)) {
			return false;
		}
		const std::string code = spell.rfind("spell:", 0) == 0 ? spell.substr(6) : spell;
		if (!canEnchant(db, item, code)) return false;
		item += "|" + code;
	}
	if (money < cost) return false;
	money -= cost;
	addGoods(items, item, 1);
	bag = items;
	shop.goods = goods;
	if (known) *known = spells;
	return true;
}

bool deconstruct(const Database& db, int id, const std::string& staged, Goods& bag, int& money, Edition e) {
	const auto held = findStaged(bag.begin(), bag.end(), staged, [](const auto& stack) -> const std::string& { return stack.first; });
	const std::string item = held != bag.end() ? held->first : staged;
	if (!sellsItems(id, e) || goodsCount(bag, item) == 0 || !canDeconstruct(db, item)) return false;
	const int cost = deconstructPrice(db, item, coef(id, e));
	if (money < cost) return false;
	money -= cost;
	takeGoods(bag, item, 1);
	const std::string bp = blueprintOf(db, item);
	addGoods(bag, bp, 1);
	addGoods(bag, "material." + materialOf(db, item), components(db, bp));
	if (const std::string sp = spellOf(item); !sp.empty()) addGoods(bag, "spell:" + sp, 1);
	return true;
}

bool deconstructGoods(const Database& db, int id, const std::string& staged, Shop& shop, Goods& bag, int& money, Edition e) {
	const auto held = findStaged(shop.goods.begin(), shop.goods.end(), staged, [](const auto& stack) -> const std::string& { return stack.first; });
	const std::string item = held != shop.goods.end() ? held->first : staged;
	if (!sellsItems(id, e) || goodsCount(shop.goods, item) == 0 || !canDeconstruct(db, item)) return false;
	const Coef rates = coef(id, e);
	const int cost = buyPrice(db, item, rates) + deconstructPrice(db, item, rates);
	if (money < cost) return false;
	money -= cost;
	takeGoods(shop.goods, item, 1);
	const std::string bp = blueprintOf(db, item);
	addGoods(bag, bp, 1);
	addGoods(bag, "material." + materialOf(db, item), components(db, bp));
	if (const std::string sp = spellOf(item); !sp.empty()) addGoods(bag, "spell:" + sp, 1);
	return true;
}

bool spellConstr(const Database& db, int id, const std::vector<SpellPiece>& pile, const spells::Limits& party, Shop& shop, Goods& bag,
		std::vector<std::string>* known, int& money, SpellMade& made, Edition e) {
	if (id == 0 || pile.empty() || pile.size() > size_t(1 + spells::MaxMods)) return false;
	std::vector<std::string> ids;
	for (const SpellPiece& p : pile) ids.push_back(lower(p.id));
	const bool ready = ids[0].rfind("spell:", 0) == 0;
	if (!ready && ids[0].rfind("keystone:", 0) != 0) return false;
	const std::string& from0 = pile[0].from;
	if (from0 != "bag" && from0 != "shop" && from0 != "known") return false;
	if (from0 == "known" && !ready) return false;
	for (size_t i = 1; i < ids.size(); ++i)
		if (ids[i].rfind("rune:", 0) != 0 || (pile[i].from != "bag" && pile[i].from != "shop")) return false;
	const std::string spell = ids[0].substr(ready ? 6 : 9);
	if (!spells::parse(db, spell).proto) return false;
	if (!ready && !spells::modsOf(spell).empty()) return false;
	// A ready spell takes the pile alone; runes need a keystone.
	if (ready && ids.size() > 1) return false;
	// The pieces must be there: the bag's and the goods' counts, the hero's spell.
	Goods fromBag, fromShop;
	std::vector<std::string> spellsKnown = known ? *known : std::vector<std::string>();
	for (size_t i = 0; i < ids.size(); ++i) {
		if (pile[i].from == "known") {
			const auto at = std::find(spellsKnown.begin(), spellsKnown.end(), spell);
			if (!known || at == spellsKnown.end()) return false;
			spellsKnown.erase(at);
		} else {
			addGoods(pile[i].from == "bag" ? fromBag : fromShop, ids[i], 1);
		}
	}
	for (const auto& [piece, n] : fromBag)
		if (goodsCount(bag, piece) < n) return false;
	if (!fromShop.empty() && !sellsSpells(id, e)) return false;
	for (const auto& [piece, n] : fromShop)
		if (goodsCount(shop.goods, piece) < n) return false;
	std::string built = spell;
	if (!ready) {
		for (size_t i = 1; i < ids.size(); ++i) {
			const std::string code = ids[i].substr(5);
			if (!spells::constrRuneFits(db, spell, int(i - 1), code)) return false;
			built = spells::withMod(db, built, code);
		}
		if (!spells::constrBuildable(db, party, built)) return false;
	}
	// The service once on the complete result, the goods' pieces bought.
	const Coef rates = coef(id, e);
	int cost = dealPrice(db, "spell:" + built, ready ? SpellDeconstr : SpellConstr, rates);
	for (size_t i = 0; i < ids.size(); ++i)
		if (pile[i].from == "shop") cost += dealPrice(db, ids[i], SpellBuy, rates);
	if (money < cost) return false;
	money -= cost;
	for (const auto& [piece, n] : fromBag) takeGoods(bag, piece, n);
	for (const auto& [piece, n] : fromShop) takeGoods(shop.goods, piece, n);
	if (known) *known = spellsKnown;
	made = {};
	if (ready) {
		made.op = "take_apart";
		made.items.push_back("keystone:" + spells::parse(db, spell).code);
		for (const std::string& m : spells::modsOf(spell)) made.items.push_back("rune:" + m);
	} else {
		made.op = "build";
		made.items.push_back("spell:" + built);
	}
	for (const std::string& it : made.items) addGoods(bag, it, 1);
	return true;
}

bool trade(const Database& db, int id, const std::vector<std::string>& buy, const std::vector<std::string>& sell, Shop& shop,
		Goods& bag, int& money, Edition e) {
	if (!record(id, e) || buy.size() + sell.size() == 0 || buy.size() + sell.size() > size_t(MaxTradeItems)) return false;
	Shop rec = shop;
	Goods items = bag;
	int64_t purse = money;  // 64 bits, as session.gd; the result must fit the purse (AUD-68b1813)
	const Coef rates = coef(id, e);
	for (const std::vector<std::string>* entries : {&sell, &buy}) {
		for (const std::string& value : *entries) {
			const std::string item = lower(value);
			const std::string k = kind(db, item);
			const bool spellish = k == "spell" || k == "keystone" || k == "rune";
			if (!(spellish ? sellsSpells(id, e) : sellsItems(id, e)) || !tradeable(db, item)) return false;
		}
	}
	for (const std::string& value : sell) {
		const std::string item = lower(value);
		auto it = std::find_if(items.begin(), items.end(), [&item](const auto& g) { return g.first == item && g.second > 0; });
		if (it == items.end()) return false;
		if (--it->second == 0) items.erase(it);
		const std::string k = kind(db, item);
		purse += dealPrice(db, item, k == "spell" || k == "keystone" || k == "rune" ? SpellSell : Sell, rates);
		soldTo(db, rec, item);
	}
	for (const std::string& value : buy) {
		const std::string item = lower(value);
		auto it = std::find_if(rec.goods.begin(), rec.goods.end(), [&item](const auto& g) { return g.first == item; });
		if (it == rec.goods.end() || it->second <= 0) return false;
		const std::string k = kind(db, item);
		purse -= dealPrice(db, item, k == "spell" || k == "keystone" || k == "rune" ? SpellBuy : Buy, rates);
		if (--it->second <= 0) rec.goods.erase(it);
		addGoods(items, item, 1);
	}
	if (purse < 0 || purse > INT32_MAX) return false;
	money = int(purse);
	bag = items;
	shop = rec;
	return true;
}

Goods generate(const Database& db, int id, const Sold& sold, const std::map<std::string, double>& schoolMax, Pcg& rng, Edition e) {
	const Lists l = lists(db, id, sold, e);
	Goods goods;
	const std::map<std::string, const DbRow*> runes = bestRunes(l.mods);
	if (sellsItems(id, e)) {
		// Each material a pool of rand(20..50) units; ready weapons, armour
		// and quick items; blueprints rand(1..3) each; materials.
		std::vector<PoolEntry> pool;
		for (const DbRow* m : l.materials) pool.push_back({m, rand(rng, 20, 50)});
		genReady(db, goods, l.weapons, pool, templates(db, "weapon_spell_templates", l), runes, rng, true);
		genReady(db, goods, l.armors, pool, templates(db, "armor_spell_templates", l), runes, rng, true);
		genReady(db, goods, l.quick, pool, {}, runes, rng, false);
		const std::pair<const char*, const std::vector<const DbRow*>*> kinds[] = {{"weapons", &l.weapons}, {"armors", &l.armors}, {"quick_items", &l.quick}};
		for (const auto& [t, rows] : kinds)
			for (const DbRow* row : *rows)
				if (hasBlueprint(t, *row)) addGoods(goods, "bp:" + lc(Database::text(*row, "name")), rand(rng, 1, 3));
		std::vector<const DbRow*> mats = l.materials;
		const int n = rand(rng, 20, 50);
		if (n < int(mats.size())) {
			mats = shuffled(rng, mats);
			mats.resize(size_t(n));
		}
		for (const DbRow* m : mats) addGoods(goods, "material." + lc(Database::text(*m, "name")), rand(rng, 20, 50));
	}
	if (sellsSpells(id, e)) {
		// Ready spells from the templates, then the keystones rand(1..3) and the
		// runes rand(20..50) each. game.exe 0x69abe0 (GH-323): each pass clears
		// the list and builds it anew (0x69a740, a template skipped below 50),
		// up to ten passes until it holds as many as there are keystones; the
		// last pass's list is kept, also when short. No pass without the skip.
		const std::vector<Template> ts = templates(db, "spell_templates", l);
		std::vector<std::string> ready;
		for (int t = 0; t < 10; ++t) {
			ready = templateSpells(db, ts, runes, schoolMax, 50, rng);
			if (ready.size() >= l.protos.size()) break;
		}
		for (const std::string& s : ready) addGoods(goods, "spell:" + s, 1);
		for (const DbRow* row : l.protos) addGoods(goods, "keystone:" + lc(Database::text(*row, "code")), rand(rng, 1, 3));
		for (const DbRow* row : l.mods) addGoods(goods, "rune:" + lc(Database::text(*row, "code")), rand(rng, 20, 50));
	}
	return goods;
}

}  // namespace shops
}  // namespace ei
