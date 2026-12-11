#pragma once

#include "EIFormats.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace ei::cursor {
enum Kind {
	Default, Attack, Spell, Wait, Use, Up, UpRight, Right, DownRight, Down, DownLeft, Left, UpLeft,
	Cancel, Talk, Move, Head, Body, LeftHand, RightHand, LeftLeg, RightLeg, Camera, SpellCancel, Steal, Count
};

inline Kind followCursor(bool selected, bool livingTarget) {
	return selected && livingTarget ? Move : Cancel;
}

inline Kind attackCursor(int aim, bool forced) {
	if (aim >= 0 && aim < 6) return Kind(int(Head) + aim);
	return forced ? Attack : Default;
}

inline const char* name(Kind kind) {
	constexpr const char* names[] = {"cursor_default", "cursor_attack", "cursor_spell", "cursor_wait", "cursor_use",
		"cursor_scroll_u", "cursor_scroll_ur", "cursor_scroll_r", "cursor_scroll_dr", "cursor_scroll_d", "cursor_scroll_dl",
		"cursor_scroll_l", "cursor_scroll_ul", "cursor_cancel", "cursor_talk", "cursor_move", "cursor_attack_hd",
		"cursor_attack_bd", "cursor_attack_lh", "cursor_attack_rh", "cursor_attack_ll", "cursor_attack_rl", "cursor_camera",
		"cursor_spellcancel", "cursor_steal"};
	static_assert(sizeof(names) / sizeof(names[0]) == Count);
	return names[kind];
}

inline Kind scroll(int x, int y) {
	constexpr Kind grid[3][3] = {{UpLeft, Up, UpRight}, {Left, Default, Right}, {DownLeft, Down, DownRight}};
	return grid[std::clamp(y, -1, 1) + 1][std::clamp(x, -1, 1) + 1];
}

// CameraRig.edge from the pointer: -1, 0 or 1 on each axis within `border` pixels of the screen's sides.
inline void edgeAt(float x, float y, int width, int height, int border, int& edgeX, int& edgeY) {
	edgeX = int(x > width - 1 - border) - int(x < border);
	edgeY = int(y > height - 1 - border) - int(y < border);
}

// What either seat knows under its pointer for Game._update_cursor's field rule (the camera, the interface and
// a party face are each seat's own checks before it).
struct FieldHover {
	int edgeX = 0, edgeY = 0;                 // rig.edge
	bool selected = false;                    // a selected unit (Game.selected[0])
	int selectedCount = 0;
	bool alt = false, ctrl = false;           // _forced_mode: Alt, Ctrl (or a touch force)
	int aim = -1;                             // held_aim()
	enum class Pending { None, Follow, Science, Spell } pending = Pending::None;  // pending_spell (a belt item too)
	bool unit = false, unitDead = false, unitOwn = false, unitSelected = false, unitHostile = false;
	bool revive = false;                      // revive_target(u)
	bool village = false, talkable = false;   // session.shop_available(), can_talk_to(u)
};
// The tests that cost a pick, asked only when the rule reaches them.
struct FieldProbes {
	std::function<bool()> anyExit, openExit, lever, pendingValid;
	// PAR-2baef0c: a lever a plain hover may use (not flagged 0xBBAC0007, game.exe 0x63a0a5); the Use-skill aim
	// asks `lever`. Unset, the plain hover asks `lever`.
	std::function<bool()> directLever;
};

// Game.pending_cursor on a party portrait. Use/Steal targets the field only.
inline Kind portrait(FieldHover::Pending pending, bool selected, bool living, const std::function<bool()>& valid) {
	if (pending == FieldHover::Pending::Follow) return followCursor(selected, living);
	if (pending == FieldHover::Pending::Spell) return valid && valid() ? Spell : SpellCancel;
	return Default;
}

