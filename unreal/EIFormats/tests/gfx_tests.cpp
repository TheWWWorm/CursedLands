// The graphics-option rules (EIFormats_gfx.h) against the remake's constants.
#include "../EIFormats_gfx.h"
#include "ei_test.h"

#include <algorithm>
#include <cmath>
#include <iterator>

EI_TEST_CASE(testGfxRules, "gfx rules") {
	using namespace ei::gfx;
	// Far view: 90 m day fog stretched to 126..260 m, in a cave too (gfx.gd fog_range, AUD-78eb969); the plain
	// option keeps 100 m.
	const FogRange far = fogRange(90.0f, true, false);
	CHECK(near(far.start, 126.0f) && near(far.end, 260.0f));
	const FogRange cave = fogRange(90.0f, true, true);
	CHECK(near(cave.start, 126.0f) && near(cave.end, 260.0f));
	CHECK(near(fogRange(90.0f, false, true).end, 100.0f));
	CHECK(near(fogRange(50.0f, false, false).end, 100.0f));
	// The mist: thin under white noon sun, thicker at a warm dusk and at night, caves thicker.
	CHECK(near(mistDensity(1.0f, 1.0f, 1.0f, false), 0.0005f, 1e-7f));
	CHECK(near(mistDensity(1.0f, 0.6f, 0.3f, false), 0.0005f + 0.0015f + 0.0007f * (1.0f - sunDay(1.0f, 0.6f, 0.3f)), 1e-7f));
	CHECK(near(mistDensity(0.2f, 0.25f, 0.4f, false), 0.0012f, 1e-7f));
	CHECK(near(mistDensity(1.0f, 1.0f, 1.0f, true), 0.002f, 1e-7f));
	const std::array<float, 3> albedo = mistAlbedo({0.1f, 0.2f, 0.6f});
	CHECK(near(albedo[0], 0.55f, 1e-6f) && near(albedo[1], 0.6f, 1e-6f) && near(albedo[2], 0.8f, 1e-6f));
	CHECK(near(sunDay(0.64f, 0.64f, 0.64f), 0.5f));
	// The lens: full at 25 degrees and below, none from 50, smooth half-way.
	CHECK(near(dofPitchFactor(10.0f), 1.0f) && near(dofPitchFactor(50.0f), 0.0f) && near(dofPitchFactor(37.5f), 0.5f));
	// Contact blobs: at least 0.9 m across, 2.6 x the figure radius, the radial ramp.
	CHECK(near(contactSize(0.2f), 0.9f) && near(contactSize(0.5f), 1.3f));
	CHECK(near(contactFalloff(0.0f), 1.0f) && near(contactFalloff(0.45f), 0.55f) && near(contactFalloff(1.0f), 0.0f));
	CHECK(near(contactFalloff(0.725f), 0.275f));
}

EI_TEST_CASE(testGfxArena, "gfx arena sun, curve and light") {
	using namespace ei::gfx;
	// arena_pve_field.gd rotation (-52, -35, 0): basis.z, Godot z as -y, up last.
	const std::array<float, 3> to = arenaToSun();
	CHECK(near(to[0], -0.35314f));
	CHECK(near(to[1], -0.50433f));
	CHECK(near(to[2], 0.78801f));
	// tonemap_filmic at white 1.
	CHECK(near(arenaFilmic(0.0f), 0.0f));
	CHECK(near(arenaFilmic(1.0f), 1.0f));
	CHECK(near(arenaFilmic(0.36f), 0.5527f, 0.002f));
	// Level snow lin(d), shadow lin(d x 0.575), a turned face lin(ambient).
	const ArenaLight l = arenaLight({0.88f, 0.94f, 1.0f}, {0.60f, 0.64f, 0.70f}, to[2]);
	CHECK(near(l.skyDisplay[0], 0.88f * to[2] * 0.575f));
	const auto lin = [](float v) { return std::pow((v + 0.055f) / 1.055f, 2.4f); };
	CHECK(near(lin(l.skyDisplay[0]) + l.sun[0] * to[2], lin(0.88f * to[2]), 0.001f));
	CHECK(near(lin(l.skyDisplay[0]) + l.fill[0], lin(0.60f), 0.001f));
}

