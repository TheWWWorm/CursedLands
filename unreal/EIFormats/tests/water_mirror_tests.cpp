#include "../EIFormats_water_mirror.h"
#include "ei_test.h"
using namespace ei::watermirror;

namespace {
struct Map {
	int w = 128, h = 128;
	std::vector<float> water = std::vector<float>(size_t(128) * 128, -std::numeric_limits<float>::infinity());
	std::vector<uint8_t> liquid = std::vector<uint8_t>(size_t(128) * 128, 255);
	void pool(int x0, int y0, int x1, int y1, float level, uint8_t ground = 1) {
		for (int y = y0; y < y1; ++y)
			for (int x = x0; x < x1; ++x) {
				water[size_t(y) * w + x] = level;
				liquid[size_t(y) * w + x] = ground;
			}
	}
	Grid grid(float bed = 0.0f) {
		Grid g;
		g.width = w;
		g.height = h;
		g.water = &water;
		g.liquidGround = &liquid;
		g.ground = [bed](float, float) { return bed; };
		return g;
	}
};
}  // namespace

EI_TEST_CASE(testWaterMirrorPlane, "water_reflection.gd _select_plane: the nearest visible level, bounded, with hysteresis") {
	Map m;
	m.pool(60, 60, 70, 70, 2.0f);   // near the eye
	m.pool(90, 60, 120, 100, 5.0f); // broad, farther
	const std::vector<Plane> all;   // no frustum: every tile visible
	// The nearer pool wins over the broader one.
	CHECK(selectPlane(m.grid(), 64, 50, 20, all, None) == 2.0f);
	// Hysteresis: the current plane keeps 1.25 x its weight.
	Map tie;
	tie.pool(42, 64, 44, 66, 1.0f);
	tie.pool(86, 64, 88, 66, 3.0f);
	const float fresh = selectPlane(tie.grid(), 64, 65, 10, all, None);
	CHECK(fresh == 1.0f);
	CHECK(selectPlane(tie.grid(), 64, 65, 10, all, 3.0f) == 3.0f);
	// A pool above the eye, lava and water under the bed do not count.
	Map high;
	high.pool(60, 60, 70, 70, 30.0f);
	CHECK(selectPlane(high.grid(), 64, 64, 20, all, None) == None);
	Map lava;
	lava.pool(60, 60, 70, 70, 2.0f, uint8_t(LavaGround));
	CHECK(selectPlane(lava.grid(), 64, 64, 20, all, None) == None);
	CHECK(selectPlane(m.grid(10.0f), 64, 50, 20, all, None) == None);
	// Beyond Reach nothing is searched.
	Map far;
	far.pool(0, 0, 4, 4, 1.0f);
	CHECK(selectPlane(far.grid(), 120, 120, 10, all, None) == None);
	// A frustum plane facing away from the near pool hides it (x > 75 visible only).
	const std::vector<Plane> right{Plane{-1, 0, 0, 75}};
	CHECK(selectPlane(m.grid(), 64, 50, 20, right, None) == 5.0f);
	// The mirror needs the eye 0.15 m above the plane.
	CHECK(mirrorActive(2.0f, 2.2f) && !mirrorActive(2.0f, 2.1f) && !mirrorActive(None, 9.0f));
	// The styles: Ray traced without the tracer is Mirror; nothing without water effects.
	CHECK(style(0, true, true) == Style::Off && style(2, false, true) == Style::Off);
	CHECK(style(1, true, false) == Style::Natural && style(2, true, true) == Style::Mirror);
	CHECK(style(3, true, true) == Style::RayTraced && style(3, true, false) == Style::Mirror);
	CHECK(!screenSpace(Style::Off) && screenSpace(Style::Natural) && planar(Style::Mirror) && !planar(Style::RayTraced));
}

EI_TEST_CASE(testMirrorHalfwayToGodot, "CL-489 water mirror: the facing reflectance halfway from the physical F0 to Godot's 0.12") {
	using namespace ei::watermirror;
	// Q-66: F0 0.02 -> 0.07 for water (Specular 0.875), 0.008 -> 0.064 for the bog (0.8).
	CHECK(std::abs(mirrorSpecular(WaterSpecular) - 0.875f) < 1e-5f);
	CHECK(std::abs(mirrorSpecular(BogSpecular) - 0.8f) < 1e-5f);
	CHECK(std::abs(0.08f * mirrorSpecular(WaterSpecular) - 0.5f * (0.02f + GodotMirrorFacing)) < 1e-5f);
	CHECK(mirrorSpecular(WaterSpecular) > WaterSpecular && mirrorSpecular(1.0f) <= 1.0f);
}

EI_TEST_CASE(testMirrorReachesWholeMap, "CL-486 water mirror: its reach covers the map and the rim fog from any eye on it") {
	using namespace ei::watermirror;
	// zone1 is 192 m square: from its corner the far corner is 192 m away on each axis, and the fog band 16 m past.
	CHECK(reach(192.0f, 192.0f) >= 192.0f + 16.0f);
	CHECK(std::abs(reachScale(192.0f, 192.0f) * EngineReach - reach(192.0f, 192.0f)) < 1e-3f);
	// The longer side counts; the scale never shrinks the engine's own reach.
	CHECK(reach(64.0f, 256.0f) >= 256.0f + 16.0f && reachScale(1.0f, 1.0f) >= 1.0f);
	// The engine's 20 m alone (scale 1) is what cut the sea off around the camera.
	CHECK(EngineReach < 192.0f);
}
