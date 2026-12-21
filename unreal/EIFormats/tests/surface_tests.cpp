// The terrain and surface graphics rules (EIFormats_surface.h) against the
// remake's constants (gfx.gd, terrain.gd, ground_surface_shader.gd,
// terrain_transition*.gd, terrain_cliff*.gd, surface_materials.gd,
// surface_weather.gd, soft_ground_deform.gd, tex_upscale.gd, unit_model.gd).
#include "../EIFormats_surface.h"
#include "ei_test.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <utility>
#include <vector>

EI_TEST_CASE(testSurfaceGround, "surface ground types") {
	using namespace ei::surface;
	CHECK(tileTraits(2).stone == 1.0f && tileTraits(4).stone == 1.0f && tileTraits(15).stone == 1.0f && tileTraits(1).stone == 0.0f);
	CHECK(tileTraits(3).soft == 1.0f && tileTraits(9).soft == 1.0f && tileTraits(12).soft == 1.0f && tileTraits(10).soft == 0.0f);
	CHECK(tileTraits(0).grass == 1.0f && tileTraits(5).grass == 1.0f && tileTraits(11).grass == 1.0f && tileTraits(10).ice == 1.0f);
	CHECK(near(mixTraits(tileTraits(2), tileTraits(0), 0.25f).stone, 0.75f) && near(mixTraits(tileTraits(2), tileTraits(0), 0.25f).grass, 0.25f));
	CHECK(grassGround(11) && !grassGround(2));
	CHECK(keepsOwnLook(9, 255) && keepsOwnLook(10, 255) && keepsOwnLook(12, 255) && keepsOwnLook(13, 255));
	CHECK(keepsOwnLook(0, 13) && !keepsOwnLook(0, 255) && !keepsOwnLook(3, 2));
	const TileCode t = decodeTile(uint16_t(0xC000 | (5 << 6) | 7));
	CHECK(t.slot == 7 && t.atlas == 5 && t.rotation == 3 && t.typeId == 327);
	const ei::Vec2 r = tileTurn({0.25f, -0.5f}, 1);
	CHECK(near(r.x, 0.5f) && near(r.y, 0.25f));
	CHECK(transitionsOn(TerrainMode::Transitions) && !transitionsOn(TerrainMode::Detailed));
	CHECK(cliffsOn(TerrainMode::Detailed, true) && !cliffsOn(TerrainMode::Original, true) && !puddlesOn(false, true));
}

EI_TEST_CASE(testSurfaceDetail, "surface terrain detail") {
	using namespace ei::surface;
	CHECK(TerrainGutter == 8 && DetailNormalNoise.size == 512 && near(DetailNormalNoise.frequency, 0.02f) && DetailNormalNoise.octaves == 5);
	CHECK(MacroNoise.size == 256 && near(MacroNoise.frequency, 0.015f) && MacroNoise.octaves == 3);
	CHECK(near(detailFade(1.0f, 25.0f), 1.0f) && near(detailFade(1.0f, 70.0f), 0.0f) && near(detailFade(1.0f, 47.5f), 0.5f));
	CHECK(near(tileEdgeWeight(0.0f), 0.5f) && near(tileEdgeWeight(0.12f), 0.0f) && near(tileEdgeWeight(0.06f), 0.25f));
	CHECK(near(noiseRelief(tileTraits(1)), 0.13f) && near(noiseRelief(tileTraits(2)), 0.10f));
	CHECK(near(noiseRelief(tileTraits(9)), 0.055f) && near(noiseRelief(tileTraits(10)), 0.025f));
	CHECK(near(paintedRelief(tileTraits(1)), 1.1f) && near(paintedRelief(tileTraits(2)), 2.4f));
	CHECK(near(paintedRelief(tileTraits(3)), 0.35f) && near(paintedRelief(tileTraits(10)), 0.15f));
	CHECK(near(sharpenGain(tileTraits(1)), 0.38f) && near(sharpenGain(tileTraits(12)), 0.16f));
	CHECK(near(groundHeight({0.25f, 0.25f, 0.25f}), 0.5f));
	CHECK(near(fineNoiseWeight(0.0f), 0.25f) && near(fineNoiseWeight(1.0f), 0.85f));
	CHECK(near(DetailNoiseScale, 0.45f) && near(FineNoiseScale, 1.7f) && near(MacroScale, 0.012f));
	CHECK(near(macroFactor(1.0f, 1.0f, 0.0f), 1.08f) && near(macroFactor(0.0f, 1.0f, 0.0f), 0.92f));
	CHECK(near(macroFactor(1.0f, 1.0f, 1.0f), 1.032f) && near(macroFactor(0.0f, 0.0f, 0.0f), 1.0f));
	CHECK(near(bankDarkening(5.0f, 5.0f, 1.0f, 0.0f, false), 0.80f) && near(bankDarkening(5.0f, 5.01f, 1.0f, 1.0f, false), 0.92f));
	CHECK(near(bankDarkening(5.0f, 5.0f, 1.0f, 0.0f, true), 1.0f) && near(bankDarkening(5.6f, 5.0f, 1.0f, 0.0f, false), 1.0f));
}

EI_TEST_CASE(testTileInterior, "GH-344 the complete gutter repeats only the nearest visible texel in the same slot") {
	for (const int w : {512, 2048}) {
		ei::Image image;
		image.width = w;
		image.height = w == 512 ? 2 * w : w;
		image.mips.emplace_back(size_t(w) * image.height * 4);
		image.mips.emplace_back(4, 255);
		const int cell = w / 8, pad = cell / 8;
		auto paint = [](int x, int y) {
			return std::array<uint8_t, 4>{uint8_t(x), uint8_t(y), uint8_t(x >> 6), uint8_t(y >> 6)};
		};
		for (int y = 0; y < image.height; ++y) for (int x = 0; x < w; ++x) {
			const auto rgba = paint(x, y);
			std::copy_n(rgba.data(), 4, image.mips[0].data() + (size_t(y) * w + x) * 4);
		}
		ei::surface::extendTileEdges(image);
		CHECK(image.mips.size() == 1);
		auto clamp = [=](int p) { return p - p % cell + std::clamp(p % cell, pad, cell - pad - 1); };
		int mismatches = 0;
		for (int y = 0; y < image.height; ++y) for (int x = 0; x < w; ++x) {
			const auto expected = paint(clamp(x), clamp(y));
			if (!std::equal(expected.begin(), expected.end(), image.rgba().data() + (size_t(y) * w + x) * 4)) ++mismatches;
		}
		CHECK(mismatches == 0);
	}
}

