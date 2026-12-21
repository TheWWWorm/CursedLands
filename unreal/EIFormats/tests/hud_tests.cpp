// The battle HUD's corner dials (game/src/ui/hud_dial.gd HudDial) against
// values worked out by hand from the GDScript.
#include "../EIFormats_hud.h"
#include "ei_test.h"
#include <cmath>

using namespace ei;

EI_TEST_CASE(testActionStripPlate, "action strip's bevelled figure, as ActionStrip._plate") {
	// Bottom cell's outer corner: the turned (-0.8922, -0.8922), z 40, cell centre (20, 490).
	const auto cell = ei::hud::stripPlate(0, false);
	CHECK(cell.size() == 30);
	CHECK(std::fabs(cell[0].x - 38.52672f) < 1e-2f);
	CHECK(std::fabs(cell[0].y - 508.52672f) < 1e-2f);
	// Upright: the picture's top is at the top of the screen, in Unreal's unflipped texture.
	CHECK(cell[0].u == 1.0f && cell[0].v == 0.0f);
	// The raised inner face stands nearer: its corner is drawn inside the outer one, with
	// the picture's bevel band between them. A flat tile has no such corner.
	CHECK(std::fabs(cell[2].x - 36.99277f) < 1e-2f);
	CHECK(std::fabs(cell[2].y - 507.88336f) < 1e-2f);
	CHECK(std::fabs(cell[2].u - 0.96408f) < 1e-5f && std::fabs(cell[2].v - (1.0f - 0.96408f)) < 1e-5f);
	CHECK(cell[2].x < cell[0].x && cell[2].y < cell[0].y);
	// The next cell up, picked: 1.15 and 40 points higher (corner 6 is the turned +x +y).
	const auto picked = ei::hud::stripPlate(1, true);
	float low = 1e9f, high = -1e9f;
	for (const auto& v : picked) { low = std::min(low, v.x); high = std::max(high, v.x); }
	CHECK(std::fabs(low - -1.30573f) < 1e-2f);
	float top = 1e9f;
	for (const auto& v : picked) top = std::min(top, v.y);
	CHECK(std::fabs(top - 428.69427f) < 1e-2f);
}

EI_TEST_CASE(testHudDialLayout, "hud dial layout, hits and timing") {
	const float pi = 3.14159265f;
	// 80 of the 800 x 600 screen's units.
	CHECK(hud::dialSize(1080) == 144 && hud::dialSize(1440) == 192 && hud::dialSize(720) == 96 && hud::dialSize(2160) == 288);
	// The sun mid-quadrant at noon, half a turn back at midnight.
	CHECK(near(hud::ringAngle(12), pi / 4) && near(hud::ringAngle(0), pi / 4 - pi) && near(hud::ringAngle(18), pi / 4 + pi / 2));
	// Hits from the corner (x mirrored, y up): inner within 32, outside 80 or below.
	CHECK(hud::dialHit(hud::DialKind::Move, 10, -10, 1) == -1 && hud::dialHit(hud::DialKind::Move, 90, 0, 1) == -2);
	CHECK(hud::dialHit(hud::DialKind::Move, 10, 10, 1) == -2 && hud::dialHit(hud::DialKind::Move, 70, -5, 1) == 0);
	CHECK(hud::dialHit(hud::DialKind::Move, 50, -50, 1) == 2 && hud::dialHit(hud::DialKind::Move, 5, -70, 1) == 3);
	CHECK(hud::dialHit(hud::DialKind::Move, 100, -100, 2) == 2 && hud::dialHit(hud::DialKind::Move, 100, -100, 1) == -2);
	CHECK(hud::dialHit(hud::DialKind::Clock, -50, -50, 1) == 1 && hud::dialHit(hud::DialKind::Clock, -70, -5, 1) == 0 && hud::dialHit(hud::DialKind::Clock, -5, -70, 1) == 2);
	// Tips: move 10500 inner, 10501..10504; clock 10401 inner, 10400 / 10402 / 10403.
	CHECK(hud::tipId(hud::DialKind::Move, -1) == 10500 && hud::tipId(hud::DialKind::Move, 3) == 10504 && hud::tipId(hud::DialKind::Move, -2) == -1);
	CHECK(hud::tipId(hud::DialKind::Clock, -1) == 10401 && hud::tipId(hud::DialKind::Clock, 0) == 10400 && hud::tipId(hud::DialKind::Clock, 2) == 10403);
	// One value for the selection, -2 mixed, -1 none.
	CHECK(hud::common({}) == -1 && hud::common({2, 2}) == 2 && hud::common({2, 3}) == -2 && hud::common({1, 1, 0}) == -2);
	// Timing: the phase by real seconds mod 1; the hands 0.5 rad/s, 1 accelerated, none paused.
	hud::DialState c;
	c.kind = hud::DialKind::Clock;
	c.selected = 1;
	hud::advance(c, 0.2f);
	CHECK(near(c.phase, 0.2f) && near(c.theta, 0.1f));
	c.selected = 2;
	hud::advance(c, 0.9f);
	CHECK(near(c.phase, 0.1f) && near(c.theta, 1.0f - pi / 6));
	c.selected = 0;
	const float held = c.theta;
	hud::advance(c, 0.3f);
	CHECK(c.theta == held && near(c.phase, 0.4f));
	hud::DialState m;
	hud::advance(m, 0.5f);
	CHECK(m.theta == 0 && near(m.phase, 0.5f));
}

