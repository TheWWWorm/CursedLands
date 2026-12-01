#include "../EIFormats_tutorialbook.h"
#include "ei_test.h"

using namespace ei;

// CL-533: the "Getting started" book sat at 225 of the height scale, which in a portrait window (720 x 1280) is inside
// the message log hung under the panel and the minimap. Godot's tutorial_panel.gd puts it a gap under
// GameHUD.top_bottom: below the log at the right edge in portrait, under the unit panel right of the action column in
// landscape, sized by the top row's scale.
EI_TEST_CASE(testTutorialBookUnderTheTopWidgets, "the tutorial book sits under the top widgets, below a portrait log") {
	for (const auto [w, h] : {std::pair{720.0f, 1280.0f}, std::pair{360.0f, 800.0f}, std::pair{1080.0f, 2400.0f}}) {
		const hud::Rect book = hud::tutorialBook(w, h);
		const hud::Layout log = hud::logLayout(w, h);
		const float logBottom = log.y(100);  // the log's frame ends at 800-unit y 100 (its 90-point window and tabs)
		CHECK(book.y > logBottom);           // before: 225 x h / 600 + gap, inside the log
		CHECK(book.x + book.w <= w && book.x > w * 0.5f);
		const float kt = hud::topScale(w, h);
		CHECK(book.w == std::max(28.0f, 28.0f * kt) && book.h == book.w);
		CHECK(book.y > 225.0f * kt);         // under the unit panel too
	}
	// Landscape: under the unit panel, right of the action column (40 points), as before but past the column.
	const hud::Rect wide = hud::tutorialBook(1920, 1080);
	CHECK(wide.y == 225.0f * 1.8f + 10.8f && wide.w == 28.0f * 1.8f);
	CHECK(wide.x == 40.0f * 1.8f + 10.8f);
	const hud::Rect small = hud::tutorialBook(800, 600);
	CHECK(small.x == 48.0f && small.y == 233.0f && small.w == 28.0f);
}
