// CL-547: the sand storm rule (EIFormats_sandstorm.h): where it blows, the host's 64-tick chance, the shared fade
// and the haze it puts on the fog.
#include "../EIFormats_sandstorm.h"
#include "ei_test.h"

using namespace ei::weather;

EI_TEST_CASE(testSandstormZones, "sandstorm desert zones") {
	CHECK(sand::desertZone("gz15h", "game", false));
	CHECK(sand::desertZone("gz2h_gz3h", "game", false));
	CHECK(!sand::desertZone("gz15h", "game", true));      // a cave
	CHECK(!sand::desertZone("gz15h", "village", false));  // a village
	CHECK(!sand::desertZone("gz3g", "game", false));      // Gipat
	CHECK(!sand::desertZone("gz3k", "game", false));      // Ingos
}

EI_TEST_CASE(testSandstormHostTick, "sandstorm host tick") {
	sand::Host h;
	uint32_t next = 0;
	const auto rand = [&]() { return next; };
	// Off the slot nothing happens, even with a winning draw.
	next = 0;
	CHECK(!sand::hostTick(h, 4, true, rand).changed);
	CHECK(h.state == 0);
	// A losing draw on the slot keeps it calm; a winning one starts a storm with the fade.
	next = 1;
	CHECK(!sand::hostTick(h, 3, true, rand).changed);
	next = sand::StartOdds * 7;
	const sand::Step s = sand::hostTick(h, 64 + 3, true, rand);
	CHECK(s.changed && h.state == 1 && near(s.fade, sand::FadeTicks));
	// A storm ends on its own odds.
	next = 1;
	CHECK(!sand::hostTick(h, 128 + 3, true, rand).changed);
	next = sand::StopOdds * 3;
	CHECK(sand::hostTick(h, 192 + 3, true, rand).changed && h.state == 0);
	// Leaving the desert ends a storm at once (no fade), on any tick.
	h.state = 1;
	const sand::Step out = sand::hostTick(h, 5, false, rand);
	CHECK(out.changed && h.state == 0 && out.fade == 0.0f);
	CHECK(!sand::hostTick(h, 6, false, rand).changed);
}

EI_TEST_CASE(testSandstormFade, "sandstorm fade") {
	Shown s;
	CHECK(sand::strength(s, 0) == 0.0f && sand::streaks(0) == 0);
	onEvent(s, 1, sand::FadeTicks, 100);
	CHECK(near(sand::strength(s, 100), 0.0f));
	CHECK(near(sand::strength(s, 140), 0.5f));
	CHECK(near(sand::strength(s, 180), 1.0f));
	tick(s, 181);
	CHECK(s.shown == 1 && near(sand::strength(s, 200), 1.0f) && sand::streaks(1.0f) == sand::MaxStreaks);
	onEvent(s, 0, sand::FadeTicks, 300);
	CHECK(near(sand::strength(s, 340), 0.5f) && sand::streaks(0.5f) == sand::MaxStreaks / 2);
	tick(s, 381);
	CHECK(s.shown == 0 && sand::strength(s, 400) == 0.0f);
}

EI_TEST_CASE(testSandstormHaze, "sandstorm haze") {
	const std::array<float, 3> sky = {0.4f, 0.5f, 0.6f};
	const sand::Haze none = sand::haze(40.0f, 0.02f, sky, 0.0f);
	CHECK(near(none.startM, 40.0f) && near(none.density, 0.02f) && near(none.colour[2], 0.6f));
	const sand::Haze full = sand::haze(40.0f, 0.02f, sky, 1.0f);
	CHECK(near(full.startM, sand::NearStartM) && near(full.density, 0.02f * sand::HazeDensity));
	// The sky's brightest channel 0.6 lights the sand at 0.6 / 0.8 of its daylight colour.
	CHECK(near(sand::litSand(sky)[0], sand::Sand[0] * 0.75f) && near(sand::litSand(sky)[2], sand::Sand[2] * 0.75f));
	CHECK(near(full.colour[0], 0.4f + (sand::Sand[0] * 0.75f - 0.4f) * sand::HazeTint));
	// Night: never under 15 % of the daylight sand; noon: the sand itself.
	CHECK(near(sand::litSand({0.01f, 0.01f, 0.02f})[1], sand::Sand[1] * 0.15f));
	CHECK(near(sand::litSand({0.9f, 0.9f, 0.95f})[1], sand::Sand[1]));
	// A fog that already starts nearer than the storm's stays where it is.
	CHECK(near(sand::haze(2.0f, 0.02f, sky, 1.0f).startM, 2.0f));
}
