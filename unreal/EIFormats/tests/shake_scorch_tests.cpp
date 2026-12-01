// Camera shakes (camera_rig.gd shake / _shake_tick) and scorch marks
// (ground_marks.gd add_scorch).
#include "../EIFormats.h"
#include "../EIFormats_gfx.h"
#include "ei_test.h"

#include <cmath>
#include <vector>

EI_TEST_CASE(testCameraShake, "camera shake") {
	using namespace ei::gfx;
	auto near = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
	CHECK(near(shakeAmplitude(3.0f, 2.0f), 2.0f) && near(shakeAmplitude(14.0f, 2.0f), 1.0f) && shakeAmplitude(20.0f, 2.0f) == 0.0f);
	std::vector<CameraShake> shakes;
	CHECK(!addShake(shakes, 25.0f, 1.0f, 2.0f, 0.25f) && shakes.empty());
	CHECK(addShake(shakes, 2.0f, 1.0f, 2.0f, 0.25f) && near(shakes[0].duration, 30.0f));
	// Age 0: the full amplitude, then one tick: exp(-0.25) cos(pi / 2 x 0.2667) x 2.
	CHECK(near(advanceShakes(shakes, 0.055f), 2.0f));
	CHECK(near(advanceShakes(shakes, 0.055f), std::exp(-0.25f) * std::cos(3.14159265f * 0.5f * 0.26666668f) * 2.0f));
	// Two shakes sum; each expires at p2 x 30 ticks.
	CHECK(addShake(shakes, 0.0f, 0.1f, 1.0f, 0.0f));
	const float both = advanceShakes(shakes, 0.055f);
	CHECK(near(both, std::exp(-0.5f) * std::cos(3.14159265f * 0.5f * 2.0f * 0.26666668f) * 2.0f + 1.0f));
	advanceShakes(shakes, 0.055f * 3.0f);
	CHECK(shakes.size() == 1);
	advanceShakes(shakes, 0.055f * 30.0f);
	CHECK(shakes.empty() && advanceShakes(shakes, 0.055f) == 0.0f);
}

EI_TEST_CASE(testScorchMarks, "scorch marks") {
	using namespace ei::marks;
	PrintRow row;
	row.alpha = 0.0f;  // the fire rows' base alpha is not used: alpha0 is the strength
	row.life = 900;
	row.fade = 300;
	Mark m;
	CHECK(scorch(row, 10.0f, 20.0f, 1.5f, 1.5f, 0.3f, 0.6f, 3, m));
	CHECK(m.turn == 3 && m.foot && m.x == 10.0f && m.y == 20.0f && m.a == 1.5f && m.life == 900 && m.fade == 300 && m.alpha0 == 0.6f);
	CHECK(!scorch(row, 0, 0, 1, 1, 0, 0.0f, 0, m));
	PrintRow none = row;
	none.fade = 0;
	CHECK(!scorch(none, 0, 0, 1, 1, 0, 0.5f, 0, m));
	const std::array<float, 4> c3 = scorchCell(3), c2 = scorchCell(2);
	CHECK(c3[0] == 0.5f && c3[1] == 0.5f && c3[2] == 0.5f && c2[0] == 0.0f && c2[1] == 0.5f);
	// A footprint-style mark keeps its size and angle while it fades.
	Mark copy = m;
	scorch(row, 10.0f, 20.0f, 1.5f, 1.5f, 0.3f, 0.6f, 1, copy);
	update(copy);
	CHECK(copy.a == 1.5f && copy.angle == 0.3f && copy.life == 899);
}
