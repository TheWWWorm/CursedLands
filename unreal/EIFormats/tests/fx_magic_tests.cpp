// The spell particle emitters (ei::fx, FxTypes 0x2006..0x202e) against the
// remake's game/fx/fx_types.gd create / sp_* / up_* / ct_* scripts and
// FxEmitter._spawn_particles. Expected values are derived by hand from the
// GDScript; motion checks recompute one tick of the remake's rule from the
// particle's previous state.
#include "../EIFormats.h"
#include "ei_test.h"

#include <algorithm>
#include <cmath>

namespace {
namespace fx = ei::fx;
using ei::Vec3;

constexpr float Deg = 0.017453292f;

// ParticleFx.spawn on a unit: create, scale to the size, place, attach.
fx::Emitter held(int type, float size, const Vec3& at, float centre = 1.0f, float radius = 0.9f, float height = 2.0f) {
	fx::Emitter e;
	CHECK(fx::create(e, type, 0x51ed));
	fx::scale(e, size / e.k128);
	e.wp = at;
	fx::attach(e, true);
	e.carrierCentre = centre;
	e.carrierRadius = radius;
	e.carrierHeight = height;
	return e;
}

fx::Emitter placed(int type, float size, const Vec3& at) {
	fx::Emitter e;
	CHECK(fx::create(e, type, 0x51ed));
	fx::scale(e, size / e.k128);
	e.wp = at;
	e.ofs = at;
	return e;
}

int alphaOf(const fx::Particle& p) { return int(p.color >> 24); }
float dist(const Vec3& a, const Vec3& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }
float len(const Vec3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
bool same(const Vec3& a, const Vec3& b, float eps = 1e-4f) { return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps); }
Vec3 add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

// Updates at a carrier point (or none) until the emitter finishes; the
// number of the update that returned false (0: still alive after cap).
int finish(fx::Emitter& e, const Vec3* carrier, int cap) {
	for (int t = 1; t <= cap; ++t)
		if (!fx::update(e, carrier)) return t;
	return 0;
}
int finishAt(fx::Emitter& e, const Vec3& at, int cap) {
	for (int t = 1; t <= cap; ++t)
		if (!fx::update(e, at)) return t;
	return 0;
}
}  // namespace

EI_TEST_CASE(testFxMagicCreate, "fx magic create") {
	struct Row { int type; const char* texture; bool additive; uint32_t flags; };
	const Row rows[] = {
		{0x2006, "healing", true, 3}, {0x2009, "fireworks", true, 1}, {0x200b, "firesmoke", false, 3},
		{0x2014, "link", false, 1}, {0x2015, "protectiona", true, 3}, {0x2016, "protectione", true, 3},
		{0x2017, "protectionf", true, 3}, {0x201a, "antimagic", true, 3}, {0x2018, "clayring", true, 1},
		{0x2019, "teleport", false, 1}, {0x2027, "firesmoke", false, 0x13}, {0x2028, "casting8", false, 0x13},
		{0x2029, "casting7", false, 0x13}, {0x202a, "casting4", true, 0x13}, {0x202b, "casting2", false, 3},
		{0x202c, "casting3", false, 3}, {0x202d, "casting6", false, 3}, {0x202e, "casting1", false, 3},
	};
	for (const Row& r : rows) {
		fx::Emitter e;
		CHECK(fx::create(e, r.type, 9));
		CHECK(e.texture == r.texture && e.additive == r.additive && e.flags == r.flags);
	}
	fx::Emitter e;
	CHECK(fx::create(e, 0x202a, 9) && e.bone == 2 && e.d0 == 6 && e.ec == 5 && e.e4 == 1);
	CHECK(fx::create(e, 0x2027, 9) && e.bone == 0 && e.d0 == 20 && e.e4 == 5);
	CHECK(fx::create(e, 0x202c, 9) && e.ec == 1 && e.d8 == 600 && near(e.vmax.x, 0.04f));
	CHECK(fx::create(e, 0x2014, 9) && near(e.v130.x, -10.0f) && e.ec == 45 && e.dc == 15 && e.cc == 80);
	CHECK(fx::create(e, 0x2018, 9) && e.cp.size() == 10 && e.cp[3].d == 14 && near(e.cp[3].v6.x, std::sin(3 * 0.62832f)));
	CHECK(fx::create(e, 0x201a, 9) && e.ec == 4 && e.cc == 90);
	// Types the remake does not make (FxTypes.create: null): vulcan smoke, the cylinders, the curse stars.
	CHECK(!fx::create(e, 0x2005, 9) && !fx::create(e, 0x203f, 9) && !fx::create(e, 0x204f, 9));
}

