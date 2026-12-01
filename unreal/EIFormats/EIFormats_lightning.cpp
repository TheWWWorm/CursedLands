#include "EIFormats_lightning.h"

#include <algorithm>
#include <cmath>

namespace ei::lightning {

namespace {
// Godot real_t (float) Vector3 arithmetic, as both lightning paths use.
Vec3 add(Vec3 p, Vec3 q) { return {p.x + q.x, p.y + q.y, p.z + q.z}; }
Vec3 sub(Vec3 p, Vec3 q) { return {p.x - q.x, p.y - q.y, p.z - q.z}; }
Vec3 mul(Vec3 p, float s) { return {p.x * s, p.y * s, p.z * s}; }
Vec3 div(Vec3 p, float s) { return {p.x / s, p.y / s, p.z / s}; }
float length(Vec3 p) { return std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z); }
Vec3 cross(Vec3 p, Vec3 q) { return {p.y * q.z - p.z * q.y, p.z * q.x - p.x * q.z, p.x * q.y - p.y * q.x}; }
Vec3 normalized(Vec3 p) {
	const float l = p.x * p.x + p.y * p.y + p.z * p.z;
	return l == 0.0f ? Vec3{} : div(p, std::sqrt(l));
}
Vec3 lerp(Vec3 from, Vec3 to, float w) {
	return {from.x + (to.x - from.x) * w, from.y + (to.y - from.y) * w, from.z + (to.z - from.z) * w};
}
double u01(const Rand& rand) { return double(rand()) * 2.3283064e-10; }
double u2(const Rand& rand) { return double(rand()) * 4.656613e-10 - 1.0; }
// fistp under the default round-to-nearest-even mode.
int64_t fistp(float v) {
	const double floor = std::floor(double(v)), rest = double(v) - floor;
	const int64_t whole = int64_t(floor);
	return whole + ((rest > 0.5 || (rest == 0.5 && whole % 2 != 0)) ? 1 : 0);
}
}  // namespace

NoiseTables decodeTables(const Bytes& data) {
	NoiseTables tables{};
	for (int t = 0; t < TableCount; ++t) {
		if (data.size() < size_t(t + 1) * TableSize * 4) continue;
		for (int i = 0; i < TableSize; ++i) tables[t][i] = f32(data, (size_t(t) * TableSize + i) * 4);
	}
	return tables;
}

float amplitude(double param) { return param > 0.0 ? 1.5f : param == 0.0 ? 2.0f : 1.0f; }

double mainWidth(double param) {
	return param == 0.0 ? 4.0 : std::abs(param) * (param < 0.0 ? 1.5 : 1.0);
}

Key newKey(const Rand& rand, float amp) {
	const double x = u2(rand);
	const double y = u2(rand);
	float wx = float(x), wy = float(y);
	const float l = std::sqrt(wx * wx + wy * wy);
	if (l > 0.0001f) {
		wx = wx / l * amp;
		wy = wy / l * amp;
	} else {
		wx = amp;
		wy = 0.0f;
	}
	Key key;
	key.first = int(rand() % 16);
	key.second = int(rand() % 16);
	key.wx = wx;
	key.wy = wy;
	return key;
}

Bolt newBolt(float f, Vec3 shift, double width, float amp, const Rand& rand) {
	Bolt bolt;
	bolt.f = f;
	bolt.shift = shift;
	bolt.width = width;
	bolt.band = float(rand() & 3) * 0.25f;
	for (auto& axis : bolt.keys)
		for (auto& key : axis) key = newKey(rand, amp);
	return bolt;
}

std::vector<Bolt> newBolts(Vec3 a, Vec3 b, double param, const Rand& rand) {
	const float amp = amplitude(param);
	std::vector<Bolt> bolts;
	bolts.push_back(newBolt(0.0f, {}, mainWidth(param), amp, rand));
	const float len = length(sub(b, a));
	for (int i = 0; i < Branches; ++i) {
		if (param == 0.0) {
			const double x = u2(rand);
			const double y = u2(rand);
			const double z = u2(rand);
			const Vec3 shift = mul(mul(Vec3{float(x), float(y), float(z)}, 0.05f), len);
			const double w = 2.45 + u01(rand) * 2.8;
			bolts.push_back(newBolt(0.0f, shift, w, amp, rand));
		} else {
			const double w = (0.7 + u01(rand) * 0.8) * std::abs(param) * 0.5;
			bolts.push_back(newBolt(BranchF[i], {}, w, amp, rand));
		}
	}
	return bolts;
}

