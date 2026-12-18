// gfx_grass (game/fx/terrain_details.gd): the blade mesh, the land triangle
// sampler and the chunk placement rules, on a synthetic one-sector .mpr.
#include "../EIFormats_grass.h"
#include "../EIFormats_ambient.h"
#include "ei_test.h"

#include <algorithm>
#include <cmath>
#include <cstring>

EI_TEST_CASE(testSampledGrassShadowReach, "responsive path tracing keeps midrange grass shadows with bounded hysteresis") {
	using namespace ei::grass;
	CHECK(sampledShadowChunk(19.0f * 19.0f, PathShadowRange, false, 2.0f));
	CHECK(!sampledShadowChunk(23.0f * 23.0f, PathShadowRange, false, 2.0f));
	CHECK(sampledShadowChunk(23.0f * 23.0f, PathShadowRange, true, 2.0f));
	CHECK(!sampledShadowChunk(27.0f * 27.0f, PathShadowRange, true, 2.0f));
	CHECK(!sampledShadowChunk(19.0f * 19.0f, 12.0f, true, 2.0f));
}

EI_TEST_CASE(testGrassScrollLOD, "CL-989 scrolling grass keeps every blade root and tip when a square changes detail") {
	using namespace ei::grass;
	const auto near = meadowMesh(true), coarse = meadowMesh(false);
	CHECK(coarse.indices.size() < near.indices.size());
	for (int blade = 0; blade < Blades; ++blade) {
		for (float t : {0.f, 1.f}) {
			int matched = 0;
			for (size_t i = 0; i < coarse.uv.size(); ++i) {
				if (coarse.uv[i].x != blade || coarse.uv[i].y != t) continue;
				const size_t j = (blade * BladeRows + int(t) * (BladeRows - 1)) * 2 + matched;
				CHECK(coarse.positions[i].x == near.positions[j].x);
				CHECK(coarse.positions[i].y == near.positions[j].y);
				CHECK(coarse.positions[i].z == near.positions[j].z);
				++matched;
			}
			CHECK(matched == 2);
		}
	}
}

EI_TEST_CASE(testGrassShadowFade, "CL-989 PT grass fades before entry, installation and retirement") {
	using namespace ei::grass;
	CHECK(pathShadowFade(14, 2) == 0);
	CHECK(pathShadowFade(18, 2) == 0.5f);
	CHECK(pathShadowFade(19, 2) < 1);
	for (float threshold : {22.f, 24.f, 26.f}) {
		CHECK(pathShadowFade(threshold, 2) == 1);
		CHECK(pathShadowFade(threshold - 0.01f, 2) > 0.999f);
	}
	for (int step = 0; step < 300; ++step) {
		const float d = step * 0.1f;
		const float change = pathShadowFade(d + 0.1f, 2) - pathShadowFade(d, 2);
		CHECK(change >= 0 && change < 0.019f);
	}
}

EI_TEST_CASE(testGrassContactField, "CL-989 soft grass contact beyond the ray budget and across streamed LODs") {
	using namespace ei::grass;
	ContactField field;
	field.init(256);
	CHECK(field.side == 1024);
	const auto pixel = [&](int x, int y, int c) { return field.pixels[4 * (y * field.side + x) + c]; };
	// A far root 120 m from the origin distributes its weight evenly at a
	// four-texel junction. Empty ground a texel further out is untouched.
	const auto tile = field.clear(96, 48, 24, true);
	field.stamp(tile, 100.0f, 66.0f, 2);
	for (int x : {399, 400})
		for (int y : {263, 264}) CHECK(pixel(x, y, 2) == 64);
	CHECK(pixel(398, 264, 2) == 0);
	// A near chunk can stream in over a still published far tile. Removing
	// one bed (burn, scroll or replacement) must leave the other intact.
	const auto chunk = field.clear(96, 64, 8, false);
	field.stamp(chunk, 100.125f, 66.125f, 0);
	field.stamp(tile, 100.125f, 66.125f, 1);
	CHECK(pixel(400, 264, 0) == 255 && pixel(400, 264, 1) == 255 && pixel(400, 264, 2) == 64);
	field.clear(96, 48, 24, true);
	CHECK(pixel(400, 264, 0) == 255 && !pixel(400, 264, 1) && !pixel(400, 264, 2));
	field.stamp(tile, 100.125f, 66.125f, 2);
	field.clear(96, 64, 8, false);
	CHECK(!pixel(400, 264, 0) && pixel(400, 264, 2) == 255);
	// No writes across tile or map boundaries, even on an oversized parent.
	const auto edge = field.clear(240, 240, 48, true);
	CHECK(edge.w == 64 && edge.h == 64);
	field.stamp(edge, 240, 240, 1);
	CHECK(pixel(960, 960, 1) == 255 && pixel(959, 960, 1) == 0);
	field.init(1024);
	CHECK(field.side == 2048 && field.pixels.size() == 16 * 1024 * 1024);
}