EI_TEST_CASE(testFxMagicHealing, "fx magic healing") {
	const Vec3 at{5.0f, 6.0f, 0.0f};
	// Without its unit nothing spawns and the emitter is done at once.
	fx::Emitter orphan = placed(0x2006, 1.0f, at);
	CHECK(!fx::update(orphan, at) && orphan.parts.empty());

	// Size 1: s 0.5, round(0.5 x 6 + 2) = 5 streams; radius 0.9 above a 1 m centre.
	fx::Emitter e = held(0x2006, 1.0f, at);
	CHECK(fx::update(e, &at));
	CHECK(e.cp.size() == 5 && e.d0 == 15);
	CHECK(near(e.a110, 0.055f) && near(e.m114, 0.010416667f, 1e-6f));
	// d0 was 0x7fffffff for this tick's spawn: it fills to the d8 cap.
	CHECK(e.parts.size() == 500);
	bool heads = true, streams = true;
	for (int i = 0; i < 5; ++i) {
		const fx::Control& c = e.cp[size_t(i)];
		const fx::Particle& p = e.parts[size_t(i)];
		heads &= p.tag == i && near(p.size, 0.15f) && p.life == 36 && p.frame == 0 && p.color == fx::White && same(p.pos, add(at, c.v));
		streams &= c.d == 36 && near(c.v3.y, i * 72.0f * Deg) && near(c.v3.x, 0.0f) && c.v.z >= 0.1f - 0.1801f && c.v.z <= 0.1f + 0.1801f
			&& near(c.v3.z, (1.8f - (c.v.z - 0.1f)) * 0.027777778f);
	}
	CHECK(heads && streams);
	bool sparkles = true;
	for (size_t i = 5; i < e.parts.size(); ++i) {
		const fx::Particle& p = e.parts[i];
		sparkles &= p.tag == -1 && p.frame == 8 && p.life == 8 && near(p.size, 0.105f) && p.color == fx::White;
	}
	CHECK(sparkles);
	// Tick 2: each stream turns 10 degrees with radius a110; the head follows and grows.
	CHECK(fx::update(e, &at));
	const fx::Control& c0 = e.cp[0];
	CHECK(c0.d == 35 && near(c0.v3.x, 0.055f) && near(c0.v3.y, 10.0f * Deg));
	CHECK(near(c0.v.x, std::sin(10.0f * Deg) * 0.055f) && near(c0.v.y, std::cos(10.0f * Deg) * 0.055f));
	CHECK(e.parts[0].life == 35 && e.parts[0].frame == 1 && near(e.parts[0].size, 0.15f + 0.010416667f) && same(e.parts[0].pos, add(at, c0.v)));
	CHECK(alphaOf(e.parts[5]) == 225 && e.parts[5].frame == 9);
	// Through tick 19 the radius and head grow 18 times, then shrink.
	for (int t = 3; t <= 19; ++t) fx::update(e, &at);
	CHECK(near(std::hypot(e.cp[0].v.x, e.cp[0].v.y), 18 * 0.055f, 1e-3f) && near(e.parts[0].size, 0.15f + 18 * 0.010416667f, 1e-4f));
	for (int t = 20; t <= 37; ++t) CHECK(fx::update(e, &at));
	// Tick 37: the streams end (no more spawns), the heads turn into fading sparkles.
	CHECK((e.flags & fx::Emit) == 0 && e.parts[0].tag == 0x10000 && e.parts[0].life == 8 && alphaOf(e.parts[0]) == 255);
	CHECK(fx::update(e, &at) && alphaOf(e.parts[0]) == 225);
	// The last sparkles die at tick 44, the heads at 45; the emitter is done at 46.
	CHECK(finish(e, &at, 30) == 46 - 38);
}

