#include "EIFormats_surface.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cmath>

namespace ei::surface {

namespace {
constexpr float Pi = 3.14159265358979323846f;

std::string lowerName(std::string_view s) {
	std::string r(s);
	for (char& c : r) c = char(std::tolower(static_cast<unsigned char>(c)));
	return r;
}

bool startsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

float clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }

float fractf(double x) { return float(x - std::floor(x)); }
}  // namespace

float smoothstep(float from, float to, float x) {
	if (from == to) return x < from ? 0.0f : 1.0f;
	const float t = clamp01((x - from) / (to - from));
	return t * t * (3.0f - 2.0f * t);
}

float moveToward(float from, float to, float delta) {
	return std::fabs(to - from) <= delta ? to : from + (to > from ? delta : -delta);
}

float mix(float a, float b, float t) { return a + (b - a) * t; }

float luminance(const std::array<float, 3>& c) { return c[0] * 0.2126f + c[1] * 0.7152f + c[2] * 0.0722f; }

// ------------------------------------------------------------ ground types --

Traits tileTraits(int g) {
	Traits t;
	t.stone = (g == 2 || g == 4 || g == 15) ? 1.0f : 0.0f;
	t.soft = (g == 3 || g == 9 || g == 12) ? 1.0f : 0.0f;
	t.grass = (g == 0 || g == 5 || g == 11) ? 1.0f : 0.0f;
	t.ice = g == 10 ? 1.0f : 0.0f;
	return t;
}

Traits mixTraits(const Traits& a, const Traits& b, float t) {
	return {mix(a.stone, b.stone, t), mix(a.soft, b.soft, t), mix(a.grass, b.grass, t), mix(a.ice, b.ice, t)};
}

bool grassGround(int g) { return g == 0 || g == 5 || g == 11; }

bool keepsOwnLook(int land, int liquid) {
	return land == ground::LooseSnow || land == ground::Ice || land == ground::PackedSnow || land == ground::Lava
		|| liquid == ground::Lava;
}

TileCode decodeTile(uint16_t code) {
	return {code & 63, (code >> 6) & 255, (code >> 14) & 3, code & 0x3fff};
}

Vec2 tileTurn(Vec2 p, int rotation) {
	if (rotation == 1) return {-p.y, p.x};
	if (rotation == 2) return {-p.x, -p.y};
	if (rotation == 3) return {p.y, -p.x};
	return p;
}

// ------------------------------------------------- gfx_terrain: Detailed ----

void extendTileEdges(Image& atlas) {
	const int w = atlas.width, h = atlas.height;
	if (!atlas.valid() || w % 64 || h % w || atlas.rgba().size() != size_t(w) * h * 4) return;
	atlas.mips.resize(1);
	uint8_t* pixels = atlas.mips.front().data();
	const int cell = w / 8, pad = cell / 8;
	for (int top = 0; top < h; top += cell) {
		// First extend the two end texels of every interior scanline.
		for (int y = top + pad; y < top + cell - pad; ++y) {
			uint8_t* row = pixels + size_t(y) * w * 4;
			for (int x = 0; x < w; x += cell) {
				const uint8_t* left = row + (x + pad) * 4;
				const uint8_t* right = row + (x + cell - pad - 1) * 4;
				for (int i = 0; i < pad; ++i) {
					std::copy_n(left, 4, row + (x + i) * 4);
					std::copy_n(right, 4, row + (x + cell - 1 - i) * 4);
				}
			}
		}
		// Whole rows now include the four corners of each cell.
		const size_t pitch = size_t(w) * 4;
		for (int i = 0; i < pad; ++i) {
			std::copy_n(pixels + (top + pad) * pitch, pitch, pixels + (top + i) * pitch);
			std::copy_n(pixels + (top + cell - pad - 1) * pitch, pitch, pixels + (top + cell - i - 1) * pitch);
		}
	}
}

float detailFade(float detail, float d) { return detail * (1.0f - smoothstep(DetailFadeNear, DetailFadeFar, d)); }

float tileEdgeWeight(float edge) { return 0.5f * (1.0f - smoothstep(0.0f, TileEdgeBlend, edge)); }

float noiseRelief(const Traits& t) { return mix(mix(mix(0.13f, 0.10f, t.stone), 0.055f, t.soft), 0.025f, t.ice); }

float paintedRelief(const Traits& t) { return mix(mix(mix(1.1f, 2.4f, t.stone), 0.35f, t.soft), 0.15f, t.ice); }

float groundHeight(const std::array<float, 3>& rgb) { return std::sqrt(std::max(luminance(rgb), 0.0f)); }

float sharpenGain(const Traits& t) { return mix(0.38f, 0.16f, t.soft); }

float fineNoiseWeight(float grass) { return mix(0.25f, 0.85f, grass); }

float macroFactor(float macro, float detail, float soft) {
	return mix(1.0f, 0.92f + 0.16f * macro, detail * (1.0f - soft * 0.6f));
}

float bankDarkening(float groundY, float waterY, float detail, float grass, bool own) {
	if (own) return 1.0f;
	const float wet = 1.0f - smoothstep(0.02f, 0.55f, std::fabs(groundY - waterY));
	return 1.0f - wet * detail * mix(0.20f, 0.08f, grass);
}

// -------------------------------------- gfx_terrain: Natural transitions ----

const std::array<const char*, 44> TransitionFamilies = {"", "grass / burnt", "grass / common", "grass / dark",
	"grass / faded", "grass / fresh", "grass / irregular", "grass / sparse dark", "grass / sparse light",
	"grass / tundra", "grass / winter faded", "grass / winter normal", "grass / yellow lichen", "rock / black",
	"rock / greenish", "rock / snow", "sand / common", "sand / common grayish", "sand / dark", "sand / dark pink",
	"sand / grainy", "sand / grass", "sand / gravel", "sand / irregular", "sand / light", "sand / yellow",
	"snow / common", "snow / dark", "stone / beige", "stone / black", "stone / dark", "stone / dark gray",
	"stone / dark green", "stone / desert", "stone / gray", "stone / grayish", "stone / greenish", "stone / light",
	"stone / lime", "stone / mossy", "stone / orange", "stone / pink", "stone / red", "stone / weathered"};

bool transitionGroundAllowed(int g) { return g == 0 || g == 2 || g == 3 || g == 9 || g == 11 || g == 12 || g == 15; }

const std::array<std::array<int, 4>, 4> CornerOrder = {{{3, 2, 0, 1}, {2, 1, 3, 0}, {1, 0, 2, 3}, {0, 3, 1, 2}}};

std::array<uint8_t, 4> worldCorners(const std::array<uint8_t, 4>& signature, int rotation) {
	std::array<uint8_t, 4> r{};
	if (rotation < 0 || rotation > 3) return r;
	for (int k = 0; k < 4; ++k) r[size_t(k)] = signature[size_t(CornerOrder[size_t(rotation)][size_t(k)])];
	return r;
}

std::vector<uint8_t> families(const std::array<uint8_t, 4>& corners) {
	std::vector<uint8_t> r;
	for (uint8_t f : corners)
		if (std::find(r.begin(), r.end(), f) == r.end()) r.push_back(f);
	std::sort(r.begin(), r.end());
	return r;
}

std::map<int, int> chooseDonors(const std::map<int, int>& uses, const std::function<int(int)>& familyOf) {
	std::map<int, int> donors;
	for (const auto& [slot, count] : uses) {
		const int family = familyOf(slot);
		auto it = donors.find(family);
		if (it == donors.end()) { donors[family] = slot; continue; }
		const int prev = it->second;
		const int prevCount = uses.at(prev);
		if (count > prevCount || (count == prevCount && slot < prev)) it->second = slot;
	}
	return donors;
}

TransitionRow transitionRow(const std::array<uint8_t, 4>& local, int a, int b, int donorA, int donorB, int typeA, int typeB) {
	int mask = 0;
	for (int k = 0; k < 4; ++k)
		if (local[size_t(k)] == b) mask |= 1 << k;
	return {donorA + 1, donorB + 1, mask | (typeA << 12) | (typeB << 16), a + b * 64};
}

const std::array<std::array<int, 2>, 8> TransitionNeighbours = {
	{{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}}};

