// The unaimed hit roll's adjustment (ei::play::hitAdjustment, Combat._hit_adjustments)
// against the original's attack code replayed in Unicorn (tools/parity native.py
// attack(): spread 40, target radius 0.5, actions 15 on both sides; the
// probability over the 41 random words).
#include "../EIFormats.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testHitAdjustment, "hit adjustment") {
	struct Case { int attack, defence; float distance; int originalHits; };
	// The original's hits out of 41 (2026-11-02 capture; the parity suite's
	// a41_d40_distance1 / 5 / 10, a40_d40_distance10, a20_d10_distance10 and others).
	const Case cases[] = {{41, 40, 1, 20}, {41, 40, 5, 20}, {40, 40, 10, 19}, {41, 40, 10, 20}, {20, 10, 10, 24},
		{40, 40, 1, 20}, {30, 40, 5, 15}, {41, 40, 0, 21}, {60, 40, 3, 30}};
	for (const Case& c : cases) {
		// The parity fixture's target radius is the use radius itself.
		const Vec2 adjust = play::hitAdjustment(c.distance, 0.5f, 15.0f, 15.0f);
		CHECK(near(play::hitChance(c.attack, c.defence, 40.0f, adjust), float(c.originalHits) / 41.0f, 1e-6f));
	}
	// Without the adjustment the roll is a residue higher at these boundaries
	// (the remake's former 1/41 difference, and the port's before this change).
	CHECK(near(play::hitChance(41, 40, 40.0f, {}), 21.0f / 41.0f, 1e-6f));
	const Vec2 a = play::hitAdjustment(1.5f, 0.5f, 15.0f, 30.0f);
	CHECK(near(a.x, 0.3f) && near(a.y, 0.025f));
	CHECK(play::hitAdjustment(1.0f, 0.0f, 15.0f, 15.0f).x > 1.0e4f);  // radius kept above 0
}
