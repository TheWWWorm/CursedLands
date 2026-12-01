// The Load / Save screen's remake extras (EIFormats_hud.h ei::saves; ui/load_panel.gd
// _select / _single, game/save_info.gd rename_to).
#include "../EIFormats_hud.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testSaveSelection, "load screen selection and renaming") {
	saves::Selection s;
	saves::select(s, 2, 10);
	CHECK(s.sel == 2 && s.anchor == 2 && s.marked == std::set<int>({2}) && saves::single(s));
	saves::select(s, 5, 10, true);  // Shift: 2..5
	CHECK(s.sel == 5 && s.anchor == 2 && s.marked == std::set<int>({2, 3, 4, 5}) && !saves::single(s));
	saves::select(s, 8, 10, false, true);  // Ctrl: 8 added, the anchor there
	CHECK(s.marked == std::set<int>({2, 3, 4, 5, 8}) && s.anchor == 8);
	saves::select(s, 3, 10, false, true);  // Ctrl on a marked one: off
	CHECK(s.marked == std::set<int>({2, 4, 5, 8}) && s.anchor == 3);
	saves::select(s, 1, 10, true, true);  // Ctrl + Shift: the range 1..3 added
	CHECK(s.marked == std::set<int>({1, 2, 3, 4, 5, 8}));
	saves::select(s, 6, 10, true);  // Shift alone: 3..6 only
	CHECK(s.marked == std::set<int>({3, 4, 5, 6}));
	saves::select(s, 99, 10);  // a plain click: one, clamped
	CHECK(s.sel == 9 && s.marked == std::set<int>({9}) && saves::single(s));
	saves::select(s, 0, 0);
	CHECK(s.sel == -1 && s.marked.empty() && s.anchor == -1 && !saves::single(s));
	// rename_to's name: stripped, at most 60 characters (UTF-8 counted as such), no line break.
	std::string out;
	CHECK(saves::renameName("  Before the gate ", out) && out == "Before the gate");
	CHECK(!saves::renameName("two\nlines", out) && !saves::renameName(std::string(61, 'x'), out));
	std::string cyr;
	for (int i = 0; i < 60; ++i) cyr += "\xd0\x96";  // 60 two-byte letters
	CHECK(saves::renameName(cyr, out) && out == cyr && !saves::renameName(cyr + "\xd0\x96", out));
}