bool transitionCompatible(int other, int pair) {
	if (other <= 0) return false;
	if (other == pair) return true;
	const int family = other & 63;
	return family > 0 && family == (other >> 6) && (family == (pair & 63) || family == (pair >> 6));
}

float transitionGuard(int packed, Vec2 p) {
	auto g = [](float x) { return smoothstep(TransitionGuardFrom, TransitionGuardTo, x); };
	float amount = 1.0f;
	if (packed & 16) amount *= g(p.x);
	if (packed & 32) amount *= g(1.0f - p.x);
	if (packed & 64) amount *= g(p.y);
	if (packed & 128) amount *= g(1.0f - p.y);
	if (packed & 256) amount *= g(std::max(p.x, p.y));
	if (packed & 512) amount *= g(std::max(1.0f - p.x, p.y));
	if (packed & 1024) amount *= g(std::max(p.x, 1.0f - p.y));
	if (packed & 2048) amount *= g(std::max(1.0f - p.x, 1.0f - p.y));
	return amount;
}

float transitionWeight(int bits, Vec2 p) {
	const float w0 = float(bits & 1), w1 = float((bits >> 1) & 1), w2 = float((bits >> 2) & 1), w3 = float((bits >> 3) & 1);
	return mix(mix(w0, w1, p.x), mix(w2, w3, p.x), p.y);
}

float transitionNoise(Vec2 p) {
	const double cx = std::floor(p.x), cy = std::floor(p.y);
	float fx = float(p.x - cx), fy = float(p.y - cy);
	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	auto h = [](double x, double y) { return fractf(std::sin(x * 127.1 + y * 311.7) * 43758.5453); };
	return mix(mix(h(cx, cy), h(cx + 1, cy), fx), mix(h(cx, cy + 1), h(cx + 1, cy + 1), fx), fy);
}

Vec2 transitionWarp(Vec2 g) {
	const float f = TransitionWarpFrequency;
	const float a = transitionNoise({g.x * f + 3.1f, g.y * f - 1.7f});
	const float b = transitionNoise({g.x * f - 9.2f, g.y * f + 7.3f});
	return {g.x + TransitionWarp * (a * 2.0f - 1.0f), g.y + TransitionWarp * (b * 2.0f - 1.0f)};
}

float transitionDominance(float w) { return 1.0f - smoothstep(0.82f, 1.0f, std::max(w, 1.0f - w)); }

float transitionWidth(int a, int b) {
	auto soft = [](int t) { return t == ground::LooseSnow || t == ground::PackedSnow || t == ground::Sand; };
	return soft(a) || soft(b) ? 0.42f : 0.28f;
}

float transitionBlend(float weight, float noise, float heightDelta, int typeA, int typeB) {
	const float width = transitionWidth(typeA, typeB);
	const float score = weight + 0.16f * noise + 0.22f * std::clamp(heightDelta, -0.25f, 0.25f);
	return smoothstep(0.5f - width, 0.5f + width, score);
}

float junctionLattice(int x, int y) {
	uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u;
	h ^= h >> 16u;
	h *= 0x7feb352du;
	h ^= h >> 15u;
	h *= 0x846ca68bu;
	h ^= h >> 16u;
	return float(h & 16777215u) / 16777215.0f;
}

// ------------------------------------------------- gfx_terrain_cliffs -------

float cliffSideWeight(float up, float guard) {
	// TerrainCliff.side_weight runs on GDScript doubles: float constants and
	// smoothstep would zero weights just inside cos 40 degrees or the 0.95 guard.
	auto step = [](double from, double to, double x) {
		const double t = std::clamp((x - from) / (to - from), 0.0, 1.0);
		return t * t * (3.0 - 2.0 * t);
	};
	return float((1.0 - step(0.57357644, 0.76604444, std::fabs(double(up)))) * (1.0 - step(0.72, 0.95, double(guard))));
}

uint8_t cliffGuard(double best, double mean) {
	return uint8_t(std::lround(std::clamp((best + mean) * 0.5, 0.0, 1.0) * 255.0));
}

bool cliffGroundAllowed(int g) { return g >= 0 && g <= 15 && g != 9 && g != 10 && g != 12 && g != 13 && g != 14; }

std::array<float, 3> cliffPlanes(Vec3 normal, float guard, float eyeDistance) {
	const float len = std::sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
	if (!(len > 0.0f)) return {0, 0, 0};
	const float nx = std::fabs(normal.x / len), ny = std::fabs(normal.y / len), nz = std::fabs(normal.z / len);
	float side = (1.0f - smoothstep(CliffUpFull, CliffUpNone, ny)) * (1.0f - smoothstep(CliffViewFrom, CliffViewTo, eyeDistance));
	if (side <= 0.0f) return {0, 0, 0};
	side *= 1.0f - smoothstep(CliffGuardFrom, CliffGuardTo, std::min(guard, ny));
	float ax = nx * nx, az = nz * nz;
	float sum = std::max(ax + az, 1e-8f);
	ax = std::max(ax / sum - 0.02f, 0.0f);
	az = std::max(az / sum - 0.02f, 0.0f);
	sum = std::max(ax + az, 1e-8f);
	return {ax / sum * side, side, az / sum * side};
}

// ------------------------------------------------------- gfx_materials ------

Profile equipmentProfile(std::string_view type) {
	const std::string t = lowerName(type);
	if (t == "metal") return {0.95f, 0.40f, 0.85f, 0.0f};
	if (t == "leather") return {0.24f, 0.76f, 0.0f, 0.0f};
	if (t == "hide") return {0.22f, 0.73f, 0.0f, 0.0f};
	if (t == "bone") return {0.27f, 0.72f, 0.0f, 0.0f};
	if (t == "stone") return {0.19f, 0.84f, 0.0f, 0.0f};
	if (t == "crystal") return {0.58f, 0.32f, 0.0f, 0.0f};
	if (t == "cloth") return {0.05f, 0.96f, 0.0f, 0.0f};
	if (t == "fur") return {0.03f, 0.98f, 0.0f, 0.0f};
	return Dull;
}

const std::map<std::string, Profile>& objectFamilies() {
	static const std::map<std::string, Profile> families = [] {
		std::map<std::string, Profile> m;
		auto add = [&m](const Profile& p, std::initializer_list<const char*> names) {
			for (const char* n : names) m[n] = p;
		};
		add(Stone, {"ruins00", "kanianruins00", "crypt00", "fence00"});
		add(Wood, {"bridge00", "orcbridge00", "suspensionbridge00", "ladder00", "barrel00", "box00", "fence02", "stocks00"});
		add(Masonry, {"altar00", "hadoganwall00", "hadoganwall01", "hadoganwall02", "hadogangates00", "hadoganbridge00",
			"hadoganstatues00", "kaniangate00", "kanianwalls00", "kaniantower00", "kanianbridge00", "dome00", "crypt01",
			"dguntorch00", "dguntorchruins01", "dgunbirdruins00", "dgunface02", "cavedoor00", "cavedoor01",
			"kanianwalls01", "dgungate00", "dgundragon00", "dgundragon01", "warriorstatue00", "podiums00", "teleport00"});
		add(Plaster, {"hadoganhouse00", "hadoganveranda00", "hadoganprison00", "sortir00", "minedetails00",
			"minecontrol00", "cavelevel00", "kanianarc00", "kanianarc01", "vivary00"});
		add(Timber, {"kanianhouse00", "kanianhousedetails00", "mine00", "driadfence00", "strongfence00", "fence03",
			"cart00", "kanianfurniture00", "torchbase00", "almaz00", "necrotable00"});
		add(Iron, {"torch00", "potfire00"});
		add(Gold, {"goldpile00", "goldpile01", "goldchest00"});
		add(Clay, {"jug00", "jug01", "jug02", "jug03"});
		add(Bone, {"skeleton00", "jskeleton00"});
		add(Cloth, {"deadscientist00", "runnerstent00", "runnerstent01", "runnerstent02", "runnerstent03",
			"paneltent00", "tent00", "tent02", "tent04", "tipy00", "armytent00", "shoppertent00", "flyerfurniture00",
			"carpet00", "carpet01", "carpet02", "carpet03", "redcarpet00", "moneysack00", "squirrelskin00", "basket01",
			"basket02", "campfire00", "ambush00", "ogrhouse00", "goblinhouse00", "goblinhouse01", "driadidol00", "fake00"});
		// Lost in Astral.
		add(Masonry, {"jigranwall00", "jigranwall01", "jigranwall02", "jigranwall03", "jigranwall04", "jigrantower00",
			"jigrantower01", "jigrantower02", "jigrantower03", "jigrantower04", "jyardwall00", "jcrypt00", "jlion00",
			"jkstatue", "teleport01", "teleport02", "teleport03", "golem00", "golem01"});
		add(Plaster, {"jigranhouse00", "jigranhouse00b", "jigranhouse01", "jigranhouse01b", "jigranhouse02",
			"jigranhouse02b", "jigranhousebig00", "jigranhousebig01", "jigranbridge00", "jigranbridge01",
			"jigranshipyard00", "jigranshipyard01", "jhhouse00", "jdekhouse00", "jvhouse00", "jvhouse01"});
		add(Timber, {"jhwall00", "jhgates00"});
		add(Cloth, {"jigranprops00", "jigranprops01", "jfield", "jhvivary00"});
		return m;
	}();
	return families;
}