EI_TEST_CASE(testFxMagicFireworks, "fx magic fireworks") {
	const Vec3 at{1.0f, 2.0f, 3.0f};
	fx::Emitter e = placed(0x2009, 1.0f, at);
	CHECK(fx::update(e, at));
	// Every rocket starts its burst on the first tick (counter 0 - 1 < 1).
	bool bursts = true;
	for (const fx::Control& c : e.cp)
		bursts &= c.d >= 1 && c.d <= 7 && c.v.x >= 0.0f && c.v.x <= 6.2832f && c.v.y >= 0.0f && c.v.y <= 10.0f * Deg + 1e-5f
			&& c.v.z >= 0.4f && c.v.z <= 1.0f;
	CHECK(bursts);
	// The first particle is the base (frame 15, size 0), the others rocket trails.
	const fx::Particle base = e.parts[0];
	CHECK(base.tag == 1 && base.frame == 15 && near(base.size, 0.0f) && same(base.pos, at));
	int rockets = 0;
	bool rocketOk = true;
	for (size_t i = 1; i < e.parts.size(); ++i) {
		const fx::Particle& p = e.parts[i];
		if (p.life != 0x7fffffff) continue;
		++rockets;
		const float speed = len(p.aux);
		rocketOk &= p.tag == 0 && p.frame < 12 && near(p.vel.x, 0.2f) && near(p.size, 0.0f) && std::fabs(p.pos.x - at.x) <= 0.1f
			&& std::fabs(p.pos.z - at.z) <= 0.02f && speed >= 0.3f * 0.3f - 1e-4f && speed <= 1.1f * 0.3f + 1e-4f;
	}
	CHECK(rockets >= 2 && rocketOk);
	const std::vector<fx::Particle> before = e.parts;
	CHECK(fx::update(e, at));
	CHECK(e.parts[0].size >= 0.03f && e.parts[0].size <= 0.3f);
	bool motion = true;
	for (size_t i = 1; i < before.size(); ++i) {
		const fx::Particle &q = before[i], &p = e.parts[i];
		if (q.life != 0x7fffffff) {
			motion &= p.dead;  // a spark lives one tick
			continue;
		}
		motion &= same(p.pos, add(q.pos, q.aux)) && near(p.size, 0.18f) && near(p.vel.x, 0.18f) && alphaOf(p) == 246
			&& near(p.aux.z, q.aux.z - 0.018f) && p.frame == (((q.frame + 1) & 3) | (q.frame & ~3));
	}
	CHECK(motion);
	// It bursts until told to stop; then the base goes at once and the
	// rockets fade by 9 a tick (gone after 29 updates), so it ends within 30.
	for (int t = 0; t < 60; ++t) CHECK(fx::update(e, at));
	fx::stop(e);
	CHECK(fx::update(e, at) && e.parts[0].dead);
	const int end = finishAt(e, at, 40);
	CHECK(end >= 1 && end <= 29);
}

EI_TEST_CASE(testFxMagicCasting, "fx magic casting") {
	const Vec3 at{-3.0f, 4.0f, 2.0f};
	fx::Emitter e = held(0x200b, 1.0f, at);
	CHECK(fx::update(e, &at));
	CHECK(e.cp.size() == 3 && e.d0 == 27 && e.parts.size() == 500 && near(e.a110, 0.055f) && near(e.m114, 0.0f));
	bool heads = true;
	for (int i = 0; i < 3; ++i) {
		const fx::Particle& p = e.parts[size_t(i)];
		heads &= p.tag == i && near(p.size, 0.0015f) && p.life == 36 && e.cp[size_t(i)].d == 45 && near(e.cp[size_t(i)].v3.y, i * 120.0f * Deg);
	}
	CHECK(heads);
	CHECK(e.parts[3].tag == -1 && e.parts[3].frame == 1 && e.parts[3].life == 7 && near(e.parts[3].size, 0.1f));
	CHECK(fx::update(e, &at));
	CHECK(near(e.cp[0].v3.x, 0.055f) && same(e.parts[0].pos, add(at, e.cp[0].v)) && near(e.parts[0].size, 0.0015f));
	CHECK(e.parts[3].frame == 2);
	for (int t = 3; t <= 37; ++t) CHECK(fx::update(e, &at));
	// Tick 37: control 0 at 9, still spirals; the heads fade from here.
	CHECK(e.d0 == 27 && e.cp[0].d == 9 && e.parts[0].tag == 0x10000 && e.parts[0].life == 8);
	CHECK(fx::update(e, &at));
	// Tick 38: the ring burst (d0 72) at the settling radius.
	const fx::Control& c0 = e.cp[0];
	CHECK(e.d0 == 0x48 && near(e.parts[0].size, 0.0015f * 0.7692308f, 1e-6f) && alphaOf(e.parts[0]) == 224);
	const fx::Particle& ring = e.parts.back();
	const float rad = c0.v3.x, lo = (rad - e.a110 * 20.0f) * 0.5f + rad;
	const float r = std::hypot(ring.pos.x - at.x - c0.v.x, ring.pos.y - at.y - c0.v.y);
	CHECK(ring.frame == 1 && ring.life >= 6 && ring.life <= 9 && near(ring.pos.z, at.z + c0.v.z) && r >= std::min(lo, rad) - 1e-4f && r <= std::max(lo, rad) + 1e-4f);
	// Emission ends at tick 46; the last ring particles (life 2..5) by 50.
	const int end = finish(e, &at, 30);
	CHECK(end + 38 >= 48 && end + 38 <= 51);
}

