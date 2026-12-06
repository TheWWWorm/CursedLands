#include "../EIFormats.h"
#include "../EIFormats_noticedpoint.h"
#include "ei_test.h"

EI_TEST_CASE(testNoticedPointHeight, "ACC-2c6eb93: the noticed point is at z = 0, measured from the unit's height") {
	using namespace ei::play;
	// Suspicion's close test (< 5 m): 3 m away in the plane is close on low ground, not 6 m up (before: close).
	CHECK(noticedPointDistance(3.0f, 0.0f, 0.0f) < 5.0f);
	CHECK(noticedPointDistance(3.0f, 0.0f, 6.0f) >= 5.0f);
	CHECK(std::fabs(noticedPointDistance(3.0f, 4.0f, 12.0f) - 13.0f) < 1e-5f);
	// Fear runs from the noticed point only while within r of it, the unit's height included.
	const auto rand0 = [](float, float) { return 0.0f; };
	FearInput in;
	in.suspicion = true;
	in.suspicionLevel = 600.0f;
	in.pos = {10.0f, 10.0f};
	in.suspicionPos = {13.0f, 10.0f};
	FearState low;
	low.r = 5.0f;
	in.z = 0.0f;
	CHECK(fearStep(low, in, 1, rand0).walk);
	FearState high;
	high.r = 5.0f;
	in.z = 8.0f;
	CHECK(!fearStep(high, in, 1, rand0).walk);  // before: walked (2D 3 m)
	// A seen foe is where it stands: its distance stays planar.
	FearState foe;
	foe.r = 5.0f;
	in.threat = true;
	in.threatPos = {13.0f, 10.0f};
	CHECK(fearStep(foe, in, 1, rand0).walk);
}
