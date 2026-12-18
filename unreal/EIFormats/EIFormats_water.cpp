#include "EIFormats_water.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>

namespace ei::water {

namespace {
constexpr float Inf = std::numeric_limits<float>::infinity();
constexpr float TauF = 6.28318530717958647692f;
float mixf(float a, float b, float t) { return a + (b - a) * t; }
float len(const Vec2& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
float dot(const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }
Vec2 normalized(const Vec2& v) {
	const float l = len(v);
	return l > 0 ? Vec2{v.x / l, v.y / l} : Vec2{};
}
bool same(const Vec2& a, const Vec2& b) { return a.x == b.x && a.y == b.y; }
bool isZero(const Vec2& v) { return v.x == 0 && v.y == 0; }
float fract(float x) { return x - std::floor(x); }
float fposmod(float x, float m) {
	float r = std::fmod(x, m);
	if (r < 0) r += m;
	return r;
}
float glslSign(float x) { return x > 0 ? 1.0f : (x < 0 ? -1.0f : 0.0f); }
float moveToward(float from, float to, float delta) {
	return std::fabs(to - from) <= delta ? to : from + glslSign(to - from) * delta;
}
// Godot lerp_angle.
float lerpAngle(float from, float to, float w) {
	const float diff = std::fmod(to - from, TauF);
	const float dist = std::fmod(2.0f * diff, TauF) - diff;
	return from + dist * w;
}
bool emissive(const TerrainMaterial& m) {
	const Rgb e = materialE(m);
	return e[0] + e[1] + e[2] != 0.0f;
}
// The four grid steps in the remake's order (Vector2i LEFT, RIGHT, UP, DOWN).
constexpr int StepX[4] = {-1, 1, 0, 0};
constexpr int StepY[4] = {0, 0, -1, 1};
}  // namespace

float smoothstep(float e0, float e1, float x) {
	const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

float linear(float c) {
	c = std::clamp(c, 0.0f, 1.0f);
	return c < 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

Rgb linear(const Rgb& c) { return {linear(c[0]), linear(c[1]), linear(c[2])}; }

// ------------------------------------------------------------ SURFACE ----

std::array<bool, Materials> lavaMaterials(const Terrain& t) {
	std::array<bool, Materials> lava{};
	const size_t n = std::min(t.waterMat.size(), t.liquidGround.size());
	for (size_t i = 0; i < n; ++i)
		if (t.waterMat[i] < Materials && t.liquidGround[i] == LavaGround) lava[t.waterMat[i]] = true;
	return lava;
}

Surface surface(bool lavaMaterial, int liquidGround) {
	if (lavaMaterial) return Surface::Lava;
	return liquidGround == SwampGround ? Surface::Swamp : Surface::Water;
}

Surface surfaceAt(const Terrain& t, const std::array<bool, Materials>& lava, int material, float x, float y) {
	const bool isLava = material >= 0 && material < Materials && lava[material];
	const int w = t.sectorsX * Terrain::SECTOR, h = t.sectorsY * Terrain::SECTOR;
	if (w <= 0 || h <= 0 || t.liquidGround.size() < size_t(w) * h) return surface(isLava, NoGround);
	const int cx = std::clamp(int(std::floor(x)), 0, w - 1), cy = std::clamp(int(std::floor(y)), 0, h - 1);
	return surface(isLava, t.liquidGround[size_t(cy) * w + cx]);
}

bool underLava(const Terrain& t, const std::array<bool, Materials>& lava, const Vec3& at) {
	const int w = t.sectorsX * Terrain::SECTOR, h = t.sectorsY * Terrain::SECTOR;
	const int cx = int(std::floor(at.x)), cy = int(std::floor(at.y));
	if (cx < 0 || cy < 0 || cx >= w || cy >= h || t.waterMat.size() < size_t(w) * h) return false;
	const int m = t.waterMat[size_t(cy) * w + cx];
	return m < Materials && lava[m] && at.z < t.waterAt(at.x, at.y);
}

float surfaceFlag(Surface kind, bool surf, bool waterFx) {
	if (!waterFx) return 0.0f;
	return kind == Surface::Lava ? 32.0f : kind == Surface::Swamp ? 16.0f : surf ? 48.0f : 0.0f;
}

float vertexEmission(const TerrainMaterial& m) { return 1.0f + std::max(m.selfIllum, 0.0f); }

Rgb materialE(const TerrainMaterial& m) {
	const float k = m.selfIllum;
	return {std::min(m.color.r * k, 1.0f), std::min(m.color.g * k, 1.0f), std::min(m.color.b * k, 1.0f)};
}

bool seaMaterial(const std::string& prefix, int material) {
	if (prefix == "zone1") return material == 2;
	if (prefix == "zone7") return material == 0;
	if (prefix == "zone8") return material == 4;
	return false;
}

bool surfMaterial(const std::string& prefix, int material, bool lava) {
	return !lava && seaMaterial(prefix, material);
}

Coast buildCoast(const Terrain& t, int seaMaterialIndex) {
	const int w = t.sectorsX * Terrain::SECTOR + 1, h = t.sectorsY * Terrain::SECTOR + 1;
	if (w <= 1 || h <= 1 || t.heights.size() != size_t(w) * h || t.waterMat.size() != t.water.size()) return {};
	// All three maps drop their outermost sea vertices to zero. Use the
	// median of this sea's cells, ignoring unrelated rivers and ponds.
	std::vector<float> levels;
	for (size_t i = 0; i < t.water.size(); ++i)
		if (t.waterMat[i] == seaMaterialIndex && std::isfinite(t.water[i])) levels.push_back(t.water[i]);
	if (levels.empty()) return {};
	auto middle = levels.begin() + levels.size() / 2;
	std::nth_element(levels.begin(), middle, levels.end());
	const float seaLevel = *middle;
	// Seed both ends of each edge the sea intersects, including the fraction
	// of a metre up a beach. The edge of the map itself is never a beach.
	constexpr float offshore = 16.0f; // beyond the transition to open swell
	std::vector<float> d(t.heights.size(), offshore);
	auto edge = [&](int i, int j) {
		const float a = t.heights[i] - seaLevel, b = t.heights[j] - seaLevel;
		if ((a > 0) == (b > 0)) return;
		const float f = a / (a - b);
		d[i] = std::min(d[i], f);
		d[j] = std::min(d[j], 1.0f - f);
	};
	for (int i = 0; i < w * h; ++i) {
		if (i % w) edge(i, i - 1);
		if (i >= w) edge(i, i - w);
	}
	// Two chamfer sweeps on the metre grid. A second, signed pass below
	// smooths the heading around headlands without moving a straight shore.
	for (int step : {1, -1}) {
		for (int i = step > 0 ? 0 : w * h - 1; i >= 0 && i < w * h; i += step) {
			const int x = i % w, row = i - step * w;
			if (x - step >= 0 && x - step < w) d[i] = std::min(d[i], d[i - step] + 1.0f);
			if (row < 0 || row >= w * h) continue;
			d[i] = std::min(d[i], d[row] + 1.0f);
			if (x > 0) d[i] = std::min(d[i], d[row - 1] + 1.414214f);
			if (x + 1 < w) d[i] = std::min(d[i], d[row + 1] + 1.414214f);
		}
	}
	for (size_t i = 0; i < d.size(); ++i)
		if (t.heights[i] > seaLevel) d[i] = -d[i];
	Coast coast{w, h, d};
	for (int y = 1; y < h - 1; ++y) {
		for (int x = 1; x < w - 1; ++x) {
			const int i = y * w + x;
			coast.distance[i] = (4 * d[i] + d[i - w] + d[i + w] + d[i - 1] + d[i + 1]) * 0.125f;
		}
	}
	return coast;
}

Vec2 Coast::at(float x, float y) const {
	if (distance.empty()) return {};
	const int u = std::clamp(int(std::lround(x)), 0, width - 1);
	const int v = std::clamp(int(std::lround(y)), 0, height - 1);
	const int i = v * width + u;
	const float dx = distance[i + (u + 1 < width)] - distance[i - (u > 0)];
	const float dy = distance[i + (v + 1 < height ? width : 0)] - distance[i - (v > 0 ? width : 0)];
	return {distance[i], std::atan2(dy, dx)};
}

float rippleAmount(float wave, bool surf) {
	return surf ? 1.0f : std::clamp(0.25f + wave * 0.65f, 0.25f, 1.0f);
}

float underwaterK(float depth, float alpha) {
	if (depth < 0) return 0;
	return depth * depth / (15.0f * std::max(1.0f - alpha, 1e-3f));
}

float bedAbsorption(float alpha) { return 1.0f / (15.0f * std::max(1.0f - alpha, 1e-3f)); }

float bedLight(float k, float sunUp2) { return std::max(0.0f, 1.0f - sunUp2 * k); }

float bedSunUp2(float sunZ, bool sunOnly) { return sunOnly ? sunZ * sunZ : 1.0f; }

float waveSpecularLinear(float albedoLinear, float d, float s) {
	auto toSrgb = [](float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; };
	auto toLinear = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
	const float base = std::clamp(toSrgb(std::clamp(albedoLinear, 0.0f, 1.0f)) * std::min(d, 1.0f), 0.0f, 1.0f);
	return toLinear(std::clamp(base + s, 0.0f, 1.0f)) - toLinear(base);
}

float verticalDepth(float thickness, float viewDirZ) { return std::max(thickness, 0.0f) * std::fabs(viewDirZ); }

float shoreFade(float depth, bool swamp) { return smoothstep(0.0f, swamp ? SwampShoreFade : ShoreFade, depth); }

float fresnel(float nDotV) {
	return FresnelF0 + (1.0f - FresnelF0) * std::pow(1.0f - std::clamp(std::fabs(nDotV), 0.0f, 1.0f), FresnelPower);
}

float tileBlend(float q) { return 0.5f * (1.0f - smoothstep(0.0f, 0.5f, std::min(q, 1.0f - q))); }

namespace {
uint32_t tileAnimRandom(TileAnim& anim) {
	anim.random = anim.random * 214013u + 2531011u;
	return (anim.random >> 16) & 0x7fffu;
}
}  // namespace

TileAnim tileAnim(const Terrain& terrain, uint32_t seed) {
	TileAnim anim;
	const int width = terrain.sectorsX * Terrain::TILES, height = terrain.sectorsY * Terrain::TILES;
	if (terrain.animatedTiles.empty() || terrain.waterTile.size() != size_t(width) * height) return anim;
	std::vector<int> frames(0x4000, 0);
	for (const auto& [code, count] : terrain.animatedTiles)
		if (code >= 0 && code < 0x4000) frames[size_t(code)] = count;
	anim.width = width;
	anim.height = height;
	anim.random = seed;
	for (int i = 0; i < width * height; ++i) {
		const int32_t code = terrain.waterTile[size_t(i)];
		if (code < 0) continue;
		const int tile = code & 0x3fff, count = frames[size_t(tile)];
		if (count <= 1) continue;
		int type = tile < int(terrain.tileTypes.size()) ? terrain.tileTypes[size_t(tile)] : 15;
		if (type < 0 || type > 15) type = 15;
		anim.cells.push_back(i);
		anim.frames.push_back(uint8_t(std::min(count, 255)));
		anim.frame.push_back(uint8_t(tileAnimRandom(anim) % uint32_t(std::min(count, 255))));
		anim.place.push_back(uint8_t(code & 63));
		anim.speed.push_back(int16_t(TileAnimSpeed[size_t(type)]));
	}
	return anim;
}

bool stepTileAnim(TileAnim& anim, int mapTick) {
	if (anim.empty() || mapTick % TileAnimEvery != 0) return false;
	++anim.steps;
	bool changed = false;
	for (size_t i = 0; i < anim.cells.size(); ++i) {
		if (anim.frame[i] == 0 && anim.speed[i] < 1000 && tileAnimRandom(anim) % 1000u + 1u > uint32_t(anim.speed[i])) continue;
		anim.frame[i] = uint8_t((anim.frame[i] + 1) % anim.frames[i]);
		++anim.moved;
		changed = true;
	}
	return changed;
}

std::vector<uint8_t> tileAnimTexels(const TileAnim& anim) {
	std::vector<uint8_t> out(size_t(anim.width) * anim.height * 2, 0);
	for (size_t i = 0; i < anim.cells.size(); ++i) {
		out[size_t(anim.cells[i]) * 2] = anim.frame[i];
		out[size_t(anim.cells[i]) * 2 + 1] = anim.place[i];
	}
	return out;
}

TileColours tileColours(const Terrain& terrain, const Image& packedAtlases) {
	TileColours out;
	const int width = terrain.sectorsX * Terrain::TILES, height = terrain.sectorsY * Terrain::TILES;
	if (terrain.waterTile.size() != size_t(width) * height || !packedAtlases.valid() || terrain.tileSize <= 0) return out;
	const int perRow = terrain.textureSize / terrain.tileSize;
	int level = 0;
	while ((terrain.tileSize >> level) > 1) ++level;
	if (perRow <= 0 || size_t(level) >= packedAtlases.mips.size()) return out;
	const int mipW = std::max(1, packedAtlases.width >> level), mipH = std::max(1, packedAtlases.height >> level);
	const std::vector<uint8_t>& mip = packedAtlases.mips[size_t(level)];
	if (mip.size() < size_t(mipW) * mipH * 4) return out;
	std::vector<uint8_t> known(size_t(width) * height, 0);
	out.rgba.assign(size_t(width) * height * 4, 255);
	uint64_t sum[3] = {0, 0, 0};
	size_t count = 0;
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) {
			const int32_t code = terrain.waterTile[size_t(y) * width + x];
			if (code < 0) continue;
			const int tile = code & 63, atlas = (code >> 6) & 255;
			// Tile rows count from the bottom of each stored atlas (Terrain::tileUV).
			const int tx = tile % perRow, ty = atlas * perRow + perRow - 1 - tile / perRow;
			if (tx >= mipW || ty >= mipH) continue;
			const uint8_t* src = mip.data() + (size_t(ty) * mipW + tx) * 4;
			uint8_t* dst = out.rgba.data() + (size_t(y) * width + x) * 4;
			for (int c = 0; c < 3; ++c) {
				dst[c] = src[c];
				sum[c] += src[c];
			}
			known[size_t(y) * width + x] = 1;
			++count;
		}
	if (count == 0) {
		out.rgba.clear();
		return out;
	}
	// Two rings reach everything a bilinear lookup or the 0.9-tile wobble can read.
	for (int ring = 0; ring < 3; ++ring) {
		std::vector<uint8_t> next = known;
		for (int y = 0; y < height; ++y)
			for (int x = 0; x < width; ++x) {
				if (known[size_t(y) * width + x]) continue;
				int total[3] = {0, 0, 0}, n = 0;
				for (int dy = -1; dy <= 1; ++dy)
					for (int dx = -1; dx <= 1; ++dx) {
						const int nx = x + dx, ny = y + dy;
						if (nx < 0 || ny < 0 || nx >= width || ny >= height || !known[size_t(ny) * width + nx]) continue;
						const uint8_t* p = out.rgba.data() + (size_t(ny) * width + nx) * 4;
						for (int c = 0; c < 3; ++c) total[c] += p[c];
						++n;
					}
				if (n == 0) continue;
				uint8_t* dst = out.rgba.data() + (size_t(y) * width + x) * 4;
				for (int c = 0; c < 3; ++c) dst[c] = uint8_t((total[c] + n / 2) / n);
				next[size_t(y) * width + x] = 1;
			}
		known.swap(next);
	}
	for (size_t i = 0; i < known.size(); ++i)
		if (!known[i])
			for (int c = 0; c < 3; ++c) out.rgba[i * 4 + c] = uint8_t(sum[c] / count);
	out.width = width;
	out.height = height;
	return out;
}

float swampSediment(float broad, float eddy) {
	return smoothstep(0.22f, 0.78f, broad * SwampBroad.weight + eddy * SwampEddy.weight);
}

float swampRippleScale(float sediment) { return mixf(1.05f, 1.9f, sediment); }

Body swampBody(float depth, float sediment) {
	const float tint = 1.0f - std::exp(-depth * mixf(0.6f, 0.9f, sediment));
	const Rgb shallow = linear(Rgb{mixf(0.28f, 0.23f, sediment), mixf(0.36f, 0.39f, sediment), mixf(0.16f, 0.20f, sediment)});
	const Rgb deep = linear(Rgb{mixf(0.10f, 0.15f, sediment), mixf(0.21f, 0.27f, sediment), mixf(0.10f, 0.13f, sediment)});
	Body b;
	for (int i = 0; i < 3; ++i) b.colour[i] = mixf(shallow[i], deep[i], tint);
	b.alpha = (0.72f + 0.25f * (1.0f - std::exp(-depth * 1.8f))) * shoreFade(depth, true);
	return b;
}

Rgb swampSky(const Rgb& c) {
	const float lum = c[0] * 0.2126f + c[1] * 0.7152f + c[2] * 0.0722f;
	const float blue = std::clamp((c[2] - c[0]) / std::max(lum, 0.001f), 0.0f, 1.0f);
	const Rgb olive{lum * 0.72f, lum * 0.86f, lum * 0.52f};
	return {mixf(c[0], olive[0], blue * 0.92f), mixf(c[1], olive[1], blue * 0.92f), mixf(c[2], olive[2], blue * 0.92f)};
}

float surfFoam(float a, float b, float depth, float surf) {
	if (surf <= 0) return 0;
	const float band = 1.0f - smoothstep(0.0f, 0.45f, depth);
	const float foam = smoothstep(0.55f, 0.75f, a * SurfA.weight + b * SurfB.weight + band * 0.45f - 0.25f) * band * surf;
	return foam * smoothstep(0.0f, 0.06f, depth);
}

Vec3 rainRings(const Vec3& p, float now, float pixelWidth) {
	const Vec2 q = plane(p);
	const Vec2 grid{q.x * 1.25f, q.y * 1.25f};
	const Vec2 base{std::floor(grid.x), std::floor(grid.y)};
	Vec2 sum{};
	float crest = 0;
	const float width = std::max(0.075f, pixelWidth * 0.75f);
	for (int y = -1; y <= 1; ++y)
		for (int x = -1; x <= 1; ++x) {
			const Vec2 cell{base.x + float(x), base.y + float(y)};
			const float hx = fract(std::sin(cell.x * 127.1f + cell.y * 311.7f) * 43758.5453f);
			const float hy = fract(std::sin(cell.x * 269.5f + cell.y * 183.3f) * 43758.5453f);
			const float hz = fract(std::sin(cell.x * 419.2f + cell.y * 371.9f) * 43758.5453f);
			const float age = fract(now * 0.85f + hz);
			const Vec2 delta{grid.x - cell.x - (0.2f + hx * 0.6f), grid.y - cell.y - (0.2f + hy * 0.6f)};
			const float distance = len(delta);
			const float ring = distance - age * 0.80f;
			const float life = smoothstep(0.02f, 0.10f, age) * (1.0f - age) * (1.0f - age);
			const float envelope = (1.0f - smoothstep(0.0f, width, std::fabs(ring))) * life;
			const float k = std::sin(ring * 3.14159f / width) * envelope / std::max(distance, 0.001f);
			sum.x += delta.x * k;
			sum.y += delta.y * k;
			crest = std::max(crest, (1.0f - smoothstep(width * 0.3f, width, std::fabs(ring))) * life);
		}
	return {sum.x, -sum.y, crest};
}

float rainWeight(float rain, float coverAboveSurface, float pixelWidth) {
	if (rain <= 0.001f) return 0;
	const float exposed = 1.0f - smoothstep(0.08f, 0.40f, coverAboveSurface);
	const float resolved = 1.0f - smoothstep(0.25f, 0.6f, pixelWidth);
	return exposed * resolved > 0.001f ? rain * exposed * resolved : 0.0f;
}

float reflectionWeight(float fres, float rainSlopeLength, float rainCrest, bool swamp, float sediment) {
	float w = fres + std::max(std::min(rainSlopeLength * 0.6f, 0.18f), rainCrest);
	if (swamp) w = std::max(w, mixf(0.03f, 0.055f, sediment));
	return w;
}

float sceneReflectionFloor(float fres, float mirror) {
	return std::min(fres * mixf(2.0f, 6.0f, mirror), mixf(0.2f, 0.35f, mirror));
}

float mirrorRippleScale(float mirror) { return mixf(1.0f, 0.25f, mirror); }

std::array<float, 4> reflectionOverSky(const Rgb& sky, float weight, const std::array<float, 4>& scene, float minimumWeight) {
	const float sceneWeight = std::max(weight, minimumWeight);
	const float coverage = std::clamp(scene[3], 0.0f, 1.0f);
	const float resultWeight = mixf(weight, sceneWeight, coverage);
	std::array<float, 4> out{};
	for (int i = 0; i < 3; ++i)
		out[i] = mixf(weight * sky[i], sceneWeight * scene[i], coverage) / std::max(resultWeight, 0.000001f);
	out[3] = resultWeight;
	return out;
}

float finalReflection(float w, float foam, float shore, bool swamp) {
	w *= (1.0f - foam) * shore;
	return swamp ? std::min(w, SwampReflectionCap) : w;
}

float glint(float nDotH, float foam, float shore, bool swamp, bool sunUp) {
	if (!sunUp) return 0;
	const float g = GlintPeak * std::pow(std::max(nDotH, 0.0f), GlintPower) * (1.0f - foam) * shore;
	return swamp ? g * 0.4f : g;
}

Composite compose(float a, float w) {
	Composite c;
	c.alpha = 1.0f - (1.0f - a) * (1.0f - w);
	const float A = std::max(c.alpha, 1e-3f);
	c.albedoScale = (1.0f - w) * a / A;
	c.emissionScale = 1.0f / A;
	return c;
}

float lavaHeat(float n1, float n2, float grain) { return smoothstep(0.32f, 0.68f, n1 * 0.4f + n2 * 0.4f + grain * 0.2f); }

LavaShade lavaShade(const Rgb& tile, float heat) {
	static constexpr Rgb Body{1.0f, 0.75f, 0.55f}, Hot{1.0f, 0.35f, 0.05f};
	LavaShade s;
	const float glow = mixf(0.08f, 3.8f, heat * heat), core = std::pow(heat, 4.0f) * 1.8f;
	for (int i = 0; i < 3; ++i) {
		s.albedo[i] = tile[i] * mixf(0.08f, 0.25f, heat);
		s.emission[i] = tile[i] * glow * Body[i] + Hot[i] * core;
	}
	return s;
}

bool basinWater(const std::string& templ, const std::string& texture) {
	return templ == "stst101" && lower(texture) == "pool00";
}

bool basinTriangle(const Vec3& a, const Vec3& b, const Vec3& c, const Vec2& ua, const Vec2& ub, const Vec2& uc) {
	bool liquid = std::fabs(a.z - b.z) < 0.001f && std::fabs(a.z - c.z) < 0.001f;
	for (const Vec2* uv : {&ua, &ub, &uc}) liquid = liquid && uv->x < 0.37f && uv->y > 0.37f;
	return liquid;
}

BasinSplit splitBasin(const FigMesh& mesh) {
	BasinSplit out{mesh, mesh};
	out.stone.indices.clear();
	out.water.indices.clear();
	const bool uv = mesh.uv.size() == mesh.positions.size();
	for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
		const uint32_t a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
		const bool water = uv && basinTriangle(mesh.positions[a], mesh.positions[b], mesh.positions[c], mesh.uv[a], mesh.uv[b], mesh.uv[c]);
		std::vector<uint32_t>& into = water ? out.water.indices : out.stone.indices;
		into.insert(into.end(), {a, b, c});
	}
	return out;
}

// ------------------------------------------------------------ CURRENT ----

CurrentGrid currentGrid(const Terrain& t, const std::array<bool, Materials>& lava) {
	CurrentGrid g;
	g.width = t.sectorsX * Terrain::SECTOR + 1;
	g.height = t.sectorsY * Terrain::SECTOR + 1;
	const size_t count = size_t(g.width) * g.height;
	g.base.assign(count, Inf);
	g.owners.assign(count, -1);
	g.ground = t.heights;
	for (const TerrainSector& s : t.sectors) {
		const MeshArrays& w = s.water;
		if (w.positions.size() % 9 != 0 || w.material.size() != w.positions.size()) continue;
		for (size_t first = 0; first < w.positions.size(); first += 9) {
			const int tx = int(std::lround(w.positions[first].x / 2.0f)), ty = int(std::lround(w.positions[first].y / 2.0f));
			if (tx < 0 || ty < 0 || tx * 2 + 2 >= g.width || ty * 2 + 2 >= g.height) continue;
			const size_t cell = size_t(ty) * 2 * (g.width - 1) + size_t(tx) * 2;
			const int lg = cell < t.liquidGround.size() ? t.liquidGround[cell] : NoGround;
			const bool clear = lg != LavaGround && lg != SwampGround && lg != NoGround;
			for (int lane = 0; lane < 9; ++lane) {
				const size_t index = size_t(ty * 2 + lane / 3) * g.width + tx * 2 + lane % 3;
				const int m = w.material[first + lane] % Materials;
				const float h = w.positions[first + lane].z;
				bool admitted = clear && m < int(t.materials.size()) && !lava[m];
				if (admitted) {
					const TerrainMaterial& mat = t.materials[m];
					admitted = (mat.type == 2 || mat.type == 3) && !emissive(mat) && !seaMaterial(t.prefix, m);
				}
				int& owner = g.owners[index];
				if (!admitted || (owner >= 0 && (owner != m || std::fabs(g.base[index] - h) > 0.001f))) {
					if (owner != Conflict) ++g.conflicts;
					owner = Conflict;
				} else if (owner != Conflict) {
					owner = m;
					g.base[index] = h;
				}
			}
		}
	}
	return g;
}

float difference(float centre, float left, float right) {
	if (std::isfinite(left) && std::isfinite(right)) return (right - left) * 0.5f;
	if (std::isfinite(left)) return centre - left;
	return std::isfinite(right) ? right - centre : 0.0f;
}

namespace {
// extend_reaches: continue authored slopes through their connected level reaches.
void extendReaches(int w, int h, const std::vector<float>& heights, const std::vector<int>& material,
		const std::vector<int>& active, std::vector<Vec2>& gradient) {
	const size_t count = heights.size();
	std::vector<int> distance(count, -1), side(count, 0);
	std::vector<float> strength(count, 0.0f);
	std::vector<int> queue;
	for (int i : active) {
		const float slope = len(gradient[i]);
		if (slope < 0.04f) continue;
		distance[i] = 0;
		strength[i] = std::clamp(slope, 0.08f, 0.15f);
		queue.push_back(i);
	}
	const size_t seeds = queue.size();
	if (seeds == 0) return;
	for (size_t at = 0; at < queue.size(); ++at) {
		const int i = queue[at], x = i % w, y = i / w;
		for (int k = 0; k < 4; ++k) {
			const int px = x + StepX[k], py = y + StepY[k];
			if (px < 0 || py < 0 || px >= w || py >= h) continue;
			const int j = py * w + px;
			if (distance[j] >= 0 || !std::isfinite(heights[j]) || material[j] != material[i]) continue;
			int sign = side[i];
			if (distance[i] == 0) {
				const float along = float(StepX[k]) * gradient[i].x + float(StepY[k]) * gradient[i].y;
				if (std::fabs(along) < len(gradient[i]) * 0.25f) continue;
				sign = along > 0 ? 1 : -1;
			}
			distance[j] = distance[i] + 1;
			side[j] = sign;
			strength[j] = strength[i];
			queue.push_back(j);
		}
	}
	if (queue.size() == seeds) return;
	std::vector<Vec2> banks(count);
	std::vector<int> shores;
	for (int i : active) {
		const int x = i % w, y = i / w;
		Vec2 normal{}, first{};
		for (int k = 0; k < 4; ++k) {
			const int px = x + StepX[k], py = y + StepY[k];
			const bool outside = px < 0 || py < 0 || px >= w || py >= h;
			if (outside || !std::isfinite(heights[size_t(py) * w + px]) || material[size_t(py) * w + px] != material[i]) {
				normal.x += float(StepX[k]);
				normal.y += float(StepY[k]);
				first = {float(StepX[k]), float(StepY[k])};
			}
		}
		if (!isZero(first)) {
			banks[i] = normalized(isZero(normal) ? first : normal);
			shores.push_back(i);
		}
	}
	for (size_t at = 0; at < shores.size(); ++at) {
		const int i = shores[at], x = i % w, y = i / w;
		for (int k = 0; k < 4; ++k) {
			const int px = x + StepX[k], py = y + StepY[k];
			if (px < 0 || py < 0 || px >= w || py >= h) continue;
			const int j = py * w + px;
			if (!isZero(banks[j]) || !std::isfinite(heights[j]) || material[j] != material[i]) continue;
			banks[j] = banks[i];
			shores.push_back(j);
		}
	}
	for (int i : queue) {
		if (distance[i] == 0) continue;
		const int x = i % w, y = i / w;
		Vec2 away{};
		for (int k = 0; k < 4; ++k) {
			const int px = x + StepX[k], py = y + StepY[k];
			if (px < 0 || py < 0 || px >= w || py >= h) continue;
			const int j = py * w + px;
			if (material[j] == material[i] && distance[j] >= 0 && distance[j] < distance[i] &&
					(distance[j] == 0 || side[j] == side[i])) {
				away.x -= float(StepX[k]);
				away.y -= float(StepY[k]);
			}
		}
		const Vec2 n = normalized(away);
		Vec2 direction{n.x * float(side[i]), n.y * float(side[i])};
		const float along = dot(direction, banks[i]);
		const Vec2 tangent{direction.x - banks[i].x * along, direction.y - banks[i].y * along};
		if (dot(tangent, tangent) > 0.04f) direction = normalized(tangent);
		gradient[i] = {direction.x * strength[i], direction.y * strength[i]};
	}
}
}  // namespace

std::vector<float> buildCurrent(int w, int h, const std::vector<float>& rest, const std::vector<int>& material,
		const std::vector<float>& bed, const std::vector<float>& levels) {
	const size_t count = size_t(std::max(w, 0)) * size_t(std::max(h, 0));
	if (w < 1 || h < 1 || count > 4194304 || rest.size() != count || material.size() != count || bed.size() != count) return {};
	std::vector<float> heights(count, Inf);
	std::vector<Vec2> gradient(count);
	std::vector<int> active;
	for (size_t i = 0; i < count; ++i) {
		const int m = material[i];
		if (m < 0 || m >= int(levels.size())) continue;
		const float height = rest[i] + levels[m];
		if (!std::isfinite(height) || !std::isfinite(bed[i]) || height < bed[i] - BuriedTolerance) continue;
		heights[i] = height;
		active.push_back(int(i));
	}
	for (int i : active) {
		const int x = i % w, y = i / w;
		const float a = x > 0 ? heights[i - 1] : Inf, b = x + 1 < w ? heights[i + 1] : Inf;
		const float c = y > 0 ? heights[i - w] : Inf, d = y + 1 < h ? heights[i + w] : Inf;
		gradient[i] = {difference(heights[i], a, b), difference(heights[i], c, d)};
	}
	extendReaches(w, h, heights, material, active, gradient);
	std::vector<float> result(count * 4, 0.0f);
	for (int i : active) {
		const int x = i % w, y = i / w;
		Vec2 sum{};
		float weight = 0;
		for (int dy = -2; dy <= 2; ++dy) {
			if (y + dy < 0 || y + dy >= h) continue;
			for (int dx = -2; dx <= 2; ++dx) {
				if (x + dx < 0 || x + dx >= w) continue;
				const int j = i + dy * w + dx;
				if (!std::isfinite(heights[j])) continue;
				const float wt = float((3 - std::abs(dx)) * (3 - std::abs(dy)));
				sum.x += gradient[j].x * wt;
				sum.y += gradient[j].y * wt;
				weight += wt;
			}
		}
		float bend = 0;
		for (int axis = 0; axis < 2; ++axis) {
			const int step = axis == 0 ? 2 : w * 2;
			const int coordinate = axis == 0 ? x : y, limit = axis == 0 ? w : h;
			const bool left = coordinate >= 2 && std::isfinite(heights[i - step]);
			const bool right = coordinate + 2 < limit && std::isfinite(heights[i + step]);
			const Vec2 a = left ? gradient[i - step] : gradient[i];
			const Vec2 b = right ? gradient[i + step] : gradient[i];
			const float div = left && right ? 4.0f : 2.0f;
			const Vec2 delta{(b.x - a.x) / div, (b.y - a.y) / div};
			bend += dot(delta, delta);
		}
		// The remake stores (-sum.x, sum.y) / weight: downhill Godot x / z.
		result[size_t(i) * 4] = -sum.x / weight;
		result[size_t(i) * 4 + 1] = -sum.y / weight;
		result[size_t(i) * 4 + 2] = std::sqrt(bend);
		result[size_t(i) * 4 + 3] = 1.0f;
	}
	return result;
}

std::vector<float> buildCurrent(const CurrentGrid& g, const std::vector<float>& levels) {
	return buildCurrent(g.width, g.height, g.base, g.owners, g.ground, levels);
}

Vec3 sampleCurrent(const std::vector<float>& values, int w, int h, float x, float y) {
	if (!std::isfinite(x) || !std::isfinite(y) || x < 0 || y < 0 || x > float(w - 1) || y > float(h - 1) || w < 2 || h < 2 ||
			values.size() != size_t(w) * h * 4)
		return {};
	const int cx = std::min(int(std::floor(x)), w - 2), cy = std::min(int(std::floor(y)), h - 2);
	const float fx = x - float(cx), fy = y - float(cy);
	auto at = [&](int ix, int iy, int c) { return values[(size_t(iy) * w + ix) * 4 + c]; };
	float out[3];
	for (int c = 0; c < 3; ++c) {
		const float a = mixf(at(cx, cy, c), at(cx + 1, cy, c), fx);
		const float b = mixf(at(cx, cy + 1, c), at(cx + 1, cy + 1, c), fx);
		out[c] = mixf(a, b, fy);
	}
	return {out[0], out[1], out[2]};
}

Vec2 riverVelocity(const Vec2& current) {
	const float slope = len(current);
	const float k = std::min(0.5f + 2.5f * slope, 4.0f) * smoothstep(0.015f, 0.08f, slope) / std::max(slope, 0.00001f);
	return {current.x * k, current.y * k};
}

float riverPhase(float seconds) { return fposmod(seconds / RiverPeriod, 1.0f); }

RiverDetail riverDetail(const Vec3& flow, float phase, bool swamp) {
	RiverDetail d;
	const float slope = std::sqrt(flow.x * flow.x + flow.y * flow.y);
	d.running = swamp ? 0.0f : smoothstep(0.015f, 0.08f, slope);
	const float gain = std::min(0.5f + 2.5f * slope, 4.0f) / std::max(slope, 0.00001f);
	const float widening = flow.z * gain * 0.9f;
	const float fold = std::min(1.0f, 1.0f / std::max(widening, 0.0001f));
	d.widening = widening * fold;
	d.shift = {flow.x * gain * 0.9f * fold, flow.y * gain * 0.9f * fold};
	d.phaseA = fract(phase);
	d.phaseB = fract(phase + 0.5f);
	d.weightB = std::fabs(1.0f - 2.0f * d.phaseA);
	return d;
}

Vec2 riverOffset(const RiverDetail& d, float phase) {
	// p = plane - shift (phase - 0.5): the EI shift in the plane is (x, -y).
	return {-d.shift.x * (phase - 0.5f), d.shift.y * (phase - 0.5f)};
}

float riverFootprint(const RiverDetail& d, float phase) { return 1.0f + d.widening * std::fabs(phase - 0.5f); }

// ----------------------------------------------------------- CAUSTICS ----

int causticRing(const TerrainMaterial& m) {
	const float wave = std::fabs(m.wave) * WaveAmplitude;
	const float shift = m.type == 4 ? 128.0f / 252.0f + wave : wave * 3.0f;
	return std::max(1, int(std::ceil((1.001f + shift) / 2.0f)));
}

float causticDrop(const TerrainMaterial& m) {
	return m.type == 4 ? 0.0f : std::fabs(m.wave) * WaveAmplitude * 0.25f;
}

CausticBed causticBed(const Terrain& t) {
	CausticBed bed;
	bed.width = t.sectorsX * Terrain::TILES;
	bed.height = t.sectorsY * Terrain::TILES;
	const size_t count = size_t(bed.width) * bed.height;
	std::vector<float> base(count, Inf), high(count, -Inf);
	std::vector<int> owner(count, -1);
	const int cellsW = t.sectorsX * Terrain::SECTOR;
	for (const TerrainSector& s : t.sectors) {
		const MeshArrays& w = s.water;
		if (w.positions.size() % 9 != 0 || w.material.size() != w.positions.size()) continue;
		for (size_t first = 0; first < w.positions.size(); first += 9) {
			const int tx = int(std::lround(w.positions[first].x / 2.0f)), ty = int(std::lround(w.positions[first].y / 2.0f));
			if (tx < 0 || ty < 0 || tx >= bed.width || ty >= bed.height) continue;
			const size_t index = size_t(ty) * bed.width + tx;
			const size_t cell = size_t(ty) * 2 * cellsW + size_t(tx) * 2;
			const int m = w.material[first] % Materials;
			if (m >= int(t.materials.size())) continue;
			const int lg = cell < t.liquidGround.size() ? t.liquidGround[cell] : NoGround;
			bool valid = lg != LavaGround && lg != SwampGround && lg != NoGround && !emissive(t.materials[m]);
			float lo = Inf, hi = -Inf;
			for (int corner = 0; corner < 9; ++corner) {
				valid = valid && w.material[first + corner] % Materials == m;
				lo = std::min(lo, w.positions[first + corner].z);
				hi = std::max(hi, w.positions[first + corner].z);
			}
			base[index] = lo;
			high[index] = hi;
			owner[index] = valid ? m : -1;
			++bed.tiles;
		}
	}
	bed.texels.assign(count, {0, 0, 0, 0});
	for (int y = 0; y < bed.height; ++y)
		for (int x = 0; x < bed.width; ++x) {
			const size_t index = size_t(y) * bed.width + x;
			const int m = owner[index];
			if (m < 0) continue;
			const int reach = causticRing(t.materials[m]);
			if (x < reach || y < reach || x + reach >= bed.width || y + reach >= bed.height) continue;
			bool valid = true;
			float lo = Inf, hi = -Inf;
			for (int dy = -reach; dy <= reach && valid; ++dy)
				for (int dx = -reach; dx <= reach; ++dx) {
					const size_t other = size_t(y + dy) * bed.width + x + dx;
					if (owner[other] != m) { valid = false; break; }
					lo = std::min(lo, base[other]);
					hi = std::max(hi, high[other]);
				}
			if (!valid) continue;
			const float drop = causticDrop(t.materials[m]);
			bed.texels[index] = {lo - drop, float(m), hi + drop, 1.0f};
			++bed.admitted;
		}
	return bed;
}

Vec2 bedValue(const CausticBed& bed, int x, int y, const std::vector<float>& levels, float height) {
	if (x < 0 || y < 0 || x >= bed.width || y >= bed.height) return {0.0f, -10000.0f};
	const std::array<float, 4>& v = bed.texels[size_t(y) * bed.width + x];
	const int m = std::clamp(int(v[1] + 0.5f), 0, Materials - 1);
	const float offset = m < int(levels.size()) ? levels[m] : 0.0f;
	const float depth = v[0] + offset - height;
	const float amount = v[3] * smoothstep(0.04f, 0.25f, depth) * std::exp(-std::max(v[2] + offset - height, 0.0f) * 0.45f);
	return {amount, v[3] > 0.5f ? depth : -10000.0f};
}

std::vector<std::array<float, 4>> levelledBed(const CausticBed& bed, const std::vector<float>& levels) {
	std::vector<std::array<float, 4>> out = bed.texels;
	for (std::array<float, 4>& v : out) {
		const int m = std::clamp(int(v[1] + 0.5f), 0, Materials - 1);
		const float offset = m < int(levels.size()) ? levels[m] : 0.0f;
		v[0] += offset;
		v[2] += offset;
	}
	return out;
}

Vec2 terrainBed(const CausticBed& bed, const std::vector<float>& levels, const Vec3& p) {
	const float gx = p.x * 0.5f - 0.5f, gy = p.y * 0.5f - 0.5f;
	const int cx = int(std::floor(gx)), cy = int(std::floor(gy));
	const float qx = gx - float(cx), qy = gy - float(cy);
	const Vec2 a = bedValue(bed, cx, cy, levels, p.z), b = bedValue(bed, cx + 1, cy, levels, p.z);
	const Vec2 c = bedValue(bed, cx, cy + 1, levels, p.z), d = bedValue(bed, cx + 1, cy + 1, levels, p.z);
	return {mixf(mixf(a.x, b.x, qx), mixf(c.x, d.x, qx), qy), std::max(std::max(a.y, b.y), std::max(c.y, d.y))};
}

std::array<float, 4> causticScroll(float s) {
	return {fposmod(s / 61.0f, 1.0f), fposmod(s / 83.0f, 1.0f), fposmod(-s / 97.0f, 1.0f), fposmod(s / 53.0f, 1.0f)};
}

std::array<Vec2, 2> causticUV(const Vec3& p, const std::array<float, 4>& scroll) {
	const Vec2 q = plane(p);
	return {Vec2{q.x * 0.13f + scroll[0], q.y * 0.13f + scroll[1]},
		Vec2{(0.8f * q.x + 0.6f * q.y) * 0.17f + scroll[2], (-0.6f * q.x + 0.8f * q.y) * 0.17f + scroll[3]}};
}

float causticSun(const daylight::Rgb& s) {
	return std::clamp(s.r, 0.0f, 1.0f) * 0.2126f + std::clamp(s.g, 0.0f, 1.0f) * 0.7152f + std::clamp(s.b, 0.0f, 1.0f) * 0.0722f;
}

float causticSunAt(const daylight::Lights& lights, float hour) { return causticSun(lights.sample("sunlight", hour)); }

float causticAmount(float bedAmount, float normalZ, float sun, float viewDistance, bool sunDirection) {
	const float fade = 1.0f - smoothstep(35.0f, 65.0f, viewDistance);
	if (sun <= 0.001f || !sunDirection || fade <= 0.0f) return 0;
	return bedAmount * smoothstep(0.6f, 0.85f, normalZ) * sun * fade;
}

float causticGain(float a, float b, float amount) { return 1.0f + CausticStrength * std::min(a + b, 1.0f) * amount; }

// -------------------------------------------------------- INTERACTION ----

Contact newContact(const Vec3& root, float facing, float figureRadius, int uid) {
	Contact c;
	c.root = root;
	c.heading = {std::cos(facing), std::sin(facing)};
	c.radius = std::clamp(figureRadius * 0.6f, 0.06f, 1.5f);
	c.phase = fposmod(float(uid) * 2.399963f, TauF);
	return c;
}

void advance(Contact& c, const Vec3& root, float surfaceHeight, float dt) {
	const Vec2 delta{root.x - c.root.x, root.y - c.root.y};
	float distance = len(delta);
	if (distance > TeleportDistance) {
		c.motion = 0;
		c.presence = 0;
		c.speed = 0;
		distance = 0;
	}
	const float speed = distance / std::max(dt, 0.00001f);
	const bool moving = speed > MovingSpeed;
	c.presence = moveToward(c.presence, 1.0f, dt / EnterSeconds);
	c.motion = moveToward(c.motion, moving ? 1.0f : 0.0f, dt / (moving ? EnterSeconds : LeaveSeconds));
	if (moving) {
		const float angle = lerpAngle(std::atan2(c.heading.y, c.heading.x), std::atan2(delta.y, delta.x),
			1.0f - std::exp(-dt / TurnSeconds));
		c.heading = {std::cos(angle), std::sin(angle)};
		c.speed = std::min(speed, MaxContactSpeed);
	}
	c.root = root;
	c.position = {root.x, root.y, surfaceHeight};
}

bool resumeAfterPause(float& dt) {
	if (!(dt > MaxPause)) return false;
	dt = 0.0f;
	return true;
}

bool fadeOut(Contact& c, float dt) {
	c.presence = moveToward(c.presence, 0.0f, dt / LeaveSeconds);
	c.motion = moveToward(c.motion, 0.0f, dt / LeaveSeconds);
	return c.presence != 0.0f;
}

bool nearWater(const Terrain& t, float x, float y) {
	if (std::isfinite(t.waterAt(x, y))) return true;
	static constexpr float Ox[8] = {-1, 1, 0, 0, -1, -1, 1, 1}, Oy[8] = {0, 0, -1, 1, -1, 1, -1, 1};
	for (int k = 0; k < 8; ++k)
		if (std::isfinite(t.waterAt(x + Ox[k], y + Oy[k]))) return true;
	return false;
}

bool admitContact(bool lava, int liquidGround, float modelLow, float modelHigh, float surfaceHeight) {
	if (lava || liquidGround == LavaGround || liquidGround == SwampGround) return false;
	return !(modelLow > surfaceHeight + AdmitTolerance || modelHigh < surfaceHeight - AdmitTolerance);
}

float candidateScore(float distanceSquared, bool known) { return distanceSquared * (known ? KnownScore : 1.0f); }

bool candidateBefore(float scoreA, int64_t idA, float scoreB, int64_t idB) {
	return scoreA != scoreB ? scoreA < scoreB : idA < idB;
}

bool recheckRejected(float movedSquared, int64_t frame, int64_t id) {
	return movedSquared >= 0.0001f || (frame + id) % RecheckFrames == 0;
}

float contactPhase(float clock) { return fposmod(clock * 4.0f, TauF); }

Vec3 unitContact(const Vec3& p, float footprint, const std::vector<Contact>& contacts, float phase,
		const Vec2* current, float riverPhaseValue) {
	Vec2 slope{};
	float foam = 0;
	const size_t n = std::min(contacts.size(), size_t(MaxUnits));
	for (size_t i = 0; i < n; ++i) {
		const Contact& c = contacts[i];
		const float bw = c.radius;
		const Vec2 q{p.x - c.position.x, p.y - c.position.y};
		const float reach = std::min(5.0f, 1.0f + c.speed * 0.9f + bw * 2.0f);
		const float tail = std::min(4.0f, std::max(0.4f, bw * 6.0f));
		const float box = current ? std::max(reach, bw + tail) : reach;
		const float rise = current ? dot(*current, q) : 0.0f;
		if (std::max(std::fabs(q.x), std::fabs(q.y)) > box || std::fabs(p.z - c.position.z + rise) > 0.3f) continue;
		const float distance = std::max(len(q), 0.001f);
		const Vec2 radial{q.x / distance, q.y / distance};
		const float width = std::max(0.045f, footprint * 1.3f);
		const float radius = bw * (1.0f + 0.015f * std::sin(phase + c.phase));
		const float rim = distance - radius;
		const float ring = std::exp(-rim * rim / (width * width));
		const float moving = c.motion * std::clamp(c.speed / 3.0f, 0.0f, 1.0f);
		const float k = (-2.0f * rim / (width * width)) * ring * 0.0045f * c.presence;
		slope.x += radial.x * k;
		slope.y += radial.y * k;
		// The remake's breakup uses Godot z = -EI y.
		const float breakup = 0.6f + 0.4f * std::sin(p.x * 19.0f + c.phase) * std::sin(-p.y * 17.0f + phase);
		foam = std::max(foam, ring * breakup * (0.28f + 0.50f * moving) * c.presence);
		if (current) {
			const Vec2 velocity = riverVelocity(*current);
			const float flowSpeed = len(velocity);
			if (flowSpeed > 0.001f) {
				const Vec2 dir{velocity.x / flowSpeed, velocity.y / flowSpeed};
				const float along = dot(q, dir);
				const float run = smoothstep(0.015f, 0.08f, len(*current));
				if (along > bw * 0.6f && along < bw + tail) {
					const float side = dot(q, Vec2{-dir.y, dir.x});
					const float band = std::max(bw * 0.45f + along * 0.08f, footprint * 1.5f);
					const float shape = std::exp(-side * side / (band * band));
					const float fade = smoothstep(bw * 0.6f, bw * 1.3f, along) * (1.0f - smoothstep(bw + tail * 0.3f, bw + tail, along));
					const float pa = fract(riverPhaseValue), pb = fract(riverPhaseValue + 0.5f);
					const float a = 0.65f + 0.35f * std::cos((along - flowSpeed * (pa - 0.5f) * 0.9f) * 15.0f + c.phase);
					const float b = 0.65f + 0.35f * std::cos((along - flowSpeed * (pb - 0.5f) * 0.9f) * 15.0f + c.phase + 2.7f);
					const float streak = shape * fade * mixf(a, b, std::fabs(1.0f - 2.0f * pa)) * run * c.presence;
					foam = std::max(foam, streak * 0.32f);
				}
			}
		}
		const float behind = -dot(q, c.heading);
		if (behind > 0.0f && behind < reach && c.motion > 0.001f) {
			const Vec2 across{-c.heading.y, c.heading.x};
			const float side = dot(q, across);
			const float arm = std::fabs(side) - (bw + behind * 0.36f);
			const float band = std::max(0.10f + behind * 0.04f, footprint * 1.5f);
			const float crest = std::exp(-arm * arm / (band * band));
			const float fade = smoothstep(0.0f, std::max(bw, 0.1f), behind) * (1.0f - smoothstep(reach * 0.55f, reach, behind));
			const float wake = 0.65f + 0.35f * std::cos(behind * 10.0f - phase * 2.0f);
			const float s = glslSign(side);
			const Vec2 gradient{s * across.x + 0.36f * c.heading.x, s * across.y + 0.36f * c.heading.y};
			const float g = (-2.0f * arm / (band * band)) * crest * fade * wake * 0.012f * moving;
			slope.x += gradient.x * g;
			slope.y += gradient.y * g;
			foam = std::max(foam, crest * fade * wake * breakup * 0.14f * moving * c.presence);
		}
	}
	return {std::clamp(slope.x, -0.35f, 0.35f), std::clamp(slope.y, -0.35f, 0.35f), std::clamp(foam, 0.0f, 0.8f)};
}

float contactViewFade(float viewDistance) { return 1.0f - smoothstep(30.0f, 55.0f, viewDistance); }

// ---------------------------------------------------- PROPAGATING WAVES --
namespace waves {
namespace {
constexpr int N = Size * Size;
float edgeFade(int x, int y) { return std::min(float(std::min(std::min(x, y), std::min(Size - 1 - x, Size - 1 - y))) / 6.0f, 1.0f); }
float trailAt(const std::vector<float>& state, const std::vector<float>& domain, int at, float px, float py) {
	if (px < -1 || py < -1 || px >= Size || py >= Size) return 0.0f;
	const int x = int(std::floor(px)), y = int(std::floor(py));
	const float fx = px - float(x), fy = py - float(y);
	float result = 0.0f;
	for (int dy = 0; dy < 2; ++dy)
		for (int dx = 0; dx < 2; ++dx) {
			if (x + dx < 0 || y + dy < 0 || x + dx >= Size || y + dy >= Size) continue;
			const int j = (y + dy) * Size + x + dx;
			if (compatible(domain, at, j)) result += state[size_t(j) * 4 + 2] * (dx ? fx : 1.0f - fx) * (dy ? fy : 1.0f - fy);
		}
	return result;
}
}  // namespace

Source source(const Contact& c) {
	Source s;
	s.x = c.position.x;
	s.z = -c.position.y;
	s.radius = c.radius;
	s.speed = c.speed * c.motion;
	s.presence = c.presence;
	s.phase = c.phase;
	return s;
}

DomainCell domainCell(const Terrain& t, const std::array<bool, Materials>& lava, const std::vector<float>* flow, int cx, int cy) {
	DomainCell out;
	const int w = t.sectorsX * Terrain::SECTOR, h = t.sectorsY * Terrain::SECTOR;
	auto level = [&](int x, int y, int& material) {
		material = -1;
		if (x < 0 || y < 0 || x >= w || y >= h) return -std::numeric_limits<float>::infinity();
		const size_t at = size_t(y) * w + x;
		if (at >= t.water.size() || at >= t.waterMat.size() || at >= t.liquidGround.size()) return -std::numeric_limits<float>::infinity();
		const int g = t.liquidGround[at], m = t.waterMat[at];
		if (g == LavaGround || g == SwampGround || g == NoGround || m >= int(t.materials.size()) || m >= Materials || lava[size_t(m)])
			return -std::numeric_limits<float>::infinity();
		const TerrainMaterial& mat = t.materials[size_t(m)];
		if ((mat.type != 2 && mat.type != 3) || emissive(mat)) return -std::numeric_limits<float>::infinity();
		const float v = t.water[at];
		if (!std::isfinite(v) || v <= t.heightAt(float(x) + 0.5f, float(y) + 0.5f) + 0.04f) return -std::numeric_limits<float>::infinity();
		material = m;
		return v;
	};
	int m = -1;
	const float v = level(cx, cy, m);
	if (m < 0) return out;
	out.height = v;
	out.material = m;
	// Godot x = EI x, Godot z = -EI y: d/dz is the EI -y difference.
	auto neighbour = [&](int x, int y) {
		int n = -1;
		const float u = level(x, y, n);
		return (n == m && std::fabs(u - v) < 0.75f) ? u : std::numeric_limits<float>::quiet_NaN();
	};
	auto diff = [&](float lo, float hi) {
		if (std::isfinite(lo) && std::isfinite(hi)) return (hi - lo) * 0.5f;
		if (std::isfinite(hi)) return hi - v;
		if (std::isfinite(lo)) return v - lo;
		return 0.0f;
	};
	out.slopeX = diff(neighbour(cx - 1, cy), neighbour(cx + 1, cy));
	out.slopeZ = diff(neighbour(cx, cy + 1), neighbour(cx, cy - 1));
	if (flow) {
		const Vec3 g = sampleCurrent(*flow, w + 1, h + 1, float(cx) + 0.5f, float(cy) + 0.5f);
		const Vec2 vel = riverVelocity({g.x, g.y});
		out.flowX = vel.x;
		out.flowZ = -vel.y;
	}
	return out;
}

bool compatible(const std::vector<float>& domain, int a, int b) {
	return domain[size_t(b) * 4 + 3] == domain[size_t(a) * 4 + 3] && std::fabs(domain[size_t(b) * 4] - domain[size_t(a) * 4]) < 0.75f;
}

void Field::clear() {
	state.clear();
	domain.clear();
	valid = false;
	clock = -1;
	accumulator = 0;
	quietSince = -1;
}

void Field::follow(const std::vector<float>& materialLevels, int currentBuild) {
	if (valid && materialLevels != levels) clear();
	if (valid && currentBuild != flowBuild) domainStale = true;
	levels = materialLevels;
	flowBuild = currentBuild;
}

std::vector<float> shifted(const std::vector<float>& previous, int dx, int dz) {
	std::vector<float> result(size_t(N) * 4, 0.0f);
	if (previous.size() != result.size() || std::abs(dx) >= Size || std::abs(dz) >= Size) return result;
	for (int y = std::max(0, -dz); y < std::min(Size, Size - dz); ++y)
		for (int x = std::max(0, -dx); x < std::min(Size, Size - dx); ++x) {
			const size_t a = (size_t(y) * Size + x) * 4, b = (size_t(y + dz) * Size + x + dx) * 4;
			for (int k = 0; k < 4; ++k) result[a + k] = previous[b + k];
		}
	return result;
}

void Field::buildDomain(const DomainFn& sample) {
	domain.assign(size_t(N) * 4, 0.0f);
	++domainBuilds;
	// Each original metre cell once, filling its quarter-metre block; the
	// window origin may sit anywhere on the quarter grid.
	const int firstX = int(std::floor(float(originX) * Cell)), firstZ = int(std::floor(float(originZ) * Cell));
	const int lastX = int(std::ceil(float(originX + Size) * Cell)), lastZ = int(std::ceil(float(originZ + Size) * Cell));
	for (int z = firstZ; z < lastZ; ++z) {
		const int y0 = std::max(z * CellsPerMetre - originZ, 0), y1 = std::min((z + 1) * CellsPerMetre - originZ, Size);
		for (int x = firstX; x < lastX; ++x) {
			const DomainCell c = sample(x, -z - 1);
			if (c.material < 0) continue;
			const float midX = float(x) + 0.5f, midZ = float(z) + 0.5f;
			const int x0 = std::max(x * CellsPerMetre - originX, 0), x1 = std::min((x + 1) * CellsPerMetre - originX, Size);
			for (int gy = y0; gy < y1; ++gy)
				for (int gx = x0; gx < x1; ++gx) {
					const float px = (float(originX) + float(gx) + 0.5f) * Cell, pz = (float(originZ) + float(gy) + 0.5f) * Cell;
					float* d = &domain[(size_t(gy) * Size + gx) * 4];
					d[0] = c.height + c.slopeX * (px - midX) + c.slopeZ * (pz - midZ);
					d[1] = c.flowX;
					d[2] = c.flowZ;
					d[3] = float(c.material + 1);
				}
		}
	}
}

bool Field::advance(double seconds, float centreX, float centreZ, const std::vector<Source>& sources, const DomainFn& sample) {
	if (!std::isfinite(seconds) || !std::isfinite(centreX) || !std::isfinite(centreZ)) return false;
	bool changed = false;
	if (clock >= 0 && (seconds < clock || seconds - clock > 0.5)) {
		changed = valid;
		clear();
	}
	const float elapsed = clock >= 0 ? float(std::max(0.0, seconds - clock)) : 0.0f;
	clock = seconds;
	accumulator = std::min(accumulator + elapsed, float(MaxSteps) * Step);
	if (sources.empty()) {
		if (!valid) return changed;
		if (quietSince < 0) quietSince = seconds;
		if (seconds - quietSince > QuietSeconds) {
			clear();
			return true;
		}
	} else {
		quietSince = -1;
	}
	int nextX = originX, nextZ = originZ;
	if (!sources.empty()) {
		const int tx = int(std::floor(centreX / Cell)) - Size / 2, tz = int(std::floor(centreZ / Cell)) - Size / 2;
		if (!valid || std::abs(tx - originX) > 16 || std::abs(tz - originZ) > 16) {
			nextX = tx;
			nextZ = tz;
		}
	}
	if (!valid || domainStale || nextX != originX || nextZ != originZ) {
		domainStale = false;
		state = valid ? shifted(state, nextX - originX, nextZ - originZ) : std::vector<float>(size_t(N) * 4, 0.0f);
		originX = nextX;
		originZ = nextZ;
		valid = true;
		buildDomain(sample);
		for (size_t i = 0; i < size_t(N); ++i) {
			if (domain[i * 4 + 3] == 0.0f) state[i * 4] = state[i * 4 + 1] = state[i * 4 + 2] = 0.0f;
			state[i * 4 + 3] = domain[i * 4];
		}
		changed = true;
	}
	const int steps = std::min(MaxSteps, int(std::floor((accumulator + 0.0000001f) / Step)));
	if (steps == 0) return changed;
	accumulator = std::max(0.0f, accumulator - float(steps) * Step);
	std::vector<float> next = solve(state, domain, sources, float(originX) * Cell, float(originZ) * Cell, steps, seconds - accumulator);
	if (next.empty()) return changed;
	state = std::move(next);
	stepsDone += steps;
	return true;
}

std::vector<float> solve(const std::vector<float>& previous, const std::vector<float>& domain, const std::vector<Source>& sources,
		float originX, float originZ, int steps, double seconds) {
	if (previous.size() != size_t(N) * 4 || domain.size() != previous.size() || sources.size() > size_t(MaxUnits) || steps < 0 ||
			steps > MaxSteps || !std::isfinite(originX) || !std::isfinite(originZ) || !std::isfinite(seconds))
		return {};
	for (size_t i = 0; i < previous.size(); ++i)
		if (!std::isfinite(previous[i]) || !std::isfinite(domain[i])) return {};
	std::vector<float> state = previous, next(previous.size());
	for (int tick = 0; tick < steps; ++tick) {
		std::fill(next.begin(), next.end(), 0.0f);
		for (int y = 1; y < Size - 1; ++y)
			for (int x = 1; x < Size - 1; ++x) {
				const int i = y * Size + x;
				const size_t at = size_t(i) * 4;
				if (domain[at + 3] <= 0.0f) continue;
				float lap = -4.0f * state[at];
				for (const int j : {i - 1, i + 1, i - Size, i + Size})
					if (compatible(domain, i, j)) lap += state[size_t(j) * 4];
				const float fade = edgeFade(x, y);
				next[at] = std::clamp((2.0f * state[at] - state[at + 1] + Courant * lap) * Damping * fade, -0.15f, 0.15f);
				next[at + 1] = state[at] * fade;
				next[at + 2] = trailAt(state, domain, i, float(x) - domain[at + 1] * (Step / Cell), float(y) - domain[at + 2] * (Step / Cell)) * TrailDecay * fade;
				next[at + 3] = domain[at];
			}
		const double time = seconds - double(steps - 1 - tick) * Step;
		for (const Source& s : sources) {
			if (!std::isfinite(s.x) || !std::isfinite(s.z) || !std::isfinite(s.radius) || !std::isfinite(s.speed) || !std::isfinite(s.presence) ||
					!std::isfinite(s.phase))
				continue;
			const float radius = std::clamp(s.radius, 0.25f, 2.0f);
			const float px = (s.x - originX) / Cell - 0.5f, py = (s.z - originZ) / Cell - 0.5f;
			const float presence = std::clamp(s.presence, 0.0f, 1.0f);
			const float push = (0.0007f * std::clamp(s.speed, 0.0f, 5.0f) + 0.0006f * float(std::sin(time * 5.0 + s.phase))) *
				std::clamp(s.radius / 0.35f, 0.15f, 5.0f) * presence;
			const float reach = radius / Cell;
			if (px + reach < 1 || py + reach < 1 || px - reach > Size - 2 || py - reach > Size - 2) continue;
			const int x0 = std::max(1, int(std::floor(px - reach))), x1 = std::min(Size - 1, int(std::ceil(px + reach)) + 1);
			const int y0 = std::max(1, int(std::floor(py - reach))), y1 = std::min(Size - 1, int(std::ceil(py + reach)) + 1);
			const auto inDisc = [&](int x, int y) {
				return ((float(x) - px) * (float(x) - px) + (float(y) - py) * (float(y) - py)) / (reach * reach) < 1.0f;
			};
			// AUD-bc1ed09: the stamp reaches the water its own pool joins inside the disc, through the neighbours the
			// propagation itself couples (compatible: the same material, a step under 0.75 m); it does not jump a dry
			// cell or a ledge into another pool. The pool starts at the wet cell of the disc nearest the source.
			const int boxW = x1 - x0;
			std::vector<char> reached(size_t(std::max(0, boxW) * std::max(0, y1 - y0)), 0);
			std::vector<int> open;
			int seed = -1;
			float best = INFINITY;
			for (int y = y0; y < y1; ++y)
				for (int x = x0; x < x1; ++x)
					if (domain[(size_t(y) * Size + x) * 4 + 3] > 0.0f && inDisc(x, y)) {
						const float d = (float(x) - px) * (float(x) - px) + (float(y) - py) * (float(y) - py);
						if (d < best) best = d, seed = y * Size + x;
					}
			if (seed < 0) continue;
			reached[size_t((seed / Size - y0) * boxW + (seed % Size - x0))] = 1;
			open.push_back(seed);
			while (!open.empty()) {
				const int i = open.back();
				open.pop_back();
				const int cx = i % Size, cy = i / Size;
				const int around[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
				for (const auto& d : around) {
					const int nx = cx + d[0], ny = cy + d[1];
					if (nx < x0 || nx >= x1 || ny < y0 || ny >= y1 || !inDisc(nx, ny)) continue;
					char& seen = reached[size_t((ny - y0) * boxW + (nx - x0))];
					const int j = ny * Size + nx;
					if (seen || domain[size_t(j) * 4 + 3] <= 0.0f || !compatible(domain, i, j)) continue;
					seen = 1;
					open.push_back(j);
				}
			}
			for (int y = y0; y < y1; ++y)
				for (int x = x0; x < x1; ++x) {
					const size_t at = (size_t(y) * Size + x) * 4;
					if (!reached[size_t((y - y0) * boxW + (x - x0))]) continue;
					const float d2 = ((float(x) - px) * (float(x) - px) + (float(y) - py) * (float(y) - py)) / (reach * reach);
					const float edge = edgeFade(x, y);
					next[at] = std::clamp(next[at] - push * (1.0f - d2) * (1.0f - d2) * edge, -0.15f, 0.15f);
					next[at + 2] = std::max(next[at + 2], std::max(0.0f, 1.0f - d2 / 0.5625f) * presence * edge);
				}
		}
		std::swap(state, next);
	}
	return state;
}

float levelMatch(float y, float mean) { return 1.0f - smoothstep(0.35f, 0.7f, std::fabs(y - mean)); }
float footprintFade(float footprint) { return 1.0f - smoothstep(0.25f, 0.8f, footprint); }
}  // namespace waves

std::vector<std::pair<int, MeshArrays>> byMaterial(const MeshArrays& water) {
	std::map<int, MeshArrays> parts;
	std::map<int, std::map<uint32_t, uint32_t>> remap;
	const bool perVertex = water.material.size() == water.positions.size();
	for (size_t t = 0; t + 2 < water.indices.size(); t += 3) {
		const int m = perVertex ? int(water.material[water.indices[t]]) : 0;
		MeshArrays& p = parts[m];
		std::map<uint32_t, uint32_t>& r = remap[m];
		for (size_t k = 0; k < 3; ++k) {
			const uint32_t v = water.indices[t + k];
			auto [it, added] = r.emplace(v, uint32_t(p.positions.size()));
			if (added) {
				p.positions.push_back(water.positions[v]);
				if (v < water.normals.size()) p.normals.push_back(water.normals[v]);
				if (v < water.uv.size()) p.uv.push_back(water.uv[v]);
				if (v < water.atlas.size()) p.atlas.push_back(water.atlas[v]);
				if (perVertex) p.material.push_back(water.material[v]);
				if (v < water.colors.size()) p.colors.push_back(water.colors[v]);
			}
			p.indices.push_back(it->second);
		}
	}
	return std::vector<std::pair<int, MeshArrays>>(parts.begin(), parts.end());
}

std::vector<int> levelCells(const Terrain& t, int material) {
	std::vector<int> out;
	for (size_t i = 0; i < t.waterMat.size(); ++i)
		if (t.waterMat[i] != 255 && int(t.waterMat[i]) == material) out.push_back(int(i));
	return out;
}

void applyLevel(Terrain& t, const std::vector<float>& base, const std::vector<int>& cells, float offset) {
	for (const int i : cells)
		if (size_t(i) < t.water.size() && size_t(i) < base.size()) t.water[size_t(i)] = base[size_t(i)] + offset;
}

}  // namespace ei::water
