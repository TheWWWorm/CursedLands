// gfx_waterfalls (game/fx/waterfall_field.gd, waterfalls.gd): the remake's
// analytic fixtures (tools/tests/waterfalls.gd), its authored snapshot rules
// and the shell / spray built over a synthetic one-sector step.
#include "../EIFormats_water.h"
#include "../EIFormats_waterfall.h"
#include "ei_test.h"

#include <algorithm>
#include <cmath>

namespace {
using namespace ei;
using namespace ei::falls;

Field fixture(const std::string& mode = "step") {
	Field f;
	f.sizeX = 65;
	f.sizeY = 33;
	f.rest.assign(65 * 33, INFINITY);
	f.owners.assign(65 * 33, -1);
	f.bed.assign(65 * 33, 0.0f);
	for (int y = 3; y < 30; ++y)
		for (int x = mode == "border" ? 2 : 8; x < (mode == "wide" ? 57 : 25); ++x) {
			const size_t i = size_t(y * 65 + x);
			f.rest[i] = y < 16 ? 11.0f : 5.0f;
			if (mode == "rapid") f.rest[i] = 30.0f - float(y) * 0.75f;
			if (mode == "spike") f.rest[i] = 11.0f;
			f.bed[i] = mode == "buried" ? f.rest[i] + 1.0f : f.rest[i] - 2.5f;
			f.owners[i] = y < 16 ? 0 : 1;
		}
	if (mode == "spike" || mode == "step-spike") f.rest[8 * 65 + 20] = 9.0f;
	f.refresh(std::vector<float>(64, 0.0f));
	return f;
}

// One sector whose water tiles x 4..12, y 1..14 step from 11 m (vertex rows
// < 16) to 5 m, over ground 2.5 m below; materials 0 (type 3) and 1 (lava).
Terrain stepTerrain() {
	Terrain t;
	t.sectorsX = t.sectorsY = 1;
	t.materials.resize(2);
	t.materials[0].type = 3;
	t.materials[1].type = 2;
	t.liquidGround.assign(32 * 32, 0);
	t.heights.assign(33 * 33, 0.0f);
	auto water = [](int vy) { return vy < 16 ? 11.0f : 5.0f; };
	for (int vy = 0; vy < 33; ++vy)
		for (int vx = 0; vx < 33; ++vx) t.heights[size_t(vy * 33 + vx)] = water(vy) - 2.5f;
	TerrainSector s;
	for (int ty = 1; ty <= 14; ++ty)
		for (int tx = 4; tx <= 12; ++tx) {
			const uint32_t base = uint32_t(s.water.positions.size());
			for (int dy = 0; dy < 3; ++dy)
				for (int dx = 0; dx < 3; ++dx) {
					s.water.positions.push_back({float(tx * 2 + dx), float(ty * 2 + dy), water(ty * 2 + dy)});
					s.water.normals.push_back({0, 0, 1});
					s.water.material.push_back(0);
				}
			for (int qy = 0; qy < 2; ++qy)
				for (int qx = 0; qx < 2; ++qx) {
					const uint32_t a = base + uint32_t(qy * 3 + qx), b = a + 1, c = a + 3, e = a + 4;
					for (uint32_t v : {c, b, a, b, c, e}) s.water.indices.push_back(v);
				}
		}
	t.sectors.push_back(std::move(s));
	return t;
}
}  // namespace

EI_TEST_CASE(testWaterfallField, "waterfall field") {
	Field field = fixture();
	CHECK(field.falls.size() == 1);
	if (!field.falls.empty()) {
		const Fall& f = field.falls[0];
		// The levels follow the river and the pool; the lip and the downstream
		// direction the authored step; the lip spans the river.
		CHECK(near(f.top, 11.0f, 0.001f) && near(f.bottom, 5.0f, 0.001f));
		CHECK(f.direction.y > 0.99f && std::fabs(f.lip.y - 15.0f) < 0.1f);
		CHECK(std::fabs(f.width - 17.0f) < 0.1f);
	}
	for (const char* mode : {"rapid", "spike", "buried", "border", "wide"}) CHECK(fixture(mode).falls.empty());
	CHECK(fixture("step-spike").falls.size() == 1);
	// Unchanged levels reuse the classification; a flooded pool removes the
	// drop and restoring the levels restores the same records.
	const std::vector<Fall> before = field.falls;
	CHECK(!field.refresh(field.levels));
	std::vector<float> levels = field.levels;
	levels[1] = 6.0f;
	CHECK(field.refresh(levels) && field.falls.empty());
	levels[1] = 0.0f;
	field.refresh(levels);
	CHECK(field.falls == before);
	CHECK(!std::isfinite(field.sample({-0.01f, 10.0f}).x) && !std::isfinite(Field().sample({0, 0}).x));
	levels[0] = levels[1] = NAN;
	field.refresh(levels);
	CHECK(field.falls.empty());
}

