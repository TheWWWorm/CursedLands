#pragma once
// game/fx/water_reflection.gd _select_plane: Mirror water reflects one plane at a
// time, the nearest visible liquid level around the eye. In EI metres (x east, y
// north, z up); the frustum's planes face outwards (a point is outside when its
// signed distance exceeds the tile's radius). Header only.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <vector>

namespace ei::watermirror {

// water_reflection.gd REACH (m of map searched around the eye) and the scan period (s).
constexpr float Reach = 64.0f;
constexpr float Poll = 0.125f;
// terrain.gd LAVA and "no liquid tile".
constexpr int LavaGround = 13, NoGround = 255;

struct Plane {
	float nx = 0, ny = 0, nz = 0, d = 0;  // n . p + d, outward normal
	float distance(float x, float y, float z) const { return nx * x + ny * y + nz * z + d; }
};

struct Grid {
	int width = 0, height = 0;               // 1 m cells
	const std::vector<float>* water = nullptr;          // level per cell, non-finite none
	const std::vector<uint8_t>* liquidGround = nullptr;  // tile ground type per cell, 255 none
	std::function<float(float, float)> ground;           // terrain height_at (EI x, y)
};

inline constexpr float None = -std::numeric_limits<float>::infinity();

// The level to mirror, None when no water qualifies. `current` is the plane chosen
// last (None at first): a candidate within 0.25 m of it keeps a 1.25 weight.
inline float selectPlane(const Grid& g, float ex, float ey, float ez, const std::vector<Plane>& frustum, float current) {
	if (!g.water || g.width <= 0 || g.height <= 0) return None;
	struct Group { double weight = 0, sum = 0, nearest = std::numeric_limits<double>::infinity(); };
	std::map<int, Group> groups;
	const int x0 = std::max(0, int(ex - Reach)) & ~1, x1 = std::min(g.width, int(ex + Reach));
	const int y0 = std::max(0, int(ey - Reach)) & ~1, y1 = std::min(g.height, int(ey + Reach));
	for (int y = y0; y < y1; y += 2) {
		for (int x = x0; x < x1; x += 2) {
			const size_t i = size_t(y) * g.width + x;
			const float level = (*g.water)[i];
			if (!std::isfinite(level)) continue;
			const int liquid = g.liquidGround && i < g.liquidGround->size() ? (*g.liquidGround)[i] : 0;
			if (liquid == LavaGround || liquid == NoGround) continue;
			// A higher pool cannot reflect toward an eye below its surface.
			if (level >= ez - 0.15f) continue;
			const float px = x + 0.5f, py = y + 0.5f;
			if ((px - ex) * (px - ex) + (py - ey) * (py - ey) > Reach * Reach) continue;
			// The 2 m tile's bounds against each plane, not its centre alone.
			const float cx = x + 1.0f, cy = y + 1.0f;
			bool visible = true;
			for (const Plane& p : frustum) {
				const float radius = std::fabs(p.nx) + std::fabs(p.ny) + 0.125f * std::fabs(p.nz);
				if (p.distance(cx, cy, level) > radius) {
					visible = false;
					break;
				}
			}
			if (!visible) continue;
			if (g.ground && level < g.ground(px, py) + 0.08f) continue;
			const double distance = double(px - ex) * (px - ex) + double(py - ey) * (py - ey) + double(level - ez) * (level - ez);
			const double weight = 1.0 / std::max(4.0, distance);
			Group& group = groups[int(std::lround(level * 4.0f))];
			group.weight += weight;
			group.sum += level * weight;
			group.nearest = std::min(group.nearest, distance);
		}
	}
	float best = None;
	double score = 0;
	for (const auto& [key, group] : groups) {
		const float candidate = float(group.sum / group.weight);
		// The nearest visible level wins, not the broadest; the current one keeps a margin.
		const double weight = 1.0 / std::max(4.0, group.nearest) * (std::isfinite(current) && std::fabs(candidate - current) < 0.25f ? 1.25 : 1.0);
		if (weight > score) {
			score = weight;
			best = candidate;
		}
	}
	return best;
}

// gfx_water_reflections (Off, Natural, Mirror, Ray traced) as drawn: Ray traced uses
// Mirror while the hardware tracer (Lumen's front layer) is unavailable, as Godot does.
enum class Style { Off, Natural, Mirror, RayTraced };
inline Style style(int value, bool waterOn, bool rayTracedAvailable) {
	if (!waterOn || value <= 0) return Style::Off;
	if (value == 1) return Style::Natural;
	if (value >= 3 && rayTracedAvailable) return Style::RayTraced;
	return Style::Mirror;
}
// The water material with translucency screen-space reflections (Natural, and under
// the mirror outside its plane's reach); Off keeps the sky only.
inline bool screenSpace(Style s) { return s != Style::Off; }
inline bool planar(Style s) { return s == Style::Mirror; }

// _process: no mirror when the eye is not above the plane by 0.15 m.
inline bool mirrorActive(float plane, float eyeZ) { return std::isfinite(plane) && eyeZ >= plane + 0.15f; }

// CL-486: how far the mirror reaches along each axis from the eye (m). Unreal's planar reflection stops 20 m from
// its component along x and y, times the component's scale (FPlanarReflectionSceneProxy::UpdateTransform's 2000 cm
// MeshExtent), in a straight edge: the sea beyond that showed a square of the bare background around the camera.
// Godot's mirror covers the whole view. The mirror follows the eye, so the map's longer side plus the rim fog band
// past either edge reaches every water surface the camera can see.
constexpr float EngineReach = 20.0f;
inline float reach(float mapWidth, float mapHeight) { return std::max(mapWidth, mapHeight) + 32.0f; }
inline float reachScale(float mapWidth, float mapHeight) { return std::max(1.0f, reach(mapWidth, mapHeight) / EngineReach); }

// CL-489: the mirror's strength. Godot's water (terrain.gd:810) weighs the scene reflection by
// min(fresnel x mix(2, 6, mirror), mix(0.2, 0.35, mirror)): 0.12 looking straight down with the mirror. The port's
// water reflects by the physical Fresnel, F0 = 0.08 x its Specular (0.25 water, 0.1 bog: 0.02 and 0.008), six
// times weaker. The owner chose halfway (Q-66, 2026-11-29): while the mirror is shown the facing reflectance goes
// halfway from the port's F0 to Godot's 0.12. The engine's Fresnel still rises to 1 at grazing angles.
constexpr float GodotMirrorFacing = 0.12f;
constexpr float WaterSpecular = 0.25f, BogSpecular = 0.1f;
inline float mirrorSpecular(float specular) {
	const float f0 = 0.08f * specular;
	return std::min(1.0f, (f0 + 0.5f * (GodotMirrorFacing - f0)) / 0.08f);
}

}  // namespace ei::watermirror
