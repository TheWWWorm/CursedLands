// The enhanced water rules (EIFormats_water.h) against the remake's constants
// (ei/terrain.gd WATER_FX_SHADER, object_water.gd, fx/water_current*.gd,
// water_caustics.gd, water_interaction*.gd).
#include "../EIFormats_water.h"
#include "ei_test.h"

#include <cmath>
#include <limits>

namespace {
constexpr float Inf = std::numeric_limits<float>::infinity();
constexpr float Pi = 3.14159265358979f;

// A 1 x 1 sector terrain with every 1 m cell's liquid ground `ground`.
ei::Terrain terrain(int ground) {
	ei::Terrain t;
	t.sectorsX = t.sectorsY = 1;
	t.heights.assign(33 * 33, 0.0f);
	t.liquidGround.assign(32 * 32, uint8_t(ground));
	t.waterMat.assign(32 * 32, 255);
	t.sectors.resize(1);
	return t;
}
// One 2 x 2 m liquid tile: its 9 vertices (rows of 3) at height z.
void tile(ei::Terrain& t, int tx, int ty, uint16_t material, float z) {
	ei::MeshArrays& w = t.sectors[0].water;
	for (int lane = 0; lane < 9; ++lane) {
		w.positions.push_back({float(tx * 2 + lane % 3), float(ty * 2 + lane / 3), z});
		w.material.push_back(material);
	}
}
ei::TerrainMaterial material(uint32_t type, float wave, float selfIllum = 0.0f) {
	ei::TerrainMaterial m;
	m.type = type;
	m.wave = wave;
	m.selfIllum = selfIllum;
	return m;
}
}  // namespace

EI_TEST_CASE(testWaterCoast, "water coastal wave fronts") {
	using namespace ei::water;
	ei::Terrain t = terrain(2);
	t.sectorsX = 2;
	t.heights.resize(65 * 33);
	t.waterMat.assign(64 * 32, 1);
	t.water.assign(64 * 32, 9.0f);
	// The outermost edge drops to zero. Most cells are another liquid.
	for (int i = 0; i < 128; ++i) {
		t.waterMat[i] = 2;
		t.water[i] = i % 64 == 0 ? 0.0f : 2.5f;
	}
	// The coast crosses the join of two sectors. Water gets deeper to
	// the south, regardless of the grade of the beach.
	for (float grade : {0.1f, 0.6f}) {
		for (int i = 0; i < 65 * 33; ++i) t.heights[i] = 2.5f + grade * (13.25f - float(i / 65));
		const Coast coast = buildCoast(t, 2);
		for (int x : {0, 31, 32, 33, 64}) {
			CHECK(near(coast.at(float(x), 13).x, -0.25f));
			CHECK(near(coast.at(float(x), 17).x, 3.75f));
			CHECK(near(coast.at(float(x), 17).y, Pi * 0.5f));
		}
	}
	// An island has opposing fronts. No offshore breakers at the map rim.
	t.heights.assign(65 * 33, 1.5f);
	t.heights[16 * 65 + 32] = 3.5f;
	const Coast island = buildCoast(t, 2);
	CHECK(std::cos(island.at(28, 16).y) < -0.99f && std::cos(island.at(36, 16).y) > 0.99f);
	CHECK(island.at(0, 16).x >= 15 && island.at(64, 16).x >= 15);
	CHECK(buildCoast(t, 0).distance.empty());
	t.heights.clear();
	CHECK(buildCoast(t, 2).distance.empty());
}