Profile objectProfile(std::string_view texture, int record) {
	std::string name = lowerName(texture);
	if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".mmp") == 0) name.resize(name.size() - 4);
	if (startsWith(name, "stone") || startsWith(name, "columnruins")) return Stone;
	const auto& fam = objectFamilies();
	const auto it = fam.find(name);
	const bool metalRecord = record == 19 || record == 25;
	if (metalRecord && (it == fam.end() || it->second.metal < 0.5f)) return Iron;
	if (it != fam.end()) return it->second;
	switch (record) {
	case 17: return Leather;
	case 18: return {0.16f, 0.86f, 0.0f, 0.0f};
	case 19: return Iron;
	case 20: return Cloth;
	case 22: return {0.20f, 0.84f, 0.0f, 0.0f};
	case 25: return Iron;
	default: return {Dull.highlight, Dull.roughness, Dull.metal, 0.0f};
	}
}

bool hadaganChestMetal(int x, int y) {
	using Poly = std::vector<std::array<float, 2>>;
	static const std::array<Poly, 4> regions = {
		Poly{{67, 102}, {77, 86}, {133, 86}, {144, 99}, {141, 184}, {67, 184}},
		Poly{{143, 101}, {163, 101}, {163, 162}, {151, 180}, {143, 180}},
		Poly{{235, 83}, {256, 83}, {256, 181}, {235, 181}},
		Poly{{162, 164}, {235, 164}, {235, 183}, {162, 183}}};
	const float px = float(x) + 0.5f, py = float(y) + 0.5f;
	for (const Poly& poly : regions) {
		bool inside = false;
		for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
			const auto& a = poly[i];
			const auto& b = poly[j];
			if ((a[1] > py) != (b[1] > py) && px < (b[0] - a[0]) * (py - a[1]) / (b[1] - a[1]) + a[0]) inside = !inside;
		}
		if (inside) return true;
	}
	return false;
}

Profile foliageProfile(float leaf) { return {mix(0.16f, 0.13f, leaf), mix(0.86f, 0.82f, leaf), 0.0f, 0.0f}; }

float specularPower(float roughness) {
	const float r = std::clamp(roughness, 0.2f, 1.0f);
	return mix(128.0f, 10.0f, r * r);
}

std::array<float, 3> specularTint(const std::array<float, 3>& albedo, float metal) {
	std::array<float, 3> t{};
	for (size_t i = 0; i < 3; ++i) t[i] = mix(0.4f, std::clamp(albedo[i] * 1.8f, 0.06f, 0.9f), metal);
	return t;
}

float highlightTerm(float nDotH, float nDotL, float roughness) {
	return std::pow(std::max(nDotH, 0.0f), specularPower(roughness)) * std::max(nDotL, 0.0f);
}

float reliefVisibility(float texels, float d) {
	return (1.0f - smoothstep(1.2f, 4.0f, texels)) * (1.0f - smoothstep(14.0f, 40.0f, d));
}

// surface_detail.gd. Only the matching MMP can use the authored UV islands.
std::string_view detailFingerprint(std::string_view name) {
	if (name == "stone03") return "379da2ea1a3acc8ddfc473120f8a96a235bb582bcd6971f930eb709c0adc6126";
	if (name == "columnruins01") return "58da94fa231fc508aa527c466d3f24cf96275f6ae671284edd52bf4d4bae5f3c";
	if (name == "bridge00") return "65f4989267e4ff3fdc4e314af3a0492e7a929eee6042c271864d96dfd11292ec";
	return {};
}

Image objectRelief(const Image& source, const Profile& profile) {
	const int w = source.width, h = source.height;
	if (!source.valid() || profile.relief <= 0 || w > 1024 || h > 1024 || source.rgba().size() != size_t(w) * h * 4) return {};
	// The Godot shader reads the diffuse texture in linear light. Take the four
	// samples here, before any enlargement, once per atlas. A zero-alpha neighbour
	// cannot cast a bump into a visible texel at an island boundary.
	static const auto linear = [] {
		std::array<float, 256> t{};
		for (int c = 0; c < 256; ++c) {
			const float s = float(c) / 255.0f;
			t[c] = s < 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
		}
		return t;
	}();
	std::vector<float> height(size_t(w) * h);
	for (size_t i = 0; i < height.size(); ++i) {
		const auto* p = source.rgba().data() + i * 4;
		height[i] = p[3] ? luminance({linear[p[0]],linear[p[1]],linear[p[2]]}) : -1.0f;
	}
	Image out;
	out.width = w;
	out.height = h;
	auto& normal = out.mips.emplace_back(source.rgba().size());
	const auto slope = [](float left, float right, float centre) {
		if (centre < 0.0f) return uint8_t(128);
		const float delta = (right < 0.0f ? centre : right) - (left < 0.0f ? centre : left);
		const float d = std::clamp(delta * ReliefSlopeGain, -ReliefSlopeClamp, ReliefSlopeClamp);
		return uint8_t(128 - std::lround(1024.0f * d));
	};
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			const size_t i = size_t(y) * w + x;
			normal[4*i] = slope(height[x ? i-1 : i+w-1], height[x+1 < w ? i+1 : i+1-w], height[i]);
			normal[4*i+1] = slope(height[y ? i-w : i+(h-1)*w], height[y+1 < h ? i+w : size_t(x)], height[i]);
			normal[4*i+2] = uint8_t(std::lround(clamp01(profile.roughness) * 255));
			normal[4*i+3] = uint8_t(std::lround(clamp01(profile.metal) * 255));
		}
	}
	mmp::generateMips(out);
	return out;
}

// ------------------------------------------------ gfx_weather_surfaces ------

float advanceWetness(float wetness, float rain, float dt) {
	const float target = clamp01(rain);
	const float current = clamp01(wetness);
	const float seconds = target > current ? WetSeconds : DrySeconds;
	return moveToward(current, target, std::max(dt, 0.0f) / seconds);
}

float rainIntensity(const weather::Shown& s, float now) {
	if (s.shown != 1) return 0.0f;
	if (s.fade <= 0.0f) return s.target == 1 ? 1.0f : 0.0f;
	const float f = clamp01((now - s.start) / s.fade);
	const float amount = (1.0f - std::cos(f * Pi)) * 0.5f;
	return s.target == 1 ? amount : 1.0f - amount;
}

bool zoneStaysDry(std::string_view sky) { return lowerName(sky) == "cave"; }

bool coverCandidate(std::string_view kind, std::string_view templ) {
	if (kind != "OBJECT") return false;
	const std::string t = lowerName(templ);
	return !(startsWith(t, "nafl") || startsWith(t, "ef") || startsWith(t, "nask"));
}

Wet groundWetness(float wetness, float coverY, float groundY, float waterY, float up, float grass, bool own) {
	Wet w;
	if (own || wetness <= 0.0f) return w;
	const float exposed = 1.0f - smoothstep(0.08f, 0.40f, coverY - groundY);
	const float above = smoothstep(-0.04f, 0.10f, groundY - waterY);
	w.wet = wetness * exposed * above * smoothstep(0.05f, 0.65f, std::fabs(up));
	w.darken = 1.0f - w.wet * mix(0.23f, 0.08f, grass);
	w.surface = {w.wet * mix(0.65f, 0.15f, grass), mix(0.35f, 0.65f, grass), 0.0f, 0.0f};
	return w;
}

