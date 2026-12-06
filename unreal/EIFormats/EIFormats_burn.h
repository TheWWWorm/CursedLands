#pragma once
// CL-549 (the EID3D renderer's burning land, first part): where fire lands, the grass burns away for the rest of the
// zone. A fire blast (emitter 0x2002) or a cast fire wall (0x2010) leaves a burn the shape of its scorch mark; every
// tuft whose root lies inside it is not placed again. The burn's edge is ragged by a hash of the tuft's position, so
// both co-op seats (each placing its own grass from the same fire event) burn the same tufts. Presentation only.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "EIFormats.h"
#include "EIFormats_grass.h"

namespace ei::burn {
// A burn: an ellipse at (x, y) with half axes a (along angle) and b, EI metres and radians.
struct Burn {
	float x = 0, y = 0, a = 0, b = 0, angle = 0;
};
// The burns a zone keeps; the oldest goes first past this.
constexpr size_t MaxBurns = 256;
// Half axes are kept within these (a spark leaves no burn smaller than MinHalf; no blast burns past MaxHalf).
constexpr float MinHalf = 2.0f, MaxHalf = 8.0f;
// A blast burns BlastScale times its scorch's half size: the flames reach past the blackened ground.
constexpr float BlastScale = 1.5f;
// The ragged edge: a tuft burns where its ellipse distance is under 1 - Ragged x its hash (0..1), so the inner
// (1 - Ragged) always burns and the rim is broken.
constexpr float Ragged = 0.35f;

// A fire blast's burn (BlastScale x its scorch's half size, round) and a fire wall's (its scorch's a, b and angle).
inline Burn blast(float x, float y, float half) {
	const float h = std::clamp(half * BlastScale, MinHalf, MaxHalf);
	return {x, y, h, h, 0.0f};
}
inline Burn wall(float x, float y, const marks::ScorchShape& s) {
	return {x, y, std::clamp(s.a, MinHalf, MaxHalf), std::clamp(s.b, MinHalf, MaxHalf), s.angle};
}

// The position's hash (0..1): the same on every seat for the same point.
inline float hash(Vec2 p) {
	const uint32_t xi = uint32_t(int32_t(std::floor(p.x * 8.0f))), yi = uint32_t(int32_t(std::floor(p.y * 8.0f)));
	uint32_t h = xi * 0x8da6b343u ^ yi * 0xd8163841u;
	h ^= h >> 13;
	h *= 0x5bd1e995u;
	h ^= h >> 15;
	return float(h & 0xffffu) / 65535.0f;
}

// CL-551: a fire or lightning scorch mark's atlas cell (0..3) and a blast's turn (radians), from the blast's
// position, so every co-op seat draws the same mark for the same blast (each seat drew its own random ones).
inline int scorchCell(float x, float y) { return int(hash({x * 0.37f + 11.0f, y * 0.37f - 7.0f}) * 4.0f) & 3; }
inline float scorchAngle(float x, float y) { return hash({x * 0.53f - 3.0f, y * 0.53f + 5.0f}) * 6.28318531f; }

// The point inside the burn's ellipse at its ragged edge.
inline bool inside(const Burn& b, Vec2 p) {
	const float dx = p.x - b.x, dy = p.y - b.y;
	const float c = std::cos(b.angle), s = std::sin(b.angle);
	const float u = (dx * c + dy * s) / std::max(b.a, 1e-3f), v = (-dx * s + dy * c) / std::max(b.b, 1e-3f);
	return u * u + v * v < 1.0f - Ragged * hash(p);
}
inline bool burnt(const std::vector<Burn>& burns, Vec2 p) {
	for (const Burn& b : burns)
		if (inside(b, p)) return true;
	return false;
}

// Keeps a new burn, dropping the oldest past MaxBurns.
inline void add(std::vector<Burn>& burns, const Burn& b) {
	if (burns.size() >= MaxBurns) burns.erase(burns.begin(), burns.begin() + ptrdiff_t(burns.size() - MaxBurns + 1));
	burns.push_back(b);
}

// The burn's bounds (lo, hi) in EI metres: the box round its ellipse.
inline void bounds(const Burn& b, Vec2& lo, Vec2& hi) {
	const float r = std::max(b.a, b.b);
	lo = {b.x - r, b.y - r};
	hi = {b.x + r, b.y + r};
}

// The tufts of a chunk less the burnt ones; how many it took out.
inline int removeBurnt(std::vector<grass::Tuft>& tufts, const std::vector<Burn>& burns) {
	if (burns.empty()) return 0;
	const size_t before = tufts.size();
	tufts.erase(std::remove_if(tufts.begin(), tufts.end(), [&](const grass::Tuft& t) { return burnt(burns, {t.root.x, t.root.y}); }), tufts.end());
	return int(before - tufts.size());
}
}  // namespace ei::burn
