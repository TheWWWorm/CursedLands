// The Natural transitions data build (EIFormats_transitions.h) against the
// remake's regressions tools/tests/terrain_transitions.gd (analytical),
// terrain_junctions.gd (packing, coherent_fields, different_family_sets,
// guards) and terrain_pair_sectors.gd (guards), on the same synthetic maps.
#include "../EIFormats_transitions.h"
#include "ei_test.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>

namespace {

using namespace ei;
using namespace ei::transitions;

EI_TEST_CASE(testTerrainMaterialHeights, "terrain material relief follows authored families") {
	constexpr int stride = 32, width = stride * 8, bottomRow = stride * 7, sampleRow = bottomRow + stride / 2;
	Image atlas;
	atlas.width = atlas.height = width;
	atlas.mips.emplace_back(width * width * 4, 255);
	Signatures signature(256);
	std::vector<int32_t> types(64, 0);
	types[0] = types[2] = 1;
	types[4] = surface::ground::Sand;
	types[5] = 2;
	const std::array<uint8_t, 24> firstSlots = {0,0,0,0, 2,2,2,2, 2,0,0,2, 0,0,0,0, 16,16,16,16, 38,38,38,38};
	std::copy(firstSlots.begin(), firstSlots.end(), signature.begin());
	const std::array<uint8_t, 3> turf = {45, 78, 27}, soil = {147, 118, 82};
	const std::array<uint8_t, 3> sand = {177, 156, 108}, stone = {192, 186, 174};
	const auto pixel = [](int x, int y) { return (size_t(y) * width + x) * 4; };
	auto& bytes = atlas.mips[0];
	constexpr int edge = 2 * stride + stride / 2;
	for (int y = bottomRow; y < width; ++y)
		for (int x = 0; x < 6 * stride; ++x) {
			const auto& colour = x < stride ? soil : x < edge ? turf : x < 4 * stride ? soil : x < 5 * stride ? sand : stone;
			std::copy(colour.begin(), colour.end(), bytes.begin() + pixel(x, y));
		}
	const auto before = bytes;
	CHECK(encodeMaterialHeights(atlas, types, {{0, signature}}, {{2, 1}, {16, 4}, {38, 5}}));
	auto height = [&](int x) { return bytes[pixel(x, sampleRow) + 3]; };
	const int pureSoil = height(stride / 2), pureGrass = height(stride + stride / 2), pureSand = height(4 * stride + stride / 2);
	CHECK(pureGrass > pureSoil && pureSoil > pureSand && pureSand > height(5 * stride + stride / 2));
	CHECK(height(edge - 2) == pureGrass && height(edge + 2) == pureSoil);
	CHECK(height(3 * stride + stride / 2) == 255);  // unknown tile remains on ordinary detail
	for (size_t i = 0; i < before.size(); ++i)
		if (i % 4 != 3) CHECK(bytes[i] == before[i]);
	mmp::generateMips(atlas);
	std::vector<uint8_t> slopes(before.size(), 0);
	surface::relief::buildRows(atlas, 8, types, slopes, sampleRow, sampleRow + 1, true);
	CHECK(slopes[pixel(edge - 1, sampleRow)] < 128);  // downward from grass to soil
}

struct Setup {
	LandGrid land;
	std::vector<int32_t> types;
	std::map<int, Signatures> rules;
	std::vector<uint8_t> vertices;  // junction fixtures: the authored family per 17 x 17 tile corner
};

// A flat 16 x 16 tile map (one sector): heights 0, no jitter, normals up.
LandGrid flatGrid() {
	LandGrid g;
	g.width = 16;
	g.height = 16;
	g.codes.assign(256, 0);
	g.heights.assign(33 * 33, 0.0f);
	for (int y = 0; y < 33; ++y)
		for (int x = 0; x < 33; ++x) g.xy.push_back({float(x), float(y)});
	g.normals.assign(33 * 33, Vec3{0, 0, 1});
	return g;
}

// terrain_transitions.gd fixture / rules: family 1 (slot 0) left of x 7,
// family 2 (slot 1, ground 2) right of it, the authored 1 | 2 edge (slot 2) at x 7.
Setup pairFixture() {
	Setup s;
	s.land = flatGrid();
	s.types.assign(64, 0);
	s.types[1] = 2;
	for (int y = 0; y < 16; ++y)
		for (int x = 0; x < 16; ++x) s.land.codes[size_t(y * 16 + x)] = x < 7 ? 0 : (x == 7 ? 2 : 1);
	Signatures data(256, 0);
	for (int k = 0; k < 4; ++k) {
		data[size_t(k)] = 1;
		data[size_t(4 + k)] = 2;
	}
	data[8] = 1; data[9] = 2; data[10] = 2; data[11] = 1;
	s.rules[0] = data;
	return s;
}

// terrain_junctions.gd fixture: families 1 | 2 above y 8, 3 | 43 (or 1) below;
// every distinct authored corner set gets its own slot, turned `rotation`.
Setup junctionFixture(int familyCount = 4, int rotation = 0, const std::map<std::pair<int, int>, int>& changes = {}) {
	Setup s;
	s.land = flatGrid();
	s.types.assign(64, 0);
	Signatures signatures(256, 0);
	s.vertices.assign(17 * 17, 0);
	for (int y = 0; y < 17; ++y)
		for (int x = 0; x < 17; ++x) {
			s.vertices[size_t(y * 17 + x)] = uint8_t(x < 8 ? 1 : 2);
			if (y >= 8 && familyCount > 2) s.vertices[size_t(y * 17 + x)] = uint8_t(x < 8 ? 3 : (familyCount == 4 ? 43 : 1));
		}
	for (const auto& [point, family] : changes) s.vertices[size_t(point.second * 17 + point.first)] = uint8_t(family);
	const std::map<int, int> types = {{1, 0}, {2, 2}, {3, 3}, {42, 15}, {43, 9}};
	std::map<std::array<uint8_t, 4>, int> slots;
	for (int y = 0; y < 16; ++y)
		for (int x = 0; x < 16; ++x) {
			std::array<uint8_t, 4> world{}, authored{};
			for (int k = 0; k < 4; ++k) world[size_t(k)] = s.vertices[size_t((y + (k >> 1)) * 17 + x + (k & 1))];
			for (int k = 0; k < 4; ++k) authored[size_t(surface::CornerOrder[size_t(rotation)][size_t(k)])] = world[size_t(k)];
			if (!slots.count(authored)) {
				const int slot = int(slots.size());
				slots[authored] = slot;
				CHECK(slot < 64);
				for (int k = 0; k < 4; ++k) signatures[size_t(slot * 4 + k)] = authored[size_t(k)];
				const bool plain = world[0] == world[1] && world[0] == world[2] && world[0] == world[3];
				s.types[size_t(slot)] = plain ? types.at(world[0]) : 0;
			}
			s.land.codes[size_t(y * 16 + x)] = slots[authored] | (rotation << 14);
		}
	s.rules[0] = signatures;
	return s;
}

Field build(const Setup& s) { return transitions::build(s.land, s.types, s.rules); }

int ib(const Float4& row) { return int(row.b); }

std::vector<uint8_t> ids(const Float4& row) {
	std::vector<uint8_t> r;
	for (int k = 0; k < 4; ++k)
		if (const int f = (int(row.r) >> (k * 6)) & 63; f > 0) r.push_back(uint8_t(f));
	return r;
}

std::vector<uint8_t> cornerIds(const Float4& row) {
	const auto families = ids(row);
	std::vector<uint8_t> r;
	for (int k = 0; k < 4; ++k) {
		const size_t i = size_t((int(row.g) >> (k * 2)) & 3);
		r.push_back(i < families.size() ? families[i] : 0);
	}
	return r;
}

float influence(const Float4& row, float px, float py) {
	const int bits = int(row.b) >> 20;
	auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
	return lerp(lerp(float(bits & 1), float((bits >> 1) & 1), px), lerp(float((bits >> 2) & 1), float((bits >> 3) & 1), px), py);
}

std::map<int, float> fieldWeights(const Float4& row, float px, float py) {
	const auto corners = cornerIds(row);
	const float w[4] = {(1 - px) * (1 - py), px * (1 - py), (1 - px) * py, px * py};
	std::map<int, float> r;
	for (int k = 0; k < 4; ++k) r[corners[size_t(k)]] += w[k];
	return r;
}

// A synthetic .mpr (EIFormats Terrain::load) for the mesh -> land_tile mapping.
struct Writer {
	Bytes b;
	Writer& u8(uint8_t v) { b.push_back(v); return *this; }
	Writer& u16(uint16_t v) { u8(uint8_t(v & 0xFF)); return u8(uint8_t(v >> 8)); }
	Writer& u32(uint32_t v) { for (int i = 0; i < 4; ++i) u8(uint8_t(v >> (i * 8))); return *this; }
	Writer& f32(float f) { uint32_t v; std::memcpy(&v, &f, 4); return u32(v); }
};

Bytes makeRes(const std::vector<std::pair<std::string, Bytes>>& files) {
	Writer w;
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

// sectorsX x 1 sectors, only sector 0 stored; its tiles use `codes`, the
// .mp ids array `types`; vertex (5, 3) has the largest +x jitter (126).
std::unique_ptr<ResArchive> makeMpr(int sectorsX, const std::vector<int32_t>& codes, const std::vector<int32_t>& types) {
	Writer mp;
	mp.u32(Terrain::MP_MAGIC).f32(65535.0f).u32(uint32_t(sectorsX)).u32(1).u32(1).u32(512).u32(uint32_t(types.size())).u32(64).u16(0).u16(0).u16(0);
	for (int32_t t : types) mp.u32(uint32_t(t));
	Writer sec;
	sec.u32(Terrain::SEC_MAGIC).u8(0);
	for (int i = 0; i < 33 * 33; ++i)
		sec.u8(i == 3 * 33 + 5 ? 126 : 0).u8(0).u16(0).u32((1000u << 22) | (1000u << 11) | 1000u);
	for (int t = 0; t < 256; ++t) sec.u16(uint16_t(codes[size_t(t)]));
	return ResArchive::fromBytes(makeRes({{"tr.mp", mp.b}, {"tr000000.sec", sec.b}}));
}

}  // namespace

EI_TEST_CASE(testTransitionCorners, "transition corners") {
	// FIPS 180-2 vectors (one block, the two-block padding case).
	auto hex = [](const std::array<uint8_t, 32>& d) {
		std::string s;
		char buf[3];
		for (uint8_t b : d) { std::snprintf(buf, sizeof buf, "%02x", b); s += buf; }
		return s;
	};
	CHECK(hex(sha256(nullptr, 0)) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
	CHECK(hex(sha256(reinterpret_cast<const uint8_t*>("abc"), 3)) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	const char* two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
	CHECK(hex(sha256(reinterpret_cast<const uint8_t*>(two), std::strlen(two))) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
	// IDENTITIES: 196 exact atlases; Zone1:0's first tiles are unsupported, then 3 3 3 3, 2 2 2 2.
	CHECK(identityCount() == 196);
	const Signatures zone1 = identity("03d26c4cfcad95eaac95aaa37ab4ad1044932493585b297f628b5afa6a1c0860");
	CHECK(zone1.size() == 256 && zone1[0] == 0 && zone1[7] == 0 && zone1[8] == 3 && zone1[12] == 2 && zone1[255] == 3);
	CHECK(identity("00").empty() && identity("").empty());
	// Unknown artwork is never guessed; non-512 px atlases (animated strips) are neutral.
	Image white;
	white.width = 512; white.height = 512;
	white.mips.push_back(std::vector<uint8_t>(size_t(512) * 512 * 4, 255));
	CHECK(corners(white).empty());
	Image strip;
	strip.width = 512; strip.height = 1024;
	strip.mips.push_back(std::vector<uint8_t>(size_t(512) * 1024 * 4, 0));
	CHECK(corners(strip).empty() && corners(Image()).empty());
	// decodeAtlas reproduces Godot 4.7's Image.decompress (bcdec) bytes the digests are of:
	// 565 red 3 expands to 25 (mmp::decode: 24), thirds and halves come from the 5-bit values.
	auto header = [](int w, int h, const char* tag) {
		Writer m;
		m.u32(mmp::MAGIC).u32(uint32_t(w)).u32(uint32_t(h)).u32(1);
		m.b.insert(m.b.end(), tag, tag + 4);
		while (m.b.size() < mmp::DATA_OFFSET) m.u8(0);
		return m;
	};
	Writer dxt1 = header(8, 4, "DXT1");
	dxt1.u16(0x1800).u16(0x0000).u32(0xE4);  // four-colour: pixels 0-3 take indices 0, 1, 2, 3
	dxt1.u16(0x0000).u16(0x2800).u32(0x0E);  // c0 <= c1: pixel 4 the half, pixel 5 transparent
	const Image a = decodeAtlas(dxt1.b);
	CHECK(a.valid() && a.width == 8 && a.height == 4);
	if (a.valid()) {
		const auto& p = a.rgba();
		CHECK(p[0] == 25 && p[4] == 0 && p[8] == 16 && p[12] == 8 && p[3] == 255 && p[15] == 255);
		CHECK(p[16] == 21 && p[19] == 255 && p[20] == 0 && p[23] == 0);
		CHECK(p[size_t(8 * 4) + 0] == 25);  // row 1 of block 0 repeats index 0
	}
	CHECK(mmp::decode(dxt1.b).rgba()[0] == 24 && mmp::decode(dxt1.b).rgba()[16] == 20);
	Writer dxt3 = header(4, 4, "DXT3");
	dxt3.u8(0x8F).u8(0).u32(0).u16(0).u16(0x0000).u16(0x2800).u32(0x02);  // always four-colour; alpha nibbles x 17
	const Image b = decodeAtlas(dxt3.b);
	CHECK(b.valid() && b.rgba()[0] == 14 && b.rgba()[3] == 255 && b.rgba()[4] == 0 && b.rgba()[7] == 136 && b.rgba()[11] == 0);
	CHECK(!decodeAtlas(Bytes(10, 0)).valid() && !decodeAtlas(header(512, 512, "DXT1").b).valid());
}

EI_TEST_CASE(testTransitionPairs, "transition pairs") {
	// terrain_transitions.gd analytical: a coherent two-family boundary.
	Setup s = pairFixture();
	Field f = build(s);
	CHECK(f.admitted == 16 && f.classified == 16 && f.conflicting == 0 && f.missingDonor == 0 && f.rejectedGeometry == 0);
	CHECK((f.donors == std::map<int, int>{{1, 0}, {2, 1}}));
	CHECK(f.hasTexture() && f.width == 16 && f.height == 16 && f.rows.size() == 256 && f.textureHeight() == 16);
	CHECK(f.junctions == 0 && f.junctionRows.empty() && f.texture().size() == 256 && f.admittedFamilies[2] == 16);
	// The runtime field follows the original rotated corner ownership: east corners are family 2.
	const Float4 edge = f.rows[8 * 16 + 7];
	CHECK((ib(edge) & 15) == 10 && edge.r == 1.0f && edge.g == 2.0f && edge.a == float(1 + 2 * 64));
	CHECK(((ib(edge) >> 12) & 15) == 0 && ((ib(edge) >> 16) & 15) == 2);
	// Plain tiles keep their own donor in both slots, the pair id a + 64 a, no guards.
	CHECK((f.rows[0] == Float4{1, 1, 15, 65}) && (f.rows[15] == Float4{2, 2, float(15 | 2 << 12 | 2 << 16), 130}));
	// The map border is not a compatible neighbour: N, NW, NE guards on the top edge tile.
	CHECK((ib(f.rows[7]) & 0xff0) == (64 | 256 | 512) && (ib(f.rows[8 * 16 + 7]) & 0xff0) == 0);
	CHECK((f.familiesAt(8 * 16 + 7) == std::vector<uint8_t>{1, 2}) && (f.familiesAt(0) == std::vector<uint8_t>{1}));
	CHECK(f.familiesAt(-1).empty() && f.familiesAt(256).empty());
	CHECK(f.landTile[7] == 2 && f.tileGround[8] == 2 && f.tileGround[0] == 0);
	// AUD-896f13a: the tile grid alone is build's grid, with nothing classified (Original terrain skips the rest).
	{
		const Field g = tiles(s.land, s.types);
		CHECK(g.width == f.width && g.height == f.height && g.landTile == f.landTile && g.tileGround == f.tileGround);
		CHECK(g.classified == 0 && g.admitted == 0 && g.rows.empty() && g.donors.empty() && !g.hasTexture());
	}
	// Paths, liquids and unknown ground remain exact.
	for (int type : {1, 4, 5, 6, 7, 8, 10, 13, 14, 16, -1}) {
		s.types[2] = type;
		CHECK(build(s).admitted == 0);
	}
	s.types[2] = 0;
	// A missing own-family donor cannot borrow related material.
	for (int y = 0; y < 16; ++y)
		for (int x = 8; x < 16; ++x) s.land.codes[size_t(y * 16 + x)] = 63;
	f = build(s);
	CHECK(f.admitted == 0 && f.missingDonor == 16 && !f.hasTexture() && f.texture().empty() && f.classified == 16);
	// Conflicting authored shared vertices are rejected instead of voted.
	s = pairFixture();
	s.land.codes[8 * 16 + 6] = 1;
	f = build(s);
	CHECK(f.conflicting > 0 && f.admitted < 16);
	// An unknown neighbour guards the original-art edge (W bit 4).
	s.land.codes[8 * 16 + 6] = 63;
	f = build(s);
	CHECK((ib(f.rows[8 * 16 + 7]) & 16) != 0);
	// A junction without its own third-family donor remains original.
	s = pairFixture();
	Setup three = s;
	three.rules[0][11] = 3;
	f = build(three);
	CHECK(f.admitted == 0 && f.missingDonor == 16);
	// Folded authored XY geometry and nonfinite geometry are not reconstructed.
	s.land.xy[16 * 33 + 15] = {15.0f + 4.0f, 16.0f};
	f = build(s);
	CHECK(f.rejectedGeometry > 0 && f.admitted < 16);
	s.land.xy[16 * 33 + 15] = {15.0f, 16.0f};
	s.land.heights[16 * 33 + 15] = std::numeric_limits<float>::quiet_NaN();
	CHECK(build(s).rejectedGeometry > 0);
	s.land.heights[16 * 33 + 15] = 0.0f;
	s.land.normals[16 * 33 + 15] = {0, 0, 0};
	CHECK(build(s).rejectedGeometry == 2);
	// Rejected inputs (original-size atlases only, a complete grid) keep only the size.
	s = pairFixture();
	f = transitions::build(s.land, s.types, s.rules, 256, 64);
	CHECK(f.width == 16 && f.rows.empty() && !f.hasTexture());
	s.land.normals.pop_back();
	CHECK(build(s).rows.empty());
	CHECK(build(s).landTile.size() == 256);
	// Rules other than 256 bytes are unsupported.
	s = pairFixture();
	s.rules[0].resize(255);
	CHECK(build(s).admitted == 0 && build(s).classified == 0);
}

EI_TEST_CASE(testTransitionTerrainGrid, "transition terrain grid") {
	// land_tile / land_xy / land_n recovered from Terrain::load's sector meshes,
	// and CORNER_ORDER: each turned edge tile authored so its world corners
	// stay 1 | 2 is admitted exactly; a wrong turn conflicts.
	for (int turn = 0; turn < 4; ++turn) {
		Setup s = pairFixture();
		const std::array<uint8_t, 4> world = {1, 2, 1, 2};
		for (int k = 0; k < 4; ++k) s.rules[0][size_t(8 + surface::CornerOrder[size_t(turn)][size_t(k)])] = world[size_t(k)];
		std::vector<int32_t> codes = s.land.codes;
		for (int i = 0; i < 256; ++i) codes[size_t(i)] |= (codes[size_t(i)] == 2 ? turn : (i * 7) & 3) << 14;
		auto mpr = makeMpr(1, codes, s.types);
		auto t = mpr ? Terrain::load(*mpr, "tr") : nullptr;
		CHECK(t != nullptr);
		if (!t) return;
		const LandGrid g = landGrid(*t);
		CHECK(g.width == 16 && g.height == 16 && g.codes == codes && g.heights.size() == 33 * 33);
		CHECK(g.xy[3 * 33 + 5].x == 5.0f + 126.0f / 252.0f && g.xy[3 * 33 + 5].y == 3.0f && g.xy[32 * 33 + 32].x == 32.0f);
		CHECK(g.normals[0].z == 1.0f && g.normals[33 * 33 - 1].z == 1.0f);
		const Field f = transitions::build(*t, s.rules);
		CHECK(f.admitted == 16 && f.conflicting == 0 && (ib(f.rows[8 * 16 + 7]) & 15) == 10);
		CHECK(f.landTile == codes && f.tileGround[8] == 2);
		for (int i = 0; i < 256; ++i)
			if ((codes[size_t(i)] & 16383) == 2) codes[size_t(i)] = 2 | (((turn + 1) & 3) << 14);
		auto wrong = makeMpr(1, codes, s.types);
		auto tw = Terrain::load(*wrong, "tr");
		const Field fw = transitions::build(*tw, s.rules);
		CHECK(fw.admitted == 0 && fw.conflicting == 16);
	}
	// A missing sector keeps code 0, unjittered xy and zero normals (rejected geometry).
	const Setup s = pairFixture();
	auto mpr = makeMpr(2, s.land.codes, s.types);
	auto t = Terrain::load(*mpr, "tr");
	CHECK(t != nullptr && t->missingSectors == 1);
	if (!t) return;
	const LandGrid g = landGrid(*t);
	CHECK(g.width == 32 && g.codes.size() == 512 && g.codes[16] == 0 && g.codes[15] == 1 && g.codes[7] == 2);
	CHECK(g.xy[65 * 0 + 40].x == 40.0f && g.normals[40].z == 0.0f && g.normals[32].z == 1.0f);
	// Headless terrains (no meshes) have no land_tile: the build is rejected.
	auto headless = Terrain::load(*mpr, "tr", false);
	CHECK(headless && landGrid(*headless).codes.empty() && transitions::build(*headless, s.rules).rows.empty());
}

EI_TEST_CASE(testTransitionPacking, "transition packing") {
	// All 24 integer bits survive float32 upload; the old +0.5 decode loses some.
	bool oldLoss = false;
	for (int packed : {1, 8388607, 8388609, 11284609, 15728641, 16777215}) {
		const float exact = float(packed);
		CHECK(int(exact) == packed);
		if (int(exact + 0.5f) != packed) oldLoss = true;
	}
	CHECK(oldLoss);
	const Setup s = junctionFixture();
	const Field f = build(s);
	const std::vector<Float4> texels = f.texture();
	CHECK(f.textureHeight() == 32 && texels.size() == 16 * 32);
	bool same = texels.size() == 512;
	for (size_t i = 0; i < 256 && same; ++i) same = texels[i] == f.rows[i] && texels[256 + i] == f.junctionRows[i];
	CHECK(same);
	// The centre junction: families 1, 2, 3, 43; corners k = 1, 2, 3, 43 (indices 0, 1, 2, 3).
	const Float4 j = f.junctionRows[7 * 16 + 7];
	CHECK(int(j.r) == (1 | 2 << 6 | 3 << 12 | 43 << 18) && (int(j.g) & 255) == (0 | 1 << 2 | 2 << 4 | 3 << 6));
	CHECK((int(j.b) & 32767) == f.donors.at(3) + 1 && (int(j.b) >> 15) == 3 && (int(j.a) & 32767) == f.donors.at(43) + 1 && (int(j.a) >> 15) == 9);
	CHECK(f.rows[7 * 16 + 7].a == -4.0f && ((ib(f.rows[7 * 16 + 7]) >> 20) & 15) == 15);
}

EI_TEST_CASE(testTransitionJunctions, "transition junctions") {
	// terrain_junctions.gd coherent_fields
	for (int count : {3, 4})
		for (int turn = 0; turn < 4; ++turn) {
			const Setup s = junctionFixture(count, turn);
			const Field f = build(s);
			CHECK(f.junctions == 1 && f.admittedFamilies[size_t(count)] == 1);
			CHECK(f.rows[7 * 16 + 7].a == float(-count) && f.familiesAt(7 * 16 + 7).size() == size_t(count));
			CHECK(f.textureHeight() == 32 && f.width == 16 && f.junctionRows.size() == 256 && f.texture().size() * 16 == 256 * 32);
			bool corners = true, donors = true;
			for (int i = 0; i < 256; ++i) {
				const int x = i % 16, y = i / 16;
				std::vector<uint8_t> expected;
				for (int k = 0; k < 4; ++k) expected.push_back(s.vertices[size_t((y + (k >> 1)) * 17 + x + (k & 1))]);
				corners = corners && cornerIds(f.junctionRows[size_t(i)]) == expected;
				const auto families = ids(f.junctionRows[size_t(i)]);
				for (size_t k = 0; k < families.size(); ++k) {
					int encoded = k == 0 ? int(f.rows[size_t(i)].r) : int(f.rows[size_t(i)].g);
					if (k == 2) encoded = int(f.junctionRows[size_t(i)].b) & 32767;
					if (k == 3) encoded = int(f.junctionRows[size_t(i)].a) & 32767;
					donors = donors && encoded == f.donors.at(families[k]) + 1;
				}
			}
			CHECK(corners);
			CHECK(donors);
			// The influence field is shared at every edge and zero beyond the halo.
			bool shared = true;
			for (int y = 5; y < 10; ++y)
				for (int x = 5; x < 9; ++x)
					for (float t : {0.0f, 0.2f, 0.5f, 0.9f, 1.0f})
						shared = shared && near(influence(f.rows[size_t(y * 16 + x)], 1, t), influence(f.rows[size_t(y * 16 + x + 1)], 0, t), 1e-6f);
			CHECK(shared);
			CHECK(influence(f.rows[6 * 16 + 6], 1, 1) == 1.0f && influence(f.rows[6 * 16 + 6], 0, 0) == 0.0f);
			CHECK(influence(f.rows[7], 0.5f, 0.5f) == 0.0f);
			CHECK(f.pairSectorAllowed(0, 0) == false && f.rejectedSupportGeometry == 0);
		}
	const Field pair = build(junctionFixture(2));
	CHECK(pair.junctions == 0 && pair.junctionRows.empty() && pair.textureHeight() == 16 && pair.admitted == 16);
	CHECK(!pair.pairSectorAllowed(0, 0));  // no junctions: the pair-only specialization is not used
	const Field mixed = build(junctionFixture());
	for (int y = 0; y < 5; ++y) CHECK(mixed.rows[size_t(y * 16 + 7)] == pair.rows[size_t(y * 16 + 7)]);
	// different_family_sets: ABC / BCD and ABCD / ABCE neighbours share their edge weights.
	for (bool fourth : {false, true}) {
		std::map<std::pair<int, int>, int> changes = {{{7, 7}, 1}, {{8, 7}, 2}, {{9, 7}, fourth ? 42 : 43},
			{{7, 8}, 3}, {{8, 8}, fourth ? 43 : 3}, {{9, 8}, fourth ? 1 : 43}};
		if (fourth)
			for (int y = 11; y < 14; ++y)
				for (int x = 11; x < 14; ++x) changes[{x, y}] = 42;
		const Field f = build(junctionFixture(4, 0, changes));
		const int left = 7 * 16 + 7, right = left + 1;
		CHECK(f.familiesAt(left).size() == size_t(fourth ? 4 : 3) && f.familiesAt(right).size() == size_t(fourth ? 4 : 3));
		bool agree = true;
		for (float t : {0.0f, 0.2f, 0.5f, 0.9f, 1.0f}) {
			auto a = fieldWeights(f.junctionRows[size_t(left)], 1, t), b = fieldWeights(f.junctionRows[size_t(right)], 0, t);
			for (const auto& [family, slot] : f.donors) agree = agree && near(a[family], b[family], 1e-6f);
		}
		CHECK(agree);
		auto entering = fieldWeights(f.junctionRows[size_t(right)], 0.000001f, 0.5f);
		CHECK(entering[fourth ? 42 : 43] < 0.000002f);
	}
}

EI_TEST_CASE(testTransitionGuards, "transition guards") {
	// terrain_junctions.gd guards
	const int center = 7 * 16 + 7;
	for (bool path : {false, true}) {
		Setup s = junctionFixture();
		if (path) s.types[size_t(s.land.codes[center - 1] & 16383)] = 1;
		else s.land.codes[center - 1] = 63;
		const Field f = build(s);
		CHECK(f.rows[center].a == -4.0f && f.rows[center - 1].a == 0.0f);
		CHECK((int(f.junctionRows[center].g) & (1 << 8)) != 0);
	}
	for (bool nonfinite : {false, true}) {
		Setup s = junctionFixture();
		const int vertex = 13 * 33 + 13;  // interior of the pure NW neighbour, not shared
		if (nonfinite) s.land.heights[vertex] = std::numeric_limits<float>::quiet_NaN();
		else s.land.xy[vertex] = {13.0f + 4.0f, 13.0f};
		const Field f = build(s);
		CHECK(f.junctions == 1 && f.rejectedSupportGeometry > 0);
		CHECK(f.rows[6 * 16 + 6].a > 0 && f.junctionRows[6 * 16 + 6].r == 0.0f);
		CHECK((int(f.junctionRows[center].g) & (1 << 12)) != 0);
	}
	Setup s = junctionFixture();
	const int donor = build(s).donors.at(43);
	for (int32_t& code : s.land.codes)
		if ((code & 16383) == donor) code = 63;
	const Field missing = build(s);
	CHECK(missing.rows[center].a == 0.0f && missing.missingDonor > 0);
	// terrain_pair_sectors.gd guards: a junction in the sector or its one-tile halo
	// rejects the pair-only specialization; outside / unaligned sectors fail closed.
	auto field = [](int x, int y, int bits) {
		Field f;
		f.width = f.height = 48;
		f.rows.assign(48 * 48, Float4{});
		f.admitted = 1;
		f.junctions = 1;
		f.rows[size_t(y * 48 + x)] = {1, 2, float(bits << 20), 65};
		return f;
	};
	bool rejected = true;
	for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{16, 16}, {31, 31}, {15, 15}, {32, 32}, {15, 24}, {32, 24}, {24, 15}, {24, 32}})
		for (int bit = 0; bit < 4; ++bit) rejected = rejected && !field(x, y, 1 << bit).pairSectorAllowed(16, 16);
	CHECK(rejected);
	Field clear = field(14, 14, 15);
	CHECK(clear.pairSectorAllowed(16, 16) && clear.pairSectorAllowed(16, 16));
	CHECK(!clear.pairSectorAllowed(-16, 0) && !clear.pairSectorAllowed(48, 0) && !clear.pairSectorAllowed(0, 48) && !clear.pairSectorAllowed(1, 16));
	CHECK(!Field().pairSectorAllowed(0, 0));
	clear.rows.clear();
	CHECK(!clear.pairSectorAllowed(16, 16));
}

EI_TEST_CASE(testTransitionsReadOriginalAtlases, "a texture package keeps the original atlases' transition rules (GitHub #202)") {
	// GameData.load_original_image: the rules come from the authored atlas. A package's atlas (4x, or any repaint)
	// matched no known corner set, so before the fix its tiles lost every transition. Skips without game data.
	const char* env = std::getenv("EI_TRANSITIONS_GAME");
	const std::string root = env ? env : "C:/projects/local/runtime/reference/evil-islands-en-native";
	GameData game;
	if (!game.open(root) || !game.textures) {
		std::printf("  SKIP game data absent at %s\n", root.c_str());
		return;
	}
	const auto mpr = ResArchive::open(game.findFile("maps/zone1.mpr"));
	CHECK(mpr != nullptr);
	if (!mpr) return;
	const auto terrain = Terrain::load(*mpr, "zone1", false);
	CHECK(terrain != nullptr);
	if (!terrain) return;
	const auto base = atlasRules(game, *terrain);
	CHECK(!base.empty());
	// A package replaces every atlas of the map with a file of its own (here bytes no atlas decoder accepts).
	const std::filesystem::path dir = std::filesystem::temp_directory_path() / "ei-transitions-202";
	std::filesystem::create_directories(dir);
	const std::filesystem::path pack = dir / "atlas.mmp";
	{
		std::ofstream out(pack, std::ios::binary);
		out << "a package's own atlas";
	}
	auto map = std::make_shared<std::map<std::string, std::string>>();
	char name[16];
	for (int atlas = 0; atlas < terrain->texturesCount; ++atlas) {
		std::snprintf(name, sizeof name, "%03d", atlas);
		std::string key = terrain->prefix + name + ".mmp";
		for (char& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));
		(*map)[key] = pack.string();
	}
	game.textures->overrides = map;
	const auto packed = atlasRules(game, *terrain);
	game.textures->overrides.reset();
	std::filesystem::remove_all(dir);
	CHECK(packed.size() == base.size());
	for (const auto& [atlas, rules] : base) {
		const auto found = packed.find(atlas);
		CHECK(found != packed.end() && found->second.size() == rules.size());
	}
}
