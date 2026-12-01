#pragma once
#include "EIFormats_hud.h"
#include <algorithm>

namespace ei::hud {
// GameHUD.top_bottom (game_hud.gd): the bottom of the top widgets. Landscape: the unit panel's 225 at the top row's
// scale; portrait: under the message log hung below the panel and the minimap (logLayout).
inline float topBottom(float width, float height) {
	if (width >= height) return 225.0f * topScale(width, height);
	const Layout log = logLayout(width, height);
	return log.top + 100.0f * log.k();
}
// TutorialPanel._book ("Getting started", tutorial_panel.gd): a 28-point square at the top row's scale, a gap below
// topBottom; right of the action column (40 points wide at the height scale) in landscape, at the right edge in
// portrait. In screen pixels (CL-533: the port put it at 225 of the height scale, inside a portrait window's log).
inline Rect tutorialBook(float width, float height) {
	const float kt = topScale(width, height);
	const float side = std::max(28.0f, 28.0f * kt), gap = std::max(8.0f, 6.0f * kt);
	const float x = width < height ? width - side - gap : 40.0f * height / 600.0f + gap;
	return {x, topBottom(width, height) + gap, side, side};
}
}
