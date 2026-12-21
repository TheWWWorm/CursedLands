// The selection and order marks and the effect sounds' options
// (EIFormats_marks.h, EIFormats_soundfx.h; game/order_marks.gd OrderMarks,
// game/unit.gd _send_motion_notice, fx_types.gd sp_path / sp_target).
#include "../EIFormats_marks.h"
#include "../EIFormats_soundfx.h"
#include "ei_test.h"

using namespace ei;

namespace {
bool approxEq(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }
}

EI_TEST_CASE(testFootContact, "GH-346 each moving foot plants once across clip and direction changes") {
	CHECK(!marks::walkingStep(0, true));   // idle with a marker
	CHECK(!marks::walkingStep(2, true));   // shake
	CHECK(!marks::walkingStep(4, false));  // turning in place
	CHECK(!marks::walkingStep(5, false));
	CHECK(marks::walkingStep(4, true) && marks::walkingStep(5, true));

	marks::Sole foot{true, 10.0f, 20.0f, 0.08f, 0.15f};
	const Vec2 left{foot.x, foot.y};
	CHECK(!marks::newFootContact(&left, foot));
	foot.angle += 1.6f;
	foot.x += 0.05f;
	CHECK(!marks::newFootContact(&left, foot));  // same paw, restarted near its old centre
	CHECK(marks::newFootContact(nullptr, foot));  // another paw is independent
	foot.x += 0.05f;
	CHECK(marks::newFootContact(&left, foot));  // short moves accumulate
	foot.x = left.x - 0.6f;
	CHECK(marks::newFootContact(&left, foot));  // reverse
}

EI_TEST_CASE(testPrintFacing, "A reversed hind foot leaves a print facing the walker") {
	const marks::Sole foot = marks::sole({{1.f, 2.f, 0.f}, {1.3f, 2.4f, 0.f}}, -1.f, 0.f);
	CHECK(foot.valid && std::sin(foot.angle) < -0.99f);
	for (const Vec2 dir : {Vec2{1, 0}, Vec2{0, -1}, Vec2{-1, 0}, Vec2{0, 1}, Vec2{0.6f, -0.8f}}) {
		marks::Sole mark = foot;
		marks::facePrint(mark, dir.x, dir.y);
		CHECK(approxEq(std::sin(mark.angle), dir.x));
		CHECK(approxEq(-std::cos(mark.angle), dir.y));
		CHECK(mark.x == foot.x && mark.y == foot.y && mark.w == foot.w && mark.h == foot.h);
	}
}

EI_TEST_CASE(testSelectionTriangle, "select_type 1's green triangle") {
	// Facing +y: the apex (0, -5) x s along the backward axis is ahead of the unit.
	const std::vector<Vec3> t = marks::selectionTriangle({10.0f, 20.0f}, {0.0f, 2.0f}, 5.0f);
	CHECK(t.size() == 18);
	const float s = marks::SelSize / 3.0f;
	float maxY = -1e9f, minY = 1e9f;
	bool flat = true;
	for (const Vec3& v : t) {
		maxY = std::max(maxY, v.y);
		minY = std::min(minY, v.y);
		flat = flat && approxEq(v.z, 5.3f);
	}
	CHECK(flat && approxEq(maxY, 20.0f + 5.0f * s) && approxEq(minY, 20.0f - 2.0f * s));
	// The first triangle is outer 0 (3s r + 2s u), inner 4 and inner 3; r is (1, 0) facing +y.
	CHECK(approxEq(t[0].x, 10.0f + 3.0f * s) && approxEq(t[0].y, 20.0f - 2.0f * s));
	CHECK(marks::selectionTriangle({0, 0}, {0, 0}, 0.0f).empty());
	CHECK(marks::SelColor == 0x8000ff00u);
}

