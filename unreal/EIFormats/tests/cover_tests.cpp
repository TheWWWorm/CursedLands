// gfx_grass ground cover (game/fx/biome_cover.gd, biome_cover_mesh.gd): the
// habitat densities, footprints, chunk records and the merged plant geometry,
// on synthetic ground.
#include "../EIFormats_cover.h"
#include "ei_test.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

using namespace ei::cover;
using ei::Vec2;
using ei::Vec3;

namespace {
const std::array<float, 4> Meadow{0.30f, 0.55f, 0.20f, 1.0f}, Soil{0.50f, 0.42f, 0.32f, 1.0f};
// Level ground of one type and colour, optionally tilted (rise per metre along x).
DryAt flat(int type, std::array<float, 4> colour, float slope = 0.0f) {
	return [=](Vec2 p) {
		Land d;
		d.valid = p.x >= 0 && p.y >= 0;
		d.height = 10.0f + slope * p.x;
		const float l = std::sqrt(1.0f + slope * slope);
		d.normal = {-slope / l, 0.0f, 1.0f / l};
		d.type = type;
		d.colour = colour;
		return d;
	};
}
int count(const std::vector<Record>& r, int kind) {
	return int(std::count_if(r.begin(), r.end(), [&](const Record& x) { return x.kind == kind; }));
}
}  // namespace

EI_TEST_CASE(testCoverHabitat, "ground cover habitat densities and footprints") {
	Land meadow;
	meadow.valid = true;
	meadow.type = 0;
	meadow.colour = Meadow;
	// Flowers only on green meadow in a patch, thinned under trees; caves keep only stones.
	auto w = weights("gipat", meadow, {0, 0, 0}, {1, 0, 0});
	CHECK(near(w[Flower], 0.85f) && w[Dry] == 0.0f && w[Leaf] == 0.0f && near(w[Stone], 0.0125f));
	w = weights("gipat", meadow, {1, 0, 0}, {1, 0, 0});
	CHECK(near(w[Flower], 0.85f * 0.2f) && near(w[Leaf], 0.9f) && near(w[Twig], 0.035f));
	CHECK(weights("cave", meadow, {1, 0, 0}, {1, 0, 0})[Flower] == 0.0f && weights("cave", meadow, {1, 0, 0}, {1, 0, 0})[Stone] > 0.0f);
	// Land tufts on dry, non-green ground; bushes on rough ground; ingos litter is sparser.
	Land dryGround = meadow;
	dryGround.type = 5;
	dryGround.colour = Soil;
	w = weights("suslanger", dryGround, {0, 0, 0}, {0, 0, 0});
	CHECK(near(w[Dry], 0.8f) && near(w[Bush], 0.008f) && near(w[Stone], 0.06f) && w[Leaf] == 0.0f);
	CHECK(near(weights("ingos", meadow, {1, 1, 0}, {0, 0, 0})[Leaf], 0.25f));
	Land snow = meadow;
	snow.type = 9;
	w = weights("ingos", snow, {0, 1, 0}, {0.5f, 0, 0});
	CHECK(near(w[Dry], 0.11f) && w[Leaf] == 0.0f && near(w[Needles], 0.12f));
	Land road = meadow;
	road.type = 7;
	w = weights("gipat", road, {1, 1, 1}, {1, 0, 0});
	CHECK(std::all_of(w.begin(), w.end(), [](float v) { return v == 0.0f; }));
	// One flower patch per 8 m cell, strongest at its centre.
	const uint32_t seed = ei::grass::mapSeed("zone1");
	float best = 0;
	for (int i = 0; i < 64; ++i) best = std::max(best, patch(seed, {8.0f + float(i % 8), 8.0f + float(i / 8)}).x);
	CHECK(best > 0.5f && patch(seed, {8.5f, 8.5f}).y == patch(seed, {15.5f, 15.5f}).y);
	// Footprints: even ground passes; litter needs its plane, a tuft only 0.12 m.
	CHECK(footprint(flat(0, Meadow), {4, 4}, flat(0, Meadow)({4, 4}), Leaf, 0.2f));
	const DryAt bumpy = [](Vec2 p) {
		Land d = flat(0, Meadow)(p);
		d.height += (p.x > 4.1f) ? 0.05f : 0.0f;
		return d;
	};
	CHECK(!footprint(bumpy, {4, 4}, bumpy({4, 4}), Leaf, 0.2f) && footprint(bumpy, {4, 4}, bumpy({4, 4}), Dry, 0.2f));
	CHECK(footprint(flat(0, Meadow, 0.2f), {4, 4}, flat(0, Meadow, 0.2f)({4, 4}), Leaf, 0.2f));
	CHECK(!footprint(flat(0, Soil), {4, 4}, flat(0, Soil)({4, 4}), Flower, 0.2f));
	CHECK(!footprint(flat(14, Meadow), {4, 4}, flat(14, Meadow)({4, 4}), Stone, 0.1f));
	CHECK(!footprint(flat(0, Meadow), {4, 4}, flat(0, Meadow)({4, 4}), Shell, 0.1f) && footprint(flat(3, Soil), {4, 4}, flat(3, Soil)({4, 4}), Shell, 0.1f));
	// Trees: kinds by template and sway, influence by the nearest of each kind.
	CHECK(treeKind("NAFLTR56", true) == 1 && treeKind("nafltr59", true) == 2 && treeKind("nafltr56", false) == 3 && treeKind("nafltr20", true) == 3 && treeKind("nafltr10", true) == 0);
	Trees trees;
	trees.add({10, 10}, 1);
	trees.add({20, 10}, 3);
	trees.add({0, 0}, 0);
	CHECK(trees.count() == 2 && trees.count(1) == 1 && trees.count(2) == 0);
	const Vec3 at = trees.influence({10.5f, 10});
	CHECK(near(at.x, 1.0f) && at.y == 0.0f && at.z == 0.0f && trees.influence({16, 10}).x == 0.0f && trees.influence({16, 10}).z > 0.0f);
}