EI_TEST_CASE(testSurfaceTransitions, "surface transitions") {
	using namespace ei::surface;
	CHECK(TransitionFamilies.size() == 44 && std::string(TransitionFamilies[15]) == "rock / snow" && std::string(TransitionFamilies[26]) == "snow / common");
	CHECK(transitionGroundAllowed(0) && transitionGroundAllowed(15) && transitionGroundAllowed(12) && !transitionGroundAllowed(1) && !transitionGroundAllowed(13));
	const std::array<uint8_t, 4> sig = {1, 2, 3, 4};
	CHECK((worldCorners(sig, 0) == std::array<uint8_t, 4>{4, 3, 1, 2}));
	CHECK((worldCorners(sig, 1) == std::array<uint8_t, 4>{3, 2, 4, 1}));
	CHECK((worldCorners(sig, 2) == std::array<uint8_t, 4>{2, 1, 3, 4}));
	CHECK((worldCorners(sig, 3) == std::array<uint8_t, 4>{1, 4, 2, 3}));
	CHECK((worldCorners(sig, 4) == std::array<uint8_t, 4>{0, 0, 0, 0}));
	CHECK((families({5, 2, 5, 2}) == std::vector<uint8_t>{2, 5}));
	const std::map<int, int> uses = {{64, 3}, {70, 5}, {80, 5}, {90, 1}};
	const auto donors = chooseDonors(uses, [](int slot) { return slot == 64 ? 2 : slot == 90 ? 2 : 3; });
	CHECK(donors.size() == 2 && donors.at(2) == 64 && donors.at(3) == 70);
	const TransitionRow row = transitionRow({2, 5, 5, 2}, 2, 5, 10, 20, 0, 3);
	CHECK(row.donorA == 11 && row.donorB == 21 && row.packed == (6 | (3 << 16)) && row.pair == 322);
	CHECK(transitionCompatible(322, 322) && transitionCompatible(2 + 2 * 64, 322) && transitionCompatible(5 + 5 * 64, 322));
	CHECK(!transitionCompatible(7 + 7 * 64, 322) && !transitionCompatible(0, 322) && !transitionCompatible(2 + 7 * 64, 322));
	CHECK(TransitionNeighbours[2][0] == 0 && TransitionNeighbours[2][1] == -1 && TransitionNeighbours[7][0] == 1);
	CHECK(near(transitionGuard(16, {0.15f, 0.5f}), 0.0f) && near(transitionGuard(16, {0.40f, 0.5f}), 1.0f));
	CHECK(near(transitionGuard(32, {0.725f, 0.5f}), 0.5f) && near(transitionGuard(0, {0.0f, 0.0f}), 1.0f));
	CHECK(near(transitionGuard(256, {0.1f, 0.1f}), 0.0f) && near(transitionGuard(256, {0.1f, 0.5f}), 1.0f));
	CHECK(near(transitionWeight(6, {0.5f, 0.5f}), 0.5f) && near(transitionWeight(6, {1.0f, 0.0f}), 1.0f) && near(transitionWeight(6, {0.0f, 0.0f}), 0.0f));
	CHECK(near(transitionDominance(1.0f), 0.0f) && near(transitionDominance(0.5f), 1.0f) && near(transitionDominance(0.91f), 0.5f));
	CHECK(near(transitionWidth(0, 3), 0.42f) && near(transitionWidth(9, 2), 0.42f) && near(transitionWidth(0, 2), 0.28f));
	CHECK(near(transitionBlend(0.5f, 0.0f, 0.0f, 0, 2), 0.5f) && near(transitionBlend(0.78f, 0.0f, 0.0f, 0, 2), 1.0f));
	CHECK(near(transitionBlend(0.5f, 0.5f, 0.6f, 0, 2), 0.8335872f));
	// The sin hash (double here; GPUs evaluate it in float) and the integer lattice.
	CHECK(near(transitionNoise({0.0f, 0.0f}), 0.0f) && near(transitionNoise({1.0f, 0.0f}), 0.3256114f, 1e-3f));
	CHECK(near(transitionNoise({0.5f, 0.5f}), 0.3124014f, 1e-3f) && near(transitionNoise({2.25f, -1.75f}), 0.1767346f, 1e-3f));
	const ei::Vec2 q = transitionWarp({0.0f, 0.0f});
	CHECK(std::fabs(q.x) <= TransitionWarp && std::fabs(q.y) <= TransitionWarp);
	CHECK(near(junctionLattice(0, 0), 0.0f) && near(junctionLattice(1, 0), 0.3534363f, 1e-6f));
	CHECK(near(junctionLattice(3, -2), 0.6319635f, 1e-6f) && near(junctionLattice(-7, 11), 0.2894782f, 1e-6f));
}

EI_TEST_CASE(testSurfaceCliffs, "surface cliffs") {
	using namespace ei::surface;
	CHECK(near(CliffUpFull, std::cos(55.0f * 3.14159265f / 180.0f)) && near(CliffUpNone, std::cos(40.0f * 3.14159265f / 180.0f)));
	CHECK(near(cliffSideWeight(0.5f, 0.0f), 1.0f) && near(cliffSideWeight(0.8f, 0.0f), 0.0f) && near(cliffSideWeight(0.5f, 0.95f), 0.0f));
	CHECK(near(cliffSideWeight((CliffUpFull + CliffUpNone) * 0.5f, 0.835f), 0.25f));
	CHECK(cliffGuard(1.0f, 1.0f) == 255 && cliffGuard(0.5f, 0.5f) == 128 && cliffGuard(-1.0f, 0.0f) == 0);
	CHECK(cliffGroundAllowed(2) && !cliffGroundAllowed(9) && !cliffGroundAllowed(14) && !cliffGroundAllowed(16));
	const auto wall = cliffPlanes({1.0f, 0.0f, 0.0f}, 1.0f, 10.0f);
	CHECK(near(wall[0], 1.0f) && near(wall[1], 1.0f) && near(wall[2], 0.0f));
	const auto diagonal = cliffPlanes({1.0f, 0.0f, -1.0f}, 1.0f, 110.0f);
	CHECK(near(diagonal[1], 0.5f) && near(diagonal[0], 0.25f) && near(diagonal[2], 0.25f));
	const auto flat = cliffPlanes({0.0f, 1.0f, 0.0f}, 1.0f, 10.0f);
	CHECK(near(flat[1], 0.0f) && near(cliffPlanes({1.0f, 0.0f, 0.0f}, 1.0f, 140.0f)[1], 0.0f));
	CHECK(near(CliffMinSpan, 3.0f) && near(CliffMaxOffset, 0.6f) && near(CliffSnowOffset, 0.3f) && CliffSubdiv == 4);
}

