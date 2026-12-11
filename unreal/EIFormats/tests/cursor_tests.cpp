#include "../EIFormats_cursor.h"
#include "ei_test.h"

EI_TEST_CASE(testOriginalCursorStrips, "original cursor strip, hot spots and independent animation") {
	using namespace ei::cursor;
	ei::Image strip;
	CHECK(!prepareStrip(strip));
	strip.width = 64;
	strip.height = 32;
	strip.mips.emplace_back(64 * 32 * 4, 1);
	const int last = (31 * 64 + 32) * 4;
	strip.mips[0][last] = 40;
	strip.mips[0][last + 3] = 192;
	CHECK(prepareStrip(strip));
	CHECK(strip.rgba()[32 * 4] == 40 && strip.rgba()[32 * 4 + 3] == 192);
	CHECK(strip.rgba()[3] == 0);
	// AUD-3cb0348: an opaque first column in frame 1 beside frame 0's transparent last column. Padded, frame 0's right
	// gutter repeats frame 0 (transparent) and frame 1's left gutter repeats frame 1, so the filter never meets the other.
	{
		ei::Image two;
		two.width = 64;
		two.height = 32;
		two.mips.emplace_back(64 * 32 * 4, 0);
		for (int y = 0; y < 32; ++y) two.mips[0][(size_t(y) * 64 + 32) * 4 + 3] = 255;
		CHECK(padStrip(two) && two.width == 2 * FrameStride && two.rgba().size() == size_t(two.width) * 32 * 4);
		const auto alpha = [&](int x, int y) { return two.rgba()[(size_t(y) * two.width + size_t(x)) * 4 + 3]; };
		CHECK(alpha(FrameStride - 1, 5) == 0 && alpha(FramePad + 31, 5) == 0);  // frame 0's last column and its gutter
		CHECK(alpha(FrameStride, 5) == 255 && alpha(FrameStride + FramePad, 5) == 255);  // frame 1's gutter and first column
		const auto uv = frameUV(1, 2);
		CHECK(uv[0] == float(FrameStride + FramePad) / float(two.width) && uv[1] == float(FrameStride + FramePad + 32) / float(two.width));
		CHECK(frameUV(0, 2)[1] * two.width == float(FramePad + 32));
		ei::Image bad;
		CHECK(!padStrip(bad));
	}
	CHECK(scroll(-1, 1) == DownLeft && scroll(1, 0) == Right && scroll(0, 0) == Default);
	CHECK(hotspot(DownRight).x == 31 && hotspot(Up).x == 16 && hotspot(Talk).y == 0);
	CHECK(size(450) == 32 && size(1440) == 77 && size(2160) == 115);
	Animation a;
	CHECK(a.step(Attack, 4, .1) == 0 && a.step(Attack, 4, .025) == 1);
	CHECK(a.step(Talk, 2, .125) == 1 && a.step(Attack, 4, .25) == 3 && a.step(Attack, 4, .125) == 0);
	CHECK(std::string(name(Head)) == "cursor_attack_hd" && std::string(name(RightLeg)) == "cursor_attack_rl");
}

EI_TEST_CASE(testAimedCursorParts, "armed strikes keep the selected body part on the cursor") {
    using namespace ei::cursor;
    const Kind expected[] = {Head, Body, LeftHand, RightHand, LeftLeg, RightLeg};
    for (int aim = 0; aim < 6; ++aim) {
        CHECK(attackCursor(aim, false) == expected[aim]);
        CHECK(attackCursor(aim, true) == expected[aim]);
    }
    CHECK(attackCursor(-1, true) == Attack);
    CHECK(attackCursor(-1, false) == Default);
    CHECK(attackCursor(6, false) == Default);
}

