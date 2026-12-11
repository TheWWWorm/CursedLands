// UnitFog (game/unit_fog.gd) and the GameUnit / World sight helpers it reads:
// expected values derived by hand from the GDScript.
#include "../EIFormats_fog.h"
#include "ei_test.h"

#include <cmath>

EI_TEST_CASE(testFogRange, "unit fog range") {
	using namespace ei::fog;
	// darkness: 1 before 8 h, 0 by day, a quarter an hour after 20 h.
	CHECK(near(darkness(3.0f), 1.0f) && near(darkness(8.0f), 0.0f) && near(darkness(12.0f), 0.0f) && near(darkness(20.0f), 0.0f));
	CHECK(near(darkness(22.0f), 0.5f) && near(darkness(23.9f), 0.975f) && near(darkness(26.0f), 1.0f));
	CHECK(near(weatherFactor(true), 0.9f) && near(weatherFactor(false), 1.0f));
	// Night sight 100 keeps full sight in the dark; 50 halves it; rain x 0.9.
	CHECK(near(sightFactor(0.0f, 50.0f, 1.0f), 1.0f) && near(sightFactor(1.0f, 100.0f, 1.0f), 1.0f) && near(sightFactor(1.0f, 50.0f, 0.9f), 0.45f));
	CHECK(near(sightFactor(0.5f, 20.0f, 1.0f), 0.6f));
	// GitHub #128: the perception reach, max(sight x factor, life); the original hides a wolf about 13 m from a
	// 13 m hero by day and night (night sight 100), and 11.7 m in rain. The server's 2 x that + 5 is not drawn.
	CHECK(near(range(13.0f, 1.0f, 0.0f), 13.0f) && near(range(13.0f, sightFactor(1.0f, 100.0f, 1.0f), 0.0f), 13.0f));
	CHECK(near(range(13.0f, sightFactor(0.0f, 100.0f, weatherFactor(true)), 0.0f), 11.7f));
	CHECK(near(range(15.0f, 0.2f, 10.0f), 10.0f) && near(range(20.0f, 0.5f, 3.0f), 10.0f));
	// PAR-93ec8fc: an AI unit attacks within 1.05 x its sight range; a 13 m sight halved at night reaches 6.825 m.
	CHECK(!outOfSightRange(13.6f, 13.0f) && outOfSightRange(13.7f, 13.0f) && !outOfSightRange(0.0f, 0.0f));
	CHECK(outOfSightRange(7.0f, range(13.0f, sightFactor(1.0f, 50.0f, 1.0f), 0.0f)) && !outOfSightRange(6.8f, range(13.0f, 0.5f, 0.0f)));
	// Per target: a crawling one shows at half the reach, a kneeling one at three quarters, a caster at 1.5 times;
	// the life sense still reaches it.
	CHECK(near(reach(13.0f, 1.0f, 1.0f, 0.0f), 13.0f) && near(reach(13.0f, 0.5f, 1.0f, 0.0f), 6.5f) && near(reach(13.0f, 0.75f, 1.0f, 0.0f), 9.75f));
	CHECK(near(reach(13.0f, 1.5f, 1.0f, 0.0f), 19.5f) && near(reach(13.0f, 0.5f, 1.0f, 8.0f), 8.0f) && near(reach(13.0f, 1.0f, 0.5f, 0.0f), 6.5f));
	// eye_z: 1.8 x half height, x 0.2 dead / crawling, x 0.7 kneeling.
	CHECK(near(eyeOffset(1.0f, false, false), 1.8f) && near(eyeOffset(1.0f, true, false), 0.36f) && near(eyeOffset(1.0f, false, true), 1.26f));
	// Life sense x the target's detect, only on the living.
	CHECK(lifeSees(10.0f, 0.5f, 4.9f, false) && !lifeSees(10.0f, 0.5f, 5.0f, false) && !lifeSees(10.0f, 1.0f, 1.0f, true) && !lifeSees(0.0f, 1.0f, 0.1f, false));
}