EI_TEST_CASE(testCoverBanks, "ground cover banks and shores") {
	Shores shores;
	shores.add({10, 10}, 9.8f, 2);
	shores.add({30, 10}, 9.8f, 1);
	CHECK(shores.points() == 2 && shores.points(2) == 1 && shores.points(1) == 1 && shores.points(3) == 0 && shores.has(1, 1) && shores.has(0, 0) && !shores.has(3, 3));
	const Vec3 n = shores.nearest({12, 10});
	CHECK(near(n.x, 1.0f) && near(n.y, 9.8f) && n.z == 2.0f && std::isinf(shores.nearest({60, 60}).x));
	const uint32_t seed = ei::grass::mapSeed("zone1");
	Land bank;
	bank.valid = true;
	bank.height = 10.0f;
	bank.type = 1;
	// Swamp reeds and cattails near the water, none 0.9 m above it or in caves.
	float reeds = 0, cattails = 0;
	for (int i = 0; i < 64; ++i) {
		const Vec2 p{8.0f + float(i % 8) * 0.5f, 8.0f + float(i / 8) * 0.5f};
		const auto b = bankWeights("gipat", seed, p, bank, {0.5f, 9.8f, 2.0f});
		reeds = std::max(reeds, b[0]);
		cattails = std::max(cattails, b[1]);
		CHECK(b[2] == 0.0f && b[3] == 0.0f);
	}
	CHECK(reeds > 0.5f && cattails > 0.1f);
	CHECK(bankWeights("gipat", seed, {9, 9}, bank, {0.5f, 9.1f, 2.0f})[0] == 0.0f && bankWeights("cave", seed, {9, 9}, bank, {0.5f, 9.8f, 2.0f})[0] == 0.0f);
	// Sea beaches: wrack and shells on level sand.
	Land sand = bank;
	sand.type = 3;
	CHECK(bankWeights("gipat", seed, {9, 9}, sand, {4.0f, 9.8f, 3.0f})[3] > 0.0f && bankWeights("gipat", seed, {9, 9}, bank, {4.0f, 9.8f, 3.0f})[3] == 0.0f);
	// A whole chunk on a swamp bank grows reeds; a far chunk none.
	const auto r = records(seed, "gipat", 1, 1, flat(1, Soil), {}, {}, &shores);
	CHECK(count(r, Reed) > 0 && count(r, Shell) == 0);
	Shores none;
	CHECK(count(records(seed, "gipat", 1, 1, flat(1, Soil), {}, {}, &none), Reed) == 0);
}