namespace {
using namespace ei;

struct GrassWriter {
	Bytes b;
	GrassWriter& u8(uint8_t v) { b.push_back(v); return *this; }
	GrassWriter& u16(uint16_t v) { u8(uint8_t(v & 0xFF)); return u8(uint8_t(v >> 8)); }
	GrassWriter& u32(uint32_t v) { for (int i = 0; i < 4; ++i) u8(uint8_t(v >> (i * 8))); return *this; }
	GrassWriter& f32(float f) { uint32_t v; std::memcpy(&v, &f, 4); return u32(v); }
};

Bytes grassRes(const std::vector<std::pair<std::string, Bytes>>& files) {
	GrassWriter w;
	w.u32(ResArchive::MAGIC).u32(uint32_t(files.size())).u32(0).u32(0);
	std::vector<uint32_t> offsets;
	for (const auto& f : files) {
		offsets.push_back(uint32_t(w.b.size()));
		w.b.insert(w.b.end(), f.second.begin(), f.second.end());
	}
	const uint32_t table = uint32_t(w.b.size());
	std::string names;
	for (size_t i = 0; i < files.size(); ++i) {
		w.u32(0).u32(uint32_t(files[i].second.size())).u32(offsets[i]).u32(0).u16(uint16_t(files[i].first.size())).u32(uint32_t(names.size()));
		names += files[i].first;
	}
	w.b.insert(w.b.end(), names.begin(), names.end());
	const uint32_t namesLen = uint32_t(names.size());
	std::memcpy(&w.b[8], &table, 4);
	std::memcpy(&w.b[12], &namesLen, 4);
	return w.b;
}

// One flat sector: the left half of its tiles grass (tile 0, type 0), the
// right half tile 1 (type 3, rock).
// A plateau over the west half of the sector and low ground east of it (CL-487): the step falls in one 1 m cell.
std::unique_ptr<Terrain> cliffTerrain() {
	std::vector<int32_t> types(64, 0);
	GrassWriter mp;
	mp.u32(Terrain::MP_MAGIC).f32(65535.0f).u32(1).u32(1).u32(1).u32(512).u32(uint32_t(types.size())).u32(64).u16(0).u16(0).u16(0);
	for (int32_t t : types) mp.u32(uint32_t(t));
	GrassWriter sec;
	sec.u32(Terrain::SEC_MAGIC).u8(0);
	for (int i = 0; i < 33 * 33; ++i) sec.u8(0).u8(0).u16(uint16_t(i % 33 < 16 ? 4000 : 0)).u32((1000u << 22) | (1000u << 11) | 1000u);
	for (int t = 0; t < 256; ++t) sec.u16(0);
	auto arc = ResArchive::fromBytes(grassRes({{"gr.mp", mp.b}, {"gr000000.sec", sec.b}}));
	return arc ? Terrain::load(*arc, "gr") : nullptr;
}
std::unique_ptr<Terrain> grassTerrain() {
	std::vector<int32_t> types(64, 0);
	types[1] = 3;
	GrassWriter mp;
	mp.u32(Terrain::MP_MAGIC).f32(65535.0f).u32(1).u32(1).u32(1).u32(512).u32(uint32_t(types.size())).u32(64).u16(0).u16(0).u16(0);
	for (int32_t t : types) mp.u32(uint32_t(t));
	GrassWriter sec;
	sec.u32(Terrain::SEC_MAGIC).u8(0);
	for (int i = 0; i < 33 * 33; ++i) sec.u8(0).u8(0).u16(0).u32((1000u << 22) | (1000u << 11) | 1000u);
	for (int t = 0; t < 256; ++t) sec.u16(uint16_t((t % 16) < 8 ? 0 : 1));
	auto arc = ResArchive::fromBytes(grassRes({{"gr.mp", mp.b}, {"gr000000.sec", sec.b}}));
	return arc ? Terrain::load(*arc, "gr") : nullptr;
}
}  // namespace