EI_TEST_CASE(testWaterSurface, "water surface") {
	using namespace ei::water;
	// Lava by the liquid tile's ground type 13; materials >= 64 are ignored.
	ei::Terrain t = terrain(2);
	t.waterMat[5] = 3; t.liquidGround[5] = 13;
	t.waterMat[6] = 1;
	t.waterMat[7] = 70; t.liquidGround[7] = 13;
	t.liquidGround[33] = 14;
	const auto lava = lavaMaterials(t);
	CHECK(lava[3] && !lava[1] && !lava[6]);
	CHECK(surface(true, 14) == Surface::Lava && surface(false, 14) == Surface::Swamp && surface(false, 2) == Surface::Water);
	CHECK(surfaceAt(t, lava, 1, 1.5f, 1.5f) == Surface::Swamp && surfaceAt(t, lava, 1, -5.0f, 0.2f) == Surface::Water);
	CHECK(surfaceAt(t, lava, 3, 1.5f, 1.5f) == Surface::Lava);
	// GitHub #237: a fire in the lava bed (cell 5 = (5, 0), level 2 m) is under it; above it, beside it
	// (cell 6, water) or outside the map it is not.
	t.water.assign(32 * 32, -Inf);
	t.water[5] = 2.0f;
	t.water[6] = 2.0f;
	CHECK(underLava(t, lava, {5.5f, 0.5f, 1.2f}) && !underLava(t, lava, {5.5f, 0.5f, 2.3f}));
	CHECK(!underLava(t, lava, {6.5f, 0.5f, 1.2f}) && !underLava(t, lava, {-1.0f, 0.5f, 1.2f}) && !underLava(t, lava, {4.5f, 0.5f, -9.0f}));
	// The shader's flags, only with gfx_water (GitHub #196: lava churned and glowed with it off).
	CHECK(surfaceFlag(Surface::Lava, false, true) == 32.0f && surfaceFlag(Surface::Swamp, false, true) == 16.0f);
	CHECK(surfaceFlag(Surface::Water, true, true) == 48.0f && surfaceFlag(Surface::Water, false, true) == 0.0f);
	CHECK(surfaceFlag(Surface::Lava, false, false) == 0.0f && surfaceFlag(Surface::Swamp, false, false) == 0.0f
		&& surfaceFlag(Surface::Water, true, false) == 0.0f);
	// E = min(1, self_illum x rgb).
	ei::TerrainMaterial m = material(2, 0, 1.5f);
	m.color = {0.5f, 1.0f, 0.2f, 1.0f};
	const Rgb e = materialE(m);
	CHECK(near(e[0], 0.75f) && near(e[1], 1.0f) && near(e[2], 0.3f));
	// GitHub #266: the vertex carries 1 + self_illum (the original lava: rgb 0.8 0 0, self_illum 1); still water 1.
	CHECK(vertexEmission(m) == 2.5f && vertexEmission(material(2, 0, 0.0f)) == 1.0f && vertexEmission(material(2, 0, -1.0f)) == 1.0f);
	// Sea and surf profiles.
	CHECK(seaMaterial("zone1", 2) && seaMaterial("zone7", 0) && seaMaterial("zone8", 4) && !seaMaterial("zone8", 5));
	CHECK(surfMaterial("zone1", 2, false) && !surfMaterial("zone1", 2, true) && surfMaterial("zone7", 0, false));
	CHECK(surfMaterial("zone8", 4, false) && !surfMaterial("zone8", 5, false) && !surfMaterial("zone8", 4, true));
	// Ripple 0.25 + 0.65 wave in 0.25..1; surf 1; empty slots 0.35.
	CHECK(near(rippleAmount(0, false), 0.25f) && near(rippleAmount(1, false), 0.9f) && near(rippleAmount(2, false), 1.0f));
	CHECK(near(rippleAmount(0, true), 1.0f) && near(DefaultRipple, 0.35f) && near(rippleAmount(-1, false), 0.25f));
	// The original bed absorption depth^2 / (15 (1 - a)).
	CHECK(near(underwaterK(1, 0.5f), 1.0f / 7.5f) && near(underwaterK(2, 0), 4.0f / 15.0f) && near(underwaterK(-1, 0), 0));
	CHECK(near(underwaterK(0.1f, 1.0f), 0.01f / 0.015f));
	// Per cell: k = depth^2 x bedAbsorption(a); the noon sun (60 degrees up,
	// Lz^2 0.75) leaves 1 - 0.75 k of the bed's light, none from k = 4/3.
	CHECK(near(1.5f * 1.5f * bedAbsorption(0.6f), underwaterK(1.5f, 0.6f)));
	CHECK(near(bedLight(underwaterK(1.0f, 0.6f), 0.75f), 1.0f - 0.75f / 6.0f));
	CHECK(near(bedLight(2.0f, 0.75f), 0.0f) && near(bedLight(0.0f, 0.75f), 1.0f));
	// CL-486: a bed 2 m under clear river water (alpha 0.6, k 0.67) at noon kept 50 % of its light under the
	// sun's factor and showed its facets through the water; Godot's ambient leaves 33 %, and none from 2.45 m.
	{
		const float noon = -0.8660254f, k = underwaterK(2.0f, 0.6f);
		CHECK(near(bedLight(k, bedSunUp2(noon, true)), 0.5f));
		CHECK(near(bedLight(k, bedSunUp2(noon, false)), 1.0f / 3.0f));
		CHECK(near(bedLight(underwaterK(2.5f, 0.6f), bedSunUp2(noon, false)), 0.0f) &&
		      near(bedLight(underwaterK(2.5f, 0.6f), bedSunUp2(-0.3f, false)), 0.0f));
		CHECK(bedLight(underwaterK(2.5f, 0.6f), bedSunUp2(-0.3f, true)) > 0.9f);  // the old rule at a low sun
	}
	// The wave specular is added in display space: on night water (base sRGB
	// 0.15) a byte 10 adds ~ 0.012 linear, ten times pow(10/255, 2.2).
	const float added = waveSpecularLinear(0.116f, 0.4f, 10.0f / 255.0f);  // srgb 0.375 x 0.4
	CHECK(added > 0.005f && added > 5.0f * std::pow(10.0f / 255.0f, 2.2f));
	CHECK(near(waveSpecularLinear(0.2f, 0.5f, 0.0f), 0.0f));
	CHECK(near(waveSpecularLinear(1.0f, 1.0f, 0.5f), 0.0f));  // already white
	// Shore fades over 0.25 m (swamp 0.55 m) of vertical depth.
	CHECK(near(verticalDepth(2, -0.5f), 1.0f) && near(verticalDepth(-1, 1), 0));
	CHECK(near(shoreFade(0.125f, false), 0.5f) && near(shoreFade(0.25f, false), 1.0f) && near(shoreFade(0.275f, true), 0.5f));
	// Fresnel 0.02 + 0.98 (1 - |cos|)^5; back faces are not grazing.
	CHECK(near(fresnel(1), 0.02f) && near(fresnel(0), 1.0f) && near(fresnel(-1), 0.02f) && near(fresnel(0.5f), 0.050625f));
	// The exact sRGB curve.
	CHECK(near(linear(0.5f), 0.214041f, 1e-5f) && near(linear(0.02f), 0.02f / 12.92f, 1e-7f) && near(linear(2.0f), 1.0f));
	// Ripple normals, tile blend.
	CHECK(near(RippleA.scale, 0.055f) && near(RippleA.drift.x, 0.010f) && near(RippleA.drift.y, 0.006f) && near(RippleA.weight, 0.6f));
	CHECK(near(RippleB.scale, 0.13f) && near(RippleB.drift.x, -0.008f) && near(RippleB.drift.y, 0.012f) && near(RippleB.weight, 0.4f));
	CHECK(near(RippleGain, 0.35f) && near(SwampRipple, 0.18f) && WaveANoise.octaves == 4 && near(WaveBNoise.frequency, 0.03f));
	CHECK(near(tileBlend(0), 0.5f) && near(tileBlend(0.5f), 0) && near(tileBlend(0.25f), 0.25f) && near(tileBlend(0.75f), 0.25f));
	CHECK(TileColourBit == 65536u && near(WaveAmplitude, 0.3f));
	CHECK(near(ei::water::clockSeconds(20.0), 1.1f));
}

EI_TEST_CASE(testWaterTileColours, "water tile colours") {
	using namespace ei::water;
	// terrain.gd WATER_TILE_COLOUR: a tile's average, no material colour; shores take the nearest liquid's.
	ei::Terrain t;
	t.sectorsX = t.sectorsY = 1;
	t.textureSize = 8;
	t.tileSize = 4;
	ei::Image packed;
	packed.width = packed.height = 8;
	packed.mips.emplace_back(size_t(8 * 8 * 4), uint8_t(255));
	// Tile 3 (column 1, row 1 from the bottom of the stored image): the top right block.
	for (int y = 0; y < 4; ++y)
		for (int x = 4; x < 8; ++x) {
			uint8_t* p = packed.mips[0].data() + (y * 8 + x) * 4;
			p[0] = 200; p[1] = (x & 1) ? 90 : 110; p[2] = 50;
		}
	ei::mmp::generateMips(packed);
	CHECK(tileColours(t, packed).width == 0);  // no liquid table
	t.waterTile.assign(16 * 16, -1);
	CHECK(tileColours(t, packed).width == 0);  // no liquid tile
	t.waterTile[5 * 16 + 5] = 3 | (1 << 14);  // the rotation does not change an average
	const TileColours tiles = tileColours(t, packed);
	CHECK(tiles.width == 16 && tiles.height == 16 && tiles.rgba.size() == 16 * 16 * 4);
	const uint8_t* own = tiles.rgba.data() + (5 * 16 + 5) * 4;
	CHECK(own[0] == 200 && own[1] == 100 && own[2] == 50 && own[3] == 255);
	const uint8_t* shore = tiles.rgba.data() + (6 * 16 + 6) * 4;
	CHECK(shore[0] == 200 && shore[1] == 100 && shore[2] == 50);
	const uint8_t* far = tiles.rgba.data() + (15 * 16 + 15) * 4;
	CHECK(far[0] == 200 && far[1] == 100 && far[2] == 50);
}