EI_TEST_CASE(testCoverRecords, "ground cover chunk records and mesh") {
	const uint32_t seed = ei::grass::mapSeed("zone1");
	Trees trees;
	trees.add({12, 12}, 1);
	const InfluenceAt influence = [&](Vec2 p) { return trees.influence(p); };
	const auto a = records(seed, "gipat", 1, 1, flat(0, Meadow), influence, {}, nullptr);
	const auto b = records(seed, "gipat", 1, 1, flat(0, Meadow), influence, {}, nullptr);
	CHECK(!a.empty() && a.size() == b.size() && count(a, Leaf) > 10);
	std::set<std::pair<float, float>> stones;
	for (size_t i = 0; i < a.size(); ++i) {
		CHECK(a[i].p.x >= 8.0f && a[i].p.x < 16.0f && a[i].p.y >= 8.0f && a[i].p.y < 16.0f);
		CHECK(a[i].p.x == b[i].p.x && a[i].kind == b[i].kind && a[i].angle == b[i].angle);
		CHECK(a[i].scale >= 0.8f && a[i].scale <= 1.15f && a[i].height == 10.0f);
		if (a[i].kind == Stone) stones.insert({a[i].p.x, a[i].p.y});
	}
	// A stone reserves its root.
	for (const Record& r : a)
		if (r.kind == Flower || r.kind == Dry || r.kind == Bush) CHECK(!stones.count({r.p.x, r.p.y}));
	// Scenery boxes over the root and caves leave no plants.
	CHECK(records(seed, "gipat", 1, 1, flat(0, Meadow), influence, [](Vec2, float, float) { return true; }, nullptr).empty());
	const auto cave = records(seed, "cave", 1, 1, flat(1, Soil), influence, {}, nullptr);
	CHECK(std::all_of(cave.begin(), cave.end(), [](const Record& r) { return r.kind == Stone; }));
	// The geometry: a flower is a stem, two leaves and five petals; its colour
	// is mobile, its root is the ground plus 0.008 m and it stands 0.49 m.
	Record flower;
	flower.kind = Flower;
	flower.p = {3, 4};
	flower.height = 2.0f;
	flower.colour = Meadow;
	flower.seed = 0.25f;
	Mesh m = build({flower});
	CHECK(m.positions.size() == 45 && m.indices.size() == 45 && m.colours.size() == 45 && m.roots.size() == 45 && m.seeds.size() == 45);
	CHECK(m.colours[0].a == 1.0f && near(m.roots[0].z, 2.008f) && near(m.roots[0].x, 3.0f) && near(m.roots[0].y, 4.0f) && m.seeds[0] == 0.25f);
	float top = 0;
	for (const Vec3& v : m.positions) top = std::max(top, v.z);
	CHECK(near(top, 2.008f + 0.502f, 0.01f));
	// The distant copy (far_indices): the stem ribbon and the petals as they
	// are, each leaf two triangles; lod_error 0.035 x scale + 0.01 (mobile).
	CHECK(m.farIndices.size() == 33 && m.hasFar() && near(m.lodError, 0.035f * flower.scale + 0.01f, 1e-5f));
	for (const uint32_t i : m.farIndices) CHECK(i < m.positions.size());
	// A fallen leaf lies on a 20% slope, still: litter is not mobile.
	Record leaf = flower;
	leaf.kind = Leaf;
	const float l = std::sqrt(1.04f);
	leaf.normal = {-0.2f / l, 0.0f, 1.0f / l};
	m = build({leaf});
	CHECK(m.positions.size() == 12 && m.colours[0].a == 0.0f);
	for (const Vec3& v : m.positions) CHECK(std::fabs((v.z - 2.008f) - 0.2f * (v.x - 3.0f)) < 0.03f);
	// A reed reaches 1.25 m and bends; a cattail adds its brown head; stones are solid.
	Record reed = flower;
	reed.kind = Reed;
	reed.scale = 1.0f;
	m = build({reed});
	top = 0;
	for (const Vec3& v : m.positions) top = std::max(top, v.z);
	CHECK(m.colours[0].a == 1.0f && top > 3.2f && top < 3.4f);
	reed.kind = Cattail;
	CHECK(build({reed}).positions.size() > m.positions.size());
	Record stone = leaf;
	stone.kind = Stone;
	stone.normal = {0, 0, 1};
	m = build({stone});
	// The authored pebble: 162 shared vertices, 320 triangles; its distant
	// copy's 42 vertices and 80 triangles follow (far_indices only).
	CHECK(m.positions.size() == 162 + 42 && m.indices.size() == 960 && m.colours[0].a == 0.0f);
	CHECK(m.farIndices.size() == 240 && m.hasFar() && near(m.lodError, 0.012f * stone.scale, 1e-5f));
	CHECK(*std::min_element(m.farIndices.begin(), m.farIndices.end()) == 162 && *std::max_element(m.indices.begin(), m.indices.end()) == 161);
	// Shaded by the stone texture's mean: a mid grey-beige, not the record's near white.
	for (const ei::Color& c : m.colours) CHECK(c.r < 0.7f && c.r > 0.4f && c.b < c.r);
	for (const Vec3& v : m.positions) CHECK(std::hypot(v.x - 3.0f, v.y - 4.0f) < 0.13f && v.z > 1.97f && v.z < 2.1f);  // sunk 0.023 m as authored
	// Every kind builds non-empty geometry with unit normals.
	for (int k = 0; k < Kinds; ++k) {
		Record r = flower;
		r.kind = k;
		const Mesh one = build({r});
		CHECK(!one.positions.empty() && one.indices.size() % 3 == 0 && one.farIndices.size() % 3 == 0 && !one.farIndices.empty());
		for (const uint32_t i : one.indices) CHECK(i < one.positions.size());
		for (const uint32_t i : one.farIndices) CHECK(i < one.positions.size());
		for (const Vec3& n : one.normals) CHECK(near(std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z), 1.0f, 0.01f));
	}
}

EI_TEST_CASE(testCoverFamilies, "ground cover atlas family masks") {
	// The remake's 196 verified atlases; Zone1:0 has two bare slots in its first row.
	CHECK(familyCount() == 196);
	const auto zone1 = familyIdentity("03d26c4cfcad95eaac95aaa37ab4ad1044932493585b297f628b5afa6a1c0860");
	CHECK(zone1.size() == 64 && zone1[0] == 0x0f && zone1[1] == 0x0f && zone1[2] == 0);
	CHECK(familyIdentity("0000000000000000000000000000000000000000000000000000000000000000").empty());
	CHECK(familyMasks(ei::Image()).empty());
	// Slots: 8 x 8, rows in the flipped V.
	CHECK(slotOf({0.01f, 0.99f}) == 0 && slotOf({0.99f, 0.99f}) == 7 && slotOf({0.01f, 0.01f}) == 56 && slotOf({0.3f, 0.6f}) == 3 * 8 + 2);
	// Bare share: bilinear over the slot interior (NW bit 0, NE 1, SE 2, SW 3).
	const Vec2 nw{(8.0f + 0.5f) / 512.0f, 1.0f - 8.5f / 512.0f}, se{(56.0f - 0.5f) / 512.0f, 1.0f - 55.5f / 512.0f};
	CHECK(near(bareShare(1, nw), 1.0f, 0.05f) && near(bareShare(1, se), 0.0f, 0.05f) && near(bareShare(4, se), 1.0f, 0.05f));
	CHECK(bareShare(0, nw) == 0.0f && bareShare(15, se) == 1.0f && bareShare(0xf0, nw) == 0.0f);
	CHECK(near(bareShare(1 | 2, {32.0f / 512.0f, 1.0f - 32.0f / 512.0f}), 0.5f, 0.02f));
	// Bare corners fade meadow flowers and tufts; sand corners make a beach.
	Land meadow;
	meadow.valid = true;
	meadow.type = 0;
	meadow.colour = Meadow;
	CHECK(near(weights("gipat", meadow, {0, 0, 0}, {1, 0, 0})[Flower], 0.85f));
	meadow.bare = 0.8f;
	CHECK(weights("gipat", meadow, {0, 0, 0}, {1, 0, 0})[Flower] == 0.0f);
	meadow.bare = 0.5f;
	const float half = weights("gipat", meadow, {0, 0, 0}, {1, 0, 0})[Flower];
	CHECK(half > 0.0f && half < 0.85f);
	const DryAt bareEdges = [](Vec2 p) {
		Land d = flat(0, Meadow)(p);
		d.bare = 0.9f;
		return d;
	};
	CHECK(!footprint(bareEdges, {4, 4}, bareEdges({4, 4}), Flower, 0.2f) && footprint(bareEdges, {4, 4}, bareEdges({4, 4}), Dry, 0.2f));
	Land sand;
	sand.valid = true;
	sand.type = 1;
	sand.height = 10.0f;
	CHECK(!beachSand(sand));
	sand.mask = 0x30;
	CHECK(beachSand(sand) && bankWeights("gipat", ei::grass::mapSeed("zone1"), {9, 9}, sand, {4.0f, 9.8f, 3.0f})[3] > 0.0f);
	const DryAt sandy = [](Vec2 p) {
		Land d = flat(1, Soil)(p);
		d.mask = 0xf0;
		return d;
	};
	CHECK(footprint(sandy, {4, 4}, sandy({4, 4}), Shell, 0.1f));
}