// ---------------------------------------------------- gfx_rain_puddles ------

float puddleAmount(float wet, float up, float grass) {
	return smoothstep(0.35f, 0.95f, wet) * smoothstep(0.94f, 0.995f, up) * (1.0f - grass);
}

float puddleMask(float wet, float up, float grass, const std::function<float(float, float)>& field, float px, float pz) {
	const float amount = puddleAmount(wet, up, grass);
	if (amount <= 0.0f) return 0.0f;
	const float broad = field(px * 0.017f + pz * 0.011f + 0.31f, pz * 0.017f - px * 0.011f + 0.67f);
	const float u = px * 0.14f + (broad - 0.5f) * 0.50f;
	const float v = pz * 0.14f + (0.73f * broad - 0.365f) * 0.50f;
	const float depth = field(u, v) + (broad - 0.5f) * 0.32f;
	return amount * smoothstep(mix(0.91f, 0.76f, wet), mix(0.99f, 0.90f, wet), depth);
}

std::array<float, 3> puddleColour(const std::array<float, 3>& g, float upView, const std::array<float, 3>& sky) {
	const float grazing = std::pow(1.0f - clamp01(std::fabs(upView)), 5.0f);
	const float skyLight = luminance(sky);
	std::array<float, 3> r{};
	for (size_t i = 0; i < 3; ++i) r[i] = mix(g[i] * 0.72f, mix(skyLight, sky[i], 0.15f), 0.22f + 0.78f * grazing);
	return r;
}

Profile puddleSurface(const Profile& wet, float puddle) {
	return {mix(wet.highlight, PuddleHighlight, puddle), mix(wet.roughness, PuddleRoughness, puddle), wet.metal, wet.relief};
}

// ------------------------------------------------------ gfx_soft_ground -----

LooseProfile looseProfile(int g) {
	if (g == ground::LooseSnow) return {0.20f, 0.30f};
	if (g == ground::PackedSnow) return {0.075f, 0.12f};
	return {};
}

bool stepAllowed(int g, float groundAt, float height, float waterAt) {
	return (g == ground::LooseSnow || g == ground::PackedSnow) && groundAt <= height + 0.04f && waterAt <= height - 0.025f;
}

Vec2 clampStepExtent(Vec2 e) {
	return {std::clamp(std::fabs(e.x), 0.025f, 0.32f), std::clamp(std::fabs(e.y), 0.045f, 0.46f)};
}

float stepPressure(Vec2 e) { return std::clamp(std::sqrt(e.x * e.y / 0.009f), 0.35f, 1.0f); }

float trailWidth(Vec2 f) { return std::clamp(f.x * 1.8f + f.y * 0.5f + 0.14f, 0.18f, 0.65f); }

float stampStrength(float stamp, float now) { return clamp01((TrackLife - std::max(now - stamp, 0.0f)) / TrackFade); }

Stamp footStamp(float r, float pressure, float strength) {
	if (r > 1.8f) return {};
	return {(1.0f - smoothstep(0.35f, 1.25f, r)) * strength * 0.82f * pressure,
		(smoothstep(0.9f, 1.3f, r) - smoothstep(1.3f, 1.8f, r)) * strength * 0.06f * pressure};
}

float trailRoughness(float n1, float n2) { return n1 * 0.18f + n2 * 0.07f; }

Stamp trailStamp(float r, float strength) {
	if (r > 2.05f) return {};
	return {(1.0f - smoothstep(0.2f, 1.6f, r)) * strength * 0.64f,
		(smoothstep(1.0f, 1.45f, r) - smoothstep(1.45f, 2.05f, r)) * strength * 0.05f};
}

void rasterizeCoverSamples(Vec3 a, Vec3 b, Vec3 c, int width, int height, const std::function<float(float, float)>& groundAt,
		const std::function<void(size_t, float)>& emit) {
	if (width <= 0 || height <= 0 || !emit) return;
	const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z}, v{c.x - a.x, c.y - a.y, c.z - a.z};
	const Vec3 n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
	const float len2 = n.x * n.x + n.y * n.y + n.z * n.z;
	if (len2 < 1e-8f || std::fabs(n.z) / std::sqrt(len2) < CoverMinUp) return;
	// Barycentric weights of the projected triangle (EITerrain._bary).
	const float det = u.x * v.y - u.y * v.x;
	if (det == 0.0f) return;
	const int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x})))), x1 = std::min(width, int(std::ceil(std::max({a.x, b.x, c.x}))));
	const int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y})))), y1 = std::min(height, int(std::ceil(std::max({a.y, b.y, c.y}))));
	for (int y = y0; y < y1; ++y) {
		for (int x = x0; x < x1; ++x) {
			const float px = float(x) + 0.5f - a.x, py = float(y) + 0.5f - a.y;
			const float wb = (px * v.y - py * v.x) / det, wc = (u.x * py - u.y * px) / det, wa = 1.0f - wb - wc;
			if (wa < 0.0f || wb < 0.0f || wc < 0.0f) continue;
			const float cover = a.z * wa + b.z * wb + c.z * wc;
			if (cover > groundAt(float(x) + 0.5f, float(y) + 0.5f) + CoverClearance) {
				emit(size_t(y) * size_t(width) + size_t(x), cover);
			}
		}
	}
}

void rasterizeCover(Vec3 a, Vec3 b, Vec3 c, int width, int height, const std::function<float(float, float)>& groundAt,
		std::vector<float>& heights) {
	if (width <= 0 || height <= 0 || heights.size() != size_t(width) * size_t(height)) return;
	rasterizeCoverSamples(a,b,c,width,height,groundAt,[&heights](size_t cell,float cover){heights[cell]=std::max(heights[cell],cover);});
}

TrailSegment linkTravel(Walker& walker, Vec2 p, Vec2 extent, float now, const std::function<bool(Vec2)>& allowed) {
	if (!allowed(p)) {
		walker = Walker();
		return {};
	}
	const Walker previous = walker;
	const Vec2 footprint = previous.valid ? Vec2{std::max(extent.x, previous.extent.x), std::max(extent.y, previous.extent.y)} : extent;
	walker = {true, p, footprint, now};
	if (!previous.valid || now - previous.time > LinkTime) return {};
	const float dx = p.x - previous.p.x, dy = p.y - previous.p.y;
	const float distance = std::sqrt(dx * dx + dy * dy);
	if (distance < LinkMinMove) {
		walker.p = previous.p;
		return {};
	}
	if (distance > LinkDistance) return {};
	const int samples = int(std::ceil(distance / LinkSampleStep));
	for (int i = 0; i <= samples; ++i) {
		const float t = float(i) / float(samples);
		if (!allowed({previous.p.x + dx * t, previous.p.y + dy * t})) return {};
	}
	return {true, previous.p, p, trailWidth(footprint), stepPressure(footprint)};
}

TrackTexel applyStamp(const TrackTexel& old, const Stamp& s, float stamp) {
	const float fade = stampStrength(old.b, stamp);
	return {std::max(old.r * fade, s.depression), std::max(old.g * fade, s.rim), stamp, 1.0f};
}

float softHeight(float r, float g) { return g * (1.0f - smoothstep(0.05f, 0.30f, r)) - r; }

float trackAgeFade(float age) { return clamp01((TrackLife - std::max(age, 0.0f)) / TrackFade); }

float softWaterGuard(float height, float waterY) { return smoothstep(0.025f, 0.10f, height - waterY); }

float trackDarkening(int g, float r) { return 1.0f - r * (g == ground::Sand ? 0.12f : 0.16f); }

float trackReliefTint(float relief) { return std::clamp(1.0f + relief * 0.5f, 0.78f, 1.06f); }

// ---------------------------------------------------- gfx_hd_textures -------

int atlasSourceSize(int textureSize, const std::vector<std::array<int, 2>>& sizes) {
	int best = textureSize;
	if (textureSize <= 0) return best;
	for (const auto& s : sizes) {
		const int w = s[0];
		if (w >= textureSize && w <= 8192 && w == s[1] && w % textureSize == 0) best = std::max(best, w);
	}
	return best;
}

bool upscaleAtlases(bool hd, int source, int textureSize) { return hd && source == textureSize; }