EI_TEST_CASE(testFxMagicLink, "fx magic link") {
	const Vec3 a{2.0f, 3.0f, 1.0f};
	fx::Emitter e = placed(0x2014, 1.0f, a);
	e.v130 = {4.0f, 0.0f, 0.0f};
	CHECK(fx::update(e, a));
	CHECK(e.cp.size() == 4 && near(e.cp[0].v6.x, 4.0f) && near(e.cp[0].v6.y, 0.25f) && e.cp[0].d == 255);
	// The beam's frame: along v130, (v.y, -v.x, 0) and their cross product.
	CHECK(same(e.cp[1].v6, {1, 0, 0}) && same(e.cp[2].v6, {0, -1, 0}) && same(e.cp[3].v6, {0, 0, 1}));
	CHECK(!e.parts.empty());
	bool spawn = true;
	for (const fx::Particle& p : e.parts)
		spawn &= p.color == 0xffffffu && same(p.pos, a) && near(p.size, p.aux.z) && p.aux.z >= 0.1f && p.aux.z <= 0.125f
			&& p.aux.y >= 0.1f && p.aux.y <= 0.25f && p.frame <= 15 && std::fabs(p.vel.x) <= 0.2f && std::fabs(p.vel.z) <= 0.2f
			&& near(p.ext.x * p.ext.x + p.ext.y * p.ext.y, 1.0f);
	CHECK(spawn);
	const std::vector<fx::Particle> before = e.parts;
	CHECK(fx::update(e, a));
	bool motion = true;
	for (size_t i = 0; i < before.size(); ++i) {
		const fx::Particle &q = before[i], &p = e.parts[i];
		const float t = q.aux.y * 0.25f;
		const float sp = q.vel.x * q.ext.y + q.vel.y * q.ext.x, nx = q.ext.x * q.vel.x - q.vel.y * q.ext.y;
		const float arc = 0.9f * 4.0f * (0.25f - (t - 0.5f) * (t - 0.5f));
		const Vec3 want{a.x + 4.0f * t + q.vel.z, a.y - nx, a.z + sp + arc};
		motion &= same(p.pos, want) && near(p.aux.x, q.aux.y) && p.frame == (q.frame + 1) % 15
			&& alphaOf(p) == std::min(255, int(std::lround(std::min(t, 1.0f - t) * 1020.0f)));
	}
	CHECK(motion);
	// Stopped: the alpha cap falls 16 a tick; the particles finish the 4 m beam (at least 0.1 m a tick).
	fx::stop(e);
	CHECK(fx::update(e, a) && e.cp[0].d == 239);
	const int end = finishAt(e, a, 60);
	CHECK(end >= 1 && end <= 41 && e.cp[0].d == 0);
}

