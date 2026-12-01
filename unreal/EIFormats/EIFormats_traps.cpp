#include "EIFormats_traps.h"

#include <algorithm>

namespace ei {
namespace traps {

uint32_t enemyMask(int owner, const std::vector<int32_t>& diplomacy) {
	uint32_t mask = 0;
	if (owner < 0 || owner >= 32 || diplomacy.size() < 1024) return 0;
	for (int f = 0; f < 32; ++f)
		if (diplomacy[size_t(owner) * 32 + size_t(f)] == 2) mask |= 1u << f;
	return mask;
}

Trap fromMob(const MobObject& o, const std::vector<int32_t>& diplomacy) {
	Trap t;
	t.nid = o.nid;
	t.pos = o.position;
	t.spell = o.trapSpell;
	t.mask = enemyMask(o.player < 0 ? 0 : o.player, diplomacy);
	t.areas = o.trapAreas;
	t.targets = o.trapTargets;
	t.interval = o.trapInterval;
	t.once = o.castOnce;
	return t;
}

std::vector<int64_t> unitsIn(const Trap& t, const std::vector<UnitAt>& units) {
	std::vector<int64_t> out;
	for (const Vec3& a : t.areas)
		for (const UnitAt& u : units) {
			float dx = u.x - a.x, dy = u.y - a.y;
			if (u.dead || u.side < 0 || u.side >= 32 || !(t.mask & (1u << u.side))) continue;
			// strict, as 0x5c0bd0 (AUD-1608db6). A unit in two circles is listed twice: 0x52a920 appends every unit
			// each circle's search finds with no contains test (ei-rebuild's FindTrapVictims dedup is not in game.exe).
			if (dx * dx + dy * dy < a.z * a.z) out.push_back(u.id);
		}
	return out;
}

bool inAreas(const Trap& t, float x, float y) {
	for (const Vec3& a : t.areas) {
		float dx = x - a.x, dy = y - a.y;
		if (dx * dx + dy * dy < a.z * a.z) return true;
	}
	return false;
}

std::vector<int64_t> tick(Trap& t, const std::vector<UnitAt>& units) {
	if (t.spell.empty()) return {};
	if (t.interval < 1) {
		t.seen.erase(std::remove_if(t.seen.begin(), t.seen.end(), [&](int64_t id) {
			auto it = std::find_if(units.begin(), units.end(), [&](const UnitAt& u) { return u.id == id; });
			return it == units.end() || it->dead || !inAreas(t, it->x, it->y);
		}), t.seen.end());
		if (!t.active) return {};
		std::vector<int64_t> fresh;
		for (int64_t id : unitsIn(t, units))
			if (std::find(t.seen.begin(), t.seen.end(), id) == t.seen.end()) {
				t.seen.push_back(id);
				fresh.push_back(id);
			}
		return fresh;
	}
	if (t.timer > 0) --t.timer;
	if (t.timer < 1 && t.active) return unitsIn(t, units);
	return {};
}

void fired(Trap& t) { t.timer = t.interval; }

}  // namespace traps
}  // namespace ei
