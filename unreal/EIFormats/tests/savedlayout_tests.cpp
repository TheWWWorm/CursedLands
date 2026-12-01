// AUD-907ca12: a saved zone's rows keyed by spawn index; a missing saved AddMob file shifts the later files' records.
#include "../EIFormats_savedlayout.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testSavedLayoutAddedMobs, "saved AddMob layout: a missing file refuses the save") {
	// The zone's two records (ids 10, 11), then extra file A (6001) and file B (6002), as saved.
	const std::vector<savedlayout::Row> rows = {{true, true, 10}, {true, true, 11}, {true, true, 6001}, {true, true, 6002}};
	CHECK(savedlayout::addedMobsRestored(2, 2));
	CHECK(savedlayout::matches(rows, 2, 2, {10, 11, 6001, 6002}));
	// File A is unavailable now: B's actor takes A's index (the audit's probe gave it id 6001 and A's HP).
	CHECK(!savedlayout::addedMobsRestored(2, 1));
	CHECK(!savedlayout::matches(rows, 2, 1, {10, 11, 6002}));
	// A layout shift with every file present (a side quest overlay no longer merged ahead of them).
	CHECK(!savedlayout::matches(rows, 2, 2, {11, 6001, 6002, 7000}));
	CHECK(!savedlayout::matches(rows, 2, 2, {10, 11, 6002, 6001}));
	// A restored dynamic id has no authored record; an absent row does not count; an empty record describes nothing.
	CHECK(savedlayout::matches({{true, true, 10}, {true, true, 4294967297LL}, {false, true, 10}}, 0, 0, {10, 11, 12}));
	CHECK(savedlayout::matches({}, 0, 0, {10, 11}));
	CHECK(!savedlayout::matches({}, 1, 0, {10, 11}));
	// Rows without a saved identity (older saves) keep the count check only.
	CHECK(savedlayout::matches({{true, false, 0}, {true, false, 0}}, 0, 0, {10, 11}));
	CHECK(!savedlayout::matches({{true, false, 0}}, 0, 0, {10, 11}));
}

EI_TEST_CASE(testSavedLayoutQuestOverlay, "saved side quest overlay: a restored zone merges the one its rows used (CL-322)") {
	// Finished since the save: no active quest, the recorded overlay still merges.
	CHECK(savedlayout::overlayToMerge("q:sq_wolves", "") == "sq_wolves");
	// The recorded one before another active quest on the map.
	CHECK(savedlayout::overlayToMerge("q:sq_wolves", "sq_bandits") == "sq_wolves");
	// A new zone, or a save that merged none: the campaign's active quest.
	CHECK(savedlayout::overlayToMerge("", "sq_bandits") == "sq_bandits");
	CHECK(savedlayout::overlayToMerge("", "").empty());
	CHECK(savedlayout::overlayToMerge("q:", "sq_bandits") == "sq_bandits");
	CHECK(savedlayout::overlayToMerge("zone", "") .empty());
}

EI_TEST_CASE(testSavedLayoutQuestUnitsPlace, "saved side quest units: after the saved AddMob files when taken since (CL-324)") {
	// Saved without an overlay, two AddMob files: the quest taken since puts its units after both files' rows.
	CHECK(savedlayout::questUnitsAfterMobs("", 0, 2) == 2);
	CHECK(savedlayout::questUnitsAfterMobs("", 0, 0) == 0);
	// Merged at arrival (the old saves' place): the quest's units right after the zone's own.
	CHECK(savedlayout::questUnitsAfterMobs("q:z12q1", 0, 2) == 0);
	// Taken since, then saved again: the recorded place, kept within the saved files.
	CHECK(savedlayout::questUnitsAfterMobs("q:z12q1", 2, 3) == 2);
	CHECK(savedlayout::questUnitsAfterMobs("q:z12q1", 5, 3) == 3 && savedlayout::questUnitsAfterMobs("q:z12q1", -1, 3) == 0);
}
