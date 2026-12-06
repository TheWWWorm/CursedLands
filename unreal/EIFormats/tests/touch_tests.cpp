// The touch gestures (platform/touch_input.gd): taps click on release, world drags pan, two fingers turn and zoom.
#include "../EIFormats_touch.h"
#include "ei_test.h"

using namespace ei::touch;

namespace {
bool has(const std::vector<Event>& v, Kind k) {
	for (const Event& e : v)
		if (e.kind == k) return true;
	return false;
}
}  // namespace

EI_TEST_CASE(testTouchTap, "a tap clicks once, on release, at the finger") {
	Gesture g(48.f);
	auto a = g.press(0, {100, 200}, false);
	CHECK(a.size() == 1 && a[0].kind == Kind::Hover && !has(a, Kind::Click) && !has(a, Kind::Down));
	CHECK(g.move(0, {105, 203}).empty());  // under 0.22 targets: still a tap
	auto r = g.release(0, {105, 203}, 1000);
	CHECK(r.size() == 1 && r[0].kind == Kind::Click && r[0].at.x == 105.f && !r[0].twice);
	g.press(0, {106, 204}, false);
	auto r2 = g.release(0, {106, 204}, 1200);
	CHECK(r2.size() == 1 && r2[0].twice);  // within 330 ms and 0.4 targets
	g.press(0, {106, 204}, false);
	CHECK(!g.release(0, {106, 204}, 1400)[0].twice);  // a double tap resets the pair
}

EI_TEST_CASE(testTouchWorldDragPans, "a one-finger drag on the world moves the map, never an order") {
	Gesture g(48.f);
	g.press(0, {100, 100}, false);
	auto m = g.move(0, {140, 100});
	CHECK(m.size() == 1 && m[0].kind == Kind::Pan && m[0].from.x == 100.f && m[0].at.x == 140.f);
	auto m2 = g.move(0, {150, 110});
	CHECK(m2.size() == 1 && m2[0].kind == Kind::Pan && m2[0].from.x == 140.f);
	CHECK(g.release(0, {150, 110}, 500).empty());  // no click after a pan
}

EI_TEST_CASE(testTouchUiDragIsMouseDrag, "a drag that starts on the interface is a mouse drag from the touch-down") {
	Gesture g(48.f);
	g.press(0, {10, 10}, true);
	auto m = g.move(0, {60, 10});
	CHECK(m.size() == 2 && m[0].kind == Kind::Down && m[0].at.x == 10.f && m[1].kind == Kind::Move && m[1].at.x == 60.f);
	auto r = g.release(0, {70, 10}, 500);
	CHECK(r.size() == 1 && r[0].kind == Kind::Up && r[0].at.x == 70.f);
}

EI_TEST_CASE(testTouchHoldNeverClicks, "a finger held half a second does not click") {
	Gesture g(48.f);
	g.press(0, {100, 100}, true);
	g.tick(0.3f);
	CHECK(!g.holding());
	g.tick(0.25f);
	CHECK(g.holding());
	CHECK(g.release(0, {100, 100}, 900).empty());
}

EI_TEST_CASE(testTouchTwoFingers, "a second finger cancels the tap and turns and zooms the world") {
	Gesture g(48.f);
	g.press(0, {100, 100}, false);
	g.press(1, {200, 100}, false);
	auto m = g.move(1, {300, 100});
	CHECK(m.size() == 1 && m[0].kind == Kind::Pair && m[0].before[1].x == 200.f && m[0].after[1].x == 300.f);
	CHECK(g.release(1, {300, 100}, 100).empty());
	CHECK(g.release(0, {100, 100}, 120).empty());  // the first finger's lift does not click
	// On the interface two fingers do nothing to the world.
	Gesture u(48.f);
	u.press(0, {10, 10}, true);
	u.press(1, {50, 10}, true);
	CHECK(u.move(1, {90, 10}).empty());
	CHECK(targetPixels(160.f) == 48.f && targetPixels(480.f) == 144.f && targetPixels(100.f) == 48.f);
	CHECK(cellPixels(160.f, 1080.f) == 48.f && cellPixels(160.f, 2160.f) == 96.f && cellPixels(212.f, 1080.f) == targetPixels(212.f));
}

EI_TEST_CASE(testTouchLiftedFingerRebaselines, "AUD-2041286: lifting one of three fingers does not zoom") {
	Gesture g(48.f);
	g.press(0, {100, 100}, false);
	g.press(1, {150, 100}, false);
	g.press(2, {350, 100}, false);
	g.release(0, {100, 100}, 100);
	const auto m = g.move(2, {351, 100});
	CHECK(m.size() == 1 && m[0].kind == Kind::Pair);
	if (m.size() == 1) CHECK(m[0].before[0].x == 150.f && m[0].before[1].x == 350.f && m[0].after[1].x == 351.f);
}

EI_TEST_CASE(testTouchCancelled, "AUD-de2ec40: a touch the system cancels never clicks") {
	// The recognizer's cancelled release (Android ACTION_CANCEL): the same 3 px tap clicks only when released.
	Gesture g(48.f);
	g.press(0, {100, 100}, false);
	CHECK(g.release(0, {103, 100}, 100, true).empty());
	g.press(0, {100, 100}, false);
	CHECK(has(g.release(0, {103, 100}, 900), Kind::Click));
	// Focus lost (cancel_gesture): a tap in progress never clicks, its lift finds nothing.
	Gesture f(48.f);
	f.press(0, {100, 100}, false);
	CHECK(f.cancel().empty());
	CHECK(f.fingers() == 0);
	CHECK(f.release(0, {100, 100}, 100).empty());
	// A drag in progress lets go of the button.
	Gesture d(48.f);
	d.press(0, {100, 100}, true);
	CHECK(has(d.move(0, {200, 100}), Kind::Down));
	const auto up = d.cancel();
	CHECK(up.size() == 1 && up[0].kind == Kind::Up);
	CHECK(d.release(0, {200, 100}, 100).empty());
	// The next touch is a fresh tap.
	f.press(0, {50, 50}, false);
	CHECK(has(f.release(0, {50, 50}, 2000), Kind::Click));
}

EI_TEST_CASE(testTouchTargetKeepsTap, "a new touch target keeps the last tap, so a double tap is still seen (AUD-79a70be)") {
	Gesture g(48.f);
	g.press(0, {100, 100}, false);
	auto first = g.release(0, {100, 100}, 1000);
	CHECK(first.size() >= 1);
	g.setTarget(120.f);  // the next touch-down sets the screen's target
	g.press(0, {124, 100}, false);
	bool twice = false;
	for (const auto& e : g.release(0, {124, 100}, 1180)) if (e.kind == Kind::Click) twice = e.twice;
	CHECK(twice);  // 24 px is inside 0.4 of the new 120 px target
}
