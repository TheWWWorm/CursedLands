// CL-549: the burnt-grass rule (EIFormats_burn.h): the burn's shape, its ragged edge (the same for a point on every
// seat), the zone's cap and the chunk filter.
#include "../EIFormats_burn.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testBurnShape, "burn shape") {
	const burn::Burn b = burn::blast(10.0f, 20.0f, 2.0f);
	CHECK(b.a == 3.0f && b.b == 3.0f);        // 1.5 x the scorch's half size
	CHECK(burn::inside(b, {10.0f, 20.0f}));
	CHECK(burn::inside(b, {11.8f, 20.0f}));   // inside the always-burnt core (3 x 0.65 = 1.95 m)
	CHECK(!burn::inside(b, {13.1f, 20.0f}));  // past the rim
	// Sizes are kept within MinHalf..MaxHalf.
	CHECK(burn::blast(0, 0, 0.1f).a == burn::MinHalf && burn::blast(0, 0, 40.0f).a == burn::MaxHalf);
	// A wall's burn lies along its angle.
	const burn::Burn w = burn::wall(0.0f, 0.0f, {5.0f, 1.0f, 3.14159265f / 2.0f});
	CHECK(burn::inside(w, {0.0f, 3.0f}));
	CHECK(!burn::inside(w, {3.0f, 0.0f}));
	ei::Vec2 lo, hi;
	burn::bounds(w, lo, hi);
	CHECK(lo.x == -5.0f && hi.y == 5.0f);
	CHECK(w.b == burn::MinHalf);  // a thin wall still burns a strip MinHalf wide
}

EI_TEST_CASE(testBurnRaggedEdge, "burn ragged edge") {
	// The rim: some points burn and some stay, and the same point always gives the same answer.
	const burn::Burn b = burn::blast(0.0f, 0.0f, 4.0f / burn::BlastScale);  // 4 m
	int burnt = 0, kept = 0;
	for (int i = 0; i < 200; ++i) {
		const float t = float(i) * 0.0314159f;
		const ei::Vec2 p{3.4f * std::cos(t), 3.4f * std::sin(t)};  // ellipse distance 0.7225, inside the ragged band
		const bool in = burn::inside(b, p);
		CHECK(in == burn::inside(b, p));
		(in ? burnt : kept) += 1;
	}
	CHECK(burnt > 10 && kept > 10);
	CHECK(burn::hash({1.5f, 2.5f}) == burn::hash({1.5f, 2.5f}));
	CHECK(burn::hash({1.5f, 2.5f}) >= 0.0f && burn::hash({1.5f, 2.5f}) <= 1.0f);
}

EI_TEST_CASE(testBurnCapAndFilter, "burn cap and filter") {
	std::vector<burn::Burn> burns;
	for (size_t i = 0; i < burn::MaxBurns + 5; ++i) burn::add(burns, burn::blast(float(i), 0.0f, 1.0f));
	CHECK(burns.size() == burn::MaxBurns);
	CHECK(burns.front().x == 5.0f && burns.back().x == float(burn::MaxBurns + 4));
	std::vector<grass::Tuft> tufts(3);
	tufts[0].root = {0.0f, 50.0f, 0.0f};
	tufts[1].root = {100.0f, 0.0f, 0.0f};  // under the burn at x 100
	tufts[2].root = {100.0f, 9.0f, 0.0f};
	CHECK(burn::removeBurnt(tufts, burns) == 1);
	CHECK(tufts.size() == 2 && tufts[0].root.y == 50.0f && tufts[1].root.y == 9.0f);
	CHECK(burn::removeBurnt(tufts, {}) == 0);
}

EI_TEST_CASE(testScorchDraw, "burn scorch draw") {
	// CL-551: the same blast gives the same mark on every seat, and blasts across a field use all four cells and
	// turn every way.
	CHECK(burn::scorchCell(12.5f, 40.25f) == burn::scorchCell(12.5f, 40.25f));
	CHECK(burn::scorchAngle(12.5f, 40.25f) == burn::scorchAngle(12.5f, 40.25f));
	int cells[4] = {};
	int quadrants[4] = {};
	for (int i = 0; i < 400; ++i) {
		const float x = float(i % 20) * 3.1f + 0.4f, y = float(i / 20) * 2.7f + 0.9f;
		const int c = burn::scorchCell(x, y);
		CHECK(c >= 0 && c < 4);
		++cells[c];
		const float a = burn::scorchAngle(x, y);
		CHECK(a >= 0.0f && a <= 6.2832f);
		++quadrants[std::min(3, int(a / 1.5708f))];
	}
	for (int k = 0; k < 4; ++k) CHECK(cells[k] > 50 && quadrants[k] > 50);
}
