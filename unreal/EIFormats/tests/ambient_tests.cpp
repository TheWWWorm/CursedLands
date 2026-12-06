// gfx_ambient_particles (game/fx/ambient_particles.gd, ambient_habitats.gd):
// the regions and kinds, the scenery boxes and trees, the cell records and
// their admission, and the shader's pose.
#include "../EIFormats_ambient.h"
#include "ei_test.h"

#include <algorithm>
#include <cmath>

using namespace ei::ambient;

namespace {
Habitat open(const char* cover, bool leafy = false) {
	Habitat h;
	h.valid = true;
	h.area = cover;
	h.leafy = leafy;
	return h;
}
bool has(const std::vector<int>& kinds, int k) { return std::find(kinds.begin(), kinds.end(), k) != kinds.end(); }
}  // namespace

EI_TEST_CASE(testAmbientKinds, "ambient particle kinds") {
	CHECK(regionOf("gipat") == "outdoor" && regionOf("gipat2") == "outdoor" && regionOf("ingos") == "snow" && regionOf("suslanger") == "desert" && regionOf("dead_city") == "dead_city" && regionOf("x") == "unknown");
	CHECK(area(0) == "grass" && area(7) == "bare" && area(11) == "dry" && area(12) == "snow" && area(13) == "lava" && area(14) == "swamp" && area(8) == "unknown");
	// Gipat grass: pollen by day, fireflies by night; leaves near a broadleaf tree.
	CHECK(particles("outdoor", "gipat", open("grass"), 0.0f) == std::vector<int>{Pollen});
	CHECK(particles("outdoor", "gipat", open("grass", true), 1.0f) == (std::vector<int>{Leaves, Fireflies}));
	CHECK(particles("outdoor", "gipat2", open("grass"), 1.0f).empty());
	CHECK(particles("cave", "cave", open("bare"), 0.0f) == std::vector<int>{CaveDust} && particles("snow", "ingos", open("lava"), 0.0f) == std::vector<int>{Embers});
	CHECK(has(particles("desert", "suslanger", open("sand"), 0.0f), BlownDust) && has(particles("snow", "ingos", open("snow"), 0.0f), SnowGlitter));
	CHECK(has(particles("dead_city", "dead_city", open("bare"), 0.0f), Motes));
	Habitat blocked = open("grass");
	blocked.clear = false;
	CHECK(particles("outdoor", "gipat", blocked, 0.0f).empty() && particles("unknown", "x", open("grass"), 0.0f).empty());
	CHECK(near(particleSize(Leaves), 0.13f) && near(particleSize(BlownDust), 0.09f) && near(particleSize(Pollen), 0.055f));
	CHECK(nightAt(12.0f) == 0.0f && nightAt(2.0f) == 1.0f && near(nightAt(6.0f), 0.5f) && nightAt(23.0f) == 1.0f);
	CHECK(broadleaf("NAFLTR56") && broadleaf("nafltr76") && !broadleaf("nafltr59") && !broadleaf("nafltr20"));
}