EI_TEST_CASE(testWaterTileAnim, "water animated tiles") {
	using namespace ei::water;
	// GitHub #236, game.exe 0x6c1bc0 / 0x6c3e40: animated liquid tiles step every third map tick.
	ei::Terrain t;
	t.sectorsX = t.sectorsY = 1;
	CHECK(tileAnim(t, 7).empty());  // no liquid table
	t.waterTile.assign(16 * 16, -1);
	t.tileTypes.assign(128, 0);
	t.tileTypes[8] = 14;                          // speed 5
	t.tileTypes[16 + 64] = 6;                     // speed 1000
	t.animatedTiles = {{8, 8}, {16 + 64, 32}};
	CHECK(TileAnimSpeed[6] == 1000 && TileAnimSpeed[14] == 5 && TileAnimSpeed[15] == 9);
	t.waterTile[3] = 16 + 64 | (2 << 14);         // atlas 1, place 16, turned
	t.waterTile[4] = 8;
	t.waterTile[5] = 9;                           // not animated
	TileAnim a = tileAnim(t, 7);
	CHECK(a.width == 16 && a.height == 16 && a.cells.size() == 2);
	CHECK(a.cells[0] == 3 && a.frames[0] == 32 && a.place[0] == 16 && a.speed[0] == 1000);
	CHECK(a.cells[1] == 4 && a.frames[1] == 8 && a.place[1] == 8 && a.speed[1] == 5);
	CHECK(a.frame[0] < 32 && a.frame[1] < 8);
	// Only every third tick steps; a speed-1000 tile always moves on.
	const int start = a.frame[0];
	CHECK(!stepTileAnim(a, 1) && !stepTileAnim(a, 2) && a.steps == 0);
	CHECK(stepTileAnim(a, 3) && a.frame[0] == (start + 1) % 32);
	for (int tick = 4; tick <= 3 * 40; ++tick) stepTileAnim(a, tick);
	CHECK(a.steps == 40 && a.frame[0] == (start + 40) % 32);
	// Type 14 rests on frame 0: over 2000 steps it leaves about 5 times in 1000 steps, then runs its 8 frames.
	a.frame[1] = 0;
	int rests = 0, leaves = 0;
	for (int s = 0; s < 2000; ++s) {
		const bool resting = a.frame[1] == 0;
		stepTileAnim(a, 3 * (41 + s));
		if (resting) { ++rests; leaves += a.frame[1] == 1 ? 1 : 0; }
	}
	CHECK(leaves >= 2 && leaves * 1000 <= rests * 15);  // about 5 / 1000 of the resting steps
	CHECK(rests > 1000);
	// The texels: frame and place per tile, still tiles zero.
	const std::vector<uint8_t> px = tileAnimTexels(a);
	CHECK(px.size() == 16 * 16 * 2 && px[3 * 2] == a.frame[0] && px[3 * 2 + 1] == 16 && px[5 * 2] == 0 && px[5 * 2 + 1] == 0);
}

