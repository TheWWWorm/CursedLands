// The HUD's unit panel (game/src/ui/unit_panel.gd UnitPanel) against values
// worked out by hand from the GDScript.
#include "../EIFormats_hud.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testUnitPanelSlideAndTabs, "unit panel slide and tabs") {
	hud::UnitPanel p;
	CHECK(hud::panelOffset(0.0f) == 0.0f && hud::panelOffset(1.0f) == 180.0f);
	CHECK(hud::panelOffset(0.25f) == 22.0f);  // 2 x 0.0625 x 180 = 22.5 -> 22
	CHECK(hud::panelOffset(0.75f) == 157.0f);  // (1 - 2 x 0.0625) x 180 = 157.5 -> 157
	CHECK(hud::panelTabAt(p, 10, 10) == hud::PanelTab::Toggle && hud::panelTabAt(p, 10, 115) == hud::PanelTab::General);
	CHECK(hud::panelTabAt(p, 10, 145) == hud::PanelTab::Parts && hud::panelTabAt(p, 10, 175) == hud::PanelTab::Attributes);
	CHECK(hud::panelTabAt(p, 10, 205) == hud::PanelTab::Effects && hud::panelTabAt(p, 10, 60) == hud::PanelTab::None);
	CHECK(hud::panelTipId(hud::PanelTab::Toggle) == 10100 && hud::panelTipId(hud::PanelTab::Effects) == 10104);
	// The toggle closes (sound) and the slide runs over 0.3 s.
	CHECK(hud::clickPanel(p, hud::PanelTab::Toggle) && !p.open);
	hud::advancePanel(p, 0.15f);
	CHECK(near(p.slide, 0.5f) && hud::panelOffset(p.slide) == 90.0f);
	CHECK(hud::panelTabAt(p, 10, 115) == hud::PanelTab::None);  // the view tabs slid away
	CHECK(hud::panelTabAt(p, 10, 10) == hud::PanelTab::Toggle);  // the toggle stays
	hud::advancePanel(p, 1.0f);
	CHECK(p.slide == 1.0f);
	// A view tab opens on its view, silently.
	CHECK(!hud::clickPanel(p, hud::PanelTab::Parts) && p.open && p.view == hud::PanelTab::Parts);
	// w_info keys: another view switches silently, the same one closes.
	hud::UnitPanel k;
	CHECK(!hud::keyPanel(k, hud::PanelTab::Attributes) && k.open && k.view == hud::PanelTab::Attributes);
	CHECK(hud::keyPanel(k, hud::PanelTab::Attributes) && !k.open);
	CHECK(hud::keyPanel(k, hud::PanelTab::General) && k.open && k.view == hud::PanelTab::General);
	CHECK(near(hud::panelText(p, {5, 5, 150, 15}).x, 25.0f - hud::panelOffset(p.slide)));
}

EI_TEST_CASE(testUnitPanelPick, "unit panel pick: examined, then hovered, then the first selected") {
	CHECK(hud::panelPick(5, true, 7, true, 9) == 5);
	CHECK(hud::panelPick(5, false, 7, true, 9) == 7);  // a fallen examined unit gives way
	CHECK(hud::panelPick(5, false, 7, false, 9) == 9);  // the first selected, living or not
	CHECK(hud::panelPick(0, true, 0, true, 0) == 0);
}

