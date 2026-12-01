#pragma once

#include "EIFormats.h"

#include <algorithm>
#include <cmath>

// CameraFade (ui/camera_fade.gd): map objects between the modern camera and a
// hero dissolve into a screen door. These are its numbers and its geometry in
// EI metres (z up, where the remake's y is up).
namespace ei::camerafade {

constexpr float Alpha = 0.65f;     // share of a hiding object's pixels dropped
constexpr float FadeTime = 0.25f;  // seconds to fade fully in or out
constexpr float ScanTime = 0.1f;   // seconds between occlusion tests
constexpr float Chest = 1.2f;      // metres above a hero's feet tested
constexpr float Shrink = 0.15f;    // part of each box side left out
constexpr float MinHeight = 1.5f;  // a rug of stones cannot hide anyone

struct Box {
	Vec3 low, high;
};

// _build: the object's merged box, less its bushy corners. The bottom stays.
inline Box shrunk(const Box& b) {
	const float x = (b.high.x - b.low.x) * Shrink, y = (b.high.y - b.low.y) * Shrink, z = (b.high.z - b.low.z) * Shrink;
	return {{b.low.x + x, b.low.y + y, b.low.z}, {b.high.x - x, b.high.y - y, b.high.z - z}};
}

inline bool tallEnough(const Box& b) { return b.high.z - b.low.z >= MinHeight; }

inline bool contains(const Box& b, const Vec3& p) {
	return p.x >= b.low.x && p.x <= b.high.x && p.y >= b.low.y && p.y <= b.high.y && p.z >= b.low.z && p.z <= b.high.z;
}

inline Vec3 centre(const Box& b) {
	return {(b.low.x + b.high.x) * 0.5f, (b.low.y + b.high.y) * 0.5f, (b.low.z + b.high.z) * 0.5f};
}

inline float distance(const Vec3& a, const Vec3& b) {
	const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
	return std::sqrt(x * x + y * y + z * z);
}

inline bool segmentHitsBox(const Box& b, const Vec3& from, const Vec3& to) {
	float lo = 0.0f, hi = 1.0f;
	const float origin[3] = {from.x, from.y, from.z};
	const float delta[3] = {to.x - from.x, to.y - from.y, to.z - from.z};
	const float low[3] = {b.low.x, b.low.y, b.low.z};
	const float high[3] = {b.high.x, b.high.y, b.high.z};
	for (int i = 0; i < 3; ++i) {
		if (std::fabs(delta[i]) < 1e-6f) {
			if (origin[i] < low[i] || origin[i] > high[i]) return false;
			continue;
		}
		float t0 = (low[i] - origin[i]) / delta[i], t1 = (high[i] - origin[i]) / delta[i];
		if (t0 > t1) std::swap(t0, t1);
		lo = std::max(lo, t0);
		hi = std::min(hi, t1);
		if (lo > hi) return false;
	}
	return true;
}

// Geometry3D.segment_intersects_triangle (two-sided).
inline bool segmentHitsTriangle(const Vec3& from, const Vec3& to, const Vec3& v0, const Vec3& v1, const Vec3& v2) {
	const Vec3 e1{v1.x - v0.x, v1.y - v0.y, v1.z - v0.z}, e2{v2.x - v0.x, v2.y - v0.y, v2.z - v0.z};
	const Vec3 d{to.x - from.x, to.y - from.y, to.z - from.z};
	const Vec3 p{d.y * e2.z - d.z * e2.y, d.z * e2.x - d.x * e2.z, d.x * e2.y - d.y * e2.x};
	const float det = e1.x * p.x + e1.y * p.y + e1.z * p.z;
	if (std::fabs(det) < 1e-8f) return false;
	const float inv = 1.0f / det;
	const Vec3 s{from.x - v0.x, from.y - v0.y, from.z - v0.z};
	const float u = (s.x * p.x + s.y * p.y + s.z * p.z) * inv;
	if (u < 0.0f || u > 1.0f) return false;
	const Vec3 q{s.y * e1.z - s.z * e1.y, s.z * e1.x - s.x * e1.z, s.x * e1.y - s.y * e1.x};
	const float v = (d.x * q.x + d.y * q.y + d.z * q.z) * inv;
	if (v < 0.0f || u + v > 1.0f) return false;
	const float t = (e2.x * q.x + e2.y * q.y + e2.z * q.z) * inv;
	return t >= 0.0f && t <= 1.0f;
}

// update: the fade eased toward its goal, full range in FadeTime.
inline float step(float current, float want, float dt) {
	const float move = dt / FadeTime * Alpha;
	return current < want ? std::min(want, current + move) : std::max(want, current - move);
}

// The object's number as the merged scenery's vertex colour bytes (0..1 of a
// byte in R low, G high), read back by the fade materials.
inline Color objectColor(int id) { return {float(id & 255) / 255.0f, float((id >> 8) & 255) / 255.0f, 0.0f, 1.0f}; }
inline int objectFromColor(const Color& c) {
	return int(std::lround(c.r * 255.0f)) + 256 * int(std::lround(c.g * 255.0f));
}
// The object's fade in the lookup texture.
inline unsigned char texel(float alpha) { return (unsigned char)(std::lround(std::clamp(alpha, 0.0f, 1.0f) * 255.0f)); }

// The fragment's verdict at screen pixel (x, y), as the remake's DITHER_FRAG.
inline bool ditherDrops(int x, int y, float fade) {
	static const float b[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
	return fade > 0.0f && (b[(x & 3) + (y & 3) * 4] + 0.5f) / 16.0f < fade;
}

}  // namespace ei::camerafade