EI_TEST_CASE(testHudDialDrawing, "hud dial triangles") {
	const float pi = 3.14159265f;
	// Move: four sectors (the selected one at full brightness) and the 16-step disc.
	hud::DialState m;
	m.selected = 2;
	m.aggression = 0;
	std::vector<hud::Tri> f = hud::dialFace(m, 0, 144, 1.8f);
	CHECK(f.size() == 20 && f[2].a.shade == 1.0f && f[0].a.shade == 0.7f && f[3].b.shade == 0.7f);
	CHECK(near(f[0].a.u, 2 / 256.0f) && near(f[0].a.v, 2 / 256.0f) && near(f[0].b.x, 144) && near(f[0].b.y, 144));
	// The defensive disc samples the shield at 88, 254.
	CHECK(near(f[4].a.u, 88 / 256.0f) && near(f[4].a.x, 0) && near(f[4].a.y, 144));
	// The pointer on sector 2 (5 pi / 16) at radius 73, its tip to the centre.
	std::vector<hud::Tri> p = hud::dialMarks(m, 0, 144, 1.8f);
	CHECK(p.size() == 1 && near(p[0].a.x, std::cos(5 * pi / 16) * 73 * 1.8f, 1e-3f) && near(p[0].a.y, 144 - std::sin(5 * pi / 16) * 73 * 1.8f, 1e-3f));
	CHECK(near(p[0].a.u, 104 / 256.0f) && near(p[0].a.v, (256 - 19) / 256.0f));
	m.selected = -2;
	CHECK(hud::dialMarks(m, 0, 144, 1.8f).empty());
	// Clock: three 16-step discs; the scroll pulses (cos(2 pi phase) x 0.3 + 0.7); paused, the ring at 1.4 - f.
	hud::DialState c;
	c.kind = hud::DialKind::Clock;
	c.selected = 1;
	c.pulse = true;
	c.phase = 0.5f;
	f = hud::dialFace(c, 1920, 1080, 1.8f);
	CHECK(f.size() == 48 && f[0].a.shade == 1.0f && f[16].a.shade == 1.0f && near(f[32].a.shade, 0.4f));
	CHECK(near(f[0].b.x, 1920, 1e-3f) && near(f[0].b.y, 1080 - 144, 1e-3f) && near(f[15].c.x, 1920 - 144, 1e-3f));
	c.selected = 0;
	c.pulse = false;
	c.phase = 0.0f;
	f = hud::dialFace(c, 1920, 1080, 1.8f);
	CHECK(near(f[16].a.shade, 0.4f) && f[32].a.shade == 1.0f);
	// The sky ring turned by its angle: the first rim point samples (174 + cos(pi/2 + r) x 65, 81 - sin(pi/2 + r) x 65).
	c.ringAngle = 0.3f;
	f = hud::dialFace(c, 1920, 1080, 1.8f);
	CHECK(near(f[16].b.u, (174 + std::cos(pi / 2 + 0.3f) * 65) / 256.0f, 1e-4f) && near(f[16].b.v, (256 - (81 - std::sin(pi / 2 + 0.3f) * 65)) / 256.0f, 1e-4f));
	// Paused: the pause pointer blinks (shown past half the phase); the four hands always.
	c.phase = 0.2f;
	CHECK(hud::dialMarks(c, 1920, 1080, 1.8f).size() == 4);
	c.phase = 0.7f;
	const std::vector<hud::Tri> marks = hud::dialMarks(c, 1920, 1080, 1.8f);
	CHECK(marks.size() == 5 && near(marks[4].a.x, 1920 + std::cos(pi - pi / 12) * 73 * 1.8f, 1e-3f));
	// A hand: the gold triangle's atlas points unflipped; it sits at the rim
	// (pivot 30 units out) and its apex leans back towards the corner.
	CHECK(near(marks[0].a.u, 253.5f / 256.0f) && near(marks[0].b.v, 227.1f / 256.0f));
	const std::vector<float> a = hud::arrow(800, 570, 0, 0.4f);
	CHECK(a.size() == 6 && a[3] > a[1] && a[3] > a[5] && a[0] > a[2] && a[2] > a[4]);
}

EI_TEST_CASE(testHudPartyFaces, "hud party face cells") {
	// _cell: 56 x 90 at y 510, centred on 400; the face inside (587 - y - 5 high).
	const hud::Rect c0 = hud::faceCell(0, 1), c2 = hud::faceCell(2, 3);
	CHECK(c0.x == 372 && c0.y == 510 && c0.w == 56 && c0.h == 90 && c2.x == 428);
	const hud::Rect f = hud::faceRect(c0);
	CHECK(f.x == 375 && f.y == 513 && f.w == 50 && f.h == 72);
	// The layout centred, bottom on the screen's bottom, k = h / 600.
	hud::Layout l;
	l.width = 1920;
	l.height = 1080;
	CHECK(near(l.x(372), 909.6f) && near(l.y(510), 918) && near(l.y(600), 1080));
	CHECK(hud::faceAt(l, 3, 960, 1000) == 1 && hud::faceAt(l, 3, 960, 900) == -1 && hud::faceAt(l, 3, 850, 1000) == 0);
	// Bars cut to their fraction: health at y 587, UV 9,9 64 f x 13 (flipped atlas rows).
	std::vector<hud::Tri> t = hud::faceCellParts(l, c0, 0.5f, 0.0f, false, false);
	CHECK(t.size() == 2 && near(t[0].a.x, l.x(375)) && near(t[0].b.x, l.x(400)) && near(t[0].a.y, l.y(587)));
	CHECK(near(t[0].a.u, 9 / 256.0f) && near(t[0].b.u, 41 / 256.0f) && near(t[0].a.v, 247 / 256.0f) && near(t[0].c.v, 234 / 256.0f));
	CHECK(hud::faceCellParts(l, c0, 0.0f, 0.0f, false, false).empty());
	// Stamina at 592 (UV 9,35); the frame's four strips; the camera marker 20 px at y 478.
	t = hud::faceCellParts(l, c0, 1.0f, 0.25f, true, true);
	CHECK(t.size() == 2 + 2 + 8 + 2 && near(t[2].a.y, l.y(592)) && near(t[2].a.v, (256 - 35) / 256.0f));
	// The top strip (left to right): from - d is its lower edge at y 513 (1.5 + 1.5 inside), uv 27,96 there.
	CHECK(near(t[4].a.x, l.x(372)) && near(t[4].a.y, l.y(513)) && near(t[4].a.u, 27 / 256.0f) && near(t[4].a.v, 160 / 256.0f));
	CHECK(near(t[12].a.x, l.x(390)) && near(t[12].a.y, l.y(478)) && near(t[12].a.u, 34 / 256.0f));
	// The interface camera: the screen centre straight ahead; corners at K x z.
	const hud::CamPoint mid = hud::interfacePoint(400, 300, 7), corner = hud::interfacePoint(800, 600, 1);
	CHECK(near(mid.x, 0) && near(mid.y, 0) && mid.z == 7 && near(corner.x, hud::InterfaceK) && near(corner.y, 0.75f * hud::InterfaceK));
	// The off-axis view of the face rect: its corners at ndc -+1 at any depth, its centre at 0.
	const hud::Frustum fr = hud::frustum(f);
	const hud::CamPoint tl = hud::interfacePoint(f.x, f.y, 7), br = hud::interfacePoint(f.x + f.w, f.y + f.h, 3);
	CHECK(near(tl.x / tl.z * fr.sx - fr.ox, -1.0f, 1e-4f) && near(-(tl.y / tl.z) * fr.sy + fr.oy, 1.0f, 1e-4f));
	CHECK(near(br.x / br.z * fr.sx - fr.ox, 1.0f, 1e-4f) && near(-(br.y / br.z) * fr.sy + fr.oy, -1.0f, 1e-4f));
	CHECK(near(fr.sx, 1.0f / (25 * 0.0025f * hud::InterfaceK)) && near(fr.ox, 0.0f, 1e-5f));
}

