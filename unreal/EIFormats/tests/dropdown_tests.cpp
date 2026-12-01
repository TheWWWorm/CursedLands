// Long choice lists as a dropdown (EIFormats_dropdown.h).
#include "../EIFormats_dropdown.h"
#include "ei_test.h"

using namespace ei::dropdown;

EI_TEST_CASE(testDropdownThreshold, "dropdown for more than three entries") {
	CHECK(!uses(2));
	CHECK(!uses(3));
	CHECK(uses(4));
	CHECK(uses(13));
}

EI_TEST_CASE(testDropdownPlace, "dropdown placement and scrolling") {
	// Room below: 5 entries under the box.
	const Box a{530, 200, 160, 16};
	List l = place(a, 5, 2, 18, 100, 500);
	CHECK(!l.above && l.shown == 5 && l.first == 0 && !l.scrolls());
	CHECK(l.box.y == 216.0f && l.box.h == 5 * 18 + 4.0f);
	CHECK(hit(l, 540, l.row(3).y + 1) == 3);
	CHECK(hit(l, 540, l.box.y - 1) == -1);
	// Low on the screen: above the box.
	const Box low{530, 460, 160, 16};
	l = place(low, 6, 0, 18, 100, 500);
	CHECK(l.above && l.shown == 6 && l.box.y + l.box.h == 460.0f);
	// A long list is cut at ten and scrolls to the current entry.
	l = place(a, 30, 25, 18, 100, 500);
	CHECK(l.shown == 10 && l.scrolls() && l.first == 16);
	CHECK(hit(l, 540, l.row(25).y + 1) == 25);
	scroll(l, 10);
	CHECK(l.first == 20);
	scroll(l, -40);
	CHECK(l.first == 0);
	CHECK(keepInView(0, 12, 10, 30) == 3);
	CHECK(keepInView(5, 2, 10, 30) == 2);
	CHECK(keepInView(5, 2, 10, 8) == 0);
}
