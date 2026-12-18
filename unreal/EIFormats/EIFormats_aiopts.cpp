#include "EIFormats_aiopts.h"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "EIFormats_spells.h"

namespace ei {
namespace aiopts {

namespace {
// GameUnit._fistp: the x87 store, round half to even.
int fistp(double v) { return int(std::nearbyint(v)); }
// GDScript roundi: half away from zero.
int roundi(double v) { return int(std::lround(v)); }
float dist(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
}  // namespace

int optionType(int spellIndex) {
	switch (spellIndex) {
	case 0: case 1: case 2: case 40: case 41: return 1;
	case 3: case 4: case 5: return 2;
	case 6: case 7: case 8: return 3;
	case 25: case 30: case 32: return 4;
	case 9: case 10: case 11: case 26: case 29: return 5;
	case 12: case 13: case 14: case 15: case 16: case 17: case 31: case 33: return 6;
	case 24: return 7;
	default: return 8;
	}
}

namespace {
Option weaponOption(const UnitInfo& u) {
	Option w;
	for (int t = 0; t < 7; ++t) w.v[size_t(t)] = roundi(double(u.weaponDamage) * double(u.damageTypes[size_t(t)]));
	return w;
}
void setPower(Options& os) {
	os.power = 0.0f;
	for (const Option& o : os.a) {
		const int m = *std::max_element(o.v.begin(), o.v.end());
		os.power = std::max(os.power, o.type == 0 ? float(m) : o.type <= 3 ? 1.3f * float(m) : 1.0f);
	}
}
}

Options options(const Database& db, const UnitInfo& u) {
	Options os;
	os.hero = u.hero;
	os.scripted = u.scripted;
	os.weaponTypeId = u.weaponTypeId;
	const bool only16 = u.weaponTypeId == 16;
	// 0x5cef28: named characters take the weapon-only branch before the type-16 check.
	const bool weaponOnly = u.hero || u.scripted;
	if (!only16 || weaponOnly) os.a.push_back(weaponOption(u));
	if (!weaponOnly) {
		const std::vector<DbRow>& rows = db.table("spell_prototypes");
		for (std::string id : u.spells) {
			id.erase(0, id.find_first_not_of(" \t"));
			id.erase(id.find_last_not_of(" \t") + 1);
			std::transform(id.begin(), id.end(), id.begin(), [](unsigned char c) { return char(std::tolower(c)); });
			if (id.empty()) continue;
			const spells::Spell sp = spells::parse(db, id);
			const int idx = sp.proto && !rows.empty() ? int(sp.proto - rows.data()) : -1;
			const int ty = optionType(idx);
			if (ty == 8) continue;
			Option o;
			o.type = ty;
			o.slot = id;
			o.idx = idx;
			if (ty <= 3) {
				// DAMAGE_SCHOOLS by code, else the subtype; DAMAGE_TYPE_INDEX, else general (6).
				int t = spells::damageType(sp.code);
				if (t < 0) t = sp.subtype == "fire" ? 3 : sp.subtype == "acid" ? 4 : sp.subtype == "lightning" ? 5 : 6;
				o.v[size_t(t)] = int(sp.effect);
			}
			o.range = only16 ? u.attackRange : float(sp.range);
			o.n1 = std::max(sp.targets, 1) - 1;
			o.radius = float(sp.radius);
			o.dur = int(sp.duration);
			o.effect = float(sp.effect);
			o.point = sp.point;
			o.key = sp.code == "invisibility" ? std::string("invisible") : sp.code;
			(ty <= 4 ? os.a : os.b).push_back(o);
		}
	}
	setPower(os);
	return os;
}

Options refreshWeapon(const Database& db, const Options& built, const UnitInfo& u) {
	if (built.hero != u.hero || built.scripted != u.scripted || built.weaponTypeId != u.weaponTypeId) return options(db, u);
	Options os = built;
	if (!os.a.empty() && os.a[0].type == 0 && os.a[0].slot.empty()) os.a[0] = weaponOption(u);
	setPower(os);
	return os;
}

int healingMax(float maxHp, const std::vector<float>& severedLethal) {
	const float mx = float(fistp(maxHp));
	float missing = 0.0f;
	for (float l : severedLethal) missing += mx * l;
	return fistp(float(mx - missing));
}

int damage(const Option& o, const std::array<int, 7>& armour) {
	int d = 0;
	// 0x522ae0: each channel's difference is taken in 16 bits and dropped when its sign bit is set (AUD-7657fc9).
	for (size_t t = 0; t < 7; ++t) {
		const uint16_t w = uint16_t(o.v[t] - armour[t]);
		if (!(w & 0x8000)) d += w;
	}
	return d & 0xffff;
}

int protectedType(const std::string& key) {
	return key == "prot_fire" ? 3 : key == "prot_acid" ? 4 : key == "prot_electro" ? 5 : -1;
}

float score(const Caster& u, const Candidate& c, const Option& o, const std::vector<Candidate>& list, bool isCurrent, float thr, float targetBonus) {
	// ai.gd _score: in Trials a spell the unit cannot cast does not displace its usable weapon every decision tick
	// (Port audit AUD-b8d7909). The campaign keeps the original's deferred rejection.
	if (u.trialsBudget && u.cannotCast && o.type > 0) return NoScore;
	const float bonus = isCurrent ? 10.0f : 0.0f;
	const int n = int(list.size());
	const int k = o.n1;
	float s = 0.0f;
	int dd = 0;
	switch (o.type) {
	case 0:
		dd = damage(o, c.armour);
		s = bonus + float(dd);
		break;
	case 1:
		dd = damage(o, c.armour);
		s = 1.3f * float(dd) + bonus + 3.0f + float(dd * std::min(n - 1, k));
		break;
	case 2:
	case 3: {
		if (o.type == 3 && c.walking) return NoScore;
		const float r2 = o.radius * o.radius;
		for (const Candidate& e : list) {
			// 0x5cf9a0 measures in extended precision against the float radius squared (AUD-468eed9).
			const double dx = double(e.pos.x) - double(c.pos.x), dy = double(e.pos.y) - double(c.pos.y);
			if (dx * dx + dy * dy <= double(r2)) dd += damage(o, e.armour);
		}
		dd &= 0xffff;
		// Trials budget a wall's whole-life damage at 0.65 of one hit; repeating it for every tick made casters favour
		// weak walls over bolts (ai.gd, AUD-7dde3af).
		if (o.type == 3) dd = u.trialsBudget ? int(std::lround(double(dd) * 0.65)) : (((o.dur / 4) >> 1) * dd) & 0xffff;
		s = 1.3f * float(dd) + bonus + 3.0f + float(dd * std::min(n, k));
		break;
	}
	case 4:
	case 5:
	case 6:
		if (std::find(c.effects.begin(), c.effects.end(), o.key) != c.effects.end()) return NoScore;
		// Trials show the whole opposing formation: night sight and quieter steps do not help an open fight, and a
		// protection earns its cast only against an opponent who deals that damage (ai.gd, AUD-7dde3af).
		if (u.trialsBudget && (o.key == "infravision" || o.key == "silence")) return NoScore;
		if (u.trialsBudget) {
			const int guarded = protectedType(o.key);
			if (guarded >= 0 && !(u.enemySchools & (1u << guarded))) return NoScore;
		}
		s = bonus + 1.0f + float(std::min(n - 1, k));
		break;
	case 7: {
		const int eff = c.healMax;
		const int hp = fistp(c.hp);
		if (hp > eff - 2) return NoScore;
		// Trials healers keep attacking after light wounds: no self-heal above half the healing maximum (ai.gd,
		// AUD-7dde3af). Ally support and the campaign keep the original's priorities.
		if (u.trialsBudget && u.selfId >= 0 && c.id == u.selfId && hp * 2 > eff) return NoScore;
		if (3 * hp < eff) {
			s = 3.0f * c.power + (u.hp >= u.maxHp ? c.power : 0.0f);
		} else {
			s = bonus + 5.0f + 2.0f * float(std::min(n - 1, k));
		}
		break;
	}
	default:
		return NoScore;
	}
	// Arena's bounded Hunter preference precedes threshold/distance handling;
	// invalid options above retain NoScore and cannot be revived by the bonus.
	if (o.type <= 3) s += targetBonus;
	if (s < thr) return s;
	const float d = dist(u.pos, c.pos);
	if (o.type <= 4) {
		if (u.trialsBudget && o.type <= 3) {
			// Godot ai.gd: finishing bonus follows the initial threshold gate.
			const float reach = o.type == 0 ? c.weaponReach : o.range;
			s -= 25.0f * std::max(0.0f, d - reach);
			if (dd >= c.hp && dd > 0) s += 15.0f;
		} else {
			s -= 25.0f * d;
		}
	} else {
		s -= 250.0f * std::max(0.0f, d - o.range);
	}
	if (o.type <= 3 && s >= thr) s -= 2.0f * float(dd != 0 ? int(c.hp) / dd : 20);
	return s;
}

Choice choose(const Options& os, const Caster& u, const std::vector<Candidate>& foes, const std::vector<Candidate>& friends,
	const Current& current, bool friendlyOnly,
	const std::function<bool(const Option&, const Candidate&)>& areaSafe,
	const std::function<bool(const Option&, const Candidate&)>& accept,
	const std::function<void(const Candidate&)>& ignore,
	const std::function<float(const Option&,const Candidate&)>& targetBonus) {
	Choice cur;
	if (os.b.empty() && (foes.empty() || os.a.empty())) return cur;
	// AUD-735abed: score adds the bonus only to an attack (type 0-3), and the Arena's bonus copies the board's state
	// each time it is asked, so it is asked only for those.
	const auto bonusFor = [&targetBonus](const Option& o, const Candidate& c) { return targetBonus && o.type <= 3 ? targetBonus(o, c) : 0.0f; };
	static const std::vector<Candidate> none;
	const std::vector<Candidate>& fr = os.b.empty() ? none : friends;
	float best = -1e20f;
	const std::vector<Candidate>* curList = nullptr;
	if (current.target.id >= 0) {
		for (const std::vector<Option>* lst : {&os.a, &os.b}) {
			for (const Option& o : *lst) {
				if (o.slot == current.slot && !cur.valid) {
					cur.valid = true;
					cur.friendly = lst == &os.b;
					cur.option = o;
					cur.target = current.target.id;
					curList = lst == &os.a ? &foes : &fr;
				}
			}
		}
		if (cur.valid && !areaSafe(cur.option, current.target)) cur = Choice{};
		if (cur.valid) {
			if (foes.size() == 1 && os.a.size() == 1 && os.b.empty()) return cur;
			const float s = score(u, current.target, cur.option, *curList, true, -1e20f, bonusFor(cur.option, current.target));
			if (s < -1e20f) {
				cur = Choice{};
			} else {
				best = s;
			}
		}
	}
	const int curT = cur.valid ? cur.target : -1;
	struct Kept {
		float s;
		bool friendly;
		const Option* o;
		const Candidate* t;
	};
	std::vector<Kept> kept;
	if (!friendlyOnly) {
		for (const Candidate& e : foes) {
			for (const Option& o : os.a) {
				const float s = score(u, e, o, foes, e.id == curT, best, bonusFor(o, e));
				if (s > best) kept.push_back({s, false, &o, &e});
			}
		}
	}
	for (const Candidate& f : fr) {
		for (const Option& o : os.b) {
			if (friendlyOnly && o.type == 6) continue;
			const float s = score(u, f, o, fr, f.id == curT, best, bonusFor(o, f));
			if (s > best) kept.push_back({s, true, &o, &f});
		}
	}
	std::stable_sort(kept.begin(), kept.end(), [](const Kept& x, const Kept& y) { return x.s > y.s; });
	for (size_t i = 0; i < kept.size(); ++i) {
		const Kept& e = kept[i];
		if (cur.valid && e.o->slot == cur.option.slot && e.t->id == cur.target) return cur;
		if (areaSafe(*e.o, *e.t) && accept(*e.o, *e.t)) {
			Choice c;
			c.valid = true;
			c.friendly = e.friendly;
			c.option = *e.o;
			c.target = e.t->id;
			return c;
		}
		bool again = false;
		for (size_t j = i + 1; j < kept.size(); ++j) again = again || kept[j].t->id == e.t->id;
		if (!again && e.t->id != curT) ignore(*e.t);
	}
	return cur;
}

}  // namespace aiopts
}  // namespace ei