EI_TEST_CASE(testHudFaceExpressions, "hud face expressions and head motion") {
	const float pi = 3.14159265f;
	// A health drop: pain for 2 s and the red flash from 200 / 255 fading over 1 s.
	hud::FaceState s;
	CHECK(hud::updateExpression(s, 30, 50, 50, 0.016f) == 0 && hud::flashAlpha(s) == 0);
	CHECK(hud::updateExpression(s, 25, 50, 50, 0.016f) == 'c' && hud::flashAlpha(s) == 200);
	CHECK(hud::updateExpression(s, 25, 50, 50, 0.5f) == 'c' && hud::flashAlpha(s) == 100);
	CHECK(hud::updateExpression(s, 25, 50, 50, 0.6f) == 'c' && hud::flashAlpha(s) == 0);
	CHECK(hud::updateExpression(s, 25, 50, 50, 1.0f) == 0);
	// Healing shows nothing; under 25 % stamina (or no stamina) the face is tired.
	CHECK(hud::updateExpression(s, 30, 50, 50, 0.1f) == 0 && hud::updateExpression(s, 30, 12, 50, 0.1f) == 'b');
	CHECK(hud::updateExpression(s, 30, 0, 0, 0.1f) == 'b' && hud::updateExpression(s, 30, 12.5f, 50, 0.1f) == 0);
	// The Kill acknowledgement smiles for 4 s, over tiredness; pain replaces it.
	const hud::FaceRandom r;
	hud::acknowledgeFace(s, 0x30, r);
	CHECK(hud::updateExpression(s, 30, 5, 50, 3.9f) == 'a' && hud::updateExpression(s, 30, 5, 50, 0.2f) == 'b');
	hud::acknowledgeFace(s, 0x30, r);
	CHECK(hud::updateExpression(s, 20, 50, 50, 0.1f) == 'c');
	// Refusals 0x0b..0x15 shake, orders 1..8 nod, others nothing.
	hud::FaceState m;
	hud::acknowledgeFace(m, 0x0b, r);
	CHECK(m.motion == hud::FaceMotion::Shake);
	m = {};
	hud::acknowledgeFace(m, 0x16, r);
	hud::acknowledgeFace(m, 0x0a, r);
	CHECK(m.motion == hud::FaceMotion::None && hud::orderNods(1) && hud::orderNods(8) && !hud::orderNods(0) && !hud::orderNods(9));
	// A nod: after its delay one hump of +-pi / 20 about x over pi / 5 s.
	hud::FaceRandom late;
	late.delay = 1.0f;
	hud::beginMotion(m, hud::FaceMotion::Nod, late);
	CHECK(near(m.motionT, -0.3f));
	const float never = 1.0f;  // no idle look starts
	hud::Quat q = hud::updateHead(m, false, 0.3f + pi / 10.0f, never, r);
	CHECK(near(q.w, std::cos(pi / 40.0f), 1e-4f) && near(q.x, std::sin(pi / 40.0f), 1e-4f) && near(q.y, 0.0f));
	q = hud::updateHead(m, false, pi / 10.0f + 0.01f, never, r);
	CHECK(m.motion == hud::FaceMotion::None && near(q.w, 1.0f));
	// A shake turns about y; it is a full sine over 2 pi / 5 s.
	hud::beginMotion(m, hud::FaceMotion::Shake, r);
	q = hud::updateHead(m, false, pi / 10.0f, never, r);
	CHECK(near(q.y, std::sin(pi / 40.0f), 1e-4f) && near(q.x, 0.0f) && m.motion == hud::FaceMotion::Shake);
	// An idle look starts with probability dt / 3, eases to its turn and back.
	hud::FaceState l;
	hud::FaceRandom side;
	side.yaw = 1.0f;
	side.speed = 0.5f;  // 2 rad/s: pi s
	hud::updateHead(l, false, 0.3f, 0.09f, side);
	CHECK(l.motion == hud::FaceMotion::Look && near(l.lookSpeed, 2.0f));
	q = hud::updateHead(l, false, pi / 2.0f - 0.3f, never, side);
	float x = 0, y = 0, z = 1;
	hud::quatRotate(q, x, y, z);
	CHECK(near(x, std::sin(pi / 24.0f), 1e-4f) && near(y, 0.0f, 1e-4f));
	hud::FaceState idle;
	hud::updateHead(idle, false, 0.3f, 0.11f, side);
	CHECK(idle.motion == hud::FaceMotion::None);
	// Paused (dt 0) nothing starts or moves.
	hud::updateHead(idle, false, 0.0f, 0.0f, side);
	CHECK(idle.motion == hud::FaceMotion::None);
	// Selected: the head eases back to pi / 14 about -x (2 / s).
	hud::FaceState sel;
	q = hud::updateHead(sel, true, 0.25f, never, r);
	CHECK(near(sel.selectionAngle, pi / 28.0f) && near(q.x, -std::sin(pi / 56.0f), 1e-4f));
	hud::updateHead(sel, true, 1.0f, never, r);
	CHECK(near(sel.selectionAngle, pi / 14.0f));
	// Quaternion helpers: a quarter turn about y takes +z to +x; pow halves it.
	hud::Quat t = hud::quatAxis(0, 1, 0, pi / 2.0f);
	x = 0, y = 0, z = 1;
	hud::quatRotate(t, x, y, z);
	CHECK(near(x, 1.0f, 1e-5f) && near(z, 0.0f, 1e-5f) && near(hud::quatPow(t, 0.5f).w, std::cos(pi / 8.0f), 1e-5f));
}