EI_TEST_CASE(testGrassCameraFocus, "grass follows the ground under the sight line") {
	using namespace ei::grass;
	const auto flat = [](float, float) { return 10.0f; };
	// 22 m above the ground looking 45 degrees down: the point 22 m ahead on the ground, not the eye.
	const float d = std::sqrt(0.5f);
	const ei::Vec3 high = cameraFocus({100.0f, 100.0f, 32.0f}, {d, 0.0f, -d}, flat);
	CHECK(std::abs(high.x - 122.0f) < 0.01f && std::abs(high.y - 100.0f) < 0.01f && std::abs(high.z - 10.0f) < 0.01f);
	// A shoulder view, under 4 m: the bed stays round the eye.
	const ei::Vec3 low = cameraFocus({100.0f, 100.0f, 12.0f}, {d, 0.0f, -d}, flat);
	CHECK(low.x == 100.0f && low.y == 100.0f && low.z == 12.0f);
	// Nearly level from high up: bounded, so the bed never runs off to the horizon.
	const ei::Vec3 level = cameraFocus({100.0f, 100.0f, 110.0f}, {0.9998f, 0.0f, -0.02f}, flat);
	CHECK(level.x - 100.0f <= Range + 0.1f);
	// Rising ground ahead shortens the travel.
	const ei::Vec3 hill = cameraFocus({100.0f, 100.0f, 32.0f}, {d, 0.0f, -d}, [](float x, float) { return x > 110.0f ? 20.0f : 10.0f; });
	CHECK(hill.x < 122.0f);
}

EI_TEST_CASE(testGrassMesh, "grass blade mesh") {
	using namespace ei::grass;
	// 14 blades x 8 rows x 2 sides; 7 segments x 2 triangles each. Far: 6 x 4.
	const BladeMesh m = bladeMesh(true);
	CHECK(m.positions.size() == 224 && m.indices.size() == 14 * 7 * 6 && m.uv.size() == 224 && m.shade.size() == 224);
	const BladeMesh f = bladeMesh(false);
	CHECK(f.positions.size() == 48 && f.indices.size() == 6 * 3 * 6);
	// Blade 0: root row at height 0, 0.025 + 0.045 from the centre (Godot +z, EI -y);
	// its tip at 0.68 x (1 - 0.075) up, leaning 0.11 + 0.07 x 0.5 further out.
	CHECK(near(m.positions[0].z, 0.0f) && near(m.positions[0].y, -0.07f) && near(m.uv[0].x, 0.0f) && near(m.shade[0], 0.88f));
	CHECK(near(m.positions[14].z, 0.68f * 0.925f, 1e-4f) && near(m.positions[14].y, -(0.07f + 0.145f), 1e-4f) && near(m.uv[15].y, 1.0f) && near(m.shade[15], 1.0f));
	// The tip narrows to 0.00025 m either side; UV x is the blade index (far LOD: 0, 2, 4...).
	CHECK(near(m.positions[14].x, -0.00025f, 1e-5f) && near(m.positions[15].x, 0.00025f, 1e-5f) && near(m.uv[16].x, 1.0f) && near(f.uv[8].x, 2.0f));
	// green_colour: native greens, not grey boulders or brown paths.
	CHECK(greenColour(0.2f, 0.4f, 0.1f) && !greenColour(0.5f, 0.5f, 0.5f) && !greenColour(0.4f, 0.3f, 0.1f) && !greenColour(0.05f, 0.07f, 0.02f));
	CHECK(grassType(0) && grassType(5) && grassType(11) && !grassType(3) && !grassType(9));
	// The map seed is FNV-1a (weather_wind.gd map_seed): "a" -> 0xe40c292c.
	CHECK(mapSeed("a") == 0xe40c292cu && mapSeed("") == 0x811c9dc5u);
	// The growth field: 0..1, varies over a few tens of metres, fixed per seed.
	float lo = 1.0f, hi = 0.0f;
	for (int i = 0; i < 400; ++i) {
		const float g = growth(7, float(i % 20) * 3.0f, float(i / 20) * 3.0f);
		lo = std::min(lo, g);
		hi = std::max(hi, g);
	}
	CHECK(lo >= 0.0f && hi <= 1.0f && hi - lo > 0.3f && growth(7, 12.3f, 4.5f) == growth(7, 12.3f, 4.5f) && growth(7, 12.3f, 4.5f) != growth(8, 12.3f, 4.5f));
}