EI_TEST_CASE(testFieldCursorIsOneRuleForBothSeats, "Game._update_cursor's field rule shared by the host and the guest") {
	using namespace ei::cursor;
	using P = FieldHover::Pending;
	bool lever = true, open = true, any = true, valid = true;
	FieldProbes probes;
	probes.lever = [&] { return lever; };
	probes.openExit = [&] { return open; };
	probes.anyExit = [&] { return any; };
	probes.pendingValid = [&] { return valid; };
	FieldHover h;
	CHECK(portrait(P::None, true, true, probes.pendingValid) == Default);
	CHECK(portrait(P::Science, true, true, probes.pendingValid) == Default);
	CHECK(portrait(P::Follow, false, true, {}) == Cancel);
	CHECK(portrait(P::Follow, true, false, {}) == Cancel);
	CHECK(portrait(P::Follow, true, true, {}) == Move);
	CHECK(portrait(P::Spell, true, true, probes.pendingValid) == Spell);
	valid = false;
	CHECK(portrait(P::Spell, true, true, probes.pendingValid) == SpellCancel);
	valid = true;
	// rig.edge wins over everything after the camera: the guest showed no scroll arrows.
	h.edgeX = 1; h.edgeY = -1;
	CHECK(field(h, probes) == UpRight);
	h = {};
	edgeAt(0, 5, 100, 100, 2, h.edgeX, h.edgeY);
	CHECK(h.edgeX == -1 && h.edgeY == 0);
	edgeAt(50, 99, 100, 100, 2, h.edgeX, h.edgeY);
	CHECK(h.edgeX == 0 && h.edgeY == 1);
	h = {};
	// The forced modes need a selected unit; Alt shows the move cursor over any exit (the guest had none).
	h.alt = true;
	CHECK(field(h, probes) == Default);  // nothing selected: no forced mode
	h.selected = true; h.selectedCount = 1;
	any = false;
	CHECK(field(h, probes) == Default);
	any = true;
	CHECK(field(h, probes) == Move);
	h.alt = false; h.aim = 2;
	CHECK(field(h, probes) == LeftHand);
	h.aim = -1; h.ctrl = true;
	CHECK(field(h, probes) == Attack);
	h.ctrl = false;
	// Follow, Science and a pending spell.
	h.pending = P::Follow;
	CHECK(field(h, probes) == Cancel);
	h.unit = true;
	CHECK(field(h, probes) == Move);
	h.pending = P::Science;
	CHECK(field(h, probes) == Steal);
	// PAR-ace709f: an unselected unit of the party is no theft target (before: Steal).
	h.unitOwn = true;
	CHECK(field(h, probes) == Cancel);
	h.unitOwn = false;
	h.unitSelected = true;
	CHECK(field(h, probes) == Cancel);
	h.unitDead = true;
	CHECK(field(h, probes) == Use);
	lever = false;
	CHECK(field(h, probes) == Cancel);
	lever = true;
	h.pending = P::Spell;
	CHECK(field(h, probes) == Spell);
	valid = false;
	CHECK(field(h, probes) == SpellCancel);
	valid = true;
	h.pending = P::None;
	h.unitSelected = false;
	// Revive, then the village: talk over any living unit with topics, nothing selected needed.
	h.revive = true;
	CHECK(field(h, probes) == Use);
	h = {};
	h.village = true; h.unit = true; h.talkable = true;
	CHECK(field(h, probes) == Talk);
	h.talkable = false;
	CHECK(field(h, probes) == Default);
	h.unit = false;
	CHECK(field(h, probes) == Move);
	// The normal mode: own unit, a corpse, a living unit.
	h = {};
	h.unit = true; h.unitOwn = true; h.selected = true; h.selectedCount = 1;
	CHECK(field(h, probes) == Default);
	h.unitOwn = false; h.unitDead = true;
	CHECK(field(h, probes) == Use);
	h.selected = false;
	CHECK(field(h, probes) == Default);
	h.selected = true; h.unitDead = false;
	CHECK(field(h, probes) == Default);
	h.unitHostile = true;
	CHECK(field(h, probes) == Attack);
	// CL-159: a lever shows the hand with any selection (the click picks the operator), else an open exit.
	h = {};
	h.selected = true; h.selectedCount = 1;
	CHECK(field(h, probes) == Use);
	h.selectedCount = 2;
	CHECK(field(h, probes) == Use);
	h.selectedCount = 4;
	CHECK(field(h, probes) == Use);
	lever = false;
	CHECK(field(h, probes) == Move);
	open = false;
	CHECK(field(h, probes) == Default);
	lever = true;
	h.selected = false; h.selectedCount = 0; open = true;
	CHECK(field(h, probes) == Default);
}

// PAR-2baef0c, game.exe 0x63a0a5: a lever flagged 0xBBAC0007 shows no Use cursor on a plain hover; the Use-skill
// aim still shows it.
EI_TEST_CASE(testBlockedLeverNoDirectUseCursor, "a lever blocked for direct use shows no plain Use cursor") {
	using namespace ei::cursor;
	using P = FieldHover::Pending;
	FieldProbes probes;
	probes.lever = [] { return true; };
	probes.directLever = [] { return false; };
	FieldHover h;
	h.selected = true;
	CHECK(field(h, probes) != Use);
	h.pending = P::Science;
	CHECK(field(h, probes) == Use);
	FieldHover plain;
	plain.selected = true;
	probes.directLever = [] { return true; };
	CHECK(field(plain, probes) == Use);
}
