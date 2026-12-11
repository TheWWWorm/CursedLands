// Magic traps (game/src/game/traps.gd MagicTraps, mob_reader.gd's MAGIC_TRAP
// fields): the .mob record, the map-loader enemy mask and the 55 ms tick.
#include "../EIFormats_traps.h"
#include "ei_test.h"

#include <cstring>

using namespace ei;
using namespace ei::traps;

namespace {
void put32(Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
void putF(Bytes& b, float f) { uint32_t v; std::memcpy(&v, &f, 4); put32(b, v); }
Bytes rec(uint32_t id, const Bytes& body) {
	Bytes b;
	put32(b, id);
	put32(b, uint32_t(body.size() + 8));
	b.insert(b.end(), body.begin(), body.end());
	return b;
}
void add(Bytes& b, const Bytes& more) { b.insert(b.end(), more.begin(), more.end()); }
}  // namespace

EI_TEST_CASE(testMobParticleRecord, "GitHub #270: a PARTICL record (0xDD01) is read: a base torch's flame") {
	Bytes p;
	Bytes id; put32(id, 0x05C60E); add(p, rec(0xDD02, id));
	Bytes pos; putF(pos, 51.12f); putF(pos, 67.68f); putF(pos, 5.02f); add(p, rec(0xDD03, pos));
	add(p, rec(0xDD05, Bytes{'P', 's', 0}));
	add(p, rec(0xDD04, Bytes{'n', 'o', 'n', 'e', 0}));
	Bytes type; put32(type, 0x2001); add(p, rec(0xDD06, type));
	Bytes size; putF(size, 0.4f); add(p, rec(0xDD07, size));
	Mob m = Mob::load(rec(0xB000, rec(0xDD01, p)));
	CHECK(m.particles.size() == 1);
	if (m.particles.size() == 1) {
		const MobParticle& s = m.particles[0];
		CHECK(s.id == 0x05C60E && s.type == 0x2001 && s.size == 0.4f && s.link == "none" && s.name == "Ps");
		CHECK(s.position.x == 51.12f && s.position.y == 67.68f && s.position.z == 5.02f);
	}
	CHECK(m.objects.empty() && m.lights.empty());
}

EI_TEST_CASE(testTrapRecord, "magic trap record") {
	Bytes t;
	Bytes nid; put32(nid, 41); add(t, rec(0xB002, nid));
	Bytes pos; putF(pos, 10); putF(pos, 20); putF(pos, 1.5f); add(t, rec(0xB009, pos));
	Bytes player{2}; add(t, rec(0xB011, player));
	add(t, rec(0xBBAB0002, Bytes{'f', 'i', 'r', 'e', 0}));
	Bytes areas; put32(areas, 2);
	for (float f : {12.f, 22.f, 3.f, 40.f, 40.f, 5.f}) putF(areas, f);
	add(t, rec(0xBBAB0003, areas));
	Bytes targets; put32(targets, 1); putF(targets, 7); putF(targets, 8);
	add(t, rec(0xBBAB0004, targets));
	Bytes interval; put32(interval, uint32_t(-1)); add(t, rec(0xBBAB0005, interval));
	add(t, rec(0xBBAC0005, Bytes{1}));
	Bytes file = rec(0xB000, rec(0xBBAB0000, t));
	Mob m = Mob::load(file);
	CHECK(m.objects.size() == 1);
	if (m.objects.size() != 1) return;
	const MobObject& o = m.objects[0];
	CHECK(o.kind == "MAGIC_TRAP" && o.nid == 41 && o.player == 2 && o.trapSpell == "fire");
	CHECK(o.trapAreas.size() == 2 && near(o.trapAreas[1].x, 40) && near(o.trapAreas[1].z, 5));
	CHECK(o.trapTargets.size() == 1 && near(o.trapTargets[0].x, 7) && near(o.trapTargets[0].y, 8));
	CHECK(o.trapInterval == -1 && o.castOnce);
	CHECK(MobObject().trapInterval == 15 && !MobObject().castOnce);  // the record constructor's defaults

	// The map loader's mask: owner 2's diplomacy row, hostile (2) sides only.
	std::vector<int32_t> dip(1024, 1);
	dip[2 * 32 + 0] = 2;
	dip[2 * 32 + 5] = 2;
	dip[0 * 32 + 2] = 2;  // another row: ignored
	CHECK(enemyMask(2, dip) == ((1u << 0) | (1u << 5)));
	CHECK(enemyMask(2, {}) == 0 && enemyMask(32, dip) == 0 && enemyMask(-1, dip) == 0);
	Trap tr = fromMob(o, dip);
	CHECK(tr.nid == 41 && tr.mask == 0x21 && tr.spell == "fire" && tr.interval == -1 && tr.once && tr.active && tr.timer == 0);
	MobObject unowned = o;
	unowned.player = -1;  // no OBJ_PLAYER: owner 0
	dip[0 * 32 + 3] = 2;
	CHECK(fromMob(unowned, dip).mask == ((1u << 2) | (1u << 3)));
}

EI_TEST_CASE(testTrapTick, "magic trap tick") {
	Trap t;
	t.spell = "fire";
	t.mask = 1u << 0;
	t.areas = {{0, 0, 5}, {3, 0, 5}};
	t.interval = 3;
	std::vector<UnitAt> units = {
		{1, 4, 0, 0, false},   // in both areas: listed twice
		{2, 0, 5, 0, false},   // on the first area's rim (distance == r): out, as 0x5c0bd0 (AUD-1608db6)
		{3, 1, 0, 1, false},   // side 1: not in the mask
		{4, 1, 1, 0, true},    // dead
		{5, 20, 0, 0, false},  // outside
	};
	CHECK(unitsIn(t, units) == std::vector<int64_t>({1, 1}));
	CHECK(inAreas(t, 4, 0) && !inAreas(t, 0, 5) && !inAreas(t, 20, 0));  // _in_areas is strict

	// Interval: the count starts at 0, so the first tick casts; a cast
	// restarts it and it runs down one per tick.
	CHECK(tick(t, units).size() == 2);
	fired(t);
	CHECK(t.timer == 3);
	CHECK(tick(t, units).empty() && t.timer == 2);
	CHECK(tick(t, units).empty() && t.timer == 1);
	CHECK(tick(t, units).size() == 2 && t.timer == 0);
	fired(t);
	// Nobody there: no cast, the count stays at 0 and the next unit is hit at once.
	std::vector<UnitAt> none;
	for (int i = 0; i < 5; ++i) CHECK(tick(t, none).empty());
	CHECK(t.timer == 0 && tick(t, units).size() == 2);
	// Inactive (ActivateTrap 0): the count still runs down, nothing is cast.
	t.timer = 2;
	t.active = false;
	CHECK(tick(t, units).empty() && t.timer == 1 && tick(t, units).empty() && t.timer == 0);
	t.active = true;
	CHECK(tick(t, units).size() == 2);
	// No spell: nothing.
	Trap empty = t;
	empty.spell.clear();
	CHECK(tick(empty, units).empty());

	// On entry: each unit once while it stays; leaving or dying forgets it.
	Trap e;
	e.spell = "fire";
	e.mask = 1;
	e.areas = {{0, 0, 5}};
	e.interval = 0;
	std::vector<UnitAt> in = {{1, 1, 0, 0, false}, {2, 2, 0, 0, false}};
	CHECK(tick(e, in) == std::vector<int64_t>({1, 2}));
	CHECK(tick(e, in).empty());
	in[0].x = 9;  // unit 1 leaves
	CHECK(tick(e, in).empty() && e.seen == std::vector<int64_t>({2}));
	in[0].x = 1;  // and comes back
	CHECK(tick(e, in) == std::vector<int64_t>({1}));
	in[1].dead = true;
	CHECK(tick(e, in).empty() && e.seen == std::vector<int64_t>({1}));
	in.pop_back();  // a removed unit is forgotten too
	CHECK(tick(e, in).empty() && e.seen == std::vector<int64_t>({1}));
	// Inactive: it still forgets, but casts at nobody and remembers nobody new.
	e.active = false;
	in.push_back({7, 0, 0, 0, false});
	CHECK(tick(e, in).empty() && e.seen == std::vector<int64_t>({1}));
	e.active = true;
	CHECK(tick(e, in) == std::vector<int64_t>({7}));
}

EI_TEST_CASE(testTrapRimIsOutside, "AUD-1608db6: a unit on a trap's rim is not admitted, so it is not cast at every tick") {
	Trap t;
	t.spell = "fire";
	t.mask = 1u;
	t.areas = {{0, 0, 5}};
	CHECK(unitsIn(t, {{1, 4, 0, 0, false}}).size() == 1);
	CHECK(unitsIn(t, {{1, 5, 0, 0, false}}).empty());
	CHECK(unitsIn(t, {{1, 6, 0, 0, false}}).empty());
}

// PAR-605b312: AddMob, a merged side quest and an LMP binding take the same non-unit records: a model-less magic trap
// too (AUD-6bb464f fixed AddMob only; the merge paths dropped it).
EI_TEST_CASE(testModelessTrapSetUp, "a model-less magic trap is set up on every map path") {
	MobObject trap;
	trap.kind = "MAGIC_TRAP";
	CHECK(mobObjectSetUp(trap));
	MobObject bare;
	bare.kind = "OBJECT";
	CHECK(!mobObjectSetUp(bare));
	bare.templ = "stst43";
	CHECK(mobObjectSetUp(bare));
	MobObject unit;
	unit.kind = "UNIT";
	unit.templ = "zak";
	CHECK(!mobObjectSetUp(unit));
}