float lanczos2(float x) {
	x = std::fabs(x);
	if (x < 1e-5f) return 1.0f;
	if (x >= 2.0f) return 0.0f;
	const float px = Pi * x;
	return 2.0f * std::sin(px) * std::sin(px * 0.5f) / (px * px);
}

Upscaler2x::Upscaler2x(const Image& src, bool wrap) : src_(src), wrap_(wrap) {
	// The output pixel's source offset (ox + 0.5) / 2 - 0.5 has fraction 0.75 for even and 0.25 for odd ox (and
	// likewise in y), so the 4 x 4 Lanczos weights take only four sets: computed once, as the same products in the
	// same order as per pixel, and the premultiplied source once per texel. The result is identical texel for texel
	// (surface_tests "upscale2x matches its per-pixel form"); a 512 px terrain atlas layer took ~300 ms per pixel.
	if (!src.valid()) return;
	const int sw = src.width, sh = src.height;
	const std::vector<uint8_t>& in = src.rgba();
	out_.width = sw * 2;
	out_.height = sh * 2;
	out_.mips.emplace_back(size_t(out_.width) * size_t(out_.height) * 4);
	pre_.resize(size_t(sw) * size_t(sh));
	for (size_t t = 0; t < pre_.size(); ++t) {
		const size_t p = t * 4;
		std::array<float, 4> c = {in[p] / 255.0f, in[p + 1] / 255.0f, in[p + 2] / 255.0f, in[p + 3] / 255.0f};
		for (size_t k = 0; k < 3; ++k) c[k] *= c[3];
		pre_[t] = c;
	}
	float fracs[2];
	for (int phase = 0; phase < 2; ++phase) {
		const float sx = (float(phase) + 0.5f) * 0.5f - 0.5f;
		fracs[phase] = sx - float(int(std::floor(sx)));
	}
	for (int py = 0; py < 2; ++py)
		for (int px = 0; px < 2; ++px)
			for (int j = -1; j <= 2; ++j) {
				const float wy = lanczos2(float(j) - fracs[py]);
				for (int i = -1; i <= 2; ++i) weights_[py][px][j + 1][i + 1] = lanczos2(float(i) - fracs[px]) * wy;
			}
}

void Upscaler2x::run(int firstRow, int endRow) {
	if (out_.mips.empty()) return;
	const int sw = src_.width, sh = src_.height;
	const std::vector<uint8_t>& in = src_.rgba();
	std::vector<uint8_t>& dst = out_.mips[0];
	const bool wrap = wrap_;
	auto at = [&](int x, int y) {
		if (wrap) {
			x = (x % sw + sw) % sw;
			y = (y % sh + sh) % sh;
		} else {
			x = std::clamp(x, 0, sw - 1);
			y = std::clamp(y, 0, sh - 1);
		}
		return size_t(y) * size_t(sw) + size_t(x);
	};
	for (int oy = std::max(0, firstRow); oy < std::min(endRow, out_.height); ++oy) {
		const float sy = (float(oy) + 0.5f) * 0.5f - 0.5f;
		const int by = int(std::floor(sy));
		const float fy = sy - float(by);
		for (int ox = 0; ox < out_.width; ++ox) {
			const float sx = (float(ox) + 0.5f) * 0.5f - 0.5f;
			const int bx = int(std::floor(sx));
			const float fx = sx - float(bx);
			const float (&w)[4][4] = weights_[oy & 1][ox & 1];
			std::array<float, 4> acc{}, mn{1e9f, 1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f, -1e9f};
			float wsum = 0.0f;
			for (int j = -1; j <= 2; ++j) {
				for (int i = -1; i <= 2; ++i) {
					const float wt = w[j + 1][i + 1];
					const std::array<float, 4>& c = pre_[at(bx + i, by + j)];
					for (size_t k = 0; k < 4; ++k) acc[k] += c[k] * wt;
					wsum += wt;
					if (i >= 0 && i <= 1 && j >= 0 && j <= 1) {
						for (size_t k = 0; k < 4; ++k) {
							mn[k] = std::min(mn[k], c[k]);
							mx[k] = std::max(mx[k], c[k]);
						}
					}
				}
			}
			std::array<float, 4> r{};
			for (size_t k = 0; k < 4; ++k) {
				const float v = acc[k] / wsum;
				r[k] = clamp01(mix(std::clamp(v, mn[k], mx[k]), v, UpscaleKeepRing));
			}
			if (r[3] > 0.004f) {
				for (size_t k = 0; k < 3; ++k) r[k] = clamp01(r[k] / r[3]);
			} else {
				const size_t p = at(bx + int(std::lround(fx)), by + int(std::lround(fy))) * 4;
				for (size_t k = 0; k < 3; ++k) r[k] = in[p + k] / 255.0f;
			}
			const size_t o = (size_t(oy) * size_t(out_.width) + size_t(ox)) * 4;
			for (size_t k = 0; k < 4; ++k) dst[o + k] = uint8_t(std::lround(r[k] * 255.0f));
		}
	}
}

Image Upscaler2x::take() { return std::move(out_); }

Image upscale2x(const Image& src, bool wrap) {
	Upscaler2x up(src, wrap);
	up.run(0, up.rows());
	return up.take();
}

void reconstruct2x(const Image& source, Image& prediction, bool wrap) {
	const int w = source.width, h = source.height;
	if (!source.valid() || !prediction.valid() || prediction.width != int64_t(w) * 2 || prediction.height != int64_t(h) * 2
		|| source.rgba().size() != size_t(w) * h * 4 || prediction.rgba().size() != size_t(w) * h * 16) return;
	// The network is a useful guide for subpixel edges but its denoiser removes painted grain and
	// fine lines. Measure what is missing at the authored scale, in the same byte space as generateMips.
	// Keep four times the error so a prediction already matching the original is untouched.
	const uint8_t* src = source.rgba().data();
	uint8_t* dst = prediction.mips.front().data();
	const size_t stride = size_t(w) * 8;
	using Error = std::array<int16_t, 3>;
	// Load the next row before overwriting the prediction. Keep row zero separately
	// for the bottom edge of a repeating texture. Parallel atlas loads need only O(width) each.
	std::vector<Error> errors(size_t(w) * 4);
	Error* previous = errors.data();
	Error* row = previous + w;
	Error* next = row + w;
	Error* first = next + w;
	const auto measure = [&](int y, Error* out) {
		for (int x = 0; x < w; ++x) {
			const size_t i = size_t(y) * w + x;
			const uint8_t* s = src + i * 4;
			uint8_t* p = dst + 2 * y * stride + size_t(x) * 8;
			p[3] = p[7] = p[stride + 3] = p[stride + 7] = s[3];
			if (!s[3]) {
				out[x] = {}; // keep the network's extended colour under cutouts
				continue;
			}
			for (int c = 0; c < 3; ++c)
				out[x][c] = int16_t(4 * s[c] - p[c] - p[4 + c] - p[stride + c] - p[stride + 4 + c]);
		}
	};
	measure(0, row);
	if (wrap) {
		std::copy_n(row, w, first);
		measure(h - 1, previous);
	}
	// A sharp prediction can still get a weave wrong. The model turns staggered
	// mail links into stripes. Look for an error that alternates from one row
	// or column to the next, in the same 8-bit units as the source colour.
	const auto luma = [](const Error& e) { return (e[0] + e[1] * 2 + e[2]) >> 4; };
	const auto repeat = [wrap](const uint8_t* s, int pos, int size, std::ptrdiff_t step, int centre, int lo, int hi) {
		const int swing = std::abs(centre - (lo + hi) / 2) - std::abs(lo - hi);
		if (swing <= 12 || size < 2 || (!wrap && (pos < 2 || pos + 2 >= size))) return 0;
		// Check both repeats against the source. Never bridge a transparent
		// gap or treat an isolated stroke as a repeating pattern.
		const auto at = [=](int offset) {
			if (pos + offset < 0) offset += size;
			else if (pos + offset >= size) offset -= size;
			return s + offset * step;
		};
		const auto* prev = at(-2);
		const auto* after = at(2);
		if (!at(-1)[3] || !at(1)[3] || !prev[3] || !after[3]) return 0;
		int change = 0;
		for (int c = 0; c < 3; ++c)
			change = std::max({change, std::abs(s[c] - prev[c]), std::abs(s[c] - after[c])});
		return std::clamp(3 * (swing - 12 - change), 0, 64);
	};
	// Sample the residual at +/- 1/4 pixel. In a denoised area keep its exact mean
	// (the stipple of altar00 disappears if we smooth the residual here too). Ramp in
	// a small curvature term at edges to avoid a 2x2 grid along letters and silhouettes.
	for (int y = 0; y < h; ++y) {
		if (y + 1 < h) measure(y + 1, next);
		const Error* up = y || wrap ? previous : row;
		const Error* down = y + 1 < h ? next : wrap ? first : row;
		for (int x = 0; x < w; ++x) {
			const uint8_t* s = src + (size_t(y) * w + x) * 4;
			if (!s[3]) continue;
			const Error& left = row[x ? x - 1 : wrap ? w - 1 : x];
			const Error& right = row[x + 1 < w ? x + 1 : wrap ? 0 : x];
			uint8_t* p = dst + 2 * y * stride + size_t(x) * 8;
			// A resolved edge inside this footprint (e.g. a curved letter) needs less
			// correction. Share the gain across RGB so coloured outlines stay aligned.
			int contrast = 0;
			for (int c = 0; c < 3; ++c) {
				const auto a = std::minmax(p[c], p[4 + c]);
				const auto b = std::minmax(p[stride + c], p[stride + 4 + c]);
				contrast = std::max(contrast, std::max(a.second, b.second) - std::min(a.first, b.first));
			}
			const int error = luma(row[x]);
			const int weave = contrast <= 8 || std::abs(error) < 6 ? 0
				: std::max(repeat(s, x, w, 4, error, luma(left), luma(right)),
				           repeat(s, y, h, std::ptrdiff_t(w) * 4, error, luma(up[x]), luma(down[x])));
			const int gain = std::max(weave, std::clamp(80 - contrast, 20, 64));
			const int curvature = std::min((64 - weave) / 4, std::clamp(contrast - 8, 0, 16));
			const auto add = [gain, weave](uint8_t& v, int delta, int original) {
				int value = v + ((delta * gain + 2048) >> 12);
				// Attenuate the spurious stripe, keeping at least half the
				// subpixel variation even in an exact repeat.
				if (weave) value += (weave * (original - value) + 64) >> 7;
				v = uint8_t(std::clamp(value, 0, 255));
			};
			for (int c = 0; c < 3; ++c) {
				const int laplacian = left[c] + right[c] + up[x][c] + down[x][c] - 4 * row[x][c];
				const int centre = 16 * row[x][c] + ((curvature * laplacian + 8) >> 4);
				const int dx = 2 * (right[c] - left[c]), dy = 2 * (down[x][c] - up[x][c]);
				add(p[c], centre - dx - dy, s[c]);
				add(p[4 + c], centre + dx - dy, s[c]);
				add(p[stride + c], centre - dx + dy, s[c]);
				add(p[stride + 4 + c], centre + dx + dy, s[c]);
			}
		}
		std::swap(previous, row);
		std::swap(row, next);
	}
}

