#pragma once
// A prototype's damage roll (game.exe 0x54f630, the attack record): the minimum plus a whole number of hundredths up to
// the range, rand % (round(range x 100) + 1) x 0.01, with no draw at all when the range is 0. A named unit's held
// item takes a continuous sampler instead (0x6a2da0). AUD-77162e8: the port sampled the float range, so a narrow
// spread gave values between the original's outcomes (around absorption and lethal thresholds).
#include <cmath>

namespace ei {
namespace play {

// The roll's outcomes: round(range x 100) + 1; 0 when the range is 0 (no draw).
inline int damageSteps(float range) { return range != 0.0f ? int(std::lround(double(range) * 100.0)) + 1 : 0; }
// The damage of outcome `step` (0 .. damageSteps - 1).
inline float damageAt(float minimum, int step) { return minimum + float(step) * 0.01f; }

}  // namespace play
}  // namespace ei