EI_TEST_CASE(testOrderNotice, "the order's dots and the target's ring or cross") {
	// A move: dots in the move's colour (green), the ring unless the route ends short.
	marks::Notice n = marks::notice(marks::Move, -1.0f, false, {0, 0}, {10, 0}, {10, 0}, false, false);
	CHECK(n.mode == marks::Move && !n.cross && !n.cutoff);
	n = marks::notice(marks::Move, -1.0f, false, {0, 0}, {10, 0}, {8, 0}, false, false);
	CHECK(n.cross);  // 4 >= 100 x 0.01 (an end 0.5 m short, 0.25 < 1, keeps the ring)
	n = marks::notice(marks::Move, -1.0f, true, {0, 0}, {10, 0}, {0, 0}, false, false);
	CHECK(n.mode == marks::NoDots && n.cross);
	// An attack: in range already no dots and the ring; no route the cross; else by the end.
	n = marks::notice(marks::Attack, 1.5f, false, {0, 0}, {1, 0}, {1, 0}, true, true);
	CHECK(n.mode == marks::NoDots && !n.cross);
	n = marks::notice(marks::Attack, 1.5f, true, {0, 0}, {10, 0}, {0, 0}, false, false);
	CHECK(n.mode == marks::NoDots && n.cross);
	n = marks::notice(marks::Attack, 1.5f, false, {0, 0}, {10, 0}, {9, 0}, false, true);
	CHECK(n.mode == marks::Attack && !n.cross && n.cutoff);
	n = marks::notice(marks::Follow, 2.0f, false, {0, 0}, {10, 0}, {5, 0}, false, false);
	CHECK(n.mode == marks::Follow && n.cross && !n.cutoff);
	CHECK(marks::pathK118(marks::Move) == 1.0f && marks::pathK118(marks::Follow) == 0.0f && marks::pathK118(marks::Attack) == 2.0f);
	CHECK(marks::pathColor(1.0f) == 0x40ff40u && marks::pathColor(0.0f) == 0xb0b0b0u && marks::pathColor(2.0f) == 0xff8028u);
}

// AUD-c78e0fa: unit.gd _ghost_ray / _ghost_in_range. A target in reach behind a wall is not "already in range": the
// notice keeps its dots to a place that sees it, or crosses when the route ends where the strike cannot start.
EI_TEST_CASE(testGhostRay, "the order notice asks the action's ray, not distance alone") {
	using ei::Vec2;
	// A wall along x = 1: any ray crossing it is blocked.
	const auto wall = [](Vec2 from, Vec2 to, float) { return (from.x - 1.0f) * (to.x - 1.0f) > 0.0f; };
	const Vec2 target{2.0f, 0.0f};
	// A weapon attack on a creature: its eye, waived within 10 m² (sqrt 10 m).
	const marks::GhostRay attack = marks::ghostRay(true, target, 1.6f, 0.9f, false, false, target, 0.0f);
	CHECK(attack.on && attack.overlap == 10.0f && attack.z == 1.6f);
	CHECK(marks::ghostInRange({0.0f, 0.0f}, target, 5.0f, attack, wall));  // 4 m² from it: the ray is waived
	CHECK(!marks::ghostInRange({-2.0f, 0.0f}, target, 5.0f, attack, wall));  // 16 m², through the wall
	CHECK(marks::ghostInRange({-2.0f, 0.0f}, target, 5.0f, attack, [](Vec2, Vec2, float) { return true; }));
	CHECK(!marks::ghostInRange({-4.0f, 0.0f}, target, 5.0f, attack, [](Vec2, Vec2, float) { return true; }));  // out of reach
	// The old distance-only rule called both "already in range"; the notice now draws the walk instead.
	const marks::Notice behind = marks::notice(marks::Attack, 5.0f, false, {-2.0f, 0.0f}, target, {1.5f, 3.0f},
		marks::ghostInRange({-2.0f, 0.0f}, target, 5.0f, attack, wall), marks::ghostInRange({1.5f, 3.0f}, target, 5.0f, attack, wall));
	CHECK(behind.mode == marks::Attack && !behind.cross && behind.cutoff);
	// A traced spell on a creature: (radii + 0.3)²; on a place: its ground + 1. Untraced spells and place attacks: none.
	const marks::GhostRay bolt = marks::ghostRay(true, target, 1.6f, 0.9f, true, true, target, 0.0f);
	CHECK(bolt.on && std::abs(bolt.overlap - 1.44f) < 1e-5f);
	CHECK(!marks::ghostInRange({0.0f, 0.0f}, target, 5.0f, bolt, wall));  // 4 m² is past 1.44: the ray counts
	const marks::GhostRay place = marks::ghostRay(false, {}, 0.0f, 0.0f, true, true, {3.0f, 1.0f}, 2.5f);
	CHECK(place.on && place.point.x == 3.0f && place.z == 3.5f && place.overlap == 0.0f);
	CHECK(!marks::ghostRay(true, target, 1.6f, 0.9f, true, false, target, 0.0f).on);
	CHECK(!marks::ghostRay(false, {}, 0.0f, 0.0f, false, false, target, 0.0f).on);
	CHECK(marks::ghostInRange({-2.0f, 0.0f}, target, 5.0f, marks::GhostRay{}, wall));
}