void authoredMips2x(Image& enlarged, Image authored, bool alphaIsCoverage) {
	if (!enlarged.valid() || !authored.valid() || enlarged.width != int64_t(authored.width) * 2
		|| enlarged.height != int64_t(authored.height) * 2
		|| authored.rgba().size() != size_t(authored.width) * authored.height * 4
		|| enlarged.rgba().size() != authored.rgba().size() * 4) return;
	// Trilinear sampling can see RGB under a cutout. Carry the prediction's edge fill
	// into the authored chain too. Terrain stores material height in alpha instead.
	bool filled = false;
	if (alphaIsCoverage) {
		const size_t stride = size_t(enlarged.width) * 4;
		auto& pixels = authored.mips.front();
		for (size_t i = 0; i < pixels.size() / 4; ++i) {
			if (pixels[i * 4 + 3]) continue;
			const uint8_t* p = enlarged.rgba().data() + (i / authored.width) * 2 * stride + (i % authored.width) * 8;
			for (int c = 0; c < 3; ++c)
				pixels[i * 4 + c] = uint8_t((p[c] + p[4 + c] + p[stride + c] + p[stride + 4 + c] + 2) / 4);
			filled = true;
		}
	}
	if (filled || authored.mips.size() == 1) mmp::generateMips(authored);
	enlarged.mips.resize(1);
	enlarged.mips.reserve(1 + authored.mips.size());
	for (auto& level : authored.mips) enlarged.mips.push_back(std::move(level));
}

// ---------------------------------------------------- gfx_sharp_units -------

float sharpWeight(float lod) { return clamp01(-2.0f * lod); }

std::array<float, 4> catmullRomWeights(float f) {
	return {f * (-0.5f + f * (1.0f - 0.5f * f)), 1.0f + f * f * (-2.5f + 1.5f * f), f * (0.5f + f * (2.0f - 1.5f * f)),
		f * f * (-0.5f + 0.5f * f)};
}

