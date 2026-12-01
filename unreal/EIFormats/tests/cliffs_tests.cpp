// gfx_terrain_cliffs CPU data (EIFormats_cliffs.h) against the remake's
// tools/tests/terrain_cliffs.gd, terrain_cliff_blends.gd, terrain_cliff_mesh.gd,
// terrain_snow_contours.gd and terrain_snow_rounding.gd on their synthetic
// fixtures (their real-map and real-atlas parts need game data). Snow uses
// explicit "snow / common" corners where the remake reads zone12's atlas.
#include "../EIFormats_cliffs.h"
#include "ei_test.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>

namespace {
using namespace ei;
using namespace ei::cliffs;

constexpr int G = 33;  // one sector's grid width

// terrain_cliffs.gd fixture: heights x slope, Godot normal (-slope, 1, 0)
// normalized = EI (-slope, 0, 1) / len, every tile code 0, ground 2.
LandGrid fixture(float slope) {
	LandGrid g;
	g.width = g.height = 16;
	g.codes.assign(256, 0);
	g.heights.resize(G * G);
	g.xy.resize(G * G);
	g.normals.resize(G * G);
	const float len = std::sqrt(slope * slope + 1.0f);
	for (int y = 0; y < G; ++y)
		for (int x = 0; x < G; ++x) {
			g.heights[size_t(y * G + x)] = float(x) * slope;
			g.xy[size_t(y * G + x)] = {float(x), float(y)};
			g.normals[size_t(y * G + x)] = {-slope / len, 0.0f, 1.0f / len};
		}
	return g;
}

void wall(LandGrid& g, int extra = 0) {
	for (int y = 0; y < G; ++y)
		for (int x = 0; x < G; ++x) g.heights[size_t(y * G + x)] = x + y >= 32 + (extra ? (y / 4) % 2 : 0) ? 16.0f : 0.0f;
}

const std::vector<int32_t> rock(64, 2);
// No atlas rules (an unverified original atlas); a named map, since a
// braced {} would also match ei::transitions::build through ADL.
const std::map<int, AtlasRules> unverified;

std::map<int, AtlasRules> rules() {
	std::vector<uint8_t> mask(64, 0);
	mask[0] = 1;
	return verified({{0, mask}});
}

// The snow atlas: slot 0 plain "snow / common" (26), ground 12 (packed snow).
std::map<int, AtlasRules> snowRules() {
	Signatures corners(256, 0);
	for (int k = 0; k < 4; ++k) corners[size_t(k)] = 26;
	return {{0, {masksFromCorners(corners), corners}}};
}
std::vector<int32_t> snowTypes() {
	std::vector<int32_t> t(64, 2);
	t[0] = 12;
	return t;
}

struct Source {
	MeshArrays mesh;
	std::vector<int32_t> tiles;
};

// terrain_cliff_mesh.gd source_mesh: Terrain::meshArrays' layout (9 vertices
// per tile, quads {c, b, a, b, c, e}); UVs replaced by parametric grid
// coordinates so emitted edge vertices can be compared independently.
Source sourceMesh(const LandGrid& g) {
	Source s;
	for (int t = 0; t < 256; ++t) {
		const int tx = t % 16, ty = t / 16;
		const uint32_t base = uint32_t(s.mesh.positions.size());
		for (int dy = 0; dy < 3; ++dy)
			for (int dx = 0; dx < 3; ++dx) {
				const size_t i = size_t((ty * 2 + dy) * G + tx * 2 + dx);
				s.mesh.positions.push_back({g.xy[i].x, g.xy[i].y, g.heights[i]});
				s.mesh.normals.push_back(g.normals[i]);
				s.mesh.uv.push_back({float(tx * 2 + dx), float(ty * 2 + dy)});
				s.mesh.atlas.push_back(0);
				s.mesh.colors.push_back({0, 0, 0, 0});
			}
		for (int qy = 0; qy < 2; ++qy)
			for (int qx = 0; qx < 2; ++qx) {
				const uint32_t a = base + uint32_t(qy * 3 + qx), b = a + 1, c = a + 3, e = a + 4;
				s.mesh.indices.insert(s.mesh.indices.end(), {c, b, a, b, c, e});
			}
	}
	s.tiles = sectorTiles(16, 0, 0);
	return s;
}

bool same(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
double dist(const Vec3& a, const Vec3& b) { return std::sqrt(double(a.x - b.x) * (a.x - b.x) + double(a.y - b.y) * (a.y - b.y) + double(a.z - b.z) * (a.z - b.z)); }
double dist2(const Vec3& p, const Vec2& g) { return std::hypot(double(p.x) - g.x, double(p.y) - g.y); }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 crs(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double dt(const Vec3& a, const Vec3& b) { return double(a.x) * b.x + double(a.y) * b.y + double(a.z) * b.z; }
Vec3 unit(const Vec3& v) {
	const float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
	return l > 0 ? Vec3{v.x / l, v.y / l, v.z / l} : Vec3{};
}
bool finiteV(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
long long key(const Vec2& g) { return std::llround(double(g.x) * 64.0) * 100000 + std::llround(double(g.y) * 64.0); }

bool sameMesh(const MeshArrays& a, const MeshArrays& b) {
	if (a.positions.size() != b.positions.size() || a.indices != b.indices || a.uv.size() != b.uv.size()) return false;
	for (size_t i = 0; i < a.positions.size(); ++i)
		if (!same(a.positions[i], b.positions[i]) || !same(a.normals[i], b.normals[i]) || a.uv[i].x != b.uv[i].x || a.uv[i].y != b.uv[i].y)
			return false;
	return true;
}

std::map<long long, Vec3> originals(const Source& s) {
	std::map<long long, Vec3> m;
	for (size_t i = 0; i < s.mesh.positions.size(); ++i) m[key(s.mesh.uv[i])] = s.mesh.positions[i];
	return m;
}

// The authored triangle under grid point g, barycentric (the source diagonal).
Vec3 authoredAt(const std::map<long long, Vec3>& o, Vec2 g) {
	const float cx = std::clamp(std::floor(g.x), 0.0f, 31.0f), cy = std::clamp(std::floor(g.y), 0.0f, 31.0f);
	const double fx = g.x - cx, fy = g.y - cy;
	const Vec3 a = o.at(key({cx, cy})), r = o.at(key({cx + 1, cy})), d = o.at(key({cx, cy + 1})), e = o.at(key({cx + 1, cy + 1}));
	auto mix = [](const Vec3& p, double u, const Vec3& q, double v, const Vec3& s, double w) {
		return Vec3{float(p.x * u + q.x * v + s.x * w), float(p.y * u + q.y * v + s.y * w), float(p.z * u + q.z * v + s.z * w)};
	};
	if (fx + fy <= 1.0) return mix(a, 1.0 - fx - fy, r, fx, d, fy);
	return mix(e, fx + fy - 1.0, r, 1.0 - fy, d, 1.0 - fx);
}

double orientation(Vec2 a, Vec2 b, Vec2 c) { return (double(b.x) - a.x) * (double(c.y) - a.y) - (double(b.y) - a.y) * (double(c.x) - a.x); }

// terrain_cliff_mesh.gd crossings: wall segments of horizontal sections.
int crossings(const MeshArrays& m) {
	int count = 0;
	for (double level : {0.37, 1.37, 2.37, 3.37, 5.37, 7.37, 9.37, 11.37, 13.37, 15.37}) {
		std::vector<std::array<Vec2, 2>> segments;
		for (size_t i = 0; i + 3 <= m.indices.size(); i += 3) {
			std::vector<Vec2> hits;
			for (int e = 0; e < 3; ++e) {
				const Vec3 a = m.positions[m.indices[i + size_t(e)]], b = m.positions[m.indices[i + size_t((e + 1) % 3)]];
				if ((a.z - level) * (b.z - level) < 0.0) {
					const double t = (level - a.z) / (double(b.z) - a.z);
					hits.push_back({float(a.x + (b.x - a.x) * t), float(a.y + (b.y - a.y) * t)});
				}
			}
			if (hits.size() == 2) segments.push_back({hits[0], hits[1]});
		}
		for (size_t i = 0; i < segments.size(); ++i)
			for (size_t j = i + 1; j < segments.size(); ++j) {
				const auto& a = segments[i];
				const auto& b = segments[j];
				if (orientation(a[0], a[1], b[0]) * orientation(a[0], a[1], b[1]) < -1e-12
					&& orientation(b[0], b[1], a[0]) * orientation(b[0], b[1], a[1]) < -1e-12)
					++count;
			}
	}
	return count;
}

// terrain_cliff_mesh.gd inspect.
void inspect(const Source& source, const WallMesh::Result& result, bool preserveAnchors, double maxOffset) {
	const auto original = originals(source);
	const MeshArrays& m = result.mesh;
	std::map<long long, Vec3> shared;
	int seams = 0, moved = 0, bad = 0, folded = 0;
	for (uint32_t index : m.indices) {
		const Vec3 p = m.positions[index];
		const Vec2 grid = m.uv[index];
		const auto k = key(grid);
		const auto hit = shared.find(k);
		if (hit != shared.end()) {
			++seams;
			if (dist(p, hit->second) > 0.00001) ++bad;
		} else
			shared[k] = p;
		const auto o = original.find(k);
		if (preserveAnchors && o != original.end() && !same(p, o->second)) ++bad;
		if (dist2(p, grid) > 0.001) ++moved;
		if (!finiteV(p) || dist2(p, grid) > maxOffset) ++bad;
	}
	for (size_t i = 0; i + 3 <= m.indices.size(); i += 3) {
		const Vec3 a = m.positions[m.indices[i]], b = m.positions[m.indices[i + 1]], c = m.positions[m.indices[i + 2]];
		const Vec2 ga = m.uv[m.indices[i]], gb = m.uv[m.indices[i + 1]], gc = m.uv[m.indices[i + 2]];
		const Vec2 grid{(ga.x + gb.x + gc.x) / 3.0f, (ga.y + gb.y + gc.y) / 3.0f};
		const float cx = std::clamp(std::floor(grid.x), 0.0f, 31.0f), cy = std::clamp(std::floor(grid.y), 0.0f, 31.0f);
		Vec3 pa = original.at(key({cx, cy})), pb = original.at(key({cx + 1, cy})), pc = original.at(key({cx, cy + 1}));
		if (grid.x - cx + grid.y - cy > 1.0f) {
			pa = original.at(key({cx + 1, cy + 1}));
			std::swap(pb, pc);
		}
		if (dt(crs(sub(c, a), sub(b, a)), crs(sub(pb, pa), sub(pc, pa))) <= 0.0000001) ++folded;
	}
	CHECK(moved > 100);   // tall staircase walls gain curved contours
	CHECK(seams > 1000);  // shared edges are continuous, anchors exact, offsets bounded
	CHECK(bad == 0);
	CHECK(folded == 0);   // refined faces retain their 3D orientation
	CHECK(crossings(m) == 0);
	CHECK(m.indices.size() > source.mesh.indices.size() && m.indices.size() < source.mesh.indices.size() * 3);
	bool floorExact = true, identities = true;
	for (size_t i = 0; i + 3 <= m.indices.size(); i += 3) {
		const int tile = result.tiles[m.indices[i]];
		for (size_t k = 0; k < 3; ++k) {
			const uint32_t index = m.indices[i + k];
			identities = identities && result.tiles[index] == tile;
			if (m.positions[index].z == 0.0f) floorExact = floorExact && m.positions[index].x == m.uv[index].x && m.positions[index].y == m.uv[index].y;
		}
	}
	CHECK(floorExact);   // flat floors stay exactly on their planes
	CHECK(identities);   // every refined triangle keeps one material identity
}

// Terrain::tileUV (EIFormats.cpp) for a synthetic decoded sector.
void tileUV(int code, int dx, int dy, Vec2& uv) {
	static const int perm[4][9] = {{0, 1, 2, 3, 4, 5, 6, 7, 8}, {2, 5, 8, 1, 4, 7, 0, 3, 6}, {8, 7, 6, 5, 4, 3, 2, 1, 0}, {6, 3, 0, 7, 4, 1, 8, 5, 2}};
	const int tile = code & 63, k = perm[(code >> 14) & 3][dy * 3 + dx];
	const float u = float((tile % 8) * 64) + std::clamp((k % 3) * 32.0f, 8.0f, 56.0f);
	const float v = float((tile / 8) * 64) + std::clamp((k / 3) * 32.0f, 8.0f, 56.0f);
	uv = {u / 512.0f, 1.0f - v / 512.0f};
}

}  // namespace

EI_TEST_CASE(testCliffsAdmission, "cliffs admission") {
	// terrain_cliffs.gd analytic: side weights at 0..40 degrees from upright.
	for (double degrees : {0.0, 20.0, 39.0, 40.0}) CHECK(surface::cliffSideWeight(float(std::cos(degrees * 3.14159265358979 / 180.0)), 0.0f) < 0.00001f);
	CHECK(near(surface::cliffSideWeight(0.0f, 0.0f), 1.0f) && surface::cliffSideWeight(0.0f, 1.0f) == 0.0f);
	LandGrid land = fixture(2.0f);
	const LandGrid saved = land;
	const Field field = build(land, rock, rules());
	CHECK(field.classified == 256 && field.admitted == 256 && std::count(field.eligible.begin(), field.eligible.end(), uint8_t(255)) == 256);
	CHECK(field.hasTextures() && field.guards.size() == size_t(G * G) && field.blendRows.size() == 256);
	CHECK(field.tileW == 16 && field.tileH == 16 && field.gridW == G && field.gridH == G);
	// Every facet's upness is 1 / sqrt(5): round(0.4472 x 255) = 114.
	CHECK(std::count(field.guards.begin(), field.guards.end(), uint8_t(114)) == G * G);
	CHECK(field.mixed == 0 && !field.snowTall && field.examples.size() == 20 && field.rejectedGeometry == 0);
	CHECK(field.examples[0].tx == 0 && field.examples[0].ty == 0 && near(field.examples[0].weight, 1.0f) && near(field.examples[0].normal.z, 1.0f / std::sqrt(5.0f)));
	CHECK(land.heights == saved.heights && land.codes == saved.codes);  // inputs untouched
	for (int rotation = 0; rotation < 4; ++rotation) {
		land.codes.assign(256, rotation << 14);
		const Field turned = build(land, rock, rules());
		CHECK(turned.admitted == field.admitted && turned.guards == field.guards);  // plain rock keeps its rotation
	}
	// CL-8: steep land outside the rock takes its own picture only on identified art of ground the rock allows.
	CHECK(std::count(field.ownFill.begin(), field.ownFill.end(), uint8_t(255)) == 256);
	land.codes.assign(256, 1);
	CHECK(build(land, rock, rules()).admitted == 0);  // transition / unknown slots stay neutral
	const Field transition = build(land, rock, rules());
	CHECK(std::count(transition.ownFill.begin(), transition.ownFill.end(), uint8_t(0)) == 256);
	land.codes.assign(256, 0);
	std::vector<int32_t> types = rock;
	types[0] = 12;
	CHECK(build(land, types, rules()).admitted == 0);  // snow metadata keeps reused rock art original
	CHECK(build(land, types, rules()).ownFill[0] == 0);  // and the tile mean
	types[0] = 16;
	CHECK(build(land, types, rules()).admitted == 0);  // unknown ground stays neutral
	CHECK(build(land, types, rules()).ownFill[0] == 0);
	land.codes.assign(256, 65536);
	CHECK(build(land, rock, rules()).admitted == 0);  // packed flags are not ordinary rock
	land.codes.assign(256, 0);
	CHECK(build(land, rock, unverified).admitted == 0 && build(land, rock, unverified).classified == 0);  // unverified atlas
	land.xy[16 * G + 16].x += 3.0f;
	const Field folded = build(land, rock, rules());
	CHECK(folded.rejectedGeometry > 0 && folded.admitted < field.admitted);  // folded XY triangles stay neutral
	// Vertex (16, 16) moved 3 m east folds one triangle of tiles (8, 7) and (8, 8).
	CHECK(folded.rejectedGeometry == 2 && folded.classified == 256 && folded.geometryEligible[7 * 16 + 8] == 0
		&& folded.geometryEligible[8 * 16 + 8] == 0 && folded.geometryEligible[7 * 16 + 7] == 255 && folded.geometryEligible[8 * 16 + 7] == 255);
	land.xy[16 * G + 16].x -= 3.0f;
	land.heights[16 * G + 16] = std::nanf("");
	CHECK(build(land, rock, rules()).rejectedGeometry > 0);  // nonfinite source vertices
	land.heights[16 * G + 16] = 32.0f;
	land.normals[16 * G + 16] = {std::nanf(""), 0.0f, 1.0f};
	CHECK(build(land, rock, rules()).rejectedGeometry > 0);  // nonfinite authored normals
	LandGrid flat = fixture(0.0f);
	for (Vec3& n : flat.normals) n = {1.0f, 0.0f, 0.0f};
	const Field ledge = build(flat, rock, rules());
	CHECK(ledge.admitted == 0 && !ledge.hasTextures() && ledge.classified == 256);  // flat guard: no phantom cliff
	// terrain_cliff_blends.gd: steep faces with upward lighting normals stay admitted.
	LandGrid upright = fixture(10.0f);
	for (Vec3& n : upright.normals) n = {0.0f, 0.0f, 1.0f};
	CHECK(build(upright, rock, rules()).admitted > 0);
	// The 40 / 55 degree side limits: upness 0.77 is not a wall, 0.76 is.
	CHECK(build(fixture(float(std::sqrt(1.0 / (0.77 * 0.77) - 1.0))), rock, rules()).admitted == 0);
	CHECK(build(fixture(float(std::sqrt(1.0 / (0.76 * 0.76) - 1.0))), rock, rules()).admitted == 256);
	// Rejected inputs keep only their sizes.
	CHECK(build(fixture(2.0f), rock, rules(), 1024, 64).eligible.empty() && build(fixture(2.0f), rock, rules(), 512, 128).admitted == 0);
	LandGrid broken = fixture(2.0f);
	broken.heights.pop_back();
	const Field rejected = build(broken, rock, rules());
	CHECK(rejected.eligible.empty() && rejected.blendRows.empty() && rejected.tileW == 16 && rejected.gridW == G);
}

EI_TEST_CASE(testCliffsBlends, "cliffs blends") {
	// terrain_cliff_blends.gd: slot 0 plain 31, slot 1 plain 36, slot 2 = 36 / 31 / 31 / 31.
	LandGrid land = fixture(2.0f);
	Signatures corners(256, 0);
	for (int k = 0; k < 4; ++k) {
		corners[size_t(k)] = 31;
		corners[size_t(4 + k)] = 36;
		corners[size_t(8 + k)] = 31;
	}
	corners[8] = 36;
	std::vector<int32_t> types = rock;
	land.codes.assign(256, 63);
	land.codes[0] = 0;
	land.codes[255] = 1;
	const int at = 8 * 16 + 8;
	const Float4 expected[4] = {{1, 1, 2, 1}, {1, 1, 1, 2}, {1, 2, 1, 1}, {2, 1, 1, 1}};
	for (int rotation = 0; rotation < 4; ++rotation) {
		land.codes[at] = 2 | (rotation << 14);
		const auto rows = blendRows(land, types, {{0, corners}});
		CHECK(rows[at] == expected[rotation]);  // donors keep the authored world corners per rotation
		CHECK(rows[0].a == 0 && rows[255].a == 0 && rows[1].a == 0);  // plain and unknown tiles keep their sampling
	}
	land.codes[255] = 63;
	CHECK(blendRows(land, types, {{0, corners}})[at].a == 0);  // missing on-map donor
	land.codes[255] = 1;
	land.codes[at - 1] = 0;
	CHECK(blendRows(land, types, {{0, corners}})[at].a == 0);  // conflicting shared corner
	land.codes[at - 1] = 63;
	for (int ground : {9, 10, 12, 13, 14, 16, -1}) {
		types[2] = ground;
		CHECK(blendRows(land, types, {{0, corners}})[at].a == 0);  // snow, ice, liquid, unknown ground
	}
	types[2] = 2;
	corners[8] = 0;
	CHECK(blendRows(land, types, {{0, corners}})[at].a == 0);  // unknown family is not inferred
	CHECK(blendRows(land, types, {})[at].a == 0);              // unverified atlas
	CHECK(!supported(0) && !supported(255) && supported(31) && supported(36));
	corners[8] = 36;
	for (int k = 0; k < 4; ++k) {
		corners[size_t(12 + k)] = 253;
		corners[size_t(16 + k)] = 254;
	}
	corners[20] = 31;
	corners[21] = 36;
	corners[22] = 253;
	corners[23] = 254;
	land.codes[253] = 3;
	land.codes[254] = 4;
	land.codes[at] = 5;
	const auto four = blendRows(land, types, {{0, corners}});
	CHECK((four[at] == Float4{5, 4, 1, 2}));  // three / four materials keep their own donors
	// Mixed tiles enter _build as projected even without a plain mask bit.
	std::map<int, AtlasRules> atlases = {{0, {masksFromCorners(corners), corners}}};
	const Field field = build(land, types, atlases);
	CHECK(field.eligible[at] == 255 && field.mixed == 1 && field.blendRows[at] == four[at]);
	CHECK(field.eligible[0] == 255 && field.eligible[253] == 255 && field.eligible[1] == 0 && field.eligible[2] == 0);
	CHECK(field.classified == 5 && field.admitted == 5);
	// Rejected geometry clears the tile's row.
	land.xy[size_t(17 * G + 17)].x += 3.0f;
	const Field folded = build(land, types, atlases);
	CHECK(folded.eligible[at] == 0 && folded.blendRows[at].a == 0 && folded.rejectedGeometry == 1 && folded.mixed == 0);
}

EI_TEST_CASE(testCliffsIdentities, "cliffs atlas identities") {
	// Unknown or non-original images are never classified from colour or size.
	Image white;
	white.width = white.height = 512;
	white.mips.push_back(std::vector<uint8_t>(size_t(512) * 512 * 4, 255));
	CHECK(masks(white).empty() && blendCorners(white).empty() && classify(white).corners.empty());
	Image large;
	large.width = large.height = 1024;
	large.mips.push_back(std::vector<uint8_t>(size_t(1024) * 1024 * 4, 0));
	CHECK(masks(large).empty() && masks(Image{}).empty());
	// IDENTITIES Zone13:0: plain rock in slots 58 and 59 only.
	const auto zone13 = maskIdentity("9c3da28173773cf30ccdf4cca73ac3ab65fdd063ed7f8bb96f8cf6ca46fb2b93");
	CHECK(zone13.size() == 64 && std::count(zone13.begin(), zone13.end(), uint8_t(1)) == 2 && zone13[58] == 1 && zone13[59] == 1);
	CHECK(maskIdentity("00").empty() && caveCorners("00").empty() && groundCorners("00").empty());
	// CAVE_CORNERS Zone5_1:0 (zone5_1000): the striped tiles 16 and 32 carry dirt (254).
	const auto cave = caveCorners("64cf0500ccf1c0bd21ade672bd5bb85f1f12cd00a7b547fb042d032a2e4fba31");
	CHECK(cave.size() == 256);
	CHECK(std::count(cave.begin() + 64, cave.begin() + 68, uint8_t(254)) > 0 && std::count(cave.begin() + 128, cave.begin() + 132, uint8_t(254)) > 0);
	const auto caveMask = masksFromCorners(cave);
	CHECK(caveMask.size() == 64 && caveMask[0] == 1);  // slot 0 plain stone 31
	// Ground IDENTITIES bz10k:0 (its corners as stored, starting 0x1a).
	const auto dry = groundCorners("ff6429306b43ad118299e23c46ae81fa4ff359c3eecc450b5b115410f01a618f");
	CHECK(dry.size() == 256 && dry[0] == 0x1a);
	CHECK(GroundFamilies.size() == 22 && std::string(GroundFamilies[0]) == "ground / brown" && std::string(GroundFamilies[21]) == "rubble / red");
	// supported: cave 253 / 254, dry ground 200..221, natural families without snow.
	CHECK(supported(253) && supported(254) && supported(200) && supported(221) && !supported(222) && !supported(252));
	CHECK(supported(2) && supported(13) && supported(16) && supported(34) && !supported(15) && !supported(26) && !supported(44));
	// snow_geometry: snowy corners on snow or cliff ground; all corners known.
	Signatures snow(256, 0);
	for (int k = 0; k < 4; ++k) snow[size_t(k)] = 26;
	snow[4] = 26;
	snow[5] = 15;
	snow[6] = 34;
	snow[7] = 2;
	for (int k = 0; k < 4; ++k) snow[size_t(8 + k)] = 34;
	snow[12] = 26;
	snow[13] = 26;
	snow[14] = 200;
	snow[15] = 26;
	CHECK(snowGeometry(snow, 0, 12) && snowGeometry(snow, 0, 9) && snowGeometry(snow, 0, 2) && snowGeometry(snow, 1, 2));
	CHECK(!snowGeometry(snow, 0, 10) && !snowGeometry(snow, 0, 13) && !snowGeometry(snow, 0, 14) && !snowGeometry(snow, 0, 16));
	CHECK(!snowGeometry(snow, 2, 12) && !snowGeometry(snow, 3, 12) && !snowGeometry(snow, 5, 12) && !snowGeometry({}, 0, 12));
	// verified(): masks only, like _build's `verified` dictionary.
	const auto v = verified({{3, std::vector<uint8_t>(64, 1)}});
	CHECK(v.size() == 1 && v.at(3).mask.size() == 64 && v.at(3).corners.empty());
}

EI_TEST_CASE(testCliffsShaderReference, "cliffs shader reference") {
	LandGrid land = fixture(2.0f);
	land.codes.assign(256, 1);
	land.codes[5 * 16 + 5] = 0;
	land.codes[5 * 16 + 6] = 0;
	const Field f = build(land, rock, rules());
	CHECK(f.admitted == 2 && eligibleAt(f, 5, 5) == 1.0f && eligibleAt(f, 6, 5) == 1.0f && eligibleAt(f, 4, 5) == 0.0f);
	CHECK(eligibleAt(f, -1, 0) == 0.0f && eligibleAt(f, 16, 0) == 0.0f);
	// Guards: vertices of the needed cells carry 114, others 255.
	CHECK(f.guards[size_t(10 * G + 10)] == 114 && f.guards[0] == 255 && near(guardAt(f, 10.5f, 10.25f), 114.0f / 255.0f));
	// Upper triangle of cell (8, 8): (9, 8) and (8, 9) are 255, (9, 9) 114.
	CHECK(near(guardAt(f, 0.0f, 0.0f), 1.0f) && near(guardAt(f, 8.5f, 8.75f), (255.0f * 0.25f + 255.0f * 0.5f + 114.0f * 0.25f) / 255.0f));
	// cliff_weights: the plain planes inside, attenuated toward an ineligible neighbour.
	const Vec3 wallNormal{-2.0f / std::sqrt(5.0f), 1.0f / std::sqrt(5.0f), 0.0f};  // Godot world
	const auto inner = cliffWeights(f, 5, 5, {0.9f, 0.5f}, wallNormal, 10.0f);
	const auto plain = surface::cliffPlanes(wallNormal, guardAt(f, 11.8f, 11.0f), 10.0f);
	CHECK(near(inner[0], plain[0]) && near(inner[1], plain[1]) && near(inner[2], plain[2]));  // eligible x neighbour, wy = 0
	CHECK(near(inner[1], 1.0f) && near(inner[0], 1.0f) && near(inner[2], 0.0f));
	const auto edge = cliffWeights(f, 5, 5, {0.0f, 0.5f}, wallNormal, 10.0f);
	CHECK(near(edge[1], 0.0f));  // the original colour at an unsupported neighbour's edge
	const auto shared = cliffWeights(f, 5, 5, {1.0f, 0.5f}, wallNormal, 10.0f);
	CHECK(near(shared[1], 1.0f));  // an eligible neighbour shares the projection
	const auto corner = cliffWeights(f, 5, 5, {1.0f, 0.0f}, wallNormal, 10.0f);
	CHECK(near(corner[1], 0.0f));
	CHECK(cliffWeights(f, 4, 5, {0.5f, 0.5f}, wallNormal, 10.0f)[1] == 0.0f && cliffWeights(f, 5, 5, {0.5f, 0.5f}, wallNormal, 150.0f)[1] == 0.0f);
	// cliff_projected_surface weights merge equal donors.
	const auto w0 = blendWeights({1, 1, 2, 1}, {0.0f, 0.0f});
	CHECK(near(w0[0], 1.0f) && near(w0[1] + w0[2] + w0[3], 0.0f));
	const auto w1 = blendWeights({1, 1, 2, 1}, {0.5f, 0.5f});
	CHECK(near(w1[0], 0.75f) && near(w1[1], 0.0f) && near(w1[2], 0.25f) && near(w1[3], 0.0f));
	const auto w2 = blendWeights({5, 4, 1, 2}, {0.9f, 0.1f});
	CHECK(near(w2[1], 1.0f) && near(w2[0] + w2[2] + w2[3], 0.0f));
}

EI_TEST_CASE(testCliffsSlopeField, "cliffs slope field") {
	// A plane: every vertex carries the plane's normal, and its steepest up is the plane's.
	const float slope = 2.0f, len = std::sqrt(slope * slope + 1.0f);
	const std::vector<SlopeTexel> plane = slopeField(fixture(slope));
	CHECK(plane.size() == size_t(G) * G);
	bool exact = true;
	for (const SlopeTexel& t : plane)
		exact = exact && near(t.x, -slope / len) && near(t.y, 0.0f) && near(t.z, 1.0f / len) && near(t.steepUp, 1.0f / len);
	CHECK(exact);
	// A wall between two flats (16 m over the diagonal x + y = 32): the wall's own
	// feet report its steep up while their averaged normal stays well above it, and
	// flat ground one vertex away is untouched. The steep face's neighbours differ
	// in up at a triangle edge, the field's vertices do not jump by the face's value.
	LandGrid land = fixture(0.0f);
	wall(land);
	const std::vector<SlopeTexel> field = slopeField(land);
	const SlopeTexel foot = field[size_t(16 * G + 16)], flatGround = field[size_t(4 * G + 4)];
	CHECK(near(flatGround.x, 0.0f) && near(flatGround.y, 0.0f) && near(flatGround.z, 1.0f) && near(flatGround.steepUp, 1.0f));
	const float wallUp = 1.0f / std::sqrt(2.0f * 16.0f * 16.0f + 1.0f);
	CHECK(near(foot.steepUp, wallUp));
	CHECK(foot.z > foot.steepUp + 0.05f);
	CHECK(foot.x < 0.0f && foot.y < 0.0f);  // leaning away from the rising side
	// Unit normals everywhere; malformed grids face up instead of reading out of range.
	bool unit = true;
	for (const SlopeTexel& t : field) unit = unit && near(t.x * t.x + t.y * t.y + t.z * t.z, 1.0f);
	CHECK(unit);
	LandGrid broken = land;
	broken.heights.pop_back();
	const std::vector<SlopeTexel> rejected = slopeField(broken);
	CHECK(rejected.size() == size_t(G) * G && rejected[0].z == 1.0f && rejected[0].steepUp == 1.0f);
	CHECK(slopeField(LandGrid{}).empty());
}

EI_TEST_CASE(testCliffsSectorLayout, "cliffs sector layout") {
	// A decoded sector (Terrain::load layout) gives the same field as its land grid.
	Terrain t;
	t.prefix = "zone0";
	t.sectorsX = t.sectorsY = 1;
	t.textureSize = 512;
	t.tileSize = 64;
	t.texturesCount = 1;
	t.tileTypes = rock;
	const LandGrid grid = fixture(2.0f);
	t.heights = grid.heights;
	TerrainSector s;
	std::vector<int32_t> codes(256);
	for (int i = 0; i < 256; ++i) codes[size_t(i)] = (i % 3 == 0 ? 0 : 1) | ((i % 4) << 14);
	for (int tile = 0; tile < 256; ++tile) {
		const int tx = tile % 16, ty = tile / 16;
		for (int dy = 0; dy < 3; ++dy)
			for (int dx = 0; dx < 3; ++dx) {
				const size_t i = size_t((ty * 2 + dy) * G + tx * 2 + dx);
				s.land.positions.push_back({grid.xy[i].x, grid.xy[i].y, grid.heights[i]});
				s.land.normals.push_back(grid.normals[i]);
				Vec2 uv;
				tileUV(codes[size_t(tile)], dx, dy, uv);
				s.land.uv.push_back(uv);
				s.land.atlas.push_back(0);
				s.land.colors.push_back({0, 0, 0, 0});
			}
	}
	t.sectors.push_back(s);
	LandGrid land = grid;
	land.codes = codes;
	const Field direct = build(land, rock, rules());
	const Field decoded = build(t, rules());
	CHECK(direct.admitted == 86 && decoded.admitted == direct.admitted && decoded.eligible == direct.eligible && decoded.guards == direct.guards);
	// Per mesh vertex: its tile (UV2.y), grid vertex and the field's bytes.
	const auto tiles = sectorTiles(32, 1, 1);
	CHECK(tiles[0] == 16 * 32 + 16 && tiles[9] == 16 * 32 + 17 && tiles[16 * 9] == 17 * 32 + 16);
	const auto vertices = sectorGridVertices(direct, 0, 0);
	CHECK(vertices[0] == 0 && vertices[8] == 2 * G + 2 && vertices[9] == 2 && vertices[16 * 9 + 4] == 3 * G + 1);
	const auto bytes = sectorVertexBytes(direct, 0, 0);
	CHECK(bytes.eligible.size() == 2304 && bytes.eligible[0] == 255 && bytes.eligible[9] == 0 && bytes.guards[4] == 114);
	CHECK(bytes.geometryEligible[27] == 255 && bytes.eligible[27] == 255);
}

EI_TEST_CASE(testCliffsRockMesh, "cliffs rock walls") {
	// terrain_cliff_mesh.gd: a 16 m diagonal staircase wall of verified rock.
	LandGrid land = fixture(0.0f);
	wall(land);
	const Source source = sourceMesh(land);
	const Source saved = source;
	const Field field = build(land, rock, rules());
	CHECK(field.needsGeometry() && field.admitted > 0);
	WallMesh mesh(land, field);
	CHECK(mesh.valid());
	mesh.prepare(source.mesh, source.tiles);
	const auto result = mesh.arrays(source.mesh, source.tiles);
	CHECK(result.changed && mesh.patchCount() > 0 && mesh.refinedTriangles() > 0 && !mesh.snowTile(0) && mesh.snowEdges() == 0);
	inspect(source, result, true, 0.60001);
	CHECK(sameMesh(source.mesh, saved.mesh));  // the deformation input is never mutated
	const size_t patches = mesh.patchCount();
	mesh.prepare(source.mesh, source.tiles);
	CHECK(mesh.patchCount() == patches && sameMesh(mesh.arrays(source.mesh, source.tiles).mesh, result.mesh));  // deterministic
	// Unsupported neighbours keep their mesh and force stationary boundaries.
	land.codes[7 * 16 + 8] = 1;
	const Field guarded = build(land, rock, rules());
	const Source guardedSource = sourceMesh(land);
	WallMesh second(land, guarded);
	second.prepare(guardedSource.mesh, guardedSource.tiles);
	CHECK(!second.hasPatch(7 * 16 + 8) && second.hasPatch(7 * 16 + 7) && second.hasPatch(8 * 16 + 7));
	inspect(guardedSource, second.arrays(guardedSource.mesh, guardedSource.tiles), true, 0.60001);
	// A field without geometry eligibility leaves every mesh as authored.
	WallMesh none(land, build(land, rock, unverified));
	none.prepare(source.mesh, source.tiles);
	const auto untouched = none.arrays(source.mesh, source.tiles);
	CHECK(!untouched.changed && sameMesh(untouched.mesh, source.mesh) && none.patchCount() == 0);
	CHECK(!WallMesh(land, Field{}).valid() && !WallMesh().arrays(source.mesh, source.tiles).changed);
}

EI_TEST_CASE(testCliffsShiftedBoundary, "cliffs shifted boundary") {
	// terrain_cliff_mesh.gd shifted_boundary: signed MPR offsets put anchors
	// past the nearest metre; eligibility follows the authored tile.
	LandGrid land = fixture(0.0f);
	const Vec2 offset{-128.0f / 252.0f, 127.0f / 252.0f};
	for (int y = 0; y < G; ++y)
		for (int x = 0; x < G; ++x) land.xy[size_t(y * G + x)] = {float(x) + offset.x, float(y) + offset.y};
	wall(land);
	land.codes[7 * 16 + 8] = 1;
	const Source source = sourceMesh(land);
	const Field field = build(land, rock, rules());
	WallMesh mesh(land, field);
	mesh.prepare(source.mesh, source.tiles);
	const auto result = mesh.arrays(source.mesh, source.tiles);
	int checked = 0, displaced = 0;
	for (uint32_t index : result.mesh.indices) {
		const Vec2 g = result.mesh.uv[index];
		if (!(((g.x == 16.0f || g.x == 18.0f) && g.y >= 14.0f && g.y <= 16.0f) || ((g.y == 14.0f || g.y == 16.0f) && g.x >= 16.0f && g.x <= 18.0f)))
			continue;
		++checked;
		const int ax = int(std::floor(g.x)), ay = int(std::floor(g.y));
		const double fx = g.x - ax, fy = g.y - ay;
		auto h = [&](int x, int y) { return double(land.heights[size_t(std::min(y, 32) * G + std::min(x, 32))]); };
		const double height = (h(ax, ay) * (1 - fx) + h(ax + 1, ay) * fx) * (1 - fy) + (h(ax, ay + 1) * (1 - fx) + h(ax + 1, ay + 1) * fx) * fy;
		const Vec3 expected{g.x + offset.x, g.y + offset.y, float(height)};
		if (dist(result.mesh.positions[index], expected) > 0.00001) ++displaced;
	}
	CHECK(checked > 40 && displaced == 0);
}

EI_TEST_CASE(testCliffsSnowContours, "cliffs snow contours") {
	// terrain_snow_contours.gd: identified tall snow keeps its projection but
	// gets bounded contour refinement; ice, water and unknown ground do not.
	LandGrid land = fixture(0.0f);
	wall(land);
	const Source source = sourceMesh(land);
	const auto heights = land.heights;
	const Field field = build(land, snowTypes(), snowRules());
	CHECK(field.admitted == 0 && field.classified == 0 && !field.hasTextures() && field.snowTall && field.needsGeometry());
	CHECK(std::count(field.geometryEligible.begin(), field.geometryEligible.end(), uint8_t(255)) == 256 && field.guards.empty());
	CHECK(std::count(field.ownFill.begin(), field.ownFill.end(), uint8_t(0)) == 256);  // CL-8: snow keeps the tile mean
	WallMesh mesh(land, field);
	mesh.prepare(source.mesh, source.tiles);
	CHECK(mesh.snowTile(0) && mesh.snowEdges() > 0);
	// A visible ridge bevel may inset its cosmetic tip; heights / source stay.
	inspect(source, mesh.arrays(source.mesh, source.tiles), false, 0.30002);
	CHECK(land.heights == heights);
	LandGrid flat = land;
	std::fill(flat.heights.begin(), flat.heights.end(), 0.0f);
	CHECK(!build(flat, snowTypes(), snowRules()).needsGeometry());  // flat snow allocates nothing
	for (int ground : {10, 13, 14, 16}) {
		std::vector<int32_t> types = snowTypes();
		types[0] = ground;
		CHECK(!build(land, types, snowRules()).needsGeometry());
	}
	// Loose snow (9) is snow geometry too; masks alone (verified) never are.
	std::vector<int32_t> loose = snowTypes();
	loose[0] = 9;
	CHECK(build(land, loose, snowRules()).snowTall && !build(land, snowTypes(), verified({{0, std::vector<uint8_t>(64, 0)}})).needsGeometry());
}

namespace {

// terrain_snow_rounding.gd dense_tile: SoftGroundDeform._subdivide's 16-way
// triangles of one authored tile, appended after the sector's vertices.
Source withDense(const Source& source, int tile, size_t& first, size_t& count, std::vector<uint32_t>& denseIds) {
	Source combined = source;
	first = combined.mesh.positions.size();
	const MeshArrays& m = source.mesh;
	std::vector<uint32_t> indices;
	for (int tri = 0; tri < 8; ++tri) {
		const size_t at = size_t(tile) * 24 + size_t(tri) * 3;
		const uint32_t a = m.indices[at], b = m.indices[at + 1], c = m.indices[at + 2];
		const uint32_t base = uint32_t(combined.mesh.positions.size() - first);
		std::vector<uint32_t> rows;
		for (int y = 0; y <= 16; ++y) {
			rows.push_back(uint32_t(combined.mesh.positions.size() - first) - base);
			for (int x = 0; x <= 16 - y; ++x) {
				const double v = y / 16.0, u = x / 16.0, w = 1.0 - u - v;
				auto mix3 = [&](const Vec3& p, const Vec3& q, const Vec3& r) {
					return Vec3{float(p.x * w + q.x * u + r.x * v), float(p.y * w + q.y * u + r.y * v), float(p.z * w + q.z * u + r.z * v)};
				};
				combined.mesh.positions.push_back(mix3(m.positions[a], m.positions[b], m.positions[c]));
				combined.mesh.normals.push_back(mix3(m.normals[a], m.normals[b], m.normals[c]));
				combined.mesh.uv.push_back({float(m.uv[a].x * w + m.uv[b].x * u + m.uv[c].x * v), float(m.uv[a].y * w + m.uv[b].y * u + m.uv[c].y * v)});
				combined.mesh.atlas.push_back(0);
				combined.mesh.colors.push_back({float(0.25 * w), float(0.5 * u), float(0.75 * v), 1.0f});
				combined.tiles.push_back(tile);
			}
		}
		for (int y = 0; y < 16; ++y)
			for (int x = 0; x < 16 - y; ++x) {
				const uint32_t i = uint32_t(first) + base + rows[size_t(y)] + uint32_t(x), j = uint32_t(first) + base + rows[size_t(y) + 1] + uint32_t(x);
				indices.insert(indices.end(), {i, i + 1, j});
				if (x < 16 - y - 1) indices.insert(indices.end(), {i + 1, j + 1, j});
			}
	}
	count = combined.mesh.positions.size() - first;
	denseIds = indices;
	combined.mesh.indices.clear();
	for (int row = 0; row < 256; ++row) {
		if (row != tile)
			combined.mesh.indices.insert(combined.mesh.indices.end(), m.indices.begin() + row * 24, m.indices.begin() + row * 24 + 24);
		else
			combined.mesh.indices.insert(combined.mesh.indices.end(), indices.begin(), indices.end());
	}
	return combined;
}

// terrain_snow_rounding.gd shading_and_crest.
void shadingAndCrest(const Source& source, const WallMesh::Result& result) {
	const auto authored = originals(source);
	const MeshArrays& m = result.mesh;
	int crest = 0, badHeight = 0, badNormal = 0, walls = 0;
	double offset = 0.0, alignment = 0.0;
	std::map<long long, Vec3> shared;
	for (uint32_t index : m.indices) {
		const Vec3 p = m.positions[index];
		const Vec2 g = m.uv[index];
		const double d = dist2(p, g);
		offset = std::max(offset, d);
		if (p.z == 16.0f && d > 0.005) ++crest;
		if (std::fabs(double(p.z) - authoredAt(authored, g).z) > 0.00001) ++badHeight;
		const auto hit = shared.find(key(g));
		if (hit != shared.end() && dist(unit(m.normals[index]), hit->second) > 0.00001) ++badNormal;
		shared[key(g)] = unit(m.normals[index]);
	}
	for (size_t i = 0; i + 3 <= m.indices.size(); i += 3) {
		const uint32_t a = m.indices[i], b = m.indices[i + 1], c = m.indices[i + 2];
		const Vec3 geometric = unit(crs(sub(m.positions[c], m.positions[a]), sub(m.positions[b], m.positions[a])));
		if (geometric.z > 0.2f) continue;
		++walls;
		const Vec3 n{m.normals[a].x + m.normals[b].x + m.normals[c].x, m.normals[a].y + m.normals[b].y + m.normals[c].y,
			m.normals[a].z + m.normals[b].z + m.normals[c].z};
		alignment += dt(geometric, unit(n));
	}
	CHECK(crest > 20);          // level crests gain a curved silhouette shared with their caps
	CHECK(offset <= 0.30001);   // snow-only geometry stays within 30 cm
	CHECK(badHeight == 0);      // interpolated authored heights stay exact
	CHECK(badNormal == 0);      // shared curved edges keep coherent normals
	CHECK(walls > 100 && alignment / std::max(walls, 1) > 0.75);
}

}  // namespace

EI_TEST_CASE(testCliffsSnowRounding, "cliffs snow rounding") {
	// terrain_snow_rounding.gd: a level crest changing direction (small ledges).
	LandGrid land = fixture(0.0f);
	wall(land, 1);
	const Source source = sourceMesh(land);
	const Field field = build(land, snowTypes(), snowRules());
	WallMesh builder(land, field);
	CHECK(builder.valid() && field.snowTall);
	builder.prepare(source.mesh, source.tiles);
	const auto result = builder.arrays(source.mesh, source.tiles);
	std::printf("  snow rounding: %zu insets, %zu curved edges, %zu bevel points, %d refined\n", builder.snowInsets(), builder.snowEdges(),
		builder.snowBevelled(), builder.refinedTriangles());
	CHECK(builder.snowInsets() > 0 && builder.snowEdges() > 0);
	inspect(source, result, false, 0.30002);
	shadingAndCrest(source, result);

	// dense_preserved: active footprints keep their complete 16-way tessellation.
	int tile = -1;
	for (int t : builder.patchTiles())
		if (builder.patch(t)->positions.size() > 24) {
			tile = t;
			break;
		}
	CHECK(tile >= 0);
	if (tile >= 0) {
		size_t first = 0, count = 0;
		std::vector<uint32_t> denseIds;
		const Source combined = withDense(source, tile, first, count, denseIds);
		CHECK(count == size_t(WallMesh::DenseTriVertices) * 8);
		const auto dense = builder.arrays(combined.mesh, combined.tiles);
		size_t retained = 0;
		for (uint32_t index : dense.mesh.indices) retained += index >= first && index < first + count;
		CHECK(retained == denseIds.size());
		bool exact = true;
		for (size_t i = first; i < first + count; ++i)
			exact = exact && dense.mesh.uv[i].x == combined.mesh.uv[i].x && dense.mesh.uv[i].y == combined.mesh.uv[i].y
				&& dense.mesh.colors[i].r == combined.mesh.colors[i].r && dense.mesh.colors[i].b == combined.mesh.colors[i].b;
		CHECK(exact);  // footprint texture coordinates and lighting channels stay exact
		CHECK(sameMesh(dense.mesh, builder.arrays(combined.mesh, combined.tiles).mesh));  // cached dense snow is deterministic
		std::map<long long, Vec3> shared;
		for (uint32_t index : result.mesh.indices)
			if (result.tiles[index] == tile) shared[key(result.mesh.uv[index])] = result.mesh.positions[index];
		int matched = 0, mismatches = 0;
		for (size_t i = first; i < first + count; ++i) {
			const auto hit = shared.find(key(combined.mesh.uv[i]));
			if (hit == shared.end()) continue;
			++matched;
			if (dist(dense.mesh.positions[i], hit->second) > 0.00001) ++mismatches;
		}
		CHECK(matched > 20 && mismatches == 0);  // dense snow and the installed contour share one surface
	}

	// boundary_continuity: adjacent rock keeps its exact contour; seams join.
	const int rockTile = 7 * 16 + 8;
	Field rockField = field;
	std::fill(rockField.eligible.begin(), rockField.eligible.end(), uint8_t(255));
	WallMesh rockMesh(land, rockField);
	rockMesh.prepare(source.mesh, source.tiles);
	Field mixedField = field;
	std::fill(mixedField.eligible.begin(), mixedField.eligible.end(), uint8_t(0));
	mixedField.eligible[rockTile] = 255;
	WallMesh mixed(land, mixedField);
	mixed.prepare(source.mesh, source.tiles);
	CHECK(mixed.patch(rockTile) && rockMesh.patch(rockTile) && sameMesh(*mixed.patch(rockTile), *rockMesh.patch(rockTile)));
	const auto joined = mixed.arrays(source.mesh, source.tiles);
	std::map<long long, std::pair<Vec3, Vec3>> seen;
	int seamCount = 0, positionSeams = 0, normalSeams = 0;
	for (uint32_t index : joined.mesh.indices) {
		const auto k = key(joined.mesh.uv[index]);
		const Vec3 p = joined.mesh.positions[index], n = unit(joined.mesh.normals[index]);
		const auto hit = seen.find(k);
		if (hit != seen.end()) {
			++seamCount;
			if (dist(p, hit->second.first) > 0.00001) ++positionSeams;
			if (dist(n, hit->second.second) > 0.00001) ++normalSeams;
		}
		seen[k] = {p, n};
	}
	CHECK(seamCount > 1000 && positionSeams == 0);
	CHECK(normalSeams == 0);
	mixedField.eligible[rockTile] = 0;
	mixedField.geometryEligible[rockTile] = 0;
	WallMesh guarded(land, mixedField);
	guarded.prepare(source.mesh, source.tiles);
	CHECK(!guarded.hasPatch(rockTile));  // an unsupported neighbour keeps its authored triangles
	const auto kept = guarded.arrays(source.mesh, source.tiles);
	int samples = 0, changed = 0;
	for (uint32_t index : kept.mesh.indices) {
		const Vec2 g = kept.mesh.uv[index];
		if (!(((g.x == 16.0f || g.x == 18.0f) && g.y >= 14.0f && g.y <= 16.0f) || ((g.y == 14.0f || g.y == 16.0f) && g.x >= 16.0f && g.x <= 18.0f)))
			continue;
		++samples;
		if (dist2(kept.mesh.positions[index], g) > 0.00001 || dist(kept.mesh.normals[index], Vec3{0.0f, 0.0f, 1.0f}) > 0.00001) ++changed;
	}
	CHECK(samples > 40 && changed == 0);

	// signed_offsets: narrow signed-XY triangles keep heights, bounds and winding.
	for (int pattern = 0; pattern < 4; ++pattern) {
		LandGrid signedLand = land;
		for (int y = 0; y < G; ++y)
			for (int x = 0; x < G; ++x) {
				double dx = x % 2 == 0 ? 125.0 : -125.0, dy = y % 2 == 0 ? 125.0 : -125.0;
				if (pattern == 0) dy = 0.0;
				else if (pattern == 1) dx = 0.0;
				else if (pattern == 3) {
					dx = std::round(std::sin((x + y) * 0.8) * 50.0);
					dy = std::round(std::cos((x - y) * 0.7) * 50.0);
				}
				signedLand.xy[size_t(y * G + x)] = {float(x) + float(dx) / 252.0f, float(y) + float(dy) / 252.0f};
			}
		const Field signedField = build(signedLand, snowTypes(), snowRules());
		CHECK(signedField.rejectedGeometry == 0);
		const Source signedSource = sourceMesh(signedLand);
		WallMesh candidate(signedLand, signedField);
		candidate.prepare(signedSource.mesh, signedSource.tiles);
		const auto out = candidate.arrays(signedSource.mesh, signedSource.tiles);
		const auto original = originals(signedSource);
		std::map<long long, std::pair<Vec3, Vec3>> edges;
		int bad = 0, seams = 0, folded = 0;
		double maxOffset = 0.0;
		for (uint32_t index : out.mesh.indices) {
			const Vec3 p = out.mesh.positions[index];
			const Vec2 g = out.mesh.uv[index];
			const Vec3 at = authoredAt(original, g);
			maxOffset = std::max(maxOffset, dist(p, at));
			if (!finiteV(p) || !finiteV(out.mesh.normals[index]) || std::fabs(double(p.z) - at.z) > 0.00001) ++bad;
			const auto hit = edges.find(key(g));
			if (hit != edges.end() && (dist(p, hit->second.first) > 0.00001 || dist(unit(out.mesh.normals[index]), hit->second.second) > 0.00001)) ++seams;
			edges[key(g)] = {p, unit(out.mesh.normals[index])};
		}
		for (size_t i = 0; i + 3 <= out.mesh.indices.size(); i += 3) {
			const Vec3 a = out.mesh.positions[out.mesh.indices[i]], b = out.mesh.positions[out.mesh.indices[i + 1]],
				c = out.mesh.positions[out.mesh.indices[i + 2]];
			const Vec2 ga = out.mesh.uv[out.mesh.indices[i]], gb = out.mesh.uv[out.mesh.indices[i + 1]], gc = out.mesh.uv[out.mesh.indices[i + 2]];
			const Vec2 g{(ga.x + gb.x + gc.x) / 3.0f, (ga.y + gb.y + gc.y) / 3.0f};
			const float cx = std::clamp(std::floor(g.x), 0.0f, 31.0f), cy = std::clamp(std::floor(g.y), 0.0f, 31.0f);
			Vec3 pa = original.at(key({cx, cy})), pb = original.at(key({cx + 1, cy})), pc = original.at(key({cx, cy + 1}));
			if (g.x - cx + g.y - cy > 1.0f) {
				pa = original.at(key({cx + 1, cy + 1}));
				std::swap(pb, pc);
			}
			const Vec3 face = crs(sub(c, a), sub(b, a));
			if (dt(face, face) < 1e-14 || dt(face, crs(sub(pb, pa), sub(pc, pa))) <= 0.0) ++folded;
		}
		CHECK(bad == 0 && maxOffset <= 0.30002);
		CHECK(seams == 0);
		CHECK(folded == 0);
		CHECK(crossings(out.mesh) == 0);
	}

	// planes: flat floors stay byte-identical; planar slopes stay on their plane.
	LandGrid flat = land;
	std::fill(flat.heights.begin(), flat.heights.end(), 0.0f);
	const Source flatSource = sourceMesh(flat);
	WallMesh plain(flat, build(flat, snowTypes(), snowRules()));
	plain.prepare(flatSource.mesh, flatSource.tiles);
	const auto same0 = plain.arrays(flatSource.mesh, flatSource.tiles);
	CHECK(!same0.changed && sameMesh(same0.mesh, flatSource.mesh));
	LandGrid slope = fixture(4.0f);
	const Source slopeSource = sourceMesh(slope);
	WallMesh planar(slope, build(slope, snowTypes(), snowRules()));
	planar.prepare(slopeSource.mesh, slopeSource.tiles);
	const auto onPlane = planar.arrays(slopeSource.mesh, slopeSource.tiles);
	int moved = 0;
	for (uint32_t index : onPlane.mesh.indices) {
		const Vec2 g = onPlane.mesh.uv[index];
		if (dist(onPlane.mesh.positions[index], Vec3{g.x, g.y, g.x * 4.0f}) > 0.00001) ++moved;
	}
	CHECK(moved == 0 && onPlane.mesh.indices.size() == slopeSource.mesh.indices.size());
}

namespace {

struct Out {
	Bytes b;
	Out& u8(uint8_t v) { b.push_back(v); return *this; }
	Out& u16(uint16_t v) { u8(uint8_t(v & 0xFF)); return u8(uint8_t(v >> 8)); }
	Out& u32(uint32_t v) { for (int i = 0; i < 4; ++i) u8(uint8_t(v >> (i * 8))); return *this; }
	Out& f32(float f) { uint32_t v; std::memcpy(&v, &f, 4); return u32(v); }
	Out& str(const std::string& s) { b.insert(b.end(), s.begin(), s.end()); return *this; }
};

Bytes mmpOf(const char* tag, int w, int h, const Bytes& blocks) {
	Out o;
	o.u32(mmp::MAGIC).u32(uint32_t(w)).u32(uint32_t(h)).u32(1).str(tag).u32(std::strcmp(tag, "DXT1") == 0 ? 4 : 8);
	while (o.b.size() < mmp::DATA_OFFSET) o.u8(0);
	o.b.insert(o.b.end(), blocks.begin(), blocks.end());
	return o.b;
}

void colourBlock(Bytes& b, int c0, int c1, uint32_t indices) {
	Out o;
	o.u16(uint16_t(c0)).u16(uint16_t(c1)).u32(indices);
	b.insert(b.end(), o.b.begin(), o.b.end());
}

Bytes resOf(const std::vector<std::pair<std::string, Bytes>>& files) {
	Out w;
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
	w.str(names);
	const uint32_t namesLen = uint32_t(names.size());
	std::memcpy(&w.b[8], &table, 4);
	std::memcpy(&w.b[12], &namesLen, 4);
	return w.b;
}

}  // namespace

EI_TEST_CASE(testCliffsOriginalDecode, "cliffs original atlas decode") {
	// Godot 4.7 BC1 as measured on zone5_1000 / synthetic blocks: endpoints and
	// mixes are the exact values rounded half up (ei::mmp::decode mixes 8-bit
	// endpoints). Pairs sit in blue; green 63 / 0 fixes the c0 > c1 order.
	Bytes blocks;
	for (int a = 0; a < 32; ++a)
		for (int b = 0; b < 32; ++b) colourBlock(blocks, 63 << 5 | a, b, 0xEAAAAAAAu);  // c0 > c1: four colours
	const Image four = originalImage(mmpOf("DXT1", 4 * 1024, 4, blocks));
	CHECK(four.valid() && four.width == 4096 && four.height == 4);
	int bad = 0;
	for (int k = 0; k < 1024; ++k) {
		const int a = k / 32, b = k % 32;
		const uint8_t* p = &four.rgba()[size_t(k * 4) * 4];
		const uint8_t* last = &four.rgba()[(size_t(3) * 4096 + size_t(k * 4 + 3)) * 4];
		bad += p[2] != std::lround((2 * a + b) * 255.0 / 93.0) || p[1] != 170 || p[0] != 0 || p[3] != 255;
		bad += last[2] != std::lround((a + 2 * b) * 255.0 / 93.0) || last[1] != 85 || last[3] != 255;
	}
	CHECK(bad == 0);
	blocks.clear();
	for (int a = 0; a < 32; ++a)
		for (int b = 0; b < 32; ++b) colourBlock(blocks, a, 63 << 5 | b, 0xEAAAAAAAu);  // c0 < c1: three colours
	const Image three = originalImage(mmpOf("DXT1", 4 * 1024, 4, blocks));
	bad = 0;
	for (int k = 0; k < 1024; ++k) {
		const int a = k / 32, b = k % 32;
		const uint8_t* p = &three.rgba()[size_t(k * 4) * 4];
		const uint8_t* last = &three.rgba()[(size_t(3) * 4096 + size_t(k * 4 + 3)) * 4];
		bad += p[2] != std::lround((a + b) * 255.0 / 62.0) || p[1] != 128 || p[3] != 255;  // 63 / 2 x 255 / 63 = 127.5 -> 128
		bad += last[0] != 0 || last[1] != 0 || last[2] != 0 || last[3] != 0;              // index 3: transparent black
	}
	CHECK(bad == 0);
	// zone5_1000 block 0 (0x7ac7, 0x5204): endpoint blue 7 is 58, not 57.
	blocks.clear();
	colourBlock(blocks, 0x7ac7, 0x5204, 0);
	const Image endpoint = originalImage(mmpOf("DXT1", 4, 4, blocks));
	CHECK(endpoint.rgba()[0] == 123 && endpoint.rgba()[1] == 89 && endpoint.rgba()[2] == 58);
	// BC2: alpha nibble x 17; its colour block always has four colours.
	blocks.clear();
	for (int i = 0; i < 8; ++i) blocks.push_back(uint8_t((i * 2 + 1) * 16 + i * 2));
	colourBlock(blocks, 0, 31 << 11, 0xAAAAAAAAu);
	const Image bc2 = originalImage(mmpOf("DXT3", 4, 4, blocks));
	bad = 0;
	for (int i = 0; i < 16; ++i) bad += bc2.rgba()[size_t((i / 4) * 4 + i % 4) * 4 + 3] != i * 17;
	CHECK(bad == 0 && bc2.rgba()[0] == 85);  // index 2 = 2/3 c0 + 1/3 c1 (three colours would give 128)
	CHECK(!originalImage(mmpOf("DXT1", 8, 8, Bytes(8, 0))).valid() && !originalImage(Bytes(10, 0)).valid());
	// An unknown 512 x 512 original is decoded but matches no identity.
	const Image unknown = originalImage(mmpOf("DXT1", 512, 512, Bytes(size_t(128) * 128 * 8, 0)));
	CHECK(unknown.valid() && unknown.rgba().size() == size_t(512) * 512 * 4 && classify(unknown).mask.empty());
}

EI_TEST_CASE(testCliffsReadMap, "cliffs read map") {
	// readMap: terrain.gd's land fields from raw .mp / .sec bytes; sector 1 missing.
	Out mp;
	const float maxAltitude = 1000.3f;
	mp.u32(Terrain::MP_MAGIC).f32(maxAltitude).u32(2).u32(1).u32(1).u32(512).u32(64).u32(64).u16(0).u16(0).u16(0);
	for (int i = 0; i < 64; ++i) mp.u32(i == 5 ? 12 : 2);
	Out sec;
	sec.u32(Terrain::SEC_MAGIC).u8(0);
	for (int i = 0; i < 33 * 33; ++i) {
		const int x = i % 33, y = i / 33;
		sec.u8(uint8_t(int8_t(x % 3 == 0 ? -125 : 7))).u8(uint8_t(int8_t(y % 2 ? 100 : 0))).u16(uint16_t(x * 977 + y * 31)).u32((1000u << 22) | (1500u << 11) | 1000u);
	}
	for (int t = 0; t < 256; ++t) sec.u16(uint16_t(t == 3 ? (2 << 14) | 5 : 0));
	const auto arc = ResArchive::fromBytes(resOf({{"cliff.mp", mp.b}, {"cliff000000.sec", sec.b}}));
	CHECK(arc != nullptr);
	if (!arc) return;
	const MapInput m = readMap(*arc, "Cliff");
	CHECK(m.valid() && m.prefix == "cliff" && m.texturesCount == 1 && m.textureSize == 512 && m.tileSize == 64 && m.tileTypes.size() == 64);
	CHECK(m.land.width == 32 && m.land.height == 16 && m.land.gridW() == 65 && m.land.heights.size() == size_t(65 * 33));
	bool heights = true, jitter = true;
	for (int y = 0; y < 33; ++y)
		for (int x = 0; x < 33; ++x) {
			const size_t at = size_t(y * 65 + x);
			heights = heights && m.land.heights[at] == float((x * 977 + y * 31) * (double(maxAltitude) / 65535.0));
			jitter = jitter && m.land.xy[at].x == float(x + double(float(x % 3 == 0 ? -125 : 7) / 252.0f))
				&& m.land.xy[at].y == float(y + double(float(y % 2 ? 100 : 0) / 252.0f));
		}
	CHECK(heights && jitter);
	const Vec3 n = m.land.normals[0];
	CHECK(near(n.x, 0.4472136f) && near(n.y, 0.0f) && near(n.z, 0.8944272f));  // (0.5, 0, 1) normalized
	CHECK(m.land.codes[3] == ((2 << 14) | 5) && m.land.codes[0] == 0);
	// Sector (1, 0) is missing: zero normals, heights and codes; grid xy.
	const size_t missing = size_t(10 * 65 + 40);
	CHECK(m.land.heights[missing] == 0.0f && m.land.normals[missing].z == 0.0f && m.land.xy[missing].x == 40.0f && m.land.codes[20] == 0);
	const Field f = build(m, rules());
	CHECK(f.gridW == 65 && f.classified > 0 && f.rejectedGeometry == 256);  // the missing sector's tiles stay neutral
	CHECK(f.eligible[3] == 0 && f.geometryEligible[20] == 0);  // tile 3 is slot 5 (ground 12, no mask)
	CHECK(readMap(*arc, "absent").prefix == "cliff");  // a single .mp header resolves any name (resolvePrefix)
}