EI_TEST_CASE(testFxMagicSpheres, "fx magic spheres") {
	const Vec3 at{3.0f, 4.0f, 0.0f};
	// 0x2017: the centre 1 m up, radius 0.5 x 1.2; one particle on the first tick.
	fx::Emitter e = held(0x2017, 1.0f, at, 1.0f, 0.5f);
	CHECK(fx::update(e, &at));
	CHECK(e.parts.size() == 1 && e.cp.size() == 2 && e.d0 == 6 && near(e.cp[0].v6.x, 0.6f) && near(e.cp[0].v.z, 1.0f));
	const fx::Particle q = e.parts[0];
	const bool kOk = (q.aux.x >= 0.7f && q.aux.x <= 1.3f) || (q.aux.x >= 1.5f && q.aux.x <= 2.5f);
	CHECK(kOk && q.life == 15 && q.frame < 11 && near(len(q.vel), 0.39f) && same(q.pos, add(add(at, {0, 0, 1}), q.vel))
		&& near(q.size, 0.01f * q.aux.x * 0.6f * 2.0f));
	// Tick 2: it turns 0.01 rad about z, T_SPHERE[14] = 0.02.
	CHECK(fx::update(e, &at));
	const fx::Particle& p = e.parts[0];
	CHECK(near(p.vel.x, std::cos(0.01f) * q.vel.x - std::sin(0.01f) * q.vel.y) && near(p.vel.y, q.vel.x * std::sin(0.01f) + std::cos(0.01f) * q.vel.y)
		&& near(p.vel.z, q.vel.z) && near(p.size, 0.02f * q.aux.x * 1.2f) && p.frame == (q.frame + 1) % 15 && p.life == 14);
	CHECK(e.parts.size() >= 2 && e.parts.size() <= 8);
	// The carrier moves 0.5 m in x: the base records the motion, the next
	// tick squashes the trailing half of the sphere (k = -v.dir / |v|, x 0.5).
	const Vec3 moved{3.5f, 4.0f, 0.0f};
	CHECK(fx::update(e, &moved));
	CHECK(near(e.cp[1].v.x, 0.5f) && near(e.cp[0].v6.z, 0.5f));
	CHECK(fx::update(e, &moved));
	bool squash = true;
	int trailing = 0;
	for (const fx::Particle& s : e.parts) {
		if (s.dead || s.life == 15) continue;  // spawned this tick (motion 0.35)
		const Vec3 off{s.pos.x - moved.x, s.pos.y - moved.y, s.pos.z - moved.z - 1.0f};
		const float k = std::clamp(-s.vel.x / len(s.vel), 0.0f, 1.0f);
		trailing += s.vel.x < 0.0f;
		squash &= near(off.x, s.vel.x - s.vel.x * k * 0.5f) && near(off.y, s.vel.y) && near(off.z, s.vel.z);
	}
	CHECK(squash && trailing > 0);
	// It lasts until stopped; the last particles (life 15) then go in 15 ticks.
	for (int t = 0; t < 40; ++t) CHECK(fx::update(e, &at));
	fx::stop(e);
	CHECK(finish(e, &at, 30) == 16);

	// 0x201a: d0 24, life 4, T_ANTIMAGIC sizes; 0x2015 x1.6, 0x2016 x1.
	fx::Emitter am = held(0x201a, 1.0f, at, 1.0f, 0.5f);
	CHECK(fx::update(am, &at) && am.d0 == 24 && am.parts[0].life == 4 && near(am.parts[0].size, 0.015f * am.parts[0].aux.x * 0.6f));
	const float k0 = am.parts[0].aux.x;
	CHECK(fx::update(am, &at) && near(am.parts[0].size, 0.03f * k0 * 0.6f));
	CHECK(am.parts.size() > 10);
	fx::stop(am);
	CHECK(finish(am, &at, 30) == 5);
	fx::Emitter acid = held(0x2015, 1.0f, at, 1.0f, 0.5f), electric = held(0x2016, 1.0f, at, 1.0f, 0.5f);
	CHECK(fx::update(acid, &at) && near(acid.parts[0].size, 0.01f * acid.parts[0].aux.x * 0.6f * 1.6f));
	CHECK(fx::update(electric, &at) && near(electric.parts[0].size, 0.01f * electric.parts[0].aux.x * 0.6f));
	// Without its unit nothing spawns.
	fx::Emitter none = placed(0x2016, 1.0f, at);
	CHECK(!fx::update(none, at) && none.parts.empty());
}

