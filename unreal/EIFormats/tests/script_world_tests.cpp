// Script world queries and commands against the remake's vm.gd / unit.gd /
// world.gd: GetFutureX / GetFutureY (futureTicks, pos_ahead) and
// SetWaterLevel (water_levels, _tick_water).
#include "../EIScript.h"
#include "ei_test.h"

using ei::script::Point2;

EI_TEST_CASE(testFutureTicks, "script future ticks") {
	// vm.gd: at = float32(now + delay); ticks = _fistp(at) - now.
	CHECK(ei::script::futureTicks(100, 0.0f) == 0);
	CHECK(ei::script::futureTicks(100, 10.0f) == 10);
	CHECK(ei::script::futureTicks(100, 2.5f) == 2);   // 102.5 -> 102 (even)
	CHECK(ei::script::futureTicks(100, 3.5f) == 4);   // 103.5 -> 104 (even)
	CHECK(ei::script::futureTicks(100, 3.4f) == 3);
	CHECK(ei::script::futureTicks(100, -5.0f) == 0);  // never behind now
	// float32: 16777217 + 1 is not representable; 16777216 + 1.0f rounds to 16777216.
	CHECK(ei::script::futureTicks(16777216, 1.0f) == 0);
	CHECK(ei::script::futureTicks(16777216, 2.0f) == 2);
}

EI_TEST_CASE(testPosAhead, "script position ahead") {
	const std::vector<Point2> path = {{3, 0}, {3, 4}};
	Point2 p = ei::script::posAhead({0, 0}, path, 0.0f);
	CHECK(near(p.x, 0) && near(p.y, 0));
	p = ei::script::posAhead({0, 0}, path, 1.5f);
	CHECK(near(p.x, 1.5f) && near(p.y, 0));
	p = ei::script::posAhead({0, 0}, path, 5.0f);  // 3 m to the corner, 2 m up
	CHECK(near(p.x, 3) && near(p.y, 2));
	p = ei::script::posAhead({0, 0}, path, 50.0f);  // past the end: the last point
	CHECK(near(p.x, 3) && near(p.y, 4));
	p = ei::script::posAhead({2, 2}, {}, 9.0f);  // no path: where it stands
	CHECK(near(p.x, 2) && near(p.y, 2));
	p = ei::script::posAhead({0, 0}, {{0, 0}, {0, 2}}, 1.0f);  // a zero-length leg
	CHECK(near(p.x, 0) && near(p.y, 1));
}

EI_TEST_CASE(testWaterLevels, "script water levels") {
	ei::script::WaterLevels w;
	CHECK(!w.tick());
	w.set(3, 2.0f, 4);  // 0 -> 2 m over 4 ticks: 0.5 a tick
	CHECK(w.moving(3) && near(w.offset(3), 0.0f));
	for (int i = 0; i < 4; ++i)
		CHECK(w.tick());
	CHECK(near(w.offset(3), 2.0f) && !w.moving(3));
	CHECK(!w.tick());  // held at 2 m: kept, nothing changes
	CHECK(w.levels.size() == 1);
	w.set(3, 0.0f, 0);  // ticks below 1 count as 1
	CHECK(w.moving(3));
	CHECK(w.tick() && near(w.offset(3), 0.0f));
	CHECK(w.tick());  // back at 0 with no ticks left: dropped
	CHECK(w.levels.empty());
	// A new move starts from the current offset, mid-way through another.
	w.set(1, 4.0f, 2);
	w.tick();
	w.set(1, 0.0f, 2);
	CHECK(near(w.offset(1), 2.0f) && near(w.levels[1].step, -1.0f));
	CHECK(near(w.offset(7), 0.0f) && !w.moving(7));
}

// ui/message_box.gd MessageBox._rects with a one-line title and a two-line
// message (font 2 lines of 20 points): H = 20 + 40 + 60 = 120, top = 215.
#include "../EIFormats_hud.h"

EI_TEST_CASE(testMessageBoxLayout, "game over message box layout") {
	const ei::hud::MessageBoxLayout l = ei::hud::messageBox(20, 40, false);
	CHECK(near(l.top, 215) && near(l.bottom, 335));
	CHECK(near(l.panel.x, 200) && near(l.panel.w, 400) && near(l.panel.h, 120));
	CHECK(near(l.frame.x, 195) && near(l.frame.y, 210) && near(l.frame.w, 410) && near(l.frame.h, 130));
	CHECK(near(l.title.x, 215) && near(l.title.y, 230) && near(l.title.w, 370));
	CHECK(near(l.message.y, 265));
	CHECK(near(l.ok.x, 263) && near(l.ok.y, 361) && near(l.ok.w, 74) && near(l.ok.h, 48));
	CHECK(near(l.cancel.x, 463) && near(l.cancel.y, 361));
	CHECK(ei::hud::messageBoxHit(l, false, 300, 380) == 1);
	CHECK(ei::hud::messageBoxHit(l, false, 500, 380) == 0);
	CHECK(ei::hud::messageBoxHit(l, false, 400, 380) == -1);
	// An odd height floors the top; the check alone sits in the middle.
	const ei::hud::MessageBoxLayout k = ei::hud::messageBox(21, 40, true);
	CHECK(near(k.top, 214) && near(k.ok.x, 363));
	CHECK(ei::hud::messageBoxHit(k, true, 500, k.ok.y + 10) == -1);
}