EI_TEST_CASE(testWaterfallSnapshot, "waterfall snapshot") {
	// A type-4 tile's half-metre XY jitter keeps the authored tile grid; a
	// mixed owner at the lip stays available (material 65 is 1 with the flag).
	Terrain t;
	t.sectorsX = t.sectorsY = 1;
	t.heights.assign(33 * 33, -3.0f);
	t.liquidGround.assign(32 * 32, 0);
	t.materials.resize(2);
	t.materials[0].type = 4;
	t.materials[1].type = 3;
	TerrainSector s;
	for (int k = 0; k < 9; ++k) {
		s.water.positions.push_back({10.0f + float(k % 3) - 128.0f / 252.0f, 12.0f + float(k / 3) - 128.0f / 252.0f, 5.0f + float(k) * 0.1f});
		s.water.material.push_back(uint16_t(k == 0 ? 0 : 65));
	}
	s.water.indices = {0, 1, 3, 1, 4, 3, 4, 5, 7, 5, 8, 7};
	t.sectors.push_back(s);
	std::array<bool, 64> lava{};
	Field field(t, lava);
	CHECK(field.owners[12 * 33 + 10] == 0 && near(field.rest[12 * 33 + 10], 5.0f, 0.001f));
	CHECK(field.owners[12 * 33 + 11] == 1 && near(field.rest[12 * 33 + 11], 5.1f, 0.001f));
	// A lava owner cannot leak into the snapshot; a swamp tile seeds nothing.
	lava[1] = true;
	field = Field(t, lava);
	CHECK(field.owners[12 * 33 + 11] < 0 && field.owners[12 * 33 + 10] == 0);
	t.liquidGround[12 * 32 + 10] = 14;
	field = Field(t, lava);
	CHECK(size_t(std::count(field.owners.begin(), field.owners.end(), -1)) == field.owners.size());
	// Self-lit liquids do not fall.
	CHECK(fallMaterial(t, std::array<bool, 64>{}, 1) && !fallMaterial(t, lava, 1));
	t.materials[1].selfIllum = 0.5f;
	CHECK(!fallMaterial(t, std::array<bool, 64>{}, 1));
}

EI_TEST_CASE(testWaterfallGeometry, "waterfall shell and spray") {
	const Terrain t = stepTerrain();
	const std::array<bool, 64> lava{};
	const Field field(t, lava);
	CHECK(field.falls.size() == 1);
	if (field.falls.empty()) return;
	const Fall& f = field.falls[0];
	// Lip at row 15 over x 8..26 (width 19), the foot at row 17.
	CHECK(near(f.lip.x, 17.0f, 0.01f) && near(f.lip.y, 15.0f, 0.01f) && near(f.width, 19.0f, 0.01f) && near(f.run, 2.0f, 0.01f));
	CHECK(near(f.steepness, 3.0f, 0.01f) && f.topOwner == 0 && f.bottomOwner == 0);
	// The shell: whole water triangles near the drop, alpha 1 mid-fall and 0
	// past the sides; travel is the free-fall time down the drop.
	const Shell sh = shell(field, t, lava, f, MaxShellVertices);
	CHECK(!sh.positions.empty() && sh.positions.size() % 3 == 0 && sh.positions.size() <= size_t(MaxSiteVertices));
	CHECK(sh.indices.size() == sh.positions.size() && sh.uv.size() == sh.positions.size() && sh.alpha.size() == sh.positions.size());
	bool full = false, lipFade = false, timed = false;
	for (size_t i = 0; i < sh.positions.size(); ++i) {
		const Vec3& p = sh.positions[i];
		full |= near(p.x, 17.0f) && near(p.y, 16.0f) && near(sh.alpha[i], 1.0f);
		lipFade |= near(p.y, 14.0f) && sh.alpha[i] == 0.0f;  // 1 m above the lip: faded out
		// Row 16 at the pool, 6 m below the top: (sqrt(2.56 + 19.6 x 6) - 1.6) / 9.8.
		timed |= near(p.y, 16.0f) && near(sh.uv[i].y, (std::sqrt(2.56f + 19.6f * 6.0f) - 1.6f) / 9.8f, 1e-4f);
	}
	CHECK(full && lipFade && timed);
	CHECK(shell(field, t, lava, f, 30).positions.size() <= 30);
	// The surface: the highest authored triangle under a point.
	const Surface surface(t, lava, field.levels);
	CHECK(surface.sample({17.3f, 10.2f}).valid && near(surface.sample({17.3f, 10.2f}).height, 11.0f));
	CHECK(near(surface.sample({17.3f, 15.5f}).height, 8.0f, 1e-3f) && !surface.sample({2.0f, 2.0f}).valid);
	// Spray: every role is admitted, anchored 0.09 m over the river or the pool.
	const std::vector<Sprite> sprites = spray(field, surface, f, MaxSprites);
	int roles[3] = {};
	bool anchored = true;
	for (const Sprite& s : sprites) {
		++roles[s.role];
		anchored &= near(s.anchor.z, (s.role ? 5.0f : 11.0f) + 0.09f, 1e-3f) && s.seed >= 0.0f && s.seed < 1.0f;
	}
	CHECK(roles[0] == 36 && roles[1] == 40 && roles[2] == 20 && anchored);
	CHECK(spray(field, surface, f, 10).size() == 10);
	// No fall over lava, which has no surface for the shell either.
	std::array<bool, 64> lavaAll{};
	lavaAll[0] = true;
	CHECK(Field(t, lavaAll).falls.empty());
}

