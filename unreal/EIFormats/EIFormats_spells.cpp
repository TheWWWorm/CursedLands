#include "EIFormats_spells.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace ei {
namespace spells {

namespace {
std::string spellTrim(std::string s) {
	while (!s.empty() && std::isspace(uint8_t(s.back()))) s.pop_back();
	size_t i = 0;
	while (i < s.size() && std::isspace(uint8_t(s[i]))) ++i;
	return s.substr(i);
}

std::string spellFirstLine(const std::string& t) { return spellTrim(t.substr(0, t.find('\n'))); }
}  // namespace

std::vector<std::string> modsOf(const std::string& spell) {
	std::vector<std::string> out;
	const std::string s = lower(spellTrim(spell));
	const size_t open = s.find('{');
	if (open == std::string::npos) return out;
	std::string body = s.substr(open + 1, s.find('{', open + 1) == std::string::npos ? std::string::npos : s.find('{', open + 1) - open - 1);
	if (!body.empty() && body.back() == '}') body.pop_back();
	std::replace(body.begin(), body.end(), ',', ';');
	size_t at = 0;
	while (at <= body.size()) {
		const size_t end = std::min(body.find(';', at), body.size());
		if (end > at) out.push_back(spellTrim(body.substr(at, end - at)));
		at = end + 1;
	}
	return out;
}

std::string modTitle(const GameData& data, const std::string& code) {
	const std::string t = spellFirstLine(data.text("modifier " + lower(code)));
	if (!t.empty()) return t;
	const DbRow* row = data.db ? modRow(*data.db, code) : nullptr;
	return row && !Database::text(*row, "name").empty() ? Database::text(*row, "name") : code;
}

std::string modShortTitle(const GameData& data, const std::string& code) {
	const std::string t = spellTrim(data.text("modifier " + lower(code)));
	std::vector<std::string> lines;
	size_t at = 0;
	while (true) {
		const size_t end = t.find('\n', at);
		lines.push_back(t.substr(at, end == std::string::npos ? std::string::npos : end - at));
		if (end == std::string::npos) break;
		at = end + 1;
	}
	if (lines.size() >= 3) return spellTrim(lines.back());
	std::string up = code;
	for (char& c : up) c = char(std::toupper(uint8_t(c)));
	return up;
}

std::string title(const GameData& data, const std::string& spell) {
	if (!data.db) return spell;
	const Spell p = parse(*data.db, spell);
	const std::string t = data.text("spell " + p.code);
	std::string out = t.empty() ? p.name : spellFirstLine(t);
	std::vector<std::pair<std::string, int>> counts;
	for (const std::string& m : modsOf(spell)) {
		auto it = std::find_if(counts.begin(), counts.end(), [&m](const auto& c) { return c.first == m; });
		if (it == counts.end()) counts.push_back({m, 1});
		else ++it->second;
	}
	if (counts.empty()) return out;
	out += " (";
	for (size_t k = 0; k < counts.size(); ++k) {
		out += (k ? ", " : "") + modTitle(data, counts[k].first);
		if (counts[k].second > 1) out += " x" + std::to_string(counts[k].second);
	}
	return out + ")";
}

std::string withMod(const Database& db, const std::string& spell, const std::string& code) {
	std::string out = parse(db, spell).code + "{";
	for (const std::string& m : modsOf(spell)) out += m + ";";
	return out + lower(code) + "}";
}

namespace {
// The original's AllowsModifier (0x68be80): a rune of type 0..4 (range, targets, area, effect, duration) needs its
// flag in the prototype's "mods" (+0x78..+0x7c); the other runes always fit. `absent`: a prototype without "mods".
bool protoAllowsRune(const DbRow& proto, const DbRow& rune, bool absent) {
	const int type = int(Database::number(rune, "type", 9));
	if (type >= 5) return true;
	const auto it = proto.find("mods");
	if (it == proto.end()) return absent;
	const DbValue& v = it->second;
	if (v.kind == DbValue::Kind::Bytes) return size_t(type) < v.bytes.size() && v.bytes[size_t(type)] == 1;
	if (v.kind == DbValue::Kind::Ints) return size_t(type) < v.ints.size() && v.ints[size_t(type)] == 1;
	return absent;
}
}

bool constrRuneFits(const Database& db, const std::string& key, int runes, const std::string& code) {
	const DbRow* row = modRow(db, code);
	if (!row || runes >= MaxMods) return false;
	if (int(Database::number(*row, "type", 9)) >= 5) return true;
	const Spell p = parse(db, key);
	return p.proto && protoAllowsRune(*p.proto, *row, false);
}

Sums constrSums(const Database& db, const std::string& key, const std::vector<std::string>& runes) {
	Sums s;
	const Spell p = parse(db, key.substr(0, key.find('{')));
	if (p.proto) {
		s.complex = double(int(Database::number(*p.proto, "complex", 0)));
		s.mana = double(Database::number(*p.proto, "mana", 0));
	}
	for (const std::string& r : runes) {
		const std::string code = lower(r).rfind("rune:", 0) == 0 ? r.substr(5) : r;
		if (const DbRow* row = modRow(db, code)) {
			s.complex += double(int(Database::number(*row, "complex", 0)));
			s.mana += double(Database::number(*row, "mana", 0));
		}
	}
	return s;
}

Limits partyLimits(const std::vector<PartyHero>& heroes) {
	Limits l;
	for (const PartyHero& h : heroes) {
		l.know = std::max(l.know, int(std::lround(h.know)));
		const float units = h.maxStamina / (25.0f / h.intel);  // 523cd0: 25 / Int; Int 0 leaves no stamina
		if (std::isfinite(units) && units > 0.0f) l.stamina = std::max(l.stamina, int(units));
	}
	return l;
}

bool constrBuildable(const Database& db, const Limits& party, const std::string& spell) {
	const Spell p = parse(db, spell);
	return double(party.know) >= p.complex && party.stamina >= int(p.mana);
}

bool constantEffect(const Spell& p) {
	if (!p.proto) return false;
	const auto it = p.proto->find("mods");
	if (it == p.proto->end()) return false;
	const DbValue& v = it->second;
	if (v.kind == DbValue::Kind::Bytes) return v.bytes.size() > 3 && v.bytes[3] == 0;
	if (v.kind == DbValue::Kind::Ints) return v.ints.size() > 3 && v.ints[3] == 0;
	return false;
}

const DbRow* modRow(const Database& db, const std::string& code) {
	const std::string c = lower(code);
	for (const DbRow& r : db.table("spell_modifiers"))
		if (lower(Database::text(r, "code")) == c) return &r;
	return nullptr;
}

std::string canonicalRune(const Database& db, const std::string& id) {
	std::string native = lower(id);
	native.erase(0, native.find_first_not_of(" \t\r\n"));
	native.erase(native.find_last_not_of(" \t\r\n") + 1);
	if (native.rfind("rune.", 0) == 0 && native.size() > 5 && modRow(db, native.substr(5))) return "rune:" + native.substr(5);
	return id;
}

std::vector<int> runeIndices(const Database& db, const std::string& spell) {
	std::vector<int> out;
	const std::vector<DbRow>& rows = db.table("spell_modifiers");
	for (const std::string& code : modsOf(spell)) {
		if (int(out.size()) >= MaxMods) break;
		int n = -1;
		for (size_t k = 0; k < rows.size(); ++k)
			if (lower(Database::text(rows[k], "code")) == code) n = int(k);
		out.push_back(n);
	}
	return out;
}

SpellLight spellLight(const Spell& p) {
	SpellLight l;
	if (!p.proto) return l;
	l.r = float(Database::number(*p.proto, "red", 0));
	l.g = float(Database::number(*p.proto, "green", 0));
	l.b = float(Database::number(*p.proto, "blue", 0));
	if (std::max(l.r, std::max(l.g, l.b)) <= 0.0f) return SpellLight{};
	const float r = float(Database::number(*p.proto, "light_radius", 1.0));
	l.radius = std::fabs(r);
	l.rise = float(double(r) / std::max(double(Database::number(*p.proto, "fadeout", 1.0)), 1.0));
	return l;
}

LightProfile lightProfile(const Spell& p) {
	LightProfile lp;
	const float r = p.proto ? float(Database::number(*p.proto, "light_radius", 0.0)) : 0.0f;
	const int d = std::max(int(p.duration), 0);
	lp.speed = p.proto ? float(double(r) / std::max(double(Database::number(*p.proto, "fadeout", 1.0)), 1.0)) : 0.0f;
	lp.radius = std::fabs(r);
	const std::string& c = p.code;
	if (c == "lightning" || c == "curse_magic") {
		lp.life = 90, lp.move = 9, lp.centre = true;
	} else if (c == "inv_lit") {
		lp.life = 10, lp.move = 1, lp.dz = 2.0f;
	} else if (c == "acid_column" || c == "healing") {
		lp.life = 33, lp.move = 1, lp.raw = true;
	} else if (c == "firewall" || c == "litnwall" || c == "acid_fog") {
		lp.life = d + 83, lp.move = d + 3, lp.dz = 1.0f;
		lp.radius = float(p.radius + double(r));
	} else if (c == "fireworks") {
		lp.life = d + 82, lp.move = d + 2, lp.dz = 1.0f;
	} else if (c == "clairvoyence") {
		lp.life = d + 2, lp.dz = 1.0f, lp.radius = float(p.radius);
	} else if (c == "teleport") {
		lp.life = std::max(d, 1) + 33, lp.dz = -0.2f;
	}
	return lp;
}

float lightHeight(const LightProfile& lp, float start, int age) {
	const int steps = lp.move >= 0 ? std::max(age - std::max(lp.move, 1) + 1, 0) : 0;
	float h = start;
	for (int i = 0; i < steps; ++i) h = h + lp.speed;
	return h;
}

int hitLightTicks(const std::string& code) {
	if (code == "arrow" || code == "acid_ray") return 37;
	return code == "fireball" ? 38 : 0;
}

Spell parse(const Database& db, const std::string& spell) {
	Spell p;
	p.id = lower(spellTrim(spell));
	p.code = spellTrim(p.id.substr(0, p.id.find('{')));
	if (const size_t open = p.id.find('{'); open != std::string::npos) {
		std::string body = p.id.substr(open + 1);
		if (!body.empty() && body.back() == '}') body.pop_back();
		std::replace(body.begin(), body.end(), ',', ';');
		size_t at = 0;
		while (at <= body.size()) {
			const size_t end = std::min(body.find(';', at), body.size());
			if (end > at) p.mods.push_back(body.substr(at, end - at));
			at = end + 1;
		}
	}
	p.proto = play::spellPrototype(db, p.code);
	const DbRow* pr = p.proto;
	auto num = [pr](const char* col, double fallback) { return pr ? double(Database::number(*pr, col, float(fallback))) : fallback; };
	std::string name = pr ? Database::text(*pr, "name") : std::string();
	if (name.empty() && !p.code.empty()) {
		name = p.code;
		name[0] = char(std::toupper(uint8_t(name[0])));
	}
	p.name = name;
	p.subtype = pr ? lower(Database::text(*pr, "subtype")) : std::string();
	p.mana = num("mana", 10);
	p.range = num("range", 10);
	p.speed = num("speed", 0) > 0.0 ? num("speed", 0) : 5.0;
	p.area = num("area", 0);
	p.effect = num("effect", 5);
	p.duration = num("duration", 10);
	p.targets = int(num("targets", 1));
	p.complex = num("complex", 0);
	p.price = num("price", 0);
	const int target = int(num("target", 117));
	p.point = target == TargetPoint;
	p.flags = target == 117 ? 0x10000000u : target == 116 ? 0x20000000u : 0u;
	for (const std::string& raw : p.mods) {
		const std::string m = spellTrim(raw);
		const DbRow* row = modRow(db, m);
		if (!row || m.empty()) continue;
		// ACC-8375b38: the original's text spells (CreateSpellFromText 0x688ff0 -> AddModifier 0x684260) skip a
		// rune the prototype does not allow and still make the spell; the stock Enlarge and Shrink potions'
		// "e2" (items.idb) is one. `mods` keeps the text as written.
		if (pr && !protoAllowsRune(*pr, *row, true)) continue;
		const double v = Database::number(*row, "value", 0);
		switch (m[0]) {
		case 'a': p.area = std::max(0.0, p.area + v * num("area", 0)); break;
		case 'e': p.effect = std::max(0.0, p.effect + v * num("effect", 0)); break;
		case 'r': p.range = std::max(0.0, p.range + v * num("range", 0)); break;
		case 'm': p.mana = std::max(0.0, p.mana + v * num("mana", 0)); break;
		case 'd': p.duration = std::max(0.0, p.duration + double(int(v * num("duration", 0)))); break;
		case 't': p.targets += int(v * num("targets", 0)); break;
		case 'f': {
			const char k = m.size() > 1 ? m[1] : ' ';
			p.filter |= k == 'e' ? 2u : k == 'f' ? 1u : k == 'g' ? 8u : k == 'h' ? 4u : k == 'l' ? 0x20u : k == 'o' ? 0x10u : 0u;
			break;
		}
		case 'i': {
			const char k = m.size() > 1 ? m[1] : ' ';
			p.flags |= k == 'c' ? 0x20000u : k == 't' ? 0x10000u : 0u;
			break;
		}
		default: break;
		}
		p.mana += Database::number(*row, "mana", 0);
		p.complex += Database::number(*row, "complex", 0);
		p.price += Database::number(*row, "price", 0);
	}
	p.radius = p.area > 0.0 ? std::sqrt(p.area / 3.14159265358979323846) : 0.0;
	p.mana = std::max(p.mana, num("mana", 0));
	return p;
}

std::string school(const std::string& subtype) {
	if (subtype == "fire" || subtype == "lightning" || subtype == "acid") return "elemental";
	if (subtype == "illusion" || subtype == "divination") return "sense";
	if (subtype == "enchantments" || subtype == "healing" || subtype == "domination") return "astral";
	return subtype;
}

std::string perkSubtype(const std::string& subtype) {
	if (subtype == "divination") return "illusion";
	if (subtype == "healing" || subtype == "domination") return "enchantments";
	return subtype;
}

double knowledge(const Database& db, const play::Training& t, float intel, const std::string& subtype, const std::array<float, 3>& bonuses) {
	const std::string s = school(subtype);
	double level = 0;
	for (int k = 0; k < play::SkillCount; ++k)
		if (s == play::SkillList[k]) {
			level = t.skills[size_t(k)];
			if (k >= 3 && k <= 5) level += bonuses[size_t(k - 3)];
		}
	// 0x527eb0 maps the subtype first (divination 4 -> illusion 3; healing 6 and domination 7 -> enchantments 5)
	// and reads that subtype's perk rank: the illusion and enchantments perks count for their whole school, and
	// the inactive divination, healing and domination perks never do (GitHub #135).
	const std::string perk = perkSubtype(subtype);
	return level + double(play::perkBest(db, t.perks, perk)) + double(intel) - 25.0;
}

// 0x6100a0, 0x6188a0 and 0x617a10 compare the truncated maximum stamina with the truncated cast cost:
// the prototype's mana times 25 / intelligence (0x523cd0), the cost a cast takes (castCost), not the base mana
// (GitHub #321: intelligence 24, mana 50 and a maximum of 51 is not castable; intelligence 30 lets mana 8 fit in 7).
static int staminaNeed(const Spell& p, float intel) {
	const float cost = castCost(p.mana, intel, true);
	return std::isfinite(cost) ? int(cost) : std::numeric_limits<int>::max();
}

int schoolSkill(double knowledge) { return int(std::nearbyint(float(knowledge))); }

bool usableBy(const Database& db, const play::Training& t, float intel, float maxStamina, const std::string& spell, const std::array<float, 3>& bonuses) {
	const Spell p = parse(db, spell);
	return p.proto && schoolSkill(knowledge(db, t, intel, p.subtype, bonuses)) >= p.complex && int(maxStamina) >= staminaNeed(p, intel);
}

bool castNoticed(const Spell& p) { return !p.proto || Database::number(*p.proto, "type_id", 0) != 1; }

std::vector<Unmet> unmet(const Database& db, const play::Training& t, float intel, float maxStamina, const std::string& spell, const std::array<float, 3>& bonuses) {
	std::vector<Unmet> out;
	const Spell p = parse(db, spell);
	if (!p.proto) return out;
	const int know = schoolSkill(knowledge(db, t, intel, p.subtype, bonuses));
	if (know < p.complex) out.push_back({school(p.subtype), know, int(std::ceil(p.complex))});
	if (const int need = staminaNeed(p, intel); int(maxStamina) < need) out.push_back({std::string(), int(maxStamina), need});
	return out;
}

float castCost(double mana, float intel, bool party) {
	if (!party) return 0.0f;
	return intel > 0.0f ? float(mana * 25.0 / double(intel)) : std::numeric_limits<float>::infinity();
}

CastPlan castPlan(double protoActions, float casterActions, int frames, int hitFrame, float animSpeed, float clipSeconds) {
	CastPlan plan;
	const int c = int(std::lround(protoActions * 15.0 / double(std::max(1.0f, casterActions))));
	if (hitFrame < 0) {
		plan.fire = std::max(1, int(std::lround(double(clipSeconds) * 0.5 / double(play::LogicTick))));
		return plan;
	}
	const float k = animSpeed != 0.0f ? animSpeed : 1.0f;
	const int l = int(float(frames) / k), h = int(float(hitFrame) / k);
	if (l < c) {
		plan.fire = std::max(1, h + c - l);
		plan.hold = c - l;
	} else {
		plan.fire = std::max(1, h);
	}
	return plan;
}

int damageType(const std::string& code) {
	static const char* const fire[] = {"arrow", "fireball", "firewall", "campfire", "rick_magic"};
	static const char* const lightning[] = {"lightning", "inv_lit", "litnwall", "curse_magic"};
	static const char* const acid[] = {"acid_ray", "acid_column", "acid_fog"};
	for (const char* c : fire) if (code == c) return 3;
	for (const char* c : acid) if (code == c) return 4;
	for (const char* c : lightning) if (code == c) return 5;
	return -1;
}

Delivery delivery(const std::string& code) {
	if (damageType(code) < 0) return Delivery::Effect;
	if (code == "arrow" || code == "acid_ray" || code == "rick_magic") return Delivery::Missile;
	if (code == "fireball" || code == "inv_lit" || code == "acid_column") return Delivery::Area;
	if (code == "firewall" || code == "litnwall" || code == "acid_fog" || code == "campfire") return Delivery::Lasting;
	return Delivery::Instant;
}

bool offensive(const Database& db, const std::string& spell) {
	const Spell p = parse(db, spell);
	if (!p.proto) return false;
	if (!Database::text(*p.proto, "script").empty()) return Database::number(*p.proto, "offensive", 0) != 0;
	if (p.code == "rick_magic" || p.code == "curse_magic") return true;
	const std::vector<DbRow>& rows = db.table("spell_prototypes");
	const long index = long(p.proto - rows.data());
	static const int list[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 17, 19, 25, 30, 32, 34, 36, 38};
	for (int i : list) if (index == i) return true;
	return false;
}

SpellHit spellHit(double effect, double duration, float armour, float protection, float absorption, float minimumFraction) {
	SpellHit h;
	h.power = float(effect);
	if (int(duration) > 1) {
		h.af = float(4.0 / duration);
		h.power *= h.af;
	}
	h.damage = std::max(std::max(h.power, 0.0f) * minimumFraction, h.power - (armour + protection) * h.af * absorption);
	return h;
}

bool splitsByDuration(const std::string& code) {
	return code == "fireball" || code == "inv_lit" || code == "acid_column" || code == "firewall" || code == "litnwall"
		|| code == "acid_fog" || code == "campfire";
}

int fireballTicks(float distance, float range) {
	const volatile float d = distance, r = range > 0.0f ? range : 5.0f;
	const volatile float v = d / r * 15.0f;
	const double lower = std::floor(double(v)), fraction = double(v) - lower;
	const long l = long(lower);
	const long ticks = fraction < 0.5 || (fraction == 0.5 && l % 2 == 0) ? l : l + 1;
	return int(std::max(1L, ticks));
}

bool passesFilter(uint32_t mask, bool haveCaster, bool hostile, const std::string& figure) {
	if ((mask & 0xffffu) == 0) return true;
	if (haveCaster && (((mask & 1u) && hostile) || ((mask & 2u) && !hostile))) return false;
	const std::string f = lower(figure);
	if ((mask & 4u) && (f == "unhuma" || f == "unhufe")) return false;
	if ((mask & 8u) && f == "unmogo") return false;
	if ((mask & 0x10u) && (f == "unorma" || f == "unorfe")) return false;
	if ((mask & 0x20u) && f == "unmoli") return false;
	return true;
}

Lasting lastingStart(const std::string& code, int duration) {
	Lasting l;
	l.counter = duration;
	l.left = code == "campfire" ? -2 : -1;
	return l;
}

bool lastingTick(Lasting& l, bool& strike, bool& ownerOnly) {
	strike = ownerOnly = false;
	if ((l.left == -1 && l.counter < 0) || l.left == 0) return false;
	if ((l.counter & 3) == 0) {
		strike = true;
		ownerOnly = l.hit;
		l.hit = l.left == -1;
	}
	l.counter = l.left == -1 ? l.counter - 1 : l.counter + 1;
	if (l.left > 0) --l.left;
	return true;
}

float spellLayersWear(float amount, const std::vector<std::array<float, 7>>& layers, int type, float af, float share,
		std::vector<float>& wear, float& absorbed, float minimum) {
	float d = amount;
	wear.assign(layers.size(), 0.0f);
	for (size_t k = 0; k < layers.size(); ++k) {
		if (d <= minimum) break;
		d = std::max(minimum, d - (type >= 0 && type < 7 ? layers[k][size_t(type)] : 0.0f) * af);
		wear[k] = std::max(d, 0.0f) * share;
	}
	absorbed += (amount - d) * share;
	return d;
}

int castPick(const std::vector<CastCandidate>& pool, float px, float py, float pz, std::vector<int>* passedDead) {
	int pick = -1;
	float best = 1.0e38f;
	for (int i = 0; i < int(pool.size()); ++i) {
		const CastCandidate& u = pool[size_t(i)];
		if (u.dead) {
			if (passedDead) passedDead->push_back(i);
			continue;
		}
		if (u.target) return i;
		const float dx = px - u.x, dy = py - u.y, dz = pz - u.groundZ;
		const float d = dx * dx + dy * dy + dz * dz;
		if (std::isnan(d) || std::isnan(best) || d < best) {
			best = d;
			pick = i;
		}
	}
	return pick;
}

int lastingTicksLeft(const Lasting& l) {
	if (l.left == -1) return std::max(0, l.counter + 1);
	return l.left < -1 ? -1 : l.left;
}

std::array<float, 2> wallDirection(float dx, float dy) {
	const double len = std::sqrt(double(dx) * dx + double(dy) * dy);
	if (len <= 0.0) return {1.0f, 0.0f};
	return {float(dx / len), float(dy / len)};
}

float strength(const Spell& p) {
	const double base = p.proto ? Database::number(*p.proto, "effect", 0) : 0.0;
	if (base == 0.0) return 1.0f;
	const double r = std::clamp(p.effect / base, 1.0, 8.0);
	return float(std::pow(r, double(0.33000001311302185f)) - double(0.2f));
}

float fireballSize(double radius, double protoArea, float effectSize) {
	const double ratio = protoArea != 0.0 ? double(float(radius * radius * double(3.1415927410125732f) / protoArea))
		: (radius != 0.0 ? 8.0 : 1.0);
	const float area = float(std::pow(std::clamp(ratio, 1.0, 8.0), double(0.33000001311302185f)) - double(0.2f));
	return std::max(effectSize, area);
}

float fireballSpeed(float dx, float dy, float range) {
	const float len = std::sqrt(dx * dx + dy * dy);
	if (len <= 0.0f) return 0.0f;
	const double r = range > 0.0f ? double(range) : 5.0;
	const float scale = float(r * 0.06666667014360428 / double(len));
	const float sx = dx * scale, sy = dy * scale;
	return std::sqrt(sx * sx + sy * sy);
}

Vec3 fireballStep(const Vec3& pos, const Vec3& to, float speed, float clearance, const GroundFn& ground) {
	const float dx = to.x - pos.x, dy = to.y - pos.y;
	const float distance = std::sqrt(dx * dx + dy * dy);
	if (distance <= 0.0f) return pos;
	const float fraction = speed / std::max(distance, speed);
	Vec3 at{pos.x + dx * fraction, pos.y + dy * fraction, pos.z + (to.z - pos.z) * fraction};
	const float offset = to.z - ground(to.x, to.y);
	at.z = std::max(at.z, ground(at.x, at.y) + std::min(offset, clearance));
	return at;
}

Vec3 missileFlight(const Vec3& pos, const Vec3& dest, int update, float clearance, const GroundFn& ground, bool& arrived, bool& expired) {
	const float dx = dest.x - pos.x, dy = dest.y - pos.y, dz = dest.z - pos.z;
	arrived = std::sqrt(dx * dx + dy * dy) < MissileStep;
	expired = !arrived && missileExpired(update);
	if (arrived) return dest;
	if (expired) return pos;
	const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
	Vec3 at{pos.x + dx / len * MissileStep, pos.y + dy / len * MissileStep, pos.z + dz / len * MissileStep};
	at.z = std::max(at.z, ground(at.x, at.y) + clearance);
	return at;
}

SpellSoundPlan spellSoundPlan(const std::string& code) {
	SpellSoundPlan p;
	using L = SpellSoundPlan::Loop;
	if (code == "arrow" || code == "rick_magic" || code == "acid_ray") {
		p.dir = code == "acid_ray" ? "Acidray" : "Firearrow";
		p.start = p.end = true;
		p.loop = L::Missile;
	} else if (code == "lightning" || code == "curse_magic") {
		p.dir = "lightning";
		p.start = true;
	} else if (code == "fireball") {
		p.dir = "Fireball";
		p.start = p.end = true;
		p.loop = L::Line;
	} else if (code == "inv_lit") {
		p.dir = "InvokeLight";
		p.start = p.startAtPoint = true;
		p.minM = p.maxM = 1000.0f;  // heard everywhere
	} else if (code == "acid_column") {
		p.dir = "Acidcolumn";
		p.start = p.startAtPoint = true;
	} else if (code == "firewall" || code == "litnwall" || code == "acid_fog") {
		p.dir = code == "firewall" ? "Firewall" : code == "litnwall" ? "Lightwall" : "poison";
		p.start = p.end = code != "litnwall";
		p.startAtPoint = true;
		p.loop = L::Lasting;
	} else if (code == "vision_fog") {
		// AUD-6700645: magic\VisionFog\start.wav at the target, for every caster (case 0x17).
		p.dir = "VisionFog";
		p.targets = true;
	} else if (code == "healing" || code == "charm") {
		// AUD-76717a7: Charm plays magic\Charm\start.wav on the tamed target, as Healing on its target.
		p.dir = code == "charm" ? "Charm" : "Healing";
		p.targets = true;
	}
	return p;
}

int fireballSoundTicks(float distance, float range) {
	const double r = std::max(double(range), 1.0);
	return std::max(1, int(std::lround(double(distance) / r * 15.0)) - 2);
}

bool fireballSoundLoops(float distance, float range) {
	return double(distance) >= 1.25 * std::max(double(range), 1.0) * 0.0667;
}

bool buffOf(const std::string& code, float power, int ticks, bool spellAttacker, std::string& name, Buff& out) {
	out = Buff();
	out.ticks = ticks;
	out.value = power;
	name = code;
	if (code == "regeneration") out.regenMul = power;
	else if (code == "strength") { out.dmgMul = 1.0f + 0.003f * power; out.hpMul = 1.0f + 0.005f * power; }
	else if (code == "weak") { out.dmgMul = 1.0f / (1.0f + 0.003f * power); out.hpMul = 1.0f / (1.0f + 0.005f * power); }
	else if (code == "speed") out.actionsAdd = power;
	else if (code == "slow") out.actionsAdd = -power;
	else if (code == "prot_fire" || code == "prot_electro" || code == "prot_acid") {
		out.resist = code == "prot_fire" ? "fire" : code == "prot_electro" ? "lightning" : "acid";
		out.armor = power;
	} else if (code == "antimagic") { out.resist = "all"; out.armor = power; }
	else if (code == "stun") out.stun = true;
	else if (code == "enlarge" || code == "shrink") {}
	else if (code == "feeblemind") out.noCast = !spellAttacker;
	else if (code == "invisibility") { name = "invisible"; out.detect = 0; out.detectAdd = -power * 0.01f; }
	else if (code == "lichdom") { out.detect = 2; out.detectAdd = -power; }
	else if (code == "silence") { out.detect = 3; out.detectAdd = -power; }
	else if (code == "stench") { out.detect = 4; out.detectAdd = power; }
	else if (code == "eagle_sight" || code == "infravision" || code == "detect_life") {
		out.sense = code == "eagle_sight" ? 0 : code == "infravision" ? 1 : 2;
		out.senseAdd = power;
	} else {
		name.clear();
		return false;
	}
	return true;
}

float buffDamageMul(const Buffs& b) {
	float m = 1.0f;
	for (const auto& [k, v] : b) m *= v.dmgMul;
	return m;
}

float buffHpMul(const Buffs& b) {
	float m = 1.0f;
	for (const auto& [k, v] : b) m *= v.hpMul;
	return m;
}

float buffActionsAdd(const Buffs& b) {
	float a = 0.0f;
	for (const auto& [k, v] : b) a += v.actionsAdd;
	return a;
}

float buffRegenMul(const Buffs& b) {
	// PAR-7750584: a boost applies only when positive (ei-rebuild unit_vitals.cpp:190-192 `if (boost > 0.0f)`), so a
	// Regeneration of power 0 leaves the natural regeneration as it is (before: it stopped it).
	float m = 1.0f;
	for (const auto& [k, v] : b)
		if (v.regenMul > 0.0f) m *= v.regenMul;
	return m;
}

bool buffSilenced(const Buffs& b) { return b.count("silence") != 0; }

bool buffStunned(const Buffs& b) {
	for (const auto& [k, v] : b) if (v.stun) return true;
	return false;
}

bool buffNoCast(const Buffs& b) {
	for (const auto& [k, v] : b) if (v.noCast) return true;
	return false;
}

float buffSense(const Buffs& b, int i) {
	float add = 0.0f;
	for (const auto& [k, v] : b) if (v.sense == i) add = std::max(add, v.senseAdd);
	return add;
}

float figureStealth(const Buffs& b) {
	return b.count("invisible") ? 0.5f : 0.0f;
}

bool stealthDrops(int x, int y, float stealth) {
	static const float bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
	if (stealth <= 0.0f) return false;
	return (bayer[(x & 3) + (y & 3) * 4] + 0.5f) / 16.0f < stealth;
}

float buffDetect(const Buffs& b, int i) {
	float lo = 0.0f, hi = 0.0f;
	for (const auto& [k, v] : b) {
		if (v.detect != i) continue;
		lo = std::min(lo, v.detectAdd);
		hi = std::max(hi, v.detectAdd);
	}
	return lo + hi;
}

float buffProtection(const Buffs& b, const std::string& school) {
	float p = 0.0f;
	for (const auto& [k, v] : b) if (v.resist == school || v.resist == "all") p = std::max(p, v.armor);
	return p;
}

namespace {
// The kind's acting copy: the largest value; the newest (last) among equals.
Buff stackOf(std::vector<Buff> copies) {
	size_t top = 0;
	for (size_t i = 1; i < copies.size(); ++i)
		if (!(copies[i].value < copies[top].value)) top = i;
	Buff acting = copies[top];
	copies.erase(copies.begin() + std::ptrdiff_t(top));
	acting.held = std::move(copies);
	return acting;
}
// Copies in the order they were added (the acting copy's place among them is not kept; only the newest-among-
// equals choice reads the order, and the acting copy stays the newest of its value).
std::vector<Buff> copiesInOrder(const Buff& kind) {
	std::vector<Buff> out = kind.held;
	Buff self = kind;
	self.held.clear();
	out.push_back(std::move(self));
	return out;
}
}  // namespace

std::vector<Buff> buffCopies(const Buff& kind) {
	std::vector<Buff> out = copiesInOrder(kind);
	std::rotate(out.rbegin(), out.rbegin() + 1, out.rend());
	return out;
}

bool renews(int oldTicks, float oldValue, float oldStrength, bool oldEnding,
            int ticks, float value, float strength, bool ending) {
	return ticks > 1 && oldTicks <= ticks && oldEnding == ending && !(value < oldValue) &&
		std::fabs(oldStrength - strength) < 0.001f;
}

void addBuff(Buffs& b, const std::string& name, const Buff& copy) {
	Buff added = copy;
	added.held.clear();
	const auto it = b.find(name);
	if (it == b.end()) {
		b[name] = added;
		return;
	}
	std::vector<Buff> copies = copiesInOrder(it->second);
	if (added.ticks > 1) {
		copies.erase(std::remove_if(copies.begin(), copies.end(), [&](const Buff& e) {
			return renews(e.ticks,e.value,e.strength,e.ending,added.ticks,added.value,added.strength,added.ending);
		}), copies.end());
	}
	copies.push_back(added);
	it->second = stackOf(std::move(copies));
}

void restoreBuffCopy(Buffs& b, const std::string& name, const Buff& copy) {
	Buff added = copy;
	added.held.clear();
	const auto it = b.find(name);
	if (it == b.end()) {
		b[name] = added;
		return;
	}
	std::vector<Buff> copies = copiesInOrder(it->second);
	copies.push_back(added);
	it->second = stackOf(std::move(copies));
}

float buffTypeProtection(const Buffs& b, int damageType) {
	switch (damageType) {
	case 3: return buffProtection(b, "fire");
	case 4: return buffProtection(b, "acid");
	case 5: return buffProtection(b, "lightning");
	default: return 0.0f;
	}
}

bool buffEndsThisTick(const Buffs& b) {
	for (const auto& [name, kind] : b) {
		if (int32_t(uint32_t(kind.ticks) - 1u) <= 0) return true;
		for (const Buff& c : kind.held) if (int32_t(uint32_t(c.ticks) - 1u) <= 0) return true;
	}
	return false;
}

std::vector<std::string> tickBuffs(Buffs& b, bool* changed) {
	std::vector<std::string> ended;
	for (auto it = b.begin(); it != b.end();) {
		std::vector<Buff> copies = copiesInOrder(it->second);
		const size_t before = copies.size();
		for (Buff& c : copies) c.ticks = int32_t(uint32_t(c.ticks) - 1u);
		copies.erase(std::remove_if(copies.begin(), copies.end(), [](const Buff& c) { return c.ticks <= 0; }), copies.end());
		if (copies.empty()) {
			ended.push_back(it->first);
			if (changed) *changed = true;
			it = b.erase(it);
			continue;
		}
		const float wasValue = it->second.value;
		it->second = stackOf(std::move(copies));
		if (changed && (it->second.held.size() + 1 != before || it->second.value != wasValue)) *changed = true;
		++it;
	}
	return ended;
}

int magicFxType(const std::string& code) {
	static const std::map<std::string, int> types = {{"prot_fire", 0x2017}, {"prot_electro", 0x2016}, {"prot_acid", 0x2015},
		{"eagle_sight", 0x2044}, {"infravision", 0x2045}, {"detect_life", 0x2046}, {"silence", 0x204c}, {"stench", 0x2013},
		{"antimagic", 0x201a}, {"regeneration", 0x2048}, {"feeblemind", 0x2049}, {"speed", 0x204b}, {"slow", 0x204a},
		{"lichdom", 0x2018}, {"strength", 0x201b}, {"weak", 0x201b}};
	const auto it = types.find(code);
	return it == types.end() ? 0 : it->second;
}

bool magicEffectShown(const std::string& code) {
	return magicFxType(code) != 0 || code == "invisibility" || code == "stun" || code == "enlarge" || code == "shrink";
}

std::string effectSoundDir(const std::string& code) {
	static const std::map<std::string, std::string> dirs = {{"prot_fire", "Fireshield"}, {"prot_electro", "Lightsheild"},
		{"prot_acid", "PoisonShield"}, {"eagle_sight", "Eaglesight"}, {"infravision", "Infravision"}, {"detect_life", "Detectlife"},
		{"invisibility", "Invisibility"}, {"silence", "Silence"}, {"lichdom", "Lichdom"}, {"stun", "Stun"}, {"antimagic", "Antimagic"},
		{"strength", "Strengthen"}, {"weak", "Weaken"}, {"regeneration", "Regeneration"}, {"feeblemind", "FeebleMind"},
		{"speed", "Speed"}, {"slow", "Slow"}, {"enlarge", "Enlarge"}, {"shrink", "Shrink"}};
	const auto it = dirs.find(code);
	return it == dirs.end() ? std::string() : it->second;
}

bool effectWarns(int ticksLeft, bool named) {
	return named && ticksLeft < 30;
}

float buffGirth(const Buffs& b) {
	return float(int(b.count("strength")) - int(b.count("weak")));
}

float buffSize(const Buffs& b) {
	return float(int(b.count("enlarge")) - int(b.count("shrink")));
}

Vec3 buffComplexion(Vec3 base, bool character, const Buffs& b) {
	return effectComplexion(base, character, buffGirth(b), buffSize(b));
}

Vec3 effectComplexion(Vec3 base, bool character, float girth, float size) {
	const float delta = (girth + size) * 0.4f;
	if (delta == 0.0f) return base;
	base.y = std::max(0.0f, base.y + delta);
	if (size != 0) base.x = std::max(0.0f, base.x + delta);
	if (size != 0 || !character) base.z = std::max(0.0f, base.z + delta);
	return base;
}

float spellLayers(float amount, const std::vector<std::array<float, 7>>& layers, int type, float af, float minimum) {
	float d = amount;
	for (const std::array<float, 7>& l : layers) {
		if (d <= minimum) break;
		d = std::max(minimum, d - (type >= 0 && type < 7 ? l[size_t(type)] : 0.0f) * af);
	}
	return d;
}

}  // namespace spells
}  // namespace ei