EI_TEST_CASE(testGrassPlacement, "grass placement") {
	using namespace ei::grass;
	const auto t = grassTerrain();
	CHECK(t != nullptr);
	if (!t) return;
	const Field field(*t);
	// The sampler finds the flat land triangle: its height, an up normal, atlas 0.
	const Surface s = field.sample(3.3f, 5.7f);
	CHECK(s.valid && near(s.height, t->heightAt(3.3f, 5.7f), 1e-4f) && s.normal.z > 0.99f && s.atlas == 0);
	CHECK(!field.sample(-1.0f, 2.0f).valid && !field.sample(40.0f, 2.0f).valid);
	const ColourAt green = [](int, Vec2) { return std::array<float, 4>{0.25f, 0.45f, 0.15f, 1.0f}; };
	const ColourAt grey = [](int, Vec2) { return std::array<float, 4>{0.4f, 0.4f, 0.4f, 1.0f}; };
	CHECK(allowed(field, green, 3.0f, 3.0f) && !allowed(field, grey, 3.0f, 3.0f) && !allowed(field, green, 20.0f, 3.0f));
	// Chunk (0, 0) is grass: the 27 x 27 jittered grid keeps 78 % to all of it.
	const std::vector<Tuft> a = chunk(field, green, 99, 0, 0);
	CHECK(a.size() > 27 * 27 * 3 / 4 - 30 && a.size() <= 27 * 27);
	bool inside = true;
	for (const Tuft& u : a) {
		inside &= u.root.x >= 0.0f && u.root.x < 8.0f && u.root.y >= 0.0f && u.root.y < 8.0f && near(u.root.z, s.height - 0.008f, 1e-4f)
			&& u.r <= 0.75f && u.g <= 0.80f && u.b <= 0.60f && u.width >= 0.86f && u.width <= 1.22f
			&& u.shape[1] >= 10.0f && u.shape[1] <= 14.0f && u.shape[2] >= 0.04f && u.shape[2] <= 0.11f;
	}
	CHECK(inside);
	// Deterministic per map seed and chunk; a rock chunk and grey ground grow none.
	const std::vector<Tuft> b = chunk(field, green, 99, 0, 0);
	CHECK(b.size() == a.size() && near(b[5].root.x, a[5].root.x) && near(b[5].yaw, a[5].yaw));
	CHECK(chunk(field, green, 100, 0, 0)[0].root.x != a[0].root.x);
	CHECK(chunk(field, green, 99, 2, 0).empty() && chunk(field, grey, 99, 0, 0).empty() && chunk(field, green, 99, 9, 9).empty());
}

