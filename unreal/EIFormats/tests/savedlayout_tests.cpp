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

EI_TEST_CASE(testSavedLayoutQuestOverlay, "saved side quest overlays: the rows' overlays keep their places, the active one plays (CL-322, CL-730)") {
	using savedlayout::QuestOverlay;
	const auto ids = [](const std::vector<QuestOverlay>& v) {
		std::string out;
		for (const QuestOverlay& o : v) out += o.id + "@" + std::to_string(o.after) + (o.retired ? "r" : "") + (o.moved ? "m" : "") + " ";
		return out;
	};
	// A new zone, or a save that merged none: the campaign's active quest, after the saved AddMob files.
	CHECK(ids(savedlayout::questOverlays({}, "", 0, 0, "sq_bandits")) == "sq_bandits@0m ");
	CHECK(ids(savedlayout::questOverlays({}, "", 0, 2, "sq_bandits")) == "sq_bandits@2m ");
	CHECK(savedlayout::questOverlays({}, "", 0, 0, "").empty());
	CHECK(savedlayout::questOverlays({}, "q:", 0, 0, "").empty() && savedlayout::questOverlays({}, "zone", 0, 0, "").empty());
	// A save before the list: its one recorded overlay at its place, ids as the quest map has them.
	CHECK(ids(savedlayout::questOverlays({}, "q:sq_wolves", 0, 2, "sq_wolves")) == "sq_wolves@0 ");
	// Finished since the save: its records keep their places and it retires (before: it merged and played again).
	CHECK(ids(savedlayout::questOverlays({}, "q:sq_wolves", 0, 2, "")) == "sq_wolves@0r ");
	// CL-730: another quest of the map taken since: the old one retires, the new one follows the saved files
	// (before: the old one merged again and the new one never did).
	CHECK(ids(savedlayout::questOverlays({}, "q:sq_wolves", 0, 2, "sq_bandits")) == "sq_wolves@0r sq_bandits@2m ");
	// The list: every recorded overlay in order, the active one playing where it was recorded.
	CHECK(ids(savedlayout::questOverlays({{"sq_wolves", 0, true, true}, {"sq_bandits", 2, false, true}}, "q:sq_bandits", 2, 3, "sq_bandits"))
		== "sq_wolves@0rm sq_bandits@2m ");
	CHECK(ids(savedlayout::questOverlays({{"sq_wolves", 0, true, true}, {"sq_bandits", 2, false, true}}, "q:sq_bandits", 2, 3, "sq_bears"))
		== "sq_wolves@0rm sq_bandits@2rm sq_bears@3m ");
	// Places stay within the saved files; a repeated id counts once.
	CHECK(ids(savedlayout::questOverlays({{"sq_wolves", 5, false, true}, {"sq_wolves", 1, false, true}}, "", 0, 3, "sq_wolves")) == "sq_wolves@3m ");
	CHECK(ids(savedlayout::questOverlays({}, "q:z12q1", -1, 3, "z12q1")) == "z12q1@0 ");
}


