#pragma once
// The spells that run on a per-tick counter after the cast (spells.gd
// Spells.apply's "teleport", fireworks and clairvoyance cases):
// - Teleport (Spells._teleport_later; the original 67f830 / 682610): the
//   counter starts at max(duration, 1) + 30 on the cast and falls one a logic
//   tick; when it equals max(duration, 1) (30 ticks after the cast) the caster
//   moves to the point if that cell is walkable for it (else "failed 16"),
//   and the effect ends once the counter is -3 or below.
// - Fireworks (case 0x12, Spells._fireworks_tick): from the cast tick, the
//   counter runs from duration - 1 down to 0; every tick the units within
//   the spell's radius suspect its point at floor(counter / duration x 250
//   + 50), dropping 1 a tick, replacing only a lower level.
// - Clairvoyance (case 0x14, the data's "clairvoyence"): the counter runs
//   from the duration down to 0 while its caster exists; its ring (0x2018)
//   closes and its end sound plays 10 ticks before the end.
#include <algorithm>
#include <cmath>

#include "EIFormats_spells.h"

namespace ei::spells {

inline int teleportDuration(double duration) { return std::max(int(duration), 1); }
inline int teleportCounter(double duration) { return teleportDuration(duration) + 30; }
inline bool teleportMoves(int counter, int duration) { return counter == duration; }
inline bool teleportEnds(int counter) { return counter <= -3; }
// Teleport.lua Arrive: the caster, moved, stands stunned (effect 0x1C, "own", power 16) for the cast's duration,
// at least 1 tick (rebuild assets/spells/Teleport.lua; objects/map_object.cpp:115-119 freezes it).
inline Buff teleportArrivalStun(int duration) {
	Buff b;
	b.ticks = teleportDuration(duration);
	b.value = 16.0f;
	b.stun = true;
	return b;
}

inline float fireworksLevel(int counter, int duration) {
	return duration > 0 ? float(std::floor(double(counter) / double(duration) * 250.0 + 50.0)) : 0.0f;
}
constexpr float FireworksLevelDelta = -1.0f;

inline int clairvoyanceCloseTicks(int duration) { return std::max(duration - 10, 0); }

}  // namespace ei::spells