EI_TEST_CASE(testCoverRegions, "ground cover regional sets") {
	// Undead models and the ground-art materials.
	CHECK(undead("UNHUSK") && undead("unmosk03") && undead("unmozo") && !undead("unhuma") && !undead("unmowi"));
	CHECK(regionMaterial(Mushroom) == 3 && regionMaterial(Wet) == 5 && regionMaterial(Moss) == 4 && regionMaterial(Slab) == 1 && regionMaterial(Fern) == 0);
	CHECK(RegionFirst == 14 && RegionEnd == 30 && RegionCount == 16);
	Land rock;
	rock.valid = true;
	rock.type = 2;
	rock.height = 10.0f;
	rock.colour = {0.2f, 0.2f, 0.2f, 1.0f};
	// Outside caves and the Dead City: nothing; in the Dead City only remains near a site.
	Regions plain;
	CHECK(regionWeights(plain, rock, plain.habitat({4, 4}, rock, {}, {}), 1.0f)[Bones - RegionFirst] == 0.0f);
	Regions city;
	city.deadCity = true;
	city.addSite({4, 4});
	auto h = city.habitat({4, 14}, rock, {}, {});
	CHECK(std::isinf(h[0]) && near(h[1], 5.0f) && near(h[3], 0.5f));
	auto w = regionWeights(city, rock, h, 1.0f);
	CHECK(near(w[Bones - RegionFirst], 0.0125f) && near(w[Skull - RegionFirst], 0.0045f) && w[Ash - RegionFirst] == 0.0f && w[Slab - RegionFirst] == 0.0f);
	// A cave: lava 1 m off (ash, no damp), water 3 m off, walls 1 m east and north (a corner).
	Regions cave;
	cave.cave = true;
	cave.addLiquid({12, 10}, 9.0f, true);
	cave.addLiquid({10, 14}, 9.8f, false);
	CHECK(cave.liquids() == 2 && cave.sites() == 0);
	const HeightAt land = [](Vec2 q) { return (q.x > 10.8f || q.y > 10.8f) ? 20.0f : 10.0f; };
	const Vec2 edge = cave.wall({10, 10}, 10.0f, land, {});
	CHECK(near(edge.x, 1.0f) && edge.y == 1.0f);
	h = cave.habitat({10, 10}, rock, land, {});
	CHECK(near(h[0], 1.0f) && near(h[1], -1.0f) && h[2] == 0.0f);
	w = regionWeights(cave, rock, h, 1.0f);
	CHECK(w[Ash - RegionFirst] > 0.5f && w[Crust - RegionFirst] > 0.0f && w[Moss - RegionFirst] == 0.0f && near(w[Slab - RegionFirst], 0.08f));
	CHECK(w[Web - RegionFirst] > 0.0f && w[Lichen - RegionFirst] > 0.0f);
	// Damp: the water 2 m off, no lava.
	Regions wet;
	wet.cave = true;
	wet.addLiquid({10, 13.0f}, 9.8f, false);
	h = wet.habitat({10, 10}, rock, {}, {});
	CHECK(std::isinf(h[0]) && near(h[1], 5.0f) && h[2] > 0.5f);
	w = regionWeights(wet, rock, h, 1.0f);
	CHECK(w[Moss - RegionFirst] > 0.5f && w[Fern - RegionFirst] > 0.1f && w[Mushroom - RegionFirst] > 0.05f && w[Web - RegionFirst] == 0.0f);
	// A wall box blocks the scenery probe too.
	const Blocked box = [](Vec2 q, float, float) { return q.x < 9.6f; };
	CHECK(near(cave.wall({10, 10}, 10.0f, {}, box).x, 0.5f));
	// Records on cave rock by the lava: ash, scoria and the rock set; all tilted litter, ferns mobile.
	std::vector<Record> out;
	const DryAt floor = flat(2, {0.25f, 0.24f, 0.22f, 1.0f});
	Regions lavaCave;
	lavaCave.cave = true;
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 4; ++x) lavaCave.addLiquid({1.0f + 2.0f * float(x), 1.0f + 2.0f * float(y)}, 9.0f, true);
	regionalRecords(7, lavaCave, 0, 0, floor, {}, {}, out);
	// CL-157: no flat ground-art patches (ash, moss, lichen, wet); the raised litter keeps its places.
	CHECK(count(out, Ash) == 0 && count(out, Moss) == 0 && count(out, Lichen) == 0 && count(out, Wet) == 0);
	CHECK(count(out, Scoria) > 5 && count(out, Rubble) > 0 && count(out, Bones) == 0);
	for (const Record& r : out) CHECK(r.kind >= RegionFirst && r.kind < RegionEnd && r.scale >= RegionScales[r.kind - RegionFirst].x - 1e-4f);
	std::vector<Record> again;
	regionalRecords(7, lavaCave, 0, 0, floor, {}, {}, again);
	CHECK(again.size() == out.size());
	std::vector<Record> none;
	regionalRecords(7, Regions{}, 0, 0, floor, {}, {}, none);
	CHECK(none.empty());
	// Every regional kind emits geometry; litter carries no wind, ferns do.
	std::vector<Record> each;
	for (int k = RegionFirst; k < RegionEnd; ++k) {
		Record r;
		r.kind = k;
		r.p = {1, 1};
		r.height = 10;
		r.colour = {0.4f, 0.4f, 0.4f, 1};
		each.push_back(r);
		const Mesh m = build({r});
		CHECK(!m.indices.empty());
		const float mobile = m.colours.empty() ? -1.0f : m.colours[0].a;
		CHECK(mobile == (k == Fern ? 1.0f : 0.0f));
	}
}

