// The missile, blast, cloud and status particle emitters (ei::fx, FxTypes
// 0x2000..0x2052 beyond fx_magic_tests.cpp) against the remake's
// game/fx/fx_types.gd create / sp_* / up_* / ct_* scripts and
// FxEmitter.update_pre / _spawn_particles. Expected values are derived by
// hand from the GDScript; motion checks recompute one tick of the remake's
// rule from the particle's previous state.
#include "../EIFormats.h"
#include "ei_test.h"

#include <algorithm>
#include <cmath>

namespace {
namespace fx = ei::fx;
using ei::Vec3;

// ParticleFx.spawn on a unit: create, scale to the size, place, attach.
fx::Emitter held(int type, float size, const Vec3& at, float centre = 1.0f, float radius = 0.9f, float height = 2.0f) {
	fx::Emitter e;
	CHECK(fx::create(e, type, 0x7a31));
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
	CHECK(fx::create(e, type, 0x7a31));
	fx::scale(e, size / e.k128);
	e.wp = at;
	e.ofs = at;
	return e;
}

int alphaOf(const fx::Particle& p) { return int(p.color >> 24); }
float len(const Vec3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
bool same(const Vec3& a, const Vec3& b, float eps = 1e-4f) { return near(a.x, b.x, eps) && near(a.y, b.y, eps) && near(a.z, b.z, eps); }
Vec3 add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 mul(const Vec3& a, float k) { return {a.x * k, a.y * k, a.z * k}; }
int alive(const fx::Emitter& e) {
	return int(std::count_if(e.parts.begin(), e.parts.end(), [](const fx::Particle& p) { return !p.dead; }));
}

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

EI_TEST_CASE(testFxMagic2Create, "fx magic2 create") {
	struct Row { int type; const char* texture; bool additive; uint32_t flags; };
	const Row rows[] = {
		{0x2000, "firesmoke", false, 1}, {0x2002, "explosion", false, 1}, {0x2007, "poisoncloud", false, 1},
		{0x2008, "poisoncloud", false, 1}, {0x200a, "tornado", false, 1}, {0x200c, "acidray", false, 1},
		{0x200e, "changehero", false, 1}, {0x2052, "changehero", false, 1}, {0x2011, "firearrowsmoke", false, 1},
		{0x204e, "rikarrowsmoke", false, 1}, {0x2012, "acidray", false, 1}, {0x2013, "stench", false, 3},
		{0x201b, "stun", false, 3}, {0x2026, "stun", false, 3}, {0x2030, "tendrilight", true, 1},
		{0x2038, "zoneexit", false, 0x21}, {0x203d, "casting6", false, 1}, {0x203e, "teleport", true, 1},
		{0x2041, "firearrowsmoke", false, 0x13}, {0x2042, "acidray", false, 0x13}, {0x2043, "casting6", true, 0x13},
		{0x2044, "stun", true, 0x13}, {0x204c, "stun", true, 0x13}, {0x2048, "stun", true, 0x13},
		{0x2049, "link", true, 0x13}, {0x204a, "visionfog", true, 3}, {0x204b, "visionfog", true, 3}, {0x204d, "stun", true, 0x13},
		{0x2051, "zoneexit", false, 0x13},
	};
	for (const Row& r : rows) {
		fx::Emitter e;
		CHECK(fx::create(e, r.type, 9));
		CHECK(e.texture == r.texture && e.additive == r.additive && e.flags == r.flags);
	}
	fx::Emitter e;
	CHECK(fx::create(e, 0x2000, 9) && e.ec == 15 && e.dc == 15 && e.cc == 88 && near(e.d4, 0.09f) && near(e.m114, 0.94f) && near(e.vmin.z, -1.0f));
	CHECK(fx::create(e, 0x2011, 9) && near(e.d4, 0.06f) && near(e.s, 0.3f) && near(e.m114, 1.03f) && e.c12c == 0);
	CHECK(fx::create(e, 0x2007, 9) && e.cc == 50 && e.ec == 0xca4 && e.d8 == 0x7fffffff);
	CHECK(fx::create(e, 0x200c, 9) && e.d0 == 0x80 && e.d8 == 400 && e.cp.size() == 1);
	CHECK(fx::create(e, 0x200e, 9) && e.d8 == 4000 && e.cp.size() == 1 && e.cp[0].c == -1);
	CHECK(fx::create(e, 0x2045, 9) && e.ec == 1 && e.bone == 2 && fx::create(e, 0x204c, 9) && e.ec == 3);
	CHECK(fx::create(e, 0x2049, 9) && e.bone == 1 && fx::create(e, 0x2043, 9) && e.bone == 7);
	CHECK(fx::create(e, 0x204a, 9) && e.ec == 0xff && e.cp.size() == 2 && e.cp[1].d == 1 && e.cp[0].c == -1);
	CHECK(fx::create(e, 0x2051, 9) && e.cp[0].d == 30 && near(e.cp[0].v6.y, 1.0f));
	CHECK(fx::create(e, 0x2038, 9) && near(e.k118, 5.0f) && near(e.k11c, 5.0f) && near(e.k120, 0.0f));
	// The tornado: alpha 0x19 and white for the sun; six controls 2.4 m apart,
	// control 0 [9..0xb] height 12, lean 0.5, radius x 0.99.
	CHECK(fx::create(e, 0x200a, 9) && e.e4 == 0x19ffffff && e.cp.size() == 6 && near(e.cp[5].v.z, 12.0f) && near(e.cp[1].v.z, 2.4f)
		&& same(e.cp[0].v9, {12.0f, 0.5f, 0.99f}) && e.d8 == 800 && near(e.a110, 0.2f));
	// The fire blast's debris: unit directions x 0.8..1.2 x 0.8, [6..8] (0, 0.4, 0.7).
	CHECK(fx::create(e, 0x2002, 9) && e.cp.size() == 15 && e.d0 == 60 && e.d8 == 600);
	bool debris = true;
	for (const fx::Control& c : e.cp)
		debris &= len(c.v3) >= 0.64f - 1e-4f && len(c.v3) <= 0.96f + 1e-4f && same(c.v6, {0.0f, 0.4f, 0.7f}) && c.c == 0
			&& c.v9.x >= 0.0f && c.v9.x <= 5.0f && c.v9.x == std::floor(c.v9.x) && (c.v9.y == 0.0f || c.v9.y == 1.0f);
	CHECK(debris);
}

EI_TEST_CASE(testFxMagic2Fireball, "fx magic2 fireball") {
	const Vec3 at{1.0f, 2.0f, 3.0f};
	fx::Emitter e = placed(0x2000, 1.0f, at);
	// Still: one try, the head (idx 0, size s x 1.2) with no velocity.
	CHECK(fx::update(e, at));
	CHECK(e.parts.size() == 1 && e.parts[0].tag == 1 && near(e.parts[0].size, 0.96f) && e.parts[0].life == 15 && same(e.parts[0].pos, at)
		&& same(e.parts[0].vel, {}) && same(e.sd, {}) && same(e.upv, {}));
	// Moving 0.9 m along x: round(0.9 / 0.09) = 10 tries at 88 %; side (0, -1, 0), up (0, 0, -1).
	Vec3 pos = add(at, {0.9f, 0.0f, 0.0f});
	CHECK(fx::update(e, pos));
	CHECK(same(e.sd, {0.0f, -1.0f, 0.0f}) && same(e.upv, {0.0f, 0.0f, -1.0f}));
	const int spawned = int(e.parts.size()) - 1;
	CHECK(spawned >= 1 && spawned <= 10);
	CHECK(e.parts[1].tag == 1 && same(e.parts[1].pos, pos) && near(e.parts[1].vel.x, 0.0f));
	bool trail = true;
	for (size_t i = 2; i < e.parts.size(); ++i) {
		const fx::Particle& p = e.parts[i];
		const Vec3 base = sub(p.pos, p.vel);
		trail &= p.tag == 0 && near(p.size, 0.4f) && near(p.vel.x, 0.0f) && std::fabs(p.vel.y) <= 0.6f + 1e-5f && std::fabs(p.vel.z) <= 0.6f + 1e-5f
			&& base.x >= at.x - 1e-4f && base.x <= pos.x + 1e-4f && near(base.y, at.y) && near(base.z, at.z);
	}
	CHECK(trail);
	// One tick of up_fireball: x 0.94; the trail slows (x 0.95) where it is,
	// the heads halve once and start drifting.
	const std::vector<fx::Particle> before = e.parts;
	pos = add(pos, {0.9f, 0.0f, 0.0f});
	CHECK(fx::update(e, pos));
	bool motion = true;
	for (size_t i = 0; i < before.size(); ++i) {
		const fx::Particle &q = before[i], &p = e.parts[i];
		const float size = q.tag == 1 ? q.size * 0.94f * 0.5f : q.size * 0.94f;
		const Vec3 want = q.tag == 1 ? add(q.pos, mul(q.vel, 0.95f)) : add(sub(q.pos, q.vel), mul(q.vel, 0.95f));
		motion &= p.tag == 0 && near(p.size, size) && same(p.pos, want) && same(p.vel, mul(q.vel, 0.95f)) && p.frame == q.frame + 1 && p.life == q.life - 1;
	}
	CHECK(motion);
	// It flies until stopped (the impact); the last puffs (life 15) then go.
	for (int t = 0; t < 30; ++t) {
		pos = add(pos, {0.9f, 0.0f, 0.0f});
		CHECK(fx::update(e, pos));
	}
	CHECK(e.parts.size() <= 10 * 15 + 10);
	fx::stop(e);
	CHECK(finishAt(e, pos, 30) == 16);
}

EI_TEST_CASE(testFxMagic2FireBlast, "fx magic2 fire blast") {
	const Vec3 at{2.0f, 3.0f, 1.0f};
	fx::Emitter e = placed(0x2002, 1.0f, at);
	const std::vector<fx::Control> start = e.cp;
	CHECK(fx::update(e, at));
	// Tick 1: the debris moved by s x v3, then slowed; 60 puffs, the flash first.
	CHECK(e.cp[0].c == 1 && near(e.cp[0].v6.x, 0.4f) && near(e.cp[0].v6.y, 0.28f)
		&& same(e.cp[3].v, mul(start[3].v3, 0.6f)) && near(e.cp[3].v3.z, start[3].v3.z * 0.75f - 0.03f));
	CHECK(e.parts.size() == 60);
	const fx::Particle flash = e.parts[0];
	CHECK(flash.tag == -1 && flash.frame == 15 && near(flash.size, 0.0f) && same(flash.pos, at));
	int onDebris = 0;
	bool puffs = true;
	for (size_t i = 1; i < e.parts.size(); ++i) {
		const fx::Particle& p = e.parts[i];
		puffs &= p.tag == -2 && near(p.ext.y, float(p.frame)) && (p.frame <= 2 || p.frame == 8);
		if (p.size > 0.0f) {
			++onDebris;  // k >= 0: on a debris point, slow random velocity
			puffs &= near(p.ext.x, p.size) && p.ext.z >= 0.35f - 1e-5f && p.ext.z <= 0.7f && std::fabs(p.vel.x) <= 0.02f && std::fabs(p.vel.z) <= 0.02f;
		} else {
			// in the ball of radius s x 0.4 (control 0 [6] this tick)
			puffs &= p.life == 0 && len(sub(p.pos, at)) <= 0.24f * 1.7320508f + 1e-4f && p.ext.x >= 0.6f * 0.8f * 0.6f - 1e-5f && p.ext.x <= 0.6f * 1.2f * 0.6f + 1e-5f;
		}
	}
	CHECK(puffs && onDebris > 0 && onDebris < 59);
	// Tick 2: the flash shows at s x 2.3; a puff runs its frames at [0xd]
	// and takes its alpha from T_EXPL_A.
	const std::vector<fx::Particle> before = e.parts;
	CHECK(fx::update(e, at));
	CHECK(near(e.parts[0].size, 0.6f * 2.3f));
	bool motion = true;
	const int explA[16] = {255, 255, 207, 175, 128, 128, 128, 128, 128, 175, 207, 192, 128, 48, 0, 0};
	for (size_t i = 1; i < before.size(); ++i) {
		const fx::Particle &q = before[i], &p = e.parts[i];
		const int frame = int(std::lround(q.ext.y + q.ext.z));
		motion &= p.frame == frame && near(p.size, q.ext.x * (q.frame < 8 ? 1.01f : 1.03f)) && same(p.pos, add(q.pos, q.vel))
			&& same(p.vel, mul(q.vel, 0.67f), 1e-6f) && near(p.ext.z, q.ext.z * 1.02f) && alphaOf(p) == explA[frame] && p.life == q.life + 1;
	}
	CHECK(motion);
	// Tick 3: the flash ends; emission stops after tick 6 (6 x 60 spawns).
	CHECK(fx::update(e, at) && e.parts[0].dead);
	for (int t = 4; t <= 6; ++t) CHECK(fx::update(e, at));
	CHECK(alive(e) == 6 * 60 - 1 && (e.flags & fx::Emit) != 0);
	CHECK(fx::update(e, at) && (e.flags & fx::Emit) == 0 && alive(e) <= 6 * 60 - 1);
	// It ends by itself once every puff reached frame 14 (the slowest: 30 ticks).
	const int end = finishAt(e, at, 60);
	CHECK(end >= 5 && end + 7 <= 37);
}

EI_TEST_CASE(testFxMagic2PoisonFog, "fx magic2 poison fog") {
	const Vec3 at{10.0f, -4.0f, 0.0f};
	fx::Emitter e = placed(0x2007, 2.0f, at);
	e.ground = [](float, float) { return 0.5f; };
	// One try a tick at 50 % (no forced spawn): the whole cloud at once.
	int ticks = 0;
	while (e.parts.empty() && ticks < 40) {
		CHECK(fx::update(e, at) || e.parts.empty());
		++ticks;
	}
	const size_t n = e.parts.size();
	CHECK(n >= 9 && n <= 21);
	bool cloud = true;
	for (const fx::Particle& p : e.parts)
		cloud &= std::hypot(p.pos.x - at.x, p.pos.y - at.y) < 2.0f && p.size >= 0.75f - 1e-5f && p.size <= 1.25f + 1e-5f
			&& near(p.pos.z, 0.5f + p.size) && alphaOf(p) == 160 && (p.color & 0xffffffu) == 0xffffffu && p.life == 0xca4 && p.frame < 15;
	CHECK(cloud);
	// It stays as it is (frames looping) until stopped.
	const int f0 = e.parts[0].frame;
	for (int t = 0; t < 100; ++t) CHECK(fx::update(e, at));
	CHECK(e.parts.size() == n && e.parts[0].frame == (f0 + 100) % 15 && e.parts[0].life == 0xca4 && alphaOf(e.parts[0]) == 160);
	// Stopped, it fades by round(k118 x 4.5) = 5 a tick and goes below 10.
	fx::stop(e);
	CHECK(fx::update(e, at) && alphaOf(e.parts[0]) == 155);
	CHECK(finishAt(e, at, 60) == 33 - 1);
	// 0x2008: opaque white, fading to rgb (255, 175, 127).
	fx::Emitter orange = placed(0x2008, 1.5f, at);
	for (int t = 0; t < 40 && orange.parts.empty(); ++t) fx::update(orange, at);
	CHECK(!orange.parts.empty() && orange.parts[0].color == fx::White);
	fx::stop(orange);
	CHECK(fx::update(orange, at) && orange.parts[0].color == 0xfaffaf7fu);
}

EI_TEST_CASE(testFxMagic2Tornado, "fx magic2 tornado") {
	const Vec3 at{10.0f, 10.0f, 0.0f};
	fx::Emitter e = placed(0x200a, 1.0f, at);
	e.ground = [](float, float) { return 2.0f; };
	e.e4 = 0x19ff8040;  // the zone's sun
	CHECK(fx::update(e, at));
	// Control 0 sits 1 m over the ground; with the lean the controls carry
	// ((1 - t) 0.5 + cos(t pi) + 1) x 0.4 of it (less the 0.01 bend).
	CHECK(near(e.cp[0].v.z, 2.99f) && near(e.cp[5].v.z, 0.0f) && near(e.cp[2].v.z, 2.99f * ((0.6f * 0.5f + std::cos(0.4f * 3.1415927f) + 1.0f) * 0.4f)));
	CHECK(e.parts.size() == 4);
	bool spawn = true;
	for (const fx::Particle& p : e.parts) {
		const float h = p.ext.x, q = 1.0f - h, r = p.vel.y;
		spawn &= p.color == 0x19ff8040u && p.life >= 100 && p.life <= 108 && near(p.pos.z, 2.99f + 12.0f * h) && near(std::hypot(p.pos.x - at.x, p.pos.y - at.y), r)
			&& r >= 2.0f * (q * q * q * q + 0.2f) * 0.8f - 1e-4f && r <= 2.0f * (q * q * q * q + 0.2f) * 2.0f + 1e-4f && near(p.aux.y, 0.99f) && near(p.ext.y, 0.1f)
			&& (p.tag != 0 ? near(p.size, r + 0.3f) && p.frame < 12 : near(p.size, 0.15f) && p.frame >= 12);
	}
	CHECK(spawn);
	// Tick 2: spins on, narrows x 0.99, fades in to 0.2; alpha sqrt(1 - h) x 0.2 x 255.
	const std::vector<fx::Particle> before = e.parts;
	CHECK(fx::update(e, at));
	bool motion = true;
	for (size_t i = 0; i < before.size(); ++i) {
		const fx::Particle &q = before[i], &p = e.parts[i];
		const float h = q.ext.x, ang = q.vel.x + q.aux.x, r = q.vel.y * 0.99f;
		motion &= near(p.ext.x, h) && near(p.aux.z, 0.0001f) && near(p.vel.x, ang) && near(p.aux.x, q.aux.x * 1.01f) && near(p.vel.y, r)
			&& near(p.pos.x, at.x + std::sin(ang) * r) && near(p.pos.y, at.y + std::cos(ang) * r) && near(p.pos.z, 2.99f + 12.0f * h)
			&& alphaOf(p) == int(std::lround(std::sqrt(1.0f - h) * 0.2f * 255.0f)) && (p.color & 0xffffffu) == 0xff8040u;
	}
	CHECK(motion);
	// Four a tick, each 100..108 ticks or until it tops the funnel; until stopped.
	size_t most = 0;
	for (int t = 0; t < 200; ++t) {
		CHECK(fx::update(e, at));
		most = std::max(most, e.parts.size());
	}
	CHECK(most > 4 * 50 && most <= 4 * 109);
	fx::stop(e);
	const int end = finishAt(e, at, 200);
	CHECK(end >= 2 && end <= 110);
	// Without a lean a released funnel stops once it has particles.
	fx::Emitter straight = placed(0x200a, 1.0f, at);
	straight.cp[0].v9.y = 0.0f;
	CHECK(fx::update(straight, at) && straight.parts.size() == 4 && (straight.flags & fx::Emit) != 0);
	CHECK(fx::update(straight, at) && (straight.flags & fx::Emit) == 0 && straight.parts.size() == 4 && near(straight.cp[0].v.z, 1.0f));
}

EI_TEST_CASE(testFxMagic2Nuke, "fx magic2 nuke") {
	const Vec3 at{0.0f, 0.0f, 1.0f};
	fx::Emitter e = placed(0x200c, 1.0f, at);
	// The attempts halve each tick (64, 32, 16) down to 8; k = the tick.
	CHECK(fx::update(e, at) && e.d0 == 64 && e.parts.size() == 64 && e.cp[0].d == 1);
	bool first = true;
	for (const fx::Particle& p : e.parts)
		first &= p.life == 40 && p.frame == 0 && alphaOf(p) == 4 && near(p.aux.z, 1.0f) && near(p.size, 0.2f) && p.pos.z >= 1.0f - 1e-5f && p.pos.z <= 3.0f + 1e-5f
			&& std::hypot(p.pos.x, p.pos.y) <= 0.2f + 1e-5f && near(p.aux.x * p.aux.x + p.aux.y * p.aux.y, 1.0f);
	CHECK(first);
	const fx::Particle q = e.parts[0];
	CHECK(fx::update(e, at) && e.d0 == 32 && e.parts.size() == 96);
	CHECK(e.parts.back().life == 39 && alphaOf(e.parts.back()) == 16 && near(e.parts.back().aux.z, 0.9f));
	// The rise: v x 0.85 - 0.055.
	CHECK(near(e.parts[0].aux.z, 0.795f) && near(e.parts[0].pos.z, q.pos.z + 0.795f) && e.parts[0].tag == 0);
	CHECK(fx::update(e, at) && e.d0 == 16 && e.parts.size() == 112 && e.parts.back().frame == 1 && alphaOf(e.parts.back()) == 64);
	CHECK(fx::update(e, at) && e.d0 == 8 && e.parts.size() == 120 && alphaOf(e.parts.back()) == 255);
	for (int t = 5; t <= 12; ++t) CHECK(fx::update(e, at));
	CHECK(e.d0 == 8 && e.parts.size() == 184 && e.parts.back().life == 29 && e.parts.back().frame == 4);
	CHECK(fx::update(e, at) && (e.flags & fx::Emit) == 0 && e.parts.size() == 184);
	// Back below s / 2 the drop splashes: out x 0.85, x 1.13, -16 alpha a tick.
	bool splashed = false;
	for (int t = 14; t <= 30 && !splashed; ++t) {
		const std::vector<fx::Particle> before = e.parts;
		CHECK(fx::update(e, at));
		for (size_t i = 0; i < before.size() && !splashed; ++i) {
			const fx::Particle &b = before[i], &p = e.parts[i];
			if (b.tag != 1 || p.dead) continue;
			splashed = true;
			CHECK(p.frame == b.frame + 1 && near(p.size, b.size * 1.13f) && near(p.pos.x, b.pos.x + b.aux.x) && near(p.aux.x, b.aux.x * 0.85f)
				&& alphaOf(p) == std::max(0, alphaOf(b) - 16) && near(p.pos.z, b.pos.z));
		}
	}
	CHECK(splashed);
	// It ends by itself: the first drops live 40 ticks, the last 29 from tick 12.
	const int end = finishAt(e, at, 60);
	CHECK(end > 0 && end <= 42);
}

EI_TEST_CASE(testFxMagic2Mushroom, "fx magic2 mushroom") {
	const Vec3 at{5.0f, 5.0f, 0.0f};
	fx::Emitter e = placed(0x200e, 1.0f, at);
	// Tick 1: the first spawn makes the control (radius 0): ten puffs at the centre.
	CHECK(fx::update(e, at));
	CHECK(e.cp[0].c == 0 && e.cp[0].d == 0 && same(e.cp[0].v6, at) && e.parts.size() == 10 && e.shakes.empty());
	bool spawn = true;
	for (const fx::Particle& p : e.parts)
		spawn &= same(p.pos, at) && p.life >= 16 && p.life <= 19 && p.frame <= 1 && alphaOf(p) == 0x40 && near(p.size, 0.1f) && p.aux.z > 0.0f
			&& len(p.aux) <= 0.06f * 1.12f + 1e-5f && p.frameTimer == 2;
	CHECK(spawn);
	const fx::Particle q = e.parts[0];
	// Tick 2: the camera shake (at, 5, s, 0.25), radius ln 2 x 0.2, rise 0.12.
	CHECK(fx::update(e, at));
	CHECK(e.shakes.size() == 1 && near(e.shakes[0].x, 5.0f) && near(e.shakes[0].y, 5.0f) && near(e.shakes[0].p2, 5.0f) && near(e.shakes[0].amp, 1.0f)
		&& near(e.shakes[0].decay, 0.25f));
	CHECK(e.cp[0].d == 1 && near(e.cp[0].v.x, std::log(2.0f) * 0.2f) && near(e.cp[0].v.z, 0.12f) && e.parts.size() == 20);
	const fx::Particle& p = e.parts[0];
	const float d = std::hypot(q.aux.x, q.aux.y);
	CHECK(same(p.pos, add(q.pos, q.aux)) && near(p.size, 0.11f) && alphaOf(p) == 0x80 && p.frame == q.frame && near(p.aux.z, q.aux.z * 0.7f)
		&& near(p.aux.x, q.aux.x * 0.7f - q.aux.x * 0.02f / d) && near(e.parts.back().size, 0.108f));
	// The alpha climbs to 255, then wraps (+0xc0) over the last four ticks:
	// the last is opaque again (the first puff: nothing before it is removed).
	const size_t track = 0;
	std::vector<int> alphas;
	while (!e.parts[track].dead) {
		CHECK(fx::update(e, at));
		if (!e.parts[track].dead) alphas.push_back(alphaOf(e.parts[track]));
	}
	CHECK(alphas.size() >= 5 && alphas[0] == 0xc0 && alphas[alphas.size() - 5] == 0xff && alphas[alphas.size() - 4] == 0xbf
		&& alphas[alphas.size() - 3] == 0x7f && alphas[alphas.size() - 2] == 0x3f && alphas.back() == 0xff);
	// Emission ends after 30 ticks (10 a tick); the last puffs live 16..19 more.
	int t = 2 + int(alphas.size()) + 1;
	while ((e.flags & fx::Emit) != 0) {
		CHECK(fx::update(e, at));
		++t;
		CHECK(e.parts.size() <= 10 * 20);
	}
	CHECK(t == 31 && e.cp[0].d == 30 && e.shakes.size() == 1);
	const int end = finishAt(e, at, 40);
	CHECK(end >= 16 && end <= 19);
	// 0x2052 (transform) is the same without the shake.
	fx::Emitter tr = placed(0x2052, 1.0f, at);
	CHECK(fx::update(tr, at) && fx::update(tr, at) && tr.shakes.empty() && tr.parts.size() == 20);
}

EI_TEST_CASE(testFxMagic2Arrows, "fx magic2 arrows") {
	Vec3 pos{0.0f, 0.0f, 1.0f};
	fx::Emitter e = placed(0x2011, 1.0f, pos);
	// Tick 1 (still): the head, s x 0.4.
	CHECK(fx::update(e, pos) && e.parts.size() == 1 && e.parts[0].tag == 2 && near(e.parts[0].size, 0.12f) && e.c12c == 1);
	// Tick 2: 0.6667 m on: round(0.6667 / 0.06) = 11 trail puffs; the head rides one step ahead.
	const Vec3 step{0.6667f, 0.0f, 0.0f};
	const Vec3 from = pos;
	pos = add(pos, step);
	CHECK(fx::update(e, pos));
	CHECK(e.parts.size() == 12 && same(e.parts[0].pos, add(pos, step)) && e.parts[0].frame < 3);
	int still = 0;
	bool trail = true;
	for (size_t i = 1; i < e.parts.size(); ++i) {
		const fx::Particle& p = e.parts[i];
		const Vec3 base = p.tag == 0 ? sub(p.pos, p.vel) : p.pos;
		still += p.tag == 1;
		trail &= (p.tag == 0 || p.tag == 1) && near(p.size, 0.06f) && (p.frame == 2 || p.frame == 3) && p.life == 15 && near(p.vel.x, 0.0f)
			&& std::fabs(p.vel.y) <= 0.2f + 1e-5f && std::fabs(p.vel.z) <= 0.2f + 1e-5f && base.x >= from.x - 1e-4f && base.x <= pos.x + 1e-4f
			&& near(base.y, 0.0f) && near(base.z, 1.0f);
	}
	CHECK(trail && still <= 11);
	// Tick 3: a puff grows x 1.4 below frame 6; drifting ones speed up x 1.1, still ones slow x 0.95.
	const std::vector<fx::Particle> before = e.parts;
	pos = add(pos, step);
	CHECK(fx::update(e, pos));
	bool motion = true;
	for (size_t i = 1; i < before.size(); ++i) {
		const fx::Particle &q = before[i], &p = e.parts[i];
		motion &= p.frame == q.frame + 1 && near(p.size, q.size * 1.4f) && p.life == 14;
		if (q.tag == 0) motion &= same(p.pos, add(sub(q.pos, q.vel), mul(q.vel, 1.1f))) && same(p.vel, mul(q.vel, 1.1f));
		else motion &= same(p.pos, q.pos) && same(p.vel, mul(q.vel, 0.95f));
	}
	CHECK(motion);
	for (int t = 0; t < 30; ++t) {
		pos = add(pos, step);
		CHECK(fx::update(e, pos));
	}
	CHECK(e.parts.size() <= 1 + 11 * 14);
	// Arrived (stopped): the head goes at once; the last puffs reach frame 15 within 13.
	fx::stop(e);
	CHECK(fx::update(e, pos) && e.parts[0].dead);
	CHECK(finishAt(e, pos, 30) == 14 - 1);
	fx::Emitter rik = placed(0x204e, 1.0f, pos);
	CHECK(fx::update(rik, pos) && rik.parts[0].tag == 2 && rik.texture == "rikarrowsmoke");
}

EI_TEST_CASE(testFxMagic2AcidRay, "fx magic2 acid ray") {
	Vec3 pos{3.0f, 3.0f, 2.0f};
	// ParticleFx._missile: size s x 0.4 (s 0.12, d4 0.024).
	fx::Emitter e = placed(0x2012, 0.4f, pos);
	CHECK(fx::update(e, pos) && e.parts.size() == 1 && same(e.parts[0].pos, pos) && near(e.parts[0].size, 1.1f * 0.12f) && same(e.parts[0].vel, {}));
	const Vec3 step{0.0f, 0.6667f, 0.0f};
	const Vec3 from = pos;
	pos = add(pos, step);
	CHECK(fx::update(e, pos));
	// round(0.6667 / 0.024) = 28 puffs on the path (age 0: on it), sideways along x.
	CHECK(e.parts.size() == 29);
	bool spawn = true;
	for (size_t i = 1; i < e.parts.size(); ++i) {
		const fx::Particle& p = e.parts[i];
		spawn &= same(p.pos, p.aux) && near(p.size, 1.1f * 0.12f) && p.aux.y >= from.y - 1e-4f && p.aux.y <= pos.y + 1e-4f && near(p.aux.x, from.x)
			&& near(p.vel.y, 0.0f) && std::fabs(p.vel.x) <= 1.0f + 1e-5f && std::fabs(p.vel.z) <= 1.0f + 1e-5f && p.frame <= 1 && p.life == 15;
	}
	CHECK(spawn);
	// The ray widens by T_ACID_R with age: age 3 at radius 1.0 x s, size 1.0 x s.
	for (int t = 0; t < 3; ++t) CHECK(fx::update(e, pos));
	const fx::Particle& p = e.parts[1];
	CHECK(p.life == 12 && same(p.pos, add(p.aux, mul(p.vel, 0.12f))) && near(p.size, 0.12f));
	// Still now: one puff a tick; the last die at frame 15 or age 15.
	fx::stop(e);
	const int end = finishAt(e, pos, 30);
	CHECK(end == 15 || end == 16);
}

EI_TEST_CASE(testFxMagic2BlueGas, "fx magic2 blue gas") {
	const Vec3 at{-2.0f, 6.0f, 0.5f};
	fx::Emitter orphan = placed(0x2013, 1.0f, at);
	CHECK(!fx::update(orphan, at) && orphan.parts.empty());
	// The cloud from the carrier (centre 1, radius 0.9): disc 0.27, height 1.8, d0 5.
	fx::Emitter e = held(0x2013, 1.0f, at, 1.0f, 0.9f);
	CHECK(fx::update(e, &at));
	CHECK(e.cp.size() == 1 && near(e.cp[0].v.z, 1.0f) && near(e.cp[0].v6.x, 0.27f) && near(e.cp[0].v6.z, 1.8f) && e.d0 == 5);
	CHECK(!e.parts.empty() && e.parts.size() <= 5);
	bool spawn = true;
	for (const fx::Particle& p : e.parts)
		spawn &= p.life == 45 && p.frame == 0 && p.frameTimer == 3 && near(p.size, 0.189f) && same(p.pos, add(add(at, {0, 0, 1.0f}), p.vel))
			&& std::hypot(p.vel.x, p.vel.y) <= 0.27f + 1e-5f && p.vel.z == 0.0f && near(p.aux.x * p.aux.x + p.aux.y * p.aux.y, 1.0f)
			&& p.aux.z >= 0.036f - 1e-5f && p.aux.z <= 0.054f + 1e-5f;
	CHECK(spawn);
	// Tick 2: the wisp turns about z by [0xe], [0xf] and rises faster (x 1.02).
	const fx::Particle q = e.parts[0];
	CHECK(fx::update(e, &at));
	const fx::Particle& p = e.parts[0];
	const Vec3 v{q.aux.y * q.vel.x - q.vel.y * q.aux.x, q.vel.y * q.aux.y + q.vel.x * q.aux.x, q.aux.z};
	CHECK(same(p.vel, v) && same(p.pos, add(sub(q.pos, q.vel), v)) && near(p.aux.z, q.aux.z * 1.02f) && near(p.size, q.size * 1.01f) && p.life == 44);
	// The wisps fade over their last 8 ticks and live 45.
	for (int t = 3; t <= 39; ++t) CHECK(fx::update(e, &at));
	CHECK(e.parts[0].life == 7 && alphaOf(e.parts[0]) == 255 - 32);
	CHECK(e.parts.size() <= 5 * 45);
	fx::stop(e);
	CHECK(finish(e, &at, 60) == 46);
}

EI_TEST_CASE(testFxMagic2Modifiers, "fx magic2 modifiers") {
	const Vec3 at{1.0f, 2.0f, 0.0f};
	fx::Emitter orphan = placed(0x201b, 3.0f, at);
	CHECK(!fx::update(orphan, at) && orphan.parts.empty());
	// Strength 3: three points 2 r = 1 m out round z, r = 0.5 m up.
	fx::Emitter e = held(0x201b, 3.0f, at, 1.0f, 0.5f);
	CHECK(fx::update(e, &at));
	CHECK(e.cp.size() == 3 && near(e.vmin.x, 0.5f) && e.parts.size() == 80);
	bool ring = true;
	for (const fx::Control& c : e.cp) ring &= near(len(c.v6), 1.0f) && near(c.v6.z, 0.0f) && same(c.v, add(add(at, c.v6), {0, 0, 0.5f})) && c.d == 0;
	CHECK(ring);
	bool heads = true;
	for (int i = 0; i < 3; ++i) {
		const fx::Particle& h = e.parts[size_t(i)];
		heads &= h.tag == i && h.frame == 0 && near(h.size, 0.125f) && h.life == 14 && same(h.pos, e.cp[size_t(i)].v) && h.color == fx::White;
	}
	CHECK(heads && e.parts[3].tag == -1 && near(e.parts[3].size, 0.06f) && e.parts[3].frame >= 12);
	// Tick 2: the heads grow x 1.07 with T_MOD_IN[1]; the ring then converges x 0.714.
	const fx::Particle spark = e.parts[3];
	CHECK(fx::update(e, &at));
	CHECK(e.cp[0].d == 1 && near(len(e.cp[0].v6), 0.71428573f) && same(e.parts[0].pos, e.cp[0].v3) && near(e.parts[0].size, 0.125f * 1.07f) && alphaOf(e.parts[0]) == 32);
	CHECK(same(e.parts[3].pos, add(spark.vel, mul(spark.ext, 0.9f))) && near(e.parts[3].size, 0.054f) && alphaOf(e.parts[3]) == 255 - 0x30);
	CHECK(fx::update(e, &at) && alphaOf(e.parts[0]) == 64 && near(std::hypot(e.parts[0].pos.x - at.x, e.parts[0].pos.y - at.y), 0.71428573f));
	// 80 a tick until the d8 cap (500, tick 7); emission ends at tick 12 (count 11).
	for (int t = 4; t <= 7; ++t) CHECK(fx::update(e, &at));
	CHECK(e.parts.size() == 500);
	for (int t = 8; t <= 11; ++t) CHECK(fx::update(e, &at) && e.parts.size() == 500 && (e.flags & fx::Emit) != 0);
	CHECK(e.cp[0].d == 10 && alphaOf(e.parts[0]) == 255);
	CHECK(fx::update(e, &at) && (e.flags & fx::Emit) == 0 && e.cp[0].d == 11 && alphaOf(e.parts[0]) == 128);
	// The heads (life 14) go at tick 15, the last sparks (tick 7) at 21: done at 22.
	CHECK(finish(e, &at, 30) == 22 - 12);
	// Weakness (s < 0): 1/23 of the radius, spreading x 1.4, T_MOD_OUT, heads 0.2 shrinking.
	fx::Emitter weak = held(0x201b, -3.0f, at, 1.0f, 0.5f);
	CHECK(fx::update(weak, &at) && weak.cp.size() == 3 && near(len(weak.cp[0].v6), 0.04347826f) && near(weak.parts[0].size, 0.2f));
	CHECK(fx::update(weak, &at) && near(len(weak.cp[0].v6), 0.04347826f * 1.4f) && near(weak.parts[0].size, 0.2f * 0.9345794f) && alphaOf(weak.parts[0]) == 128);
	// 0x201f..0x2022 across the view direction, 0x2023.. anywhere, 0x201c higher, 0x201e lower.
	fx::Emitter view = held(0x201f, 2.0f, at, 1.0f, 0.5f);
	view.viewDir = {1.0f, 0.0f, 0.0f};
	CHECK(fx::update(view, &at) && view.cp.size() == 2 && view.parts[0].frame == 4);
	CHECK(near(view.cp[0].v6.x, 0.0f) && near(view.cp[1].v6.x, 0.0f) && near(len(view.cp[0].v6), 1.0f));
	fx::Emitter any = held(0x2023, 1.0f, at, 1.0f, 0.5f);
	CHECK(fx::update(any, &at) && near(len(any.cp[0].v6), 1.0f) && any.parts[0].frame == 8);
	fx::Emitter high = held(0x201c, 1.0f, at, 1.0f, 0.5f), low = held(0x201e, 1.0f, at, 1.0f, 0.5f);
	CHECK(fx::update(high, &at) && near(high.vmin.x, 0.9f) && near(high.cp[0].v.z, 0.9f) && high.parts[0].frame == 1);
	CHECK(fx::update(low, &at) && near(low.vmin.x, 0.1f) && near(low.cp[0].v.z, 0.1f));
}

EI_TEST_CASE(testFxMagic2LightningBlast, "fx magic2 lightning blast") {
	const Vec3 at{3.0f, 4.0f, 0.0f};
	fx::Emitter e = placed(0x2030, 2.0f, at);
	e.ground = [](float, float) { return 0.5f; };
	CHECK(fx::update(e, at));
	// The control callback sets 50 attempts before the first spawn; the ten
	// bolt points lie on the ground within 0.3 s, thrown out and up at 0.5.
	CHECK(e.d0 == 50 && e.parts.size() >= 20 && e.parts.size() <= 50);
	bool points = true;
	for (const fx::Control& c : e.cp)
		points &= near(c.v.z, 0.5f) && std::hypot(c.v.x - at.x, c.v.y - at.y) <= 0.6f + 1e-5f && near(len(c.v3), 0.5f) && c.v3.z > 0.0f && same(c.v6, c.v)
			&& c.d == 0 && c.v9.x == 1.0f;
	CHECK(points && e.cp[0].c == 20);
	bool bolts = true;
	for (int i = 0; i < 20; ++i) {
		const fx::Particle& p = e.parts[size_t(i)];
		const bool glow = (i & 1) != 0;
		bolts &= p.tag == i / 2 + 1 && p.life == 10 && p.frameTimer == (glow ? 1 : 0) && same(p.pos, e.cp[size_t(i / 2)].v) && near(p.size, p.ext.x)
			&& (glow ? p.frame >= 12 && p.ext.x >= 0.2f - 1e-5f && p.ext.x <= 1.4f * 0.4f + 1e-5f : p.frame == 0 && near(p.ext.x, 0.8f));
	}
	CHECK(bolts);
	bool ground = true;
	for (size_t i = 20; i < e.parts.size(); ++i) {
		const fx::Particle& p = e.parts[i];
		ground &= p.tag == 0 && alphaOf(p) == 0x3f && p.frame == 8 && p.life >= 6 && p.life <= 9 && near(p.size, 0.0f)
			&& std::hypot(p.pos.x - e.cp[0].v.x, p.pos.y - e.cp[0].v.y) <= 0.6f + 1e-5f && p.pos.z >= 0.5f - 1e-5f && p.pos.z <= 0.7f + 1e-5f;
	}
	CHECK(ground);
	// Tick 2: the points fall under gravity 0.075, the points follow, the glows blink on.
	const fx::Control c0 = e.cp[0];
	const std::vector<fx::Particle> before = e.parts;
	CHECK(fx::update(e, at));
	CHECK(same(e.cp[0].v, add(c0.v, c0.v3)) && near(e.cp[0].v3.z, c0.v3.z - 0.075f) && same(e.cp[0].v6, c0.v) && e.cp[0].d == 1);
	CHECK(same(e.parts[0].pos, e.cp[0].v) && near(e.parts[0].size, 0.8f) && same(e.parts[1].pos, e.cp[0].v) && near(e.parts[1].size, 0.0f));
	// A ground spark: alpha T_BOLT_A[life] / 4, slides out x 0.6, shrinks x 0.9.
	const fx::Particle &g0 = before[20], &g1 = e.parts[20];
	const int boltA[16] = {0, 80, 176, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255};
	CHECK(g1.life == g0.life - 1 && alphaOf(g1) == boltA[g1.life] >> 2 && same(g1.pos, add(g0.pos, g0.aux)) && same(g1.aux, mul(g0.aux, 0.6f))
		&& near(g1.size, g0.ext.x) && near(g1.ext.x, g0.ext.x * 0.9f) && g1.frame == 9);
	CHECK(fx::update(e, at) && near(e.parts[1].size, before[1].ext.x));
	// Emission ends at tick 11; the bolt points (life 10) at 12, the last sparks (tick 10, life 6) at 17.
	for (int t = 4; t <= 10; ++t) CHECK(fx::update(e, at) && (e.flags & fx::Emit) != 0);
	CHECK(e.parts.size() <= 600);
	CHECK(fx::update(e, at) && (e.flags & fx::Emit) == 0);
	CHECK(finishAt(e, at, 30) == 18 - 11);
}

EI_TEST_CASE(testFxMagic2ZoneExit, "fx magic2 zone exit") {
	const Vec3 at{10.0f, 20.0f, 0.0f};
	// ParticleFx.setup_zone: half extents 3 x 2, turn (1, 0).
	fx::Emitter e = placed(0x2038, 1.0f, at);
	e.k118 = 3.0f;
	e.k11c = 2.0f;
	e.k120 = 1.0f;
	e.k124 = 0.0f;
	e.ground = [](float, float) { return 1.0f; };
	CHECK(fx::update(e, at));
	// This tick's 10 attempts, then min(40, round(3 x 2)) = 6 a tick.
	CHECK(e.parts.size() == 10 && e.d0 == 6);
	bool spawn = true;
	for (const fx::Particle& p : e.parts)
		spawn &= p.color == fx::White && p.life == 15 && std::fabs(p.pos.x - at.x) <= 3.0f + 1e-4f && std::fabs(p.pos.y - at.y) <= 2.0f + 1e-4f
			&& near(p.pos.z, 1.1f) && near(p.size, 0.0f) && p.ext.x >= -1.3f * 0.1f * 0.05f - 1e-6f && p.ext.x <= 1.3f * 1.9f * 0.05f + 1e-6f;
	CHECK(spawn);
	const fx::Particle q = e.parts[0];
	CHECK(fx::update(e, at));
	const fx::Particle& p = e.parts[0];
	CHECK(alphaOf(p) == 64 && p.life == 14 && near(p.pos.z, 1.15f) && near(p.size, q.ext.x) && p.frame == (((q.frame + 1) & 3) | (q.frame & ~3)));
	CHECK(fx::update(e, at) && alphaOf(e.parts[0]) == 128);
	// A star lives 16 updates; 6 a tick: 96 at once. A closed exit's new stars are red.
	e.v130.x = 1.0f;
	for (int t = 4; t <= 40; ++t) CHECK(fx::update(e, at));
	CHECK(alive(e) == 96);
	CHECK((e.parts.back().color & 0xffffffu) == 0xff6060u && alphaOf(e.parts.back()) == 0);
	CHECK(fx::update(e, at) && (e.parts[e.parts.size() - 7].color & 0xffffffu) == 0xff6060u && alphaOf(e.parts[e.parts.size() - 7]) == 64);
	// GH-314: an exit this seat cannot use (a co-op guest's) has amber stars, neither white nor the story's red.
	e.v130.x = 2.0f;
	CHECK(fx::update(e, at) && (e.parts.back().color & 0xffffffu) == 0xffb040u);
	fx::stop(e);
	CHECK(finishAt(e, at, 30) == 17);
	// Turned a quarter (0, 1): the long side lies along y.
	fx::Emitter turned = placed(0x2038, 1.0f, at);
	turned.k118 = 3.0f;
	turned.k11c = 2.0f;
	turned.k120 = 0.0f;
	turned.k124 = 1.0f;
	CHECK(fx::update(turned, at));
	bool across = true;
	for (const fx::Particle& s : turned.parts) across &= std::fabs(s.pos.x - at.x) <= 2.0f + 1e-4f && std::fabs(s.pos.y - at.y) <= 3.0f + 1e-4f && near(s.pos.z, 0.1f);
	CHECK(across);
}

EI_TEST_CASE(testFxMagic2Portal, "fx magic2 portal") {
	const Vec3 at{0.0f, 0.0f, 0.0f};
	fx::Emitter e = placed(0x203e, 1.0f, at);
	CHECK(fx::update(e, at));
	// 50 attempts (50 x s / k128); the glow 6.4 m up first, then the spiral.
	CHECK(e.d0 == 50 && e.parts.size() == 50);
	const fx::Particle& glow = e.parts[0];
	CHECK(glow.tag == 1 && glow.color == 0x60ffffffu && glow.frame == 15 && same(glow.pos, {0, 0, 6.4f}) && near(glow.size, 0.0f));
	bool spiral = true;
	for (size_t i = 1; i < e.parts.size(); ++i) {
		const fx::Particle& p = e.parts[i];
		spiral &= p.tag == 0 && p.life == 1 && alphaOf(p) == 0 && std::hypot(p.pos.x, p.pos.y) <= 2.5f + 1e-4f && near(p.ext.x, p.pos.x) && near(p.ext.y, p.pos.y)
			&& p.vel.z >= 0.1125f - 1e-5f && p.vel.z <= 0.15f + 1e-5f && std::fabs(p.pos.z) <= 0.5f * p.vel.z + 1e-5f && p.ext.z >= 0.3f - 1e-5f
			&& p.ext.z <= 0.6f + 1e-5f && near(p.vel.x, std::cos(0.1f)) && near(std::fabs(p.vel.y), std::sin(0.1f));
	}
	CHECK(spiral);
	const fx::Particle q = e.parts[1];
	CHECK(fx::update(e, at));
	CHECK(e.parts[0].size >= 1.2f - 1e-5f && e.parts[0].size <= 1.8f + 1e-5f);
	const fx::Particle& p = e.parts[1];
	const float x = q.vel.x * q.ext.x + q.ext.y * q.vel.y, y = q.ext.y * q.vel.x - q.ext.x * q.vel.y;
	const float h = q.pos.z + q.vel.z;
	CHECK(same(p.pos, {x, y, h}) && near(p.vel.z, q.vel.z * 1.03f) && near(p.size, q.ext.z) && alphaOf(p) == std::min(0x40, (int(std::lround((8.0f - h) * 25.0f)) + 0x37) >> 2));
	// The spirals climb to 8 m (about 39 ticks); the d8 cap (800) holds them.
	size_t most = 0;
	for (int t = 3; t <= 60; ++t) {
		CHECK(fx::update(e, at));
		most = std::max(most, e.parts.size());
	}
	CHECK(most == 800);
	fx::stop(e);
	CHECK(fx::update(e, at) && e.parts[0].dead);
	const int end = finishAt(e, at, 60);
	CHECK(end >= 2 && end <= 45);
	// Below size 1 the glow stays hidden.
	fx::Emitter small = placed(0x203e, 0.5f, at);
	CHECK(fx::update(small, at) && small.d0 == 50 && fx::update(small, at) && near(small.parts[0].size, 0.0f));
}

EI_TEST_CASE(testFxMagic2Stars, "fx magic2 stars") {
	const Vec3 at{4.0f, 4.0f, 1.0f};
	// 0x203d: one star (d8 1), twinkling at s x 0.8..1.2 until stopped.
	fx::Emitter ps = placed(0x203d, 2.0f, at);
	CHECK(fx::update(ps, at) && ps.parts.size() == 1 && alphaOf(ps.parts[0]) == 0);
	CHECK(fx::update(ps, at) && ps.parts.size() == 1 && ps.parts[0].color == fx::White && ps.parts[0].size >= 1.6f - 1e-5f && ps.parts[0].size <= 2.4f + 1e-5f);
	for (int t = 0; t < 20; ++t) CHECK(fx::update(ps, at) && ps.parts.size() == 1);
	fx::stop(ps);
	CHECK(finishAt(ps, at, 5) == 2);
	// 0x2041 / 0x2042: one star (frame 15) on the struck unit for 3 ticks, x 0.9.
	fx::Emitter fs = held(0x2041, 0.7f, at);
	CHECK(fx::update(fs, &at) && fs.parts.size() == 1 && fs.parts[0].frame == 15 && near(fs.parts[0].size, 0.7f) && (fs.flags & fx::Emit) == 0);
	const Vec3 moved = add(at, {0.5f, 0.0f, 0.0f});
	CHECK(fx::update(fs, &moved) && same(fs.parts[0].pos, moved) && near(fs.parts[0].size, 0.63f));
	CHECK(finish(fs, &moved, 10) == 6 - 2);
	// Without its unit it never spawns (NeedsCarrier).
	fx::Emitter lost = placed(0x2042, 0.7f, at);
	CHECK(!fx::update(lost, at) && lost.parts.empty());
	// 0x2043: the flash and nine sparks (emission ends with the first spark).
	fx::Emitter sp = held(0x2043, 0.5f, at);
	CHECK(fx::update(sp, &at) && sp.parts.size() == 10 && (sp.flags & fx::Emit) == 0);
	CHECK(sp.parts[0].tag == 1 && near(sp.parts[0].size, 0.0f));
	bool sparks = true;
	for (size_t i = 1; i < 10; ++i) {
		const fx::Particle& s = sp.parts[i];
		const float k = len(s.aux);
		sparks &= s.tag == 0 && s.life == 6 && s.frame >= 1 && s.frame <= 3 && s.size >= 0.08f - 1e-5f && s.size <= 0.12f + 1e-5f
			&& k >= 0.064f - 1e-5f && k <= 0.196f + 1e-5f && len(sub(s.pos, at)) <= k + 1e-5f;
	}
	CHECK(sparks);
	const fx::Particle s0 = sp.parts[1];
	CHECK(fx::update(sp, &at) && sp.parts[0].size >= 0.22f - 1e-5f && sp.parts[0].size <= 0.33f + 1e-5f);
	CHECK(sp.parts[1].life == 5 && alphaOf(sp.parts[1]) == 255 && same(sp.parts[1].pos, add(s0.pos, s0.aux)) && same(sp.parts[1].aux, mul(s0.aux, 0.6f))
		&& sp.parts[1].frame == s0.frame + 1);
	CHECK(fx::update(sp, &at) && sp.parts[0].dead);
	CHECK(fx::update(sp, &at) && fx::update(sp, &at) && alphaOf(sp.parts[1]) == 128);  // T_SPARK_A[2]
	CHECK(finish(sp, &at, 10) == 9 - 5);
}

EI_TEST_CASE(testFxMagic2VisionStars, "fx magic2 vision stars") {
	const Vec3 at{0.0f, 0.0f, 2.0f};
	// 0x2045: five stars 0.5 m out, 72 degrees apart, turning 0.07 rad a tick.
	fx::Emitter e = held(0x2045, 1.0f, at);
	CHECK(fx::update(e, &at) && e.parts.size() == 3);
	bool ring = true;
	for (int i = 0; i < 3; ++i) {
		const float a = 6.2831855f * 0.2f * float(i);
		ring &= same(e.parts[size_t(i)].pos, add(at, {std::cos(a) * 0.5f, std::sin(a) * 0.5f, 0.0f})) && e.parts[size_t(i)].frame == 1 && alphaOf(e.parts[size_t(i)]) == 0;
	}
	CHECK(ring);
	const fx::Particle q = e.parts[1];
	CHECK(fx::update(e, &at) && e.parts.size() == 5);
	const fx::Particle& p = e.parts[1];
	const Vec3 v{q.vel.x * std::cos(0.07f) - q.vel.y * std::sin(0.07f), q.vel.y * std::cos(0.07f) + q.vel.x * std::sin(0.07f), 0.0f};
	CHECK(same(p.vel, v) && same(p.pos, add(at, v)) && p.color == fx::White && p.size >= 0.1f * 0.17f * 0.05f - 1e-6f && p.size <= 1.9f * 0.17f * 0.05f + 1e-6f);
	for (int t = 0; t < 30; ++t) CHECK(fx::update(e, &at) && e.parts.size() == 5);
	// Stopped, s drops to 0 and they shrink (x 0.9025) below 0.03.
	fx::stop(e);
	const int end = finish(e, &at, 40);
	CHECK(end >= 2 && end <= 30 && near(e.s, 0.0f));
	// 0x2044: one star on the head; 0x204c 0.7 m higher (frame 3).
	fx::Emitter one = held(0x2044, 1.0f, at);
	CHECK(fx::update(one, &at) && fx::update(one, &at) && one.parts.size() == 1 && same(one.parts[0].pos, at) && one.parts[0].frame == 0);
	fx::Emitter silence = held(0x204c, 1.0f, at);
	CHECK(fx::update(silence, &at) && fx::update(silence, &at) && silence.parts.size() == 1 && same(silence.parts[0].pos, add(at, {0, 0, 0.7f})) && silence.parts[0].frame == 3);
	// Losing the unit shrinks them away the same way.
	CHECK(finish(silence, nullptr, 40) > 1);
}

EI_TEST_CASE(testFxMagic2Regeneration, "fx magic2 regeneration") {
	const Vec3 at{2.0f, 2.0f, 0.0f};
	fx::Emitter e = held(0x2048, 1.0f, at, 1.0f, 0.8f);
	CHECK(fx::update(e, &at) && e.parts.size() == 4);
	// Two orbiters (phases pi and 0), then sparkles on them.
	CHECK(e.parts[0].tag == 1 && near(e.parts[0].vel.x, 3.1416f) && e.parts[1].tag == 1 && near(e.parts[1].vel.x, 0.0f) && near(e.parts[0].ext.y, 0.12f));
	CHECK(e.parts[2].tag == 0 && e.parts[2].life == 7 && same(e.parts[2].pos, at) && e.parts[2].vel.x >= 0.064f - 1e-5f && e.parts[2].vel.x <= 0.096f + 1e-5f);
	// Tick 2: orbiting at half the carrier radius, 0.2 m up for phase pi.
	const fx::Particle s0 = e.parts[2];
	CHECK(fx::update(e, &at));
	const fx::Particle& o = e.parts[0];
	CHECK(same(o.pos, add(at, {-0.4f, 0.0f, 0.2f}), 1e-3f) && near(o.ext.z, 0.4f) && same(o.aux, sub(o.pos, at)) && near(o.vel.x, 3.2416f) && near(o.ext.x, 3.2616f)
		&& o.size >= 0.198f - 1e-5f && o.size <= 0.242f + 1e-5f && o.color == fx::White);
	CHECK(e.parts[2].life == 6 && near(e.parts[2].size, s0.vel.x) && near(e.parts[2].vel.x, s0.vel.x * 0.8f));
	// This tick's sparkles: within 0.8 x an orbiter's size of its last step.
	CHECK(fx::update(e, &at) && e.parts.size() == 12);
	bool trail = true;
	for (size_t i = 8; i < e.parts.size(); ++i) {
		const fx::Particle& t = e.parts[i];
		bool near0 = false;
		for (int k = 0; k < 2; ++k) {
			const fx::Particle& orb = e.parts[size_t(k)];
			near0 |= len(sub(t.pos, orb.pos)) <= orb.size * 0.8f * 1.7320508f + len(orb.aux) + 1e-4f;
		}
		trail &= t.tag == 0 && t.life == 7 && near0;
	}
	CHECK(trail);
	for (int t = 0; t < 20; ++t) CHECK(fx::update(e, &at));
	CHECK(e.parts.size() <= 2 + 4 * 8);
	// Stopped: each orbiter shrinks s x 0.85 a tick; all go below 0.02 at update 13.
	fx::stop(e);
	CHECK(finish(e, &at, 30) == 14);
}

EI_TEST_CASE(testFxMagic2FeebleMind, "fx magic2 feeble mind") {
	const Vec3 at{0.0f, 5.0f, 1.8f};
	fx::Emitter e = held(0x2049, 1.0f, at);
	// This tick's five attempts, then round(2 s) = 2 a tick.
	CHECK(fx::update(e, &at) && e.parts.size() == 5 && e.d0 == 2);
	bool spawn = true;
	for (const fx::Particle& p : e.parts)
		spawn &= p.life == 20 && alphaOf(p) == 0 && near(len(p.vel), 0.05f) && same(p.pos, add(at, p.vel)) && p.ext.z >= 0.0315f - 1e-5f && p.ext.z <= 0.0385f + 1e-5f;
	CHECK(spawn);
	const fx::Particle q = e.parts[0];
	CHECK(fx::update(e, &at) && e.parts.size() == 7);
	const fx::Particle& p = e.parts[0];
	const Vec3 v{(q.vel.y * std::sin(0.07f) + q.vel.x * std::cos(0.07f)) * 1.1f, (q.vel.y * std::cos(0.07f) - q.vel.x * std::sin(0.07f)) * 1.1f, 0.0f};
	CHECK(p.life == 19 && alphaOf(p) == 255 && same(p.vel, v) && same(p.pos, add(add(sub(q.pos, q.vel), v), {0, 0, 0.05f})) && near(p.size, q.ext.z)
		&& near(p.ext.z, q.ext.z * 1.04f) && p.frame == ((q.frame + 1) & 15));
	// A mote lives 21 updates (T_FADE_IN to 0 at the end).
	for (int t = 3; t <= 21; ++t) CHECK(fx::update(e, &at));
	CHECK(e.parts[0].life == 0 && alphaOf(e.parts[0]) == 0);
	CHECK(fx::update(e, &at) && e.parts[0].dead);
	for (int t = 0; t < 10; ++t) CHECK(fx::update(e, &at));
	CHECK(alive(e) == 2 * 21);
	fx::stop(e);
	CHECK(finish(e, &at, 30) == 22);
}

EI_TEST_CASE(testFxMagic2FeetClouds, "fx magic2 feet clouds") {
	const Vec3 at{1.0f, 1.0f, 0.0f};
	fx::Emitter e = held(0x204b, 1.0f, at);
	e.hasFeet = true;
	e.feet[0] = {0.8f, 1.0f, 0.1f};
	e.feet[1] = {1.2f, 1.0f, 0.1f};
	CHECK(fx::update(e, &at) && e.parts.size() == 8 && e.d0 == 8);
	CHECK(same(e.cp[0].v, e.feet[0]) && same(e.cp[1].v, e.feet[1]) && e.cp[0].c == 0);
	bool spawn = true;
	for (const fx::Particle& p : e.parts)
		spawn &= (p.tag == 0 || p.tag == 1) && same(p.pos, add(e.feet[p.tag], {0, 0, 0.432f})) && near(p.vel.x, 0.36f) && near(p.vel.y, 1.0f) && p.life == 10
			&& alphaOf(p) == 0 && std::hypot(p.aux.x, p.aux.y) <= 0.09f + 1e-6f && p.aux.z == 0.0f;
	CHECK(spawn);
	// Tick 2 (the feet stepped 0.3 m): weight 1, the speed cloud's red, size 0.4 R s = 0.36 (the carrier's 0.9 m).
	const fx::Particle q = e.parts[0];
	e.feet[0] = {1.1f, 1.0f, 0.1f};
	e.feet[1] = {1.5f, 1.0f, 0.1f};
	CHECK(fx::update(e, &at));
	const fx::Particle& p = e.parts[0];
	CHECK(p.color == 0xffff0000u && same(p.ext, q.aux) && same(p.pos, add(q.aux, e.feet[q.tag])) && near(p.size, 0.36f) && near(p.vel.x, 0.288f) && near(p.vel.y, 0.98f));
	// Tick 3: following less (x 0.98).
	const fx::Particle r = e.parts[0];
	CHECK(fx::update(e, &at));
	const Vec3 target = add(add(r.ext, mul(r.aux, 1.0f)), e.feet[r.tag]);
	CHECK(same(e.parts[0].pos, add(mul(r.pos, 1.0f - 0.98f), mul(target, 0.98f))));
	for (int t = 0; t < 20; ++t) CHECK(fx::update(e, &at));
	CHECK(alive(e) == 8 * 11);
	// Stopped: the puffs keep at most 8 ticks.
	fx::stop(e);
	CHECK(finish(e, &at, 20) == 11);
	// The slow cloud is blue; without the feet it sits on the unit.
	fx::Emitter slow = held(0x204a, 1.0f, at);
	CHECK(fx::update(slow, &at) && same(slow.cp[0].v, at) && fx::update(slow, &at) && slow.parts[0].color == 0xff0000ffu);
}

EI_TEST_CASE(testFxFeetCloudCarrierRadius, "GitHub #287: the feet clouds scale with the carrier's radius") {
	// EmitFeetCloud 0x495a30: size 0.4 R s, 1.2 x size over the foot, drift within 0.1 R s.
	const Vec3 at{1.0f, 1.0f, 0.0f};
	for (const float radius : {0.6f, 2.0f}) {
		fx::Emitter e = held(0x204a, 1.0f, at, 1.0f, radius);
		e.hasFeet = true;
		e.feet[0] = {0.8f, 1.0f, 0.1f};
		e.feet[1] = {1.2f, 1.0f, 0.1f};
		CHECK(fx::update(e, &at) && !e.parts.empty());
		bool ok = true;
		for (const fx::Particle& p : e.parts)
			ok &= near(p.vel.x, 0.4f * radius) && same(p.pos, add(e.feet[p.tag], {0, 0, 0.48f * radius}))
				&& std::hypot(p.aux.x, p.aux.y) <= 0.1f * radius + 1e-6f;
		CHECK(ok);
	}
	// A human (0.9 m): before, every puff was 0.1 at 0.12 m over the ankle, whatever the carrier.
	fx::Emitter human = held(0x204b, 1.0f, at);
	CHECK(fx::update(human, &at) && !near(human.parts[0].vel.x, 0.1f));
}

EI_TEST_CASE(testFxMagic2StartTransform, "fx magic2 start transform") {
	const Vec3 at{6.0f, 6.0f, 1.0f};
	fx::Emitter e = held(0x2051, 1.0f, at);
	CHECK(fx::update(e, &at));
	// Tick 1: the head; the control counts down from 30, the attempts grow 0.4 a tick.
	CHECK(e.cp[0].d == 29 && near(e.cp[0].v6.x, 0.02f) && near(e.cp[0].v6.y, 1.4f) && e.d0 == 1 && e.parts.size() == 1);
	CHECK(e.parts[0].tag == 1 && e.parts[0].life == 4 && e.parts[0].frame == 12 && same(e.parts[0].pos, at) && alphaOf(e.parts[0]) == 0);
	CHECK(fx::update(e, &at) && e.d0 == 2 && e.parts.size() == 3);
	CHECK(e.parts[0].color == fx::White && e.parts[0].size >= 0.032f - 1e-5f && e.parts[0].size <= 0.048f + 1e-5f);
	const fx::Particle& s = e.parts[1];
	CHECK(s.tag == 0 && s.life == 15 && s.frame < 12 && near(len(s.vel), 1.0f) && same(s.pos, add(at, s.vel)) && same(s.aux, mul(s.vel, -1.0f / 18.0f)) && near(s.ext.x, 0.05f));
	const fx::Particle q = e.parts[1];
	CHECK(fx::update(e, &at) && same(e.parts[1].pos, add(q.pos, q.aux)) && alphaOf(e.parts[1]) == 128 && near(e.parts[1].size, 0.05f));
	for (int t = 4; t <= 30; ++t) CHECK(fx::update(e, &at));
	CHECK(e.d0 == 8 && e.hasCarrier && (e.flags & fx::Emit) != 0);
	// Tick 31: released where it is; the stars keep 4 ticks, the head fades x 0.6.
	CHECK(fx::update(e, &at) && !e.hasCarrier && (e.flags & 5u) == 0 && same(e.ofs, at));
	CHECK(e.parts[0].life == 3);
	CHECK(finish(e, &at, 20) == 37 - 31);
}

EI_TEST_CASE(testFxMagic2Bag, "fx magic2 quest bird swarm") {
	// FxTypes.create 0x203c: 100 attempts of 800, flags 3, 80 midge controls.
	const Vec3 at{20.0f, 30.0f, 5.0f};
	fx::Emitter e = held(0x203c, 0.5f, at);
	CHECK(e.texture == "bag" && e.d0 == 100 && e.d8 == 800 && (e.flags & 3u) == 3u && e.cp.size() == 80);
	CHECK(near(e.s, 0.5f, 1e-4f));
	CHECK(fx::update(e, &at));
	// ct_bag restarts each midge within +-0.2 x size of the carrier, 7..9 steps, colour step < 3.
	for (const fx::Control& c : e.cp) {
		CHECK(c.d >= 6 && c.d <= 9 && c.c >= 0 && c.c <= 3);
		CHECK(std::fabs(c.v.x - at.x) <= 0.1f + 0.1f && std::fabs(c.v.z - at.z) <= 0.1f + 0.1f);
	}
	// sp_bag: the first 80 particles are the midges, tagged by their control.
	int midges = 0;
	for (const fx::Particle& p : e.parts) midges += p.tag >= 0 ? 1 : 0;
	CHECK(midges == std::min<int>(int(e.parts.size()), 80));
	for (int t = 0; t < 30; ++t) CHECK(fx::update(e, &at));
	int trail = 0;
	for (const fx::Particle& p : e.parts) {
		if (p.dead) continue;
		if (p.tag < 0) {
			++trail;
			CHECK(p.life >= 1 && p.life <= 5 && p.frame >= 4);
		} else {
			// A midge sits on its control point at 0.15 x size x 0.93^step.
			const fx::Control& c = e.cp[size_t(p.tag)];
			CHECK(same(p.pos, c.v) && p.size <= 0.5f * 0.15f + 1e-5f && p.size >= 0.5f * 0.15f * std::pow(0.93f, 11.0f) - 1e-5f);
		}
	}
	CHECK(trail > 0 && alive(e) > 80);
	// Released: every midge ends its steps with -13 and dies; the trail fades out.
	fx::attach(e, false);
	CHECK(finish(e, nullptr, 40) > 0);
	for (const fx::Control& c : e.cp) CHECK(c.d == -13);
}

EI_TEST_CASE(testFxMagic2FireWall, "fx magic2 fire wall") {
	// FxTypes.create 0x2010: the fire's look, 20 attempts (d8 1500), one control.
	fx::Emitter e = placed(0x2010, 1.0f, {10.0f, 20.0f, 4.0f});
	CHECK(e.texture == "tendrismoke" && !e.additive && e.d0 == 20 && e.d8 == 1500 && e.cp.size() == 1 && e.cc == 88);
	// A 3 m half-wall across y on ground 2 m below the emitter: ct_firewall
	// asks max(6, 3 x 20 / k128) = 60 attempts (at most d8 / 16 = 93).
	e.v130 = {0.0f, 3.0f, 0.0f};
	e.ground = [](float, float y) { return 2.0f + y * 0.01f; };
	CHECK(fx::update(e, nullptr));
	CHECK(e.d0 == 60 && e.parts.size() > 30 && e.parts.size() <= 60);
	// sp_firewall: along the wall within the fire's 0.2 + 0.3 jitter, on the
	// ground there plus the fire's rise (u01 x a110 0.3), and both halves used.
	bool along = true;
	float lo = 1e9f, hi = -1e9f;
	for (const fx::Particle& p : e.parts) {
		const float ground = 2.0f + p.pos.y * 0.01f;
		along &= std::fabs(p.pos.x - 10.0f) <= 0.25f && std::fabs(p.pos.y - 20.0f) <= 3.25f
			&& p.pos.z >= ground - 1e-4f && p.pos.z <= ground + 0.3f + 1e-4f;
		lo = std::min(lo, p.pos.y);
		hi = std::max(hi, p.pos.y);
	}
	CHECK(along && lo < 19.0f && hi > 21.0f);
	// A long wall stops at d8 / 16; a short one keeps 6.
	e.v130 = {0.0f, 9.0f, 0.0f};
	CHECK(fx::update(e, nullptr) && e.d0 == 93);
	e.v130 = {0.1f, 0.0f, 0.0f};
	CHECK(fx::update(e, nullptr) && e.d0 == 6);
	// up_fire: like the fire 0x2003, a wall flame ends at frame 8 (no smoke).
	fx::stop(e);
	CHECK(finish(e, nullptr, 40) > 0);
	bool noSmoke = true;
	fx::Emitter f = placed(0x2010, 1.0f, {0.0f, 0.0f, 0.0f});
	f.v130 = {2.0f, 0.0f, 0.0f};
	for (int t = 0; t < 20; ++t) {
		CHECK(fx::update(f, nullptr));
		for (const fx::Particle& p : f.parts) noSmoke &= p.dead || p.frame <= 8;
	}
	CHECK(noSmoke);
	// _ground_marks: the wall's scorch, a = |v| + h, b = h (h = size / 2 + 0.3), along v.
	const ei::marks::ScorchShape s = ei::marks::wallScorch({0.0f, 3.0f, 0.0f}, 1.0f);
	CHECK(near(s.a, 3.8f) && near(s.b, 0.8f) && near(s.angle, 1.5707964f));
}

EI_TEST_CASE(testFxMagic2Wisp, "fx magic2 wisp stars") {
	// FxTypes.create 0x204d: additive "stun" stars on the figure centre.
	fx::Emitter e;
	CHECK(fx::create(e, 0x204d, 9) && e.texture == "stun" && e.additive && e.flags == 0x13u && e.bone == 0 && e.d0 == 1 && e.d8 == 300);
	// ParticleFx: scale 0.05 / k128, held; the union radius 1.25 m -> a 1 m ball.
	const Vec3 at{5.0f, 6.0f, 2.0f};
	e = held(0x204d, 0.05f, at, 1.0f, 1.25f, 2.0f);
	e.carrierGait = 2;
	CHECK(fx::update(e, &at) && e.parts.size() == 1);
	const fx::Particle first = e.parts[0];
	CHECK(first.color == 0xffffffu && first.frame == 3 && first.life == 20 && near(first.size, 0.0f) && len(sub(first.pos, at)) < 1.0f + 1e-4f
		&& first.ext.x >= 0.7f - 1e-5f && first.ext.x < 1.3f);
	// up_wisp: white, (0.8..1.2) x s x its scale (0.7..1.3), in place; one new star a tick.
	CHECK(fx::update(e, &at) && e.parts.size() == 2);
	const fx::Particle& p = e.parts[0];
	CHECK(p.color == 0xffffffffu && p.size >= 0.8f * 0.05f * first.ext.x - 1e-6f && p.size <= 1.2f * 0.05f * first.ext.x + 1e-6f && same(p.pos, first.pos) && p.life == 19);
	// A star lasts 20 ticks (dead on the 21st update).
	for (int t = 0; t < 19; ++t) CHECK(fx::update(e, &at));
	CHECK(e.parts[0].life == 0 && !e.parts[0].dead);
	CHECK(fx::update(e, &at) && e.parts[0].dead);
	// Running: four stars a tick of 5 ticks each.
	fx::Emitter r = held(0x204d, 0.05f, at, 1.0f, 1.25f, 2.0f);
	r.carrierGait = 3;
	CHECK(fx::update(r, &at) && r.d0 == 4 && r.parts.back().life == 5);
	CHECK(fx::update(r, &at) && r.parts.size() == 5);
	// The carrier's death stops the stars and lets go; they drain away.
	r.carrierDead = true;
	CHECK(fx::update(r, &at) && (r.flags & fx::Emit) == 0 && !r.hasCarrier);
	CHECK(finish(r, nullptr, 30) > 0);
}

EI_TEST_CASE(testFxScriptSources, "fx script particle source names and moves") {
	// FxTypes.NAMES, matched lower-case; an unknown name is no source.
	CHECK(fx::typeByName("Campfire") == 0x2001 && fx::typeByName("smoke") == 0x2004 && fx::typeByName("LIGHTNINGBLAST") == 0x2030);
	CHECK(fx::typeByName("transform") == 0x2052 && fx::typeByName("castinghealing") == 0x202e && fx::typeByName("zoneexit") == 0x2038);
	CHECK(fx::typeByName("") == 0 && fx::typeByName("firewall") == 0 && fx::typeByName("modifier13") == 0);
	// MoveParticleSource: (target - pos) / max(1, ticks) per tick.
	int n = 0;
	const Vec3 step = fx::moveStep({1.0f, 2.0f, 3.0f}, {5.0f, -2.0f, 3.0f}, 4, n);
	CHECK(n == 4 && step.x == 1.0f && step.y == -1.0f && step.z == 0.0f);
	const Vec3 jump = fx::moveStep({1.0f, 2.0f, 3.0f}, {5.0f, -2.0f, 4.0f}, 0, n);
	CHECK(n == 1 && jump.x == 4.0f && jump.y == -4.0f && jump.z == 1.0f);
	fx::moveStep({}, {}, -3, n);
	CHECK(n == 1);
	// ONE_SHOT bursts outlive their dead carrier; the rest stop with it.
	CHECK(fx::oneShot(0x2006) && fx::oneShot(0x2043) && fx::oneShot(0x201b) && fx::oneShot(0x2030));
	CHECK(!fx::oneShot(0x2003) && !fx::oneShot(0x204d) && !fx::oneShot(0x2048) && !fx::oneShot(0x2027) && !fx::oneShot(0x2044));
}

// AUD-be71a6d: a carrier lost without an explicit release (the actor gone, its bone query failed) left the emitter
// reading its local offset as the world position: a campfire held at (40, 50, 5) with offset (0, 0, 0.5) jumped to
// (0, 0, 0.5). It now stays at its last world position, as fx::attach(e, false) leaves it; the release is the control.
EI_TEST_CASE(testFxLostCarrierKeepsPosition, "fx lost carrier keeps its world position") {
	for (const bool explicitRelease : {false, true}) {
		fx::Emitter e;
		CHECK(fx::create(e, 0x2001, 5));
		e.ofs = {0.0f, 0.0f, 0.5f};
		fx::attach(e, true);
		const Vec3 held{40.0f, 50.0f, 5.0f};
		fx::update(e, &held);
		CHECK(std::fabs(e.wp.x - 40.0f) < 1e-4f && std::fabs(e.wp.y - 50.0f) < 1e-4f && std::fabs(e.wp.z - 5.5f) < 1e-4f);
		if (explicitRelease) fx::attach(e, false);
		fx::update(e, nullptr);
		fx::update(e, nullptr);
		CHECK(!e.hasCarrier);
		CHECK(std::fabs(e.wp.x - 40.0f) < 1e-4f && std::fabs(e.wp.y - 50.0f) < 1e-4f && std::fabs(e.wp.z - 5.5f) < 1e-4f);
	}
}