EI_TEST_CASE(testHudWeaponBar, "hud weapon bar cells, slots and figures") {
	const float pi = 3.14159265f;
	// Four 40 x 80 cells from the dial's right edge (1440p: dial 192, cells 96 x 192).
	const hud::Rect c0 = hud::weaponCell(0, 192, 1440), c3 = hud::weaponCell(3, 192, 1440);
	CHECK(c0.x == 192 && c0.y == 1248 && c0.w == 96 && c0.h == 192 && c3.x == 480);
	CHECK(hud::weaponAt(2, 192, 1440, 300, 1400) == 1 && hud::weaponAt(2, 192, 1440, 400, 1400) == -1 && hud::weaponAt(4, 192, 1440, 400, 1400) == 2);
	CHECK(hud::weaponAt(4, 192, 1440, 300, 1200) == -1 && hud::weaponAt(4, 192, 1440, 100, 1400) == -1);
	// The figure: (100 + 40 i, 560) at depth 24; the active one at 540, depth 12 / 0.65, lifted a quarter cell, brightened 40.
	const hud::ItemPlace p = hud::weaponPlace(1, false, 192, 1440), a = hud::weaponPlace(1, true, 192, 1440);
	CHECK(p.sx == 140 && p.sy == 560 && p.depth == 24 && p.add == 0 && p.view.x == 100 && p.view.y == 500 && p.view.w == 80 && p.view.h == 120);
	CHECK(a.sy == 540 && near(a.depth, 18.4615f) && near(a.add, 40 / 255.0f) && a.view.y == 480);
	CHECK(near(p.pixels.x, 336 - 96) && near(p.pixels.y, 1344 - 144) && near(p.pixels.w, 192) && near(p.pixels.h, 288) && near(a.pixels.y, 1344 - 48 - 144));
	// Slots: the previous order kept, new weapons after it, at most four; select moves an index > 0.
	const std::vector<std::string> w = {"Axe1", "sword2", "Bow1"};
	CHECK((hud::weaponSlots(w, {"bow1", "gone", "AXE1"}) == std::vector<std::string>{"Bow1", "Axe1", "sword2"}));
	CHECK((hud::weaponSlots({"a", "b", "c", "d", "e"}, {}) == std::vector<std::string>{"a", "b", "c", "d"}));
	// A charge spent or worn keeps the cell (the same item before "@").
	CHECK((hud::weaponSlots({"sword|p{it}@0~6.0", "bow", "sword"}, {"bow", "sword|p{it}", "sword"}) ==
		std::vector<std::string>{"bow", "sword|p{it}@0~6.0", "sword"}));
	// The now-active full blade is an exact match for the third cell, even
	// though the earlier drained blade's former charge key matches its base.
	const std::vector<std::string> duplicates = {"blade|p{it}", "blade|p{it}@0~5.0", "axe"};
	const std::vector<std::string> beforeRecharge = {"BLADE|P{IT}@0~6.0", "axe", "blade|p{it}"};
	CHECK((hud::weaponCellOrder(duplicates, beforeRecharge) == std::vector<int>{1, 2, 0}));
	CHECK((hud::weaponSlots(duplicates, beforeRecharge) ==
		std::vector<std::string>{"blade|p{it}@0~5.0", "axe", "blade|p{it}"}));
	CHECK((hud::weaponCellOrder({"blade", "blade", "axe", "bow", "staff"}, {"blade", "axe", "blade"}) ==
		std::vector<int>{0, 2, 1, 3, 4}));
	CHECK(hud::selectWeaponIndex(w, "BOW1") == 2 && hud::selectWeaponIndex(w, "axe1") == -1 && hud::selectWeaponIndex(w, "spear") == -1);
	// AUD-1beec69: the clicked copy recharged before the command (only "~charge" changed): still that copy; another
	// wear is another copy; the active one's twin is the carried copy, not the active one.
	const std::vector<std::string> charged = {"blade|p{it}@0~6.0", "axe", "wand|p{ic}@1.5~4.0", "wand|p{ic}@0~2.0"};
	CHECK(hud::selectWeaponIndex(charged, "wand|p{ic}@0~1.0") == 3 && hud::selectWeaponIndex(charged, "WAND|P{IC}@1.5~3.0") == 2);
	CHECK(hud::selectWeaponIndex(charged, "wand|p{ic}@0.5~2.0") == -1 && hud::selectWeaponIndex(charged, "blade|p{it}@0~5.0") == -1);
	CHECK(hud::selectWeaponIndex({"blade|p{it}@0~6.0", "blade|p{it}@0~2.0"}, "blade|p{it}@0~1.0") == 1);
	// The rest orientation: rot(z, -pi/20) rot(y, -pi/3) rot(z, 3 pi/4) applied to +x.
	float x = 1, y = 0, z = 0;
	hud::quatRotate(hud::weaponTurn(), x, y, z);
	float ex = std::cos(3 * pi / 4), ey = std::sin(3 * pi / 4), ez = 0;
	const float rx = ex * std::cos(-pi / 3) + ez * std::sin(-pi / 3), rz = -ex * std::sin(-pi / 3) + ez * std::cos(-pi / 3);
	ex = rx * std::cos(-pi / 20) - ey * std::sin(-pi / 20);
	ey = rx * std::sin(-pi / 20) + ey * std::cos(-pi / 20);
	CHECK(near(x, ex, 1e-5f) && near(y, ey, 1e-5f) && near(z, rz, 1e-5f));
	// Texture canvases: weapons 128 (uv x 2 from the top), quick items 64, others 256.
	CHECK(hud::textureCanvas("initwesw1weapon") == 128 && hud::textureCanvas("INITARHL2armor") == 128 && hud::textureCanvas("initqi3item") == 64);
	CHECK(hud::textureCanvas("initarpl1armor") == 256);
	const Vec2 uv = hud::canvasUV({0.25f, 0.75f}, 128), uq = hud::canvasUV({0.25f, 0.75f}, 64);
	CHECK(near(uv.x, 0.5f) && near(uv.y, 0.5f) && near(uq.x, 1.0f) && near(uq.y, 0.0f) && near(hud::canvasUV({0.3f, 0.4f}, 256).y, 0.4f));
}

EI_TEST_CASE(testHudBelt, "hud belt cells and figures") {
	const float pi = 3.14159265f;
	// 2560 x 1440, dial 192: the strip from x 2560 - 672 = 1888, y 1440 - 240 = 1200, cells 120.
	const hud::Rect c0 = hud::beltCell(0, 192, 2560, 1440), c3 = hud::beltCell(3, 192, 2560, 1440), c4 = hud::beltCell(4, 192, 2560, 1440);
	CHECK(c0.x == 1888 + 360 && c0.y == 1320 && c0.w == 120 && c0.h == 120);
	CHECK(c3.x == 1888 && c3.y == 1320 && c4.x == 1888 + 360 && c4.y == 1200);
	// Only filled cells take the mouse.
	CHECK(hud::beltAt(0x01, 192, 2560, 1440, 2300, 1400) == 0 && hud::beltAt(0x02, 192, 2560, 1440, 2300, 1400) == -1);
	CHECK(hud::beltAt(0x30, 192, 2560, 1440, 2200, 1250) == 5 && hud::beltAt(0xff, 192, 2560, 1440, 1880, 1250) == -1);
	// Bottom (695 - 50 i, 575) at depth 20 / 0.55, top 525 at 20 / 0.85; picked 0.65 / 1.0, +64.
	const hud::ItemPlace b = hud::beltPlace(1, false, 192, 2560, 1440), t = hud::beltPlace(6, true, 192, 2560, 1440);
	CHECK(b.sx == 645 && b.sy == 575 && near(b.depth, 20 / 0.55f) && b.add == 0 && b.view.x == 595 && b.view.y == 525 && b.view.w == 100);
	CHECK(t.sx == 595 && t.sy == 525 && near(t.depth, 20.0f) && near(t.add, 64 / 255.0f));
	CHECK(near(hud::beltPlace(2, true, 192, 2560, 1440).depth, 20 / 0.65f) && near(hud::beltPlace(5, false, 192, 2560, 1440).depth, 20 / 0.85f));
	// The view is twice the cell, centred on it; the figure turned pi about x.
	const hud::Rect c1 = hud::beltCell(1, 192, 2560, 1440);
	CHECK(near(b.pixels.x, c1.x - 60) && near(b.pixels.y, c1.y - 60) && near(b.pixels.w, 240) && near(b.pixels.h, 240));
	float x = 0, y = 1, z = 0;
	hud::quatRotate(b.turn, x, y, z);
	CHECK(near(y, -1.0f, 1e-5f) && near(z, 0.0f, 1e-5f));
	// The weapon bar keeps its own rest turn.
	const hud::Quat w = hud::weaponPlace(0, false, 192, 1440).turn, r = hud::weaponTurn();
	CHECK(near(w.w, r.w) && near(w.x, r.x) && near(w.z, r.z) && near(pi, 3.14159265f));
}

EI_TEST_CASE(testHudLogLayout, "hud message log portrait layout") {
	// AUD-1e10b08: at 360 x 800 the height-only layout put both tabs off the screen's left edge.
	const hud::Layout old{360, 800};
	CHECK(old.x(190) < 0 && old.x(230) < 0);
	const hud::Layout l = hud::logLayout(360, 800);
	CHECK(l.x(175) >= 0 && l.x(625) <= 360);  // the frame fits across
	CHECK(std::fabs(l.k() - 360.0f / 452.0f) < 1e-4f);
	CHECK(l.top == std::ceil(225.0f * (360.0f / 380.0f) + 7.0f * l.k()));  // under the top panels
	hud::MessageLog log;
	struct Tap { float x8, y8; hud::LogButton want; };
	for (const Tap& t : {Tap{190.0f, 5.0f, hud::LogButton::Messages}, Tap{230.0f, 5.0f, hud::LogButton::Items},
			Tap{400.0f, 10.0f, hud::LogButton::Toggle}}) {
		const float x8 = t.x8, y8 = t.y8;
		const hud::LogButton want = t.want;
		const float sx = l.x(x8), sy = l.y(y8);
		CHECK(sx >= 0 && sx < 360 && sy >= l.top && sy < 800);
		CHECK(hud::logButtonAt(log, l.x800(sx), l.y800(sy)) == want);  // a tap where it is drawn
	}
	// Landscape keeps the original's layout.
	const hud::Layout wide = hud::logLayout(1920, 1080);
	CHECK(wide.k() == 1080.0f / 600.0f && wide.y(0) == 0 && wide.x(400) == 960);
	CHECK(std::fabs(wide.x800(wide.x(190)) - 190) < 1e-3f && std::fabs(wide.y800(wide.y(5)) - 5) < 1e-3f);
}