// ------------------------------------------------ gfx_terrain_surface -------
namespace relief {
namespace {
float decode(float c) { return c < 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
// decode() in tables (CL-620: its three powers per sample took seconds for a texture pack's 2048 px atlases): exact for
// the mean of four bytes, and interpolated for a filtered value.
struct DecodeTables {
	std::array<float, 1021> quad;
	std::array<float, 4097> fine;
	DecodeTables() {
		for (size_t i = 0; i < quad.size(); ++i) quad[i] = decode(float(i) / 1020.0f);
		for (size_t i = 0; i < fine.size(); ++i) fine[i] = decode(float(i) / 4096.0f);
	}
	float at(float byteValue) const {
		const float s = std::clamp(byteValue * (4096.0f / 255.0f), 0.0f, 4096.0f);
		const int i = std::min(int(s), 4095);
		return fine[size_t(i)] + (fine[size_t(i) + 1] - fine[size_t(i)]) * (s - float(i));
	}
};
float brightness(float r, float g, float b) { return std::sqrt(std::max(0.2126f * r + 0.7152f * g + 0.0722f * b, 0.0f)); }
}  // namespace

float baseRoughness(const Traits& t) {
	return mix(mix(mix(mix(0.94f, 0.84f, t.stone), 0.98f, t.soft), 0.96f, t.grass), 0.25f, t.ice);
}

void buildRows(const Image& packed, int perRow, const std::vector<int32_t>& tileTypes, std::vector<uint8_t>& out,
	int y0, int y1, bool materialHeights) {
	if (!packed.valid() || perRow <= 0) return;
	static const DecodeTables T;
	const int width = packed.width, height = packed.height, slot = width / perRow;  // the slot's side in pixels
	const float stride = float(slot), texel = 1.0f;  // the original atlas: one source texel a pixel
	const int lod = int(std::lround(std::log2(BroadTexels * texel)));
	const float margin = std::exp2(float(lod));
	const uint8_t* src = packed.mips[0].data();
	const int bw = std::max(1, width >> lod), bh = std::max(1, height >> lod);
	const uint8_t* low = packed.mips[size_t(std::min<int>(lod, int(packed.mips.size()) - 1))].data();
	const float lowX = float(bw) / float(width), lowY = float(bh) / float(height);
	for (int py = std::max(y0, 0); py < std::min(y1, height); ++py) {
		const float qy = float(py) + 0.5f;
		const int sy = int(std::floor(qy / stride));
		const float ly = float(sy) * stride + 0.5f, hy = float(sy + 1) * stride - 0.5f;
		for (int px = 0; px < width; ++px) {
			const float qx = float(px) + 0.5f;
			const int sx = int(std::floor(qx / stride));
			const float lx = float(sx) * stride + 0.5f, hx = float(sx + 1) * stride - 0.5f;
			// The bilinear source at a whole or half texel inside the slot: its four texels, one or two of them apart.
			const auto quad = [&](float x, float y) {
				const int hx2 = int((std::clamp(x, lx, hx) - 0.5f) * 2.0f), hy2 = int((std::clamp(y, ly, hy) - 0.5f) * 2.0f);
				const int xa = hx2 >> 1, ya = hy2 >> 1;
				const int xb = std::min(xa + (hx2 & 1), width - 1), yb = std::min(ya + (hy2 & 1), height - 1);
				const size_t ra = size_t(ya) * width, rb = size_t(yb) * width;
				return std::array<const uint8_t*, 4>{src + (ra + xa) * 4, src + (ra + xb) * 4, src + (rb + xa) * 4, src + (rb + xb) * 4};
			};
			const auto sum = [](const std::array<const uint8_t*, 4>& q, int c) { return size_t(q[0][c]) + q[1][c] + q[2][c] + q[3][c]; };
			const auto lum = [&](const std::array<const uint8_t*, 4>& q) { return brightness(T.quad[sum(q, 0)], T.quad[sum(q, 1)], T.quad[sum(q, 2)]); };
			const auto fine = [&](float x, float y) { return lum(quad(x, y)); };
			const auto broad = [&](float x, float y) {
				const float u = std::clamp(x, lx + margin, hx - margin) * lowX - 0.5f, v = std::clamp(y, ly + margin, hy - margin) * lowY - 0.5f;
				const int x0 = int(std::floor(u)), y0b = int(std::floor(v));
				const float fx = u - float(x0), fy = v - float(y0b);
				const int xa = std::clamp(x0, 0, bw - 1), xb = std::clamp(x0 + 1, 0, bw - 1);
				const size_t ra = size_t(std::clamp(y0b, 0, bh - 1)) * bw, rb = size_t(std::clamp(y0b + 1, 0, bh - 1)) * bw;
				const uint8_t *a = low + (ra + xa) * 4, *b = low + (ra + xb) * 4, *c = low + (rb + xa) * 4, *d = low + (rb + xb) * 4;
				const float ka = (1.0f - fx) * (1.0f - fy), kb = fx * (1.0f - fy), kc = (1.0f - fx) * fy, kd = fx * fy;
				const auto channel = [&](int i) { return T.at(ka * float(a[i]) + kb * float(b[i]) + kc * float(c[i]) + kd * float(d[i])); };
				return brightness(channel(0), channel(1), channel(2));
			};
			const auto slopeHeight = [&](float x, float y) {
				const auto q = quad(x, y);
				if (materialHeights) {
					const float alpha = float(sum(q, 3)) / 1020.0f;
					if (alpha < 0.9f) return alpha / ReliefGain;
				}
				return lum(q) - broad(x, y);
			};
			const float step = 1.5f * texel;
			const float slopeX = slopeHeight(qx + step, qy) - slopeHeight(qx - step, qy);
			const float slopeY = slopeHeight(qx, qy + step) - slopeHeight(qx, qy - step);
			// The atlas of this slot row, and its tile (rows counted from the bottom).
			const int atlas = sy / perRow, row = sy % perRow;
			const int index = atlas * perRow * perRow + (perRow - 1 - row) * perRow + sx;
			const int type = index >= 0 && size_t(index) < tileTypes.size() ? int(tileTypes[size_t(index)]) : 0;
			const Traits t = tileTraits(type);
			const float sand = type == ground::Sand ? 1.0f : 0.0f;
			float rough = baseRoughness(t);
			const float here = fine(qx, qy), local = here - broad(qx, qy);
			const float cavity = clamp01(-local * 6.0f), crest = clamp01(local * 6.0f);
			rough += 0.05f * cavity * (1.0f - t.ice);
			rough -= crest * (0.10f * t.stone + 0.03f * (1.0f - t.stone - t.soft - t.grass - t.ice));
			// Bright sand grains are slightly smoother than the shaded hollows.
			if (sand > 0.0f) {
				const float grain = here - 0.25f * (fine(qx + texel, qy) + fine(qx - texel, qy) + fine(qx, qy + texel) + fine(qx, qy - texel));
				rough -= 0.06f * clamp01(grain * 10.0f);
			}
			uint8_t* o = &out[(size_t(py) * width + px) * 4];
			auto unorm = [](float v) { return uint8_t(std::lround(clamp01(v) * 255.0f)); };
			o[0] = unorm(0.5f + slopeX / (2.0f * SlopeRange));
			o[1] = unorm(0.5f + slopeY / (2.0f * SlopeRange));
			o[2] = unorm(std::clamp(rough, 0.08f, 1.0f));
			o[3] = unorm(sand);
		}
	}
}

Image build(const Image& packed, int perRow, const std::vector<int32_t>& tileTypes) {
	Image out;
	if (!packed.valid() || perRow <= 0) return out;
	out.width = packed.width;
	out.height = packed.height;
	out.mips.emplace_back(size_t(out.width) * out.height * 4, uint8_t(0));
	buildRows(packed, perRow, tileTypes, out.mips[0], 0, out.height);
	return out;
}

float mappedRoughness(float base, float map, float coverage) {
	return mix(base, std::clamp(base + (map - base) * RoughContrast, 0.05f, 1.0f), coverage);
}

float highlight(float rough, float fade) { return 0.6f * (1.0f - smoothstep(0.5f, 0.85f, rough)) * fade; }
}  // namespace relief

std::vector<float> tileMeans(const Image& packed, int perRow) {
	if (!packed.valid() || perRow <= 0 || packed.width % perRow != 0) return {};
	const int stride = packed.width / perRow, border = stride / 8, rows = packed.height / stride;
	if (stride <= 2 * border || rows <= 0) return {};
	float linear[256];
	for (int v = 0; v < 256; ++v) {
		const float c = float(v) / 255.0f;
		linear[v] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
	}
	const std::vector<uint8_t>& px = packed.rgba();
	std::vector<float> means(size_t(rows) * perRow * 3, 0.0f);
	const double count = double(stride - 2 * border) * (stride - 2 * border);
	for (int sy = 0; sy < rows; ++sy)
		for (int sx = 0; sx < perRow; ++sx) {
			double sum[3] = {0.0, 0.0, 0.0};
			for (int y = sy * stride + border; y < (sy + 1) * stride - border; ++y) {
				const uint8_t* p = &px[(size_t(y) * packed.width + size_t(sx * stride + border)) * 4];
				for (int x = border; x < stride - border; ++x, p += 4)
					for (int k = 0; k < 3; ++k) sum[k] += linear[p[k]];
			}
			// The atlas of this slot row, and its tile (rows counted from the bottom), as relief::buildRows.
			const int atlas = sy / perRow, row = sy % perRow;
			const size_t index = size_t(atlas) * perRow * perRow + size_t(perRow - 1 - row) * perRow + sx;
			for (int k = 0; k < 3; ++k) means[index * 3 + k] = float(sum[k] / count);
		}
	return means;
}

SoftProfile softProfile(int g) {
	if (g == ground::LooseSnow) return {0.20f, 0.30f};
	if (g == ground::PackedSnow) return {0.075f, 0.12f};
	if (g == ground::Sand) return {0.008f, 0.025f};
	return {};
}

SoftLayer SoftLayer::of(const Terrain& t) {
	const int cw = t.sectorsX * 32, ch = t.sectorsY * 32;
	const Terrain* terrain = &t;
	return SoftLayer(
		[terrain, cw, ch](int tx, int ty) {
			if (tx < 0 || ty < 0 || tx * 2 >= cw || ty * 2 >= ch || terrain->ground.empty()) return -1;
			return int(terrain->ground[size_t(ty * 2) * size_t(cw) + size_t(tx * 2)]);
		},
		[terrain](float x, float y) { return terrain->waterAt(x, y); });
}

SoftProfile SoftLayer::surface(Vec2 p, float height) const {
	const int tx = int(std::floor(p.x * 0.5f)), ty = int(std::floor(p.y * 0.5f));
	if (at(tx, ty).thickness == 0.0f) return {};
	const float gx = p.x * 0.5f - 0.5f, gy = p.y * 0.5f - 0.5f;
	const int bx = int(std::floor(gx)), by = int(std::floor(gy));
	const float fx = smoothstep(0.0f, 1.0f, gx - float(bx)), fy = smoothstep(0.0f, 1.0f, gy - float(by));
	const SoftProfile a = at(bx, by), b = at(bx + 1, by), c = at(bx, by + 1), d = at(bx + 1, by + 1);
	const auto blend = [&](float pa, float pb, float pc, float pd) { return mix(mix(pa, pb, fx), mix(pc, pd, fx), fy); };
	SoftProfile v{blend(a.thickness, b.thickness, c.thickness, d.thickness), blend(a.compression, b.compression, c.compression, d.compression)};
	const float lx = p.x - float(tx) * 2.0f, ly = p.y - float(ty) * 2.0f;
	float mask = 1.0f;
	if (at(tx - 1, ty).thickness == 0.0f) mask *= smoothstep(0.0f, 0.6f, lx);
	if (at(tx + 1, ty).thickness == 0.0f) mask *= smoothstep(0.0f, 0.6f, 2.0f - lx);
	if (at(tx, ty - 1).thickness == 0.0f) mask *= smoothstep(0.0f, 0.6f, ly);
	if (at(tx, ty + 1).thickness == 0.0f) mask *= smoothstep(0.0f, 0.6f, 2.0f - ly);
	float water = water_ ? water_(p.x, p.y) : -10000.0f;
	if (!std::isfinite(water)) water = -10000.0f;
	const float k = mask * smoothstep(0.025f, 0.10f, height - water);
	return {v.thickness * k, v.compression * k};
}

bool SoftLayer::dense(int tx, int ty) const { return looseProfile(type_(tx, ty)).compression > 0.0f; }

float SoftLayer::trackMask(Vec2 p) const {
	return trackMask(p, [this](int tx, int ty) { return dense(tx, ty); });
}

float SoftLayer::trackMask(Vec2 p, const std::function<bool(int, int)>& installed) const {
	const auto dense = [this, &installed](int tx, int ty) { return this->dense(tx, ty) && installed(tx, ty); };
	const int tx = int(std::floor(p.x * 0.5f)), ty = int(std::floor(p.y * 0.5f));
	if (!dense(tx, ty)) return 0.0f;
	const float lx = p.x - float(tx) * 2.0f, ly = p.y - float(ty) * 2.0f;
	float mask = 1.0f;
	if (!dense(tx - 1, ty)) mask *= smoothstep(0.0f, 0.25f, lx);
	if (!dense(tx + 1, ty)) mask *= smoothstep(0.0f, 0.25f, 2.0f - lx);
	if (!dense(tx, ty - 1)) mask *= smoothstep(0.0f, 0.25f, ly);
	if (!dense(tx, ty + 1)) mask *= smoothstep(0.0f, 0.25f, 2.0f - ly);
	// A coarse tile touching only the corner keeps that shared vertex still.
	if (!dense(tx - 1, ty - 1)) mask *= smoothstep(0.0f, 0.25f, std::hypot(lx, ly));
	if (!dense(tx + 1, ty - 1)) mask *= smoothstep(0.0f, 0.25f, std::hypot(2.0f - lx, ly));
	if (!dense(tx - 1, ty + 1)) mask *= smoothstep(0.0f, 0.25f, std::hypot(lx, 2.0f - ly));
	if (!dense(tx + 1, ty + 1)) mask *= smoothstep(0.0f, 0.25f, std::hypot(2.0f - lx, 2.0f - ly));
	return mask;
}

MeshArrays extractTiles(const MeshArrays& mesh, const std::vector<int32_t>& tiles, int tileW, const std::function<bool(int, int)>& keep, std::vector<int32_t>& outTiles) {
	MeshArrays out;
	outTiles.clear();
	if (tiles.size() != mesh.positions.size() || tileW <= 0) return out;
	const bool hasNormals = mesh.normals.size() == mesh.positions.size(), hasUV = mesh.uv.size() == mesh.positions.size();
	const bool hasAtlas = mesh.atlas.size() == mesh.positions.size(), hasColors = mesh.colors.size() == mesh.positions.size();
	const bool hasMaterial = mesh.material.size() == mesh.positions.size();
	std::vector<int32_t> remap(mesh.positions.size(), -1);
	for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
		const int32_t tile = tiles[mesh.indices[t]];
		if (!keep(tile % tileW, tile / tileW)) continue;
		for (size_t k = 0; k < 3; ++k) {
			const uint32_t v = mesh.indices[t + k];
			if (remap[v] < 0) {
				remap[v] = int32_t(out.positions.size());
				out.positions.push_back(mesh.positions[v]);
				if (hasNormals) out.normals.push_back(mesh.normals[v]);
				if (hasUV) out.uv.push_back(mesh.uv[v]);
				if (hasAtlas) out.atlas.push_back(mesh.atlas[v]);
				if (hasColors) out.colors.push_back(mesh.colors[v]);
				if (hasMaterial) out.material.push_back(mesh.material[v]);
				outTiles.push_back(tiles[v]);
			}
			out.indices.push_back(uint32_t(remap[v]));
		}
	}
	return out;
}

