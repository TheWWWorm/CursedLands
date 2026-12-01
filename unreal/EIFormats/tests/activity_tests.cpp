// The active-object set's rules against object_activity.gd.
#include "../EIFormats_activity.h"
#include "ei_test.h"

using namespace ei::activity;

EI_TEST_CASE(activityWakeRadius, "activity wake radius and offsets") {
	CHECK(near(wakeRadius(15.0f, 3.0f), 50.0f));
	// A 50 m radius: lim 1.5625. Offsets with ex^2 + ey^2 < 2.44: |dx|,|dy| <= 2, not both at 3.
	const auto offs = wakeOffsets(50.0f);
	bool centre = false, two = false, three = false;
	for (const auto& o : offs) {
		centre |= o.first == 0 && o.second == 0;
		two |= o.first == 2 && o.second == 2;
		three |= o.first == 3 || o.second == 3;
	}
	CHECK(centre);
	CHECK(two);
	CHECK(!three);
	CHECK(offs.size() == 25);
	CHECK(wakeOffsets(0.0f).empty());
	CHECK(wakeOffsets(1000.0f).size() == 21 * 21);
}

// ACC-53f4846 (58d3d0): the sector is the 0.5 m AI cell round(2v - 0.5) divided by 32 toward zero, 16 m wide.
EI_TEST_CASE(activityCellsNegative, "activity sectors are 16 m of AI cells") {
	CHECK(cellOf(15.9f, 0.0f).first == 0);   // cell 31
	CHECK(cellOf(16.0f, 0.0f).first == 1);   // cell round(31.5) = 32
	CHECK(cellOf(31.9f, 0.0f).first == 1);   // 32 m cells (Godot's reading) would give 0
	CHECK(cellOf(32.0f, 0.0f).first == 2);
	CHECK(cellOf(-0.1f, -32.1f).first == 0);  // cell -1 / 32 toward zero
	CHECK(cellOf(-0.1f, -32.1f).second == -2);  // cell -65
}

EI_TEST_CASE(activityExpire, "activity counter expiry keeps alert units") {
	CHECK(rearm(0) == 128);
	CHECK(rearm(2) == 142);
	CHECK(rearm(16) == 128 + ((16 * 7) & 15));
	CHECK(expire(5, 1, false) == 4);
	CHECK(expire(1, 2, false) == 0);
	CHECK(expire(1, 2, true) == rearm(2));
}