EI_TEST_CASE(testAmbientHabitat, "ambient particle habitat") {
	Scenery s;
	// A 1 x 1 x 2 m post at (10, 10) turned 90 degrees about z, and a tree at (30, 30).
	const float h = std::sqrt(0.5f);
	s.addBox({10, 10, 0}, {h, 0, 0, h}, {-0.5f, -0.25f, 0}, {0.5f, 0.25f, 2});
	s.addTree({30, 30});
	CHECK(s.boxes() == 1 && s.trees() == 1);
	// Turned, the post is 0.5 m along x and 1 m along y (each grown by 0.12 m).
	CHECK(!s.clearAt({10.3f, 10.0f}, 0.0f) && s.clearAt({10.45f, 10.0f}, 0.0f) && !s.clearAt({10.0f, 10.55f}, 0.0f) && s.clearAt({10.0f, 10.7f}, 0.0f));
	CHECK(s.clearAt({10.0f, 10.0f}, 2.2f) && !s.clearAt({10.0f, 10.0f}, 1.8f));
	CHECK(s.leafy({34, 30}) && !s.leafy({36.5f, 30}) && !s.leafy({0, 0}));
	const GroundAt ground = [](ei::Vec2 p) { Ground g; g.valid = p.x >= 0; g.height = 1.0f; g.type = p.x < 20 ? 0 : 3; return g; };
	const LiquidAt liquid = [](ei::Vec2 p) { Liquid l; l.valid = p.y > 50; l.height = 1.05f + (p.y > 60 ? 0.1f : 0.0f); l.type = 6; return l; };
	const FloorAt floor = [](ei::Vec2 p) { return p.x > 40 ? 1.2f : -INFINITY; };
	Habitat a = habitat(ground, liquid, floor, &s, {5, 5});
	CHECK(a.valid && a.area == "grass" && !a.wet && a.clear && !a.leafy && near(a.height, 1.0f));
	// The liquid counts above 0.06 m over the ground; a floor over 0.10 m empties it.
	CHECK(!habitat(ground, liquid, floor, &s, {5, 55}).wet && habitat(ground, liquid, floor, &s, {5, 65}).area == "water");
	CHECK(!habitat(ground, liquid, floor, &s, {45, 5}).valid && !habitat(ground, liquid, floor, &s, {-1, 5}).valid);
	CHECK(habitat(ground, liquid, floor, &s, {30, 31}).leafy && habitat(ground, liquid, floor, &s, {30, 31}).area == "sand");
}

EI_TEST_CASE(testAmbientAdmission, "ambient particle cells and pose") {
	const uint32_t seed = ei::wind::mapSeed("zone1");
	// The lattice hash as the remake's Habitats.random (Wind.lattice of the mixed seed).
	CHECK(random(seed, 3, -2, 100) == ei::wind::lattice(seed ^ (3u * 0x85ebca77u) ^ (uint32_t(-2) * 0xc2b2ae3du), 100));
	const HabitatAt everywhere = [](ei::Vec2) { Habitat h; h.valid = true; h.area = "grass"; h.height = 2.0f; return h; };
	const std::vector<Record> cell = cellRecords(seed, "outdoor", "gipat", everywhere, 3, -2);
	CHECK(cell.size() == size_t(Lanes));
	for (const Record& r : cell) {
		// Day and night kinds merge: pollen or fireflies, from the lane's seed.
		CHECK((r.kind == Pollen || r.kind == Fireflies) && r.kind == (r.seed < 0.5f ? Pollen : Fireflies));
		CHECK(r.point.x >= 24 && r.point.x < 32 && r.point.y >= -16 && r.point.y < -8 && r.point.z == 2.0f);
	}
	Admission adm;
	CHECK(adm.rebuild({100, 100}, seed, "outdoor", "gipat", everywhere));
	CHECK(adm.cellsBuilt == 49 && adm.cachedCells() == 49 && adm.records().size() <= size_t(MaxParticles) && adm.records().size() > 100);
	for (const Record& r : adm.records()) CHECK(std::hypot(r.point.x - 100.0f, r.point.y - 100.0f) <= Range + 1e-3f);
	// The same cell: nothing to do; one cell east builds one new column.
	CHECK(!adm.rebuild({103, 101}, seed, "outdoor", "gipat", everywhere));
	CHECK(adm.rebuild({108.5f, 100}, seed, "outdoor", "gipat", everywhere) && adm.cellsBuilt == 56 && adm.cachedCells() == 49);
	// Pose: pollen at phase 0.5 rises 1.3 m with no wander; the wind does not move it at the middle of its life.
	Record p;
	p.kind = Pollen;
	p.seed = 0.5f;
	p.point = {0, 0, 1};
	const Pose a = pose(p, 0.0f, {1, 0}, 1.0f, {0, 0}, 0.0f, 0.0f, 0.0f, {});
	CHECK(near(a.point.z, 2.3f) && near(a.point.x, 0.0f) && near(a.presence, 1.0f));
	CHECK(near(pose(p, 0.0f, {1, 0}, 1.0f, {0, 0}, 1.0f, 0.0f, 0.0f, {}).presence, 0.2f) && pose(p, 0.0f, {1, 0}, 1.0f, {30, 0}, 0.0f, 0.0f, 0.0f, {}).presence == 0.0f);
	CHECK(pose(p, 0.0f, {1, 0}, 1.0f, {0, 0}, 0.0f, 0.0f, 0.0f, {{{0.0f, 0.0f, 2.3f, 1.1f}}}).presence == 0.0f);
	// Embers rise over 4 s; fireflies only at night.
	Record e = p;
	e.kind = Embers;
	e.seed = 0.0f;
	CHECK(near(pose(e, 1.0f, {0, 0}, 0.0f, {0, 0}, 0.0f, 0.0f, 0.0f, {}).point.z, 1.0f + 0.10f + 0.25f * 2.5f));
	Record f = p;
	f.kind = Fireflies;
	CHECK(pose(f, 0.0f, {0, 0}, 0.0f, {0, 0}, 0.0f, 0.0f, 0.0f, {}).presence == 0.0f && pose(f, 1.0f, {0, 0}, 0.0f, {0, 0}, 1.0f, 0.0f, 0.0f, {}).presence > 0.0f);
}