EI_TEST_CASE(testFxMagicClayRing, "fx magic clay ring") {
	const Vec3 at{10.0f, 20.0f, 0.0f};
	fx::Emitter e = placed(0x2018, 3.0f, at);
	e.ground = [](float x, float) { return 0.1f * x; };
	CHECK(fx::update(e, at));
	// Tick 1: the points start at the centre, 1 m above the ground there.
	bool start = true;
	for (const fx::Control& c : e.cp) start &= c.d == 13 && same(c.v, {10.0f, 20.0f, 2.0f}) && same(c.v3, c.v);
	CHECK(start && e.parts.size() == 80);
	bool heads = true, sparks = true;
	for (size_t i = 0; i < e.parts.size(); ++i) {
		const fx::Particle& p = e.parts[i];
		if (i < 10) heads &= p.tag == int(i) && p.frame == 0 && near(p.size, 0.2f) && alphaOf(p) == 0 && same(p.pos, {});
		else sparks &= p.tag == -1 && p.frame == 1 && p.life == 5 && near(p.size, 0.1f) && same(p.pos, {10.0f, 20.0f, 2.0f})
			&& std::fabs(p.ext.x) <= 0.1f && std::fabs(p.ext.y) <= 0.1f;
	}
	CHECK(heads && sparks);
	// Tick 2: radius 3 x T_CLAY_IN[1]; the heads follow their points.
	CHECK(fx::update(e, at));
	bool ring = true;
	for (const fx::Control& c : e.cp) ring &= near(std::hypot(c.v.x - at.x, c.v.y - at.y), 3.0f * 0.025f) && near(c.v.z, 0.1f * c.v.x + 1.0f);
	CHECK(ring && same(e.parts[0].pos, e.cp[0].v) && e.parts[0].life == 2);
	const fx::Particle spark = e.parts[10];
	CHECK(fx::update(e, at));  // tick 3: T_CLAY_A[11] = 32
	CHECK(alphaOf(e.parts[0]) == 32);
	CHECK(same(e.parts[10].pos, add(spark.vel, {spark.ext.x * 0.9f, spark.ext.y * 0.9f, spark.ext.z * 0.9f})) && near(e.parts[10].size, spark.size * 0.9f));
	for (int t = 4; t <= 13; ++t) CHECK(fx::update(e, at));
	ring = true;
	for (const fx::Control& c : e.cp) ring &= near(std::hypot(c.v.x - at.x, c.v.y - at.y), 3.0f, 1e-3f);
	CHECK(ring && alphaOf(e.parts[0]) == 128);
	CHECK(fx::update(e, at) && fx::update(e, at) && (e.flags & fx::Emit) == 0);
	// The heads keep life 2 each tick, so (as in the remake) the ring stays at
	// alpha 0 until its owner drops it (ParticleFx ONE_SHOT: 60 ticks).
	for (int t = 0; t < 100; ++t) CHECK(fx::update(e, at));
	bool idle = e.parts.size() == 10;
	for (const fx::Particle& p : e.parts) idle &= p.tag >= 0 && alphaOf(p) == 0;
	CHECK(idle);
	// The closing ring (size < 0) starts at radius 3 and shrinks.
	fx::Emitter closing = placed(0x2018, -3.0f, at);
	CHECK(fx::update(closing, at) && near(std::hypot(closing.cp[0].v.x - at.x, closing.cp[0].v.y - at.y), 3.0f));
	for (int t = 2; t <= 13; ++t) fx::update(closing, at);
	CHECK(near(std::hypot(closing.cp[0].v.x - at.x, closing.cp[0].v.y - at.y), 3.0f * 0.025f));
}

EI_TEST_CASE(testFxMagicTeleport, "fx magic teleport") {
	const Vec3 at{0.0f, 0.0f, 5.0f};
	fx::Emitter e = placed(0x2019, 1.0f, at);
	CHECK(fx::update(e, at));
	CHECK(e.parts.size() == 20 && e.cp[0].d == 1);
	bool spawn = true;
	for (const fx::Particle& p : e.parts) {
		const float f = 2.0f - p.ext.x / 0.2f;
		spawn &= p.life == 14 && near(p.size, 0.0f) && p.color == fx::White && p.tag == 0 && near(p.vel.x, 1.2f) && f >= -1e-4f && f <= 1.0001f
			&& near(std::hypot(p.pos.x, p.pos.y), f, 1e-3f) && near(p.vel.z, ((1.0f - f) + 3.0f) * 0.15f, 1e-4f)
			&& p.pos.z - p.vel.z >= at.z - 0.4f - 1e-4f && p.pos.z - p.vel.z <= at.z - 0.2f + 1e-4f;
	}
	CHECK(spawn);
	const std::vector<fx::Particle> before = e.parts;
	CHECK(fx::update(e, at));
	bool rise = true;
	for (size_t i = 0; i < before.size(); ++i) {
		const fx::Particle &q = before[i], &p = e.parts[i];
		const int frame = q.frame + 1 == 4 ? 0 : q.frame + 1 == 16 ? 4 : q.frame + 1;
		rise &= near(p.pos.z, q.pos.z + 0.2f * q.vel.z) && near(p.vel.z, 1.2f * q.vel.z) && near(p.size, q.ext.x) && alphaOf(p) == 255 && p.frame == frame;
	}
	CHECK(rise);
	// 35 ticks of emission; the last (life 14) die at tick 49, done at 50.
	CHECK(finishAt(e, at, 80) == 50 - 2);
	// The arrival column (size -1) fades in by 19 a tick and sinks.
	fx::Emitter in = placed(0x2019, -1.0f, at);
	CHECK(fx::update(in, at) && in.parts[0].color == 0xffffffu && in.parts[0].tag == 19 && near(in.parts[0].vel.x, 0.8333333f));
	const fx::Particle q = in.parts[0];
	CHECK(fx::update(in, at) && alphaOf(in.parts[0]) == 19 && in.parts[0].pos.z < q.pos.z && near(in.parts[0].pos.z, q.pos.z - (1.0f - 0.8333333f) * q.vel.z));
}

