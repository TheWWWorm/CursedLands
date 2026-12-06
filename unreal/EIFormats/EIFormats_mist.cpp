#include "EIFormats_mist.h"

#include <algorithm>
#include <cmath>

namespace ei {
namespace mist {
namespace {
float clamp01(float v) { return std::min(1.0f, std::max(0.0f, v)); }
float smooth(float e0, float e1, float x) {
	const float t = clamp01((x - e0) / (e1 - e0));
	return t * t * (3.0f - 2.0f * t);
}
// weather_wind.gd mul32: a 32-bit product.
uint32_t mul32(uint32_t a, uint32_t b) { return a * b; }
}  // namespace

float maxDensity() { return 1.0f / std::sqrt(18.0f * Cell * Cell + float(MaxVolumes) * MaxHeight * float(MaxVolumes) * MaxHeight); }

std::string region(const std::string& allod, const std::string& mpr, bool cave) {
	if (cave) return "cave";
	const std::string a = lower(allod);
	if (a == "gipat" && lower(mpr) == "zone9") return "dead_city";
	return a.empty() ? "unknown" : a;
}

bool allowedRegion(const std::string& r) { return r == "gipat" || r == "gipat2" || r == "dead_city" || r == "ingos" || r == "suslanger"; }

float morning(double gameHours) {
	if (!std::isfinite(gameHours) || gameHours < 0) return 0.0f;
	uint32_t h = mul32(uint32_t(int64_t(gameHours / 24.0)), 0x9e3779b1u);
	h = mul32(h ^ (h >> 15), 0x85ebca77u);
	h = mul32(h ^ (h >> 13), 0xc2b2ae3du);
	h ^= h >> 16;
	if (float(h >> 8) / 16777216.0f >= 0.60f) return 0.0f;
	const float hour = float(std::fmod(gameHours, 24.0));
	return smooth(3.0f, 5.0f, hour) * (1.0f - smooth(7.5f, 10.0f, hour));
}

double sceneHours(double campaignHours, double worldHour) {
	// (day - 1) * 24 + world_time, day = int(campaign_time / 24) + 1.
	return std::floor(campaignHours / 24.0) * 24.0 + worldHour;
}

bool restarts(double clock, double seconds, double hours, double gameHours) {
	if (clock < 0.0) return false;
	const double delta = seconds - clock, elapsed = hours >= 0.0 ? gameHours - hours : 0.0;
	return delta < 0.0 || delta > 0.5 || elapsed < 0.0 || elapsed > 0.25;
}

std::array<float, 2> densityWeights(double gameHours, float wet) {
	double hour = std::fmod(gameHours, 24.0);
	if (hour < 0) hour += 24.0;
	const float night = hour < 12.0 ? 1.0f - smooth(2.0f, 6.0f, float(hour)) : smooth(18.0f, 22.0f, float(hour));
	const float dawn = morning(gameHours);
	return {clamp01(dawn + 0.6f * night + wet), clamp01(0.65f + 0.2f * night + 0.35f * dawn + 0.35f * wet)};
}

Source source(const std::string& r, const LiquidAt& liquid, const GroundAt& ground, Vec2 p, const FloorAt& floor) {
	Source out;
	if (!allowedRegion(r)) return out;
	const float g = ground(p);
	const Liquid w = liquid(p);
	if (!std::isfinite(g) || !w.valid) return out;
	if (w.height <= g + 0.06f) return out;
	if ((w.type != WaterGround && w.type != SwampGround) || (r == "ingos" && w.type == WaterGround)) return out;
	if (floor && floor(p) > w.height + FloorClearance) return out;
	out.valid = true;
	out.height = w.height;
	out.type = w.type;
	return out;
}

Mask cellMask(const std::string& r, const LiquidAt& liquid, const GroundAt& ground, int cx, int cy, const FloorAt& floor) {
	Mask m;
	float low = INFINITY, high = -INFINITY;
	const float half = Step * 0.5f - 0.01f;
	for (int i = 0; i < Grid * Grid; ++i) {
		const int px = i % Grid, py = i / Grid;
		const Vec2 c{float(cx) * Cell + (float(px) + 0.5f) * Step, float(cy) * Cell + (float(py) + 0.5f) * Step};
		const Source hit = source(r, liquid, ground, c, floor);
		if (!hit.valid) continue;
		bool valid = true;
		for (const Vec2 o : {Vec2{-half, -half}, Vec2{half, -half}, Vec2{-half, half}, Vec2{half, half}}) {
			const Source corner = source(r, liquid, ground, {c.x + o.x, c.y + o.y}, floor);
			if (!corner.valid || corner.type != hit.type || std::fabs(corner.height - hit.height) > 0.30f) {
				valid = false;
				break;
			}
		}
		if (!valid) continue;
		float* t = &m.texels[size_t(i) * 4];
		t[0] = hit.type == WaterGround ? 1.0f : 0.0f;
		t[1] = hit.type == SwampGround ? 1.0f : 0.0f;
		t[2] = hit.height;
		t[3] = 1.0f;
		low = std::min(low, hit.height);
		high = std::max(high, hit.height);
		++m.count;
	}
	if (m.count == 0 || high - low + LayerHeight > MaxHeight) return Mask();
	m.low = low;
	m.high = high;
	return m;
}

void Climate::advance(float intensity, float elapsedHours, float seconds, float windX, float windY, float gust) {
	const float e = std::max(elapsedHours, 0.0f);
	const float target = clamp01(intensity), stepK = e / 0.25f;
	rain = rain < target ? std::min(target, rain + stepK) : std::max(target, rain - stepK);
	wetness = rain >= wetness ? rain : rain + (wetness - rain) * std::exp(-3.0f * e / 2.0f);
	const float k = seconds * (0.12f + 0.10f * clamp01(gust));
	const float period = 100.0f * 6.2831853071795864f;
	drift.x = std::fmod(drift.x + windX * k, period);
	drift.y = std::fmod(drift.y + windY * k, period);
	if (drift.x < 0) drift.x += period;
	if (drift.y < 0) drift.y += period;
}

float reveal(float age, float distance) { return smooth(0.0f, 1.0f, age) * (1.0f - smooth(Range - 8.0f, Range, distance)); }

float density(const std::array<float, 4>& texel, Vec2 xy, float z, Vec2 drift, const std::array<float, 2>& weights, float rv) {
	const float height = z - texel[2];
	const float layer = smooth(0.0f, 0.30f, height) * (1.0f - smooth(3.0f, 4.0f, height)) * std::exp(-std::max(height, 0.0f) * 0.30f);
	const float ax = xy.x + drift.x, ay = xy.y + drift.y;
	const float wisp = 0.55f + 0.35f * std::sin(ax * 0.12f + ay * 0.08f) + 0.10f * std::cos(-ax * 0.07f + ay * 0.10f);
	return maxDensity() * (texel[0] * weights[0] + texel[1] * weights[1]) * texel[3] * layer * wisp * rv;
}
}  // namespace mist
}  // namespace ei