EI_TEST_CASE(testWaterfallPrograms, "waterfall spray and foam programs") {
	// A lip droplet (role 0, seed 0) 0.4 s into its 0.8 s life: half faded,
	// 0.64 m downstream, 0.12 m to the side and fallen 0.66 m.
	const SprayPose a = sprayPose(0.0f, 0, {0.0f, 1.0f}, 0.4f);
	CHECK(near(a.opacity, 0.25f) && near(a.offset.y, 0.64f) && near(a.offset.x, -0.12f) && near(a.offset.z, 0.12f - 0.784f) && near(a.extent, 0.055f));
	// Mist (role 2) rises and grows; a dead impact droplet is clear.
	const SprayPose m = sprayPose(0.0f, 2, {1.0f, 0.0f}, 2.0f);
	CHECK(near(m.offset.z, 0.7f) && near(m.extent, 0.86f) && m.opacity > 0.0f);
	CHECK(sprayPose(0.0f, 1, {1.0f, 0.0f}, 1.5f).opacity == 0.0f);
	// The foam: 0..1, scrolling with the clock.
	float lo = 1.0f, hi = 0.0f;
	for (int i = 0; i < 200; ++i) {
		const float v = foam({float(i % 20) * 0.37f, float(i / 20) * 0.21f}, 0.0f);
		lo = std::min(lo, v);
		hi = std::max(hi, v);
	}
	CHECK(lo >= 0.0f && hi <= 1.0f && hi - lo > 0.5f && foam({1.3f, 0.5f}, 0.25f) == foam({1.3f, 0.75f}, 0.5f));
}

// AUD-137e25d: a scripted rise of the fall's liquid (the Canyon of Death dam's 2.3 m, zone8.txt) moves the lip, the
// spray and the foam with it. The waterfall was rebuilt from the authored heights with zero offsets, so all three
// stayed at 11 m and 5 m; the foam ignored the levels even when they were given.
EI_TEST_CASE(testWaterfallFollowsTheLevel, "waterfall lip, spray and foam follow a raised level") {
	const Terrain t = stepTerrain();
	const std::array<bool, 64> lava{};
	Field field(t, lava);
	CHECK(field.falls.size() == 1);
	if (field.falls.empty()) return;
	const Shell authored = shell(field, t, lava, field.falls[0], MaxShellVertices);
	std::vector<float> levels(64, 0.0f);
	levels[0] = 2.3f;
	CHECK(field.refresh(levels) && field.falls.size() == 1);
	if (field.falls.empty()) return;
	const Fall& f = field.falls[0];
	CHECK(near(f.top, 13.3f, 0.001f) && near(f.bottom, 7.3f, 0.001f));
	const Shell raised = shell(field, t, lava, f, MaxShellVertices);
	CHECK(raised.positions.size() == authored.positions.size() && !raised.positions.empty());
	bool lifted = !raised.positions.empty();
	for (size_t i = 0; i < raised.positions.size() && i < authored.positions.size(); ++i)
		lifted &= near(raised.positions[i].z, authored.positions[i].z + 2.3f, 1e-4f) && near(raised.positions[i].x, authored.positions[i].x);
	CHECK(lifted);
	const Surface surface(t, lava, field.levels);
	bool anchored = true;
	for (const Sprite& s : spray(field, surface, f, MaxSprites)) anchored &= near(s.anchor.z, (s.role ? 7.3f : 13.3f) + 0.09f, 1e-3f);
	CHECK(anchored);
}