EI_TEST_CASE(testFxMagicSchoolCasting, "fx magic school casting") {
	const Vec3 at{7.0f, 8.0f, 1.5f};
	// 0x2028: radius h x 3 x 0.8, particles 0.6 of it out, falling in.
	fx::Emitter e = held(0x2028, 1.0f, at, 1.0f, 0.9f, 2.0f);
	CHECK(fx::update(e, &at));
	const fx::Control& c0 = e.cp[0];
	CHECK(e.cp.size() == 6 && c0.c == 255 && c0.d == 6 && near(c0.v6.x, 4.8f) && near(c0.v6.y, 0.08f) && near(c0.v3.x, 1.07f) && near(c0.v.x, 1.0f));
	bool attract = true;
	for (size_t i = 1; i < e.cp.size(); ++i) attract &= e.cp[i].v.x == 0.0f && len(e.cp[i].v6) < 10.0f && len(e.cp[i].v9) < 0.1f;
	CHECK(attract && e.parts.size() == 20);
	bool spawn = true;
	for (const fx::Particle& p : e.parts)
		spawn &= p.color == 0xffffffu && p.frame == 14 && p.life == 13 && p.tag == 0 && near(len(p.vel), 1.0f) && near(dist(p.pos, at), 2.88f)
			&& near(p.ext.x, 2.88f) && near(p.ext.y, 2.88f * 0.07692308f) && p.size >= 0.6f * 0.08f * 2.88f - 1e-5f && p.size <= 1.4f * 0.08f * 2.88f;
	CHECK(spawn);
	const fx::Control a1 = e.cp[1];
	const fx::Particle q = e.parts[0];
	CHECK(fx::update(e, &at));
	const fx::Particle& p = e.parts[0];
	// T_CAST_A[12] = 32; one step in; x 1.07.
	CHECK(p.life == 12 && alphaOf(p) == 32 && p.frame == 13 && near(p.ext.x, 2.88f - 2.88f * 0.07692308f)
		&& same(p.pos, add(at, {q.vel.x * p.ext.x, q.vel.y * p.ext.x, q.vel.z * p.ext.x})) && near(p.size, q.size * 1.07f));
	CHECK(same(e.cp[1].v6, add(a1.v6, a1.v9)));
	// Until stopped; then the control alpha fades over 6 ticks (208, 160 ... 0).
	for (int t = 0; t < 30; ++t) CHECK(fx::update(e, &at));
	fx::stop(e);
	CHECK(fx::update(e, &at) && e.cp[0].c == 208);
	bool capped = true;
	for (const fx::Particle& s : e.parts) capped &= s.dead || alphaOf(s) <= 208;
	CHECK(capped && finish(e, &at, 20) == 6);

	// 0x2027: frame 14 holds while life % 4 == 0 (12 at tick 2).
	fx::Emitter fire = held(0x2027, 1.0f, at);
	CHECK(fx::update(fire, &at) && fx::update(fire, &at) && fire.parts[0].frame == 14);
	// 0x202a: radius h x 2 x 0.8, a centre glow first.
	fx::Emitter div = held(0x202a, 1.0f, at, 1.0f, 0.9f, 2.0f);
	CHECK(fx::update(div, &at));
	CHECK(div.parts.size() == 6 && div.parts[0].tag == 1 && div.parts[0].color == 0xffffffu && same(div.parts[0].pos, at) && near(div.cp[0].v6.x, 3.2f)
		&& near(div.parts[1].ext.y, 3.2f * 0.6f * 0.03846154f) && near(div.cp[0].v3.x, 1.05f));
	CHECK(fx::update(div, &at));
	CHECK(alphaOf(div.parts[0]) == 255 && same(div.parts[0].pos, at) && div.parts[0].size >= 0.85f * 3.2f * 0.3f - 1e-4f && div.parts[0].size <= 1.15f * 3.2f * 0.3f
		&& alphaOf(div.parts[1]) == 32);  // T_CAST_DIV[12]
	// Losing the unit fades it the same way.
	CHECK(finish(div, nullptr, 20) == 7);
}