EI_TEST_CASE(testAmbientWildlife, "ambient wildlife species and residents") {
	CHECK(spec("frog") && std::string(spec("frog")->templ) == "unmoto" && near(spec("rat")->length, 0.23f) && !spec("cat"));
	Habitat bare = open("bare");
	CHECK(species("cave", bare, 0.5f, [] { return false; }) == "rat" && species("cave", bare, 0.7f, [] { return false; }) == "spider");
	CHECK(species("dead_city", bare, 0.0f, [] { return false; }) == "spider" && species("snow", open("snow"), 0.0f, [] { return false; }) == "snowmouse");
	CHECK(species("outdoor", open("grass"), 0.0f, [] { return true; }) == "frog" && species("outdoor", open("grass"), 0.0f, [] { return false; }).empty());
	Habitat steep = bare;
	steep.normal = {0.5f, 0.0f, 0.86f};
	CHECK(species("cave", steep, 0.0f, [] { return false; }).empty());
	// Water 0.2 m over the bank beyond x = 10.
	const HabitatAt wet = [](ei::Vec2 p) { Habitat h = open(p.x > 10 ? "water" : "grass"); h.wet = p.x > 10; h.type = p.x > 10 ? 6 : 0; h.height = p.x > 10 ? 1.2f : 1.0f; return h; };
	CHECK(shore(wet, {9, 0}, 1.0f) && !shore(wet, {5, 0}, 1.0f) && !shore(wet, {9, 0}, 3.0f));
	CHECK(threatRadius(true, true, false, true) == 9.0f && threatRadius(false, true, true, false) == 1.8f && threatRadius(false, true, false, true) == 5.5f && threatRadius(false, false, false, false) == 1.4f);
	// AUD-49cc5c0: attack, cast and hit clips fight; a stance cross, a script animation, idle and walking do not.
	CHECK(fightingAct(2) && fightingAct(3) && fightingAct(8));
	CHECK(!fightingAct(9) && !fightingAct(1) && !fightingAct(6) && !fightingAct(5) && !fightingAct(0));
	// A 90-degree view (tan 1): ahead in view, behind out, just past the side in by its radius, far past out.
	CHECK(inView(10, 0, 0, 1, 1, 1) && !inView(-10, 0, 0, 1, 1, 1) && inView(-0.5f, 0, 0, 1, 1, 1));
	CHECK(inView(10, 10.5f, 0, 1, 1, 1) && !inView(10, 12, 0, 1, 1, 1) && !inView(10, 0, 12, 1, 1, 1));
	const std::vector<Threat> one{{{0, 0}, 0.0f, 3.5f}};
	CHECK(near(threatAt(one, {2, 0}).x, 1.0f) && threatAt(one, {4, 0}).x == 0.0f && near(threatAt(one, {4, 0}, 1.0f).x, 1.0f) && threatAt(one, {2, 0}, 0.0f, 3.5f).x == 0.0f);

	// A flat cave floor: two ground residents near the focus.
	Life::World w;
	w.habitat = w.open = [](ei::Vec2 p) { Habitat h = open("bare"); h.type = 1; h.valid = p.x >= 0 && p.y >= 0; return h; };
	w.ground = [](ei::Vec2 p) { Ground g; g.valid = p.x >= 0 && p.y >= 0; g.height = 0.0f; return g; };
	w.clearAt = [](ei::Vec2, float) { return true; };
	w.available = [](const std::string&) { return true; };
	const uint32_t seed = ei::wind::mapSeed("zone2");
	Life cave;
	cave.step(w, {48, 48}, 0.0, 0.0f, seed, "cave", {});
	CHECK(cave.ground() == size_t(MaxGround) && cave.birds() == 0);
	for (const Resident* r : cave.all()) CHECK(r->kind == "rat" || r->kind == "spider");
	for (int i = 1; i <= 20; ++i) cave.step(w, {48, 48}, i * 0.05, 0.0f, seed, "cave", {});
	for (const Resident* r : cave.all()) CHECK(std::hypot(r->p.x - r->home.x, r->p.y - r->home.y) <= 0.46f && r->moving && !r->fleeing);
	// A unit at the first resident: it flees at 1.6 m/s, then leaves and its cell rests.
	const Resident* first = cave.all().front();
	const ei::Vec2 at = first->p;
	const int id = first->id;
	const std::vector<Threat> near1{{{at.x - 0.5f, at.y}, 0.0f, 1.4f}};
	cave.step(w, {48, 48}, 1.05, 0.0f, seed, "cave", near1);
	bool fleeing = false;
	for (const Resident* r : cave.all()) fleeing |= r->id == id && r->fleeing && r->p.x > at.x;
	CHECK(fleeing && cave.fled == 1);
	for (int i = 1; i <= 60; ++i) cave.step(w, {48, 48}, 1.05 + i * 0.05, 0.0f, seed, "cave", near1);
	bool gone = true;
	for (const Resident* r : cave.all()) gone &= r->id != id;
	CHECK(gone && cave.removed >= 1 && cave.cooldowns() >= 1);
	// A jump of the clock starts over.
	cave.step(w, {48, 48}, 10.0, 0.0f, seed, "cave", {});
	CHECK(cave.removed >= 2);

	// Gipat grass by day: a flock of three birds 2 m up; at night they fly off.
	Life day;
	Life::World g = w;
	g.habitat = g.open = [](ei::Vec2 p) { Habitat h = open("grass"); h.valid = p.x >= 0 && p.y >= 0; return h; };
	day.step(g, {48, 48}, 0.0, 0.0f, seed, "outdoor", {});
	CHECK(day.birds() == size_t(MaxBirds) && day.ground() == 0);
	for (const Resident* r : day.all()) CHECK(r->kind == "bird" && r->point.z >= 1.75f && r->point.z <= 2.25f);
	for (int i = 1; i <= 60; ++i) day.step(g, {48, 48}, i * 0.05, 1.0f, seed, "outdoor", {});
	CHECK(day.birds() == 0 && day.removed == MaxBirds);
}