EI_TEST_CASE(testUnitPanelParts, "unit panel bars, parts and ruler") {
	CHECK(hud::panelPartRow(0.9f) == 126.0f && hud::panelPartRow(0.5f) == 133.0f && hud::panelPartRow(0.2f) == 140.0f);
	CHECK(near(hud::panelPartPos(0).x, 50) && near(hud::panelPartPos(5).y, 140));
	// The ruler: height 1.5 -> s 10, from 220 - 2200 (clipped by the window), 110 high.
	const auto r = hud::panelRuler(1.5f);
	CHECK(r.size() == 20 && near(r[0].y, -1980.0f) && near(r[0].h, 110.0f) && near(r[19].y, -1980.0f + 19 * 110.0f));
	CHECK(hud::panelRuler(0.0f).empty() && hud::panelRuler(-1.0f).empty());
	hud::PanelLayout l{1200};  // k 2
	hud::UnitPanel p;
	hud::PanelUnit u;
	// No unit: 4 tabs (8 tris), the arrow (1), three frame strips (6).
	CHECK(hud::panelParts(l, p, u).size() == 15);
	u.present = true;
	u.health = 0.5f;
	// General view of an NPC: + the health bar (frame + fill: 4 tris).
	auto tris = hud::panelParts(l, p, u);
	CHECK(tris.size() == 19);
	// UnitPanel._bar uses panel coordinates. Only _text adds the figure's 20 px origin.
	const hud::Tri& fill = tris[8 + 1 + 2];
	CHECK(near(fill.a.x, 80.0f) && near(fill.b.x, 180.0f) && near(fill.a.y, 380.0f) && near(fill.a.v, (256.0f - 154.0f) / 256.0f));
	// A party unit adds the stamina bar.
	u.party = true;
	u.stamina = 1.0f;
	CHECK(hud::panelParts(l, p, u).size() == 23);
	// Closed: the tabs, the arrow and the right strip only.
	p.open = false;
	p.slide = 1.0f;
	CHECK(hud::panelParts(l, p, u).size() == 8 + 1 + 2);
	// The figure's frame: info scale 2 and altitude 1 lower it by 0.5 at depth 9, scale 0.5.
	const hud::CamPoint c = hud::panelFigurePoint(2.0f, 1.0f), c0 = hud::panelFigurePoint(0.0f, 0.0f);
	CHECK(near(c.z, 9.0f) && near(c.y - c0.y, 0.5f) && near(c.x, c0.x) && near(hud::panelFigureScale(2.0f), 0.5f) && near(hud::panelFigureScale(0.0f), 1.0f));
}

EI_TEST_CASE(testUnitPanelLabelClearance, "unit panel numbers clear the bars and part labels stay centred") {
	hud::UnitPanel p;
	hud::PanelUnit u;
	u.present = u.party = true;
	u.health = u.stamina = 1.0f;
	u.partState[0] = 3;
	u.partFraction[0] = 0.75f;
	for (float height : {720.0f, 1440.0f, 2160.0f}) {
		const hud::PanelLayout l{height};
		p.view = hud::PanelTab::General;
		const auto general = hud::panelParts(l, p, u);
		for (int frame : {9, 13}) {
			const float valueLeft = l.x(hud::panelText(p, {130, 185, 30, 15}).x);
			CHECK(near(valueLeft - general[frame].b.x, l.x(5.0f)));
		}
		p.view = hud::PanelTab::Parts;
		const auto parts = hud::panelParts(l, p, u);
		const ei::Vec2 head = hud::panelPartPos(0);
		const hud::Rect name = hud::panelText(p, {head.x - 15, head.y, 90, 15});
		CHECK(near(l.x(name.x + name.w * 0.5f), (parts[9].a.x + parts[9].b.x) * 0.5f));
	}
}

EI_TEST_CASE(testUnitPanelHover, "hover brightens the pointed unit tab without selecting it") {
	const hud::UnitPanel p;
	const hud::PanelLayout l{2160};
	const hud::PanelUnit u;
	const auto normal = hud::panelParts(l, p, u);
	for (int i = 1; i < 5; ++i) {
		const hud::Rect r = hud::panelTabRect(hud::PanelTab(i));
		const hud::PanelTab hit = hud::panelTabAt(p, r.x + 10, r.y + 15);
		const auto pointed = hud::panelParts(l, p, u, hit);
		for (int j = 1; j < 5; ++j) {
			const size_t tri = size_t(j - 1) * 2;
			const float shade = pointed[tri].a.shade;
			if (i == j && hit != p.view) CHECK(shade > normal[tri].a.shade && shade < 1.0f);
			else CHECK(shade == normal[tri].a.shade);
		}
	}
}

