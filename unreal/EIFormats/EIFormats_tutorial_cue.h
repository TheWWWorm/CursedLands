#pragma once
// The hint card's cue (ui/tutorial_panel.gd TutorialPanel.cue_rect / _draw):
// a slow breathing outline round the HUD element a topic teaches, in screen
// pixels, from the HUD's layout (EIFormats_hud.h). Header only.
#include "EIFormats_hud.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace ei {
namespace tutorial {

// What the HUD shows now: the screen, the dial's side, the panels' open /
// slide states, the counts of faces, weapons and spells, and the cell of the
// healing spell the context found (-1 none).
struct CueState {
	float width = 800, height = 600, dial = 0;
	bool logOpen = true, mapOpen = true, panelOpen = true;
	float logSlide = 0, mapSlide = 0, panelSlide = 0;
	int faces = 0, weapons = 0, spells = 0, healSlot = -1;
	std::vector<hud::Rect> faceCells;  // the drawn strip (hud::faceStrip); empty: `faces` own cells
};

inline hud::Rect cueUnion(const hud::Rect& a, const hud::Rect& b) {
	if (a.w <= 0 || a.h <= 0) return b;
	const float x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
	return {x0, y0, std::max(a.x + a.w, b.x + b.w) - x0, std::max(a.y + a.h, b.y + b.h) - y0};
}

// cue_rect: the taught element's rectangle (w = 0: no cue). zt1 / zt9 / zt13
// the move dial, zt4 the clock; zt7 the healing spell's cell; zt10 the
// minimap's map (closed: its toggle); zt11 the log's Messages tab (closed:
// its toggle); zt12 the unit panel's Parts tab (closed: its toggle); zt17 the
// weapon cells, zt18 the belt, zt20 the party's faces. zt14 / zt22 (the
// action column's steal) have none in the port: it has no action column.
inline hud::Rect cueRect(const std::string& id, const CueState& s) {
	const float k = s.height / 600.0f;
	if (id == "zt1" || id == "zt9" || id == "zt13") return s.dial > 0 ? hud::Rect{0, s.height - s.dial, s.dial, s.dial} : hud::Rect{};
	if (id == "zt4") return s.dial > 0 ? hud::Rect{s.width - s.dial, s.height - s.dial, s.dial, s.dial} : hud::Rect{};
	if (id == "zt7") return s.healSlot >= 0 && s.healSlot < s.spells ? hud::spellCell(s.healSlot, s.spells, s.width, s.height) : hud::Rect{};
	if (id == "zt10") {
		hud::MapLayout l;
		l.width = s.width;
		l.height = s.height;
		if (!s.mapOpen) return {l.x(780), l.y(0), 20 * k, 30 * k};
		const float off = hud::minimapOffset(s.mapSlide);
		return {l.x(hud::MinimapView.x + off), l.y(hud::MinimapView.y), hud::MinimapView.w * k, hud::MinimapView.h * k};
	}
	if (id == "zt11") {
		hud::Layout l;
		l.width = s.width;
		l.height = s.height;
		if (!s.logOpen) {
			const hud::Rect t = hud::logToggleRect(s.logSlide);
			return {l.x(t.x), t.y * k, t.w * k, t.h * k};
		}
		// The Messages tab (185, 0, 30 x 20), with the window's slide; the log is
		// anchored to the top (its y in points from the top).
		return {l.x(185), (0 + hud::logOffset(s.logSlide)) * k, 30 * k, 20 * k};
	}
	if (id == "zt12") {
		const hud::Rect t = hud::panelTabRect(s.panelOpen ? hud::PanelTab::Parts : hud::PanelTab::Toggle);
		const float off = s.panelOpen ? -hud::panelOffset(s.panelSlide) : 0.0f;
		return {(t.x + off) * k, t.y * k, t.w * k, t.h * k};
	}
	hud::Rect out;
	if (id == "zt17")
		for (int i = 0; i < std::min(s.weapons, 4); ++i) out = cueUnion(out, hud::weaponCell(i, s.dial, s.height));
	if (id == "zt18" && s.dial > 0)
		for (int i = 0; i < hud::BeltSlotCount; ++i) out = cueUnion(out, hud::beltCell(i, s.dial, s.width, s.height));
	if (id == "zt20") {
		hud::Layout l;
		l.width = s.width;
		l.height = s.height;
		for (int i = 0; i < (s.faceCells.empty() ? s.faces : int(s.faceCells.size())); ++i) {
			const hud::Rect c = s.faceCells.empty() ? hud::faceCell(i, s.faces) : s.faceCells[size_t(i)];
			out = cueUnion(out, {l.x(c.x), l.y(c.y), c.w * k, c.h * k});
		}
	}
	return out;
}

// _draw's outline: grown by 3 (filled at 0.12, the 2-pixel edge at the
// breath) and by 6 (1 pixel at 0.35 of it); the breath 0.65 + 0.25
// sin((DWELL - remaining) 2 pi / 2.4).
inline float cueBreath(float remaining, float dwell = 9.0f) {
	return 0.65f + 0.25f * std::sin((dwell - remaining) * 6.28318530718f / 2.4f);
}

}  // namespace tutorial
}  // namespace ei
