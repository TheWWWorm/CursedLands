#include "EIFormats_fog.h"

#include <algorithm>
#include <cmath>

namespace ei {
namespace fog {
float darkness(float hour) {
	const float h = std::fmod(std::fmod(hour, 24.0f) + 24.0f, 24.0f);
	if (h > 20.0f) return (h - 20.0f) * 0.25f;
	return h < 8.0f ? 1.0f : 0.0f;
}

float weatherFactor(bool precipitation) { return precipitation ? 0.9f : 1.0f; }

float sightFactor(float dark, float nightSight, float weather) {
	// 0x5536b0 keeps the x87 sum and rounds once; 0.01 is the float32 constant.
	return float((1.0 - double(dark) + double(dark) * nightSight * double(0.01f)) * weather);
}

// GitHub #128: the original draws a unit only with the client flag 0x400000 (0x56a990), set from the party's
// perceived list (0x668c10 <- 0x66e0f0: each member's seen units and corpses), and a unit is seen within
// sight x light/weather factor or by life sense (0x5ca5a0). 2 x max(...) + 5 (0x58b750) is only what the server
// sends, a superset; the remake drew that, about 2.4 times the sight.
float range(float sight, float factor, float lifeSense) { return std::max(sight * factor, lifeSense); }

bool outOfSightRange(float distance, float sightRange) { return distance > sightRange * 1.05f; }

float reach(float sightReach, float targetVisibility, float targetDetect, float lifeSense) {
	return std::max(sightReach * targetVisibility * targetDetect, lifeSense);
}

float eyeOffset(float halfZ, bool deadOrCrawl, bool kneel) {
	const float offset = halfZ * 1.8f;
	return deadOrCrawl ? offset * 0.2f : kneel ? offset * 0.7f : offset;
}

bool lifeSees(float lifeSense, float lifeDetect, float distance, bool targetDead) {
	const float life = lifeSense * lifeDetect;
	return !targetDead && life > 0.0f && distance < life;
}

std::array<Ray, 4> bodyRays(float ax, float ay, float az, float observerRadius, float bx, float by, float bz, float targetRadius) {
	float dx = bx - ax, dy = by - ay;
	const float len = std::sqrt(dx * dx + dy * dy);
	if (len > 0.0f) {
		dx /= len;
		dy /= len;
	} else {
		dx = dy = 0.0f;
	}
	// Vector2.orthogonal: (y, -x).
	const float sx = dy, sy = -dx;
	const float ha = observerRadius * 0.5f;
	std::array<Ray, 4> out;
	for (int i = 0; i < 2; ++i) {
		const float sign = i == 0 ? -1.0f : 1.0f;
		out[size_t(i)] = {{ax + sx * ha * sign, ay + sy * ha * sign, az}, {bx + sx * targetRadius * sign, by + sy * targetRadius * sign, bz}};
		out[size_t(i + 2)] = {{ax, ay, az}, {bx + dx * targetRadius * sign, by + dy * targetRadius * sign, bz}};
	}
	return out;
}

bool terrainClear(const Ray& r, const std::function<float(float, float)>& groundAt) {
	if (!groundAt) return true;
	const float x = r.b.x - r.a.x, y = r.b.y - r.a.y, z = r.b.z - r.a.z;
	const int n = int(std::lround(std::sqrt(x * x + y * y + z * z) / 0.5f));
	for (int i = 1; i < n; ++i) {
		const float t = float(i) / float(n);
		if (r.a.z + z * t <= groundAt(r.a.x + x * t, r.a.y + y * t)) return false;
	}
	return true;
}
float fadeStep(float shown, bool fogged, float dt) {
	const float s = std::clamp(shown, 0.0f, 1.0f), step = std::max(dt, 0.0f);
	return fogged ? std::max(0.0f, s - step / FadeOut) : std::min(1.0f, s + step / FadeIn);
}

}  // namespace fog
}  // namespace ei
