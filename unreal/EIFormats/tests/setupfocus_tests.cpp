// AUD-81de05f: the Game setup screen drew its focus frame around Start game whatever the arrows, Tab and Enter
// worked on; Godot's buttons draw the focus they hold. ei::menu::setupFocusFrame is the frame of the focused control.
#include "../EIFormats_setupfocus.h"
#include "ei_test.h"

using namespace ei;

namespace {
bool Inside(const hud::Rect& inner, const hud::Rect& outer) {
	return inner.x > outer.x && inner.y > outer.y && inner.x + inner.w < outer.x + outer.w && inner.y + inner.h < outer.y + outer.h;
}
}  // namespace

EI_TEST_CASE(testSetupFocusFrameFollowsFocus, "AUD-81de05f: the setup focus frame is drawn inside the focused control") {
	const menu::SetupLayout l = menu::setup(40.0f, 60.0f, 26.0f, 40.0f, 40.0f);
	const hud::Rect controls[5] = {l.choice[0], l.choice[1], l.back, l.start, l.mods};
	for (int c = 0; c < 5; ++c) {
		const hud::Rect f = menu::setupFocusFrame(l, c);
		CHECK(Inside(f, controls[c]));
		// Only the focused control holds the frame (before: always Start game).
		for (int o = 0; o < 5; ++o)
			if (o != c) CHECK(!Inside(f, controls[o]));
	}
	// Shift+Tab from Start game reaches Mods and rules (EIGameSetup's order 0, 1, 4, 3, 2): the frame goes with it.
	CHECK(Inside(menu::setupFocusFrame(l, 4), l.mods) && !Inside(menu::setupFocusFrame(l, 4), l.start));
	// An unknown control is the initial focus, Start game.
	CHECK(Inside(menu::setupFocusFrame(l, -1), l.start));
}