EI_TEST_CASE(testHudMessageLog, "hud message log slide, buttons and scroll bar") {
	hud::MessageLog log;
	// Open on Messages; the Open / Close spot, the tabs and their tips.
	CHECK(log.open && log.mode == 0 && hud::logOffset(0) == 0 && hud::logOffset(1) == -95);
	CHECK(hud::logOffset(0.25f) == -std::floor(95 * 0.125f) && hud::logOffset(0.75f) == -std::floor(95 * 0.875f));
	CHECK(hud::logButtonAt(log, 400, 10) == hud::LogButton::Toggle && hud::logButtonAt(log, 190, 5) == hud::LogButton::Messages);
	CHECK(hud::logButtonAt(log, 230, 5) == hud::LogButton::Items && hud::logButtonAt(log, 300, 5) == hud::LogButton::None);
	CHECK(hud::logTipId(hud::LogButton::Toggle) == 10200 && hud::logTipId(hud::LogButton::Items) == 10202 && hud::logTipId(hud::LogButton::None) == -1);
	// A tab picks the mode without sliding; Open / Close slides 95 points in 0.3 s.
	CHECK(!hud::clickLog(log, hud::LogButton::Items) && log.mode == 1);
	CHECK(hud::clickLog(log, hud::LogButton::Toggle) && !log.open);
	hud::advanceLog(log, 0.15f);
	CHECK(near(log.slide, 0.5f) && hud::logOffset(log.slide) == -47);
	hud::advanceLog(log, 1.0f);
	CHECK(log.slide == 1.0f);
	// Closed: the tabs are off screen, the spot stays at the top.
	CHECK(hud::logButtonAt(log, 190, 5) == hud::LogButton::None && hud::logButtonAt(log, 400, 5) == hud::LogButton::Toggle);
	CHECK(hud::logToggleRect(1.0f).y == 0 && hud::logToggleRect(0.0f).y == 0);
	// keyMode: closed opens in that mode; open in the other switches; the same closes.
	CHECK(hud::keyLog(log, 0) && log.open && log.mode == 0);
	CHECK(!hud::keyLog(log, 1) && log.open && log.mode == 1);
	CHECK(hud::keyLog(log, 1) && !log.open);
	// The scroll bar: arrows at the ends, the thumb between 26 points from each.
	hud::ScrollBar bar{hud::LogText, 20.0f};
	CHECK(bar.thumbY() == 51 && bar.upRect().x == 600 && bar.downRect().y == 77 && bar.trackRect().h == 56);
	bar.maxPos = 100;
	bar.unit = 0.5f;  // 2 px a point (1200 high)
	CHECK(bar.press(605, 30) && bar.held == 2 && !bar.hold(0.0001f));
	bar.held = 3;
	bar.acc = 0;
	CHECK(bar.hold(0.05f) && near(bar.pos, 32.0f));  // 0.05 x 20 x 16 / 0.5
	bar.setPos(500);
	CHECK(bar.pos == 100 && bar.thumbY() == 63);
	CHECK(bar.press(605, 63) && bar.held == 1 && near(bar.grab, 0.0f));
	bar.drag(57);
	CHECK(near(bar.pos, 50.0f));
	CHECK(!bar.press(500, 50));
	// Sprites: two tabs, four frame strips (two triangles each), the arrow.
	hud::Layout l{2560, 1440};
	hud::MessageLog shown;
	const std::vector<hud::Tri> parts = hud::logParts(l, shown);
	CHECK(parts.size() == 4 + 8 + 1 && near(parts[0].a.shade, 1.0f) && near(parts[2].a.shade, 0.5f));
	CHECK(near(parts[0].a.x, l.x(185)) && near(parts[0].a.y, 0.0f) && near(parts[0].c.y, 48.0f));
	// The open arrow points up: its tip (the second corner) above the others.
	const hud::Tri& a = parts.back();
	CHECK(a.b.y < a.a.y && a.b.y < a.c.y);
	shown.open = false;
	const std::vector<hud::Tri> shut = hud::logParts(l, shown);
	const hud::Tri& d = shut.back();
	CHECK(d.b.y > d.a.y && d.b.y > d.c.y);
}