EI_TEST_CASE(testGhostDots, "show_path's ghost dots along a route") {
	// 10 m: 40 ticks of 0.25 m, 41 dots from the start to the end.
	const std::vector<Vec2> route = {{0, 0}, {6, 0}, {6, 4}};
	std::vector<Vec2> d = marks::ghostDots(route, -1.0f);
	CHECK(d.size() == 41 && approxEq(d[0].x, 0.0f) && approxEq(d[1].x, 0.25f) && approxEq(d[40].x, 6.0f) && approxEq(d[40].y, 4.0f));
	CHECK(approxEq(d[24].x, 6.0f) && approxEq(d[28].y, 1.0f));  // round the corner
	// The cutoff at the action's contact: floor(3.1 / 0.25) = 12 ticks.
	d = marks::ghostDots(route, 3.1f);
	CHECK(d.size() == 13 && approxEq(d.back().x, 3.0f));
	// A long route keeps 2,500 dots over the whole of it.
	d = marks::ghostDots({{0, 0}, {1000, 0}}, -1.0f);
	CHECK(int(d.size()) == marks::MaxDots && approxEq(d.back().x, 1000.0f, 1e-2f));
	CHECK(marks::ghostDots({}, -1.0f).empty() && marks::ghostDots({{3, 3}}, -1.0f).size() == 1);
	// The contact: the first point within reach of the target.
	CHECK(approxEq(marks::reachCutoff(route, {6, 4}, 1.0f), 9.0f, 0.13f));
	CHECK(approxEq(marks::reachCutoff(route, {50, 50}, 1.0f), 10.0f));
}

EI_TEST_CASE(testRaisedOrderMark, "path dots follow a bridge above water and still fade under water off its edge") {
	fx::Emitter e;
	CHECK(fx::create(e, 0x2039, 3));
	e.path = {{0.0f, 0, -1.0f}, {0.25f, 0, 1.0f}, {0.5f, 0, -1.0f}};
	e.pathHasSurfaceHeights = true;
	e.k11c = 2.0f;
	e.ground = [](float, float) { return -1.0f; };
	e.water = [](float, float) { return 0.0f; };
	CHECK(fx::update(e, Vec3{}) && fx::update(e, Vec3{}));
	CHECK(e.parts.size() == 3);
	CHECK(approxEq(e.parts[1].pos.z, 1.15f) && (e.parts[1].color >> 24) > 0u);
	CHECK(approxEq(e.parts[0].pos.z, -0.85f) && (e.parts[0].color >> 24) == 0u);
	CHECK(approxEq(e.parts[2].pos.z, -0.85f) && (e.parts[2].color >> 24) == 0u);
}

