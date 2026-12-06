#pragma once
// The AI's noticed point (its suspicion, the point Fear runs from when no foe is seen) is kept planar, with z = 0, and
// the original measures to it in 3D from the unit's real position: Suspicion's "close to the point" (-5 a tick while
// within 5 m) and Fear's retreat test both take the unit's own height into the distance (ei-rebuild
// unit_ai_modes.cpp SuspectionMode::Execute, FearMode::Execute; game.exe 5d2960 for the Fear priority, AUD-34ba622).
// On ground above about 5 m the original never gets the -5 and never retreats from the point (ACC-2c6eb93).
#include <cmath>

namespace ei {
namespace play {

// Metres from a unit at height `z` (m) to a noticed point `dx`, `dy` metres away in the plane.
inline float noticedPointDistance(float dx, float dy, float z) { return std::sqrt(dx * dx + dy * dy + z * z); }

}  // namespace play
}  // namespace ei