EI_TEST_CASE(testHudMinimap, "hud minimap slide, buttons, mapping and marks") {
	const float pi = 3.14159265f;
	// The zone record: the size in sectors, the pictures, the exits in order
	// (a commented-out "## #exit" is skipped; the area is the last rect).
	const std::string mapTxt =
		"#zone gz1g gipat game\n#res\nzone1 zone1\n#maps\n8 6\nzone1map zone1quest\n#exit 1\nnone 0\n#deploy\n49 133 59 143\n#view\n90\n"
		"#exit 2\nbz1g 1\n#deploy\n184 101 190 108\n#remove\n193 120 181 108\n## #exit 3\n## gz1g_gz2g 1\n";
	const daylight::Zone z = daylight::zoneOfMap(mapTxt, "zone1");
	CHECK(z.found && z.sectorsX == 8 && z.sectorsY == 6 && z.minimap == "zone1map" && z.objtex == "zone1quest");
	CHECK(z.exits.size() == 2 && z.exits[0].to == "none" && z.exits[0].hasArea && z.exits[1].to == "bz1g" && z.exits[1].toExit == 1);
	CHECK(z.exits[1].x0 == 181 && z.exits[1].x1 == 193 && z.exits[1].y0 == 108 && z.exits[1].y1 == 120);
	// A party arriving by an entrance stands at its #deploy centre (not #remove's), else the map's centre.
	const Vec2 d1 = daylight::deployCentre(z, 1, 256, 192), d2 = daylight::deployCentre(z, 2, 256, 192), d3 = daylight::deployCentre(z, 3, 256, 192);
	CHECK(near(d1.x, 54) && near(d1.y, 138) && near(d2.x, 187) && near(d2.y, 104.5f) && near(d3.x, 128) && near(d3.y, 96));
	const std::vector<Vec2> exits = hud::minimapExits(z);
	CHECK(exits.size() == 1 && near(exits[0].x, 187) && near(exits[0].y, 114));
	// The slide: trunc(180 e), ease in-out, 0.3 s; the zoom 2.5^dt up to 0.05 L.
	CHECK(hud::minimapOffset(0) == 0 && hud::minimapOffset(1) == 180 && hud::minimapOffset(0.25f) == 22 && hud::minimapOffset(0.75f) == 157);
	CHECK(near(hud::minimapMaxZoom(256), 12.8f) && hud::minimapMaxZoom(10) == 1);
	hud::Minimap m;
	CHECK(hud::pressMinimap(m, 790, 110) == hud::MapButton::In && m.held == hud::MapButton::In);
	hud::advanceMinimap(m, 1.0f, 256, true);
	CHECK(near(m.zoom, 2.5f) && m.held == hud::MapButton::In);
	hud::advanceMinimap(m, 1.0f, 256, false);
	CHECK(near(m.zoom, 6.25f) && m.held == hud::MapButton::None);
	m.held = hud::MapButton::In;
	hud::advanceMinimap(m, 2.0f, 256, true);
	CHECK(near(m.zoom, 12.8f));
	m.held = hud::MapButton::Out;
	hud::advanceMinimap(m, 5.0f, 256, true);
	CHECK(m.zoom == 1);
	m.held = hud::MapButton::None;
	CHECK(hud::pressMinimap(m, 790, 80) == hud::MapButton::North && near(m.northLit, 0.5f));
	hud::advanceMinimap(m, 0.3f, 256, false);
	CHECK(near(m.northLit, 0.2f));
	// Open / Close: the spot stays, the strip and the picture slide 180 right.
	CHECK(hud::pressMinimap(m, 790, 10) == hud::MapButton::Toggle && !m.open);
	hud::advanceMinimap(m, 0.15f, 256, false);
	CHECK(near(m.slide, 0.5f) && hud::minimapOffset(m.slide) == 90);
	hud::advanceMinimap(m, 0.3f, 256, false);
	CHECK(m.slide == 1 && hud::minimapButtonAt(m, 790, 80) == hud::MapButton::None && hud::minimapButtonAt(m, 970, 80) == hud::MapButton::North);
	CHECK(hud::minimapButtonAt(m, 790, 10) == hud::MapButton::Toggle && hud::minimapHas(m, 790, 10) && !hud::minimapHas(m, 700, 80));
	CHECK(hud::minimapTipId(hud::MapButton::Toggle) == 10300 && hud::minimapTipId(hud::MapButton::North) == 10303 &&
		hud::minimapTipId(hud::MapButton::In) == 10301 && hud::minimapTipId(hud::MapButton::Out) == 10302 && hud::minimapTipId(hud::MapButton::None) == -1);
	// World <-> picture: 80 points per unit of (p - c) 2 / L, EI y up.
	const Vec2 c{128, 96}, size{256, 192};
	const Vec2 q = hud::toMinimap({160, 112}, c, 256, 1);
	CHECK(near(q.x, 720) && near(q.y, 70));
	const Vec2 back = hud::fromMinimap(q, c, 256, 1);
	CHECK(near(back.x, 160) && near(back.y, 112));
	// Clicks: zoomed inside the ring, unzoomed outside it, off the map refused, none while closed.
	Vec2 w;
	CHECK(!hud::minimapTarget(m, 720, 70, c, size, w));
	hud::Minimap open;
	open.zoom = 2;
	CHECK(hud::minimapTarget(open, 720, 70, c, size, w) && near(w.x, 144) && near(w.y, 104));
	CHECK(hud::minimapTarget(open, 625, 80, c, size, w) && near(w.x, 8) && near(w.y, 96));
	CHECK(!hud::minimapTarget(open, 625, 5, c, size, w) && !hud::minimapTarget(open, 630, 150, c, size, w) && !hud::minimapTarget(open, 610, 80, c, size, w));
	// Pictures: the unzoomed square (0.8) clipped to the map, then the zoomed
	// 16-gon (1.0) clipped to the map's rect (y 20..140 at zoom 1).
	const hud::MapLayout l;
	open.zoom = 1;
	const std::vector<hud::Tri> pics = hud::minimapPictures(l, open, c, size);
	CHECK(pics.size() > 2 + 14 && near(pics[0].a.x, 620) && near(pics[0].a.y, 140) && near(pics[0].a.u, 0) && near(pics[0].a.v, 0));
	CHECK(near(pics[0].a.shade, 0.8f) && near(pics[0].c.x, 780) && near(pics[0].c.y, 20) && near(pics[0].c.u, 1) && near(pics[0].c.v, 0.75f));
	bool inside = true;
	for (size_t i = 2; i < pics.size(); ++i) {
		for (const hud::Vertex& v : {pics[i].a, pics[i].b, pics[i].c}) {
			inside = inside && v.y >= 20 - 1e-3f && v.y <= 140 + 1e-3f && v.u >= -1e-4f && v.u <= 1 + 1e-4f && v.v >= -1e-4f && v.v <= 0.75f + 1e-4f;
			inside = inside && near(v.shade, 1.0f);
		}
	}
	CHECK(inside);
	CHECK(hud::minimapPictures(l, m, c, size).empty());
	// A 2560 x 1440 screen: right-anchored, k 2.4.
	const hud::MapLayout big{2560, 1440};
	CHECK(near(big.x(615), 2560 - 185 * 2.4f) && near(big.y(165), 396) && near(big.x800(big.x(700)), 700));
	// Marks: a dart along the facing, squares on the zoomed inset or the rim.
	const std::vector<hud::MapUnit> units = {{c, 0, 0}, {{128, 96}, pi / 2, 2}, {{228, 96}, 0, 1}};
	std::vector<hud::MarkTri> marks = hud::minimapMarks(l, open, c, 256, units, {}, {});
	CHECK(marks.size() == 2 && marks[0].color == 0 && near(marks[0].x[0], 705.6f) && near(marks[0].y[0], 80));
	CHECK(near(marks[0].x[1], 700 - 3.2f * 0.70710678f) && near(marks[0].y[1], 80 - 3.2f * 0.70710678f) && near(marks[0].y[2], 80 + 3.2f * 0.70710678f));
	CHECK(marks[1].color == 2 && near(marks[1].x[0], 700) && near(marks[1].y[0], 74.4f));
	open.zoom = 2;
	marks = hud::minimapMarks(l, open, c, 256, {}, {{148, 96}}, {{238, 96}, {188, 96}});
	CHECK(marks.size() == 4 && marks[0].color == 3 && near(marks[0].x[0], 725 - 2.4f) && marks[2].color == 1 && near(marks[2].x[0], 768.75f - 2.4f));
	// AUD-33ac017: the seat's own LMP bodies, green diamonds of radius 0.04 x 80 placed as the squares (643d80).
	marks = hud::minimapMarks(l, open, c, 256, {}, {}, {}, {{148, 96}, {400, 96}});
	CHECK(marks.size() == 2 && marks[0].color == 0 && marks[1].color == 0);
	CHECK(near(marks[0].x[0], 725) && near(marks[0].y[0], 80 - 3.2f) && near(marks[0].x[1], 725 + 3.2f) && near(marks[0].y[1], 80));
	CHECK(near(marks[0].x[2], 725 - 3.2f) && near(marks[1].x[1], 725) && near(marks[1].y[1], 80 + 3.2f));
	CHECK(hud::minimapMarks(l, open, c, 256, {}, {}, {}, {}).empty());
	// The heading: atan2(h.x, h.y), h = -view; a vertical view stores (0, 1); no camera keeps it.
	Vec2 kept{0, 1};
	CHECK(near(std::fabs(hud::minimapHeading({0, 2}, true, kept)), pi) && near(hud::minimapHeading({1, 0}, true, kept), -pi / 2));
	CHECK(near(hud::minimapHeading({0, 0}, false, kept), -pi / 2) && near(std::fabs(hud::minimapHeading({0, 0}, true, kept)), pi) && kept.y == 1);
	// Sprites: ring 16 x 2, buttons 3 x 2, frame 3 x 2, two arrows; no ring closed.
	const std::vector<hud::Tri> parts = hud::minimapParts(l, open, true, 0);
	CHECK(parts.size() == 32 + 6 + 6 + 2 && near(parts[32].a.x, 780) && near(parts[32].a.y, 70) && near(parts[32].a.shade, 0.5f));
	CHECK(near(parts[32].a.u, 34 / 256.0f) && near(parts[32].a.v, (256 - 118) / 256.0f));
	CHECK(hud::minimapParts(l, m, true, 0).size() == 14 && near(hud::minimapParts(l, m, true, 0)[0].a.x, 960));
	int px = 0, py = 0;
	hud::minimapMarkTexel(0, 256, 256, px, py);
	CHECK(px == 240 && py == 252);
	hud::minimapMarkTexel(3, 512, 512, px, py);
	CHECK(px == 505 && py == 505);
}

