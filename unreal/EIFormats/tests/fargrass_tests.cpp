// gfx_grass far field (game/fx/far_grass.gd): the nested roots, the tile
// plan, the blade mesh and the vertex program's visibility.
#include "../EIFormats_fargrass.h"
#include "ei_test.h"

#include <cmath>
#include <set>

using namespace ei::fargrass;

EI_TEST_CASE(testFarGrassNesting, "far grass nested roots") {
	const uint32_t seed = ei::grass::mapSeed("zone1");
	CHECK(contains({0, 0, 2}, {3, 1, 0}) && !contains({0, 0, 2}, {4, 1, 0}) && !contains({3, 1, 0}, {0, 0, 2}) && contains({5, 5, 1}, {5, 5, 1}));
	// A level-z tile's root is a fine cell inside it, and keeps membership >= z.
	for (int z = 0; z <= 3; ++z) {
		const Key k{1, 2, z};
		for (int i = 0; i < 40; ++i) {
			const auto c = rootCell(seed, k, i, (i * 7) % 40);
			const int side = Cells << z;
			CHECK(c[0] >= k.x * side && c[0] < (k.x + 1) * side && c[1] >= k.y * side && c[1] < (k.y + 1) * side);
			CHECK(membership(seed, c[0], c[1]) >= z);
		}
	}
	// One fine root in four keeps level 1, one in sixteen level 2.
	int one = 0, two = 0;
	for (int y = 0; y < 64; ++y)
		for (int x = 0; x < 64; ++x) {
			const int m = membership(seed, x, y);
			one += m >= 1;
			two += m >= 2;
		}
	CHECK(one == 64 * 64 / 4 && two == 64 * 64 / 16);
	// The coarse tile's roots are exactly the fine tiles' members.
	std::set<std::pair<int, int>> coarse, fine;
	for (int i = 0; i < Cells * Cells; ++i) {
		const auto c = rootCell(seed, {0, 0, 1}, i % Cells, i / Cells);
		coarse.insert({c[0], c[1]});
	}
	for (int t = 0; t < 4; ++t)
		for (int i = 0; i < Cells * Cells; ++i) {
			const auto c = rootCell(seed, {t & 1, t >> 1, 0}, i % Cells, i / Cells);
			if (membership(seed, c[0], c[1]) >= 1) fine.insert({c[0], c[1]});
		}
	CHECK(coarse == fine && coarse.size() == size_t(Cells * Cells));
}

EI_TEST_CASE(testFarGrassPlan, "far grass plan, mesh and fade") {
	// A 384 m map: tiles at the bias level within 96 m of the focus, one coarser beyond.
	const Plan p = plan({100, 100}, 384, 384, 400.0f);
	CHECK(p.root == 4 && p.bias <= 1 && int(p.tiles.size()) <= MaxTiles && !p.tiles.empty());
	CHECK(p.tiles.front().z == p.bias && contains(p.tiles.front(), {4, 4, 0}));
	int area = 0;
	for (const Key& k : p.tiles) {
		CHECK(k.z == p.bias || k.z == p.bias + 1);
		area += 1 << (2 * k.z);
	}
	CHECK(area == 16 * 16);  // the whole map, no tile twice
	// A huge map coarsens everywhere instead of truncating.
	const Plan big = plan({100, 100}, 3072, 3072, 4000.0f);
	CHECK(big.bias > 0 && int(big.tiles.size()) <= MaxTiles);
	// Beyond the range nothing is planned.
	CHECK(plan({100, 100}, 384, 384, 30.0f).tiles.size() < p.tiles.size());
	const Mesh m = mesh();
	CHECK(m.positions.size() == 54 && m.indices.size() == 54 && near(m.positions[2].z, 0.66f) && m.uv[2].y == 1.0f && m.uv[0].y == 0.0f);
	CHECK(near(std::hypot(m.positions[2].x, m.positions[2].y), 0.26f) && std::fabs(m.normals[0].z) < 0.5f);
	// CL-989: cover at least half the cell in top-down projected blade
	// area, with all vertices inside the patch's tested support ring.
	float areaXY = 0;
	for (size_t i = 0; i < m.positions.size(); i += 3) {
		const auto& a = m.positions[i];
		const auto& b = m.positions[i + 1];
		const auto& c = m.positions[i + 2];
		areaXY += 0.5f * std::fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
	}
	for (const auto& v : m.positions) CHECK(std::hypot(v.x, v.y) <= Footprint);
	CHECK(areaXY >= 0.5f * Spacing * Spacing);
	// Visible from 36 m, fine-only roots gone from 96 m, everything at the fog end.
	// CL-989: the high tactical eye must not thin the top of the field.
	CHECK(fade(48.0f, 98.0f, 0, 100.0f, 300.0f) == 1.0f);
	const float half = fade(28.0f, 88.0f, 0, 100.0f, 300.0f);
	CHECK(std::fabs(half * half - 0.5f) < 0.0001f);
	CHECK(fade(20.0f, 20.0f, 3, 100.0f, 300.0f) == 0.0f && fade(40.0f, 40.0f, 0, 100.0f, 300.0f) == 1.0f);
	CHECK(fade(100.0f, 100.0f, 0, 100.0f, 300.0f) == 0.0f && fade(100.0f, 100.0f, 1, 100.0f, 300.0f) == 1.0f);
	CHECK(fade(300.0f, 300.0f, 2, 100.0f, 300.0f) == 0.0f && fade(280.0f, 280.0f, 2, 100.0f, 300.0f) == 1.0f);
}

// AUD-1cb5b21 (far_grass.gd _commit_ready): a parent and its child tile are never shown together, and the area never
// goes bare: children wait hidden until all of the parent's planned children are built, then show as the parent goes.
EI_TEST_CASE(testFarGrassPublication, "far grass publishes a replacement group together") {
	using namespace ei::fargrass;
	const Key parent{2, 3, 1};
	const std::vector<Key> children{{4, 6, 0}, {5, 6, 0}, {4, 7, 0}, {5, 7, 0}};
	const Key far{20, 20, 0};
	const auto has = [](const std::vector<Key>& v, const Key& k) { return std::find(v.begin(), v.end(), k) != v.end(); };
	// Refinement, two of four children built: nothing changes (before, each child showed over its shown parent).
	std::map<Key, bool> built{{parent, true}, {children[0], false}, {children[1], false}};
	Publication p = publish(children, built);
	CHECK(p.show.empty() && p.retire.empty());
	// All four built: all four show and the parent retires in the same frame.
	built = {{parent, true}, {children[0], false}, {children[1], false}, {children[2], false}, {children[3], false}};
	p = publish(children, built);
	CHECK(p.show.size() == 4 && p.retire.size() == 1 && has(p.retire, parent));
	// Coarsening: the parent shows at once and the four shown children retire with it.
	built = {{parent, false}, {children[0], true}, {children[1], true}, {children[2], true}, {children[3], true}};
	p = publish({parent}, built);
	CHECK(p.show.size() == 1 && has(p.show, parent) && p.retire.size() == 4);
	// A tile with nothing over it shows at once; a shown tile left by the plan with nothing planned over it retires,
	// and a hidden one never shown is dropped.
	built = {{far, false}, {Key{40, 40, 0}, true}, {Key{60, 60, 0}, false}};
	p = publish({far}, built);
	CHECK(p.show.size() == 1 && has(p.show, far) && p.retire.size() == 2);
	// A shown tile the plan left keeps showing while a planned tile under it still waits hidden.
	built = {{parent, true}, {children[0], false}};
	p = publish({children[0], children[1]}, built);
	CHECK(p.show.empty() && p.retire.empty());
}