EI_TEST_CASE(testAmbientQuestBird, "ambient quest messenger bird") {
	const ei::Vec3 hero{100.0f, 100.0f, 2.0f};
	float seq = 0.25f;
	const QuestBird::Random random = [&seq] { const float r = seq; seq = std::fmod(seq + 0.37f, 1.0f); return r; };
	const QuestBird::GroundAt ground = [](float, float) { return 0.0f; };
	const QuestBird::RayClear clear = [](ei::Vec3, ei::Vec3) { return true; };
	// _start_point: 50 m out in the random direction, 30 m over the hero.
	const ei::Vec3 s = QuestBird::startPoint(hero, 2.0f, clear, [] { return 0.0f; });
	CHECK(near(s.x, 150.0f) && near(s.y, 100.0f) && near(s.z, 32.0f));
	// A blocked ray: 3 m higher and 5 m nearer a try, at least 4 m out.
	int tries = 0;
	const ei::Vec3 b = QuestBird::startPoint(hero, 2.0f, [&tries](ei::Vec3 a, ei::Vec3) { CHECK(near(a.z, 3.5f)); return ++tries == 3; }, [] { return 0.0f; });
	CHECK(tries == 3 && near(b.x, 140.0f) && near(b.z, 38.0f));
	const ei::Vec3 n = QuestBird::startPoint(hero, 2.0f, [](ei::Vec3, ei::Vec3) { return false; }, [] { return 0.0f; });
	CHECK(near(n.x, 104.0f) && near(n.z, 2.0f + 30.0f + 199 * 3.0f));

	// The visit: phase 0 closes in at most (4th root of the distance x 0.03 + 0.3) a tick.
	QuestBird bird;
	bird.visit(hero, 2.0f, 0.0, clear, random);
	CHECK(bird.flying() && bird.phase() == 0);
	ei::Vec3 step;
	float dt = 0.0f;
	const ei::Vec3 p0 = bird.position();
	CHECK(bird.update(1.0, hero, 2.0f, ground, clear, random, step, dt) && near(dt, 1.0f));
	const float d0 = std::sqrt((p0.x - hero.x) * (p0.x - hero.x) + (p0.y - hero.y) * (p0.y - hero.y) + (p0.z - hero.z) * (p0.z - hero.z));
	CHECK(near(std::sqrt(step.x * step.x + step.y * step.y + step.z * step.z), std::sqrt(std::sqrt(d0)) * 0.03f + 0.3f, 1e-3f));
	// A long frame advances at most 5 ticks.
	CHECK(bird.update(40.0, hero, 2.0f, ground, clear, random, step, dt) && near(dt, 5.0f));
	double t = 40.0;
	while (bird.phase() == 0 && t < 400.0) bird.update(t += 1.0, hero, 2.0f, ground, clear, random, step, dt);
	// Phase 1 within 5 m of the hero; it circles 1.5 m out, 3.2 m up.
	CHECK(bird.phase() == 1 && t < 200.0);
	for (int i = 0; i < 60; ++i) bird.update(t += 1.0, hero, 2.0f, ground, clear, random, step, dt);
	const ei::Vec3 c = bird.position();
	CHECK(std::hypot(c.x - hero.x, c.y - hero.y) < 3.0f && near(c.z, 5.2f, 0.5f));
	// After 100 ticks it leaves 50 m along the tangent and 30 m up.
	while (bird.phase() == 1 && t < 600.0) bird.update(t += 1.0, hero, 2.0f, ground, clear, random, step, dt);
	CHECK(bird.phase() == 2 && near(bird.exit().z, bird.position().z + 30.0f, 1.0f));
	CHECK(near(std::hypot(bird.exit().x - hero.x, bird.exit().y - hero.y), 50.0f, 3.0f));
	while (bird.flying() && t < 1000.0) bird.update(t += 1.0, hero, 2.0f, ground, clear, random, step, dt);
	CHECK(!bird.flying() && t < 1000.0 && !bird.update(t + 1.0, hero, 2.0f, ground, clear, random, step, dt));

	// A blocked exit rises 0.5 m a try; phase 0 times out after 200 ticks and leaves.
	QuestBird late;
	late.visit({0.0f, 0.0f, 0.0f}, 0.0f, 0.0, clear, [] { return 0.0f; });
	const ei::Vec3 far{1000.0f, 0.0f, 0.0f};
	double u = 0.0;
	while (late.phase() == 0 && u < 300.0) late.update(u += 5.0, far, 0.0f, ground, clear, random, step, dt);
	CHECK(late.phase() == 2 && u > 200.0 && u <= 205.0);
	// The target stays 0.5 m over the ground.
	QuestBird low;
	low.visit(hero, 2.0f, 0.0, clear, [] { return 0.0f; });
	const QuestBird::GroundAt hill = [](float, float) { return 50.0f; };
	low.update(5.0, hero, 2.0f, hill, clear, random, step, dt);
	CHECK(step.z > 0.0f);
	low.stop();
	CHECK(!low.flying());
}

