// The spells on a per-tick counter (EIFormats_timedspells.h): teleport's
// arrival and end, the fireworks' suspicion levels, clairvoyance's closing.
#include "../EIFormats_timedspells.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testTimedSpells, "teleport fireworks clairvoyance") {
	// Teleport, duration 5: the cast tick is counter 35; the move comes 30
	// ticks later (counter 5) and the effect ends at -3, 38 ticks after the cast.
	const int d = spells::teleportDuration(5.0);
	int counter = spells::teleportCounter(5.0), tick = 0, moved = -1;
	CHECK(d == 5 && counter == 35);
	while (!spells::teleportEnds(counter)) {
		if (spells::teleportMoves(counter, d)) moved = tick;
		--counter;
		++tick;
	}
	CHECK(moved == 30 && tick == 38);
	// A duration under 1 counts as 1 (maxi(int(duration), 1)).
	CHECK(spells::teleportDuration(0.4) == 1 && spells::teleportCounter(0.0) == 31);
	// Fireworks, duration 100: 297 on the cast tick (counter 99) down to 50.
	CHECK(spells::fireworksLevel(99, 100) == 297.0f);
	CHECK(spells::fireworksLevel(50, 100) == 175.0f);
	CHECK(spells::fireworksLevel(0, 100) == 50.0f);
	CHECK(spells::fireworksLevel(2, 3) == 216.0f);  // floor(216.67)
	CHECK(spells::fireworksLevel(5, 0) == 0.0f);
	CHECK(spells::FireworksLevelDelta == -1.0f);
	// Clairvoyance's ring closes 10 ticks before its end.
	CHECK(spells::clairvoyanceCloseTicks(200) == 190 && spells::clairvoyanceCloseTicks(4) == 0);
}