namespace {
// A regular 2 m sea grid over [0, 2 * n) at a level, optionally rising along x.
Sea seaGrid(int n, float level, int owner = 3, float rise = 0.0f) {
	Sea sea;
	ei::TerrainMaterial m;
	m.type = 6;
	m.wave = 0.5f;
	m.color.a = 0.5f;
	for (int ty = 0; ty < n; ++ty)
		for (int tx = 0; tx < n; ++tx) {
			Vec3 points[9];
			for (int i = 0; i < 9; ++i) {
				const float x = float(tx * 2 + i % 3), y = float(ty * 2 + i / 3);
				points[i] = {x, y, level + rise * x};
			}
			sea.add(tx, ty, points, owner, m);
		}
	return sea;
}
// Level seabed at 10 m under the sea's mean water.
DryAt seabed(const Sea& sea, std::array<float, 4> colour) {
	return [&sea, colour](Vec2 p) {
		Land d;
		const std::array<float, 4> plane = sea.sample(p);
		if (plane[3] <= 0.0f) return d;
		d.height = 10.0f;
		d.type = 0;
		d.colour = colour;
		d.depth = plane[0] * p.x + plane[1] * p.y + plane[2] - d.height;
		d.valid = d.depth >= 0.12f;
		return d;
	};
}
}  // namespace