EI_TEST_CASE(testOrderMarkFx, "the path dots 0x2039 and the target marks 0x203a / 0x203b") {
	fx::Emitter e;
	CHECK(fx::create(e, 0x2039, 3) && e.texture == "shapechange" && e.d0 == 2500 && e.cp.empty());
	for (int i = 0; i < 5; ++i) e.path.push_back({float(i) * 0.25f, 0.0f, 0.0f});
	e.path.push_back(e.path.back());  // a repeat is skipped
	e.k118 = 1.0f;
	e.k11c = float(e.path.size() - 1);
	e.ground = [](float, float) { return 2.0f; };
	CHECK(fx::update(e, Vec3{0, 0, 2}));
	CHECK(e.parts.size() == 5 && e.cp.size() == 1 && e.cp[0].c == 0x40ff40);
	CHECK(approxEq(e.parts[0].pos.z, 2.15f) && e.parts[0].size == 0.07f && e.parts[0].frame == 15);
	// One burst: the second tick stops the emission; the nearest dots fade first.
	CHECK(fx::update(e, Vec3{0, 0, 2}) && (e.flags & fx::Emit) == 0 && e.parts.size() == 5);
	CHECK(e.parts[0].life < e.parts[4].life && (e.parts[4].color >> 24) == 255u);
	int ticks = 0;
	while (fx::update(e, Vec3{0, 0, 2}) && ticks < 40) ++ticks;
	CHECK(ticks < 20);
	// Under the water a dot is hidden.
	fx::Emitter w;
	fx::create(w, 0x2039, 3);
	w.path = {{0, 0, 0}, {0.25f, 0, 0}};
	w.k11c = 1.0f;
	w.water = [](float, float) { return 1.0f; };
	fx::update(w, Vec3{});
	fx::update(w, Vec3{});
	CHECK(w.parts.size() == 2 && (w.parts[0].color >> 24) == 0u);
	// The retired path_through (no depth test): under the water at THROUGH_ALPHA (0.6) of its alpha instead.
	fx::Emitter wt;
	fx::create(wt, 0x2039, 3);
	wt.path = w.path;
	wt.k11c = 1.0f;
	wt.water = w.water;
	wt.through = true;
	fx::Emitter dry;
	fx::create(dry, 0x2039, 3);
	dry.path = w.path;
	dry.k11c = 1.0f;
	for (int i = 0; i < 2; ++i) {
		fx::update(wt, Vec3{});
		fx::update(dry, Vec3{});
	}
	CHECK(wt.parts.size() == 2 && dry.parts.size() == 2 && (dry.parts[0].color >> 24) > 0u
		&& int(wt.parts[0].color >> 24) == int(std::lround(float(dry.parts[0].color >> 24) * fx::ThroughAlpha)));
	CHECK(fx::throughType(0x2039) && fx::throughType(0x203b) && !fx::throughType(0x2041) && fx::throughAlpha(200, false) == 0 && fx::throughAlpha(200, true) == 120);
	// The green ring: 128 dots growing out x 1.05 a tick, kept 0.1 above the ground.
	fx::Emitter r;
	CHECK(fx::create(r, 0x203a, 3) && r.d0 == 0x80 && r.cp[0].c == 0x40ff40);
	r.ground = [](float, float) { return 1.0f; };
	CHECK(fx::update(r, Vec3{5, 5, 1}) && r.parts.size() == 0x80);
	CHECK(fx::update(r, Vec3{5, 5, 1}) && (r.flags & fx::Emit) == 0 && r.parts.size() == 0x80);
	const fx::Particle& p = r.parts[0];
	CHECK(approxEq(p.pos.z, 1.1f) && approxEq(p.pos.y, 5.1f) && approxEq(p.size, 0.07f) && (p.color & 0xffffffu) == 0x40ff40u);
	// A target on a bridge deck 3 m over the ground (GitHub #129): the ring lies on the deck, not under it.
	fx::Emitter deck;
	CHECK(fx::create(deck, 0x203a, 3));
	deck.ground = r.ground;
	deck.pathHasSurfaceHeights = true;
	CHECK(fx::update(deck, Vec3{5, 5, 4}) && fx::update(deck, Vec3{5, 5, 4}));
	CHECK(deck.parts.size() == 0x80 && approxEq(deck.parts[0].pos.z, 4.1f) && approxEq(deck.parts[64].pos.z, 4.1f));
	// Over water under the deck the ring stays visible: it is on the deck, above the water.
	fx::Emitter over;
	CHECK(fx::create(over, 0x203a, 3));
	over.ground = r.ground;
	over.water = [](float, float) { return 2.0f; };
	over.pathHasSurfaceHeights = true;
	CHECK(fx::update(over, Vec3{5, 5, 4}) && fx::update(over, Vec3{5, 5, 4}));
	CHECK(approxEq(over.parts[0].pos.z, 4.1f) && (over.parts[0].color >> 24) > 0u);
	// The red cross: the ring and four diagonal lines of 32.
	fx::Emitter x;
	CHECK(fx::create(x, 0x203b, 3) && x.d0 == 0x100 && x.cp[0].c == 0xff4040);
	fx::update(x, Vec3{});
	CHECK(x.parts.size() == 0x100);
	int ticksX = 0;
	while (fx::update(x, Vec3{}) && ticksX < 20) ++ticksX;
	CHECK(ticksX <= 8);
}

EI_TEST_CASE(testMarksStandOnWater, "GH-248: order dots and the target on a wading route stand on the water surface") {
	CHECK(ei::marks::markSurface(1.0f, -INFINITY) == 1.0f);
	CHECK(ei::marks::markSurface(1.0f, 1.4f) == 1.4f);
	CHECK(ei::marks::markSurface(2.0f, 1.4f) == 2.0f);  // a bank or a bridge deck over the water keeps its height
}