EI_TEST_CASE(testUnitPanelAttributes, "unit panel attributes and effects") {
	// _speed: the human run 0.4 -> byte 51; tuning 1 x legs 1 -> 26 (25.5 rounds to even 26).
	CHECK(near(hud::panelSpeed(0.4f, 1.0f, 1.0f), 51.0f * 2.0f / 255.0f * (26.0f * 10.0f / 255.0f)));
	// A crippled leg (factor 0.5): 12.75 -> 13.
	CHECK(near(hud::panelSpeed(0.4f, 1.0f, 0.5f), 51.0f * 2.0f / 255.0f * (13.0f * 10.0f / 255.0f)));
	// _armor, unnamed: the natural armour rounded, x Absorption.
	const std::array<float, 7> nat{2.5f, 3.5f, 1.2f, 0, 0, 0, 4.0f};
	const int types[6] = {0, 1, 2, 2, 3, 3};
	bool counts[6] = {true, true, true, true, true, true};
	std::array<std::array<float, 7>, 4> worn{};
	auto a = hud::panelArmor(nat, false, 0.5f, types, counts, worn);
	CHECK(near(a[0], 1.0f) && near(a[1], 2.0f) && near(a[2], 0.5f) && near(a[6], 2.0f));  // 2.5 -> 2, 3.5 -> 4
	// Named: + the worn layers averaged by weight: a 10-point torso layer on general:
	// (30 x 10) / (10 + 30 + 15 x 4) = 3.
	worn[1][6] = 10.0f;
	a = hud::panelArmor(nat, true, 0.5f, types, counts, worn);
	CHECK(near(a[6], 4.0f + 3.0f) && near(a[0], 2.0f));
	// A severed part stops counting: without the head 300 / 90.
	counts[0] = false;
	a = hud::panelArmor(nat, true, 1.0f, types, counts, worn);
	CHECK(near(a[6], 4.0f + 300.0f / 90.0f, 1e-3f));
	std::vector<int> above, below;
	hud::panelArmorLists({5, 1, 3, 3, 0, 9, 3}, above, below);
	CHECK((above == std::vector<int>{0, 5}) && (below == std::vector<int>{1, 4}));
	CHECK(hud::panelConsiderKey(4, 1) == "string consider_more3" && hud::panelConsiderKey(1, 4) == "string consider_less3");
	CHECK(hud::panelConsiderKey(40, 1) == "string consider_more25" && hud::panelConsiderKey(1, 1) == "string consider_more0");
	// PAR-7d9c4ba: against a hero of 100000 experience (level 13) a level 9 monster is 4 below.
	CHECK(hud::panelConsiderKey(9, play::unitLevel(100000)) == "string consider_less4");
	CHECK(hud::panelConsiderKey(9, std::numeric_limits<int>::min()) == "string consider_less25");
	CHECK(hud::panelBestDamage({0, 1, 1, 0}) == 1 && hud::panelBestDamage({}) == -1);
	CHECK(hud::panelEffectSpell("invisible") == "invisibility" && hud::panelEffectSpell("strength") == "strength");
	CHECK(near(hud::panelEffectIcon(2).y, 98) && near(hud::panelEffectName(1).y, 65) && near(hud::panelEffectTime(0).y, 50));
	CHECK(hud::panelEffectSteps(44) == 2 && hud::panelEffectSteps(14) == 0);
	// More than six effects: the "more" mark in the effects view.
	hud::PanelLayout l{600};
	hud::UnitPanel p;
	p.view = hud::PanelTab::Effects;
	hud::PanelUnit u;
	u.present = true;
	u.effects = 6;
	const size_t six = hud::panelParts(l, p, u).size();
	u.effects = 7;
	CHECK(hud::panelParts(l, p, u).size() == six + 2);
}