EI_TEST_CASE(testCoverSeaBed, "ground cover sea bed") {
	CHECK(Seagrass == 11 && Kelp == 12 && SeaShell == 13 && Kinds == 14 && Kinds <= RegionFirst);
	CHECK(near(Radii[Seagrass], 0.24f) && near(Radii[Kelp], 0.35f) && near(Radii[SeaShell], 0.15f));
	// The mean-water geometry: a regular 8 m grid at 12 m.
	const Sea deep = seaGrid(4, 12.0f);
	CHECK(deep.tiles() == 16 && deep.chunks() == 4 && !deep.jittered() && deep.has(0, 0) && !deep.has(2, 0));
	std::array<float, 4> plane = deep.sample({3.3f, 5.7f});
	CHECK(near(plane[0], 0.0f) && near(plane[1], 0.0f) && near(plane[2], 12.0f) && near(plane[3], 1.0f / 7.5f));
	CHECK(deep.sample({9.0f, 1.0f})[3] == 0.0f && deep.sample({-0.5f, 1.0f})[3] == 0.0f);
	// The ceiling: the lowest vertex less a quarter of the 0.15 m wave drop,
	// over the radius plus three wave heights; off the sea at the grid's edge.
	CHECK(near(deep.ceiling({4, 4}, 0.3f), 12.0f - 0.5f * 0.3f * 0.25f));
	CHECK(std::isinf(deep.ceiling({0.2f, 0.2f}, 0.3f)) && std::isinf(deep.ceiling({20, 20}, 0.1f)));
	// Another sea material next to the root ends the ceiling too.
	Sea mixed = seaGrid(4, 12.0f);
	{
		ei::TerrainMaterial m;
		m.wave = 0.5f;
		Vec3 points[9];
		for (int i = 0; i < 9; ++i) points[i] = {float(4 + i % 3), float(2 + i / 3), 12.0f};
		mixed.add(2, 1, points, 9, m);
	}
	CHECK(std::isinf(mixed.ceiling({4.6f, 3.0f}, 0.3f)) && !std::isinf(mixed.ceiling({1.5f, 6.5f}, 0.1f)));
	// Shore water (type 4): no wave drop, reach 128 / 252 plus the wave.
	{
		Sea shore;
		ei::TerrainMaterial m;
		m.type = 4;
		m.wave = 0.5f;
		for (int ty = 0; ty < 4; ++ty)
			for (int tx = 0; tx < 4; ++tx) {
				Vec3 points[9];
				for (int i = 0; i < 9; ++i) points[i] = {float(tx * 2 + i % 3), float(ty * 2 + i / 3), 12.0f};
				shore.add(tx, ty, points, 1, m);
			}
		CHECK(near(shore.ceiling({4, 4}, 0.3f), 12.0f));
	}
	// A slope along x, and a jittered vertex found by exact containment.
	const Sea slope = seaGrid(2, 11.0f, 3, 0.1f);
	plane = slope.sample({1.4f, 2.2f});
	CHECK(near(plane[0], 0.1f) && near(plane[1], 0.0f) && near(plane[0] * 1.4f + plane[2], 11.14f));
	Sea jitter = seaGrid(2, 12.0f);
	{
		ei::TerrainMaterial m;
		m.wave = 0.5f;
		m.color.a = 0.5f;
		Vec3 points[9];
		for (int i = 0; i < 9; ++i) points[i] = {float(4 + i % 3), float(i / 3), 12.0f};
		points[4] = {5.2f, 1.1f, 12.5f};
		jitter.add(2, 0, points, 3, m);
	}
	CHECK(jitter.jittered());
	plane = jitter.sample({5.2f, 1.1f});
	CHECK(plane[3] > 0.0f && near(plane[0] * 5.2f + plane[1] * 1.1f + plane[2], 12.5f, 0.01f));
	CHECK(near(jitter.sample({1.0f, 1.0f})[2], 12.0f));
	// Records 2 m down: seagrass and kelp, no shells; all under the ceiling.
	std::vector<Record> out;
	seaRecords(7, deep, 0, 0, seabed(deep, Soil), {}, out);
	CHECK(count(out, Seagrass) > 10 && count(out, Kelp) > 0 && count(out, SeaShell) == 0 && int(out.size()) == count(out, Seagrass) + count(out, Kelp));
	for (const Record& r : out) {
		CHECK(r.scale >= 0.25f && r.scale <= 1.15f + 1e-4f && near(r.height, 10.0f));
		CHECK(r.height + r.scale * (r.kind == Kelp ? 1.40f : 0.70f) + 0.03f <= 12.0f - 0.0375f + 1e-4f);
		CHECK(r.p.x > 0.5f && r.p.y > 0.5f);  // the grid's edge has no ceiling
	}
	std::vector<Record> again;
	seaRecords(7, deep, 0, 0, seabed(deep, Soil), {}, again);
	CHECK(again.size() == out.size());
	// 0.8 m down: seagrass and shells in the shallows, no kelp.
	const Sea shallow = seaGrid(4, 10.8f);
	std::vector<Record> shallows;
	seaRecords(7, shallow, 0, 0, seabed(shallow, Soil), {}, shallows);
	CHECK(count(shallows, Seagrass) > 10 && count(shallows, SeaShell) > 0 && count(shallows, Kelp) == 0);
	// 0.3 m down: above the seagrass band.
	const Sea puddle = seaGrid(4, 10.3f);
	std::vector<Record> thin;
	seaRecords(7, puddle, 0, 0, seabed(puddle, Soil), {}, thin);
	CHECK(count(thin, Seagrass) == 0 && count(thin, Kelp) == 0);
	// Scenery, other chunks and the open land block.
	std::vector<Record> none;
	seaRecords(7, deep, 0, 0, seabed(deep, Soil), [](Vec2, float, float) { return true; }, none);
	seaRecords(7, deep, 3, 3, seabed(deep, Soil), {}, none);
	seaRecords(7, Sea{}, 0, 0, seabed(deep, Soil), {}, none);
	CHECK(none.empty());
	// Geometry: blades sway, shells are tilted litter, kelp is twice as tall.
	auto top = [](const Mesh& m) {
		float z = -1e9f;
		for (const Vec3& v : m.positions) z = std::max(z, v.z);
		return z;
	};
	Record grass;
	grass.kind = Seagrass;
	grass.p = {2, 2};
	grass.height = 10;
	grass.colour = {0.4f, 0.4f, 0.3f, 1};
	const Mesh blades = build({grass});
	Record kelp = grass;
	kelp.kind = Kelp;
	const Mesh tall = build({kelp});
	Record shell = grass;
	shell.kind = SeaShell;
	const Mesh shellMesh = build({shell});
	CHECK(!blades.indices.empty() && blades.colours[0].a == 1.0f && tall.colours[0].a == 1.0f && shellMesh.colours[0].a == 0.0f);
	CHECK(top(blades) > 10.5f && top(tall) > top(blades) + 0.4f && top(shellMesh) < 10.25f);
}