EI_TEST_CASE(testGaitIcon, "wheel gait figures cut from the dial") {
	// A 256 atlas whose texel (x, y) holds x, y: every kept pixel comes from inside the ring's sector.
	Image atlas;
	atlas.width = atlas.height = 256;
	std::vector<uint8_t> px(256 * 256 * 4);
	for (int y = 0; y < 256; ++y)
		for (int x = 0; x < 256; ++x) { uint8_t* p = &px[size_t(y * 256 + x) * 4]; p[0] = uint8_t(x); p[1] = uint8_t(y); p[2] = 0; p[3] = 255; }
	atlas.mips.push_back(px);
	CHECK(!hud::gaitIcon(atlas, 4).valid() && !hud::gaitIcon(Image{}, 0).valid());
	for (int g = 0; g < 4; ++g) {
		const Image icon = hud::gaitIcon(atlas, g);
		CHECK(icon.valid() && icon.width == 28 && icon.height == 28);
		int kept = 0;
		for (int i = 0; i < 28 * 28; ++i) {
			const uint8_t* p = &icon.rgba()[size_t(i) * 4];
			if (!p[3]) continue;
			++kept;
			const float dx = float(p[0]) - 2.0f, dy = float(p[1]) - 2.0f;
			const float r = std::sqrt(dx * dx + dy * dy), ang = std::atan2(dy, dx) * 180.0f / 3.14159265f;
			CHECK(r >= 34.0f && r <= 78.0f && ang >= g * 22.5f - 3.0f && ang <= g * 22.5f + 26.0f);
		}
		CHECK(kept > 200);  // the sector fills most of its square
	}
	// A 512 atlas gives a 56-pixel figure.
	Image big;
	big.width = big.height = 512;
	big.mips.push_back(std::vector<uint8_t>(512 * 512 * 4, 255));
	CHECK(hud::gaitIcon(big, 1).width == 56);
}

EI_TEST_CASE(testItemIconFit, "camp item icon fit") {
	auto near = [](float a, float b, float e = 1e-4f) { return std::fabs(a - b) <= e; };
	const hud::Quat none{};
	const float unfitted = 80.0f / 37.5f;
	// A six-unit stick: its width x 1.12 fills the 80-point view.
	const hud::ItemFit stick = hud::itemFit({{-3, 0, 0}, {3, 0, 0}}, none, {});
	CHECK(near(stick.scale, unfitted / 6.72f) && near(stick.shift.x, 0) && near(stick.shift.y, 0));
	// A small figure is not enlarged.
	CHECK(near(hud::itemFit({{-0.5f, -0.5f, 0}, {0.5f, 0.5f, 0}}, none, {}).scale, 1));
	// The box's centre, not the figure's origin, lands on the view's centre.
	const hud::ItemFit off = hud::itemFit({{10, 0, 0}, {11, 0, 0}}, none, {});
	CHECK(near(off.shift.x, -10.5f) && near(off.scale, 1));
	// Turning about the vertical widens the box to the circle's diameter.
	CHECK(near(hud::itemFit({{-2, 0, 0}, {2, 0, 0}}, none, {0, 1, 0}).scale, unfitted / 4.48f));
	CHECK(near(hud::itemFit({{0, -2, 0}, {0, 2, 0}}, none, {0, 1, 0}).scale, unfitted / 4.48f));
	// In the rest orientation (pi about x) the centre moves with it.
	const hud::ItemFit turned = hud::itemFit({{0, 2, 0}, {0, 3, 0}}, hud::quatAxis(1, 0, 0, 3.14159265f), {});
	CHECK(near(turned.shift.y, 2.5f, 1e-3f) && near(turned.shift.x, 0, 1e-3f) && near(turned.scale, 1));
	CHECK(near(hud::itemFit({}, none, {}).scale, 1));
	// Turned half a turn about the vertical, the box's centre stays on the
	// view's centre: the shift follows the turned centre.
	const hud::ItemFit half = hud::itemFit({{10, 0, 0}, {11, 0, 0}}, none, {0, 1, 0}, 80, 37.5f, 3.14159265f);
	CHECK(near(half.shift.x, 10.5f, 1e-3f) && near(hud::itemFit({{10, 0, 0}, {11, 0, 0}}, none, {0, 1, 0}).shift.x, -10.5f, 1e-3f));
}

EI_TEST_CASE(testCampRuneRing, "camp slot rune ring (game.exe 0x5eca10)") {
	// GitHub #239: SpellSlots.camp_rune_rects. In a 100 px slot: radius 24.8312, glyph 14.5833, clockwise from the top.
	const std::vector<hud::Rect> r = hud::campRuneRects({100, 200, 100, 100});
	CHECK(r.size() == 8);
	const float radius = 100.0f * 0.48157462f * 0.0009375f * 550.0f, side = 100.0f * 0.35f * 0.0009375f / (0.9f * 0.0025f);
	CHECK(std::fabs(radius - 24.8312f) < 0.001f && std::fabs(side - 14.5833f) < 0.001f);
	CHECK(std::fabs(r[0].x + r[0].w * 0.5f - 150.0f) < 0.001f && std::fabs(r[0].y + r[0].h * 0.5f - (250.0f - radius)) < 0.001f);
	CHECK(std::fabs(r[2].x + r[2].w * 0.5f - (150.0f + radius)) < 0.001f && std::fabs(r[2].y + r[2].h * 0.5f - 250.0f) < 0.001f);
	CHECK(std::fabs(r[7].x + r[7].w * 0.5f - (150.0f - radius)) < 0.001f && std::fabs(r[7].w - side) < 0.001f);
	// GitHub #275: only a spell's slot has the ring, not an enchanted weapon's or armour's.
	CHECK(hud::campSlotRunes("spell"));
	for (const char* k : {"weapon", "armor", "quick", "keystone", "rune", "material", "blueprint", ""}) CHECK(!hud::campSlotRunes(k));
}