EI_TEST_CASE(testGrassPressure, "grass pressure") {
	using namespace ei::grass;
	Pressure p;
	// Untouched texels: no push (128, 128) and no pressure.
	CHECK(p.pixels()[0] == 128 && p.pixels()[1] == 128 && p.pixels()[2] == 0);
	auto texel = [&p](int x, int y) {
		const size_t at = (size_t((y % 128 + 128) % 128) * 128 + size_t((x % 128 + 128) % 128)) * 4;
		return std::array<int, 3>{p.pixels()[at], p.pixels()[at + 1], p.pixels()[at + 2]};
	};
	// A standing unit (0.3 m) at (10.1, 10.1): presence 0.05 / 0.2 = 0.25 on the
	// first update; its own cell (20, 20) at (10.25, 10.25) is pushed out (+x, +y).
	const Contact c{7, {10.1f, 10.1f}, {0.3f, 0.3f}, 0.0f};
	p.advance({c}, {10.0f, 10.0f}, 0.05f);
	const auto a = texel(20, 20);
	CHECK(a[2] > 40 && a[2] <= 64 && a[0] > 128 && a[1] > 128 && p.lastContacts == 1 && p.updates == 1);
	// The cell across the unit (19, 19) is pushed the other way.
	const auto b = texel(19, 19);
	CHECK(b[2] > 0 && b[0] < 128 && b[1] < 128);
	// Standing on: presence grows to 1 over 0.2 s, the centre weight with it.
	for (int i = 0; i < 4; ++i) p.advance({c}, {10.0f, 10.0f}, 0.05f);
	CHECK(texel(20, 20)[2] > 200);
	// Gone: the pressure relaxes by exp(-dt / 0.55) and clears below 1 / 255.
	const int before = texel(20, 20)[2];
	p.advance({}, {10.0f, 10.0f}, 0.55f);
	CHECK(std::abs(texel(20, 20)[2] - int(std::lround(before * std::exp(-1.0f)))) <= 2);
	for (int i = 0; i < 10; ++i) p.advance({}, {10.0f, 10.0f}, 0.55f);
	CHECK(p.cells() == 0 && texel(20, 20)[2] == 0 && texel(20, 20)[0] == 128);
	// A walk is stamped along its path.
	Pressure w;
	w.advance({{1, {5.0f, 5.0f}, {0.3f, 0.3f}, 0.0f}}, {5.0f, 5.0f}, 0.05f);
	const size_t still = w.cells();
	w.advance({{1, {6.5f, 5.0f}, {0.3f, 0.3f}, 0.0f}}, {5.0f, 5.0f}, 0.05f);
	CHECK(w.cells() > still + 4);
	// Outside the 64 m window (31 m from the focus) nothing is written.
	Pressure far;
	far.advance({{2, {40.0f, 0.0f}, {0.3f, 0.3f}, 0.0f}}, {0.0f, 0.0f}, 0.05f);
	CHECK(far.cells() == 0);
	// contactExtent: radius 0.7 x figure radius in 0.18..0.8; a crawler along its body.
	Vec2 e;
	CHECK(contactExtent(0.5f, false, 1.0f, 0.0f, 1.8f, 0.0f, e) && near(e.x, 0.35f) && near(e.y, 0.35f));
	CHECK(contactExtent(0.1f, false, 1.0f, 0.0f, 1.8f, 0.0f, e) && near(e.x, 0.18f));
	CHECK(contactExtent(0.5f, true, 2.0f, 0.0f, 0.5f, 0.0f, e) && near(e.x, 0.9f) && near(e.y, 0.35f));
	CHECK(!contactExtent(0.5f, false, 1.0f, 0.3f, 2.0f, 0.0f, e) && !contactExtent(0.5f, false, 1.0f, -2.0f, -0.1f, 0.0f, e));
}
// terrain_details.gd _index_scenery_box / scenery_clear and GrassChunkJob.clear: the near grass's scenery test from the
// map's boxes, as the remake does it, in place of a physics trace a worker cannot make.
EI_TEST_CASE(testGrassSceneryClearance, "grass scenery clearance") {
	using namespace ei::grass;
	using ei::ambient::Clearance;
	using ei::ambient::Scenery;
	const float r = SceneryRadius;
	const auto clearAt = [](const Clearance& c, float x, float y, float ground) { return c.clear({x, y}, ground - SceneryUnder, ground + SceneryHeight); };
	// An upright wall 2 m long, 0.2 m thick, 3 m tall, its face at y = 4.1.
	Scenery walls;
	walls.addBox({4.0f, 4.0f, 0.0f}, {}, {-1.0f, -0.1f, 0.0f}, {1.0f, 0.1f, 3.0f});
	const Clearance wall = walls.clearance({0.0f, 0.0f}, {8.0f, 8.0f}, r);
	CHECK(wall.size() == 1);
	CHECK(!clearAt(wall, 4.0f, 4.0f, 0.0f) && !clearAt(wall, 4.0f, 4.1f + 0.50f, 0.0f) && clearAt(wall, 4.0f, 4.1f + 0.60f, 0.0f));
	CHECK(!clearAt(wall, 5.0f + 0.50f, 4.0f, 0.0f) && clearAt(wall, 5.0f + 0.60f, 4.0f, 0.0f));
	// The circle is horizontal: an upright box does not grow up or down (Godot pads by the inverse basis, y 0).
	Scenery slabs;
	slabs.addBox({4.0f, 4.0f, 1.0f}, {}, {-1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.2f});    // a floor 1.0 to 1.2 m up
	slabs.addBox({20.0f, 4.0f, -0.5f}, {}, {-1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.2f});  // buried, top at -0.3 m
	slabs.addBox({36.0f, 4.0f, -0.5f}, {}, {-1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.48f}); // top at -0.02 m
	slabs.addBox({52.0f, 4.0f, 0.8f}, {}, {-1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.2f});   // a floor 0.8 m up
	const Clearance slab = slabs.clearance({0.0f, 0.0f}, {64.0f, 8.0f}, r);
	CHECK(clearAt(slab, 4.0f, 4.0f, 0.0f) && clearAt(slab, 20.0f, 4.0f, 0.0f) && !clearAt(slab, 36.0f, 4.0f, 0.0f) && !clearAt(slab, 52.0f, 4.0f, 0.0f));
	// The old far-field test grows every axis and so clears grass under the floor 1 m up.
	CHECK(slabs.blocks({4.0f, 4.0f}, -SceneryUnder, SceneryHeight, r));
	// A wall turned 45 degrees: the circle reaches 0.56 m from each face, not a diagonal box's corner reach.
	Scenery turned;
	const float h = std::sqrt(0.5f);
	turned.addBox({4.0f, 4.0f, 0.0f}, {std::cos(0.3926991f), 0.0f, 0.0f, std::sin(0.3926991f)}, {-2.0f, -0.1f, 0.0f}, {2.0f, 0.1f, 3.0f});
	const Clearance diagonal = turned.clearance({0.0f, 0.0f}, {8.0f, 8.0f}, r);
	const auto off = [h](float d) { return ei::Vec2{4.0f - h * (0.1f + d), 4.0f + h * (0.1f + d)}; };  // along the face normal
	CHECK(!clearAt(diagonal, off(0.50f).x, off(0.50f).y, 0.0f) && clearAt(diagonal, off(0.62f).x, off(0.62f).y, 0.0f));
	// A box lying on its side (turned 90 degrees about x): its own z is horizontal and grows, its y is up and does not.
	Scenery lying;
	lying.addBox({4.0f, 4.0f, 1.5f}, {h, h, 0.0f, 0.0f}, {-1.0f, -0.2f, -0.1f}, {1.0f, 0.2f, 0.1f});  // 1.3 to 1.7 m up
	const Clearance side = lying.clearance({0.0f, 0.0f}, {8.0f, 8.0f}, r);
	CHECK(clearAt(side, 4.0f, 4.0f, 0.0f) && !clearAt(side, 4.0f, 4.0f, 0.6f) && !clearAt(side, 4.0f, 4.1f + 0.50f, 0.6f) && clearAt(side, 4.0f, 4.1f + 0.60f, 0.6f));
	// A box in the next chunk still clears the edge of this one; a box far off is not copied.
	Scenery next;
	next.addBox({8.3f, 4.0f, 0.0f}, {}, {-0.1f, -1.0f, 0.0f}, {0.1f, 1.0f, 2.0f});
	next.addBox({40.0f, 40.0f, 0.0f}, {}, {-0.1f, -1.0f, 0.0f}, {0.1f, 1.0f, 2.0f});
	const Clearance edge = next.clearance({0.0f, 0.0f}, {8.0f, 8.0f}, r);
	CHECK(edge.size() == 1 && !clearAt(edge, 7.9f, 4.0f, 0.0f) && clearAt(edge, 7.4f, 4.0f, 0.0f));

	// The chunk's tufts less those under the wall, the rest unchanged.
	const auto t = grassTerrain();
	CHECK(t != nullptr);
	if (!t) return;
	const Field field(*t);
	const ColourAt green = [](int, ei::Vec2) { return std::array<float, 4>{0.25f, 0.45f, 0.15f, 1.0f}; };
	const std::vector<Tuft> all = chunk(field, green, 99, 0, 0);
	int under = 0;
	const std::vector<Tuft> none = chunk(field, green, 99, 0, 0, Clearance{}, &under);
	CHECK(none.size() == all.size() && under == 0);
	Scenery standing;  // the same wall on this land
	standing.addBox({4.0f, 4.0f, t->heightAt(4.0f, 4.0f)}, {}, {-1.0f, -0.1f, 0.0f}, {1.0f, 0.1f, 3.0f});
	const std::vector<Tuft> kept = chunk(field, green, 99, 0, 0, standing.clearance({0.0f, 0.0f}, {8.0f, 8.0f}, r), &under);
	CHECK(under > 20 && kept.size() + size_t(under) == all.size());
	bool outside = true;
	size_t match = 0;
	for (const Tuft& u : kept) {
		const float dx = std::max(std::fabs(u.root.x - 4.0f) - 1.0f, 0.0f), dy = std::max(std::fabs(u.root.y - 4.0f) - 0.1f, 0.0f);
		outside &= std::max(dx, dy) > r - 1e-4f;
		for (const Tuft& a : all) match += a.root.x == u.root.x && a.root.y == u.root.y && a.yaw == u.yaw ? 1 : 0;
	}
	CHECK(outside && match == kept.size());
	// Every ground atlas a chunk can read, once.
	CHECK(atlases(*t) == std::vector<int>{0});
}

