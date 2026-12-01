// gfx_ground_contact (game/fx/ground_contact.gd, ground_contact_shader.gd):
// the band, the weight and shade, the noise, the strength and the wall fold.
#include "../EIFormats_contact.h"
#include "ei_test.h"

#include <cmath>

EI_TEST_CASE(testContactBand, "ground contact band") {
	using namespace ei::contact;
	// An upright 2 m post: 0.25 m; a 0.04 m slab: 0.01 m; a 6 m wall: 0.4 m.
	const ei::Quat upright{};
	CHECK(near(band({0.3f, 0.3f, 2.0f}, upright), 0.25f) && near(band({3.0f, 3.0f, 0.04f}, upright), 0.01f) && near(band({1, 1, 6}, upright), 0.4f));
	// Laid on its side (90 degrees about x) the post's band is its depth's.
	const float h = std::sqrt(0.5f);
	CHECK(near(band({0.3f, 0.3f, 2.0f}, {h, h, 0, 0}), 0.3f * 0.125f, 1e-4f));
	CHECK(floorPart("Base01") && floorPart("base") && !floorPart("wall") && !floorPart("crownbase"));
}

EI_TEST_CASE(testContactWeight, "ground contact weight") {
	using namespace ei::contact;
	// At the ground: the full weight and the deepest shade (0.7).
	const auto a = weight(0.0f, 0.25f, 0.0f, 0.5f, 0.0f, 0.0f);
	CHECK(near(a[0], 1.0f) && near(a[1], 0.7f));
	// Reach = band x facing 0.75 x (0.5 + 0.8 x noise) x material 0.85 for
	// a vertical face on bare ground: 0.25 x 0.75 x 0.9 x 0.85 = 0.1434 m.
	const float reach = 0.25f * 0.75f * 0.9f * 0.85f;
	CHECK(near(weight(reach, 0.25f, 0.0f, 0.5f, 0.0f, 0.0f)[0], 0.0f) && weight(reach * 0.5f, 0.25f, 0.0f, 0.5f, 0.0f, 0.0f)[0] > 0.99f);
	CHECK(weight(reach * 0.9f, 0.25f, 0.0f, 0.5f, 0.0f, 0.0f)[0] > 0.0f && weight(reach * 0.9f, 0.25f, 0.0f, 0.5f, 0.0f, 0.0f)[0] < 1.0f);
	// Upward faces and grass reach further; the shade is gone by 0.15 m and 0.6 bands.
	CHECK(weight(0.16f, 0.25f, 1.0f, 0.5f, 1.0f, 0.0f)[0] > 0.9f && near(weight(0.2f, 0.25f, 0.0f, 0.5f, 0.0f, 0.0f)[1], 1.0f));
	// Grass, from the broad colour.
	CHECK(near(grass(0.2f, 0.4f, 0.1f), 1.0f) && near(grass(0.5f, 0.5f, 0.5f), 0.0f) && grass(0.3f, 0.32f, 0.2f) > 0.0f);
}

EI_TEST_CASE(testContactNoiseStrength, "ground contact noise and strength") {
	using namespace ei::contact;
	float lo = 1.0f, hi = 0.0f;
	for (int i = 0; i < 400; ++i) {
		const float n = noise(float(i % 20) * 0.37f, float(i / 20) * 0.41f);
		lo = std::min(lo, n);
		hi = std::max(hi, n);
	}
	CHECK(lo >= 0.0f && hi <= 1.0f && hi - lo > 0.5f && noise(3.3f, -7.1f) == noise(3.3f, -7.1f));
	CHECK(near(noise1(5.0f, 9.0f), noise1(5.0f, 9.0f)) && noise1(5.0f, 9.0f) >= 0.0f && noise1(5.0f, 9.0f) <= 1.0f);
	// 0.7 near, nothing past 45 m; a floor's top face keeps its own look.
	CHECK(near(strength(5.0f, false, 0.0f, 0.0f, 0.25f, 5.0f), 0.7f) && strength(46.0f, false, 0.0f, 0.0f, 0.25f, 5.0f) == 0.0f);
	CHECK(strength(5.0f, true, 1.0f, 0.0f, 0.25f, 5.0f) == 0.0f && near(strength(5.0f, true, 0.0f, 0.0f, 0.25f, 5.0f), 0.7f));
	// Above 2.5 bands, a band under the ground and at the water line: none.
	CHECK(strength(5.0f, false, 0.0f, 0.7f, 0.25f, 5.0f) == 0.0f && strength(5.0f, false, 0.0f, -0.3f, 0.25f, 5.0f) == 0.0f);
	CHECK(strength(5.0f, false, 0.0f, 0.0f, 0.25f, 0.02f) == 0.0f && strength(5.0f, false, 0.0f, -0.1f, 0.25f, 5.0f) > 0.0f);
	// A wall facing +x samples the ground 0.2 m out at a rise of 0.2 m.
	const ei::Vec2 f = fold({10.0f, 4.0f}, {1.0f, 0.0f, 0.0f}, 0.2f);
	CHECK(near(f.x, 10.2f) && near(f.y, 4.0f));
	const ei::Vec2 g = fold({10.0f, 4.0f}, {0.0f, 0.0f, 1.0f}, 0.2f);
	CHECK(near(g.x, 10.0f) && near(g.y, 4.0f));
}
