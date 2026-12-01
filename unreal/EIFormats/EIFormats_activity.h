// The original's active-object set in campaign zones (object_activity.gd,
// traced 2026-10-22): the server updates only the objects a player's unit woke.
// Around each party unit every object in the 16 m sectors within
// sqrt(max(|dx|-1,0)^2 + max(|dy|-1,0)^2) < r / 32, |dx|,|dy| <= 10 is woken,
// r = 2 x max(sight x sight factor, life sense) + 20. A woken unit's counter is
// 128 + (id spread) ticks; at 0 it stays while alert, always active or knowing
// a living enemy, else it freezes until woken again.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace ei {
namespace activity {

// ACC-53f4846 (game.exe 58d3d0): a sector is 32 AI cells of 0.5 m, 16 m, and the radius is scaled by 0.03125 into
// sectors, so the wake reaches about r / 2 metres. Godot's trace read the sector as 32 m.
constexpr float Cell = 16.0f;            // the sector's size in metres
constexpr float RadiusScale = 0.03125f;  // radius (m) x this = sectors
constexpr int Reach = 10;
constexpr int Awake = 128;

inline int rearm(uint32_t id) { return Awake + int((id * 7u) & 15u); }

inline float wakeRadius(float sightMetres, float lifeSenseMetres) {
	return 2.0f * std::max(sightMetres, lifeSenseMetres) + 20.0f;
}

// 58d3d0: the AI cell round(2v - 0.5) (x87 nearest even), divided by 32 toward zero.
inline int sectorOf(float v) { return int(std::nearbyint(2.0f * v - 0.5f)) / 32; }
inline std::pair<int, int> cellOf(float x, float y) { return {sectorOf(x), sectorOf(y)}; }

// The cell offsets a radius wakes.
inline std::vector<std::pair<int, int>> wakeOffsets(float radius) {
	std::vector<std::pair<int, int>> out;
	const float lim = radius * RadiusScale;
	for (int dy = -Reach; dy <= Reach; ++dy) {
		const float ey = std::max(std::fabs(float(dy)) - 1.0f, 0.0f);
		for (int dx = -Reach; dx <= Reach; ++dx) {
			const float ex = std::max(std::fabs(float(dx)) - 1.0f, 0.0f);
			if (std::sqrt(ex * ex + ey * ey) < lim) out.push_back({dx, dy});
		}
	}
	return out;
}

// One tick of a unit's counter. Returns the new count: 0 means frozen.
inline int expire(int left, uint32_t id, bool stays) {
	if (left > 1) return left - 1;
	return stays ? rearm(id) : 0;
}

}  // namespace activity
}  // namespace ei
