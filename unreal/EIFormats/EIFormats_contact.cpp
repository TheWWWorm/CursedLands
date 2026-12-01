#include "EIFormats_contact.h"

#include <algorithm>
#include <cmath>

namespace ei {
namespace contact {
namespace {
float clamp01(float v) { return std::min(1.0f, std::max(0.0f, v)); }
float smooth(float e0, float e1, float x) {
	const float t = clamp01((x - e0) / (e1 - e0));
	return t * t * (3.0f - 2.0f * t);
}
float mixf(float a, float b, float t) { return a + (b - a) * t; }
uint32_t hash(uint32_t x) {
	x ^= x >> 16u;
	x *= 0x7feb352du;
	x ^= x >> 15u;
	x *= 0x846ca68bu;
	x ^= x >> 16u;
	return x;
}
float lattice(int x, int y) { return float(hash(uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u) & 65535u) / 65535.0f; }
}  // namespace

float band(const Vec3& size, const Quat& rotation) {
	// The up row of the placement: the z component of each turned axis.
	const float ux = std::fabs(rotate(rotation, {1, 0, 0}).z), uy = std::fabs(rotate(rotation, {0, 1, 0}).z), uz = std::fabs(rotate(rotation, {0, 0, 1}).z);
	return std::min(MaxBand, std::max(MinBand, (ux * std::fabs(size.x) + uy * std::fabs(size.y) + uz * std::fabs(size.z)) * BandShare));
}

bool floorPart(const std::string& part) { return lower(part).rfind("base", 0) == 0; }

float noise1(float x, float y) {
	const int ix = int(std::floor(x)), iy = int(std::floor(y));
	float fx = x - float(ix), fy = y - float(iy);
	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	return mixf(mixf(lattice(ix, iy), lattice(ix + 1, iy), fx), mixf(lattice(ix, iy + 1), lattice(ix + 1, iy + 1), fx), fy);
}

float noise(float x, float y) {
	const float wx = noise1(x * 0.7f + 3.1f, y * 0.7f - 1.7f) - 0.5f, wy = noise1(x * 0.7f - 7.7f, y * 0.7f + 5.3f) - 0.5f;
	x += wx * 0.7f;
	y += wy * 0.7f;
	const float n = noise1(x * 1.25f, y * 1.25f) * 0.55f + noise1(x * 3.7f + 17.3f, y * 3.7f + 17.3f) * 0.3f + noise1(x * 9.1f - 5.9f, y * 9.1f - 5.9f) * 0.15f;
	return clamp01((n - 0.5f) * 1.8f + 0.5f);
}

float grass(float r, float g, float b) { return clamp01((g - std::max(r, b)) * 8.0f / std::max(g, 0.05f)); }

std::array<float, 2> weight(float rise, float bandM, float up, float noiseV, float grassV, float detail) {
	rise = std::max(rise, 0.0f);
	const float facing = mixf(0.75f, 1.25f, clamp01(up)) * (1.0f - 0.4f * clamp01(-up));
	const float material = mixf(0.85f, 1.2f + 1.2f * std::min(0.25f, std::max(-0.25f, detail)), clamp01(grassV));
	const float reach = bandM * facing * (0.5f + 0.8f * noiseV) * material;
	const float edge = std::min(reach, std::max(reach * 0.25f, 0.015f));
	const float w = 1.0f - smooth(reach - edge, reach, rise);
	const float dark = 1.0f - 0.2f * (1.0f - smooth(0.0f, 0.15f, rise)) - 0.1f * (1.0f - smooth(0.0f, bandM * 0.6f, rise));
	return {w, dark};
}

float strength(float distance, bool floor, float up, float clearance, float bandM, float heightOverWater) {
	float s = Strength * (1.0f - smooth(FadeStart, FadeEnd, distance));
	if (floor) s *= 1.0f - smooth(0.5f, 0.8f, up);
	if (s <= 0.0f || bandM <= 0.0f) return 0.0f;
	s *= smooth(-std::max(bandM, 0.02f), 0.0f, clearance);
	if (std::max(clearance, 0.0f) > bandM * Reach) return 0.0f;
	s *= smooth(0.025f, 0.10f, heightOverWater);
	return s;
}

Vec2 fold(Vec2 p, const Vec3& n, float rise) {
	const float horizontal = std::sqrt(n.x * n.x + n.y * n.y);
	if (horizontal <= 1e-3f || rise <= 0.001f) return p;
	const float k = smooth(0.2f, 0.7f, horizontal) / horizontal * rise;
	return {p.x + n.x * k, p.y + n.y * k};
}
}  // namespace contact
}  // namespace ei