// The near field's build plan: nearest first while the focus is still, the chunks ahead first while it moves.
EI_TEST_CASE(testGrassPan, "CL-989 full zoom W/S keeps the visible grass disk resident") {
	using namespace ei::grass;
	// Alternate a long capture frame (~7 m at full speed) and shorter
	// frames. Jobs finish one frame after launch. Reverse without settling.
	ei::Vec2 p{145.0f, 80.0f};
	auto live = buildOrder(p, {}, 512, 512, StreamRange);
	std::vector<std::pair<int, int>> jobs;
	for (int frame = 0; frame < 48; ++frame) {
		const float sign = frame < 24 ? 1.0f : -1.0f;
		p.x += sign * (frame % 3 == 0 ? 6.5f : 0.3f);
		live.insert(live.end(), jobs.begin(), jobs.end());
		jobs.clear();
		auto resident = [&](const auto& k) { return std::find(live.begin(), live.end(), k) != live.end(); };
		auto retired = [&](const auto& k) { return reach(k.first, k.second, p) > StreamRange + 0.5f; };
		live.erase(std::remove_if(live.begin(), live.end(), retired), live.end());
		const auto visible = buildOrder(p, {}, 512, 512);
		CHECK(std::all_of(visible.begin(), visible.end(), resident));
		for (auto k : buildOrder(p, lead({sign * 70, 0}), 512, 512, StreamRange)) {
			if (jobs.size() >= size_t(MaxJobs) || live.size() + jobs.size() >= size_t(MaxChunks)) break;
			if (!resident(k)) jobs.push_back(k);
		}
	}
}

