// CameraFade's geometry and numbers (EIFormats_camerafade.h, ui/camera_fade.gd).
#include "../EIFormats_camerafade.h"
#include "ei_test.h"

using namespace ei;
using namespace ei::camerafade;

EI_TEST_CASE(testCameraFadeBox, "camera fade object box") {
	const Box b = shrunk({{0, 0, 0}, {10, 20, 10}});
	CHECK(std::fabs(b.low.x - 1.5f) < 1e-5f);
	CHECK(std::fabs(b.high.x - 8.5f) < 1e-5f);
	CHECK(std::fabs(b.low.y - 3.0f) < 1e-5f);
	CHECK(std::fabs(b.high.y - 17.0f) < 1e-5f);
	// The bottom stays on the ground; only the top comes down.
	CHECK(b.low.z == 0.0f);
	CHECK(std::fabs(b.high.z - 8.5f) < 1e-5f);
	CHECK(tallEnough({{0, 0, 0}, {1, 1, 1.5f}}));
	CHECK(!tallEnough({{0, 0, 0}, {50, 50, 1.4f}}));
}

EI_TEST_CASE(testCameraFadeSegment, "camera fade occlusion tests") {
	const Box b{{0, 0, 0}, {2, 2, 2}};
	CHECK(segmentHitsBox(b, {-5, 1, 1}, {5, 1, 1}));
	CHECK(!segmentHitsBox(b, {-5, 3, 1}, {5, 3, 1}));
	CHECK(!segmentHitsBox(b, {-5, 1, 1}, {-1, 1, 1}));  // stops short
	CHECK(segmentHitsBox(b, {1, 1, 5}, {1, 1, 1}));     // straight down, parallel axes
	CHECK(contains(b, {1, 1, 1}));
	CHECK(!contains(b, {3, 1, 1}));
	const Vec3 v0{0, -1, -1}, v1{0, 1, -1}, v2{0, 0, 1};
	CHECK(segmentHitsTriangle({-1, 0, 0}, {1, 0, 0}, v0, v1, v2));
	CHECK(segmentHitsTriangle({1, 0, 0}, {-1, 0, 0}, v0, v1, v2));  // from behind
	CHECK(!segmentHitsTriangle({-1, 5, 0}, {1, 5, 0}, v0, v1, v2));
	CHECK(!segmentHitsTriangle({-3, 0, 0}, {-1, 0, 0}, v0, v1, v2));  // stops short
}

EI_TEST_CASE(testCameraFadeNumbers, "camera fade easing and dither") {
	// Full range in 0.25 s, in either direction, never past its goal.
	CHECK(std::fabs(step(0.0f, Alpha, FadeTime) - Alpha) < 1e-5f);
	CHECK(std::fabs(step(Alpha, 0.0f, FadeTime / 2) - Alpha / 2) < 1e-5f);
	CHECK(step(0.6f, Alpha, 10.0f) == Alpha);
	CHECK(step(0.1f, 0.0f, 10.0f) == 0.0f);
	// Objects past 255 keep their number through the colour bytes.
	for (int id : {0, 1, 255, 256, 1023, 4097, 65535}) CHECK(objectFromColor(objectColor(id)) == id);
	CHECK(texel(0.0f) == 0);
	CHECK(texel(1.0f) == 255);
	// A fade drops that share of the 16 pixels; 0 drops none.
	int dropped = 0;
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 4; ++x) dropped += ditherDrops(x, y, Alpha) ? 1 : 0;
	CHECK(dropped == 10);
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 4; ++x) CHECK(!ditherDrops(x, y, 0.0f));
}
