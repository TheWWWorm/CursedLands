// gfx_weather_mist (game/fx/weather_mist.gd, weather_mist_sources.gd): the
// regions, the misty mornings and weights, the cell masks, the climate and
// the fog density.
#include "../EIFormats_mist.h"
#include "ei_test.h"

#include <cmath>

EI_TEST_CASE(testMistWeights, "weather mist weights") {
	using namespace ei::mist;
	// 1 / sqrt(18 x 144 + 48^2) = 1 / 69.97.
	CHECK(near(maxDensity(), 1.0f / std::sqrt(4896.0f), 1e-6f));
	CHECK(region("Gipat", "zone9", false) == "dead_city" && region("Ingos", "zone7", false) == "ingos" && region("Gipat", "zone2", true) == "cave");
	CHECK(allowedRegion("gipat") && allowedRegion("suslanger") && allowedRegion("dead_city") && !allowedRegion("cave") && !allowedRegion("unknown"));
	// Misty mornings are per day: 0 at noon; the same day agrees at 6 h.
	int misty = 0;
	for (int day = 0; day < 200; ++day) misty += morning(day * 24.0 + 6.0) > 0.99f;
	CHECK(misty > 90 && misty < 150 && morning(12.0) == 0.0f && morning(-1.0) == 0.0f);
	// Noon, dry: no water mist, swamp 0.65; midnight: 0.6 / 0.85; wet: full.
	const auto noon = densityWeights(12.0, 0.0f), night = densityWeights(24.0 * 3 + 0.5, 0.0f), wet = densityWeights(12.0, 1.0f);
	CHECK(near(noon[0], 0.0f) && near(noon[1], 0.65f) && near(night[0], 0.6f + morning(24.0 * 3 + 0.5)) && near(wet[0], 1.0f) && near(wet[1], 1.0f));
}

EI_TEST_CASE(testMistClock, "weather mist clock") {
	using namespace ei::mist;
	// AUD-03acbb3: a script moving the scene hour from 23.95 to 0.05 leaves the campaign clock where it was, so the
	// mist's hours go back a day less 0.1 h and the mist starts over. Before (a day guessed from the hour's drop):
	// 23.95 -> 24.05, 0.1 h forward, the old volumes and wetness kept.
	const double before = sceneHours(23.95, 23.95), scripted = sceneHours(23.95, 0.05);
	CHECK(near(float(before), 23.95f) && near(float(scripted), 0.05f));
	CHECK(restarts(10.0, 10.1, before, scripted));
	// The natural midnight: the campaign clock crosses with the scene hour, 0.1 h forward, nothing restarts.
	const double natural = sceneHours(24.05, 0.05);
	CHECK(near(float(natural), 24.05f) && !restarts(10.0, 10.1, before, natural));
	// Day 3, mid-afternoon; the first step never restarts; a load (the wave clock back) does.
	CHECK(near(float(sceneHours(24.0 * 2 + 15.5, 15.5)), 63.5f));
	CHECK(!restarts(-1.0, 10.0, -1.0, 5.0) && restarts(10.0, 9.0, 5.0, 5.01) && restarts(10.0, 10.6, 5.0, 5.01));
	CHECK(!restarts(10.0, 10.1, 5.0, 5.1) && restarts(10.0, 10.1, 5.0, 5.3));
}