EI_TEST_CASE(testFogNoticedAtAnyRange, "unit fog tests a noticed unit beyond the range, within the relevance radius") {
	const float r = ei::fog::relevance(40.0f);
	CHECK(r == 85.0f);
	CHECK(ei::fog::eyeTests(10.0f, 40.0f, false, r));
	CHECK(!ei::fog::eyeTests(50.0f, 40.0f, false, r));
	CHECK(!ei::fog::eyeTests(40.0f, 40.0f, false, r));
	CHECK(ei::fog::eyeTests(50.0f, 40.0f, true, r));
	// CL-559: no farther (before: a noticed unit at any range).
	CHECK(ei::fog::eyeTests(84.0f, 40.0f, true, r));
	CHECK(!ei::fog::eyeTests(85.0f, 40.0f, true, r) && !ei::fog::eyeTests(300.0f, 40.0f, true, r));
}

EI_TEST_CASE(testFogRays, "unit fog rays") {
	using namespace ei::fog;
	// Looking along +x from (0, 0): sides are (0, -1) / (0, 1) (orthogonal of (1, 0) is (0, -1)).
	const auto rays = bodyRays(0.0f, 0.0f, 1.8f, 0.4f, 10.0f, 0.0f, 1.5f, 0.6f);
	CHECK(near(rays[0].a.y, 0.2f) && near(rays[0].b.y, 0.6f) && near(rays[1].a.y, -0.2f) && near(rays[1].b.y, -0.6f));
	CHECK(near(rays[0].a.z, 1.8f) && near(rays[0].b.z, 1.5f) && near(rays[0].b.x, 10.0f));
	CHECK(near(rays[2].b.x, 9.4f) && near(rays[3].b.x, 10.6f) && near(rays[2].a.x, 0.0f) && near(rays[3].b.y, 0.0f));
	// terrain_ray: a 2 m ridge at x = 5 hides a 1 m high ray, not a 3 m one.
	const auto ridge = [](float x, float) { return std::fabs(x - 5.0f) < 0.6f ? 2.0f : 0.0f; };
	CHECK(!terrainClear({{0.0f, 0.0f, 1.0f}, {10.0f, 0.0f, 1.0f}}, ridge));
	CHECK(terrainClear({{0.0f, 0.0f, 3.0f}, {10.0f, 0.0f, 3.0f}}, ridge));
	// The end points themselves are not tested (the eye may stand in a dip).
	CHECK(terrainClear({{0.0f, 0.0f, -1.0f}, {0.4f, 0.0f, -1.0f}}, ridge));
	CHECK(terrainClear({{0.0f, 0.0f, 1.0f}, {10.0f, 0.0f, 1.0f}}, nullptr));
}

EI_TEST_CASE(testFogFade, "unit fog fades a unit in over a second and out over a tenth") {
    using namespace ei::fog;
    // GitHub #172: a unit the fog lets go appears over a game second; one it takes goes over 0.1 s.
    float s = 0.0f;
    for (int i = 0; i < 5; ++i) s = fadeStep(s, false, 0.1f);
    CHECK(std::fabs(s - 0.5f) < 1e-5f);
    for (int i = 0; i < 6; ++i) s = fadeStep(s, false, 0.1f);
    CHECK(s == 1.0f);
    CHECK(std::fabs(fadeStep(1.0f, true, 0.05f) - 0.5f) < 1e-5f);
    CHECK(fadeStep(1.0f, true, 0.1f) == 0.0f);
    CHECK(fadeStep(0.0f, true, 1.0f) == 0.0f);
    // Game speed scales the step: a doubled clock appears in half the real time.
    CHECK(std::fabs(fadeStep(0.0f, false, 2.0f * 0.25f) - 0.5f) < 1e-5f);
    CHECK(fadeStep(0.3f, false, -1.0f) == 0.3f);
}