MeshArrays subdivideTiles(const MeshArrays& mesh, std::vector<int32_t>& tiles, int tileW, int n, const std::function<bool(int, int)>& dense) {
	MeshArrays out = mesh;
	if (n < 2 || tiles.size() != mesh.positions.size() || tileW <= 0) return out;
	out.indices.clear();
	const bool hasNormals = mesh.normals.size() == mesh.positions.size(), hasUV = mesh.uv.size() == mesh.positions.size();
	const bool hasAtlas = mesh.atlas.size() == mesh.positions.size(), hasColors = mesh.colors.size() == mesh.positions.size();
	const bool hasMaterial = mesh.material.size() == mesh.positions.size();
	for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
		const uint32_t i0 = mesh.indices[t], i1 = mesh.indices[t + 1], i2 = mesh.indices[t + 2];
		const int32_t tile = tiles[i0];
		if (!dense(tile % tileW, tile / tileW)) {
			out.indices.insert(out.indices.end(), {i0, i1, i2});
			continue;
		}
		// Lattice point (a, b) of the triangle: weights (n - a - b, a, b) / n.
		std::vector<uint32_t> id(size_t((n + 1) * (n + 2) / 2));
		auto slot = [n](int a, int b) { return size_t(a * (n + 1) - a * (a - 1) / 2 + b); };
		for (int a = 0; a <= n; ++a)
			for (int b = 0; a + b <= n; ++b) {
				if (a + b == 0) { id[slot(a, b)] = i0; continue; }
				if (a == n) { id[slot(a, b)] = i1; continue; }
				if (b == n) { id[slot(a, b)] = i2; continue; }
				const float w1 = float(a) / float(n), w2 = float(b) / float(n), w0 = 1.0f - w1 - w2;
				const auto lerp3 = [&](const Vec3& p, const Vec3& q, const Vec3& r) {
					return Vec3{p.x * w0 + q.x * w1 + r.x * w2, p.y * w0 + q.y * w1 + r.y * w2, p.z * w0 + q.z * w1 + r.z * w2};
				};
				id[slot(a, b)] = uint32_t(out.positions.size());
				out.positions.push_back(lerp3(mesh.positions[i0], mesh.positions[i1], mesh.positions[i2]));
				if (hasNormals) {
					Vec3 v = lerp3(mesh.normals[i0], mesh.normals[i1], mesh.normals[i2]);
					const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
					if (l > 0.0f) v = {v.x / l, v.y / l, v.z / l};
					out.normals.push_back(v);
				}
				if (hasUV) {
					const Vec2& p = mesh.uv[i0];
					const Vec2& q = mesh.uv[i1];
					const Vec2& r = mesh.uv[i2];
					out.uv.push_back({p.x * w0 + q.x * w1 + r.x * w2, p.y * w0 + q.y * w1 + r.y * w2});
				}
				if (hasAtlas) out.atlas.push_back(mesh.atlas[i0]);
				if (hasMaterial) out.material.push_back(mesh.material[i0]);
				if (hasColors) {
					const Color& p = mesh.colors[i0];
					const Color& q = mesh.colors[i1];
					const Color& r = mesh.colors[i2];
					out.colors.push_back({p.r * w0 + q.r * w1 + r.r * w2, p.g * w0 + q.g * w1 + r.g * w2, p.b * w0 + q.b * w1 + r.b * w2, p.a * w0 + q.a * w1 + r.a * w2});
				}
				tiles.push_back(tile);
			}
		// The same winding as the parent: (a, b), (a + 1, b), (a, b + 1) and the inverted ones.
		for (int a = 0; a < n; ++a)
			for (int b = 0; a + b < n; ++b) {
				out.indices.insert(out.indices.end(), {id[slot(a, b)], id[slot(a + 1, b)], id[slot(a, b + 1)]});
				if (a + b + 1 < n) out.indices.insert(out.indices.end(), {id[slot(a + 1, b)], id[slot(a + 1, b + 1)], id[slot(a, b + 1)]});
			}
	}
	return out;
}

}  // namespace ei::surface