EI_TEST_CASE(testGfxMapLightOver, "gfx map light over the day") {
	using namespace ei::gfx;
	// Noon: a white lamp over ground at 0.8 adds 1 - lin(0.8) in every channel; no day leaves it whole.
	const auto noon = mapLightOver({1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.5f, 0.5f, 0.5f}, 0.8f);
	CHECK(near(noon[0], 0.3968f, 1e-3f));
	CHECK(near(noon[2], 0.3968f, 1e-3f));
	CHECK(near(mapLightOver({1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, 0.0f)[1], 1.0f));
	// Channel by channel: the hero's yellow light shows no blue above a day of 0.8.
	const auto warm = mapLightOver({HeroLightR, HeroLightG, HeroLightB}, {1.0f, 1.0f, 1.0f}, {0.5f, 0.5f, 0.5f}, 0.8f);
	CHECK(near(warm[0], warm[1], 1e-6f));
	CHECK(warm[1] > 0.0f);
	CHECK(warm[2] == 0.0f);
	// GitHub #280: the CD 1.06 registry's hero light, 216, 216, 116, radius 5.
	CHECK(near(HeroLightR * 255.0f, 216.0f, 1e-3f) && near(HeroLightB * 255.0f, 116.0f, 1e-3f) && HeroLightRadius == 5.0f);
	// Its reach on land: a lamp's whole radius in the dark, 10 sqrt(1 - 0.8) at a noon of 0.8, none below the day.
	CHECK(near(mapLightReach({1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, 0.0f, 10.0f, 0.0f), 10.0f, 1e-4f));
	CHECK(near(mapLightReach({1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.5f, 0.5f, 0.5f}, 0.8f, 10.0f, 0.0f), 4.4721f, 1e-3f));
	CHECK(mapLightReach({0.5f, 0.5f, 0.5f}, {1.0f, 1.0f, 1.0f}, {0.5f, 0.5f, 0.5f}, 0.8f, 10.0f, 0.0f) == 0.0f);
	// On figures, under a light 2 m up, the slant ends it sooner.
	const float noonFigure = mapLightReach({1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.5f, 0.5f, 0.5f}, 0.8f, 10.0f, 2.0f);
	CHECK(noonFigure > 1.0f && noonFigure < 2.0f);
	// The four that reach nearest: a far light with a long range beats a near one with a short range.
	const auto chosen = passLights({{{20.0f, 0.0f, 0.0f}, 1.0f}, {{30.0f, 0.0f, 0.0f}, 30.0f}, {{5.0f, 0.0f, 0.0f}, 10.0f}, {{9.0f, 0.0f, 0.0f}, 1.0f}, {{40.0f, 0.0f, 0.0f}, 1.0f}}, {0.0f, 0.0f, 0.0f});
	CHECK(chosen.size() == 4);
	CHECK(chosen[0] == 2 && chosen[1] == 1 && chosen[2] == 3 && chosen[3] == 0);
	// All in reach: the nearest, so that the hero's own light is among them on a map full of lamps.
	const auto near4 = passLights({{{9.0f, 0.0f, 0.0f}, 20.0f}, {{8.0f, 0.0f, 0.0f}, 20.0f}, {{7.0f, 0.0f, 0.0f}, 20.0f}, {{6.0f, 0.0f, 0.0f}, 20.0f}, {{1.0f, 0.0f, 0.0f}, 10.0f}}, {0.0f, 0.0f, 0.0f});
	CHECK(near4[0] == 4);
	// A light below the day adds nothing.
	CHECK(mapLightOver({0.5f, 0.5f, 0.5f}, {1.0f, 1.0f, 1.0f}, {0.5f, 0.5f, 0.5f}, 0.8f)[0] == 0.0f);
}

EI_TEST_CASE(testGfxLandSun, "gfx land sun visibility") {
	using namespace ei::gfx;
	// A wall at x 10, 20 m high, on flat land, 5 x 21 m wide across y; sun from +x at 45 degrees.
	const int W = 41, H = 21;
	std::vector<float> land(size_t(W) * H, 0.0f);
	for (int y = 0; y < H; ++y)
		for (int x = 10; x < 15; ++x) land[size_t(y) * W + x] = 20.0f;
	std::vector<float> seen(land.size(), -1.0f);
	landSunVisibility(land.data(), W, H, 20.0f, {0.7071f, 0.0f, 0.7071f}, seen.data(), 0, H);
	CHECK(near(seen[size_t(10) * W + 30], 1.0f));  // on the sun side
	CHECK(near(seen[size_t(10) * W + 5], 0.0f));   // behind the wall, within its 20 m shadow
	CHECK(near(seen[size_t(10) * W + 12], 1.0f));  // on top
	CHECK(seen[0] >= 0.0f && seen.back() >= 0.0f);  // every row written
	// Only the rows asked for.
	std::vector<float> rows(land.size(), -1.0f);
	landSunVisibility(land.data(), W, H, 20.0f, {0.7071f, 0.0f, 0.7071f}, rows.data(), 3, 5);
	CHECK(rows[size_t(2) * W + 5] == -1.0f && rows[size_t(5) * W + 5] == -1.0f && rows[size_t(3) * W + 5] >= 0.0f);
	// The sun's disc softens the edge: seven taps of 1/4 and 1/8 give in-between values at a far edge.
	std::vector<float> far(size_t(801) * 3, 0.0f);
	for (int y = 0; y < 3; ++y)
		for (int x = 700; x < 760; ++x) far[size_t(y) * 801 + x] = 300.0f;
	std::vector<float> soft(far.size(), -1.0f);
	landSunVisibility(far.data(), 801, 3, 300.0f, {0.7071f, 0.0f, 0.7071f}, soft.data(), 1, 2);
	bool between = false;
	for (int x = 0; x < 801; ++x) between = between || (soft[size_t(801) + x] > 0.05f && soft[size_t(801) + x] < 0.95f);
	CHECK(between);
	// NoiseTexture2D normalize: the height spans the whole range, not the middle of it.
	const ei::Image foam = normalizedNoiseMap(64, noiseCells(64, 0.03f), 4, 5u);
	int low = 255, high = 0;
	for (size_t i = 3; i < foam.mips[0].size(); i += 4) {
		low = std::min(low, int(foam.mips[0][i]));
		high = std::max(high, int(foam.mips[0][i]));
	}
	CHECK(low == 0 && high == 255);
}

EI_TEST_CASE(testGfxTracedRelief, "gfx traced cliff relief") {
	using namespace ei::gfx;
	// A wall at n.L 0.6 to the sun with a ridge that would take 0.5 of it: the ridge keeps the swing's share of 0.6.
	CHECK(near(tracedReliefLimit(0.6f, 0.5f) * 0.5f, TracedReliefSwing * 0.6f));
	CHECK(near(tracedReliefLimit(0.6f, 0.5f, 0.35f), 0.42f));
	// A ridge that turns less than its share stays whole.
	CHECK(near(tracedReliefLimit(0.8f, 0.1f), 1.0f) && near(tracedReliefLimit(0.5f, 0.0f), 1.0f));
	// Towards the terminator the ridges fade with the sun, and the unlit side has none: nothing there can turn into it.
	CHECK(tracedReliefLimit(0.1f, 0.5f) < tracedReliefLimit(0.4f, 0.5f));
	CHECK(near(tracedReliefLimit(0.0f, 0.5f), 0.0f) && near(tracedReliefLimit(-0.3f, 0.5f), 0.0f));
	// The lit value never leaves base x (1 +- swing), whatever the ridge.
	for (float base : {0.05f, 0.3f, 0.9f})
		for (float turn : {0.01f, 0.2f, 0.6f}) {
			const float change = tracedReliefLimit(base, turn) * turn;
			CHECK(change <= TracedReliefSwing * base + 1e-5f);
		}
	// A swing of 0 is the remake's untouched relief for the clamped light (the shader skips the limit there).
	CHECK(TracedReliefSwing > 0.0f && TracedReliefSwing < 0.8f && TracedReliefGround > 0.0f && TracedReliefGround < 1.0f);
}

EI_TEST_CASE(testGfxSampledDirectTemporal, "gfx sampled direct temporal reuse") {
	// RTXDI's temporal reuse loses light beside shadows (EIFormats_gfx.h): off, whatever the preset.
	CHECK(ei::gfx::SampledDirectTemporal == 0);
}

EI_TEST_CASE(testGfxTracedHighlight, "gfx traced highlight") {
	using namespace ei::gfx;
	// scene_raytrace_shader.gd: reflected *= 1.0 + 0.35 * unit_highlight for a unit drawn in white, path traced.
	CHECK(near(tracedLight(true, 3), 1.35f) && near(tracedLight(true, 2), 1.35f));
	// Unlit, or under the raster light, Lumen or ReSTIR GI (the white emission there): no change.
	for (int mode : {-1, 0, 1, 2, 3}) CHECK(near(tracedLight(false, mode), 1.0f));
	CHECK(near(tracedLight(true, 0), 1.0f) && near(tracedLight(true, 1), 1.0f) && near(tracedLight(true, -1), 1.0f));
}

EI_TEST_CASE(testGfxPathSky, "gfx path traced sky") {
	using namespace ei::gfx;
	// fx/path_trace_sky.gd palette: noon of lightsingos (sun 255, ambient 111 121 151, sky 46 132 217).
	const PathSky noon = pathSky({1.0f, 1.0f, 1.0f}, {111.0f / 255.0f, 121.0f / 255.0f, 151.0f / 255.0f}, {46.0f / 255.0f, 132.0f / 255.0f, 217.0f / 255.0f});
	const float base = 0.15896f;  // decoded 111
	CHECK(near(noon.horizon[0], base * 0.45f, 1e-3f) && near(noon.ground[0], base * 0.06f, 1e-3f));
	CHECK(near(noon.zenith[0], base * (1.0f - 0.4f * 0.35f) * 0.7f, 1e-3f));  // tint clamped at 0.6
	CHECK(near(noon.fill[0], (noon.horizon[0] + 2.0f * noon.zenith[0]) / 3.0f));
	CHECK(near(noon.sun[1], 1.0f));
	CHECK(noon.fill[0] < base * 0.6f && noon.fill[2] > noon.fill[0]);  // not the whole floor, bluish
	// Decoded [sunlight], not the undecoded file value: dusk green 202 is 0.59, not 0.79.
	const PathSky dusk = pathSky({1.0f, 202.0f / 255.0f, 136.0f / 255.0f}, {108.0f / 255.0f, 115.0f / 255.0f, 138.0f / 255.0f}, {210.0f / 255.0f, 154.0f / 255.0f, 101.0f / 255.0f});
	CHECK(near(dusk.sun[1], 0.5906f, 1e-3f) && dusk.fill[0] > dusk.fill[1] * 0.9f);
	// Night: a dark sun, day 0: the sky keeps its zenith and a little more ground.
	const PathSky night = pathSky({63.0f / 255.0f, 93.0f / 255.0f, 157.0f / 255.0f}, {54.0f / 255.0f, 83.0f / 255.0f, 147.0f / 255.0f}, {0.0f, 0.0f, 118.0f / 255.0f});
	CHECK(near(night.ground[2] / night.zenith[2], 0.12f, 1e-3f) && near(night.horizon[2] / night.zenith[2], 0.65f, 1e-3f));
	// A black sky stays neutral.
	const PathSky black = pathSky({1.0f, 1.0f, 1.0f}, {0.5f, 0.5f, 0.5f}, {0.0f, 0.0f, 0.0f});
	CHECK(near(black.zenith[0], black.zenith[2]));
}

EI_TEST_CASE(testGfxAgxCurve, "gfx agx curve") {
	using namespace ei::gfx;
	// renderer allenwp_curve at tonemap_agx_contrast 1.15, white 16.29: mid grey stays, no toe crush, a long shoulder.
	CHECK(near(agxCurve(0.18f), 0.18f, 1e-4f) && near(agxCurve(0.0f), 0.0f));
	CHECK(near(agxCurve(0.05f), 0.0478f, 1e-3f));
	CHECK(near(agxCurve(0.5f), 0.4f, 0.01f) && near(agxCurve(1.0f), 0.58f, 0.01f));
	CHECK(agxCurve(16.29f) > 0.9f && agxCurve(100.0f) <= 1.0f);
	CHECK(near(AgXExposure, 1.2f));
}

EI_TEST_CASE(testGfxSunLight, "gfx sun light") {
	using namespace ei::gfx;
	// gipat at noon: sun 255, ambient 129 135 125. Facing the sun, sun + sky is texture x 1.
	const std::array<float, 3> noonAmbient{129.0f / 255.0f, 135.0f / 255.0f, 125.0f / 255.0f};
	const std::array<float, 3> noon = sunLight({1.0f, 1.0f, 1.0f}, noonAmbient);
	CHECK(near(noon[0], 1.0f - 0.2195f, 1e-3f) && near(noon[1], 1.0f - 0.2423f, 1e-3f) && near(noon[2], 1.0f - 0.2051f, 1e-3f));
	// 19:00: sun 255 202 136, ambient 135 117 94: the file's sun as a multiplier, less the decoded sky.
	const std::array<float, 3> dusk = sunLight({1.0f, 202.0f / 255.0f, 136.0f / 255.0f}, {135.0f / 255.0f, 117.0f / 255.0f, 94.0f / 255.0f});
	CHECK(near(dusk[0], 1.0f - 0.2423f, 1e-3f) && near(dusk[1], 202.0f / 255.0f - 0.1779f, 1e-3f) && near(dusk[2], 136.0f / 255.0f - 0.1119f, 1e-3f));
	// The moon (63 93 157 over 54 83 147) keeps its light; it does not vanish into the sky's.
	const std::array<float, 3> moon = sunLight({63.0f / 255.0f, 93.0f / 255.0f, 157.0f / 255.0f}, {54.0f / 255.0f, 83.0f / 255.0f, 147.0f / 255.0f});
	CHECK(moon[0] > 0.2f && moon[1] > 0.25f && moon[2] > 0.3f);
	// A sun below its decoded ambient adds nothing, and never goes negative.
	const std::array<float, 3> none = sunLight({0.1f, 0.1f, 0.1f}, {0.9f, 0.9f, 0.9f});
	CHECK(none[0] == 0.0f && none[1] == 0.0f && none[2] == 0.0f);
	CHECK(sunLight({2.0f, -1.0f, 0.0f}, {0.0f, 0.0f, 0.0f})[1] == 0.0f);
}

EI_TEST_CASE(testGfxClouds, "gfx clouds") {
	using namespace ei::gfx;
	CHECK(near(cloudCoverage("Gipat", 0.0f, 0.0f), 0.62f) && near(cloudCoverage("INGOS", 0.0f, 0.0f), 0.55f));
	CHECK(near(cloudCoverage("suslanger", 0.0f, 0.0f), 0.45f) && near(cloudCoverage("gipat", 1.0f, 0.0f), 0.88f));
	CHECK(near(cloudCoverage("gipat", 0.0f, 0.5f), 0.75f));
	CHECK(near(cloudDaylight(12.0f), 1.0f) && near(cloudDaylight(2.0f), 0.0f) && near(cloudDaylight(5.0f), 0.5f) && near(cloudDaylight(-5.0f), 0.5f));
	CHECK(near(cloudStormWeight(1.0f), 0.5f) && near(cloudStormWeight(0.0f), 0.0f));
	CHECK(near(cloudShadowOnSurface(0.0f), 1.0f) && near(cloudShadowOnSurface(1.0f), 0.55f));
	CHECK(near(cloudStorm(0.0f, 1.0f), 0.8f) && near(cloudSpeed(0.4f, 0.0f), 12.4f) && near(cloudSpeed(1.0f, 1.0f), 26.0f));
}

EI_TEST_CASE(testGfxParticles, "gfx particles") {
	using namespace ei::gfx;
	CHECK(litParticle(0x200f) && litParticle(0x2013) && !litParticle(0x2001));
	CHECK(glowParticle(0x2001) && glowParticle(0x2043) && !glowParticle(0x200f) && !glowParticle(0x2039));
	// CL-123: the campfire keeps its own colours with firelight on; the other glow types follow the bloom.
	CHECK(particleGain(0x2001, true, true) == 1.0f);
	CHECK(particleGain(0x2001, true, false) == GlowBoost);
	CHECK(particleGain(0x2001, false, false) == 1.0f);
	CHECK(particleGain(0x2043, true, true) == GlowBoost);
	CHECK(particleGain(0x2043, false, true) == 1.0f);
	CHECK(particleGain(0x200f, true, true) == 1.0f);
	const std::array<float, 3> amb = {0.2f, 0.3f, 0.6f};
	const std::array<float, 3> sun = {0.9f, 0.5f, 0.1f};
	const std::array<float, 3> t = particleTint(amb, sun);
	CHECK(near(t[0], 1.0f) && near(t[1], 0.8f) && near(t[2], 0.7f));
	CHECK(near(hazeWidth(1.0f), 1.4f));
	// The torch halo: 0.9 x the light radius within 2.5 to 9 m; by night only.
	CHECK(near(haloSize(1.0f), 2.5f) && near(haloSize(5.0f), 4.5f) && near(haloSize(20.0f), 9.0f) && near(haloSize(-5.0f), 4.5f));
	CHECK(near(haloNight(1.0f, 1.0f, 1.0f), 0.0f) && near(haloNight(0.0f, 0.0f, 0.0f), 1.0f) && near(haloNight(0.615f, 0.615f, 0.615f), 0.5f));
}

EI_TEST_CASE(testGfxFlash, "gfx lightning flash") {
	using namespace ei::gfx;
	// The sky brighten: 0.4 at the camera (to 40 m), 0.12 from 300 m and when unknown.
	CHECK(near(startFlash(0.0f, 10.0f).sky, 0.4f) && near(startFlash(0.0f, 500.0f).sky, 0.12f) && near(startFlash(0.0f, -1.0f).sky, 0.12f));
	CHECK(near(startFlash(0.0f, 170.0f).sky, 0.26f));
	// Attack over 0.05 s, held until the script's delete, then exp(-t / 0.12).
	Flash f = startFlash(10.0f, 0.0f);
	CHECK(near(flashLevel(f, 10.0f), 0.0f) && near(flashLevel(f, 10.025f), 0.5f) && near(flashLevel(f, 10.2f), 1.0f));
	f.rel = 10.165f;
	CHECK(near(flashLevel(f, 10.285f), std::exp(-1.0f), 1e-4f));
	CHECK(flashLevel(f, 10.165f + 0.12f * 4.0f) < 0.0f);  // k < 0.02
	// A lost delete: the light's own 6 ticks (0.33 s) start the decay.
	Flash g = startFlash(0.0f, 0.0f);
	CHECK(near(flashLevel(g, 0.33f), 1.0f) && near(g.rel, 0.33f) && near(flashLevel(g, 0.45f), std::exp(-1.0f), 1e-4f));
	// The level in the original's sRGB units, as linear energy.
	CHECK(near(flashEnergy(1.0f), 0.26333f, 1e-4f) && near(flashEnergy(0.0f), 0.0f));
	CHECK(near(flashLight(g, 1.0f), 0.26333f, 1e-4f));
	// gfx_sky off: the original's hard light, full at once, gone at the delete (or its own 6 ticks), no sky.
	Flash h = hardFlash(5.0f);
	CHECK(h.hard && near(h.sky, 0.0f) && near(flashLevel(h, 5.0f), 1.0f) && near(flashLight(h, 1.0f), 1.0f));
	h.rel = 5.165f;
	CHECK(near(flashLevel(h, 5.16f), 1.0f) && flashLevel(h, 5.165f) < 0.0f);
	Flash lost = hardFlash(0.0f);
	CHECK(near(flashLevel(lost, 0.32f), 1.0f) && flashLevel(lost, 0.33f) < 0.0f);
}

EI_TEST_CASE(testGfxRippleNormals, "gfx ripple normals") {
	using namespace ei::gfx;
	// WaveANoise 256 x 0.018 -> 5 cells, WaveBNoise 256 x 0.03 -> 8.
	CHECK(noiseCells(256, 0.018f) == 5 && noiseCells(256, 0.03f) == 8 && noiseCells(16, 0.01f) == 1);
	// No bump: every texel the flat normal.
	const ei::Image flat = noiseNormalMap(32, 4, 3, 0.0f, 7);
	CHECK(flat.valid() && flat.rgba()[0] == 128 && flat.rgba()[1] == 128 && flat.rgba()[2] == 255);
	// Bumped: unit-length normals facing up, deterministic per seed, tiling (the
	// last column's slope continues into the first as within the tile).
	const ei::Image a = noiseNormalMap(64, 4, 4, 5.0f, 1), b = noiseNormalMap(64, 4, 4, 5.0f, 1), c = noiseNormalMap(64, 4, 4, 5.0f, 2);
	CHECK(a.rgba() == b.rgba() && a.rgba() != c.rgba());
	bool unit = true, varied = false;
	float seam = 0.0f, inner = 0.0f;
	for (int y = 0; y < 64; ++y)
		for (int x = 0; x < 64; ++x) {
			const uint8_t* p = &a.rgba()[(size_t(y) * 64 + x) * 4];
			const float nx = p[0] / 127.5f - 1.0f, ny = p[1] / 127.5f - 1.0f, nz = p[2] / 127.5f - 1.0f;
			unit = unit && std::fabs(nx * nx + ny * ny + nz * nz - 1.0f) < 0.03f && nz > 0.0f;
			varied = varied || p[0] != 128;
			const uint8_t* q = &a.rgba()[(size_t(y) * 64 + (x + 1) % 64) * 4];
			(x == 63 ? seam : inner) += std::fabs(float(p[0]) - float(q[0]));
		}
	// The height rides in alpha (0..255 of the fbm).
	bool alphaVaries = false;
	for (size_t i = 3; i < a.rgba().size(); i += 4) alphaVaries = alphaVaries || a.rgba()[i] != a.rgba()[3];
	CHECK(alphaVaries);
	CHECK(unit && varied && seam / 64.0f < 2.0f * inner / (63.0f * 64.0f) + 2.0f);
}

EI_TEST_CASE(testGfxCausticPattern, "gfx caustic pattern") {
	using namespace ei::gfx;
	// The remake's ramp: white to 0.025, black from 0.13, linear between.
	CHECK(near(causticRamp(0.0f), 1.0f) && near(causticRamp(0.025f), 1.0f) && near(causticRamp(0.0775f), 0.5f) && near(causticRamp(0.2f), 0.0f));
	// 256 px x 0.035 -> 9 cells; a web of bright cell edges over mostly dark cells,
	// tiling (the edge columns continue like inner ones), deterministic.
	CHECK(noiseCells(256, 0.035f) == 9);
	const ei::Image a = cellularPattern(128, 6, 73621), b = cellularPattern(128, 6, 73621);
	CHECK(a.valid() && a.rgba() == b.rgba());
	int bright = 0, dark = 0;
	float seam = 0.0f, inner = 0.0f;
	for (int y = 0; y < 128; ++y)
		for (int x = 0; x < 128; ++x) {
			const uint8_t v = a.rgba()[(size_t(y) * 128 + x) * 4];
			bright += v == 255;
			dark += v == 0;
			const uint8_t w = a.rgba()[(size_t(y) * 128 + (x + 1) % 128) * 4];
			(x == 127 ? seam : inner) += std::fabs(float(v) - float(w));
		}
	CHECK(bright > 128 && dark > bright && bright + dark < 128 * 128);
	CHECK(seam / 128.0f < 3.0f * inner / (127.0f * 128.0f) + 4.0f);
}

EI_TEST_CASE(testGfxAlignNormals, "gfx align leaf normals") {
	using namespace ei::gfx;
	using ei::Vec3;
	// A horizontal leaf card (two triangles, remake order) whose outward face
	// is up (-(b - a) x (c - a) = +z), stored like nafltr cards with the
	// normals on the back: all four flip up; aligned normals stay.
	const std::vector<Vec3> card{{0, 0, 1}, {0, 1, 1}, {1, 0, 1}, {1, 1, 1}};
	const std::vector<uint32_t> quad{0, 1, 2, 2, 1, 3};
	std::vector<Vec3> back(4, Vec3{0, 0, -1});
	CHECK(alignNormals(card, back, quad) == 4);
	for (const Vec3& n : back) CHECK(n.z == 1.0f);
	std::vector<Vec3> front(4, Vec3{0.3f, 0, 0.95f});
	CHECK(alignNormals(card, front, quad) == 0 && front[0].x == 0.3f);
	// A card drawn on both sides through shared vertices cancels: kept.
	const std::vector<uint32_t> both{0, 1, 2, 2, 1, 3, 0, 2, 1, 2, 3, 1};
	std::vector<Vec3> shared(4, Vec3{0, 0, -1});
	CHECK(alignNormals(card, shared, both) == 0 && shared[0].z == -1.0f);
	// Unreferenced vertices and out-of-range indices are ignored.
	std::vector<Vec3> extra(5, Vec3{0, 0, -1});
	const std::vector<Vec3> five{card[0], card[1], card[2], card[3], {5, 5, 5}};
	CHECK(alignNormals(five, extra, {0, 1, 2, 2, 1, 3, 4, 9, 1}) == 4 && extra[4].z == -1.0f);
}

EI_TEST_CASE(testGfxTracedLeaves, "gfx traced leaf response") {
	using namespace ei::gfx;
	// Flora's highlight is well under the tracer's dielectric, and a leaf reflects what it does not pass.
	CHECK(TracedFloraSpecular == 0.1f && TracedFloraSpecular < TracedSpecular);
	CHECK(TracedLeafShare == 0.2f);
	// A leaf card is partly open to traced rays, never wholly.
	CHECK(TracedLeafSun == 0.4f && TracedLeafSun < 1.0f);
	// Flora's crowns stand upright; other figures keep the tracer's stand-in on its side.
	CHECK(ei::fig::ZeroNormal.z == 1.0f && ei::fig::TracedZeroNormal.y == 1.0f);
}

EI_TEST_CASE(testGfxSkyRecapture, "gfx sky light recapture") {
	using namespace ei::gfx;
	// The first colouring always captures (the real-time capture left the
	// dome-lit scene without sky light); after that the tint carries the change.
	const std::array<float, 3> noon{0.18f, 0.71f, 0.85f};
	CHECK(skyRecapture(0, {}, noon));
	CHECK(!skyRecapture(1, noon, noon));
	// A colour move that used to stall the GPU every 3 s at dawn no longer does.
	CHECK(!skyRecapture(1, noon, {0.19f, 0.68f, 0.85f}));
	CHECK(!skyRecapture(1, noon, {0.34f, 1.3f, 1.6f}));
	CHECK(!skyRecapture(1, noon, {0.05f, 0.2f, 0.22f}));
	// Past what the tint (clamped at 2) can carry, or too far below the capture.
	CHECK(skyRecapture(3, noon, {0.18f, 1.4f, 0.85f}));
	CHECK(skyRecapture(3, noon, {0.04f, 0.71f, 0.85f}));
	// A channel that was black has no ratio to tint by.
	CHECK(skyRecapture(1, {0.0f, 0.71f, 0.85f}, {0.01f, 0.71f, 0.85f}));
	CHECK(!skyRecapture(1, {0.0f, 0.71f, 0.85f}, {0.0f, 0.71f, 0.85f}));
	// The tint must stay within what the engine's 8-bit colour can hold, over the
	// whole range skyRecapture leaves to it, and undo the capture's headroom.
	CHECK(near(skyTint(0.5f, 0.5f) * SkyCaptureHeadroom, 1.0f, 1e-5f));
	CHECK(near(skyTint(0.95f, 0.5f) * SkyCaptureHeadroom, 1.9f, 1e-5f));
	CHECK(skyTint(0.95f, 0.5f) < 1.0f && skyTint(9.0f, 0.5f) == 1.0f);
	CHECK(near(skyTint(0.125f, 0.5f) * SkyCaptureHeadroom, 0.25f, 1e-5f));
	CHECK(skyTint(0.5f, 0.0f) == 1.0f / SkyCaptureHeadroom);
}

EI_TEST_CASE(testDiscLight, "sun and moon disc reflection light") {
	using namespace ei::gfx;
	// The moon: 3.03 degrees across; (pow(1.33..1.4, 2.2) luminance) x 2 pi x 0.00035 / pi.
	const DiscLight moon = discLight({0.0f, 0.0f, 0.0f}, {0.36f, 0.48f, 0.65f}, true, 0.1f);
	CHECK(near(moon.sourceAngle, 3.032f, 0.01f));
	const float moonL = 0.2126f * std::pow(1.33f, 2.2f) + 0.7152f * std::pow(1.358f, 2.2f) + 0.0722f * std::pow(1.4f, 2.2f);
	CHECK(near(moon.specularScale, DiscMirrorGain * moonL * 2.0f * 0.00035f / 0.1f, 1e-4f));
	// The sun: 2.43 degrees across, 4 x its colour; over a brighter sky the disc
	// adds more radiance (the display-to-linear curve is convex).
	const DiscLight sun = discLight({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, false, 0.5f);
	CHECK(near(sun.sourceAngle, 2.431f, 0.01f) && near(sun.specularScale, DiscMirrorGain * std::pow(4.0f, 2.2f) * 2.0f * 0.000225f / 0.5f, 1e-4f));
	CHECK(discLight({0.5f, 0.5f, 0.5f}, {1.0f, 1.0f, 1.0f}, false, 0.5f).specularScale > sun.specularScale);
	CHECK(discLight({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, false, 0.0f).specularScale == 0.0f);
}

EI_TEST_CASE(testSoftParticleRange, "soft particle fade range") {
	// min(SOFT_DISTANCE 0.6, the half-extent), at least 2 cm; none for the path marks or when off.
	CHECK(ei::fx::softRange(0x2001, 1.5f) == ei::fx::SoftDistance && ei::fx::softRange(0x2001, 0.25f) == 0.25f);
	CHECK(ei::fx::softRange(0x2001, 0.005f) == 0.02f && ei::fx::softRange(0x2001, 1.0f, false) == 0.0f);
	CHECK(ei::fx::softRange(0x2039, 1.0f) == 0.0f && ei::fx::softRange(0x203a, 1.0f) == 0.0f && ei::fx::softRange(0x203b, 1.0f) == 0.0f);
}

EI_TEST_CASE(testRayShadowLights, "gfx ray traced shadow lights") {
	using namespace ei::gfx;
	// Nearest reach first (distance less the range), ties by id; hidden, dark
	// and out-of-reach lights never trace; at most 7.
	std::vector<RayLight> lights;
	lights.push_back({5, {10, 0, 0}, 2.0f, 1.0f, true});    // reach 8 m
	lights.push_back({3, {0, 0, 4}, 10.0f, 1.0f, true});    // inside: 0
	lights.push_back({9, {0, 3, 0}, 3.0f, 1.0f, true});     // 0, larger id
	lights.push_back({1, {1, 0, 0}, 5.0f, 0.0f, true});     // dark
	lights.push_back({2, {1, 0, 0}, 5.0f, 1.0f, false});    // hidden
	lights.push_back({4, {100, 0, 0}, 3.0f, 1.0f, true});   // 97 m: beyond 96
	lights.push_back({6, {99, 0, 0}, 4.0f, 1.0f, true});    // 95 m
	CHECK((rayShadowLights(lights, {0, 0, 0}) == std::vector<int64_t>{3, 9, 5, 6}));
	CHECK((rayShadowLights(lights, {0, 0, 0}, 2) == std::vector<int64_t>{3, 9}));
	std::vector<RayLight> many;
	for (int i = 0; i < 12; ++i) {
		many.push_back({int64_t(100 - i), {float(i), 0, 0}, 0.5f, 1.0f, true});
	}
	const std::vector<int64_t> first = rayShadowLights(many, {0, 0, 0});
	CHECK(first.size() == size_t(RayShadowLimit) && first.front() == 100 && first.back() == 94);
	CHECK(near(RaySunHalfAngle * 2.0f * 57.29578f, 0.5329f, 1e-3f) && RayLightMinSize == 0.04f);
}

namespace {
// A camera looking straight down the +x axis with a square 90 degree view; everything ahead is in view.
ei::gfx::ViewPlanes shadowTestView() {
	return ei::gfx::viewPlanes({0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 1.0f, 1.0f);
}
void runShadowBudget(ei::gfx::ShadowBudget& budget, const std::vector<ei::gfx::ShadowLight>& lights, float seconds, ei::Vec3 focus = {0, 0, 0}) {
	for (float t = 0.0f; t < seconds; t += 0.05f) {
		budget.advance(0.05f);
		if (std::fmod(t, ei::gfx::ShadowScan) < 0.05f) {
			budget.assign(lights, {0, 0, 0}, focus, shadowTestView());
		}
	}
}
}  // namespace

EI_TEST_CASE(testPassPlacesFade, "gfx pass lights fade instead of swapping in one frame") {
	using namespace ei::gfx;
	std::array<PassPlace, 4> places;
	// A long step, as at the zone's first frame: whole at once.
	stepPassPlaces(places, {3, 7, 9, 11}, 1.0f);
	CHECK(places[0].light == 3 && places[3].light == 11 && near(places[0].share, 1.0f) && near(places[3].share, 1.0f));
	// Light 7 leaves for 20. Its place fades out while the others hold; nothing jumps on this frame.
	stepPassPlaces(places, {3, 20, 9, 11}, 0.1f);
	CHECK(places[1].light == 7 && near(places[1].share, 0.5f) && near(places[0].share, 1.0f) && near(places[2].share, 1.0f));
	stepPassPlaces(places, {3, 20, 9, 11}, 0.1f);
	// Out now, and 20 takes its place from nothing, a small step at a time.
	CHECK(places[1].light == 20 && near(places[1].share, 0.5f));
	stepPassPlaces(places, {3, 20, 9, 11}, 0.05f);
	CHECK(places[1].light == 20 && near(places[1].share, 0.75f));
	stepPassPlaces(places, {3, 20, 9, 11}, 0.1f);
	CHECK(near(places[1].share, 1.0f));
	// A light chosen again while on its way out comes back from where it was.
	stepPassPlaces(places, {3, 9, 11}, 0.1f);
	CHECK(places[1].light == 20 && near(places[1].share, 0.5f));
	stepPassPlaces(places, {3, 20, 9, 11}, 0.05f);
	CHECK(places[1].light == 20 && near(places[1].share, 0.75f));
	// A choice of none empties every place in time, and never more than four places are used.
	stepPassPlaces(places, {1, 2, 4, 5, 6}, 1.0f);
	CHECK(places[0].light == 1 && places[3].light == 5);
	stepPassPlaces(places, {}, 1.0f);
	for (const PassPlace& p : places) {
		CHECK(p.light == -1 && p.share == 0.0f);
	}
}

EI_TEST_CASE(testPassPlacesFollowTheirLight, "AUD-78b05c6: a pass place follows its light when the list shifts") {
	using namespace ei::gfx;
	std::array<PassPlace, 4> places;
	// Two map lights (keys 0, 1), then heroes A (100) and B (200).
	stepPassPlaces(places, {0, 1, 100, 200}, {2, 3}, 1.0f);
	CHECK(places[0].key == 100 && places[1].key == 200 && near(places[0].share, 1.0f) && near(places[1].share, 1.0f));
	// A dies: B is now the list's third light. Its place keeps its share at its new index; A's place is cleared
	// (before: the place of index 2 went on at full strength on B, and B's old place faded as if B had left).
	stepPassPlaces(places, {0, 1, 200}, {2}, 0.05f);
	CHECK(places[1].key == 200 && places[1].light == 2 && near(places[1].share, 1.0f));
	CHECK(places[0].key == -1 && places[0].light == -1 && places[0].share == 0.0f);
	int shown = 0;
	for (const PassPlace& p : places) shown += p.light == 2 ? 1 : 0;
	CHECK(shown == 1);  // B drawn once
	// A list that reorders without changes keeps every share.
	stepPassPlaces(places, {200, 1, 0}, {0}, 0.05f);
	CHECK(places[1].key == 200 && places[1].light == 0 && near(places[1].share, 1.0f));
}

EI_TEST_CASE(testShadowScore, "gfx shadow score matches local_lighting") {
	using namespace ei::gfx;
	// (1 + d^2) / (range^2 x strength)
	CHECK(near(shadowScore(10.0f, 2.0f, 99.0f), 0.5f));
	CHECK(std::isinf(shadowScore(0.0f, 1.0f, 1.0f)) && std::isinf(shadowScore(5.0f, 0.0f, 1.0f)));
	// A lamp with twice the range beats one at the same place: the old rule took the nearer reach alone.
	std::vector<ShadowLight> lights{{1, {20, 0, 0}, 5.0f, 1.0f}, {2, {20, 0, 0}, 10.0f, 1.0f}};
	ShadowBudget one(1);
	runShadowBudget(one, lights, 0.1f);
	CHECK(one.wanted(2) && !one.wanted(1));
}

EI_TEST_CASE(testLocalShadowKind, "gfx local shadows: traced only with rt_shadows or path tracing") {
	using namespace ei::gfx;
	// Lumen (mode 0) with rt_shadows off is Godot's raster: local_lighting.gd's 4 conventional shadows.
	CHECK(!tracedLocalShadows(0, false) && shadowBudgetLimit(false) == 4);
	CHECK(tracedLocalShadows(0, true) && tracedLocalShadows(3, false) && tracedLocalShadows(2, false));
	CHECK(shadowBudgetLimit(true) == RayShadowLimit && RayShadowLimit == 7);
	// Ten bright lights in view: the raster budget holds four of them, the traced one seven.
	std::vector<ShadowLight> lights;
	for (int i = 0; i < 10; ++i) lights.push_back({i + 1, {10.0f + float(i), 0, 0}, 8.0f, 1.0f});
	for (bool traced : {false, true}) {
		ShadowBudget budget(shadowBudgetLimit(traced));
		runShadowBudget(budget, lights, 1.0f);
		CHECK(int(budget.residents().size()) == (traced ? 7 : 4));
	}
}

EI_TEST_CASE(testShadowEligibility, "gfx shadow eligibility: view and distance") {
	using namespace ei::gfx;
	const ViewPlanes view = shadowTestView();
	CHECK(sphereInView(view, {10, 0, 0}, 0.0f) && sphereInView(view, {10, 9, 9}, 0.0f));
	CHECK(!sphereInView(view, {10, 15, 0}, 1.0f) && sphereInView(view, {10, 15, 0}, 6.0f));
	CHECK(!sphereInView(view, {-5, 0, 0}, 1.0f) && sphereInView(view, {-5, 0, 0}, 6.0f));
	ShadowBudget budget;
	// Out of the view with its reach, and beyond 65 m: never chosen, however bright.
	std::vector<ShadowLight> lights{{1, {10, 40, 0}, 5.0f, 100.0f}, {2, {66, 0, 0}, 50.0f, 100.0f}, {3, {64, 0, 0}, 50.0f, 1.0f}, {4, {10, 0, 0}, 5.0f, 1.0f, false}};
	runShadowBudget(budget, lights, 0.5f);
	CHECK(!budget.wanted(1) && !budget.wanted(2) && budget.wanted(3) && !budget.wanted(4));
	// Once chosen it stays to 69 m, then goes at once rather than fading.
	lights[2].pos = {68, 0, 0};
	runShadowBudget(budget, lights, 0.5f);
	CHECK(budget.wanted(3) && near(budget.share(3), 1.0f));
	lights[2].pos = {70, 0, 0};
	budget.assign(lights, {0, 0, 0}, {0, 0, 0}, view);
	CHECK(!budget.wanted(3) && budget.share(3) < 0.0f);
	CHECK(near(lightDistanceFade(65.0f), 1.0f) && near(lightDistanceFade(75.0f), 0.5f) && near(lightDistanceFade(85.0f), 0.0f) && near(lightDistanceFade(10.0f), 1.0f));
}

EI_TEST_CASE(testShadowDirectViewTurns, "CL-552: a direct view's turning look keeps its lamps' shadows") {
	using namespace ei::gfx;
	// A lamp 10 m ahead. The look turns away (towards -x) for a second and back, as a first-person sweep does.
	const ViewPlanes ahead = shadowTestView();
	const ViewPlanes behind = viewPlanes({0, 0, 0}, {-1, 0, 0}, {0, -1, 0}, {0, 0, 1}, 1.0f, 1.0f);
	const std::vector<ShadowLight> lights{{1, {10, 0, 0}, 4.0f, 1.0f}};
	const auto sweep = [&](bool direct, bool viewAlways) {
		ShadowBudget budget;
		const auto run = [&](const ViewPlanes& view, float seconds) {
			for (float t = 0.0f; t < seconds; t += 0.05f) {
				budget.advance(0.05f);
				if (std::fmod(t, ShadowScan) < 0.05f) budget.assign(lights, {0, 0, 0}, {0, 0, 0}, shadowBudgetView(view, direct, viewAlways));
			}
		};
		run(ahead, 1.0f);
		CHECK(near(budget.share(1), 1.0f));
		run(behind, 1.0f);
		const float away = budget.share(1);
		run(ahead, 0.1f);
		return std::pair<float, float>{away, budget.share(1)};
	};
	// The tactical view (and -EIShadowsViewAlways): out of the frame the lamp leaves at once, and back in view its
	// shadow starts again from nothing, which the player saw as flicker.
	for (const auto& [direct, always] : {std::pair{false, false}, std::pair{true, true}}) {
		const auto [away, back] = sweep(direct, always);
		CHECK(away < 0.0f && back >= 0.0f && back < 0.5f);
	}
	// A direct view: the lamp keeps its whole shadow while the look is turned away and when it comes back.
	const auto [away, back] = sweep(true, false);
	CHECK(near(away, 1.0f) && near(back, 1.0f));
	// Still only within reach of the camera: 70 m away it never takes a place, view or not.
	ShadowBudget far;
	far.assign({{2, {70, 0, 0}, 50.0f, 100.0f}}, {0, 0, 0}, {0, 0, 0}, shadowBudgetView(ahead, true));
	CHECK(!far.wanted(2));
}

EI_TEST_CASE(testShadowHoldAndMargin, "gfx shadow hold and hysteresis") {
	using namespace ei::gfx;
	ShadowBudget budget(1);
	std::vector<ShadowLight> lights{{1, {20, 0, 0}, 10.0f, 1.0f}};
	runShadowBudget(budget, lights, 0.5f);
	CHECK(budget.wanted(1));
	// A far better rival arrives: for the rest of the 2 s the first light keeps its place.
	lights.push_back({2, {5, 0, 0}, 10.0f, 4.0f});
	runShadowBudget(budget, lights, 1.0f);
	CHECK(budget.wanted(1) && !budget.wanted(2));
	runShadowBudget(budget, lights, 1.0f);
	CHECK(!budget.wanted(1) && budget.wanted(2));
	// After the hold a rival must score 1.25 x better: 1.2 x is not enough, 1.3 x is.
	ShadowBudget margin(1);
	std::vector<ShadowLight> close{{1, {20, 0, 0}, 10.0f, 1.0f}};
	runShadowBudget(margin, close, 3.0f);
	close.push_back({2, {20, 0, 0}, 10.0f, 1.2f});
	runShadowBudget(margin, close, 1.0f);
	CHECK(margin.wanted(1) && !margin.wanted(2));
	close[1].strength = 1.3f;
	runShadowBudget(margin, close, 1.0f);
	CHECK(!margin.wanted(1) && margin.wanted(2));
}

EI_TEST_CASE(testShadowFade, "gfx shadow fade keeps the budget") {
	using namespace ei::gfx;
	ShadowBudget budget(1);
	std::vector<ShadowLight> lights{{1, {20, 0, 0}, 10.0f, 1.0f}};
	budget.assign(lights, {0, 0, 0}, {0, 0, 0}, shadowTestView());
	CHECK(near(budget.share(1), 0.0f));
	budget.advance(0.2f);
	CHECK(near(budget.share(1), 0.5f));
	budget.advance(0.3f);
	CHECK(near(budget.share(1), 1.0f));
	budget.advance(2.0f);
	// The newcomer waits while the old shadow fades out: one place, never two shadows.
	lights.push_back({2, {5, 0, 0}, 10.0f, 4.0f});
	budget.assign(lights, {0, 0, 0}, {0, 0, 0}, shadowTestView());
	CHECK(budget.wanted(2) && !budget.wanted(1) && budget.share(1) == 1.0f && budget.share(2) < 0.0f);
	budget.advance(0.2f);
	CHECK(near(budget.share(1), 0.5f) && budget.share(2) < 0.0f && budget.residents().size() == 1);
	budget.advance(0.2f);
	CHECK(budget.share(1) < 0.0f && near(budget.share(2), 0.0f) && budget.residents().size() == 1);
	budget.advance(0.4f);
	CHECK(near(budget.share(2), 1.0f));
	budget.release(2);
	CHECK(budget.residents().empty() && !budget.wanted(2));
}

EI_TEST_CASE(testShadowLavaReservation, "gfx shadow budget reserves lava") {
	using namespace ei::gfx;
	ShadowBudget budget(4);
	std::vector<ShadowLight> lights;
	for (int i = 0; i < 6; ++i) {
		lights.push_back({int64_t(i), {10.0f + i, 0, 0}, 10.0f, 5.0f});
	}
	for (int i = 0; i < 3; ++i) {
		ShadowLight lava{int64_t(10 + i), {30.0f + i, 0, 0}, 6.0f, 0.5f};
		lava.lava = true;
		lights.push_back(lava);
	}
	runShadowBudget(budget, lights, 0.5f);
	int lava = 0;
	for (const ShadowBudget::Resident& r : budget.residents()) {
		lava += r.lava ? 1 : 0;
	}
	CHECK(budget.residents().size() == 4 && lava == 2);
}

EI_TEST_CASE(testShadowBudgetScrolling, "gfx shadow budget scrolling holds its lights") {
	using namespace ei::gfx;
	// A view swaying 3 m to and fro over a street of equal lamps, as a player nudging the scroll does. The old rule, chosen
	// again from scratch every 0.25 s by reach alone, swaps lamps back and forth on every sway; each swap was a visible pop.
	std::vector<RayLight> old;
	std::vector<ShadowLight> lights;
	for (int i = 0; i < 60; ++i) {
		const ei::Vec3 at{float(i) * 3.0f - 90.0f, (i % 2) ? 12.0f : -12.0f, 2.0f};
		old.push_back({int64_t(i), at, 9.0f, 1.0f, true});
		lights.push_back({int64_t(i), at, 9.0f, 1.0f});
	}
	ShadowBudget budget;
	std::vector<int64_t> before, residents;
	int changesOld = 0, changesNew = 0;
	const auto changes = [](std::vector<int64_t> a, std::vector<int64_t> b) {
		std::sort(a.begin(), a.end());
		std::sort(b.begin(), b.end());
		std::vector<int64_t> diff;
		std::set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(diff));
		return int(diff.size());
	};
	float scan = 0.0f;
	const float s = 0.7071f;
	for (float t = 0.0f; t < 30.0f; t += 1.0f / 30.0f) {
		const ei::Vec3 eye{3.0f * std::sin(t * 4.2f), 0.0f, 28.0f};
		const ei::Vec3 focus{eye.x + 18.0f, 0.0f, 0.0f};
		budget.advance(1.0f / 30.0f);
		scan -= 1.0f / 30.0f;
		if (scan <= 0.0f) {
			scan = ShadowScan;
			const std::vector<int64_t> now = rayShadowLights(old, eye);
			if (!before.empty()) {
				changesOld += changes(before, now);
			}
			before = now;
			budget.assign(lights, eye, focus, viewPlanes(eye, {s, 0, -s}, {0, -1, 0}, {s, 0, s}, 1.0f, 0.5625f));
			std::vector<int64_t> wanted;
			for (const ShadowLight& l : lights) {
				if (budget.wanted(l.id)) {
					wanted.push_back(l.id);
				}
			}
			if (!residents.empty()) {
				changesNew += changes(residents, wanted);
			}
			residents = wanted;
			CHECK(int(budget.residents().size()) <= RayShadowLimit);
		}
	}
	CHECK(changesOld > 20 && changesNew * 4 < changesOld);
}

EI_TEST_CASE(testDisplayTransform, "gfx display transform") {
	using namespace ei::gfx;
	// The original palette is shown linearly at exposure 1; path tracing alone
	// takes a shoulder curve at 1.2.
	const DisplayTransform plain = displayTransform(false);
	CHECK(!plain.curve && plain.exposure == 1.0f);
	const DisplayTransform traced = displayTransform(true);
	CHECK(traced.curve && near(traced.exposure, 1.82f));
}

EI_TEST_CASE(testSunIlluminance, "gfx sun illuminance") {
	using namespace ei::gfx;
	// f/4, 1/60 s, ISO 100: EV100 log2(960) = 9.907; at bias 10 the exposure
	// is 2^0.093, so a fully lit Lambert face (E x exposure / pi = 1) needs
	// pi / 1.067 = 2.945 lux.
	const float ev = cameraEV100(4.0f, 60.0f, 100.0f);
	CHECK(near(ev, 9.9069f, 1e-3f));
	const float e = sunIlluminance(10.0f, ev);
	CHECK(near(e, 2.9452f, 1e-3f));
	CHECK(near(e * std::exp2(10.0f - ev) / 3.14159265f, 1.0f, 1e-5f));
	CHECK(near(sunIlluminance(ev, ev), 3.14159265f, 1e-5f));
}

EI_TEST_CASE(testDepthFog, "gfx depth fog") {
	using namespace ei::gfx;
	// gfx_far_view at noon: 126 .. 260 m. The engine's fog 1 - 2^(-d/1000 x
	// L cm) has the linear ramp's mean opacity 1/2 over the 134 m.
	const float d = depthFogDensity(126.0f, 260.0f);
	CHECK(near(d, 0.17157f, 1e-4f));
	const int steps = 1000;
	double mean = 0;
	for (int i = 0; i < steps; ++i) {
		const double l = (i + 0.5) / steps * 134.0;
		mean += 1.0 - std::exp2(-d / 1000.0 * l * 100.0);
	}
	CHECK(near(float(mean / steps), 0.5f, 1e-3f));
	// The remake's noon mist (0.0005 per metre) under that density: the
	// volumetric fog's extinction d / 1000 x 100 x 1/2 x scale per metre.
	const float s = mistExtinctionScale(0.0005f, d);
	CHECK(near(d * 0.05f * s, 0.0005f, 1e-7f));
	// The horizon colour: [sky] lerped 0.59 to the Sky00 row x [ambient].
	ei::Image sky;
	sky.width = 2;
	sky.height = 10;
	sky.mips.push_back(std::vector<uint8_t>(2 * 10 * 4, 0));
	for (int x = 0; x < 2; ++x) {
		uint8_t* p = sky.mips[0].data() + (3 * 2 + x) * 4;  // row int(0.383 x 10) = 3
		p[0] = x ? 255 : 51;
		p[1] = 102;
		p[2] = 204;
	}
	const auto row = skyHorizon(sky);
	CHECK(near(row[0], 0.6f, 1e-5f) && near(row[1], 0.4f, 1e-5f) && near(row[2], 0.8f, 1e-5f));
	const auto fog = horizonFog({0.2f, 0.7f, 0.9f}, row, {0.5f, 0.5f, 0.5f});
	CHECK(near(fog[0], 0.2f + (0.3f - 0.2f) * 0.59f, 1e-5f));
	CHECK(near(fog[2], 0.9f + (0.4f - 0.9f) * 0.59f, 1e-5f));
	const auto fallback = skyHorizon(ei::Image{});
	CHECK(near(fallback[1], 0.45f, 1e-6f));
}

EI_TEST_CASE(testBorderFog, "gfx border fog") {
	using namespace ei::gfx;
	// A 256 m map: opaque at the edge and across the outer 4 m, clear 17 m in.
	CHECK(near(borderFog(0.0f, 128.0f, 256.0f, 256.0f), 1.0f));
	CHECK(near(borderFog(4.0f, 128.0f, 256.0f, 256.0f), 1.0f));
	CHECK(near(borderFog(17.0f, 128.0f, 256.0f, 256.0f), 0.0f));
	CHECK(near(borderFog(128.0f, 128.0f, 256.0f, 256.0f), 0.0f));
	// 10.5 m in: d = 6.5 of 13, (1/2)^2.
	CHECK(near(borderFog(10.5f, 128.0f, 256.0f, 256.0f), 0.25f, 1e-5f));
	CHECK(near(borderFog(128.0f, 245.5f, 256.0f, 256.0f), 0.25f, 1e-5f));
	// A corner adds both sides' distances.
	CHECK(near(borderFog(10.5f, 10.5f, 256.0f, 256.0f), std::pow(std::sqrt(2.0f) * 6.5f / 13.0f, 2.0f), 1e-5f));
	// The lower sky: the fog colour at the horizon and below, the dome above 0.35.
	// The menu's 6 m linear band: the island is 64 m across, and 16 m quadratic washed its far side.
	CHECK(near(borderFog(7.0f, 32.0f, 64.0f, 64.0f, MenuBorderFog, 0.0f), 0.0f));
	CHECK(near(borderFog(4.0f, 32.0f, 64.0f, 64.0f, MenuBorderFog, 0.0f), 0.5f, 1e-5f));
	CHECK(near(borderFog(1.0f, 32.0f, 64.0f, 64.0f, MenuBorderFog, 0.0f), 1.0f));
	CHECK(near(borderFog(10.0f, 32.0f, 64.0f, 64.0f, MenuBorderFog, 0.0f), 0.0f));
	CHECK(near(lowerSkyFog(-0.2f), 1.0f) && near(lowerSkyFog(0.0f), 1.0f));
	CHECK(near(lowerSkyFog(0.175f), 0.5f, 1e-5f));
	CHECK(near(lowerSkyFog(0.5f), 0.0f));
}

// AUD-ac192ee: path_trace_sky.gd overcast. The original noon palette (lightsgipat.ini: white sun, ambient 129 135 125)
// under full rain keeps 14 % of the sun's and 65 % of the ambient's linear energy; clear weather, a cave or a night
// sun keep the table.
EI_TEST_CASE(testOvercastDimsSampledDaylight, "sampled daylight loses the storm's energy as Godot's path tracer does") {
	using namespace ei::gfx;
	const std::array<float, 3> sun{1.0f, 1.0f, 1.0f}, ambient{129 / 255.0f, 135 / 255.0f, 125 / 255.0f};
	const auto lin = [](float c) { return c < 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };
	const OvercastLight storm = overcast(ambient, sun, 1.0f, false);
	for (int i = 0; i < 3; ++i) {
		CHECK(std::abs(lin(storm.sun[i]) - 0.14f) < 1e-4f);
		CHECK(std::abs(lin(storm.ambient[i]) - 0.65f * lin(ambient[i])) < 1e-4f);
	}
	CHECK(storm.sun[0] < 0.45f && storm.sun[0] > 0.35f);  // about 105 of 255 on screen
	const OvercastLight clear = overcast(ambient, sun, 0.0f, false), cave = overcast(ambient, sun, 1.0f, true);
	CHECK(clear.sun == sun && clear.ambient == ambient && cave.sun == sun && cave.ambient == ambient);
	// A night sun (sunDay 0) is not dimmed further; half a storm dims half as much in linear light.
	const std::array<float, 3> night{0.3f, 0.3f, 0.4f};
	CHECK(overcast(ambient, night, 1.0f, false).sun == night);
	CHECK(std::abs(lin(overcast(ambient, sun, 0.5f, false).sun[0]) - 0.57f) < 1e-4f);
	// The storm amount is the clouds' (max(rain, snow x 0.8)).
	CHECK(cloudStorm(0.2f, 1.0f) == 0.8f && cloudStorm(1.0f, 0.0f) == 1.0f);
}

EI_TEST_CASE(testArenaFiguresTraced, "CL-576: under a traced mode the arena's figures are left to the tracer") {
	using namespace ei::gfx;
	// The raster arena (Lumen, mode 0) keeps its figure light; the campaign's Lumen world too.
	CHECK(figuresRasterLit(true, true, 0) && figuresRasterLit(true, false, 0));
	// Path tracing (modes 2, 3): before, the arena's scene kept the raster fill on its figures in every mode.
	CHECK(!figuresRasterLit(true, true, 2) && !figuresRasterLit(true, true, 3));
	// Nothing raster lit stays unlit.
	CHECK(!figuresRasterLit(false, false, 2) && !figuresRasterLit(false, true, 0));
}
