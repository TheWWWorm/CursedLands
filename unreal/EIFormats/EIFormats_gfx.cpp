#include "EIFormats_gfx.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace ei::gfx {

FogRange fogRange(float fogStart, bool farView, bool cave) {
	// gfx.gd fog_range: Far view stretches a cave's fog too (its start is the day fog's, fog_start).
	(void)cave;
	if (farView) return {fogStart * 1.4f, FarView};
	return {fogStart, FarClip};
}

float sunDay(float r, float g, float b) {
	const float x = std::clamp(((r + g + b) / 3.0f - 0.5f) / (0.78f - 0.5f), 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

float sunWarm(float r, float b) { return std::clamp((r - b) * 1.5f, 0.0f, 1.0f); }

std::array<float, 3> mistAlbedo(const std::array<float, 3>& fog) {
	return {fog[0] + (1.0f - fog[0]) * 0.5f, fog[1] + (1.0f - fog[1]) * 0.5f, fog[2] + (1.0f - fog[2]) * 0.5f};
}

float mistDensity(float r, float g, float b, bool cave) {
	return 0.0005f + 0.0015f * sunWarm(r, b) + 0.0007f * (1.0f - sunDay(r, g, b)) + (cave ? 0.0015f : 0.0f);
}

float dofPitchFactor(float depressionDegrees) {
	const float t = std::clamp((50.0f - depressionDegrees) / 25.0f, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

float contactSize(float figureRadius) { return std::max(0.9f, figureRadius * 2.6f); }

float contactFalloff(float d) {
	if (d <= 0.0f) return 1.0f;
	if (d >= 1.0f) return 0.0f;
	return d < 0.45f ? 1.0f + (0.55f - 1.0f) * (d / 0.45f) : 0.55f * (1.0f - (d - 0.45f) / 0.55f);
}

float cloudCoverage(const std::string& allod, float rain, float snow) {
	std::string a = allod;
	for (char& c : a) c = char(std::tolower(static_cast<unsigned char>(c)));
	const float fair = a == "ingos" ? 0.55f : a == "suslanger" ? 0.45f : 0.62f;
	return fair + (0.88f - fair) * std::clamp(std::max(rain, snow), 0.0f, 1.0f);
}

float cloudDaylight(float hour) {
	float h = std::fmod(hour, 24.0f);
	if (h < 0.0f) h += 24.0f;
	auto smooth = [](float a, float b, float x) {
		const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	};
	return smooth(4.0f, 6.0f, h) * (1.0f - smooth(18.0f, 20.0f, h));
}

float cloudStorm(float rain, float snow) { return std::clamp(std::max(rain, snow * 0.8f), 0.0f, 1.0f); }

OvercastLight overcast(const std::array<float, 3>& ambient, const std::array<float, 3>& sun, float storm, bool cave) {
	const float weight = cave ? 0.0f : std::clamp(storm, 0.0f, 1.0f) * sunDay(sun[0], sun[1], sun[2]);
	if (weight <= 0.0f) return {ambient, sun};
	// Godot's Color.srgb_to_linear / linear_to_srgb.
	const auto toLinear = [](float c) { return c < 0.04045f ? c * (1.0f / 12.92f) : std::pow((c + 0.055f) * (1.0f / 1.055f), 2.4f); };
	const auto toDisplay = [](float c) { return c < 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; };
	const float diffuse = 1.0f + (0.65f - 1.0f) * weight, direct = 1.0f + (0.14f - 1.0f) * weight;
	OvercastLight out;
	for (int i = 0; i < 3; ++i) {
		out.ambient[i] = toDisplay(toLinear(ambient[i]) * diffuse);
		out.sun[i] = toDisplay(toLinear(sun[i]) * direct);
	}
	return out;
}

float cloudStormWeight(float storm) { return 0.5f * std::clamp(storm, 0.0f, 1.0f); }

float cloudShadowOnSurface(float storm) { return 1.0f - 0.45f * std::clamp(storm, 0.0f, 1.0f); }

float cloudSpeed(float windForce, float storm) { return 10.0f + 6.0f * std::clamp(windForce, 0.0f, 1.0f) + 10.0f * storm; }

bool litParticle(int type) {
	static constexpr int Lit[] = {0x200f, 0x2031, 0x2032, 0x2033, 0x2007, 0x2008, 0x2013};
	return std::find(std::begin(Lit), std::end(Lit), type) != std::end(Lit);
}

bool glowParticle(int type) {
	static constexpr int Glow[] = {0x2000, 0x2001, 0x2002, 0x2003, 0x200b, 0x200c, 0x2010, 0x2011, 0x2012, 0x2015,
		0x2016, 0x2017, 0x2019, 0x2027, 0x2028, 0x2029, 0x202a, 0x202b, 0x202c, 0x202d, 0x202e, 0x2030,
		0x203d, 0x203e, 0x2041, 0x2042, 0x2043};
	return std::find(std::begin(Glow), std::end(Glow), type) != std::end(Glow);
}

float particleGain(int type, bool bloom, bool firelight) {
	if (!glowParticle(type) || (type == 0x2001 && firelight)) return 1.0f;
	return bloom ? GlowBoost : 1.0f;
}

std::array<float, 3> particleTint(const std::array<float, 3>& ambient, const std::array<float, 3>& sun) {
	return {std::min(ambient[0] + sun[0], 1.0f), std::min(ambient[1] + sun[1], 1.0f), std::min(ambient[2] + sun[2], 1.0f)};
}

float hazeWidth(float fireSize) { return 0.6f + fireSize * 0.8f; }

namespace {
float smooth01(float a, float b, float x) {
	const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}
}  // namespace

float haloSize(float radius) { return std::clamp(std::fabs(radius) * 0.9f, 2.5f, 9.0f); }

float haloNight(float r, float g, float b) { return 1.0f - smooth01(0.45f, 0.78f, (r + g + b) / 3.0f); }

std::vector<int> passLights(const std::vector<PassLight>& lights, Vec3 focus) {
	std::vector<std::array<float, 3>> found;
	for (size_t i = 0; i < lights.size(); ++i) {
		const float dx = lights[i].pos.x - focus.x, dy = lights[i].pos.y - focus.y, dz = lights[i].pos.z - focus.z;
		const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
		found.push_back({std::max(distance - lights[i].range, 0.0f), distance, float(i)});
	}
	std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a[0] != b[0] ? a[0] < b[0] : a[1] < b[1]; });
	std::vector<int> out;
	for (size_t i = 0; i < found.size() && i < 4; ++i) {
		out.push_back(int(found[i][2]));
	}
	return out;
}

float mapLightReach(const std::array<float, 3>& light, const std::array<float, 3>& sun, const std::array<float, 3>& ambient, float up, float radius, float height) {
	float reach = 0.0f;
	for (size_t i = 0; i < 3; ++i) {
		const float l = std::clamp(light[i], 0.0f, 1.0f), day = std::min(1.0f, std::max(ambient[i], sun[i] * up));
		if (l <= day) {
			continue;
		}
		if (height <= 0.0f) {
			reach = std::max(reach, radius * std::sqrt(1.0f - day / l));
			continue;
		}
		float lo = 0.0f, hi = radius;
		for (int step = 0; step < 16; ++step) {
			const float x = 0.5f * (lo + hi);
			(l * (1.0f - x * x / (radius * radius)) * height / std::sqrt(height * height + x * x) > day ? lo : hi) = x;
		}
		reach = std::max(reach, hi);
	}
	return reach;
}

std::array<float, 3> mapLightOver(const std::array<float, 3>& light, const std::array<float, 3>& sun, const std::array<float, 3>& ambient, float up) {
	const auto lin = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
	std::array<float, 3> over{};
	for (size_t i = 0; i < 3; ++i) {
		const float day = std::min(1.0f, std::max(ambient[i], sun[i] * up));
		over[i] = std::max(0.0f, lin(std::clamp(light[i], 0.0f, 1.0f)) - lin(day));
	}
	return over;
}

Flash startFlash(float now, float dist) {
	const float nearK = dist >= 0.0f ? 1.0f - smooth01(40.0f, 300.0f, dist) : 0.0f;
	Flash f;
	f.t0 = now;
	f.sky = FlashSkyFar + (FlashSkyNear - FlashSkyFar) * nearK;
	return f;
}

Flash hardFlash(float now) {
	Flash f;
	f.t0 = now;
	f.sky = 0.0f;
	f.hard = true;
	return f;
}

float flashLevel(Flash& f, float now) {
	const float t = now - f.t0;
	if (f.hard) return (f.rel >= 0.0f && now >= f.rel) || t >= f.life ? -1.0f : 1.0f;
	if (f.rel < 0.0f && t >= f.life) f.rel = f.t0 + f.life;  // lost delete: the light's own expiry
	float k = smooth01(0.0f, FlashAttack, t);
	if (f.rel >= 0.0f) k *= std::exp(-std::max(now - f.rel, 0.0f) / FlashDecay);
	if ((f.rel >= 0.0f && k < 0.02f) || t > FlashMaxSecs) return -1.0f;
	return k;
}

float flashEnergy(float k) {
	const float v = FlashPeak * k;  // Color.srgb_to_linear
	return v < 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

int noiseCells(int size, float frequency) { return std::max(1, int(std::lround(size * frequency))); }

namespace {
float lattice(int x, int y, int period, uint32_t seed) {
	x = ((x % period) + period) % period;
	y = ((y % period) + period) % period;
	uint32_t h = uint32_t(x) * 0x8da6b343u ^ uint32_t(y) * 0xd8163841u ^ seed * 0xcb1ab31fu;
	h ^= h >> 13;
	h *= 0x5bd1e995u;
	h ^= h >> 15;
	return float(h & 0xffffffu) / float(0xffffff);
}

float valueNoise(float u, float v, int period, uint32_t seed) {
	const int x0 = int(std::floor(u)), y0 = int(std::floor(v));
	const float fx = u - float(x0), fy = v - float(y0);
	const float sx = fx * fx * (3.0f - 2.0f * fx), sy = fy * fy * (3.0f - 2.0f * fy);
	const float a = lattice(x0, y0, period, seed), b = lattice(x0 + 1, y0, period, seed);
	const float c = lattice(x0, y0 + 1, period, seed), d = lattice(x0 + 1, y0 + 1, period, seed);
	return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sy;
}
}  // namespace

Image noiseNormalMap(int size, int cells, int octaves, float bump, uint32_t seed) {
	std::vector<float> h(size_t(size) * size);
	for (int y = 0; y < size; ++y)
		for (int x = 0; x < size; ++x) {
			float sum = 0.0f, amp = 1.0f, norm = 0.0f;
			int period = cells;
			for (int o = 0; o < octaves; ++o) {
				sum += amp * valueNoise(float(x) * period / size, float(y) * period / size, period, seed + uint32_t(o) * 977u);
				norm += amp;
				amp *= 0.5f;
				period *= 2;
			}
			h[size_t(y) * size + x] = sum / norm;
		}
	Image img;
	img.width = img.height = size;
	std::vector<uint8_t> px(size_t(size) * size * 4);
	auto at = [&](int x, int y) { return h[size_t((y + size) % size) * size + size_t((x + size) % size)]; };
	for (int y = 0; y < size; ++y)
		for (int x = 0; x < size; ++x) {
			const float dx = (at(x + 1, y) - at(x - 1, y)) * 0.5f * bump, dy = (at(x, y + 1) - at(x, y - 1)) * 0.5f * bump;
			const float l = std::sqrt(dx * dx + dy * dy + 1.0f);
			const float n[3] = {-dx / l, -dy / l, 1.0f / l};
			uint8_t* p = &px[(size_t(y) * size + x) * 4];
			for (int k = 0; k < 3; ++k) p[k] = uint8_t(std::lround((n[k] * 0.5f + 0.5f) * 255.0f));
			p[3] = uint8_t(std::lround(std::clamp(at(x, y), 0.0f, 1.0f) * 255.0f));
		}
	img.mips.push_back(std::move(px));
	return img;
}

Image normalizedNoiseMap(int size, int cells, int octaves, uint32_t seed) {
	Image img = noiseNormalMap(size, cells, octaves, 0.0f, seed);
	std::vector<uint8_t>& px = img.mips.front();
	int low = 255, high = 0;
	for (size_t i = 3; i < px.size(); i += 4) {
		low = std::min(low, int(px[i]));
		high = std::max(high, int(px[i]));
	}
	const float scale = high > low ? 255.0f / float(high - low) : 1.0f;
	for (size_t i = 3; i < px.size(); i += 4) px[i] = uint8_t(std::lround(float(int(px[i]) - low) * scale));
	return img;
}

void landSunVisibility(const float* heights, int width, int height, float highest, const std::array<float, 3>& toSun, float* out, int rowBegin, int rowEnd) {
	const float length = std::sqrt(toSun[0] * toSun[0] + toSun[1] * toSun[1] + toSun[2] * toSun[2]);
	if (length <= 0.0f || width < 2 || height < 2) return;
	const float sun[3] = {toSun[0] / length, toSun[1] / length, toSun[2] / length};
	const float axis[3] = {std::abs(sun[2]) < 0.99f ? 0.0f : 0.0f, std::abs(sun[2]) < 0.99f ? 0.0f : 1.0f, std::abs(sun[2]) < 0.99f ? 1.0f : 0.0f};
	float t[3] = {axis[1] * sun[2] - axis[2] * sun[1], axis[2] * sun[0] - axis[0] * sun[2], axis[0] * sun[1] - axis[1] * sun[0]};
	const float tl = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
	for (float& v : t) v /= tl;
	const float b[3] = {sun[1] * t[2] - sun[2] * t[1], sun[2] * t[0] - sun[0] * t[2], sun[0] * t[1] - sun[1] * t[0]};
	static const float ring[7][3] = {{0.0f, 0.0f, 0.25f}, {1.0f, 0.0f, 0.125f}, {0.5f, 0.8660254f, 0.125f}, {-0.5f, 0.8660254f, 0.125f}, {-1.0f, 0.0f, 0.125f}, {-0.5f, -0.8660254f, 0.125f}, {0.5f, -0.8660254f, 0.125f}};
	struct Tap { float ux, uy, rise, weight; };
	Tap taps[7];
	int count = 0;
	for (const auto& r : ring) {
		const float k = 0.8164966f * SunAngularRadius;
		float d[3];
		for (int c = 0; c < 3; ++c) d[c] = sun[c] + t[c] * r[0] * k + b[c] * r[1] * k;
		const float flat = std::sqrt(d[0] * d[0] + d[1] * d[1]);
		if (d[2] <= 0.0f) continue;  // under the horizon: blocked
		taps[count++] = flat > 1e-5f ? Tap{d[0] / flat, d[1] / flat, d[2] / flat, r[2]} : Tap{0.0f, 0.0f, 1e6f, r[2]};
	}
	const auto land = [&](float x, float y) {
		const int ix = std::min(int(x), width - 2), iy = std::min(int(y), height - 2);
		const float fx = x - float(ix), fy = y - float(iy);
		const float* row = heights + size_t(iy) * width + ix;
		const float a = row[0] + (row[1] - row[0]) * fx, c = row[width] + (row[width + 1] - row[width]) * fx;
		return a + (c - a) * fy;
	};
	constexpr float Step = 0.5f, Offset = 0.02f;
	for (int y = rowBegin; y < rowEnd; ++y)
		for (int x = 0; x < width; ++x) {
			const float start = heights[size_t(y) * width + x] + Offset;
			float seen = 0.0f;
			for (int i = 0; i < count; ++i) {
				const Tap& tap = taps[i];
				bool blocked = false;
				for (float s = Step;; s += Step) {
					const float z = start + s * tap.rise;
					const float px = float(x) + tap.ux * s, py = float(y) + tap.uy * s;
					if (z >= highest || px < 0.0f || py < 0.0f || px > float(width - 1) || py > float(height - 1)) break;
					if (land(px, py) > z) {
						blocked = true;
						break;
					}
				}
				if (!blocked) seen += tap.weight;
			}
			out[size_t(y) * width + x] = seen;
		}
}

float causticRamp(float v) {
	if (v <= 0.025f) return 1.0f;
	if (v >= 0.13f) return 0.0f;
	return 1.0f - (v - 0.025f) / (0.13f - 0.025f);
}

Image cellularPattern(int size, int cells, uint32_t seed) {
	// One jittered feature point per cell (the same lattice hash as the ripple noise).
	auto point = [&](int cx, int cy, float& px, float& py) {
		px = float(cx) + lattice(cx, cy, cells, seed);
		py = float(cy) + lattice(cx, cy, cells, seed ^ 0x9e3779b9u);
	};
	Image img;
	img.width = img.height = size;
	std::vector<uint8_t> px(size_t(size) * size * 4);
	for (int y = 0; y < size; ++y)
		for (int x = 0; x < size; ++x) {
			const float u = (x + 0.5f) * cells / size, v = (y + 0.5f) * cells / size;
			const int cx = int(std::floor(u)), cy = int(std::floor(v));
			float f1 = 1e9f, f2 = 1e9f;
			for (int dy = -2; dy <= 2; ++dy)
				for (int dx = -2; dx <= 2; ++dx) {
					float qx, qy;
					point(cx + dx, cy + dy, qx, qy);
					const float d = std::sqrt((qx - u) * (qx - u) + (qy - v) * (qy - v));
					if (d < f1) {
						f2 = f1;
						f1 = d;
					} else if (d < f2) {
						f2 = d;
					}
				}
			const uint8_t g = uint8_t(std::lround(causticRamp(f2 - f1) * 255.0f));
			uint8_t* p = &px[(size_t(y) * size + x) * 4];
			p[0] = p[1] = p[2] = g;
			p[3] = 255;
		}
	img.mips.push_back(std::move(px));
	return img;
}

bool skyRecapture(int captures, const std::array<float, 3>& captured, const std::array<float, 3>& now, float most, float least) {
	if (captures <= 0) return true;
	for (size_t i = 0; i < 3; ++i) {
		if (captured[i] <= 0.0f) {
			if (now[i] > 0.0f) return true;
			continue;
		}
		const float ratio = now[i] / captured[i];
		if (ratio > most || ratio < least) return true;
	}
	return false;
}

DiscLight discLight(const std::array<float, 3>& base, const std::array<float, 3>& sun, bool night, float lightLuminance) {
	const float a = night ? 0.99955f : 0.99965f, b = night ? 0.99975f : 0.9999f;
	const std::array<float, 3> disc = night ? std::array<float, 3>{0.95f * 1.4f, 0.97f * 1.4f, 1.4f}
		: std::array<float, 3>{sun[0] * 4.0f, sun[1] * 4.0f, sun[2] * 4.0f};
	const float weights[3] = {0.2126f, 0.7152f, 0.0722f};
	float radiance = 0.0f;
	for (int c = 0; c < 3; ++c) {
		const float o = std::max(base[c], 0.0f);
		radiance += weights[c] * (std::pow(o + disc[c], 2.2f) - std::pow(o, 2.2f));
	}
	const float pi = 3.14159265f;
	const float solid = 2.0f * pi * (1.0f - 0.5f * (a + b));
	DiscLight out;
	out.sourceAngle = 2.0f * std::acos(0.5f * (a + b)) * 180.0f / pi;
	out.specularScale = lightLuminance > 1e-4f ? DiscMirrorGain * radiance * solid / (pi * lightLuminance) : 0.0f;
	return out;
}

int alignNormals(const std::vector<Vec3>& positions, std::vector<Vec3>& normals, const std::vector<uint32_t>& indices, float minAgreement) {
	const size_t n = std::min(positions.size(), normals.size());
	std::vector<Vec3> sum(n, Vec3{0, 0, 0});
	std::vector<float> area(n, 0.0f);
	for (size_t t = 0; t + 2 < indices.size(); t += 3) {
		const uint32_t a = indices[t], b = indices[t + 1], c = indices[t + 2];
		if (a >= n || b >= n || c >= n) continue;
		const Vec3 u{positions[b].x - positions[a].x, positions[b].y - positions[a].y, positions[b].z - positions[a].z};
		const Vec3 v{positions[c].x - positions[a].x, positions[c].y - positions[a].y, positions[c].z - positions[a].z};
		// Outward: -(u x v), twice the area long.
		const Vec3 f{-(u.y * v.z - u.z * v.y), -(u.z * v.x - u.x * v.z), -(u.x * v.y - u.y * v.x)};
		const float len = std::sqrt(f.x * f.x + f.y * f.y + f.z * f.z);
		for (const uint32_t i : {a, b, c}) {
			sum[i] = {sum[i].x + f.x, sum[i].y + f.y, sum[i].z + f.z};
			area[i] += len;
		}
	}
	int flipped = 0;
	for (size_t i = 0; i < n; ++i) {
		const float len = std::sqrt(sum[i].x * sum[i].x + sum[i].y * sum[i].y + sum[i].z * sum[i].z);
		if (area[i] <= 0.0f || len < minAgreement * area[i]) continue;
		Vec3& m = normals[i];
		if (m.x * sum[i].x + m.y * sum[i].y + m.z * sum[i].z < 0.0f) {
			m = {-m.x, -m.y, -m.z};
			++flipped;
		}
	}
	return flipped;
}

float shakeAmplitude(float distance, float amp) {
	if (!(distance < 20.0f)) return 0.0f;
	return distance > 8.0f ? amp * (1.0f - (distance - 8.0f) / 12.0f) : amp;
}

bool addShake(std::vector<CameraShake>& shakes, float distance, float p2, float amp, float decay) {
	if (!(distance < 20.0f)) return false;
	shakes.push_back({0.0f, p2 * 30.0f, shakeAmplitude(distance, amp), decay});
	return true;
}

float advanceShakes(std::vector<CameraShake>& shakes, float dt) {
	const float ticks = dt / 0.055f;
	float lift = 0.0f;
	for (size_t i = 0; i < shakes.size();) {
		CameraShake& s = shakes[i];
		lift += std::exp(-s.decay * s.t) * std::cos(3.14159265f * 0.5f * s.t * 0.26666668f) * s.amp;
		s.t += ticks;
		if (s.t >= s.duration) {
			shakes.erase(shakes.begin() + std::ptrdiff_t(i));
		} else {
			++i;
		}
	}
	return lift;
}

std::vector<int64_t> rayShadowLights(const std::vector<RayLight>& lights, Vec3 focus, int limit) {
	std::vector<std::pair<float, int64_t>> found;
	for (const RayLight& l : lights) {
		if (!l.shown || l.energy <= 0.0f) {
			continue;
		}
		const float dx = l.pos.x - focus.x, dy = l.pos.y - focus.y, dz = l.pos.z - focus.z;
		const float d = std::max(std::sqrt(dx * dx + dy * dy + dz * dz) - l.range, 0.0f);
		if (d < RayShadowRadius) {
			found.emplace_back(d, l.id);
		}
	}
	std::sort(found.begin(), found.end());
	std::vector<int64_t> ids;
	for (size_t i = 0; i < found.size() && int(i) < limit; ++i) {
		ids.push_back(found[i].second);
	}
	return ids;
}

void stepPassPlaces(std::array<PassPlace, 4>& places, const std::vector<int>& chosen, float dt) {
	int most = -1;
	for (const int light : chosen) most = std::max(most, light);
	for (const PassPlace& p : places) most = std::max(most, int(p.key));
	std::vector<int64_t> keys(size_t(most + 1));
	for (size_t i = 0; i < keys.size(); ++i) keys[i] = int64_t(i);
	stepPassPlaces(places, keys, chosen, dt);
}

void stepPassPlaces(std::array<PassPlace, 4>& places, const std::vector<int64_t>& keys, const std::vector<int>& chosen, float dt) {
	for (PassPlace& p : places) {
		if (p.key < 0) {
			p = PassPlace{};
			continue;
		}
		const auto at = std::find(keys.begin(), keys.end(), p.key);
		if (at == keys.end()) {
			p = PassPlace{};  // its light is gone
		} else {
			p.light = int(at - keys.begin());
		}
	}
	const float move = std::max(dt, 0.0f) / PassFade;
	const auto isChosen = [&](int light) { return std::find(chosen.begin(), chosen.end(), light) != chosen.end(); };
	for (PassPlace& p : places) {
		if (p.light < 0) {
			continue;
		}
		p.share = isChosen(p.light) ? std::min(p.share + move, 1.0f) : std::max(p.share - move, 0.0f);
		if (p.share <= 0.0f && !isChosen(p.light)) {
			p = PassPlace{};
		}
	}
	for (const int light : chosen) {
		const bool placed = std::any_of(places.begin(), places.end(), [light](const PassPlace& p) { return p.light == light; });
		if (placed) {
			continue;
		}
		const auto empty = std::find_if(places.begin(), places.end(), [](const PassPlace& p) { return p.light < 0; });
		if (empty != places.end() && light >= 0 && size_t(light) < keys.size()) {
			empty->light = light;
			empty->key = keys[size_t(light)];
			empty->share = std::min(move, 1.0f);
		}
	}
}

float lightDistanceFade(float distance) {
	return 1.0f - std::min(std::max((distance - LightFadeBegin) / LightFadeLength, 0.0f), 1.0f);
}

ViewPlanes viewPlanes(Vec3 eye, Vec3 forward, Vec3 right, Vec3 up, float tanWide, float tanHigh) {
	const auto combine = [](Vec3 a, float x, Vec3 b, float y) {
		return Vec3{a.x * x + b.x * y, a.y * x + b.y * y, a.z * x + b.z * y};
	};
	const auto plane = [&](Vec3 outward) {
		const float length = std::sqrt(outward.x * outward.x + outward.y * outward.y + outward.z * outward.z);
		ViewPlane p;
		p.normal = {outward.x / length, outward.y / length, outward.z / length};
		p.d = p.normal.x * eye.x + p.normal.y * eye.y + p.normal.z * eye.z;
		return p;
	};
	return {plane(combine(forward, -1.0f, right, 0.0f)), plane(combine(right, 1.0f, forward, -tanWide)), plane(combine(right, -1.0f, forward, -tanWide)),
		plane(combine(up, 1.0f, forward, -tanHigh)), plane(combine(up, -1.0f, forward, -tanHigh))};
}

ViewPlanes shadowBudgetView(const ViewPlanes& view, bool directView, bool viewAlways) {
	// Zero normals at distance 0: no sphere is ever beyond one of them.
	return directView && !viewAlways ? ViewPlanes{} : view;
}

bool sphereInView(const ViewPlanes& planes, Vec3 c, float radius) {
	for (const ViewPlane& p : planes) {
		if (p.normal.x * c.x + p.normal.y * c.y + p.normal.z * c.z - p.d > radius) {
			return false;
		}
	}
	return true;
}

float shadowScore(float range, float strength, float distanceSquared) {
	if (range <= 0.0f || strength <= 0.0f || !std::isfinite(strength)) {
		return std::numeric_limits<float>::infinity();
	}
	return (1.0f + distanceSquared) / (range * range * strength);
}

bool ShadowBudget::resident(int64_t id) const {
	return share(id) >= 0.0f;
}

float ShadowBudget::share(int64_t id) const {
	for (const Resident& r : residents_) {
		if (r.id == id) {
			return r.strength;
		}
	}
	return -1.0f;
}

bool ShadowBudget::wanted(int64_t id) const {
	return std::any_of(wanted_.begin(), wanted_.end(), [id](const Want& w) { return w.id == id; });
}

void ShadowBudget::release(int64_t id) {
	residents_.erase(std::remove_if(residents_.begin(), residents_.end(), [id](const Resident& r) { return r.id == id; }), residents_.end());
	wanted_.erase(std::remove_if(wanted_.begin(), wanted_.end(), [id](const Want& w) { return w.id == id; }), wanted_.end());
	since_.erase(std::remove_if(since_.begin(), since_.end(), [id](const auto& s) { return s.first == id; }), since_.end());
}

void ShadowBudget::clear() {
	residents_.clear();
	wanted_.clear();
	since_.clear();
}

void ShadowBudget::advance(float dt) {
	now_ += dt;
	step(dt);
}

void ShadowBudget::step(float dt) {
	int lava = 0;
	const float move = std::max(dt, 0.0f) / ShadowFade;
	for (size_t i = 0; i < residents_.size();) {
		Resident& r = residents_[i];
		const bool up = wanted(r.id);
		r.strength = up ? std::min(r.strength + move, 1.0f) : std::max(r.strength - move, 0.0f);
		if (!up && r.strength <= 0.0f) {
			const int64_t id = r.id;
			since_.erase(std::remove_if(since_.begin(), since_.end(), [id](const auto& s) { return s.first == id; }), since_.end());
			residents_.erase(residents_.begin() + std::ptrdiff_t(i));
			continue;
		}
		lava += r.lava ? 1 : 0;
		++i;
	}
	// Reserved lava first (the order of wanted_). A new light starts at nothing and has its whole tenure from here.
	for (const Want& w : wanted_) {
		if (resident(w.id) || int(residents_.size()) >= limit_ || (w.lava && lava >= ShadowLavaLimit)) {
			continue;
		}
		residents_.push_back({w.id, 0.0f, w.lava});
		since_.emplace_back(w.id, now_);
		lava += w.lava ? 1 : 0;
	}
}

void ShadowBudget::assign(const std::vector<ShadowLight>& lights, Vec3 camera, Vec3 focus, const ViewPlanes& view) {
	struct Candidate {
		const ShadowLight* light;
		float score, rank;
		bool held;
	};
	const auto squared = [](Vec3 a, Vec3 b) {
		return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z);
	};
	std::vector<Candidate> fire, lava;
	for (const ShadowLight& l : lights) {
		if (!l.shown) {
			continue;
		}
		const float toCamera = squared(l.pos, camera);
		const float score = shadowScore(l.range, l.strength, l.lava ? squared(l.pos, focus) : squared(l.pos, focus) + toCamera * 0.15f);
		const float reach = ShadowDistance + (resident(l.id) ? ShadowDistanceMargin : 0.0f);
		if (std::isfinite(score) && toCamera < reach * reach && sphereInView(view, l.pos, l.range)) {
			(l.lava ? lava : fire).push_back({&l, score, score, false});
		}
	}
	const auto choose = [&](std::vector<Candidate>& list, int count, std::vector<Want>& out) {
		for (Candidate& c : list) {
			const int64_t id = c.light->id;
			const auto kept = std::find_if(since_.begin(), since_.end(), [id](const auto& s) { return s.first == id; });
			const bool incumbent = kept != since_.end() && resident(id);
			c.held = incumbent && now_ - kept->second < double(ShadowHold);
			c.rank = incumbent ? c.score / ShadowHysteresis : c.score;
		}
		std::sort(list.begin(), list.end(), [](const Candidate& a, const Candidate& b) {
			if (a.held != b.held) {
				return a.held;
			}
			if (a.rank != b.rank) {
				return a.rank < b.rank;
			}
			return a.light->id < b.light->id;
		});
		for (int i = 0; i < std::min(count, int(list.size())); ++i) {
			out.push_back({list[size_t(i)].light->id, list[size_t(i)].light->lava});
		}
	};
	std::vector<Want> selected;
	const int lavaCount = std::min(ShadowLavaLimit, int(lava.size()));
	choose(lava, lavaCount, selected);
	choose(fire, limit_ - lavaCount, selected);
	// Ineligibility is a hard release, not an outgoing fade: a hidden or far light must not keep a place from a visible one.
	const auto eligible = [&](int64_t id) {
		const auto matches = [id](const Candidate& c) { return c.light->id == id; };
		return std::any_of(fire.begin(), fire.end(), matches) || std::any_of(lava.begin(), lava.end(), matches);
	};
	residents_.erase(std::remove_if(residents_.begin(), residents_.end(), [&](const Resident& r) { return !eligible(r.id); }), residents_.end());
	wanted_ = selected;
	std::vector<std::pair<int64_t, double>> since;
	for (const Want& w : selected) {
		if (resident(w.id)) {
			const auto kept = std::find_if(since_.begin(), since_.end(), [&](const auto& s) { return s.first == w.id; });
			since.emplace_back(w.id, kept != since_.end() ? kept->second : now_);
		}
	}
	since_ = std::move(since);
	step(0.0f);
}

std::array<float, 3> arenaToSun() {
	const float x = -52.0f * 3.14159265f / 180.0f, y = -35.0f * 3.14159265f / 180.0f;
	return {std::sin(y) * std::cos(x), -std::cos(y) * std::cos(x), -std::sin(x)};
}

ArenaLight arenaLight(const std::array<float, 3>& sun, const std::array<float, 3>& ambient, float up, float shadow) {
	const auto decode = [](float c) {
		const float v = std::min(std::max(c, 0.0f), 1.0f);
		return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
	};
	ArenaLight out;
	for (size_t i = 0; i < 3; ++i) {
		const float d = std::min(std::max(ambient[i], sun[i] * up), 1.0f);
		out.skyDisplay[i] = d * shadow;
		const float sky = decode(out.skyDisplay[i]);
		out.sun[i] = std::max(decode(d) - sky, 0.0f) / std::max(up, 0.01f);
		out.fill[i] = std::max(decode(ambient[i]) - sky, 0.0f);
	}
	return out;
}

float arenaFilmic(float linear) {
	const auto curve = [](float c) {
		const float A = 0.88f, B = 0.60f, C = 0.10f, D = 0.20f, E = 0.01f, F = 0.30f;
		return (c * (A * c + C * B) + D * E) / (c * (A * c + B) + D * F) - E / F;
	};
	return curve(std::max(linear, 0.0f)) / curve(1.0f);
}

DisplayTransform displayTransform(bool pathTracing) {
	return pathTracing ? DisplayTransform{true, 1.82f} : DisplayTransform{false, 1.0f};
}

float cameraEV100(float fstop, float shutter, float iso) {
	return std::log2(fstop * fstop * shutter * 100.0f / std::max(1.0f, iso));
}

float sunIlluminance(float exposureBiasEV, float cameraEV) {
	return 3.14159265f * std::exp2(cameraEV - exposureBiasEV);
}

std::array<float, 3> sunLight(const std::array<float, 3>& sunlight, const std::array<float, 3>& ambient) {
	const auto decode = [](float c) {
		const float v = std::min(std::max(c, 0.0f), 1.0f);
		return v < 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
	};
	std::array<float, 3> out{};
	for (size_t i = 0; i < 3; ++i) out[i] = std::max(std::max(sunlight[i], 0.0f) - decode(ambient[i]), 0.0f);
	return out;
}

PathSky pathSky(const std::array<float, 3>& sunlight, const std::array<float, 3>& ambient, const std::array<float, 3>& sky) {
	const auto decode = [](float c) {
		const float v = std::min(std::max(c, 0.0f), 1.0f);
		return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
	};
	const float day = sunDay(sunlight[0], sunlight[1], sunlight[2]);
	const float colour[3] = {decode(sky[0]), decode(sky[1]), decode(sky[2])};
	const float luminance = colour[0] * 0.2126f + colour[1] * 0.7152f + colour[2] * 0.0722f;
	PathSky out{};
	for (size_t c = 0; c < 3; ++c) {
		const float base = decode(ambient[c]);
		// Borrow restrained chroma, not the dome's exposure; a black sky stays neutral.
		const float tint = luminance > 0.0001f ? std::min(std::max(colour[c] / luminance, 0.6f), 1.4f) : 1.0f;
		out.zenith[c] = base * (1.0f + (tint - 1.0f) * 0.35f * day) * (1.0f + (0.70f - 1.0f) * day);
		out.horizon[c] = base * (0.65f + (0.45f - 0.65f) * day);
		out.ground[c] = base * (0.12f + (0.06f - 0.12f) * day);
		out.fill[c] = (out.horizon[c] + 2.0f * out.zenith[c]) / 3.0f;
		out.sun[c] = decode(sunlight[c]);
	}
	return out;
}

float agxCurve(float x) {
	constexpr float cross = 0.18f, shoulder = 0.82f, contrast = 1.15f, white = 16.29f;
	const float crossPow = std::pow(cross, contrast);
	const float toe = (1.0f / cross - 1.0f) * crossPow;
	const float denom = crossPow + toe;
	const float slope = contrast * std::pow(cross, contrast - 1.0f) * toe / (denom * denom);
	const float w = (white - cross) * (white - cross) / shoulder * slope;
	if (x < cross) {
		const float t = std::pow(std::max(x, 0.0f), contrast);
		return t / (t + toe);
	}
	const float s = x - cross, ss = slope * s;
	return std::min(ss * (1.0f + s / w) / (1.0f + ss / shoulder) + cross, 1.0f);
}

std::array<float, 3> skyHorizon(const Image& sky00) {
	if (!sky00.valid()) return {0.25f, 0.45f, 0.7f};
	const int y = std::clamp(int(HorizonV * float(sky00.height)), 0, sky00.height - 1);
	const uint8_t* row = sky00.rgba().data() + size_t(y) * size_t(sky00.width) * 4;
	std::array<float, 3> sum{};
	for (int x = 0; x < sky00.width; ++x)
		for (int c = 0; c < 3; ++c) sum[c] += row[x * 4 + c] / 255.0f;
	for (float& c : sum) c /= float(sky00.width);
	return sum;
}

std::array<float, 3> horizonFog(const std::array<float, 3>& sky, const std::array<float, 3>& row, const std::array<float, 3>& ambient) {
	std::array<float, 3> out{};
	for (int c = 0; c < 3; ++c) out[c] = sky[c] + (row[c] * ambient[c] - sky[c]) * HorizonFog;
	return out;
}

float depthFogDensity(float start, float end) {
	return 1.5936243f * 10.0f / 0.69314718f / std::max(end - start, 1.0f);
}

float borderFog(float x, float y, float sizeX, float sizeY, float dist, float quadratic) {
	const float b = dist + 1.0f;
	const float lx = std::min(x - b, 0.0f), ly = std::min(y - b, 0.0f);
	const float hx = std::min(sizeX - b - x, 0.0f), hy = std::min(sizeY - b - y, 0.0f);
	const float d = std::sqrt(lx * lx + ly * ly + hx * hx + hy * hy);
	const float width = std::max(dist - 3.0f * quadratic, 1e-3f);
	const float f = std::min(d, width) / width;
	return f + (f * f - f) * quadratic;
}

float lowerSkyFog(float rayUp) {
	const float t = std::clamp(rayUp / 0.35f, 0.0f, 1.0f);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

float mistExtinctionScale(float mistPerMetre, float fogDensity) {
	// Per metre: density / 1000 x 100 x 1/2 = density x 0.05.
	return mistPerMetre / std::max(fogDensity * 0.05f, 1e-6f);
}

}  // namespace ei::gfx