EI_TEST_CASE(testWaterBody, "water body") {
	using namespace ei::water;
	// Swamp sediment and body.
	CHECK(near(swampSediment(0.5f, 0.5f), 0.5f) && near(swampSediment(0.2f, 0.2f), 0) && near(swampSediment(1, 1), 1));
	CHECK(near(swampRippleScale(0), 1.05f) && near(swampRippleScale(1), 1.9f));
	const Body dry = swampBody(0, 0);
	CHECK(near(dry.colour[0], linear(0.28f)) && near(dry.colour[1], linear(0.36f)) && near(dry.colour[2], linear(0.16f)) && near(dry.alpha, 0));
	const Body deep = swampBody(100, 1);
	CHECK(near(deep.colour[0], linear(0.15f)) && near(deep.colour[1], linear(0.27f)) && near(deep.colour[2], linear(0.13f)));
	CHECK(near(deep.alpha, 0.97f));
	CHECK(near(swampBody(0.275f, 0).alpha, (0.72f + 0.25f * (1.0f - std::exp(-0.495f))) * 0.5f));
	const Rgb grey = swampSky({0.5f, 0.5f, 0.5f});
	CHECK(near(grey[0], 0.5f) && near(grey[2], 0.5f));
	const Rgb blue = swampSky({0, 0, 1});
	CHECK(near(blue[0], 0.0722f * 0.72f * 0.92f) && near(blue[2], 1.0f - (1.0f - 0.0722f * 0.52f) * 0.92f));
	// Surf foam.
	CHECK(near(surfFoam(1, 1, 0.03f, 0), 0) && near(surfFoam(1, 1, 0, 1), 0));
	const float band = 1.0f - smoothstep(0.0f, 0.45f, 0.03f);
	CHECK(near(surfFoam(1, 1, 0.03f, 1), band * 0.5f));
	CHECK(near(FoamGrey, 0.85f) && near(FoamAlpha, 0.9f) && near(FoamMix, 0.7f));
	// Rain: rings repeat every 1 / 0.85 s; the crest stays 0..1; weights.
	const ei::Vec3 r0 = rainRings({3.3f, -1.7f, 0}, 0.4f, 0.1f), r1 = rainRings({3.3f, -1.7f, 0}, 0.4f + 1.0f / 0.85f, 0.1f);
	CHECK(near(r0.x, r1.x, 2e-3f) && near(r0.y, r1.y, 2e-3f) && near(r0.z, r1.z, 2e-3f) && r0.z >= 0 && r0.z <= 1);
	CHECK(near(rainWeight(1, 0, 0), 1) && near(rainWeight(1, 0.24f, 0), 0.5f) && near(rainWeight(1, 0.4f, 0), 0));
	CHECK(near(rainWeight(1, 0, 0.6f), 0) && near(rainWeight(0.001f, 0, 0), 0) && near(RainSlope, 0.28f) && near(RainCrest, 0.12f));
	// Reflection weights.
	CHECK(near(reflectionWeight(0.02f, 0.5f, 0.1f, false, 0), 0.2f) && near(reflectionWeight(0.02f, 0, 0, true, 1), 0.055f));
	CHECK(near(reflectionWeight(0.02f, 0.1f, 0.0f, false, 0), 0.08f));
	CHECK(near(sceneReflectionFloor(0.02f, 0), 0.04f) && near(sceneReflectionFloor(0.1f, 1), 0.35f) && near(sceneReflectionFloor(0.2f, 0), 0.2f));
	CHECK(near(mirrorRippleScale(1), 0.25f) && near(mirrorRippleScale(0), 1.0f));
	const auto full = reflectionOverSky({1, 1, 1}, 0.1f, {0, 0, 0, 1}, 0.3f);
	CHECK(near(full[0], 0) && near(full[3], 0.3f));
	const auto half = reflectionOverSky({1, 1, 1}, 0.1f, {0, 0, 0, 0.5f}, 0.3f);
	CHECK(near(half[0], 0.25f) && near(half[3], 0.2f));
	CHECK(near(finalReflection(0.5f, 0.2f, 0.5f, false), 0.2f) && near(finalReflection(1, 0, 1, true), 0.45f));
	// Glints: the original's 20 / 255 cap x 0.4, power 900, swamps x 0.4.
	CHECK(near(glint(1, 0, 1, false, true), 0.4f * 20.0f / 255.0f, 1e-6f) && near(glint(1, 0, 1, true, true), 0.16f * 20.0f / 255.0f, 1e-6f));
	CHECK(near(glint(1, 0, 1, false, false), 0) && near(glint(0.999f, 0.5f, 1, false, true), 0.4f * 20.0f / 255.0f * std::pow(0.999f, 900.0f) * 0.5f, 1e-6f));
	// Composition.
	const Composite c = compose(0.5f, 0.2f);
	CHECK(near(c.alpha, 0.6f) && near(c.albedoScale, 0.4f / 0.6f) && near(c.emissionScale, 1.0f / 0.6f));
	CHECK(near(compose(0, 0).emissionScale, 1000.0f));
	// Lava.
	CHECK(near(lavaHeat(0.5f, 0.5f, 0.5f), 0.5f) && near(lavaHeat(0.32f, 0.32f, 0.32f), 0) && near(lavaHeat(1, 1, 1), 1));
	const LavaShade cold = lavaShade({1, 1, 1}, 0), hot = lavaShade({1, 1, 1}, 1);
	CHECK(near(cold.albedo[0], 0.08f) && near(cold.emission[0], 0.08f) && near(cold.emission[1], 0.06f) && near(cold.emission[2], 0.044f));
	CHECK(near(hot.albedo[1], 0.25f) && near(hot.emission[0], 5.6f) && near(hot.emission[1], 3.48f) && near(hot.emission[2], 2.18f));
	// GitHub #237: the heat layers drift opposite ways (n1 x 0.4 + n2 x 0.4 + grain x 0.2 weights), so the
	// weighted drift is small next to the remake's 0.29 m/s one-way slide.
	CHECK(near(LavaChurn.x, 0.06f) && near(LavaChurn.y, 0.04f) && near(LavaN1Scale, 0.045f) && near(LavaGrainScale, 0.48f));
	CHECK(LavaN1Churn < 0 && LavaN2Churn > 0 && std::fabs(0.4f * LavaN1Churn + 0.4f * LavaN2Churn + 0.2f * LavaGrainChurn) < 0.05f);
	// The fountain basin.
	CHECK(basinWater("stst101", "POOL00") && !basinWater("stst102", "pool00") && !basinWater("stst101", "pool01"));
	CHECK(basinTriangle({0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {0.1f, 0.5f}, {0.3f, 0.9f}, {0.2f, 0.4f}));
	CHECK(!basinTriangle({0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {0.4f, 0.5f}, {0.3f, 0.9f}, {0.2f, 0.4f}));
	CHECK(!basinTriangle({0, 0, 1}, {1, 0, 1.01f}, {0, 1, 1}, {0.1f, 0.5f}, {0.3f, 0.9f}, {0.2f, 0.4f}));
	CHECK(near(PoolTint[1], 0.38f) && near(PoolRipple, 0.65f));
	// CL-174: the split keeps the vertex list; the flat lower-left triangle is water, the raised and upper ones stone.
	ei::FigMesh basin;
	basin.positions = {{0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {0, 0, 2}, {1, 1, 1}};
	basin.normals.assign(5, {0, 0, 1});
	basin.uv = {{0.1f, 0.5f}, {0.3f, 0.9f}, {0.2f, 0.4f}, {0.1f, 0.6f}, {0.8f, 0.1f}};
	basin.indices = {0, 1, 2, 0, 1, 3, 1, 4, 2};
	const BasinSplit split = splitBasin(basin);
	CHECK(split.water.indices == std::vector<uint32_t>({0, 1, 2}) && split.stone.indices == std::vector<uint32_t>({0, 1, 3, 1, 4, 2}));
	CHECK(split.water.positions.size() == 5 && split.stone.uv.size() == 5);
	basin.uv.clear();
	CHECK(splitBasin(basin).water.indices.empty() && splitBasin(basin).stone.indices.size() == 9);
}

EI_TEST_CASE(testWaterCurrent, "water current") {
	using namespace ei::water;
	CHECK(near(difference(1, 0, 4), 2) && near(difference(1, 0, Inf), 1) && near(difference(1, Inf, 3), 2) && near(difference(1, Inf, Inf), 0));
	// Velocity gain min(0.5 + 2.5 s, 4) / s from 0.015 .. 0.08 slope.
	const ei::Vec2 v = riverVelocity({0.1f, 0});
	CHECK(near(v.x, 0.75f) && near(v.y, 0));
	CHECK(near(riverVelocity({0.01f, 0}).x, 0) && near(riverVelocity({0, 2}).y, 4.0f));
	CHECK(near(riverPhase(0.45f), 0.5f) && near(riverPhase(0.9f), 0, 1e-5f) && near(riverPhase(-0.45f), 0.5f));
	// A uniform slope: downhill +x (EI) at 0.1, no bend.
	const int w = 9, h = 5;
	std::vector<float> rest(w * h), bed(w * h, -10.0f);
	std::vector<int> mat(w * h, 0);
	for (int i = 0; i < w * h; ++i) rest[i] = -0.1f * float(i % w);
	std::vector<float> out = buildCurrent(w, h, rest, mat, bed, {0.0f});
	CHECK(out.size() == size_t(w * h * 4));
	const size_t mid = size_t(2 * w + 4) * 4;
	CHECK(near(out[mid], 0.1f) && near(out[mid + 1], 0) && near(out[mid + 2], 0) && near(out[mid + 3], 1));
	// Downhill +y (EI): the remake stores -0.1 as Godot z.
	for (int i = 0; i < w * h; ++i) rest[i] = -0.1f * float(i / w);
	out = buildCurrent(w, h, rest, mat, bed, {0.0f});
	CHECK(near(out[mid], 0) && near(out[mid + 1], 0.1f));
	// Buried below the bed (more than 0.05 m): no flow; a level offset lifts it out.
	std::vector<float> high(w * h, 0.3f);
	out = buildCurrent(w, h, rest, mat, high, {0.0f});
	CHECK(near(out[mid + 3], 0));
	out = buildCurrent(w, h, rest, mat, high, {0.5f});
	CHECK(near(out[mid + 3], 1));
	CHECK(buildCurrent(w, h, rest, mat, bed, {}).size() == size_t(w * h * 4) && buildCurrent(0, 0, {}, {}, {}, {}).empty());
	// A drop into a level reach: the slope continues downstream at 0.08.
	const int rw = 12, rh = 3;
	std::vector<float> reach(rw * rh), rbed(rw * rh, -10.0f);
	std::vector<int> rmat(rw * rh, 0);
	for (int i = 0; i < rw * rh; ++i) reach[i] = -0.1f * float(std::min(i % rw, 4));
	out = buildCurrent(rw, rh, reach, rmat, rbed, {0.0f});
	const size_t level = size_t(1 * rw + 8) * 4;
	CHECK(near(out[level], 0.08f) && near(out[level + 1], 0) && near(out[level + 2], 0) && near(out[level + 3], 1));
	// On the drop: the 5 x 5 tent (-0.1 x 8 - 0.05) / 9 and bend |g4 - g0| / 4.
	const size_t slope = size_t(1 * rw + 2) * 4;
	CHECK(near(out[slope], 0.85f / 9.0f) && near(out[slope + 2], 0.0125f));
	// Sampling: bilinear in EI x / y, zero off the grid.
	std::vector<float> values(3 * 3 * 4, 0.0f);
	values[(1 * 3 + 1) * 4] = 1.0f;
	values[(1 * 3 + 1) * 4 + 2] = 0.4f;
	const ei::Vec3 s = sampleCurrent(values, 3, 3, 0.5f, 0.5f);
	CHECK(near(s.x, 0.25f) && near(s.z, 0.1f) && near(sampleCurrent(values, 3, 3, 1, 1).x, 1.0f));
	CHECK(near(sampleCurrent(values, 3, 3, 2.5f, 1).x, 0) && near(sampleCurrent(values, 3, 3, 1, -0.1f).x, 0));
	CHECK(near(sampleCurrent(values, 3, 3, 1.0f, 1.5f).x, 0.5f));
	// The admitted vertices of a terrain's liquid tiles.
	ei::Terrain t = terrain(2);
	t.prefix = "zone1";
	t.materials = {material(2, 0), material(3, 0, 1.0f), material(2, 0)};
	t.liquidGround[2] = 14;  // tile (1, 0): swamp
	tile(t, 0, 0, 0, 1.0f);
	tile(t, 1, 0, 0, 1.0f);      // swamp: conflicts, also on tile 0's shared column
	tile(t, 3, 0, 2, 1.0f);      // zone1 sea
	tile(t, 0, 1, 0, 1.0005f);   // a consistent copy of the shared row replaces its base
	tile(t, 5, 0, 1, 1.0f);      // emissive
	const CurrentGrid g = currentGrid(t, lavaMaterials(t));
	CHECK(g.width == 33 && g.height == 33 && g.conflicts == 27);
	CHECK(g.owners[0] == 0 && near(g.base[0], 1.0f) && g.owners[2] == Conflict && g.owners[4] == Conflict);
	CHECK(g.owners[2 * 33] == 0 && near(g.base[2 * 33], 1.0005f) && g.owners[4 * 33] == 0 && near(g.base[4 * 33], 1.0005f));
	CHECK(g.owners[6] == Conflict && g.owners[10] == Conflict && g.owners[20] == -1 && std::isinf(g.base[20]));
	// River detail: two cross-faded phases advected along the flow.
	RiverDetail d = riverDetail({0.1f, 0, 0}, 0.25f, false);
	CHECK(near(d.running, 1) && near(d.shift.x, 0.675f) && near(d.widening, 0) && near(d.phaseB, 0.75f) && near(d.weightB, 0.5f));
	CHECK(near(riverOffset(d, 0.25f).x, 0.16875f) && near(riverFootprint(d, 0), 1.0f));
	d = riverDetail({0, 0.1f, 0}, 0, false);
	CHECK(near(riverOffset(d, 0).x, 0) && near(riverOffset(d, 0).y, -0.3375f));
	d = riverDetail({0.1f, 0, 0.5f}, 0, false);
	CHECK(near(d.widening, 1.0f) && near(d.shift.x, 0.2f) && near(riverFootprint(d, 0), 1.5f));
	CHECK(near(riverDetail({0.1f, 0, 0}, 0, true).running, 0) && near(RiverOffsetB.x, 3.7f) && near(RiverOffsetB.y, 1.9f));
}

EI_TEST_CASE(testWaterCaustics, "water caustics") {
	using namespace ei::water;
	// The ring and drop by the material's wave.
	CHECK(causticRing(material(2, 0)) == 1 && causticRing(material(2, 2)) == 2);
	CHECK(causticRing(material(4, 0)) == 1 && causticRing(material(4, 2)) == 2 && causticRing(material(2, 1.12f)) == 2);
	CHECK(causticRing(material(2, 1.1f)) == 1);
	CHECK(near(causticDrop(material(2, 2)), 0.15f) && near(causticDrop(material(4, 2)), 0) && near(causticDrop(material(2, -2)), 0.15f));
	// Scroll and pattern coordinates.
	const auto sc = causticScroll(61);
	CHECK(near(sc[0], 0) && near(sc[1], 61.0f / 83.0f) && near(sc[2], 1.0f - 61.0f / 97.0f) && near(sc[3], 61.0f / 53.0f - 1.0f));
	const auto uv = causticUV({1, -1, 0}, {0, 0, 0, 0});
	CHECK(near(uv[0].x, 0.13f) && near(uv[0].y, 0.13f) && near(uv[1].x, 0.238f) && near(uv[1].y, 0.034f));
	// The sun's strength by hour: luminance of the clamped [sunlight] colour.
	CHECK(near(causticSun({1, 1, 1}), 1) && near(causticSun({0.5f, 0.5f, 0.5f}), 0.5f) && near(causticSun({2, 0, 0}), 0.2126f));
	ei::daylight::Lights lights;
	auto& sun = lights.sections["sunlight"];
	sun.fill({0.5f, 0.5f, 0.5f});
	sun[12] = {1, 1, 1};
	CHECK(near(causticSunAt(lights, 3.0f), 0.5f) && near(causticSunAt(lights, 12.0f), 1.0f) && near(causticSunAt(lights, 12.5f), 0.75f));
	CHECK(near(causticAmount(1, 1, 1, 0, true), 1) && near(causticAmount(1, 0.725f, 1, 0, true), 0.5f) && near(causticAmount(1, 1, 1, 50, true), 0.5f));
	CHECK(near(causticAmount(1, 1, 0.001f, 0, true), 0) && near(causticAmount(1, 1, 1, 0, false), 0) && near(causticAmount(1, 1, 1, 65, true), 0));
	CHECK(near(causticGain(0.3f, 0.2f, 1), 1.325f) && near(causticGain(1, 1, 0.5f), 1.325f) && near(CausticStrength, 0.65f));
	const CausticPattern pattern;
	CHECK(pattern.seed == 73621 && near(pattern.frequency, 0.035f) && near(pattern.rampOffsets[2], 0.13f));
	// The bed mask: one material over the whole map, a raised tile and a swamp tile.
	ei::Terrain t = terrain(2);
	t.materials = {material(2, 0)};
	for (int y = 0; y < 16; ++y)
		for (int x = 0; x < 16; ++x) tile(t, x, y, 0, 1.0f);
	t.sectors[0].water.positions[(5 * 16 + 5) * 9 + 4].z = 1.2f;
	t.liquidGround[10 * 2 * 32 + 10 * 2] = 14;
	const CausticBed bed = causticBed(t);
	CHECK(bed.width == 16 && bed.height == 16 && bed.tiles == 256 && bed.admitted == 14 * 14 - 9);
	const auto& raised = bed.texels[5 * 16 + 5];
	CHECK(near(raised[0], 1.0f) && near(raised[1], 0) && near(raised[2], 1.2f) && near(raised[3], 1));
	CHECK(near(bed.texels[4 * 16 + 6][2], 1.2f) && near(bed.texels[7 * 16 + 7][2], 1.0f) && near(bed.texels[0][3], 0));
	CHECK(near(bed.texels[11 * 16 + 11][3], 0) && near(bed.texels[12 * 16 + 12][3], 1));
	std::vector<float> levels(64, 0.0f);
	const ei::Vec2 b = bedValue(bed, 7, 7, levels, 0);
	CHECK(near(b.x, std::exp(-0.45f)) && near(b.y, 1.0f));
	levels[0] = -0.9f;
	const float shallow = smoothstep(0.04f, 0.25f, 0.1f) * std::exp(-0.045f);
	CHECK(near(bedValue(bed, 7, 7, levels, 0).x, shallow) && near(bedValue(bed, 7, 7, levels, 0).y, 0.1f));
	CHECK(near(bedValue(bed, -1, 7, levels, 0).y, -10000.0f) && near(bedValue(bed, 0, 0, levels, 0).x, 0) && near(bedValue(bed, 0, 0, levels, 0).y, -10000.0f));
	levels[0] = 0.0f;
	const ei::Vec2 at = terrainBed(bed, levels, {15, 15, 0});
	CHECK(near(at.x, std::exp(-0.45f)) && near(at.y, 1.0f) && near(terrainBed(bed, levels, {16, 15, 0}).x, std::exp(-0.45f)));
	// Half-way to the invalid border texel (0, y): half the amount.
	CHECK(near(terrainBed(bed, levels, {2, 15, 0}).x, 0.5f * std::exp(-0.45f)));
	// SetWaterLevel in the texels: a lowered material reads as the level[]
	// uniform does (shallow at -0.9, dry at -1, raised deeper), others unchanged.
	ei::Terrain two = terrain(2);
	two.materials = {material(2, 0), material(2, 0)};
	for (int y = 0; y < 16; ++y)
		for (int x = 0; x < 16; ++x) tile(two, x, y, x < 8 ? 0 : 1, 1.0f);
	const CausticBed pair = causticBed(two);
	const std::vector<float> zeros(64, 0.0f);
	for (const float offset : {-0.9f, -1.0f, 0.5f}) {
		levels.assign(64, 0.0f);
		levels[1] = offset;
		CausticBed shifted = pair;
		shifted.texels = levelledBed(pair, levels);
		for (int y = 0; y < 16; ++y)
			for (int x = 0; x < 16; ++x)
				for (const float hgt : {0.0f, 0.3f, -0.5f}) {
					const ei::Vec2 want = bedValue(pair, x, y, levels, hgt), got = bedValue(shifted, x, y, zeros, hgt);
					CHECK(near(want.x, got.x) && near(want.y, got.y));
				}
	}
	CHECK(pair.admitted > 0 && near(bedValue(pair, 12, 7, zeros, 0).x, std::exp(-0.45f)));
	levels.assign(64, 0.0f);
	levels[1] = -1.0f;
	CausticBed dry = pair;
	dry.texels = levelledBed(pair, levels);
	CHECK(near(bedValue(dry, 12, 7, zeros, 0).x, 0) && near(bedValue(dry, 3, 7, zeros, 0).x, std::exp(-0.45f)));
}

EI_TEST_CASE(testWaterContacts, "water contacts") {
	using namespace ei::water;
	Contact c = newContact({0, 0, 0}, Pi / 2, 0.5f, 3);
	CHECK(near(c.heading.x, 0) && near(c.heading.y, 1) && near(c.radius, 0.3f) && near(c.phase, 3.0f * 2.399963f - 2.0f * Pi));
	CHECK(near(newContact({}, 0, 0.05f, 0).radius, 0.06f) && near(newContact({}, 0, 5, 0).radius, 1.5f));
	// Easing in, turning towards the travel, the surface height.
	advance(c, {0.1f, 0, 0}, 0.5f, 0.1f);
	const float angle = Pi / 2 * std::exp(-0.1f / 0.22f);
	CHECK(near(c.presence, 0.1f / 0.35f) && near(c.motion, 0.1f / 0.35f) && near(c.speed, 1.0f));
	CHECK(near(c.heading.x, std::cos(angle)) && near(c.heading.y, std::sin(angle)));
	CHECK(near(c.position.x, 0.1f) && near(c.position.z, 0.5f));
	// A jump over 2 m resets the wake.
	advance(c, {5, 0, 0}, 0.5f, 0.1f);
	CHECK(near(c.presence, 0.1f / 0.35f) && near(c.motion, 0) && near(c.speed, 0));
	// Stopping fades motion over 0.7 s; the speed caps at 6 m/s.
	c.motion = 1;
	advance(c, {5, 0, 0}, 0.5f, 0.35f);
	CHECK(near(c.motion, 0.5f));
	advance(c, {6, 0, 0}, 0.5f, 0.1f);
	CHECK(near(c.speed, 6.0f));
	c.presence = 0.5f;
	CHECK(!fadeOut(c, 0.35f) && near(c.presence, 0));
	c.presence = 1;
	CHECK(fadeOut(c, 0.35f) && near(c.presence, 0.5f));
	// AUD-1e4212b: a retained contact corrected by 1 m across a 550 ms frame. Before, the stale sample became a full
	// wake at once (presence and motion 1, speed 1.82 m/s); now the history is dropped and the unit starts afresh.
	{
		Contact kept = newContact({0, 0, 0}, 0, 0.5f, 1);
		kept.presence = 1;
		float dt = 0.55f;
		CHECK(resumeAfterPause(dt) && near(dt, 0));
		Contact fresh = newContact({1, 0, 0}, 0, 0.5f, 1);
		advance(fresh, {1, 0, 0}, 0.5f, dt);
		CHECK(near(fresh.presence, 0) && near(fresh.motion, 0) && near(fresh.speed, 0));
		float stale = 0.55f;
		advance(kept, {1, 0, 0}, 0.5f, stale);
		CHECK(near(kept.motion, 1) && kept.speed > 1.8f);  // what the retained sample did
		float normal = 0.5f, control = 0.055f;
		CHECK(!resumeAfterPause(normal) && near(normal, 0.5f) && !resumeAfterPause(control) && near(control, 0.055f));
	}
	// Admission and candidate order.
	CHECK(admitContact(false, 2, 0, 2, 1) && !admitContact(true, 2, 0, 2, 1) && !admitContact(false, 14, 0, 2, 1) && !admitContact(false, 13, 0, 2, 1));
	CHECK(!admitContact(false, 2, 1.05f, 2, 1) && !admitContact(false, 2, 0, 0.95f, 1) && admitContact(false, 2, 0, 0.97f, 1));
	CHECK(near(candidateScore(100, true), 85) && near(candidateScore(100, false), 100));
	CHECK(!candidateBefore(1, 5, 1, 3) && candidateBefore(1, 3, 1, 5) && candidateBefore(0.5f, 9, 1, 1));
	CHECK(recheckRejected(0, 3, 5) && !recheckRejected(0, 3, 4) && recheckRejected(0.01f, 3, 4));
	CHECK(near(contactPhase(2), 8.0f - 2.0f * Pi) && near(contactViewFade(42.5f), 0.5f) && near(contactViewFade(20), 1));
	CHECK(MaxUnits == 16 && MaxCandidates == 32 && near(ContactDistance, 55) && near(ContactFoamMix, 0.55f));
	ei::Terrain t = terrain(2);
	t.water.assign(32 * 32, -Inf);
	t.water[10 * 32 + 10] = 1.0f;
	CHECK(nearWater(t, 10.5f, 10.5f) && nearWater(t, 11.5f, 11.5f) && !nearWater(t, 12.5f, 10.5f));
	// The body ring: foam 0.28 x breakup at its rim, the rim's slope.
	Contact body;
	body.radius = 0.5f;
	body.presence = 1;
	body.heading = {1, 0};
	std::vector<Contact> bodies{body};
	ei::Vec3 r = unitContact({0.5f, 0, 0}, 0, bodies, 0);
	CHECK(near(r.x, 0) && near(r.z, 0.28f * 0.6f));
	r = unitContact({0.6f, 0, 0}, 0, bodies, 0);
	const float rim = 0.1f, width = 0.045f;
	CHECK(near(r.x, -2.0f * rim / (width * width) * std::exp(-rim * rim / (width * width)) * 0.0045f, 1e-6f) && near(r.y, 0, 1e-6f));
	CHECK(near(unitContact({0.5f, 0, 0.31f}, 0, bodies, 0).z, 0) && near(unitContact({2.5f, 0, 0}, 0, bodies, 0).z, 0));
	// The wake: on a diverging arm 2 m behind a body at 3 m/s.
	bodies[0].motion = 1;
	bodies[0].speed = 3;
	const ei::Vec3 wp{-2, 0.5f + 2 * 0.36f, 0};
	r = unitContact(wp, 0, bodies, 0);
	const float breakup = 0.6f + 0.4f * std::sin(wp.x * 19.0f) * std::sin(-wp.y * 17.0f);
	const float wake = 0.65f + 0.35f * std::cos(20.0f);
	CHECK(near(r.z, wake * breakup * 0.14f, 1e-4f));
	// A current: a downstream streak; the height test follows the surface slope.
	bodies[0].motion = 0;
	bodies[0].speed = 0;
	const ei::Vec2 flow{0.1f, 0};
	r = unitContact({1, 0, 0}, 0, bodies, 0, &flow, 0);
	CHECK(near(r.z, 0.32f * (0.65f + 0.35f * std::cos(17.7f)), 1e-4f));
	CHECK(near(unitContact({1, 0, 0}, 0, bodies, 0).z, 0, 1e-6f));
	CHECK(near(unitContact({0.5f, 0, 0.25f}, 0, bodies, 0).z, 0.28f * 0.6f) && near(unitContact({1, 0, 0.25f}, 0, bodies, 0, &flow, 0).z, 0));
}

EI_TEST_CASE(testWaterPropagatingWaves, "water propagating waves") {
	using namespace ei::water;
	using namespace ei::water::waves;
	// The domain: type 2 water at 1 m in every cell except swamp, lava, a
	// dry cell, a too-low surface and a second material; its slope and current.
	ei::Terrain t = terrain(2);
	t.materials = {material(2, 0.5f), material(3, 0.5f), material(4, 0.5f)};
	t.water.assign(32 * 32, 1.0f);
	t.waterMat.assign(32 * 32, 0);
	t.liquidGround[5] = 14;
	t.water[6] = -Inf;
	t.water[7] = 0.02f;
	t.waterMat[8] = 2;
	t.water[32 * 10 + 11] = 1.2f;  // EI x + 1 of (10, 10): slope 0.1 in Godot x
	const auto lava = lavaMaterials(t);
	CHECK(domainCell(t, lava, nullptr, 5, 0).material < 0 && domainCell(t, lava, nullptr, 6, 0).material < 0);
	CHECK(domainCell(t, lava, nullptr, 7, 0).material < 0 && domainCell(t, lava, nullptr, 8, 0).material < 0 && domainCell(t, lava, nullptr, -1, 0).material < 0);
	const DomainCell c = domainCell(t, lava, nullptr, 10, 10);
	CHECK(c.material == 0 && near(c.height, 1.0f) && near(c.slopeX, 0.1f) && near(c.slopeZ, 0.0f) && c.flowX == 0.0f);
	std::vector<float> flow(33 * 33 * 4, 0.0f);
	for (size_t i = 0; i < 33 * 33; ++i) flow[i * 4 + 1] = 0.5f;  // downhill EI +y
	const DomainCell f = domainCell(t, lava, &flow, 3, 3);
	CHECK(near(f.flowX, 0.0f) && f.flowZ < -1.0f);

	// A synthetic lake: Godot x >= 0 water (material 0) at 0 m, dry beyond x 20,
	// another material beyond z 20.
	auto lake = [](int x, int y) {
		DomainCell d;
		const int z = -y - 1;
		if (x < 0 || x >= 20) return d;
		d.material = z >= 20 ? 1 : 0;
		return d;
	};
	Field field;
	std::vector<Source> one{{8.1f, 8.1f, 0.3f, 1.0f, 1.0f, 0.0f}};
	CHECK(!field.advance(0.0, 8.1f, 8.1f, {}, lake) && !field.valid);
	CHECK(field.advance(0.0, 8.1f, 8.1f, one, lake) && field.valid && field.originX == 32 - 64 && field.originZ == 32 - 64);
	CHECK(field.domainBuilds == 1 && field.stepsDone == 0);
	for (int i = 1; i <= 90; ++i) field.advance(i / 30.0, 8.1f, 8.1f, one, lake);
	CHECK(field.stepsDone >= 88 && field.stepsDone <= 90);
	auto cell = [&](float x, float z) { return (size_t(std::floor(z / Cell) - field.originZ) * Size + size_t(std::floor(x / Cell) - field.originX)) * 4; };
	// The body pushes the surface down and leaves its trail; the ring reaches
	// out from it and fades; dry ground, the other material and the window edge stay still.
	CHECK(field.state[cell(8.1f, 8.1f) + 2] > 0.9f && field.state[cell(8.1f, 8.1f) + 3] == 0.0f);
	// (DAMPING 0.955 a step: the ring fades within a few metres.)
	float ring = 0, far = 0;
	for (float r = 0.75f; r <= 1.5f; r += 0.25f) ring = std::max(ring, std::fabs(field.state[cell(8.1f + r, 8.1f)]));
	for (float r = 5.0f; r <= 6.0f; r += 0.25f) far = std::max(far, std::fabs(field.state[cell(8.1f + r, 8.1f)]));
	CHECK(ring > 1e-5f && far < ring * 0.05f);
	CHECK(field.state[cell(-0.5f, 8.1f)] == 0.0f && field.state[cell(8.1f, 20.5f)] == 0.0f);
	CHECK(field.state[size_t(Size * 64) * 4] == 0.0f);
	for (size_t i = 0; i < field.state.size(); ++i) CHECK(std::fabs(field.state[i]) <= 1.0f);
	// A small move keeps the window; a 5 m move shifts it, keeping the history.
	const float before = field.state[cell(8.1f, 8.1f) + 2];
	field.advance(91 / 30.0, 9.0f, 8.1f, one, lake);
	CHECK(field.originX == -32 && field.domainBuilds == 1);
	field.advance(92 / 30.0, 13.1f, 8.1f, one, lake);
	CHECK(field.originX == 52 - 64 && field.domainBuilds == 2 && field.state[cell(8.1f, 8.1f) + 2] > 0.8f * before);
	// shifted: whole cells, zero outside.
	std::vector<float> s(size_t(Size) * Size * 4, 0.0f);
	s[(5 * Size + 5) * 4] = 1.0f;
	const std::vector<float> m = shifted(s, 1, 0);
	CHECK(m[(5 * Size + 4) * 4] == 1.0f && m[(5 * Size + 5) * 4] == 0.0f && shifted(s, Size, 0)[(5 * Size + 5) * 4] == 0.0f);
	// A current carries the trail downstream.
	auto river = [](int x, int y) {
		DomainCell d;
		const int z = -y - 1;
		if (x < -10 || x >= 30 || z < -10 || z >= 30) return d;
		d.material = 0;
		d.flowX = 1.0f;
		return d;
	};
	Field flowing;
	std::vector<Source> still{{8.1f, 8.1f, 0.3f, 0.0f, 1.0f, 0.0f}};
	flowing.advance(0.0, 8.1f, 8.1f, still, river);
	for (int i = 1; i <= 30; ++i) flowing.advance(i / 30.0, 8.1f, 8.1f, still, river);
	auto at = [&](const Field& g, float x, float z) { return g.state[(size_t(std::floor(z / Cell) - g.originZ) * Size + size_t(std::floor(x / Cell) - g.originX)) * 4 + 2]; };
	CHECK(at(flowing, 8.85f, 8.1f) > 0.5f && at(flowing, 7.35f, 8.1f) < 0.05f);
	// Quiet for 25 s clears it; a pause over 0.5 s restarts it.
	Field quiet = flowing;
	quiet.advance(1.5, 0, 0, {}, river);
	CHECK(quiet.valid);
	for (int i = 1; i <= 54; ++i) quiet.advance(1.5 + i * 0.49, 0, 0, {}, river);
	CHECK(!quiet.valid);
	CHECK(flowing.advance(5.0, 8.1f, 8.1f, still, river) && flowing.valid && flowing.accumulator == 0.0f && flowing.domainBuilds == 2);
	// AUD-2f86e83: a dam raises the lake from 1.00 m to 3.30 m while the field stays in view. Before, the cached domain
	// kept 1.00 m and was built once; now the flood clears the old-level history and resamples, and a new current
	// resamples the domain while keeping the waves.
	{
		float level = 1.0f;
		auto dam = [&level](int x, int y) {
			DomainCell d;
			const int z = -y - 1;
			if (x < -10 || x >= 30 || z < -10 || z >= 30) return d;
			d.material = 0;
			d.height = level;
			return d;
		};
		Field pond;
		std::vector<float> levels(Materials, 0.0f);
		pond.follow(levels, 0);
		pond.advance(0.0, 8.1f, 8.1f, one, dam);
		for (int i = 1; i <= 30; ++i) {
			pond.follow(levels, 0);
			pond.advance(i / 30.0, 8.1f, 8.1f, one, dam);
		}
		const size_t body = (size_t(std::floor(8.1f / Cell) - pond.originZ) * Size + size_t(std::floor(8.1f / Cell) - pond.originX)) * 4;
		CHECK(pond.domainBuilds == 1 && near(pond.domain[body], 1.0f) && pond.state[body + 2] > 0.5f);
		level = 3.3f;
		levels[0] = 2.3f;
		pond.follow(levels, 0);
		CHECK(!pond.valid && pond.state.empty());
		pond.advance(31 / 30.0, 8.1f, 8.1f, one, dam);
		CHECK(pond.valid && pond.domainBuilds == 2 && near(pond.domain[body], 3.3f) && near(pond.state[body + 3], 3.3f));
		for (int i = 32; i <= 40; ++i) {
			pond.follow(levels, 0);
			pond.advance(i / 30.0, 8.1f, 8.1f, one, dam);
		}
		CHECK(pond.domainBuilds == 2);  // steady levels: no resampling
		const float trail = pond.state[body + 2];
		pond.follow(levels, 1);  // the current was rebuilt
		CHECK(pond.valid);
		pond.advance(41 / 30.0, 8.1f, 8.1f, one, dam);
		CHECK(pond.domainBuilds == 3 && pond.state[body + 2] > 0.8f * trail);
	}
	CHECK(solve(s, std::vector<float>(3), {}, 0, 0, 1, 0).empty() && solve(s, s, {}, 0, 0, MaxSteps + 1, 0).empty());
	// The shader's fades.
	CHECK(near(levelMatch(1.0f, 1.2f), 1.0f) && near(levelMatch(1.0f, 1.8f), 0.0f) && near(footprintFade(0.2f), 1.0f) && near(footprintFade(1.0f), 0.0f));
}

// SetWaterLevel's geometry and cells (terrain.gd set_water_offset, water_cells).
EI_TEST_CASE(testWaterByMaterial, "water level by material") {
	ei::Terrain t = terrain(1);
	tile(t, 0, 0, 5, 2.0f);  // material 5 at 2 m
	tile(t, 1, 0, 3, 1.0f);  // material 3 at 1 m
	tile(t, 2, 0, 5, 2.0f);
	ei::MeshArrays& w = t.sectors[0].water;
	for (uint32_t base : {0u, 9u, 18u})
		for (uint32_t k : {0u, 1u, 4u})
			w.indices.push_back(base + k);
	const auto parts = ei::water::byMaterial(w);
	CHECK(parts.size() == 2 && parts[0].first == 3 && parts[1].first == 5);
	CHECK(parts[0].second.indices.size() == 3 && parts[0].second.positions.size() == 3);
	CHECK(parts[1].second.indices.size() == 6 && parts[1].second.positions.size() == 6 && parts[1].second.material.size() == 6);
	CHECK(near(parts[1].second.positions[3].x, 4.0f) && parts[1].second.indices[3] == 3);  // remapped into the part
	// Cells: material 5 on two cells, 3 on one; the level moves from the base.
	t.water.assign(32 * 32, -1e9f);
	t.waterMat[0] = 5;
	t.waterMat[1] = 3;
	t.waterMat[40] = 5;
	t.water[0] = t.water[40] = 2.0f;
	t.water[1] = 1.0f;
	const std::vector<int> cells = ei::water::levelCells(t, 5);
	CHECK((cells == std::vector<int>{0, 40}));
	const std::vector<float> base = t.water;
	ei::water::applyLevel(t, base, cells, -2.3f);
	CHECK(near(t.water[0], -0.3f) && near(t.water[40], -0.3f) && near(t.water[1], 1.0f));
	ei::water::applyLevel(t, base, cells, 0.0f);
	CHECK(near(t.water[0], 2.0f));
	CHECK(ei::water::levelCells(t, 7).empty());
}

EI_TEST_CASE(testWaveStampStaysInItsPool, "water wave stamps stay in their own pool") {
	using namespace ei::water::waves;
	// AUD-bc1ed09: two pools of one material and height, a dry column between them (x 41), and a pool 3 m higher of
	// another material beyond z 70. A 1 m stamp at the edge of the first pool wrote into the others before.
	std::vector<float> domain(size_t(Size) * Size * 4, 0.0f);
	const auto wet = [&](int x, int y, float height, float material) {
		const size_t at = (size_t(y) * Size + x) * 4;
		domain[at] = height;
		domain[at + 3] = material;
	};
	for (int y = 10; y < 70; ++y)
		for (int x = 10; x < 70; ++x)
			if (x != 41) wet(x, y, 0.0f, 1.0f);
	for (int y = 70; y < 90; ++y)
		for (int x = 10; x < 70; ++x) wet(x, y, 3.0f, 2.0f);
	const std::vector<float> still(size_t(Size) * Size * 4, 0.0f);
	// The source at cell (39.5, 40), 1 m (4 cells) round: cells 42 and 43 of the next pool lie in its disc.
	const std::vector<Source> one{{(39.5f + 0.5f) * Cell, (40.0f + 0.5f) * Cell, 1.0f, 1.0f, 1.0f, 0.0f}};
	const std::vector<float> s = solve(still, domain, one, 0.0f, 0.0f, 1, 0.0);
	CHECK(s.size() == still.size());
	if (s.size() != still.size()) return;
	const auto at = [&](int x, int y, int k) { return s[(size_t(y) * Size + x) * 4 + k]; };
	CHECK(at(39, 40, 0) < 0.0f && at(39, 40, 2) > 0.0f);  // its own pool is pushed and trails
	CHECK(at(41, 40, 0) == 0.0f && at(41, 40, 2) == 0.0f);  // the dry gap
	CHECK(at(42, 40, 0) == 0.0f && at(42, 40, 2) == 0.0f && at(43, 40, 2) == 0.0f);  // the next pool (before: stamped)
	// A source at the ledge between the low pool and the high one: only the low pool's side.
	const std::vector<Source> ledge{{(30.0f + 0.5f) * Cell, (69.0f + 0.5f) * Cell, 1.0f, 1.0f, 1.0f, 0.0f}};
	const std::vector<float> l = solve(still, domain, ledge, 0.0f, 0.0f, 1, 0.0);
	CHECK(l.size() == still.size() && l[(size_t(69) * Size + 30) * 4 + 2] > 0.0f && l[(size_t(71) * Size + 30) * 4 + 2] == 0.0f);
}