EI_TEST_CASE(testCoverPebbles, "ground cover beach pebble models") {
	// create_beach_pebbles.py: four eroded icospheres (Blender subdivisions 3).
	static constexpr float Axes[4][3] = {{0.100f, 0.073f, 0.047f}, {0.084f, 0.075f, 0.042f}, {0.111f, 0.064f, 0.047f}, {0.092f, 0.080f, 0.052f}};
	for (int v = 0; v < 4; ++v) {
		const PebbleModel& m = pebbleModel(v);
		CHECK(m.positions.size() == 162 && m.normals.size() == 162 && m.shade.size() == 162 && m.indices.size() == 960);
		float lo[3] = {1, 1, 1}, hi[3] = {-1, -1, -1};
		for (size_t i = 0; i < m.positions.size(); ++i) {
			const Vec3& p = m.positions[i];
			const float c[3] = {p.x, p.y, p.z};
			for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], c[k]), hi[k] = std::max(hi[k], c[k]);
			const Vec3& n = m.normals[i];
			CHECK(near(std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z), 1.0f, 1e-3f));
			// Smooth normals point out of the stone (its middle 0.024 m up).
			CHECK(n.x * p.x + n.y * (p.y - 0.024f) + n.z * p.z > 0.0f);
			CHECK(m.shade[i] >= 0.89f && m.shade[i] <= 1.11f);
		}
		// Extents: the axes x (1 +- the erosion), the height 2 x axis z round 0.024 m (Godot y up).
		CHECK(hi[0] - lo[0] > 2.0f * Axes[v][0] * 0.9f && hi[0] - lo[0] < 2.0f * Axes[v][0] * 1.15f);
		CHECK(near(hi[1] - lo[1], 2.0f * Axes[v][2], 0.004f) && near((hi[1] + lo[1]) * 0.5f, 0.024f, 0.004f));
		CHECK(hi[2] - lo[2] > 2.0f * Axes[v][1] * 0.9f && hi[2] - lo[2] < 2.0f * Axes[v][1] * 1.15f);
		// Every triangle winds outward.
		for (size_t t = 0; t < m.indices.size(); t += 3) {
			const Vec3 a = m.positions[m.indices[t]], b = m.positions[m.indices[t + 1]], c = m.positions[m.indices[t + 2]];
			const float ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z, wx = c.x - a.x, wy = c.y - a.y, wz = c.z - a.z;
			const float nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;
			CHECK(nx * (a.x + b.x + c.x) + ny * (a.y + b.y + c.y - 0.072f) + nz * (a.z + b.z + c.z) > 0.0f);
		}
	}
	// The variant follows the record's seed (min(seed x 4, 3)); the mottling varies.
	CHECK(&pebbleModel(-1) == &pebbleModel(0) && &pebbleModel(9) == &pebbleModel(3));
	CHECK(pebbleModel(1).positions[40].x != pebbleModel(2).positions[40].x);
	float lo = 2, hi = 0;
	for (float s : pebbleModel(0).shade) lo = std::min(lo, s), hi = std::max(hi, s);
	CHECK(hi - lo > 0.05f);
	// The distant copy: the same stone from the icosahedron split once.
	for (int v = 0; v < 4; ++v) {
		const PebbleModel& far = pebbleFarModel(v);
		CHECK(far.positions.size() == 42 && far.indices.size() == 240 && far.normals.size() == 42);
		CHECK(near(far.positions[0].x, pebbleModel(v).positions[0].x, 1e-6f));  // the icosahedron's corners agree
	}
}

EI_TEST_CASE(testCoverContacts, "ground cover stone contacts") {
	Record stone;
	stone.kind = Stone;
	stone.p = {3, 4};
	stone.height = 2;
	stone.scale = 1.1f;
	stone.seed = 0.3f;
	Record leaf = stone;
	leaf.kind = Leaf;
	// Only stones; draped on the land 0.002 m up; three rings of 16.
	const HeightAt land = [](Vec2 q) { return 2.0f + 0.1f * q.x; };
	ContactMesh m = contacts({stone, leaf}, land);
	CHECK(m.discs == 1 && m.positions.size() == 1 + 16 * 3 && m.indices.size() == 16 * 3 + 16 * 6 * 2);
	CHECK(m.uv.size() == m.positions.size() && m.seeds.size() == m.positions.size() && near(m.seeds[5], 0.3f));
	float reach = 0;
	for (size_t i = 0; i < m.positions.size(); ++i) {
		const Vec3& v = m.positions[i];
		CHECK(near(v.z, 2.0f + 0.1f * v.x + ContactLift, 1e-4f));
		const float d = std::hypot(v.x - 3.0f, v.y - 4.0f);
		reach = std::max(reach, d);
		CHECK(near(std::hypot(m.uv[i].x, m.uv[i].y) * ContactRadius * 1.1f, d, 1e-4f));
	}
	CHECK(near(reach, ContactRadius * 1.1f, 1e-4f));
	for (const uint32_t i : m.indices) CHECK(i < m.positions.size());
	// No land under the rim: no disc; none without stones.
	const HeightAt edge = [](Vec2 q) { return q.x > 3.1f ? std::numeric_limits<float>::quiet_NaN() : 2.0f; };
	m = contacts({stone, stone}, edge);
	CHECK(m.discs == 0 && m.positions.empty() && m.indices.empty());
	CHECK(contacts({leaf}, land).discs == 0);
}

namespace {
// A level 32 m land grid (16 x 16 tiles) of one tile code at 10 m, optionally rising along x.
ei::transitions::LandGrid landGrid(int code, float rise = 0.0f) {
	ei::transitions::LandGrid g;
	g.width = g.height = 16;
	const int gw = g.gridW();
	for (int y = 0; y < gw; ++y)
		for (int x = 0; x < gw; ++x) {
			g.xy.push_back({float(x), float(y)});
			g.heights.push_back(10.0f + rise * float(x));
			g.normals.push_back({0, 0, 1});
		}
	g.codes.assign(size_t(g.width) * g.height, code);
	return g;
}
}  // namespace

