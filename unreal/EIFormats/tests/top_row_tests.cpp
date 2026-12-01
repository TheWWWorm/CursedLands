#include "../EIFormats_hud.h"
#include "ei_test.h"

using namespace ei;

// AUD-68030ba: both top-corner panels scaled by the height alone, so in a narrow (portrait) window the unit panel ran
// under the minimap: at 360 x 800 the panel's body ended at x 247 and the minimap began at x 113, and a press there
// went to both. Godot (game_hud.gd top_scale) fits both panels and a gap across: min(h / 600, w / 380). The log's
// portrait layout already hung under that row (AUD-1e10b08); the panels now use the same scale.
EI_TEST_CASE(testTopRowPanelsShareTheWidth, "the unit panel and the minimap do not overlap in a narrow window") {
	for (const auto [w, h] : {std::pair{360.0f, 800.0f}, std::pair{540.0f, 960.0f}, std::pair{1080.0f, 1920.0f}}) {
		const hud::PanelLayout panel{h, w};
		const hud::MapLayout map{w, h};
		CHECK(panel.k() == map.k());
		CHECK(panel.k() <= w / 380.0f + 1e-5f);
		CHECK(panel.x(185) <= map.x(hud::MinimapView.x));  // the panel's body ends left of the minimap's view
		hud::Minimap m;
		int both = 0;
		for (float y = 0; y < 230 * panel.k(); y += 2)
			for (float x = 0; x < w; x += 2) {
				const bool onPanel = hud::Rect{0, 0, 185, 225}.contains(x / panel.k(), y / panel.k());
				both += onPanel && hud::minimapHas(m, map.x800(x), map.y800(y));
			}
		CHECK(both == 0);
		// The tabs answer at the panel's own scale on both seats (panelTabAtScreen).
		hud::UnitPanel p;
		CHECK(hud::panelTabAtScreen(p, 10 * panel.k(), 115 * panel.k(), w, h) == hud::PanelTab::General);
	}
	// A landscape screen keeps the original's height scale.
	CHECK(hud::topScale(1920, 1080) == 1.8f && (hud::MapLayout{1920, 1080}.k() == 1.8f));
	CHECK(hud::PanelLayout{1080}.k() == 1.8f && (hud::PanelLayout{1080, 1920}.k() == 1.8f));
	CHECK(hud::topScale(800, 600) == 1.0f);
	hud::UnitPanel p;
	CHECK(hud::panelTabAtScreen(p, 18, 207, 1920, 1080) == hud::panelTabAt(p, 10, 115));
}
