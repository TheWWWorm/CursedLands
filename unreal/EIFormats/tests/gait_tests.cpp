// The order gait (EIFormats_gait.h) against the original's order pipeline
// replayed in Unicorn (tools/tests/fixtures/original_move_gait.json).
#include "../EIFormats_gait.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testOrderGait, "order gait") {
	// Source: 0 script MoveToPoint, 1 click, 2 double-click, 3 attack, 4 double-clicked attack.
	// The original's gait (unit+0x264) per party, gait (2 walk, 3 run) and combat flag:
	//   party walk / walk+flag / run / run+flag, then the same outside the party.
	const int expected[5][8] = {
		{2, 2, 3, 3, 2, 3, 3, 3},
		{2, 2, 3, 3, 2, 3, 3, 3},
		{3, 3, 3, 3, 3, 3, 3, 3},
		{2, 2, 3, 3, 3, 3, 3, 3},
		{3, 3, 3, 3, 3, 3, 3, 3},
	};
	for (int source = 0; source < 5; ++source) {
		for (int i = 0; i < 8; ++i) {
			const bool party = i < 4, run = (i & 2) != 0, flag = (i & 1) != 0;
			const bool doubleClick = source == 2 || source == 4;
			const bool attack = source >= 3;  // an attack order sets the combat flag
			CHECK((play::orderRuns(true, party, run, doubleClick, flag || attack) ? 3 : 2) == expected[source][i]);
		}
	}
	// Kneeling or crawling: no order runs (the gate needs move mode 2).
	CHECK(!play::orderRuns(false, true, true, true, true));
	CHECK(!play::orderRuns(false, false, false, false, true));
}

EI_TEST_CASE(testHitReactsWhileMoving, "a moving non-human takes a hit without a reaction") {
	// 0x547890 builds a moving unit's reaction with 550a80(..., 0, 1): the human's moving-hit rows,
	// nothing for another race; a standing unit (550a80(..., 0, 0)) flinches whatever its race.
	CHECK(play::hitReacts(true, true));
	CHECK(play::hitReacts(true, false));
	CHECK(play::hitReacts(false, false));
	CHECK(!play::hitReacts(false, true));
}