EI_TEST_CASE(testCoverMounds, "ground cover snow mounds") {
	using namespace ei::cover::mounds;
	std::vector<int32_t> types(128, 0);
	types[64 + 5] = 3;
	types[64 + 7] = 9;
	types[64 + 8] = 12;
	const auto sandy = landGrid(64 + 5);
	const auto snowy = landGrid(64 + 7);
	const auto packed = landGrid(64 + 8);
	for (const char* biome : {"suslanger", "ingos", "cave", "gipat", "unknown"}) {
		const auto noPiles = kinds(sandy, types, biome);
		CHECK(std::all_of(noPiles.begin(), noPiles.end(), [](uint8_t kind) { return kind == None; }));
		CHECK(records(9, false, 1, 1, sandy, noPiles, {}, {}).empty());
	}
	CHECK(kinds(snowy, types, "ingos")[0] == Snow && kinds(snowy, types, "gipat")[0] == None);
	CHECK(kinds(packed, types, "cave")[0] == Snow && kinds(packed, types, "suslanger")[0] == None);
	const std::vector<uint8_t> k = kinds(snowy, types, "ingos");
	CHECK(kindAt(snowy, k, 3, 3) == Snow && kindAt(snowy, k, -1, 3) == None && kindAt(snowy, k, 32, 3) == None);
	// The dome: its height at the centre, nothing past the wobbling rim.
	CHECK(near(rise({0, 0}, 0.6f, 0.08f, 1.0f), 0.08f) && rise({0.9f, 0}, 0.6f, 0.08f, 1.0f) == 0.0f && rise({0, 0.3f}, 0.6f, 0.08f, 1.0f) > 0.0f);
	// Footprints: level and dry; steep land, water, scenery, another kind or the edge reject.
	const WaterAt dry = [](int, int) { return -std::numeric_limits<float>::infinity(); };
	std::vector<Triangle> t = footprint(snowy, k, {12.3f, 12.6f}, 0.8f, dry, {});
	CHECK(t.size() >= 8);
	for (const Triangle& tri : t) CHECK(tri.side == 0 || tri.side == 1);
	CHECK(footprint(sandy, kinds(sandy, types, "ingos"), {12.3f, 12.6f}, 0.8f, dry, {}).empty());
	CHECK(footprint(snowy, k, {1.2f, 12.6f}, 0.8f, dry, {}).empty());
	CHECK(footprint(snowy, k, {12.3f, 12.6f}, 0.8f, [](int, int) { return 10.0f; }, {}).empty());
	CHECK(footprint(snowy, k, {12.3f, 12.6f}, 0.8f, dry, [](Vec2, float, float, float) { return true; }).empty());
	const auto steep = landGrid(64 + 7, 1.0f);
	CHECK(footprint(steep, k, {12.3f, 12.6f}, 0.8f, dry, {}).empty());
	std::vector<uint8_t> holed = k;
	holed[size_t(6) * 16 + 6] = None;  // the tile under 12.3, 12.6
	CHECK(footprint(snowy, holed, {12.3f, 12.6f}, 0.8f, dry, {}).empty());
	// Records: at most two a chunk, snow sizes, the same each time; none without kinds.
	int total = 0;
	for (int ky = 1; ky <= 2; ++ky)
		for (int kx = 1; kx <= 2; ++kx) {
			const std::vector<Mound> placed = records(9, false, kx, ky, snowy, k, dry, {});
			CHECK(int(placed.size()) <= MaxMounds && placed.size() == records(9, false, kx, ky, snowy, k, dry, {}).size());
			for (const Mound& m : placed) {
				CHECK(m.radius >= 0.55f && m.radius <= 0.90f && m.height >= 0.14f && m.height <= 0.23f && !m.triangles.empty());
				CHECK(m.p.x >= float(kx) * 8.0f && m.p.x < float(kx + 1) * 8.0f && m.p.y >= float(ky) * 8.0f && m.p.y < float(ky + 1) * 8.0f);
			}
			total += int(placed.size());
		}
	CHECK(total >= 1);
	CHECK(records(9, false, 1, 1, snowy, std::vector<uint8_t>(k.size(), None), dry, {}).empty());
	// The mesh: the land's art, raised by the rise less 0.005 m, capped at 4096 vertices.
	Mound m;
	m.p = {12.3f, 12.6f};
	m.radius = 0.6f;
	m.height = 0.08f;
	m.phase = 0.5f;
	m.triangles = footprint(snowy, k, m.p, m.radius * 1.17f + 0.10f, dry, {});
	const TileArtAt art = [](int tx, int ty, TileArt& out) {
		for (int i = 0; i < 9; ++i) {
			out.uv[size_t(i)] = {0.1f * float(i % 3), 0.1f * float(i / 3)};
			out.colours[size_t(i)] = {0.5f, 0.5f, 0.5f, 1.0f};
		}
		out.atlas = 1;
		return tx >= 0 && ty >= 0;
	};
	const MoundMesh mesh = build({m}, snowy, art);
	const ei::MeshArrays& a = mesh.arrays;
	CHECK(mesh.count == 1 && !a.indices.empty() && a.indices.size() % 3 == 0 && a.positions.size() <= size_t(MaxVertices));
	CHECK(a.normals.size() == a.positions.size() && a.uv.size() == a.positions.size() && a.atlas.size() == a.positions.size());
	CHECK(a.colors.size() == a.positions.size() && mesh.tiles.size() == a.positions.size() && mesh.rises.size() == a.positions.size());
	float top = 0;
	for (size_t i = 0; i < a.positions.size(); ++i) {
		CHECK(near(a.positions[i].z, 10.0f + mesh.rises[i] - 0.005f, 1e-4f) && a.atlas[i] == 1 && near(a.colors[i].r, 0.5f));
		CHECK(a.uv[i].x >= -1e-4f && a.uv[i].x <= 0.2f + 1e-4f && a.normals[i].z > 0.5f);
		CHECK(a.positions[i].x >= mesh.tiles[i].x * 2.0f - 1e-4f && a.positions[i].x <= mesh.tiles[i].x * 2.0f + 2.0f + 1e-4f);
		top = std::max(top, mesh.rises[i]);
	}
	CHECK(top > 0.07f && top <= 0.08f * 1.33f);
	for (const uint32_t i : a.indices) CHECK(i < a.positions.size());
	// No art (a missing sector): nothing to draw.
	CHECK(build({m}, snowy, [](int, int, TileArt&) { return false; }).arrays.indices.empty());
}