// AUD-6bb614f: a wake is admitted against the drawn liquid (water_surface.gd sample, water_interaction.gd _admit):
// the highest triangle under the point with the material's level offset and, with waves, the shader's sway and rise.
// The integer cell's level (the higher diagonal vertex) stood 3 m over the drawn slope of a shore triangle.
EI_TEST_CASE(testWaterSurfaceDrawn, "the drawn liquid surface follows levels and the vertex waves") {
	Terrain t = stepTerrain();
	t.materials[0].wave = 1.0f;
	const std::array<bool, 64> lava{};
	const std::vector<float> still(64, 0.0f);
	Surface s(t, lava, still);
	// The step's slope between rows 15 (11 m) and 16 (5 m): 10.4 m drawn 0.1 m down it; that cell's level is 11 m.
	CHECK(near(s.sample({17.3f, 15.5f}).height, 8.0f, 1e-3f));
	const SurfaceHit slope = s.sample({17.3f, 15.1f});
	CHECK(slope.valid && !slope.lava && near(slope.height, 10.4f, 1e-3f));
	CHECK(!water::admitContact(slope.lava, 0, 10.52f, 12.3f, slope.height));  // feet clear of the drawn water
	CHECK(water::admitContact(false, 0, 10.52f, 12.3f, 11.0f));               // the cell's level had admitted them
	CHECK(water::admitContact(slope.lava, 0, 10.3f, 12.1f, slope.height));
	CHECK(!water::admitContact(slope.lava, 0, 9.6f, 10.3f, slope.height));    // a body lying under the surface
	// A flood's offset moves the surface.
	std::vector<float> raised = still;
	raised[0] = 0.5f;
	s.setLevels(raised);
	CHECK(near(s.sample({17.3f, 15.5f}).height, 8.5f, 1e-3f));
	s.setLevels(still);
	// Waves: at each vertex's posed place the surface is that vertex's posed height (sway in x and y, rise in z), so
	// the sampler poses the triangles as the shader does, across the 2 m buckets the still triangles sit in.
	waves::State w(0.4f);
	for (int i = 0; i < 37; ++i) w.advance(0.03);
	const std::vector<float> grid = waves::phaseGrid();
	s.setWaves(&w, &grid);
	bool follows = true, swayed = false, rose = false;
	for (int vy = 4; vy <= 12; ++vy)
		for (int vx = 10; vx <= 24; ++vx) {
			const Vec3 base{float(vx), float(vy), 11.0f};
			const int cx = ((int(std::floor(base.x + 0.5f)) % 32) + 32) % 32, cy = ((int(std::floor(base.y + 0.5f)) % 32) + 32) % 32;
			const Vec3 p = waves::vertex(w, base, cx, cy, 0, 1.0f, grid[size_t(cy * 33 + cx)]);
			const SurfaceHit h = s.sample({p.x, p.y});
			follows &= h.valid && near(h.height, p.z, 2e-3f);
			swayed |= std::fabs(p.x - base.x) > 0.1f || std::fabs(p.y - base.y) > 0.1f;
			rose |= std::fabs(p.z - base.z) > 0.005f;
		}
	CHECK(follows && swayed && rose);
	s.setWaves(nullptr, nullptr);
	CHECK(near(s.sample({17.3f, 15.5f}).height, 8.0f, 1e-3f) && near(s.sample({17.3f, 10.2f}).height, 11.0f));
	// A type-4 liquid gets no wave from the shader (its UV1 wave is 0): it stays where it is drawn.
	Terrain t4 = stepTerrain();
	t4.materials[0].type = 4;
	t4.materials[0].wave = 1.0f;
	Surface s4(t4, lava, still);
	s4.setWaves(&w, &grid);
	CHECK(near(s4.sample({17.3f, 10.2f}).height, 11.0f) && near(s4.sample({17.3f, 15.5f}).height, 8.0f, 1e-3f));
}