EI_TEST_CASE(testSoundOptions, "reverse_stereo's channel swap and cave_echo's reverb") {
	float st[6] = {1, 2, 3, 4, 5, 6};
	soundfx::swapChannels(st, 3, 2);
	CHECK(st[0] == 2 && st[1] == 1 && st[4] == 6 && st[5] == 5);
	float s8[8] = {0, 1, 2, 3, 4, 5, 6, 7};
	soundfx::swapChannels(s8, 1, 8);
	CHECK(s8[0] == 1 && s8[1] == 0 && s8[2] == 2 && s8[3] == 3 && s8[4] == 5 && s8[5] == 4 && s8[6] == 7 && s8[7] == 6);
	float quad[4] = {1, 2, 3, 4};
	soundfx::swapChannels(quad, 1, 4);
	CHECK(quad[0] == 2 && quad[1] == 1 && quad[2] == 4 && quad[3] == 3);  // the surround pair too (AUD-90ad978)
	float mono[2] = {1, 2};
	soundfx::swapChannels(mono, 2, 1);
	CHECK(mono[0] == 1 && mono[1] == 2);
	const soundfx::Reverb rv = soundfx::caveReverb();
	CHECK(rv.wet == 0.3f && rv.dry == 1.0f && rv.decaySeconds == 3.0f && rv.reflectionsDelay == 0.1f);
	CHECK(soundfx::reverbOn(true, 1) && !soundfx::reverbOn(true, 0) && !soundfx::reverbOn(false, 1));
}

EI_TEST_CASE(testGhostSplineDots, "show_path's dots follow the unit's motion spline, not the cell-by-cell route (CL-178)") {
	// A flat open board and a course of about 27 degrees: the route has one point a cell, alternating straight and
	// diagonal steps, so straight lines between them jag; the motion spline the unit walks does not.
	nav::CellSource s;
	s.quadsX = s.quadsY = 32;
	s.vertexWidth = 33;
	s.maxAltitude = 51.1;
	s.heights.assign(size_t(33 * 33), 0.0f);
	s.costOf.fill(2);
	s.ground.assign(size_t(32 * 32), 0);
	nav::Grid grid;
	CHECK(grid.build(s, {}));
	nav::PathQuery q;
	q.from = {3.25f, 3.25f};
	q.to = {23.25f, 13.25f};
	q.cls = nav::WalkClass;
	q.facing = std::atan2(10.0, 20.0);
	const nav::PathResult route = grid.findPath(q);
	CHECK(route.path.size() > 10);
	if (route.path.size() <= 10) return;
	const nav::MotionRecord record = grid.motionRecord(q.from, route.path, q.cls);
	CHECK(!record.cells.empty() && record.cells.size() == record.values.size());
	const nav::Spline spline = marks::ghostSpline(q.from, route.path.back(), record, q.facing);
	const std::vector<Vec2> dots = marks::ghostSplineDots(spline, 1e6);
	CHECK(dots.size() > 40);
	// Distance from the straight course start-end.
	const auto off = [&](Vec2 p) {
		const double dx = route.path.back().x - q.from.x, dy = route.path.back().y - q.from.y;
		return std::fabs((p.x - q.from.x) * dy - (p.y - q.from.y) * dx) / std::sqrt(dx * dx + dy * dy);
	};
	double splineOff = 0.0, lineOff = 0.0;
	for (const Vec2& p : dots) splineOff = std::max(splineOff, off(p));
	std::vector<Vec2> polyline{q.from};
	polyline.insert(polyline.end(), route.path.begin(), route.path.end());
	for (const Vec2& p : marks::ghostDots(polyline, -1.0f)) lineOff = std::max(lineOff, off(p));
	CHECK(splineOff < 0.2 && splineOff < lineOff);
	CHECK(approxEq(dots.front().x, q.from.x, 0.01f) && approxEq(dots.back().x, route.path.back().x, 0.05f) && approxEq(dots.back().y, route.path.back().y, 0.05f));
	// The cutoff: the first five-tick sample within 3 m of the end, and the dots stop there.
	const Vec2 end = route.path.back();
	const double cut = marks::ghostCutoffTicks(spline, [&](Vec2 p) { return marks::dist2(p, end) <= 9.0f; });
	CHECK(cut > 0.0 && std::fmod(cut, 5.0) == 0.0 && marks::dist2(spline.sample(cut).p, end) <= 9.0f && marks::dist2(spline.sample(cut - 5.0).p, end) > 9.0f);
	const std::vector<Vec2> cutDots = marks::ghostSplineDots(spline, cut);
	CHECK(cutDots.size() == size_t(cut) + 1);
	// No record (Recast): no spline dots.
	CHECK(marks::ghostSplineDots(marks::ghostSpline(q.from, end, nav::MotionRecord{}, 0.0), 1e6).empty());
}