EI_TEST_CASE(testFxMagicOrbit, "fx magic orbit") {
	const Vec3 at{-1.0f, -2.0f, 0.5f};
	// 0x202b: two orbiters 0.3 m out, 0.8 m up (h 2), half a turn apart.
	fx::Emitter e = held(0x202b, 1.0f, at, 1.0f, 0.6f, 2.0f);
	CHECK(fx::update(e, &at));
	CHECK(e.cp.size() == 2 && e.parts.size() == 10);
	CHECK(e.parts[0].tag == -1 && e.parts[1].tag == -2 && e.parts[0].life == 6 && near(e.parts[0].size, 0.0f));
	CHECK(same(e.cp[0].v, add(at, {0.3f, 0.0f, 0.8f})) && same(e.cp[1].v, add(at, {-0.3f, 0.0f, 0.8f})) && same(e.parts[0].pos, e.cp[0].v));
	CHECK(near(e.cp[0].v3.x, std::cos(0.3f)) && near(e.cp[0].v3.z, 2.0f));
	bool trails = true;
	for (size_t i = 2; i < e.parts.size(); ++i) {
		const fx::Particle& p = e.parts[i];
		trails &= (p.tag == 0 || p.tag == 1) && p.frame == 12 && p.life == 28 && p.ext.z >= 0.85f * 0.06f - 1e-5f && p.ext.z <= 1.25f * 0.06f
			&& p.size >= 0.6f * 0.2f - 1e-5f && p.size <= 1.4f * 0.2f && dist(p.pos, e.cp[size_t(p.tag)].v9) <= 0.07f;
	}
	CHECK(trails);
	const fx::Particle t0 = e.parts[2];
	CHECK(fx::update(e, &at));
	// The orbiters turn 0.3 rad clockwise; a trail moves to its point and rises.
	CHECK(same(e.cp[0].v, add(at, {0.3f * std::cos(0.3f), -0.3f * std::sin(0.3f), 0.8f})) && same(e.cp[0].v9, add(at, {0.3f, 0.0f, 0.8f})));
	CHECK(same(e.parts[0].pos, e.cp[0].v) && e.parts[0].size >= 0.32f - 1e-5f && e.parts[0].size <= 0.48f && e.parts[0].color == fx::White);
	const fx::Particle& t1 = e.parts[2];
	CHECK(same(t1.pos, t0.vel) && t1.life == 27 && t1.frame == 13 && near(t1.size, t0.size * 0.97f) && near(t1.vel.z, t0.vel.z + t0.ext.z)
		&& near(t1.ext.z, t0.ext.z * 1.03f) && t1.color == fx::White);
	// Until stopped; the orbiters fade over 8 updates, the last trails die at 28.
	for (int t = 0; t < 40; ++t) CHECK(fx::update(e, &at));
	fx::stop(e);
	CHECK(fx::update(e, &at) && alphaOf(e.parts[0]) == 255 && e.parts[0].life == 5);
	CHECK(fx::update(e, &at) && alphaOf(e.parts[0]) == 208);
	CHECK(finish(e, &at, 40) == 29 - 2);
	// 0x202c: one orbiter 3.2 m up turning 0.5 rad the other way; trails sink.
	fx::Emitter dom = held(0x202c, 1.0f, at, 1.0f, 0.6f, 2.0f);
	CHECK(fx::update(dom, &at) && dom.cp.size() == 1 && same(dom.cp[0].v, add(at, {0.3f, 0.0f, 3.2f})) && near(dom.cp[0].v3.y, std::sin(0.5f))
		&& near(dom.cp[0].v3.z, -2.0f) && dom.parts[1].ext.z < 0.0f);
}