EI_TEST_CASE(testGrassBuildPlan, "grass build plan") {
	using namespace ei::grass;
	const ei::Vec2 focus{100.0f, 100.0f};
	const std::vector<std::pair<int, int>> still = buildOrder(focus, {}, 0.0f, 0.0f);
	// Every chunk whose square is within 36 m, once; the focus's own first; nearest first throughout.
	size_t within = 0;
	for (int y = 0; y < 30; ++y)
		for (int x = 0; x < 30; ++x) within += reach(x, y, focus) <= Range ? 1 : 0;
	CHECK(still.size() == within && within <= size_t(MaxChunks) && still.front() == std::make_pair(12, 12));
	bool nearest = true;
	for (size_t i = 1; i < still.size(); ++i) nearest &= reach(still[i - 1].first, still[i - 1].second, focus) <= reach(still[i].first, still[i].second, focus);
	CHECK(nearest);
	// The lead: 0.75 s of travel, at most 12 m; none when still.
	CHECK(near(lead({2.0f, 0.0f}).x, 1.5f) && near(lead({0.0f, 40.0f}).y, MaxLead) && near(lead({0.0f, 40.0f}).x, 0.0f) && lead({}).x == 0.0f);
	// Moving east at 20 m/s: the same chunks, the focus's own still first, and of the chunks 20 m and more away
	// (the blend band a scroll uncovers) those ahead come first.
	const std::vector<std::pair<int, int>> moving = buildOrder(focus, lead({20.0f, 0.0f}), 0.0f, 0.0f);
	auto sorted = [](std::vector<std::pair<int, int>> v) { std::sort(v.begin(), v.end()); return v; };
	CHECK(sorted(moving) == sorted(still) && moving.front() == std::make_pair(12, 12));
	std::vector<std::pair<int, int>> far;
	for (const auto& k : moving)
		if (reach(k.first, k.second, focus) >= FadeStart) far.push_back(k);
	CHECK(far.size() > 8 && (far.front().first + 0.5f) * Chunk > focus.x);
	float first = 0.0f, second = 0.0f;
	const size_t half = far.size() / 2;
	for (size_t i = 0; i < far.size(); ++i) (i < half ? first : second) += (far[i].first + 0.5f) * Chunk - focus.x;
	CHECK(first / float(half) > Chunk && second / float(far.size() - half) < 0.0f);
	// Nothing outside the map.
	bool inside = true;
	for (const auto& k : buildOrder({4.0f, 60.0f}, lead({-20.0f, 0.0f}), 64.0f, 64.0f)) inside &= k.first >= 0 && k.second >= 0 && k.first < 8 && k.second < 8;
	CHECK(inside);
}

