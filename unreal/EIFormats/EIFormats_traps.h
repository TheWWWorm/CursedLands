#pragma once

// The zone's magic traps (game/src/game/traps.gd MagicTraps, the original
// CMagicTrapObject): a .mob MAGIC_TRAP casts its spell at the hostile units
// in its areas, every `interval` logic ticks or as each one enters.

#include <cstdint>
#include <string>
#include <vector>

#include "EIFormats.h"

namespace ei {
namespace traps {

struct Trap {
	uint32_t nid = 0;
	Vec3 pos;                  // EI; z over the ground
	std::string spell;
	uint32_t mask = 0;         // the sides it casts at
	std::vector<Vec3> areas;   // x, y, radius
	std::vector<Vec2> targets; // fixed points for a spell that targets no unit
	int interval = 15;         // logic ticks; < 1: on entry
	bool once = false;         // LEVER_CAST_ONCE: only the last listed unit
	bool active = true;        // ActivateTrap
	int timer = 0;
	std::vector<int64_t> seen; // on-entry traps: the units already cast at
};

// The map loader's mask: the sides the owner's row of the map diplomacy marks
// hostile (2); the record's own player mask is not used. An owner outside
// 0..31 or a short table gives 0.
uint32_t enemyMask(int owner, const std::vector<int32_t>& diplomacy);
// MagicTraps.add: the record with that mask (owner -1 reads as 0).
Trap fromMob(const MobObject& o, const std::vector<int32_t>& diplomacy);

struct UnitAt {
	int64_t id = 0;
	float x = 0, y = 0;
	int side = -1;
	bool dead = false;
};
// _units_in: per area, the living units of a masked side within its radius
// (distance <= r, world.units_near); a unit in two areas is listed twice.
std::vector<int64_t> unitsIn(const Trap& t, const std::vector<UnitAt>& units);
// _in_areas: strictly inside an area.
bool inAreas(const Trap& t, float x, float y);
// One 55 ms tick (MagicTraps.tick for one trap): the units to cast at, empty
// for none. An interval trap counts down and, active and run out, casts at the
// units in its areas (a cast restarts the count: `fired`). An on-entry trap
// forgets units that died or left every area and, active, casts at the new ones.
std::vector<int64_t> tick(Trap& t, const std::vector<UnitAt>& units);
// _fire after a cast: an interval trap restarts its count.
void fired(Trap& t);

}  // namespace traps
}  // namespace ei