// Game._update_cursor after the camera and interface checks: scroll arrows, the forced modes, Follow, Science,
// a pending spell or item, revive, the village, then the normal mode's own unit, corpse, living unit, lever and open
// exit. The original shows the lever's hand only with exactly one unit selected; the remake shows it with any
// selection, since the click sends the best operator of the whole selection (owner decision 2026-11-21, CL-159).
inline Kind field(const FieldHover& h, const FieldProbes& p) {
	auto ask = [](const std::function<bool()>& f) { return f && f(); };
	if (h.edgeX || h.edgeY) return scroll(h.edgeX, h.edgeY);
	if (h.selected) {
		if (h.alt) return ask(p.anyExit) ? Move : Default;
		const Kind strike = attackCursor(h.aim, h.ctrl);
		if (strike != Default) return strike;
	}
	const bool living = h.unit && !h.unitDead;
	switch (h.pending) {
	case FieldHover::Pending::Follow:
	case FieldHover::Pending::Spell: return portrait(h.pending, h.selected, living, p.pendingValid);
	// PAR-ace709f: over any party member, selected or not, the cancel hand (ei-rebuild ui_battle.cpp:1253-1260
	// HoverUnit; the click refuses a party member too, FieldScienceChoice).
	case FieldHover::Pending::Science: return living ? (h.unitSelected || h.unitOwn ? Cancel : Steal) : (ask(p.lever) ? Use : Cancel);
	case FieldHover::Pending::None: break;
	}
	if (h.revive) return Use;
	if (h.village) {
		if (living) return h.talkable ? Talk : Default;
		return ask(p.openExit) ? Move : Default;
	}
	if (h.unit && h.unitOwn) return Default;
	if (h.unit && h.unitDead) return h.selected ? Use : Default;
	if (h.unit) return h.selected && h.unitHostile ? Attack : Default;
	if (h.selected && ask(p.directLever ? p.directLever : p.lever)) return Use;
	if (h.selected && ask(p.openExit)) return Move;
	return Default;
}

inline Vec2 hotspot(Kind kind) {
	constexpr Vec2 scrollSpots[] = {{16, 0}, {31, 0}, {31, 16}, {31, 31}, {16, 31}, {0, 31}, {0, 16}, {0, 0}};
	return kind >= Up && kind <= UpLeft ? scrollSpots[int(kind) - Up] : Vec2{};
}

// GameCursor.size_px: Automatic preserves the original height-based size.
// Positive saved choices select literal screen pixels, independent of DPI.
inline int size(int height, int choice = 0) {
    constexpr int fixed[] = {32, 48, 64};
    return choice > 0 ? fixed[std::clamp(choice - 1, 0, 2)]
        : std::clamp(int(std::lround(height * (32.0 / 600.0))), 32, 256);
}

// The original 32 px strips are bottom-up. Key the near-black background as
// GameCursor.frames does; preserve partial alpha at each sprite's edges.
inline bool prepareStrip(Image& image) {
	if (!image.valid() || image.height != 32 || image.width % 32 != 0 ||
		image.rgba().size() != size_t(image.width) * 32 * 4) return false;
	image.mips.resize(1);
	auto& pixels = image.mips.front();
	const size_t stride = size_t(image.width) * 4;
	for (int y = 0; y < 16; ++y)
		std::swap_ranges(pixels.begin() + size_t(y) * stride, pixels.begin() + size_t(y + 1) * stride,
			pixels.begin() + size_t(31 - y) * stride);
	for (size_t i = 0; i < pixels.size(); i += 4)
		if (std::max({pixels[i], pixels[i + 1], pixels[i + 2]}) < 8) pixels[i + 3] = 0;
	return true;
}

// AUD-3cb0348: one filtered texture holds every frame, so an enlarged frame's last column blended in the next frame's
// first (a thin mark beside the arrow at 64 px and the automatic 4K size). Each 32 px frame gets a FramePad gutter on
// both sides that repeats its own edge column, as an isolated frame clamped at its edge would read; frame f's pixels
// then start at f * FrameStride + FramePad. Run after prepareStrip.
constexpr int FramePad = 1, FrameStride = 32 + 2 * FramePad;
inline bool padStrip(Image& image) {
	if (!image.valid() || image.height != 32 || image.width % 32 != 0 || image.rgba().size() != size_t(image.width) * 32 * 4) return false;
	const int frames = image.width / 32, width = frames * FrameStride;
	const auto& from = image.rgba();
	std::vector<uint8_t> out(size_t(width) * 32 * 4);
	for (int y = 0; y < 32; ++y)
		for (int x = 0; x < width; ++x) {
			const int f = x / FrameStride, inside = std::clamp(x % FrameStride - FramePad, 0, 31);
			const size_t src = (size_t(y) * image.width + size_t(f * 32 + inside)) * 4, dst = (size_t(y) * width + size_t(x)) * 4;
			std::copy_n(from.begin() + src, 4, out.begin() + dst);
		}
	image.mips.assign(1, std::move(out));
	image.width = width;
	return true;
}
// A frame's texels in a padded strip of `frames`, as fractions of its width.
inline std::array<float, 2> frameUV(int frame, int frames) {
	const float width = float(frames * FrameStride);
	return {float(frame * FrameStride + FramePad) / width, float(frame * FrameStride + FramePad + 32) / width};
}

struct Animation {
	double remainder = 0;
	std::array<int, Count> frames{};
	int step(Kind shown, int count, double dt) {
		remainder += dt;
		const int steps = int(remainder / 0.125);
		remainder -= steps * 0.125;
		return frames[shown] = (frames[shown] + steps) % count;
	}
};
}  // namespace ei::cursor