EI_TEST_CASE(testMistMask, "weather mist mask") {
	using namespace ei::mist;
	// Water (6) at 5 m over ground at 4 m for x < 8; swamp (14) beyond, 0.02 m deep at x > 10.
	const LiquidAt liquid = [](ei::Vec2 p) {
		Liquid l;
		l.valid = p.x >= 0.0f;
		l.height = 5.0f;
		l.type = p.x < 8.0f ? WaterGround : SwampGround;
		return l;
	};
	const GroundAt ground = [](ei::Vec2 p) { return p.x > 10.0f ? 4.99f : 4.0f; };
	const Mask m = cellMask("gipat", liquid, ground, 0, 0);
	// Columns 0..3 water (x 0..8), column 4 swamp (8..10), 5 too shallow.
	CHECK(m.count == 30 && near(m.low, 5.0f) && near(m.high, 5.0f));
	CHECK(m.texels[0] == 1.0f && m.texels[1] == 0.0f && near(m.texels[2], 5.0f) && m.texels[4 * 4 + 1] == 1.0f && m.texels[5 * 4 + 3] == 0.0f);
	// Ingos has no open-water mist; caves and unknown regions none at all.
	CHECK(cellMask("ingos", liquid, ground, 0, 0).count == 6 && cellMask("cave", liquid, ground, 0, 0).empty());
	// A surface spread over 4 m is refused.
	const LiquidAt steep = [](ei::Vec2 p) { Liquid l; l.valid = true; l.height = p.x < 6.0f ? 5.0f : 9.5f; l.type = WaterGround; return l; };
	CHECK(cellMask("gipat", steep, [](ei::Vec2) { return 0.0f; }, 0, 0).empty());
	// AUD-61f92cb (weather_mist_sources.gd's floor guard): a deck 0.5 m over the water at x 2..6 covers it. Texel
	// columns 1 and 2 (centres 3 and 5) go; columns 0 and 3 keep their mist (their corners stop at 1.99 and 6.01). A
	// surface within 0.10 m of the water (a jetty at its level) and the land itself cover nothing. Before: 30 here.
	const FloorAt deck = [](ei::Vec2 p) { return p.x >= 2.0f && p.x < 6.0f ? 5.5f : -INFINITY; };
	const Mask covered = cellMask("gipat", liquid, ground, 0, 0, deck);
	CHECK(covered.count == 18 && covered.texels[0 * 4 + 3] == 1.0f && covered.texels[1 * 4 + 3] == 0.0f && covered.texels[2 * 4 + 3] == 0.0f && covered.texels[3 * 4 + 3] == 1.0f);
	CHECK(!source("gipat", liquid, ground, {3.0f, 1.0f}, deck).valid && source("gipat", liquid, ground, {7.5f, 1.0f}, deck).valid);
	const FloorAt level = [](ei::Vec2) { return 5.08f; };
	CHECK(cellMask("gipat", liquid, ground, 0, 0, level).count == 30);
	CHECK(cellMask("gipat", liquid, ground, 0, 0, [&](ei::Vec2 p) { return ground(p); }).count == 30);
}

EI_TEST_CASE(testMistClimate, "weather mist climate and density") {
	using namespace ei::mist;
	Climate c;
	c.advance(1.0f, 0.125f, 1.0f, 1.0f, 0.0f, 0.0f);
	CHECK(near(c.rain, 0.5f) && near(c.wetness, 0.5f) && near(c.drift.x, 0.12f) && near(c.drift.y, 0.0f));
	c.advance(1.0f, 0.5f, 1.0f, 0.0f, 1.0f, 1.0f);
	CHECK(near(c.rain, 1.0f) && near(c.wetness, 1.0f) && near(c.drift.y, 0.22f));
	// Dry for an hour: the rain stops in 0.25 h, the wetness falls by exp(-1.5).
	c.advance(0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f);
	CHECK(near(c.rain, 0.0f) && near(c.wetness, std::exp(-1.5f), 1e-5f));
	CHECK(near(reveal(2.0f, 5.0f), 1.0f) && reveal(0.0f, 5.0f) == 0.0f && reveal(2.0f, 24.0f) == 0.0f && near(reveal(0.5f, 20.0f), 0.25f));
	// The layer: none at the surface, the most just above, gone by 4 m.
	const std::array<float, 4> water{1, 0, 5, 1};
	const std::array<float, 2> w{1, 0};
	CHECK(density(water, {0, 0}, 5.0f, {}, w, 1.0f) == 0.0f && density(water, {0, 0}, 9.1f, {}, w, 1.0f) == 0.0f);
	const float d = density(water, {0, 0}, 5.4f, {}, w, 1.0f);
	CHECK(d > 0.0f && d < maxDensity() && near(d, maxDensity() * std::exp(-0.12f) * 0.65f, 1e-6f));
	CHECK(density(water, {0, 0}, 5.4f, {}, {0, 1}, 1.0f) == 0.0f);
}
