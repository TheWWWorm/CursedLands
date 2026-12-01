// The AI's sight ray through object spans (game/nav_grid.gd ray /
// _raster_box / _footprint_of); the values are worked out by hand from the
// GDScript.
#include "../EIFormats_sight.h"
#include "ei_test.h"

#include <cmath>
#include <cstring>

using namespace ei;

EI_TEST_CASE(testSightSpans, "sight ray through crowns and trunks") {
	// from_figure: one variant's centre / min / max as stored.
	Fig f;
	f.n = 1;
	f.data.assign(80, 0);
	const float box[9] = {1, 2, 3, -1, -2, -3, 4, 5, 6};
	std::memcpy(f.data.data() + 40, box, sizeof box);
	const sight::Box b = sight::figBox(f, {});
	CHECK(b.valid && b.centre.y == 2.0f && b.min.z == -3.0f && b.max.x == 4.0f);
	CHECK(!sight::figBox(Fig{}, {}).valid);

	// A crown alone, 2 x 2 m from 2 to 4 m up at (10, 10): a level ray at 3 m
	// along y = 10 crosses its cells at x 9, 9.5, 10 and 10.5: 0.99^4.
	sight::Spans crown;
	crown.addObject({{{-1, -1, 2}, {1, 1, 4}, sight::KindCrown}}, Quat{}, {10, 10, 0});
	CHECK(crown.objects() == 1 && crown.cells() == 16);
	CHECK(near(crown.ray({5, 10, 3}, {15, 10, 3}), 0.99f * 0.99f * 0.99f * 0.99f));
	CHECK(crown.ray({5, 10, 5}, {15, 10, 5}) == 1.0f && crown.ray({5, 10, 3}, {5, 10, 3}) == 1.0f);
	// No span below the crown: a ray at 1 m passes.
	CHECK(crown.ray({5, 10, 1}, {15, 10, 1}) == 1.0f);

	// A trunk under it: its four cells keep one span from the ground to the
	// crown's top of kind 0 (the trunk's top face lowers the kind), so a ray
	// through them stops at 0.0001; one through the crown's edge row still 0.99^4.
	sight::Spans tree;
	tree.addObject({{{-0.2f, -0.2f, 0}, {0.2f, 0.2f, 2}, sight::KindSolid}, {{-1, -1, 2}, {1, 1, 4}, sight::KindCrown}}, Quat{}, {10, 10, 0});
	const std::vector<sight::Span>* trunk = tree.at(20, 20);
	CHECK(trunk && trunk->size() == 1 && trunk->front().kind == sight::KindSolid && trunk->front().bottom == 0.0f && near(trunk->front().top, 4));
	CHECK(tree.ray({5, 10, 3}, {15, 10, 3}) == 0.0001f && tree.ray({5, 9.75f, 3}, {15, 9.75f, 3}) == 0.0001f);
	CHECK(near(tree.ray({5, 9.25f, 3}, {15, 9.25f, 3}), 0.99f * 0.99f * 0.99f * 0.99f));

	// Turned a quarter about z, a 4 x 0.5 m crown runs along y instead of x.
	sight::Spans turned;
	const float s = std::sqrt(0.5f);
	turned.addObject({{{-2, -0.25f, 2}, {2, 0.25f, 4}, sight::KindCrown}}, Quat{s, 0, 0, s}, {10, 10, 0});
	CHECK(turned.ray({10.1f, 5, 3}, {10.1f, 15, 3}) < turned.ray({5, 10.1f, 3}, {15, 10.1f, 3}));
	CHECK(near(turned.ray({10.1f, 5, 3}, {10.1f, 15, 3}), std::pow(0.99f, 8.0f), 1e-4f));
}