void advanceKeys(std::vector<Bolt>& bolts, float amp, const Rand& rand) {
	for (Bolt& bolt : bolts)
		for (auto& axis : bolt.keys) {
			axis[0] = axis[1];
			axis[1] = axis[2];
			axis[2] = newKey(rand, amp);
		}
}

int segmentCount(double len) {
	len = std::min(len, 15.0);
	return len < 10.0 ? 48 : std::clamp(int(std::round(5.0 * len)) & ~3, 4, 400);
}

std::array<double, 3> splineWeights(int tick, double frac) {
	const double t = std::fmod(double(tick) + frac, 4.0) / 4.0;
	return {0.5 - t + t * t * 0.5, t + 0.5 - t * t, t * t * 0.5};
}

std::array<int, 2> fineTables(const Rand& rand) {
	const int first = 16 + int(rand() % 16);
	const int second = 16 + int(rand() % 16);
	return {first, second};
}

std::vector<Vec3> points(Vec3 a, Vec3 b, const Bolt& bolt, int tick, double frac,
                         const NoiseTables& tables, std::array<int, 2> fine) {
	for (int v : fine)
		if (v < 0 || v >= TableCount) return {};
	for (const auto& axis : bolt.keys)
		for (const Key& k : axis)
			if (k.first < 0 || k.first >= TableCount || k.second < 0 || k.second >= TableCount) return {};
	const Vec3 pa = add(bolt.f > 0.0f ? lerp(b, a, bolt.f) : a, bolt.shift);
	const Vec3 pb = add(b, bolt.shift);
	const Vec3 d = sub(pb, pa);
	const int n = segmentCount(double(length(d)));
	const Vec3 p{float(d.y + 0.0666 * d.z), float(0.013 * d.z - d.x), float(-0.0666 * d.x - 0.013 * d.y)};
	const Vec3 q = mul(normalized(cross(d, p)), length(p));
	const std::array<double, 3> bw = splineWeights(tick, frac);
	const Vec3 step = div(d, float(n));
	std::vector<Vec3> out(size_t(n) + 1);
	for (int i = 0; i <= n; ++i) {
		double off[2] = {0.0, 0.0};
		for (int ax = 0; ax < 2; ++ax) {
			for (int k = 0; k < 3; ++k) {
				const Key& key = bolt.keys[ax][k];
				off[ax] += bw[k] * (double(key.wx) * tables[key.first][i] + double(key.wy) * tables[key.second][i]);
			}
			off[ax] += tables[fine[ax]][i];
		}
		out[i] = add(add(add(pa, mul(step, float(i))), mul(p, float(off[0]))), mul(q, float(off[1])));
	}
	return out;
}

Ribbon ribbon(const std::vector<Vec3>& pts, const Bolt& bolt, double param) {
	Ribbon r;
	r.width = bolt.width;
	const size_t n = pts.size();
	if (n == 0) return r;
	r.repeat = param < 0.0 ? 0.0 : double(length(sub(pts[n - 1], pts[0]))) * RepeatPerMetre;
	r.tv0 = param < 0.0 ? 0.0f : bolt.band;
	r.tv1 = r.tv0 + BandHeight;
	const float step = n > 1 ? float(r.repeat / double(n - 1)) : 0.0f;
	float s = r.repeat == 0.0 ? FixedTu : 0.0f;
	r.points.resize(n);
	for (size_t i = 0; i < n; ++i) {
		if (i > 0) s = s + step;
		r.points[i].position = pts[i];
		r.points[i].tu = s;
		r.points[i].alpha = (i == 0 || i == n - 1) ? 0.0f : 1.0f;
	}
	return r;
}

double rhw(double viewDepth) { return 1.0 / (ClipWScale * viewDepth); }

float halfWidthPixels(double width, double viewDepth) {
	return float(width * double(float(rhw(viewDepth))) * PixelScale);
}

float halfWidthWorld(double width, double tanHalfFov, double viewportWidth) {
	return float(width * PixelScale * 2.0 * tanHalfFov / (ClipWScale * viewportWidth));
}

