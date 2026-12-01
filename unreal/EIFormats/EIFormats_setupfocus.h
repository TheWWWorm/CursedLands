#pragma once
// AUD-81de05f: the Game setup screen's keyboard focus frame.
#include "EIFormats_hud.h"

namespace ei::menu {
// The rect of a Game setup control (0 Normal, 1 Easy, 2 Back, 3 Start game, 4 Mods and rules) in dialog units;
// an unknown control is Start game, the screen's initial focus.
inline hud::Rect setupControl(const SetupLayout& l, int control) {
	switch (control) {
		case 0: return l.choice[0];
		case 1: return l.choice[1];
		case 2: return l.back;
		case 4: return l.mods;
		default: return l.start;
	}
}
// The focus frame, two units inside the focused control (difficulty_panel.gd: Start has the initial focus and each
// ordinary button draws the focus it holds). Before, the frame stayed on Start while the arrows, Tab and Enter
// worked on another control.
inline hud::Rect setupFocusFrame(const SetupLayout& l, int focused) {
	const hud::Rect r = setupControl(l, focused);
	return {r.x + 2.0f, r.y + 2.0f, r.w - 4.0f, r.h - 4.0f};
}
}  // namespace ei::menu
