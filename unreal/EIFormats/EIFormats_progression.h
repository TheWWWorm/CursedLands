#pragma once

// Spell, item and progression decisions the port's gameplay classes share
// (game/src/game/session.gd, spells.gd, xp_rules.gd, revive.gd, levers.gd,
// object_activity.gd, vision_fog.gd).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ei {
namespace progression {

// Session.camp_available: character management in a village and at the global
// map's camp, wherever the party stood when the map opened.
inline bool campAvailable(bool shopAvailable, bool mapOpen) { return shopAvailable || mapOpen; }

// XpRules._party_split: a party unit shares while it lives, or while it is
// revivable (Revive.revivable: the option is on and the body has a hero
// record; a tamed animal or a script's unit has none).
inline bool revivable(bool dead, bool reviveOption, bool heroRecord) { return dead && reviveOption && heroRecord; }
inline bool canHelp(bool alive, bool visible, bool heroRecord, bool sameUnit) {
	return alive && visible && heroRecord && !sameUnit;
}
inline bool sharesExperience(bool inParty, bool dead, bool reviveOption, bool heroRecord) {
	return inParty && (!dead || revivable(dead, reviveOption, heroRecord));
}

// CWorldServer::AwardExperience 0x5911c0, network branch (no named player): each connected player with one
// hero takes sqrt(experience total - debt) / (sum of those, at least 0.01) of the award (AUD-33f4615). A debt
// above the total would be a NaN in the original's FSQRT; it weighs 0 here (XpRules._network_split).
inline float networkWeight(float expTotal, float expDebt) { return std::sqrt(std::max(expTotal - expDebt, 0.0f)); }
inline std::vector<float> networkShares(float amount, const std::vector<float>& weights) {
	float total = 0.0f;
	for (float w : weights) total += w;
	const float denominator = std::max(0.01f, total);
	std::vector<float> out;
	for (float w : weights) out.push_back(amount * w / denominator);
	return out;
}

// spells.gd PROVOKING_EFFECTS: the non-damaging effects that notify the
// target's AI at a unit caster's dispatch (never a script's or a trap's cast).
inline bool provokingEffect(const std::string& code) {
	return code == "stench" || code == "stun" || code == "weak" || code == "feeblemind" || code == "slow" || code == "shrink";
}

// A failed theft (game.exe 54f000 -> OnAttack 455680; ei-rebuild Diplomacy::OnAttack) marks the thief's side in the
// target's mask unless the target's side counts the thief's as allied (relation 0, its own side included), as
// AEIUnitAI::HateAttacker and taming test. PAR-2fd638e: Godot's Session.steal skipped relation 2 (already enemies,
// harmless) and marked relation 0, so a failed theft turned an allied victim and its allies hostile.
inline bool theftHates(int targetSide, int thiefSide, int relation) { return targetSide != thiefSide && relation != 0; }

// Session.lootable: any dead unit but a party hero, robbed or not; take_loot
// then removes it, and WasLooted only empties what a robbed body gives.
inline bool lootable(bool dead, bool partyHero) { return dead && !partyHero; }
inline bool lootGives(bool looted) { return !looted; }

// _spell_damage and take_damage(owner_only): what a strike does to its target.
// A lasting spell's later strikes keep their caster as the killer and the
// experience's owner, but name no attacker, so no hit clip, hate or answer.
struct StrikeAttribution {
	bool killerIsCaster = false;  // die(source): credit, SeenMurder
	bool namesAttacker = false;   // hit clip, hate, retaliation, hostility pass
};
inline StrikeAttribution strikeAttribution(bool hasCaster, bool ownerOnly) { return {hasCaster, hasCaster && !ownerOnly}; }
// A strike with no named attacker still calls for help at the struck unit
// (hit_hook(u, null) -> call_for_help(u, u.pos)).
inline bool ownerOnlyCallsForHelp(bool ownerOnly) { return ownerOnly; }

// ObjectActivity: the wake pass of a campaign "game" zone. Around each party
// unit, the 32 m cells at offset dx, dy with |dx|, |dy| <= 10 and
// sqrt(max(|dx|-1,0)^2 + max(|dy|-1,0)^2) < r / 32 wake what stands in them;
// r = 2 * max(sight x sight factor, life sense) + 20, in metres. A magic trap
// stays awake once woken, and a saved zone's traps start awake.
// ACC-53f4846 (58d3d0): 16 m sectors (32 AI cells of 0.5 m), the radius x 0.03125 in sectors.
constexpr int ActivityReach = 10;
inline float wakeRadius(float sightM, float lifeSenseM) { return 2.0f * std::max(sightM, lifeSenseM) + 20.0f; }
inline int activitySector(float v) { return int(std::nearbyint(2.0f * v - 0.5f)) / 32; }
inline bool wakesCell(float fromX, float fromY, float r, float x, float y) {
	const int dx = activitySector(x) - activitySector(fromX);
	const int dy = activitySector(y) - activitySector(fromY);
	if (std::abs(dx) > ActivityReach || std::abs(dy) > ActivityReach) return false;
	const float ex = std::max(float(std::abs(dx)) - 1.0f, 0.0f);
	const float ey = std::max(float(std::abs(dy)) - 1.0f, 0.0f);
	return std::sqrt(ex * ex + ey * ey) < r * 0.03125f;
}
inline bool activityApplies(const std::string& zoneType) { return zoneType == "game"; }

// LeverSystem._fast: the option's "Fast drop" (0, the default) lowers only the
// two-state moving Orc drawbridge model, in at most 6 ticks (330 ms of game time).
constexpr float FastDropTicks = 6.0f;
inline bool fastDrop(int option, int states, const std::string& templ) { return option == 0 && states == 2 && templ == "stbr9"; }
// set_state: the time a switch takes, its lever's when negative, the cap on a fast one.
inline float fastDropTime(float ticks) { return ticks > FastDropTicks ? FastDropTicks : ticks; }
// _fast_apply: the whole ticks the visible move takes.
inline int fastDropTotal(float ticks) { return ticks > 0.0f ? int(std::ceil(std::min(ticks, FastDropTicks))) : 0; }
// _fast_apply: the footprint while it moves. Raising revokes the lowered deck
// (1 = raised) before any visible move, and a lowering, interrupted or not,
// keeps the raised endpoint until the drop is over.
inline float fastDropPhysical(float start, float target, int total) {
	return total == 0 || std::fabs(start - target) < 1.0e-5f ? target : 1.0f;
}

// VisionFog (spell vision_fog, the original case 0x17): the half-metre samples
// the target observes, on the map's nav grid, sorted by y then x. `ray` is
// World.terrain_ray for a sample at ground + height: the visible fraction.
constexpr float VisionCell = 0.5f;
constexpr int VisionFogExtraTicks = 3;  // deleted at duration + 3 (case 0x17)
constexpr float VisionFogRedraw = 0.3f;
struct VisionParams {
	float x = 0, y = 0;            // the target's position, metres
	float forwardX = 1, forwardY = 0;
	float sight = 10;              // sight x factors x the reference's detection
	float visionArcDegrees = 180;  // the race's vision_arc
	float lifeSense = 0;           // life sense x the reference's life detection
	float peripheral = 0;          // the prototype's peripheral_skills
	float height = 1;              // the reference's eye height above its ground
	int gridX = 0, gridY = 0;      // the nav grid's cells
};
inline int visionFistp(float v) { return int(std::nearbyintf(v)); }
template <class Ray>
void visionPaint(const VisionParams& p, float radius, float cosine, float height, Ray&& ray, std::set<std::pair<int, int>>& cells) {
	const int cx = visionFistp(p.x * 2.0f - 0.5f), cy = visionFistp(p.y * 2.0f - 0.5f);
	const int n = visionFistp(radius * 2.0f - 0.5f) + 1;
	for (int iy = cy - n; iy < cy + n; ++iy) {
		for (int ix = cx - n; ix < cx + n; ++ix) {
			if (ix < 0 || iy < 0 || ix >= p.gridX || iy >= p.gridY) continue;
			const float px = float(ix) * VisionCell, py = float(iy) * VisionCell;
			const float dx = px - p.x, dy = py - p.y;
			const float distance = std::sqrt(dx * dx + dy * dy);
			if (distance > radius || (cosine > -1.0f && dx * p.forwardX + dy * p.forwardY < distance * cosine)) continue;
			if (height >= -100.0f && ray(px, py, height) * radius < distance) continue;
			cells.insert({iy, ix});
		}
	}
}
// The included samples as {x, y} in metres. Life sense bypasses the terrain;
// peripheral vision keeps the forward half circle and the terrain.
template <class Ray>
std::vector<std::pair<float, float>> visionCells(const VisionParams& p, Ray&& ray) {
	std::set<std::pair<int, int>> cells;
	const float cosine = std::cos(p.visionArcDegrees * 3.14159265358979f / 180.0f * 0.5f);
	visionPaint(p, std::max(p.sight, 0.0f), cosine, p.height, ray, cells);
	if (p.lifeSense != 0.0f) visionPaint(p, p.lifeSense, -1.0f, -1000.0f, ray, cells);
	if (p.peripheral != 0.0f) visionPaint(p, p.peripheral, 0.0f, p.height, ray, cells);
	std::vector<std::pair<float, float>> out;
	out.reserve(cells.size());
	for (const std::pair<int, int>& c : cells) out.push_back({float(c.second) * VisionCell, float(c.first) * VisionCell});
	return out;
}

}  // namespace progression
}  // namespace ei