EI_TEST_CASE(testRuneLayout, "spell column rune squares and glyphs") {
	// A 60 px cell: squares of 10, two runes centred, from y 2.4.
	const hud::Rect cell{100, 200, 60, 60};
	std::vector<hud::Rect> r = hud::runeRects(cell, 2);
	CHECK(r.size() == 2 && near(r[0].x, 120) && near(r[0].y, 202.4f) && near(r[0].w, 10) && near(r[1].x, 130) && near(r[1].y, 202.4f));
	// Six: a row of four from x 110, then two more under the first two.
	r = hud::runeRects(cell, 6);
	CHECK(r.size() == 6 && near(r[3].x, 140) && near(r[4].x, 110) && near(r[4].y, 212.4f) && near(r[5].x, 120));
	CHECK(hud::runeRects(cell, 0).empty() && hud::runeRects(cell, 12).size() == 8);
	// The ring: the top centre first, then clockwise; the left middle seventh.
	r = hud::runeRects(cell, 3, true);
	CHECK(r.size() == 8 && near(r[0].x, 125) && near(r[0].y, 204.6f) && near(r[2].x, 145.4f) && near(r[2].y, 225) && near(r[6].x, 104.6f));
	// modifiers2: 8 to a row; 27 the last glyph, 28 its own picture.
	const hud::Rect g = hud::runeGlyph(11, 256);
	CHECK(near(g.x, 96) && near(g.y, 32) && near(g.w, 32) && near(g.h, 32));
	CHECK(hud::runeGlyph(27, 256).w > 0 && hud::runeGlyph(28, 256).w == 0 && hud::runeGlyph(-1, 256).w == 0);
}

EI_TEST_CASE(testMinimapFeedsOnlyWhenShown, "minimap gathers its markers only while it shows them") {
	// AUD-fdad8cb: the feed (units, quest lights, exits) ran on every draw, also after the panel had closed.
	hud::Minimap m;
	CHECK(hud::minimapFeeds(m));  // open
	hud::toggleMinimap(m);
	CHECK(hud::minimapFeeds(m));  // closing: the markers slide out with it
	for (int i = 0; i < 40; ++i) hud::advanceMinimap(m, 0.05f, 256.0f, false);
	CHECK(m.slide == 1.0f && !hud::minimapFeeds(m));  // closed: nothing to gather
	hud::toggleMinimap(m);
	CHECK(hud::minimapFeeds(m));  // opening again, at once
}

EI_TEST_CASE(testMinimapMarksAreOneRule, "minimap marks on both seats") {
	// The party always; the fog's verdict with the fog, even far away; 100 m without it.
	CHECK(hud::minimapListed(true, true, true, 500, 0));
	CHECK(hud::minimapListed(true, false, false, 500, 0));
	CHECK(hud::minimapListed(false, true, false, 500, 0));
	CHECK(!hud::minimapListed(false, true, true, 1, 0));
	CHECK(hud::minimapListed(false, false, false, 99, 0));
	CHECK(!hud::minimapListed(false, false, false, 80, 60));
	CHECK(hud::minimapColor(true, true) == 0 && hud::minimapColor(false, true) == 2 && hud::minimapColor(false, false) == 1);  // party, hostile
}

EI_TEST_CASE(testItemSpin, "camp hovered item turn") {
	auto near = [](float a, float b, float e = 1e-4f) { return std::fabs(a - b) <= e; };
	const float tau = 6.28318531f;
	hud::ItemSpin s;
	// Hovered: 8 rad/s^2 (the speed before the step's move).
	hud::spinStep(s, true, 0.1f);
	CHECK(near(s.speed, 0.8f) && near(s.angle, 0.08f));
	for (int i = 0; i < 4; ++i) hud::spinStep(s, true, 0.1f);
	CHECK(near(s.speed, 4.0f) && near(s.angle, 1.2f, 1e-4f));
	// Capped at 5 rad/s; the angle wraps below 2 pi.
	for (int i = 0; i < 40; ++i) hud::spinStep(s, true, 0.1f);
	CHECK(near(s.speed, 5) && s.angle >= 0 && s.angle <= tau);
	// Unhovered it eases back to its start and stops there.
	hud::ItemSpin u{1.0f, 5.0f};
	hud::spinStep(u, false, 0.05f);
	CHECK(near(u.speed, std::min(5.0f, (tau - 1.0f) * 4)) && u.angle > 1.0f);
	for (int i = 0; i < 200 && u.speed > 0; ++i) hud::spinStep(u, false, 0.05f);
	CHECK(u.speed == 0 && u.angle == 0);
	// Still stays still.
	hud::spinStep(u, false, 0.05f);
	CHECK(u.speed == 0 && u.angle == 0);
	// The placed orientation: rest, then the turn about the spin axis.
	hud::ItemPlace p;
	p.turn = hud::quatAxis(1, 0, 0, 3.14159265f);
	p.spin = {0, 1, 0};
	float x = 1, y = 0, z = 0;
	hud::quatRotate(hud::placedTurn(p), x, y, z);
	CHECK(near(x, 1, 1e-5f) && near(z, 0, 1e-5f));
	p.angle = 3.14159265f * 0.5f;
	x = 1, y = 0, z = 0;
	hud::quatRotate(hud::placedTurn(p), x, y, z);
	CHECK(near(x, 0, 1e-5f) && near(std::fabs(z), 1, 1e-5f));
	p.spin = {};
	x = 0, y = 1, z = 0;
	hud::quatRotate(hud::placedTurn(p), x, y, z);
	CHECK(near(y, -1, 1e-5f));
}
EI_TEST_CASE(testHudMessageNoticeOnlyWithoutLog, "GitHub #286: a message line stays in the field log whichever tab shows") {
    // A shown log keeps the line, on its messages tab or its collected items tab: no chat overlay copy.
    CHECK(!ei::hud::messageNoticeToo(true, true, 0));
    CHECK(!ei::hud::messageNoticeToo(true, true, 1));  // before: the items tab sent it to the chat overlay too
    // No log ready (loading, a village) or hidden: the overlay's notice line shows it.
    CHECK(ei::hud::messageNoticeToo(false, true, 0));
    CHECK(ei::hud::messageNoticeToo(true, false, 0));
    CHECK(ei::hud::messageNoticeToo(true, false, 1));
    for (int tab : {0, 1}) {
        CHECK(!ei::hud::messageNoticeToo(true, true, tab, true));
        CHECK(!ei::hud::messageNoticeToo(true, false, tab, true));
        CHECK(!ei::hud::messageNoticeToo(false, false, tab, true));
    }
}

EI_TEST_CASE(testBeltQuestItems, "belt top row: the own hero's newest four quest items") {
    using ei::hud::beltQuestItems;
    const std::vector<std::string> bag{"key1", "key2", "key3", "key4", "key5"};
    // Before (PAR-adec57d): the first four, for any selected party unit.
    CHECK((beltQuestItems(bag, true) == std::vector<std::string>{"key5", "key4", "key3", "key2"}));
    CHECK(beltQuestItems(bag, false).empty());  // a mercenary shows none
    CHECK((beltQuestItems({"key1", "key2"}, true) == std::vector<std::string>{"key2", "key1"}));
    CHECK(beltQuestItems({}, true).empty());
}