// CL-620: a texture pack's 2048 px land atlases took 3 to 4 s of every load here. The same picture, several times faster.
namespace reliefReference {
using namespace ei;
using namespace ei::surface;
using namespace ei::surface::relief;
float unit(float v) { return std::clamp(v, 0.0f, 1.0f); }
namespace {
struct Sampler {
	const Image& image;
	int stride;  // slot side in pixels
	// Bilinear RGBA (0..1, still sRGB encoded) of mip `level` at q (level-0 pixels).
	std::array<float, 4> at(float qx, float qy, int level) const {
		const int w = std::max(1, image.width >> level), h = std::max(1, image.height >> level);
		const std::vector<uint8_t>& m = image.mips[size_t(std::min<int>(level, int(image.mips.size()) - 1))];
		const float x = qx / float(image.width) * float(w) - 0.5f, y = qy / float(image.height) * float(h) - 0.5f;
		const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
		const float fx = x - float(x0), fy = y - float(y0);
		std::array<float, 4> r{};
		for (int j = 0; j < 2; ++j)
			for (int i = 0; i < 2; ++i) {
				const int px = std::clamp(x0 + i, 0, w - 1), py = std::clamp(y0 + j, 0, h - 1);
				const float k = (i ? fx : 1.0f - fx) * (j ? fy : 1.0f - fy);
				const uint8_t* t = &m[(size_t(py) * w + px) * 4];
				for (int c = 0; c < 4; ++c) r[size_t(c)] += k * float(t[c]) / 255.0f;
			}
		return r;
	}
	static float decode(float c) { return c < 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
	static float brightness(const std::array<float, 4>& c) {
		return std::sqrt(std::max(0.2126f * decode(c[0]) + 0.7152f * decode(c[1]) + 0.0722f * decode(c[2]), 0.0f));
	}
};
}  // namespace

void referenceRows(const Image& packed, int perRow, const std::vector<int32_t>& tileTypes, std::vector<uint8_t>& out,
	int y0, int y1, bool materialHeights) {
	if (!packed.valid() || perRow <= 0) return;
	const Sampler S{packed, packed.width / perRow};
	const float stride = float(S.stride), texel = 1.0f;  // the original atlas: one source texel a pixel
	const int lod = int(std::lround(std::log2(BroadTexels * texel)));
	const float margin = std::exp2(float(lod));
	for (int py = std::max(y0, 0); py < std::min(y1, packed.height); ++py)
		for (int px = 0; px < packed.width; ++px) {
			const float qx = float(px) + 0.5f, qy = float(py) + 0.5f;
			const int sx = int(std::floor(qx / stride)), sy = int(std::floor(qy / stride));
			const float lx = float(sx) * stride + 0.5f, hx = float(sx + 1) * stride - 0.5f;
			const float ly = float(sy) * stride + 0.5f, hy = float(sy + 1) * stride - 0.5f;
			auto fine = [&](float x, float y) { return Sampler::brightness(S.at(std::clamp(x, lx, hx), std::clamp(y, ly, hy), 0)); };
			auto broad = [&](float x, float y) {
				return Sampler::brightness(S.at(std::clamp(x, lx + margin, hx - margin), std::clamp(y, ly + margin, hy - margin), lod));
			};
			auto height = [&](float x, float y) { return fine(x, y) - broad(x, y); };
			auto slopeHeight = [&](float x, float y) {
				if (materialHeights) {
					const auto texel = S.at(std::clamp(x, lx, hx), std::clamp(y, ly, hy), 0);
					if (texel[3] < 0.9f) return texel[3] / ReliefGain;
				}
				return height(x, y);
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
			const float local = height(qx, qy);
			const float cavity = unit(-local * 6.0f), crest = unit(local * 6.0f);
			rough += 0.05f * cavity * (1.0f - t.ice);
			rough -= crest * (0.10f * t.stone + 0.03f * (1.0f - t.stone - t.soft - t.grass - t.ice));
			// Bright sand grains are slightly smoother than the shaded hollows.
			const float grain = fine(qx, qy) - 0.25f * (fine(qx + texel, qy) + fine(qx - texel, qy) + fine(qx, qy + texel) + fine(qx, qy - texel));
			rough -= 0.06f * sand * unit(grain * 10.0f);
			uint8_t* o = &out[(size_t(py) * packed.width + px) * 4];
			auto unorm = [](float v) { return uint8_t(std::lround(unit(v) * 255.0f)); };
			o[0] = unorm(0.5f + slopeX / (2.0f * SlopeRange));
			o[1] = unorm(0.5f + slopeY / (2.0f * SlopeRange));
			o[2] = unorm(std::clamp(rough, 0.08f, 1.0f));
			o[3] = unorm(sand);
		}
}
}  // namespace reliefReference

EI_TEST_CASE(testSurfaceReliefSpeed, "surface relief speed") {
	ei::Image packed;
	packed.width = 512;
	packed.height = 1024;
	packed.mips.emplace_back(size_t(512) * 1024 * 4);
	uint32_t seed = 620;
	for (uint8_t& v : packed.mips[0]) {
		seed = seed * 1664525u + 1013904223u;
		v = uint8_t(seed >> 24);
	}
	ei::mmp::generateMips(packed);
	std::vector<int32_t> types(128);
	for (size_t i = 0; i < types.size(); ++i) types[i] = int32_t(i % 14);
	for (const bool heights : {false, true}) {
		std::vector<uint8_t> was(packed.mips[0].size()), now(was.size());
		const auto seconds = [](const auto& f) {
			double best = 1e9;
			for (int i = 0; i < 2; ++i) {
				const auto start = std::chrono::steady_clock::now();
				f();
				best = std::min(best, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
			}
			return best;
		};
		const double before = seconds([&] { reliefReference::referenceRows(packed, 8, types, was, 0, packed.height, heights); });
		const double after = seconds([&] { ei::surface::relief::buildRows(packed, 8, types, now, 0, packed.height, heights); });
		int worst = 0;
		size_t differ = 0;
		for (size_t i = 0; i < was.size(); ++i) {
			const int d = std::abs(int(was[i]) - int(now[i]));
			worst = std::max(worst, d);
			differ += d ? 1 : 0;
		}
		std::printf("relief: %.0f ms before, %.0f ms now; %zu of %zu bytes differ, by %d at most\n", before * 1e3, after * 1e3, differ, was.size(), worst);
		CHECK(worst <= 1 && differ < was.size() / 1000);
		CHECK(after * 2.0 < before);
	}
}

EI_TEST_CASE(testSurfaceTileMeans, "surface tile means") {
	using namespace ei::surface;
	// Two 32 px atlases of 2 x 2 tiles (16 px, a 2 px border), stacked. Each tile: its own grey inside, white border.
	ei::Image packed;
	packed.width = 32;
	packed.height = 64;
	std::vector<uint8_t> px(size_t(32) * 64 * 4, 255);
	auto inside = [&](int sx, int sy, int r, int g, int b) {
		for (int y = sy * 16 + 2; y < sy * 16 + 14; ++y)
			for (int x = sx * 16 + 2; x < sx * 16 + 14; ++x) {
				uint8_t* p = &px[(size_t(y) * 32 + x) * 4];
				p[0] = uint8_t(r); p[1] = uint8_t(g); p[2] = uint8_t(b);
			}
	};
	inside(0, 0, 0, 0, 0);        // image row 0 is the atlas's top: tile 2
	inside(1, 0, 255, 0, 0);      // tile 3
	inside(0, 1, 128, 128, 128);  // tile 0
	inside(1, 1, 0, 0, 0);        // tile 1, half of it lit below
	for (int y = 16 + 2; y < 16 + 14; ++y)
		for (int x = 16 + 2; x < 16 + 8; ++x) px[(size_t(y) * 32 + x) * 4 + 1] = 255;
	inside(0, 2, 0, 0, 255);      // the second atlas: tile 2 -> index 6
	inside(1, 3, 64, 64, 64);     // its tile 1 -> index 5
	packed.mips.push_back(px);
	const std::vector<float> m = tileMeans(packed, 2);
	CHECK(m.size() == 8 * 3);
	if (m.size() != 24) return;
	CHECK(near(m[0], 0.2158605f) && near(m[1], 0.2158605f) && near(m[2], 0.2158605f));  // sRGB 128 in linear light
	CHECK(near(m[3], 0.0f) && near(m[4], 0.5f) && near(m[5], 0.0f));                     // the mean, not a sample
	CHECK(near(m[6], 0.0f) && near(m[7], 0.0f) && near(m[8], 0.0f));                     // the white border is left out
	CHECK(near(m[9], 1.0f) && near(m[10], 0.0f) && near(m[11], 0.0f));
	CHECK(near(m[6 * 3 + 2], 1.0f) && near(m[6 * 3], 0.0f) && near(m[5 * 3], 0.0513f, 1e-3f));
	CHECK(near(m[4 * 3], 1.0f) && near(m[7 * 3 + 1], 1.0f));                            // untouched tiles are the white fill
	CHECK(tileMeans(ei::Image(), 8).empty() && tileMeans(packed, 0).empty() && tileMeans(packed, 3).empty());
}

EI_TEST_CASE(testSurfaceMaterials, "surface materials") {
	using namespace ei::surface;
	const Profile metal = equipmentProfile("METAL");
	CHECK(near(metal.highlight, 0.95f) && near(metal.roughness, 0.40f) && near(metal.metal, 0.85f));
	CHECK(near(equipmentProfile("hide").roughness, 0.73f) && near(equipmentProfile("crystal").highlight, 0.58f));
	CHECK(near(equipmentProfile("fur").highlight, 0.03f) && near(equipmentProfile("glass").roughness, 0.96f));
	CHECK(near(Skin.highlight, 0.08f) && near(Skin.roughness, 0.92f));
	CHECK(objectFamilies().size() == 140);
	CHECK(near(objectProfile("Stone03.mmp").relief, 0.70f) && near(objectProfile("columnruins01").relief, 0.70f));
	CHECK(near(objectProfile("hadoganwall00").relief, 0.45f) && near(objectProfile("hadoganhouse00").highlight, 0.18f));
	CHECK(near(objectProfile("kanianhouse00").relief, 0.30f) && near(objectProfile("torch00").metal, 0.85f));
	CHECK(near(objectProfile("jigranhouse02b").roughness, 0.86f) && near(objectProfile("jug02").highlight, 0.10f));
	CHECK(near(objectProfile("bridge00", 19).metal, 0.85f) && near(objectProfile("bridge00").relief, 0.45f));
	CHECK(near(objectProfile("goldpile00", 25).metal, 0.90f));
	CHECK(near(objectProfile("unlisted", 17).roughness, 0.76f) && near(objectProfile("unlisted", 22).highlight, 0.20f));
	CHECK(near(objectProfile("unlisted", 18).relief, 0.0f) && near(objectProfile("unlisted").roughness, 0.96f) && near(objectProfile("unlisted").relief, 0.0f));
	CHECK(hadaganChestMetal(100, 150) && hadaganChestMetal(240, 100) && hadaganChestMetal(200, 170) && hadaganChestMetal(150, 120));
	CHECK(!hadaganChestMetal(10, 10) && !hadaganChestMetal(200, 100) && !hadaganChestMetal(100, 200));
	CHECK(near(foliageProfile(1.0f).highlight, 0.13f) && near(foliageProfile(0.0f).roughness, 0.86f) && near(BarkRelief, 0.45f));
	CHECK(near(specularPower(1.0f), 10.0f) && near(specularPower(0.0f), 123.28f) && near(specularPower(0.42f), 107.1848f, 1e-3f));
	const auto tint = specularTint({0.5f, 0.01f, 1.0f}, 1.0f);
	CHECK(near(tint[0], 0.9f) && near(tint[1], 0.06f) && near(tint[2], 0.9f) && near(specularTint({0.5f, 0.5f, 0.5f}, 0.0f)[0], 0.4f));
	CHECK(near(highlightTerm(1.0f, 0.5f, 0.9f), 0.5f) && near(highlightTerm(0.5f, 1.0f, 1.0f), std::pow(0.5f, 10.0f), 1e-7f));
	CHECK(near(HighlightGain, 0.22f) && near(HighlightLightCap, 1.5f));
	CHECK(near(reliefVisibility(1.0f, 10.0f), 1.0f) && near(reliefVisibility(4.0f, 10.0f), 0.0f) && near(reliefVisibility(1.0f, 40.0f), 0.0f));
}

EI_TEST_CASE(testSurfaceWetness, "surface wetness") {
	using namespace ei::surface;
	CHECK(near(advanceWetness(0.0f, 1.0f, 1.8f), 0.1f) && near(advanceWetness(1.0f, 0.0f, 8.0f), 0.9f));
	CHECK(near(advanceWetness(0.5f, 0.5f, 1.0f), 0.5f) && near(advanceWetness(0.0f, 2.0f, 36.0f), 1.0f) && near(advanceWetness(0.2f, 1.0f, -1.0f), 0.2f));
	ei::weather::Shown s;
	s.shown = 1; s.target = 1; s.start = 0; s.fade = 20;
	CHECK(near(rainIntensity(s, 10.0f), 0.5f) && near(rainIntensity(s, 25.0f), 1.0f));
	s.target = 0;
	CHECK(near(rainIntensity(s, 5.0f), 0.8535534f));
	s.shown = 2;
	CHECK(near(rainIntensity(s, 5.0f), 0.0f));
	s.shown = 1; s.target = 1; s.fade = 0;
	CHECK(near(rainIntensity(s, 0.0f), 1.0f));
	CHECK(zoneStaysDry("CAVE") && !zoneStaysDry("day"));
	CHECK(coverCandidate("OBJECT", "house00") && !coverCandidate("OBJECT", "naflTree01") && !coverCandidate("OBJECT", "Ef01"));
	CHECK(!coverCandidate("OBJECT", "nask01") && !coverCandidate("UNIT", "house00"));
	CHECK(near(CoverMinUp, 0.25f) && near(CoverClearance, 0.45f) && near(Uncovered, -10000.0f));
	const Wet open = groundWetness(1.0f, Uncovered, 5.0f, -10000.0f, 1.0f, 0.0f, false);
	CHECK(near(open.wet, 1.0f) && near(open.darken, 0.77f) && near(open.surface.highlight, 0.65f) && near(open.surface.roughness, 0.35f));
	const Wet grass = groundWetness(1.0f, Uncovered, 5.0f, -10000.0f, -1.0f, 1.0f, false);
	CHECK(near(grass.darken, 0.92f) && near(grass.surface.highlight, 0.15f) && near(grass.surface.roughness, 0.65f));
	CHECK(near(groundWetness(1.0f, 5.40f, 5.0f, -10000.0f, 1.0f, 0.0f, false).wet, 0.0f));
	CHECK(near(groundWetness(1.0f, 5.24f, 5.0f, -10000.0f, 1.0f, 0.0f, false).wet, 0.5f));
	CHECK(near(groundWetness(1.0f, Uncovered, 5.0f, -10000.0f, 0.35f, 0.0f, false).wet, 0.5f));
	CHECK(near(groundWetness(1.0f, Uncovered, 5.0f, 5.04f, 1.0f, 0.0f, false).wet, 0.0f));
	CHECK(near(groundWetness(1.0f, Uncovered, 5.0f, -10000.0f, 1.0f, 0.0f, true).wet, 0.0f));
}

EI_TEST_CASE(testSurfacePuddles, "surface puddles") {
	using namespace ei::surface;
	CHECK(near(puddleAmount(1.0f, 1.0f, 0.0f), 1.0f) && near(puddleAmount(0.65f, 1.0f, 0.0f), 0.5f));
	CHECK(near(puddleAmount(1.0f, 0.94f, 0.0f), 0.0f) && near(puddleAmount(1.0f, 1.0f, 1.0f), 0.0f));
	auto constant = [](float c) { return [c](float, float) { return c; }; };
	CHECK(near(puddleMask(1.0f, 1.0f, 0.0f, constant(0.5f), 3.0f, 4.0f), 0.0f));
	CHECK(near(puddleMask(1.0f, 1.0f, 0.0f, constant(1.0f), 3.0f, 4.0f), 1.0f));
	CHECK(near(puddleMask(1.0f, 1.0f, 0.0f, constant(0.8f), 3.0f, 4.0f), 0.9975977f));
	CHECK(near(puddleMask(0.35f, 1.0f, 0.0f, constant(1.0f), 3.0f, 4.0f), 0.0f));
	std::vector<std::array<float, 2>> taps;
	auto recorder = [&taps](float u, float v) { taps.push_back({u, v}); return 0.5f; };
	puddleMask(1.0f, 1.0f, 0.0f, recorder, 10.0f, 20.0f);
	CHECK(taps.size() == 2 && near(taps[0][0], 0.70f) && near(taps[0][1], 0.90f) && near(taps[1][0], 1.4f) && near(taps[1][1], 2.8f));
	const auto overhead = puddleColour({0.5f, 0.5f, 0.5f}, 1.0f, {0.2f, 0.4f, 0.6f});
	CHECK(near(overhead[0], 0.3569490f) && near(overhead[2], 0.36f + ((0.37192f + (0.6f - 0.37192f) * 0.15f) - 0.36f) * 0.22f));
	const auto grazing = puddleColour({0.5f, 0.5f, 0.5f}, 0.0f, {0.2f, 0.4f, 0.6f});
	CHECK(near(grazing[0], 0.346132f) && near(grazing[1], 0.37192f + (0.4f - 0.37192f) * 0.15f));
	const Profile pool = puddleSurface({0.65f, 0.35f, 0.0f, 0.0f}, 1.0f);
	CHECK(near(pool.highlight, 0.95f) && near(pool.roughness, 0.07f) && near(puddleSurface({0.65f, 0.35f, 0, 0}, 0.5f).roughness, 0.21f));
}

EI_TEST_CASE(testSurfaceSoftGround, "surface soft ground") {
	using namespace ei::surface;
	CHECK(near(looseProfile(9).thickness, 0.20f) && near(looseProfile(9).compression, 0.30f));
	CHECK(near(looseProfile(12).thickness, 0.075f) && near(looseProfile(12).compression, 0.12f) && near(looseProfile(3).thickness, 0.0f));
	CHECK(near(TrackLife, 240.0f) && near(TrackFade, 60.0f) && TrackResolution == 512 && near(LinkTime, 8.0f) && near(LinkDistance, 2.5f));
	CHECK(near(TrailSupport, 2.6f) && SoftMaxTiles == 128 && SoftMaxSectors == 8 && SoftMaxSteps == 384 && EdgeNoiseSeed == 73129);
	CHECK(stepAllowed(9, 1.0f, 1.0f, -1e9f) && stepAllowed(12, 1.03f, 1.0f, 0.97f));
	CHECK(!stepAllowed(9, 1.05f, 1.0f, -1e9f) && !stepAllowed(9, 1.0f, 1.0f, 0.98f) && !stepAllowed(3, 1.0f, 1.0f, -1e9f));
	const ei::Vec2 e = clampStepExtent({-0.5f, 0.01f});
	CHECK(near(e.x, 0.32f) && near(e.y, 0.045f));
	CHECK(near(stepPressure({0.3f, 0.3f}), 1.0f) && near(stepPressure({0.03f, 0.03f}), 0.35f) && near(stepPressure({0.06f, 0.09f}), 0.7745967f));
	CHECK(near(trailWidth({0.1f, 0.2f}), 0.42f) && near(trailWidth({0.0f, 0.0f}), 0.18f) && near(trailWidth({0.4f, 0.4f}), 0.65f));
	CHECK(near(stampStrength(0.0f, 180.0f), 1.0f) && near(stampStrength(0.0f, 210.0f), 0.5f) && near(stampStrength(0.0f, 240.0f), 0.0f));
	CHECK(near(stampStrength(10.0f, 5.0f), 1.0f) && near(trackAgeFade(210.0f), 0.5f));
	CHECK(near(footStamp(0.0f, 1.0f).depression, 0.82f) && near(footStamp(1.3f, 1.0f).rim, 0.06f) && near(footStamp(1.3f, 1.0f).depression, 0.0f));
	CHECK(near(footStamp(0.0f, 0.5f).depression, 0.41f) && near(footStamp(1.9f, 1.0f).depression, 0.0f));
	CHECK(near(trailStamp(0.0f, 1.0f).depression, 0.64f) && near(trailStamp(1.45f, 1.0f).rim, 0.05f));
	CHECK(near(trailStamp(1.45f, 1.0f).depression, 0.64f * 0.0319789f) && near(trailStamp(2.1f, 1.0f).rim, 0.0f));
	CHECK(near(trailRoughness(1.0f, 1.0f), 0.25f));
	const TrackTexel t = applyStamp({0.5f, 0.04f, 0.0f, 1.0f}, {0.3f, 0.05f}, 210.0f);
	CHECK(near(t.r, 0.3f) && near(t.g, 0.05f) && near(t.b, 210.0f) && near(t.a, 1.0f));
	const TrackTexel kept = applyStamp({0.5f, 0.04f, 200.0f, 1.0f}, {0.3f, 0.01f}, 210.0f);
	CHECK(near(kept.r, 0.5f) && near(kept.g, 0.04f));
	CHECK(near(softHeight(0.0f, 0.06f), 0.06f) && near(softHeight(0.3f, 0.06f), -0.3f) && near(softHeight(0.175f, 0.06f), -0.145f));
	// The deepest print stays within the loose layer's depth.
	CHECK(footStamp(0.0f, 1.0f).depression * looseProfile(9).compression <= SoftDepth);
	CHECK(near(softWaterGuard(1.0f, 1.0f - 0.0625f), 0.5f) && near(SoftHardTaper, 0.6f) && near(SoftTrackTaper, 0.25f));
	CHECK(near(trackDarkening(3, 1.0f), 0.88f) && near(trackDarkening(9, 0.5f), 0.92f));
	CHECK(near(trackReliefTint(-1.0f), 0.78f) && near(trackReliefTint(1.0f), 1.06f) && near(trackReliefTint(0.1f), 1.05f));
}

EI_TEST_CASE(testSurfaceHd, "surface hd textures") {
	using namespace ei::surface;
	CHECK(atlasSourceSize(512, {{512, 512}, {1024, 1024}}) == 1024 && atlasSourceSize(512, {{1024, 512}}) == 512);
	CHECK(atlasSourceSize(512, {{1536, 1536}}) == 1536 && atlasSourceSize(512, {{768, 768}}) == 512 && atlasSourceSize(512, {{16384, 16384}}) == 512);
	CHECK(upscaleAtlases(true, 512, 512) && !upscaleAtlases(true, 1024, 512) && !upscaleAtlases(false, 512, 512));
	// CL-200: a pack's HD replacement is not upscaled again; a same-size or new one is.
	CHECK(!upscaleReplacement(1024, 256) && upscaleReplacement(256, 256) && upscaleReplacement(128, 256) && upscaleReplacement(512, 0));
	CHECK(near(lanczos2(0.0f), 1.0f) && near(lanczos2(1.0f), 0.0f) && near(lanczos2(2.0f), 0.0f) && near(lanczos2(-0.5f), 0.5731592f));
	CHECK(near(UpscaleKeepRing, 0.5f));
	ei::Image flat;
	flat.width = 2; flat.height = 2;
	flat.mips.push_back({100, 150, 200, 255, 100, 150, 200, 255, 100, 150, 200, 255, 100, 150, 200, 255});
	const ei::Image up = upscale2x(flat, true);
	CHECK(up.width == 4 && up.height == 4 && up.mips.size() == 1 && up.rgba().size() == 64);
	bool same = true;
	for (size_t i = 0; i < up.rgba().size(); i += 4) same = same && up.rgba()[i] == 100 && up.rgba()[i + 1] == 150 && up.rgba()[i + 2] == 200 && up.rgba()[i + 3] == 255;
	CHECK(same);
	ei::Image clear;
	clear.width = 1; clear.height = 1;
	clear.mips.push_back({10, 20, 30, 0});
	const ei::Image hole = upscale2x(clear, false);
	CHECK(hole.rgba()[0] == 10 && hole.rgba()[1] == 20 && hole.rgba()[2] == 30 && hole.rgba()[3] == 0);
	// A hard step keeps its flat sides; half the Lanczos ring is kept at the edge.
	ei::Image step;
	step.width = 4; step.height = 1;
	step.mips.push_back({0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255});
	const ei::Image edge = upscale2x(step, false);
	const int expected[8] = {0, 0, 0, 55, 200, 255, 255, 255};
	bool match = edge.width == 8 && edge.height == 2;
	for (int x = 0; x < 8 && match; ++x) match = edge.rgba()[size_t(x) * 4] == expected[x] && edge.rgba()[size_t(x) * 4 + 3] == 255;
	CHECK(match);
}

EI_TEST_CASE(testArtReconstruction, "sharper artwork retains painted detail and learned subpixel edges") {
	// A deliberately denoised prediction has lost a fine stitch and the weave underneath.
	ei::Image source, guide;
	source.width = 9; source.height = 5;
	guide.width = 18; guide.height = 10;
	source.mips.emplace_back(9 * 5 * 4);
	guide.mips.emplace_back(18 * 10 * 4);
	for (int y = 0; y < 5; ++y) {
		for (int x = 0; x < 9; ++x) {
			const int i = (y * 9 + x) * 4;
			const int grain = (x + y) % 2 ? -14 : 14;
			source.mips[0][i] = uint8_t(100 + grain + (x == 4 ? 60 : 0));
			source.mips[0][i + 1] = uint8_t(120 + 3 * x);
			source.mips[0][i + 2] = 50;
			source.mips[0][i + 3] = uint8_t(10 + 3 * i / 4);
			for (int j = 0; j < 2; ++j) for (int k = 0; k < 2; ++k) {
				const int at = ((2 * y + j) * 18 + 2 * x + k) * 4;
				guide.mips[0][at] = 100;
				guide.mips[0][at + 1] = uint8_t(120 + 3 * x + (k ? 3 : -3));
				guide.mips[0][at + 2] = 50;
				guide.mips[0][at + 3] = source.rgba()[i + 3];
			}
		}
	}
	auto result = guide;
	ei::surface::reconstruct2x(source, result, false);
	for (size_t i = 0; i < guide.rgba().size(); i += 4) {
		CHECK(result.rgba()[i + 1] == guide.rgba()[i + 1]); // already correct at the authored scale
		CHECK(result.rgba()[i + 2] == 50);
		CHECK(result.rgba()[i + 3] == guide.rgba()[i + 3]);
	}
	// At 2x the low-contrast weave is visible on both sides of the stitch. The edge
	// approaches the stitch gradually, without the 2x2 blocks of nearest-neighbour scaling.
	const auto red = [&](int x) { return result.rgba()[(4 * 18 + x) * 4]; };
	CHECK(red(4) - red(2) >= 26);
	CHECK(red(8) - red(6) >= 50);
	CHECK(red(6) < red(7) && red(7) < red(8));
	ei::surface::authoredMips2x(result, source);
	CHECK(result.mips.size() == 5 && result.mips[1] == source.rgba());
	ei::mmp::generateMips(source);
	CHECK(std::equal(source.mips.begin(), source.mips.end(), result.mips.begin() + 1));
	// An unrelated colour under a transparent texel cannot bleed onto a visible edge.
	source.mips[0][3] = 0;
	auto other = source;
	other.mips[0][0] = 255;
	auto a = guide, b = guide;
	ei::surface::reconstruct2x(source, a, true);
	ei::surface::reconstruct2x(other, b, true);
	CHECK(a.rgba() == b.rgba());
	ei::mmp::generateMips(source);
	ei::mmp::generateMips(other);
	ei::surface::authoredMips2x(a, source);
	ei::surface::authoredMips2x(b, other);
	CHECK(a.mips == b.mips);
	CHECK(a.mips[1][0] == 100 && a.mips[1][3] == 0);
	ei::surface::authoredMips2x(b, other, false);
	CHECK(b.mips[1] == other.rgba()); // zero terrain material height, not an alpha cutout
}

EI_TEST_CASE(testArtRock, "sharper artwork retains the pitted stone when the prediction has smoothed it away") {
	// The dark panels of altar00 have a fine stipple. In a denoised area the correction
	// must recover the contrast of adjacent flecks, even when both axes alternate.
	ei::Image stone, prediction;
	stone.width = stone.height = 16;
	prediction.width = prediction.height = 32;
	stone.mips.emplace_back(16 * 16 * 4, 255);
	prediction.mips.emplace_back(32 * 32 * 4, 255);
	for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x) {
		for (int c = 0; c < 3; ++c) {
			const int value = 96 - 12 * c;
			stone.mips[0][(y * 16 + x) * 4 + c] = uint8_t(value + ((x + y) % 2 ? 11 : -11));
			for (int dy = 0; dy < 2; ++dy) for (int dx = 0; dx < 2; ++dx)
				prediction.mips[0][((2 * y + dy) * 32 + 2 * x + dx) * 4 + c] = uint8_t(value - 1 + 2 * dx);
		}
	}
	ei::surface::reconstruct2x(stone, prediction, true);
	CHECK(prediction.rgba()[1] != prediction.rgba()[5]); // subpixel edge still present
	ei::mmp::generateMips(prediction);
	CHECK(prediction.mips[1] == stone.rgba());
}

EI_TEST_CASE(testArtWeave, "sharper artwork keeps staggered mail links when the prediction invents stripes") {
	// The links repeat every third texel and shift by one on alternate rows.
	// A sharp striped prediction has plenty of local contrast but no stagger.
	for (bool transpose : {false, true}) {
		ei::Image cloth, guide;
		cloth.width = cloth.height = 12;
		guide.width = guide.height = 24;
		cloth.mips.emplace_back(12 * 12 * 4, 255);
		guide.mips.emplace_back(24 * 24 * 4, 255);
		const int links[] = {30, 170, 241};
		const int bands[] = {20, 92, 207, 204, 172, 70};
		const auto at = [transpose](int x, int y, int width) { return 4 * (transpose ? x * width + y : y * width + x); };
		for (int y = 0; y < 12; ++y) for (int x = 0; x < 12; ++x) {
			for (int c = 0; c < 3; ++c) {
				cloth.mips[0][at(x, y, 12) + c] = uint8_t(links[(x + y % 2) % 3] - c * 6);
				for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i)
					guide.mips[0][at(x * 2 + i, y * 2 + j, 24) + c] = uint8_t(bands[(x * 2 + i) % 6] - c * 6);
			}
		}
		ei::surface::reconstruct2x(cloth, guide, true);
		ei::mmp::generateMips(guide);
		int error = 0;
		for (size_t i = 0; i < cloth.rgba().size(); ++i)
			if (i % 4 != 3) error += std::abs(int(guide.mips[1][i]) - cloth.rgba()[i]);
		CHECK(error < 12 * 12 * 3 * 10);
		CHECK(guide.mips[1][at(0, 1, 12)] > guide.mips[1][at(0, 0, 12)] + 115);
		CHECK(guide.mips[1][at(2, 0, 12)] > guide.mips[1][at(2, 1, 12)] + 180);
	}
	// All these guides have a 140-level edge in the central footprint.
	// Keep it intact for a single stroke, across a cutout, and when its
	// mean already matches. Only the continuous alternating rows warrant
	// damping that edge.
	const auto edge = [](int middle, int outer, int hole) {
		ei::Image mark, guide;
		mark.width = 1; mark.height = 5;
		guide.width = 2; guide.height = 10;
		mark.mips.emplace_back(5 * 4, 255);
		guide.mips.emplace_back(2 * 10 * 4, 255);
		for (int y = 0; y < 5; ++y) {
			const int value = y == 2 ? middle : y % 2 ? 20 : outer;
			std::fill_n(mark.mips[0].begin() + y * 4, 3, uint8_t(value));
			if (y == hole) mark.mips[0][y * 4 + 3] = 0;
			for (int i = 0; i < 4; ++i)
				std::fill_n(guide.mips[0].begin() + (y * 4 + i) * 4, 3, uint8_t(i % 2 ? 180 : 40));
		}
		ei::surface::reconstruct2x(mark, guide, false);
		return guide.rgba()[9 * 4] - guide.rgba()[8 * 4];
	};
	CHECK(edge(200, 20, -1) == 140);
	CHECK(edge(200, 200, 0) == 140);
	CHECK(edge(200, 200, 1) == 140);
	CHECK(edge(110, 110, -1) == 140);
	CHECK(edge(200, 200, -1) == 70);
}

EI_TEST_CASE(testArtTile, "sharper artwork wraps across the seam and clamps isolated borders") {
	// A repeated texture must reconstruct identically at the edge and inside a 3x3 tiling.
	for (const auto& [w, h] : {std::pair{1, 1}, {1, 3}, {5, 1}, {6, 2}, {9, 7}}) {
		auto tiled = [w, h](int copies, int scale) {
			ei::Image image;
			image.width = w * copies * scale;
			image.height = h * copies * scale;
			image.mips.emplace_back(size_t(image.width) * image.height * 4);
			for (int y = 0; y < image.height; ++y) for (int x = 0; x < image.width; ++x) {
				const size_t at = size_t(y * image.width + x) * 4;
				const int sx = (x / scale) % w, sy = (y / scale) % h;
				for (int c = 0; c < 3; ++c)
					image.mips[0][at + c] = uint8_t(36 + (sx * 37 + sy * 47 + c * 71 + x % scale + scale * 59) % 181);
				image.mips[0][at + 3] = uint8_t((sx + sy) % 4 ? 255 : 0);
			}
			return image;
		};
		auto wrap = tiled(1, 2), clamp = wrap, surrounded = tiled(3, 2);
		ei::surface::reconstruct2x(tiled(1, 1), wrap, true);
		ei::surface::reconstruct2x(tiled(1, 1), clamp, false);
		ei::surface::reconstruct2x(tiled(3, 1), surrounded, false);
		for (int y = 0; y < h * 2; ++y) {
			const auto row = wrap.rgba().begin() + y * w * 8;
			const auto middle = surrounded.rgba().begin() + ((h * 2 + y) * 3 + 1) * w * 8;
			CHECK(std::equal(row, row + w * 8, middle));
		}
		if (w > 1 && h > 1) CHECK(wrap.rgba() != clamp.rgba());
	}
}

namespace {
// upscale2x as it was per pixel (Lanczos weights per tap, the source premultiplied per tap), before the tables and
// row workers: the reference the faster form must equal byte for byte.
ei::Image upscale2xPerPixel(const ei::Image& src, bool wrap) {
	using namespace ei::surface;
	const auto clamp01 = [](float x) { return std::clamp(x, 0.0f, 1.0f); };
	ei::Image out;
	const int sw = src.width, sh = src.height;
	const std::vector<uint8_t>& in = src.rgba();
	out.width = sw * 2;
	out.height = sh * 2;
	std::vector<uint8_t> dst(size_t(out.width) * size_t(out.height) * 4);
	auto at = [&](int x, int y) {
		if (wrap) {
			x = (x % sw + sw) % sw;
			y = (y % sh + sh) % sh;
		} else {
			x = std::clamp(x, 0, sw - 1);
			y = std::clamp(y, 0, sh - 1);
		}
		return (size_t(y) * size_t(sw) + size_t(x)) * 4;
	};
	for (int oy = 0; oy < out.height; ++oy) {
		for (int ox = 0; ox < out.width; ++ox) {
			const float sx = (float(ox) + 0.5f) * 0.5f - 0.5f, sy = (float(oy) + 0.5f) * 0.5f - 0.5f;
			const int bx = int(std::floor(sx)), by = int(std::floor(sy));
			const float fx = sx - float(bx), fy = sy - float(by);
			std::array<float, 4> acc{}, mn{1e9f, 1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f, -1e9f};
			float wsum = 0.0f;
			for (int j = -1; j <= 2; ++j) {
				const float wy = lanczos2(float(j) - fy);
				for (int i = -1; i <= 2; ++i) {
					const float w = lanczos2(float(i) - fx) * wy;
					const size_t p = at(bx + i, by + j);
					std::array<float, 4> c = {in[p] / 255.0f, in[p + 1] / 255.0f, in[p + 2] / 255.0f, in[p + 3] / 255.0f};
					for (size_t k = 0; k < 3; ++k) c[k] *= c[3];
					for (size_t k = 0; k < 4; ++k) acc[k] += c[k] * w;
					wsum += w;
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
				const size_t p = at(bx + int(std::lround(fx)), by + int(std::lround(fy)));
				for (size_t k = 0; k < 3; ++k) r[k] = in[p + k] / 255.0f;
			}
			const size_t o = (size_t(oy) * size_t(out.width) + size_t(ox)) * 4;
			for (size_t k = 0; k < 4; ++k) dst[o + k] = uint8_t(std::lround(r[k] * 255.0f));
		}
	}
	out.mips.push_back(std::move(dst));
	return out;
}
}  // namespace

EI_TEST_CASE(testSurfaceUpscaleIdentity, "surface upscale2x matches its per-pixel form") {
	// The load profile's faster upscale (terrain atlases with gfx_hd_textures, object textures) must not change a
	// texel: odd sizes, transparent texels, both edge modes, and a size large enough to use the row workers.
	uint32_t seed = 0x5eed1234u;
	const auto next = [&seed] { seed = seed * 1664525u + 1013904223u; return uint8_t(seed >> 24); };
	for (const auto [w, h] : {std::pair{37, 23}, std::pair{96, 80}, std::pair{1, 3}}) {
		ei::Image src;
		src.width = w;
		src.height = h;
		std::vector<uint8_t> px(size_t(w) * h * 4);
		for (size_t i = 0; i < px.size(); ++i) px[i] = next();
		for (size_t i = 3; i < px.size(); i += 28) px[i] = 0;  // some fully transparent texels
		src.mips.push_back(px);
		for (const bool wrap : {false, true}) {
			const ei::Image fast = ei::surface::upscale2x(src, wrap), slow = upscale2xPerPixel(src, wrap);
			CHECK(fast.width == slow.width && fast.height == slow.height && fast.rgba() == slow.rgba());
			// Row bands in any order (the atlas layers' bands on the engine's workers) give the same texels.
			ei::surface::Upscaler2x bands(src, wrap);
			const int third = bands.rows() / 3;
			bands.run(2 * third, bands.rows());
			bands.run(0, third);
			bands.run(third, 2 * third);
			const ei::Image banded = bands.take();
			CHECK(banded.rgba() == slow.rgba());
		}
	}
}

EI_TEST_CASE(testSurfaceSharpUnits, "surface sharp units") {
	using namespace ei::surface;
	CHECK(near(SharpMipBias, -0.5f));
	CHECK(near(sharpWeight(0.0f), 0.0f) && near(sharpWeight(-0.25f), 0.5f) && near(sharpWeight(-0.5f), 1.0f));
	CHECK(near(sharpWeight(-2.0f), 1.0f) && near(sharpWeight(1.0f), 0.0f));
	const auto w0 = catmullRomWeights(0.0f);
	CHECK(near(w0[0], 0.0f) && near(w0[1], 1.0f) && near(w0[2], 0.0f) && near(w0[3], 0.0f));
	const auto w5 = catmullRomWeights(0.5f);
	CHECK(near(w5[0], -0.0625f) && near(w5[1], 0.5625f) && near(w5[2], 0.5625f) && near(w5[3], -0.0625f));
	const auto w3 = catmullRomWeights(0.3f);
	CHECK(near(w3[0] + w3[1] + w3[2] + w3[3], 1.0f));
}

EI_TEST_CASE(testSurfaceTravelTrail, "surface travel trails") {
	using namespace ei::surface;
	using ei::Vec2;
	auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
	auto snow = [](Vec2) { return true; };
	Walker w;
	// The first contact only remembers the walker.
	CHECK(!linkTravel(w, {10, 10}, {0.1f, 0.2f}, 0.0f, snow).valid && w.valid);
	// A step 0.6 m on links a band from the last contact: width
	// clamp(1.8 x + 0.5 y + 0.14) of the larger footprint, its pressure.
	const TrailSegment s = linkTravel(w, {10.6f, 10}, {0.12f, 0.18f}, 0.5f, snow);
	CHECK(s.valid && near(s.from.x, 10.0f) && near(s.to.x, 10.6f));
	CHECK(near(s.width, 0.12f * 1.8f + 0.2f * 0.5f + 0.14f) && near(s.pressure, stepPressure({0.12f, 0.2f})));
	// Creeping under 8 cm keeps the start; the sum then links.
	CHECK(!linkTravel(w, {10.65f, 10}, {0.1f, 0.2f}, 1.0f, snow).valid && near(w.p.x, 10.6f));
	CHECK(linkTravel(w, {10.7f, 10}, {0.1f, 0.2f}, 1.5f, snow).valid);
	// Too late (over 8 s), too far (over 2.5 m), or across rock: no band.
	CHECK(!linkTravel(w, {11.0f, 10}, {0.1f, 0.2f}, 10.0f, snow).valid);
	CHECK(!linkTravel(w, {14.0f, 10}, {0.1f, 0.2f}, 10.5f, snow).valid);
	auto rock = [](Vec2 p) { return p.x < 14.5f || p.x > 14.8f; };
	CHECK(!linkTravel(w, {15.0f, 10}, {0.1f, 0.2f}, 11.0f, rock).valid);
	// A contact off the snow forgets the walker.
	CHECK(!linkTravel(w, {14.6f, 10}, {0.1f, 0.2f}, 11.5f, rock).valid && !w.valid);
}

EI_TEST_CASE(testSurfaceRainCover, "surface rain cover") {
	using namespace ei::surface;
	using ei::Vec3;
	const int w = 8, h = 6;
	std::vector<float> heights(size_t(w) * h, Uncovered);
	auto ground = [](float x, float) { return x * 0.1f; };
	// A level roof at 3 m over cells x 1..4, y 1..3 (two triangles).
	rasterizeCover({1, 1, 3}, {5, 1, 3}, {5, 4, 3}, w, h, ground, heights);
	rasterizeCover({1, 1, 3}, {5, 4, 3}, {1, 4, 3}, w, h, ground, heights);
	CHECK(heights[size_t(2) * w + 2] == 3.0f);
	CHECK(heights[size_t(1) * w + 1] == 3.0f);
	CHECK(heights[size_t(3) * w + 4] == 3.0f);
	CHECK(heights[size_t(0) * w + 2] == Uncovered);   // centre y 0.5 outside
	CHECK(heights[size_t(2) * w + 5] == Uncovered);   // centre x 5.5 outside
	// A vertical wall (normal z 0) never covers; a sloped roof keeps the higher.
	rasterizeCover({6, 0, 0}, {6, 5, 0}, {6, 5, 5}, w, h, ground, heights);
	CHECK(heights[size_t(2) * w + 6] == Uncovered);
	rasterizeCover({1, 1, 2}, {5, 1, 4}, {5, 4, 4}, w, h, ground, heights);
	CHECK(std::fabs(heights[size_t(1) * w + 4] - 3.75f) < 1e-5f);  // 2 + (4.5 - 1) / 2
	CHECK(heights[size_t(1) * w + 1] == 3.0f);  // outside the sloped triangle
	// Within 0.45 m of the ground is not cover (a floor, a step).
	std::vector<float> low(size_t(w) * h, Uncovered);
	rasterizeCover({0, 0, 0.4f}, {8, 0, 0.4f}, {8, 6, 0.4f}, w, h, [](float, float) { return 0.0f; }, low);
	CHECK(low[size_t(1) * w + 6] == Uncovered);
	rasterizeCover({0, 0, 0.5f}, {8, 0, 0.5f}, {8, 6, 0.5f}, w, h, [](float, float) { return 0.0f; }, low);
	CHECK(low[size_t(1) * w + 6] == 0.5f);
}

EI_TEST_CASE(testSurfaceReliefMaps, "surface ground relief maps") {
	using namespace ei::surface;
	// Two 64 px atlases of 2 x 2 slots (32 px), stacked as the port packs them.
	ei::Image a;
	a.width = 64;
	a.height = 128;
	a.mips.emplace_back(size_t(64) * 128 * 4, uint8_t(255));
	auto put = [&](int x, int y, int g) {
		uint8_t* p = &a.mips[0][(size_t(y) * 64 + x) * 4];
		p[0] = p[1] = p[2] = uint8_t(g);
	};
	for (int y = 0; y < 128; ++y)
		for (int x = 0; x < 64; ++x) {
			int g = 120;
			if (x < 32 && y < 32) g = 60 + x * 4;                                   // a broad ramp (painted shading)
			if (x >= 32 && y < 32) g = (std::abs(x - 48) <= 1 && std::abs(y - 16) <= 1) ? 250 : 120;  // one bright stone
			if (x < 32 && y >= 32 && y < 64) g = 250;                              // bright slot beside a flat one
			put(x, y, g);
		}
	ei::mmp::generateMips(a);
	// Atlas 0: top row tiles 2, 3, bottom row 0, 1; atlas 1 from index 4.
	std::vector<int32_t> types(8, 1);
	types[3] = 2;  // the stone slot (top right of atlas 0)
	types[4] = 3;  // sand: atlas 1, bottom left
	const ei::Image m = relief::build(a, 2, types);
	CHECK(m.width == 64 && m.height == 128 && m.mips.size() == 1);
	auto at = [&](int x, int y, int c) { return int(m.mips[0][(size_t(y) * 64 + x) * 4 + size_t(c)]); };
	auto slope = [&](int x, int y, int c) { return (float(at(x, y, c)) / 255.0f - 0.5f) * 2.0f * relief::SlopeRange; };
	// A flat slot: no slope, the base roughness of ground 1 (0.94).
	// (0.5 encodes to 127 or 128 by the float noise of fine - broad, as on the GPU.)
	auto zero = [&](int x, int y, int c) { return std::abs(at(x, y, c) - 128) <= 1; };
	CHECK(zero(48, 80, 0) && zero(48, 80, 1) && std::abs(at(48, 80, 2) - 240) <= 1 && at(48, 80, 3) == 0);
	// The broad ramp's interior is painted light, not relief: far below the plain brightness step.
	CHECK(std::abs(slope(16, 16, 0)) < 0.03f && std::abs(slope(16, 16, 1)) < 0.01f);
	// The stone: brighter to its +x on its left, a smoother (crest) top than the stone base 0.84.
	CHECK(slope(45, 16, 0) > 0.1f && slope(51, 16, 0) < -0.1f && std::abs(slope(48, 16, 0)) < 0.02f);
	CHECK(at(48, 16, 2) < int(0.84f * 255.0f) - 10 && std::abs(at(40, 8, 2) - int(std::lround(0.84f * 255.0f))) <= 1);
	// Slots are isolated: the flat slot beside the bright one stays flat at the shared edge.
	CHECK(zero(33, 48, 0) && zero(30, 48, 0) && zero(33, 48, 1));
	// Sand: atlas 1's bottom-left tile.
	CHECK(at(16, 112, 3) == 255 && at(16, 80, 3) == 0 && std::abs(at(16, 112, 2) - int(std::lround(0.98f * 255.0f))) <= 1);
	// The land shader's response.
	CHECK(near(relief::baseRoughness(tileTraits(10)), 0.25f) && near(relief::baseRoughness(tileTraits(0)), 0.96f));
	CHECK(near(relief::mappedRoughness(0.84f, 0.74f, 1.0f), 0.64f) && near(relief::mappedRoughness(0.84f, 0.74f, 0.0f), 0.84f));
	CHECK(near(relief::mappedRoughness(0.25f, 0.0f, 1.0f), 0.05f));
	CHECK(near(relief::highlight(0.25f, 1.0f), 0.6f) && near(relief::highlight(0.9f, 1.0f), 0.0f) && near(relief::highlight(0.25f, 0.5f), 0.3f));
}

EI_TEST_CASE(testSurfaceSoftLayer, "surface soft ground layer and dense tiles") {
	using namespace ei::surface;
	CHECK(near(softProfile(9).thickness, 0.20f) && near(softProfile(12).compression, 0.12f) && near(softProfile(3).thickness, 0.008f) && softProfile(0).thickness == 0.0f);
	// A field of loose snow (9) with a rock column (2) at tile x 5 and water under x < 4 m at 0.5 m.
	const SoftLayer layer([](int tx, int ty) { return tx < 0 || ty < 0 || tx > 9 || ty > 9 ? -1 : tx == 5 ? 2 : 9; },
		[](float x, float) { return x < 4.0f ? 0.5f : -std::numeric_limits<float>::infinity(); });
	// Inside the snow, dry: the full 0.20 m lift and 0.30 compression.
	SoftProfile s = layer.surface({3.0f * 2 + 1.0f, 7.0f}, 1.0f);
	CHECK(near(s.thickness, 0.20f, 1e-4f) && near(s.compression, 0.30f, 1e-4f));
	// Tapered within 0.6 m of the rock tile (x 10..12): at its edge nothing.
	CHECK(near(layer.surface({9.999f, 7.0f}, 1.0f).thickness, 0.0f, 1e-3f) && layer.surface({9.7f, 7.0f}, 1.0f).thickness < 0.15f);
	CHECK(layer.surface({11.0f, 7.0f}, 1.0f).thickness == 0.0f);  // the rock itself
	// Over the water (0.5 m): faded out at 0.525, whole from 0.60.
	CHECK(near(layer.surface({3.0f, 7.0f}, 0.52f).thickness, 0.0f) && near(layer.surface({3.0f, 7.0f}, 0.61f).thickness, 0.20f, 1e-4f));
	// The dense mask: 1 inside, 0 at a coarse neighbour's edge and its corner.
	CHECK(layer.dense(3, 3) && !layer.dense(5, 3) && !layer.dense(-1, 0));
	CHECK(near(layer.trackMask({7.0f, 7.0f}), 1.0f) && near(layer.trackMask({9.99f, 7.0f}), 0.0f, 0.01f) && layer.trackMask({11.0f, 7.0f}) == 0.0f);
	CHECK(near(layer.trackMask({0.01f, 7.0f}), 0.0f, 0.01f));  // the map edge (off-map tiles are coarse)

	// Subdivision: a dense 2 m tile of two triangles splits 4 x 4; a coarse one stays.
	ei::MeshArrays m;
	m.positions = {{0, 0, 1}, {2, 0, 1}, {0, 2, 1}, {2, 2, 3}};
	m.normals.assign(4, {0, 0, 1});
	m.uv = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
	m.atlas.assign(4, 7);
	m.colors.assign(4, {1, 0.5f, 0.25f, 1});
	m.indices = {0, 1, 2, 1, 3, 2};
	std::vector<int32_t> tiles(4, 0);
	ei::MeshArrays d = subdivideTiles(m, tiles, 8, 4, [](int, int) { return true; });
	CHECK(d.indices.size() == 2 * 16 * 3 && d.positions.size() == 4 + 2 * (15 - 3) && tiles.size() == d.positions.size());
	CHECK(d.uv.size() == d.positions.size() && d.atlas.size() == d.positions.size() && d.colors.size() == d.positions.size() && d.atlas.back() == 7);
	float area = 0;
	for (size_t t = 0; t < d.indices.size(); t += 3) {
		const ei::Vec3 a = d.positions[d.indices[t]], b = d.positions[d.indices[t + 1]], c = d.positions[d.indices[t + 2]];
		const float z = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
		CHECK(z > 0.0f);  // the parents' winding kept
		area += z * 0.5f;
	}
	CHECK(near(area, 4.0f, 1e-3f));
	// New vertices lie on their parent's plane and carry its interpolated UV.
	for (size_t i = 4; i < d.positions.size(); ++i) {
		const ei::Vec3& p = d.positions[i];
		const bool lower = p.x + p.y <= 2.0f + 1e-4f;
		CHECK(near(p.z, lower ? 1.0f : 1.0f + (p.x + p.y - 2.0f), 1e-4f) || (!lower && near(p.z, 1.0f + (p.x + p.y - 2.0f), 1e-4f)));
		CHECK(near(d.uv[i].x, p.x * 0.5f, 1e-4f) && near(d.uv[i].y, p.y * 0.5f, 1e-4f));
	}
	std::vector<int32_t> keep(4, 0);
	const ei::MeshArrays c = subdivideTiles(m, keep, 8, 4, [](int, int) { return false; });
	CHECK(c.positions.size() == 4 && c.indices == m.indices);

	// Installed tiles: two 2 m tiles (ids 0 and 1, row width 8), each its own
	// four vertices; only tile 1 is kept and split 16 x 16 (153 lattice points).
	ei::MeshArrays two;
	two.positions = {{0, 0, 1}, {2, 0, 1}, {0, 2, 1}, {2, 2, 1}, {2, 0, 2}, {4, 0, 2}, {2, 2, 2}, {4, 2, 2}};
	two.normals.assign(8, {0, 0, 1});
	two.uv.assign(8, {0, 0});
	two.indices = {0, 1, 2, 1, 3, 2, 4, 5, 6, 5, 7, 6};
	const std::vector<int32_t> twoTiles = {0, 0, 0, 0, 1, 1, 1, 1};
	std::vector<int32_t> picked;
	const ei::MeshArrays one = extractTiles(two, twoTiles, 8, [](int tx, int) { return tx == 1; }, picked);
	CHECK(one.positions.size() == 4 && one.indices.size() == 6 && picked == std::vector<int32_t>(4, 1) && one.positions[0].z == 2.0f);
	const ei::MeshArrays fine = subdivideTiles(one, picked, 8, SoftSubdiv, [](int, int) { return true; });
	CHECK(fine.indices.size() == size_t(2 * 256 * 3) && SoftSubdiv * SoftSubdiv == 256);
	CHECK(fine.positions.size() == 4 + 2 * (153 - 3));  // 153 lattice points per parent, as GroundDenseColors keeps
	// The mask against the installed set: tile 3 installed, tile 4 (dense
	// snow) not, so its shared edge is pinned; tile 3's far edge to tile 2 too.
	const auto installed = [](int tx, int) { return tx == 3; };
	CHECK(near(layer.trackMask({7.0f, 7.0f}, installed), 1.0f) && near(layer.trackMask({7.99f, 7.0f}, installed), 0.0f, 0.01f));
	CHECK(near(layer.trackMask({6.01f, 7.0f}, installed), 0.0f, 0.01f) && layer.trackMask({9.0f, 7.0f}, installed) == 0.0f);
	CHECK(near(layer.trackMask({7.99f, 7.0f}), 1.0f));  // all dense tiles: no edge there
}

EI_TEST_CASE(testObjectRelief, "stone relief retains pits, excludes cutouts and follows the original atlas") {
	using namespace ei::surface;
	CHECK(near(objectProfile("Altar00.mmp").relief, Masonry.relief));
	CHECK(!detailFingerprint("stone03").empty() && detailFingerprint("stone03") != detailFingerprint("columnruins01"));
	CHECK(!detailFingerprint("bridge00").empty() && detailFingerprint("stone04").empty());
	ei::Image stone;
	stone.width = stone.height = 8;
	auto& pixels = stone.mips.emplace_back(8*8*4, 255);
	const int centre = 3*8+3;
	for (int c = 0; c < 3; ++c) pixels[4*centre+c] = 0;
	const ei::Image raised = objectRelief(stone, Stone);
	CHECK(raised.valid() && raised.mips.size() == 4);
	if (!raised.valid()) return;
	const auto& p = raised.rgba();
	CHECK(p[4*(centre-1)] == 251 && p[4*(centre+1)] == 5);
	CHECK(p[4*(centre-8)+1] == 251 && p[4*(centre+8)+1] == 5);
	CHECK(p[4*centre] == 128 && p[4*centre+1] == 128);
	CHECK(p[4*centre+2] == 214 && p[4*centre+3] == 0);
	pixels[4*centre+3] = 0;
	const ei::Image cutout = objectRelief(stone, Masonry);
	CHECK(cutout.valid());
	if (cutout.valid()) {
		for (size_t i = 0; i < cutout.rgba().size(); i += 4)
			CHECK(cutout.rgba()[i] == 128 && cutout.rgba()[i+1] == 128);
	}
	for (int c = 0; c < 3; ++c) pixels[c] = 0;
	const ei::Image wrap = objectRelief(stone, Stone);
	CHECK(wrap.valid() && wrap.rgba()[4*7] == 251 && wrap.rgba()[4*56+1] == 251);
	CHECK(!objectRelief(stone, Dull).valid());
	pixels.pop_back();
	CHECK(!objectRelief(stone, Stone).valid());
}