EI_TEST_CASE(testGrassLipCastsNoShadow, "grass at a cliff lip is told apart from grass on the plateau and below (CL-487)") {
	using namespace ei::grass;
	const auto t = cliffTerrain();
	CHECK(t != nullptr);
	if (!t) return;
	const Field field(*t);
	const auto at = [&](float x, float y) { const Surface s = field.sample(x, y); return Vec3{x, y, s.height}; };
	const float top = field.sample(3.0f, 8.0f).height, low = field.sample(28.0f, 8.0f).height;
	CHECK(top - low > 2.0f * LipDrop);
	// Just before the step: the ground 1 m east is far below, so its shadow would run down the face.
	float step = -1.0f;
	for (float x = 10.0f; x < 20.0f; x += 0.05f) if (field.sample(x, 8.0f).height < top - LipDrop) { step = x; break; }
	CHECK(step > 0.0f);
	CHECK(onLip(field, at(step - 0.5f, 8.0f)));
	// Well back on the plateau, and down on the low ground: ordinary grass with its shadow.
	CHECK(!onLip(field, at(step - 4.0f, 8.0f)));
	CHECK(!onLip(field, at(step + 4.0f, 8.0f)));
	CHECK(!onLip(field, at(3.0f, 8.0f)) && !onLip(field, at(28.0f, 8.0f)));
}