std::vector<ScreenPoint> projectedStrip(const std::vector<ScreenPoint>& pts, double width) {
	const int n = int(pts.size());
	std::vector<ScreenPoint> out;
	out.reserve(size_t(n) * 2);
	for (int i = 0; i < n; ++i) {
		const ScreenPoint& p = pts[i];
		const ScreenPoint& first = pts[std::max(i - 1, 0)];
		const ScreenPoint& last = pts[std::min(i + 1, n - 1)];
		const float tx = last.x - first.x, ty = last.y - first.y;
		const float tl = std::sqrt(tx * tx + ty * ty);
		const float extent = float(width * double(p.w) * PixelScale);
		const double k = tl > 0.0f ? double(extent) / double(tl) : 0.0;
		out.push_back({float(p.x + ty * k), float(p.y - tx * k), p.z, p.w});
		out.push_back({float(p.x - ty * k), float(p.y + tx * k), p.z, p.w});
	}
	return out;
}

std::vector<uint32_t> stripIndices(int pointCount) {
	std::vector<uint32_t> out;
	for (int i = 1; i < pointCount; ++i) {
		const uint32_t a = uint32_t(i - 1) * 2, c = uint32_t(i) * 2;
		out.insert(out.end(), {a, a + 1, c, c, a + 1, c + 1});
	}
	return out;
}

std::vector<Vec3> glowEnds(Vec3 a, Vec3 b, double param) {
	if (param < 0.0) return {};
	if (param == 0.0) return {b, a};
	return {b};
}

float glowSize(Vec3 a, Vec3 b, double param) {
	const float size = length(sub(b, a)) * 0.11f;
	return param > 0.0 ? std::clamp(size, 0.5f, 1.2f) : size;
}

std::array<GlowSlice, GlowSlices> glowSlices(Vec3 point, Vec3 eye, float size, int64_t worldTick) {
	Vec3 direction = sub(eye, point);
	const float l = length(direction);
	if (l > 0.0f) direction = div(direction, l);
	const int64_t phase = worldTick % 15 + fistp(float(double(point.x) * 15.0)) % 15;
	const double cosine = std::cos(3.14159265358979323846 / 7.0);
	std::array<GlowSlice, GlowSlices> out{};
	for (int i = 0; i < GlowSlices; ++i) {
		const double f = i * 0.125;
		GlowSlice& s = out[i];
		s.centre = add(point, mul(mul(direction, float(f)), size));
		s.extent = float(std::sqrt(1.0 - f * f) * size);
		s.halfSize = float(double(s.extent) / cosine);
		const int frame = int(((phase + i * 2) % 15 + 15) % 15);
		const float x = float(frame & 3) * 0.25f, y = 0.75f - float(frame >> 2) * 0.25f;
		s.uv = {x, y, x + 0.25f, y + 0.25f};
		s.alpha = GlowAlpha;
	}
	return out;
}

int untilTick(int worldTick, double secs) {
	return secs < 0.0 ? -1 : worldTick + std::max(1, int(std::round(secs / 0.055)));
}

Lightning create(Vec3 a, Vec3 b, double param, const Rand& rand, int worldTick, double secs) {
	Lightning l;
	l.a = a;
	l.b = b;
	l.param = param;
	l.amp = amplitude(param);
	l.bolts = newBolts(a, b, param, rand);
	l.until = untilTick(worldTick, secs);
	return l;
}

void updateTick(Lightning& l, const Rand& rand) {
	++l.tick;
	if (l.tick % KeyTicks == 0) advanceKeys(l.bolts, l.amp, rand);
}

std::vector<Ribbon> ribbons(const Lightning& l, double frac, const NoiseTables& tables, const Rand& rand) {
	std::vector<Ribbon> out;
	out.reserve(l.bolts.size());
	for (const Bolt& bolt : l.bolts) {
		const std::array<int, 2> fine = fineTables(rand);
		out.push_back(ribbon(points(l.a, l.b, bolt, l.tick, frac, tables, fine), bolt, l.param));
	}
	return out;
}

std::vector<GlowSlice> glows(const Lightning& l, Vec3 eye, int64_t worldTick) {
	std::vector<GlowSlice> out;
	const float size = glowSize(l.a, l.b, l.param);
	for (const Vec3& end : glowEnds(l.a, l.b, l.param))
		for (const GlowSlice& s : glowSlices(end, eye, size, worldTick)) out.push_back(s);
	return out;
}

}  // namespace ei::lightning