EI_TEST_CASE(testGhostDotsWalkTheRouteOnce, "marks a long polyline ghost walks its segments once (AUD-783e8d2)") {
    using namespace ei::marks;
    // 1,024 segments of a zig-zag (0.3-0.9 m long), a zero-length one among them.
    std::vector<Vec2> route{{0.0f, 0.0f}};
    for (int i = 1; i <= 1024; ++i) {
        const Vec2 p = route.back();
        route.push_back(i == 500 ? p : Vec2{p.x + 0.3f + 0.6f * float(i % 3) / 2.0f, p.y + (i % 2 ? 0.4f : -0.35f)});
    }
    int visits = 0;
    const std::vector<Vec2> dots = ghostDots(route, -1.0f, &visits);
    const float l = routeLength(route);
    CHECK(!dots.empty());
    // The points along the route, against an exact (double) walk from the first segment for each dot; before,
    // each dot walked the route from the start in float.
    auto exact = [&route](double d) {
        for (size_t i = 1; i < route.size(); ++i) {
            const double seg = std::sqrt(double(dist2(route[i - 1], route[i])));
            if (d <= seg && seg > 0.0) {
                const double t = d / seg;
                return Vec2{float(route[i - 1].x + (route[i].x - route[i - 1].x) * t), float(route[i - 1].y + (route[i].y - route[i - 1].y) * t)};
            }
            d -= seg;
        }
        return route.back();
    };
    float worst = 0.0f, alongWorst = 0.0f;
    const float last = std::ceil(l / GhostStep);
    const int steps = int(dots.size()) - 1;
    for (int i = 0; i <= steps; ++i) {
        const float t = steps > 0 ? last * float(i) / float(steps) : 0.0f;
        const float d = std::min(l, t * GhostStep);
        worst = std::max(worst, std::sqrt(dist2(exact(d), dots[size_t(i)])));
        alongWorst = std::max(alongWorst, std::sqrt(dist2(exact(d), along(route, d))));
    }
    CHECK(worst < 2e-3f);
    CHECK(worst <= alongWorst + 1e-4f);  // no worse than the old float walk
    // Each dot measures its own segment again and moves on: at most dots + segments, not dots x segments / 2.
    CHECK(visits <= int(dots.size()) + int(route.size()));
    CHECK(visits > 1024);
    // The cutoff sweep too, and it finds the same first contact.
    const Vec2 goal = route[700];
    int cutVisits = 0;
    const float cut = reachCutoff(route, goal, 1.5f, &cutVisits);
    float expected = l;
    for (float d = 0.0f; d < l; d += GhostStep * 0.5f)
        if (dist2(along(route, d), goal) <= 1.5f * 1.5f) { expected = d; break; }
    CHECK(std::abs(cut - expected) <= GhostStep * 0.5f + 1e-4f);  // the same contact, to one sweep step
    CHECK(cutVisits <= int(cut / (GhostStep * 0.5f)) + 2 + int(route.size()));
    // The end of the route and an empty one.
    CHECK(std::sqrt(dist2(dots.back(), route.back())) < 1e-3f);
    CHECK(ghostDots({}, -1.0f).empty());
}

EI_TEST_CASE(testHiddenFootprints, "an unseen walker's prints are made hidden and revealed by the party's sight (PAR-719e62a)") {
    using ei::marks::StepPrint;
    // A seen walker: shown, on screen or not (before: none off screen).
    CHECK(ei::marks::stepPrint(true, true, true, true) == StepPrint::Shown);
    CHECK(ei::marks::stepPrint(true, false, true, true) == StepPrint::Shown);
    // An unseen walker the client knows: hidden (before: none).
    CHECK(ei::marks::stepPrint(false, false, true, true) == StepPrint::Hidden);
    CHECK(ei::marks::stepPrint(false, true, true, true) == StepPrint::Hidden);
    // Beyond the relevance radius, or with no eyes: as before.
    CHECK(ei::marks::stepPrint(false, false, false, true) == StepPrint::None);
    CHECK(ei::marks::stepPrint(true, true, false, false) == StepPrint::Shown);
    CHECK(ei::marks::stepPrint(true, false, true, false) == StepPrint::None);
    CHECK(ei::marks::stepPrint(false, true, true, false) == StepPrint::None);
    // Revealed within scale x range, inclusive.
    CHECK(ei::marks::printRevealed(3, 4, 0.5f, 10));
    CHECK(!ei::marks::printRevealed(3, 4.1f, 0.5f, 10));
    CHECK(ei::marks::printRevealed(0, 0, 0, 0));
}
