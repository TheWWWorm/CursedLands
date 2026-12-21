#pragma once
// The battle HUD's corner dials (game/src/ui/hud_dial.gd HudDial, game_hud.gd
// _layout_dials): the original's textures.res "battle00" atlas cut into
// textured triangles with the 800 x 600 layout's geometry, scaled.
// - Move (bottom left): four 22.5 degree sectors crawl / sneak / walk / run
//   (unselected at 0.7), the triangle pointer on the selected one at radius
//   73, the inner disc (radius 32) the Aggressive / Defensive mark.
// - Clock (bottom right): the bronze speed arc (radius 80) with three 30
//   degree sectors pause / normal / accelerated, the sky ring (radius 65)
//   turned by the hour, the quest scroll (radius 32) pulsing after a quest
//   note, four clock hands crawling round the rim and the speed pointer.
// Screen coordinates are pixels, y down; atlas UVs are normalized.
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "EIFormats.h"

namespace ei {
namespace hud {
constexpr float DialR = 80.0f, InnerR = 32.0f;
enum class DialKind { Move, Clock };

struct Vertex {
	float x = 0, y = 0, u = 0, v = 0;
	float shade = 1;  // the colour's grey level (the texture is multiplied by it)
};
struct Tri {
	Vertex a, b, c;
};

// What a dial shows (game_hud.gd _layout_dials and HudDial's properties).
// ActionStrip._plate: one cell of the left strip is the figure figures.res "initqi1item", a
// bevelled tile with the picture on it, turned half a turn about z and seen through the HUD's
// perspective. Cell 0 is the bottom one; a selected cell is drawn at 1.15. 30 corners
// (10 triangles) in the 800 x 600 frame's points, with the picture's coordinates.
inline std::array<Vertex, 30> stripPlate(int cell, bool selected) {
	constexpr float Out = 0.8922f, In = 0.8456f, Z0 = -0.0624f, K = 0.48157462f, Z = 40.0f;
	const float verts[8][5] = {
		{-Out, -Out, 0.0f, 1.0f, 0.0f}, {-Out, Out, 0.0f, 1.0f, 1.0f},
		{-In, -In, Z0, 0.96408f, 0.03592f}, {-In, In, Z0, 0.96408f, 0.96408f},
		{Out, -Out, 0.0f, 0.0f, 0.0f}, {In, -In, Z0, 0.03592f, 0.03592f},
		{Out, Out, 0.0f, 0.0f, 1.0f}, {In, In, Z0, 0.03592f, 0.96408f}};
	static const int tris[30] = {0, 1, 2, 3, 2, 1, 4, 0, 5, 2, 5, 0, 6, 4, 7, 5, 7, 4, 1, 6, 3, 7, 3, 6, 3, 7, 2, 7, 5, 2};
	const float s = selected ? 1.15f : 1.0f;
	const float sx = 20.0f, sy = 490.0f - 40.0f * float(cell);
	const float camX = (sx * 0.0025f - 1.0f) * K * Z, camY = (sy * 0.0025f - 0.75f) * K * Z;
	std::array<Vertex, 30> out{};
	for (int i = 0; i < 30; ++i) {
		const float* v = verts[tris[i]];
		const float cx = camX - v[0] * s, cy = camY - v[1] * s;  // turned: (x, y) -> (-x, -y)
		const float z = Z + v[2] * s;
		out[size_t(i)].x = 400.0f + 400.0f * cx / (z * K);
		out[size_t(i)].y = 300.0f + 400.0f * cy / (z * K);
		out[size_t(i)].u = v[3];
		// Godot's 1 - v undoes its own flipped icon textures; Unreal's are upright.
		out[size_t(i)].v = v[4];
	}
	return out;
}

struct DialState {
	DialKind kind = DialKind::Move;
	int selected = -1;     // move: the selection's gait (-1 none, -2 mixed); clock: 0 paused, 1 normal, 2 accelerated
	int aggression = -1;   // 1 all aggressive, 0 all defensive, else the blank disc
	float ringAngle = 0;   // the clock's sky ring (ringAngle(hour))
	bool pulse = false;    // the quest scroll after a quest note, until it is clicked
	float phase = 0;       // real seconds mod 1 (the pulse and the pause blink)
	float theta = 0;       // the clock hands, wrapped below pi / 6
};

// _place_dials: the dial's square side, round(screen height x 80 / 600).
float dialSize(float screenHeight);
// The sun mid-quadrant at noon, the moon at midnight: pi / 4 + (hour - 12) / 24 x 2 pi.
float ringAngle(float hour);
// _process: the phase by the frame's real seconds mod 1; the hands turn
// 0.5 rad a second at normal speed, 1 accelerated, not while paused.
void advance(DialState& s, float realSeconds);
// _hit: a point relative to the dial's corner (bottom left for Move, bottom
// right for Clock), in pixels with the dial's scale (size / 80): the sector
// 0..n-1 counted from the horizontal edge, -1 the inner disc, -2 outside.
int dialHit(DialKind kind, float dx, float dy, float scale);
// _tip: the texts.res "tip <id>" of a hit (-1 none): move 10500 inner,
// 10501..10504 crawl..run; clock 10401 inner, 10400 / 10402 / 10403 the sectors.
int tipId(DialKind kind, int hit);
// _selected_gait / _selected_aggression: one value for all, -2 mixed, -1 none.
int common(const std::vector<int>& values);
// _draw: the face's textured triangles (shade per vertex) for a dial whose
// corner is at (ox, oy) with scale s (size / 80).
std::vector<Tri> dialFace(const DialState& d, float ox, float oy, float s);
// _draw_hands: the clock's four hands and the selected sector's pointer (the
// clock's blinks while paused); the move dial's pointer.
std::vector<Tri> dialMarks(const DialState& d, float ox, float oy, float s);
// HudDial.arrow: figures.res "in25arrow"'s three corners in 800 x 600 points
// for a pivot (sx, sy) at depth z, turned by a and scaled.
std::vector<float> arrow(float sx, float sy, float a, float scale);

// ---- party faces (ui/party_faces.gd PartyFaces, ui/portrait.gd)
// The 800 x 600 layout on the screen: centred horizontally, its bottom on
// the screen's bottom, k = screen height / 600.
struct Layout {
	float width = 800, height = 600;
	float scale = 0;  // a layout's own scale (logLayout); 0: height / 600
	float top = -1;   // the screen y of 800-unit y 0 (logLayout); < 0: the layout's bottom on the screen's
	float k() const { return scale > 0 ? scale : height / 600.0f; }
	float x(float x800) const { return width * 0.5f + (x800 - 400.0f) * k(); }
	float y(float y800) const { return top >= 0 ? top + y800 * k() : height - (600.0f - y800) * k(); }
	// The 800-unit point under a screen point (the inverse of x and y).
	float x800(float sx) const { return (sx - width * 0.5f) / k() + 400.0f; }
	float y800(float sy) const { return top >= 0 ? (sy - top) / k() : 600.0f - (height - sy) / k(); }
};
// GameHUD.log_scale / log_top (game_hud.gd): the message log's layout. A landscape screen keeps the original's
// (k = height / 600, at the top). A portrait one narrows the scale so the log's frame (175..625) fits across,
// min(height / 600, width / 452), and hangs the log under the unit panel and the minimap (their scale
// min(height / 600, width / 380)): top = ceil(225 kt + 7 k). Clicks and drawing share it (AUD-1e10b08).
Layout logLayout(float width, float height);
struct Rect {
	float x = 0, y = 0, w = 0, h = 0;
	bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};
// _cell: the i-th of n own members' 56 x 90 cells at y 510, centred on 400.
Rect faceCell(int i, int n);
// The face's viewport inside a cell: (x + 3, y + 3, w - 6, 587 - y - 5).
Rect faceRect(const Rect& cell);
// The cell under a screen point, -1 none.
int faceAt(const Layout& l, int n, float px, float py);
// PartyFaces on every seat: the own members' 56 x 90 cells, then the other players' 40 x 78 ones, centred on 400
// with their bottoms on the screen's edge; `room` (800-unit width, 0 none) scales a wider strip down around its
// centre, at least to 0.4. The host's strip and a guest's (coophud::faces) are this one layout (ONE-c51fa46).
std::vector<Rect> faceStrip(const std::vector<bool>& own, float room = 0);
// The strip's cell under a screen point, -1 none.
int faceStripAt(const Layout& l, const std::vector<Rect>& cells, float px, float py);
// A textured quad: dst in 800 x 600 points, uv in the flipped atlas's pixels
// (PartyFaces flips battle00), as two screen triangles.
void quad(std::vector<Tri>& out, const Layout& l, const Rect& dst, const Rect& uv, float shade = 1.0f);
// _draw: the health (UV 9,9) and stamina (UV 9,35) bars at y 587 / 592 cut
// to their fractions, the 3 px bronze frame strips (UV 27,96 63 x 5) of a
// selected member and the film-camera marker (UV 34,150, 20 px, 60 px above
// the face) over the followed one.
std::vector<Tri> faceCellParts(const Layout& l, const Rect& cell, float health, float stamina, bool selected, bool followed);
// The interface camera (portrait.gd _place_face): a point (sx, sy) of the
// 800 x 600 screen at depth z in camera space (x right, y down, z forward).
struct CamPoint {
	float x = 0, y = 0, z = 0;
};
constexpr float InterfaceK = 0.48157462f, FaceDepth = 7.0f, FaceY = 548.0f, FaceScale = 0.3f;
CamPoint interfacePoint(float sx, float sy, float z);
// The interface camera's off-axis view of an 800 x 600 rect (portrait.gd
// set_frustum, ItemView screen_at): a camera-space point (x, y down, z)
// lands at ndc (x / z x sx - ox, -(y / z) x sy + oy), the rect's edges at +-1.
struct Frustum {
	float sx = 1, sy = 1, ox = 0, oy = 0;
};
Frustum frustum(const Rect& view);

// ---- a face's expression and head (portrait.gd _update_expression,
// acknowledge, nod, _update_head). Times are real seconds (0 while paused).
// A rotation as a quaternion in the face model's EI axes (x right, y up the
// head, z out of the face).
struct Quat {
	float w = 1, x = 0, y = 0, z = 0;
};
Quat quatAxis(float ax, float ay, float az, float angle);  // axis of unit length
Quat quatMul(const Quat& a, const Quat& b);                // a after b, as Godot's a * b
Quat quatPow(const Quat& q, float t);                      // identity.slerp(q, t)
void quatRotate(const Quat& q, float& x, float& y, float& z);
enum class FaceMotion { None, Nod, Shake, Look };
// Four uniform draws in [0, 1) (portrait.gd's RandomNumberGenerator): the
// motion's start delay (0..0.3 s), a look's yaw and pitch (+-pi / 24 each)
// and its speed (1..3).
struct FaceRandom {
	float delay = 0, yaw = 0.5f, pitch = 0.5f, speed = 0;
};
struct FaceState {
	char expression = 0;  // 'c' pain (2 s), 'a' smile (4 s), 0 none
	float expressionT = 0;
	float flashT = 0;    // the red flash, 1 s from a health drop
	float lastHp = -1;   // < 0: not seen yet
	FaceMotion motion = FaceMotion::None;
	float motionT = 0;   // < 0 while the start delay runs
	Quat look;
	float lookSpeed = 1;
	float selectionAngle = 0;  // about -x, eased towards pi / 14 while selected
};
constexpr float PainSeconds = 2.0f, SmileSeconds = 4.0f, TiredStamina = 0.25f, IdleLookEvery = 3.0f;
// _update_expression: a health drop shows pain and restarts the flash, else
// the flash fades over 1 s; an expression lasts its time; without one, under
// 25 % stamina (or none) the face is tired. The texture suffix: 0 (the base
// face), 'a', 'b' or 'c'; a missing variant falls back to the base face.
char updateExpression(FaceState& s, float hp, float stamina, float maxStamina, float dt);
// The flash's alpha out of 255: trunc(flashT x 200).
int flashAlpha(const FaceState& s);
// acknowledge: the Kill acknowledgement (0x30) smiles; a refusal or a
// complaint (0x0b..0x15) shakes the head.
void acknowledgeFace(FaceState& s, int code, const FaceRandom& r);
// Game.issue: the members given an order (acknowledgements 1..8: move,
// attack, cast, loot, use, steal, follow, potion) nod.
bool orderNods(int code);
void beginMotion(FaceState& s, FaceMotion kind, const FaceRandom& r);
// _update_head: an idle look starts when `start` < dt / 3 (one every ~3 s);
// a nod is one sine hump about x (pi / 5 s), a shake a full sine about y
// (2 pi / 5 s), both +-pi / 20; a look eases to its turn and back
// (2 pi / speed s). The selected face leans back pi / 14 about -x at 2 / s.
// Returns the head's rotation (selection x motion).
Quat updateHead(FaceState& s, bool selected, float dt, float start, const FaceRandom& r);

// ---- the weapon bar (ui/weapon_bar.gd WeaponBar, ui/item_view.gd ItemView)
// Right of the move dial: four 40 x 80 point cells from the dial's right
// edge along the screen's bottom (the bar is the dial's side x 2 wide).
constexpr int WeaponSlotCount = 4;
// Combat-list indices in display order, including entries beyond the visible cells.
// Legacy labels reserve exact matches before using the same item base.
std::vector<int> weaponCellOrder(const std::vector<std::string>& weapons, const std::vector<std::string>& previous);
// Session.weapon_slots: the stable cells, the previous order's weapons still
// carried first, then the rest; at most four. Case-insensitive.
std::vector<std::string> weaponSlots(const std::vector<std::string>& weapons, const std::vector<std::string>& previous);
// select_weapon: the index of a carried weapon that becomes active (moved to
// the front), -1 when it is not carried or already active. An exact match
// first; else the same item and wear with another charge, a carried copy that
// is not active: a recharge tick between the click and the command changes
// only the "~charge" suffix (Port audit AUD-1beec69).
int selectWeaponIndex(const std::vector<std::string>& weapons, const std::string& item);
// The i-th cell in pixels for a dial of side `dial` on a screen `height` high.
Rect weaponCell(int i, float dial, float height);
// The cell under a pixel with `count` weapons, -1 none.
int weaponAt(int count, float dial, float height, float px, float py);
// _place_views: the figure at (100 + 40 i, 560) of the 800 x 600 screen at
// depth 24 (scale 1.2^n at 24 x 1.2^n), the active one at (.., 540), depth
// 12 / 0.65, and 40 / 255 added to its pixels; the view is 80 x 120 points
// round that point (unclipped), its pixels centred on the cell, the active
// one a quarter of the cell higher.
struct ItemPlace {
	float sx = 0, sy = 0, depth = 24, add = 0;
	// ItemView.add_color: an 8-bit colour (0..1) added to the figure's pixels
	// on top of `add` (the enchanted pulse, ei::camp::pulseColor).
	Color addColor{0, 0, 0, 0};
	Rect view;    // 800 x 600 points (the projection)
	Rect pixels;  // on the screen
	Quat turn;    // the figure's rest orientation (interface camera axes)
	// ItemView.fit_slot: the figure fitted into the view (itemFit), turning
	// about `spin` (camera axes; zero: it does not turn).
	bool fit = false;
	CamPoint spin;
	float angle = 0;  // the hovered cell's turn about `spin` (ItemSpin)
	// WikiPreview (fit_slot, no unit_px): an orthographic view filled by the figure, view.w / view.h
	// wide, not the bag's perspective, which foreshortens what lies close to the camera.
	bool orthographic = false;
	float zoom = 1;  // WikiPreview._zoom: the orthographic view's size
};
// The figure's orientation: turned by `angle` about `spin` after the rest
// one (ItemView._process: Quaternion(_axis, _angle) * _base).
Quat placedTurn(const ItemPlace& p);
// ItemView._process's camp turn of the hovered cell's figure: its speed gains
// 8 rad/s^2 up to 5 rad/s; unhovered, a speed of 0.1 or more becomes
// (2 pi - angle) x 4 (easing back to the start), below it the angle and speed
// drop to 0. The angle stays in [0, 2 pi].
struct ItemSpin {
	float angle = 0, speed = 0;
};
void spinStep(ItemSpin& s, bool hovered, float dt);
// ItemView._fit_slot (the remake's "item_icon_fit" option): the figure's
// points (its own EI axes) about their box's centre in the rest orientation,
// each widened to its circle about the spin axis so the whole turn fits; the
// square view of `cell` points shows that box x 1.12 but never more than
// unitPoints a unit (small figures are not enlarged). scale (<= 1) shrinks
// the figure; shift (camera axes, units, before scaling) moves its origin so
// the box's centre lands on the view's centre. Turned by `angle` about the
// spin axis the figure keeps turning about that centre (the box, fitted to
// the whole turn, does not change).
struct ItemFit {
	float scale = 1;
	CamPoint shift;
	// The whole turn's box across the view (camera x and y), before the 1.12 margin.
	float extentX = 0, extentY = 0;
};
// ItemView._fit_slot: the orthographic view's height in units.
inline float itemOrthoHeight(const ItemFit& fit, float aspect) {
	return std::max(0.1f, std::max(fit.extentY, fit.extentX / std::max(aspect, 0.01f)) * 1.12f);
}
ItemFit itemFit(const std::vector<Vec3>& points, const Quat& rest, const CamPoint& spin, float cell = 80, float unitPoints = 37.5f,
	float angle = 0);
ItemPlace weaponPlace(int i, bool active, float dial, float height);
// The weapon's rest orientation in the interface camera's axes (x right, y
// down, z forward; EI's): rot(z, -pi / 20) rot(y, -pi / 3) rot(z, 3 pi / 4).
Quat weaponTurn();
// Items.look of a weapon: "initwe<sw|ax|dg|sp|hm|bw|cb><texture1>weapon"
// skinned with its redress layer under the "unhuma" mask; empty when the row
// or its type is unknown.
struct ItemLook {
	std::string model, layer, texture;  // a layer (weapons, armour) or a texture
};
ItemLook weaponLook(const Database& db, const ResArchive* redress, const std::string& id);
// Items.look of a weapon, a quick item ("initqi<n>item", "qitem%04d", with
// ".<material code>" when the prototype has a material and that texture
// exists), a quest item ("initqu<n>item", "quitem%04d") or a loot item
// ("initlitr<n>item", "litem%04d"), n the row's texture1, or armour
// ("initar<code><n>armor" with its redress layer); the first table holding the
// base decides. A spell piece is "initqi1item" with "spell%04d" (a
// container), "prototype%04d" (a keystone) or "modifier%04d" (a rune) of
// play::spellPieceTexture. Empty for anything else.
ItemLook itemLook(const Database& db, const ResArchive* redress, const ResArchive* textures, const std::string& id);
// ItemView.texture_canvas: weapon and helmet figures address a 128-unit UV
// canvas, quick / quest / loot / material cards 64, the rest 256; the UVs
// scale by 256 / canvas from the canvas's top (v' = v k + 1 - k).
int textureCanvas(const std::string& model);
Vec2 canvasUV(Vec2 uv, int canvas);
// _get_tooltip: Items.damage (min x m, min x m + max x m, m the material's
// damage), the actions (-1 none) and the range (0 none).
struct WeaponInfo {
	float damageMin = 0, damageMax = 0, actions = -1, range = 0;
};
WeaponInfo weaponInfo(const Database& db, const std::string& id);

// ---- the belt (ui/belt_strip.gd BeltStrip)
// Bottom right, left of the clock: eight 50 x 50 point cells over 520..720 x
// 500..600 (the strip 3.5 to 1 dial sides from the right edge, 1.25 sides
// high); cells 0..3 the hero's quick items from the bottom right cell
// leftwards, 4..7 the party's quest items along the top row.
constexpr int BeltSlotCount = 8;
// The belt's top row (ui_hud_slots.cpp:557-580): only for the player's own hero (not a hired mercenary, Godot
// belt_strip.gd), the party's quest items from the newest back, at most four. `quest` is the bag's quest items in
// the order received.
inline std::vector<std::string> beltQuestItems(const std::vector<std::string>& quest, bool ownHero) {
	std::vector<std::string> out;
	if (!ownHero) return out;
	for (auto it = quest.rbegin(); it != quest.rend() && out.size() < 4; ++it) out.push_back(*it);
	return out;
}
Rect beltCell(int i, float dial, float width, float height);
// The filled cell (bit i of `filled`) under a pixel, -1 none: only filled
// cells take the mouse.
int beltAt(unsigned filled, float dial, float width, float height, float px, float py);
// _process: the figure at (695 - 50 (i % 4), 575 bottom / 525 top) at depth
// 20 / scale, scale 0.55 bottom / 0.85 top (picked 0.65 / 1.0, +64 / 255),
// turned pi about x; the view is twice the cell, centred on it.
ItemPlace beltPlace(int i, bool picked, float dial, float width, float height);
// SpellSlots._cell_rect (the HUD sizes the column with s = height x 80 / 600:
// s / 2 wide against the right edge, its bottom s x 90 / 80 above the
// screen's): cell i of n is the column's width square, the last at the
// bottom; drawn 2 pixels in, the picked one grown by 7.5 % of that.
Rect spellCell(int i, int n, float width, float height, bool picked = false);
// The cell under (x, y) of n, -1 none.
int spellCellAt(float x, float y, int n, float width, float height);
// SpellSlots.rune_rects, the compact layout (the default): `count` runes (at
// most 8) as squares a sixth of the cell wide, four to a row, the rows
// centred from 4 % down the cell; with `ring` (ring_rune_rects, the
// original_rune_layout option) eight squares min(w, h) / 6 clockwise round
// the picture from its top centre.
std::vector<Rect> runeRects(const Rect& cell, int count, bool ring = false);
// SpellSlots.camp_rune_rects, the original camp item renderer (game.exe 0x5eca10): eight glyphs of side
// w * 0.35 * 0.0009375 / (0.9 * 0.0025) at w * 0.48157462 * 0.0009375 * 550 from the slot's centre, clockwise
// from the top, independent of the item's artwork. Only the camp slots draw runes (0x5edd80 loads "modifiers2" for
// the camp, the multiplayer creation screen and 0x62c210); the in-game spell column does not (GitHub #239).
std::vector<Rect> campRuneRects(const Rect& slot);
// GitHub #275: 0x5eca10 draws that ring only for an item of class 0x3008 (a spell) carrying its spell (+0x44); an
// enchanted weapon or armour (0x3007, also with a spell) keeps its plain picture. kind is ei::shops::kind's.
inline bool campSlotRunes(const std::string& kind) { return kind == "spell"; }
// rune_icons: modifier index 0..27's glyph in the "modifiers2" atlas, eight
// to a row of side atlas width / 8, in the atlas's pixels top down; an empty
// rect for other indices (their own "modifier%04d" picture).
Rect runeGlyph(int index, float atlasWidth);

// ---- the message log (ui/message_log.gd MessageLog)
// Top centre, 180..620 x 0..100 of the 800 x 600 layout: a strip with the
// two tabs (Messages 185, Collected items 215; battle00 UV 2,128 / 2,150,
// the other at 0.5), the Open / Close spot (385..415 x 0..20), the text over
// 190..610 x 25..89 on black at 0x50, the bronze frame (battle00 4,55 86 x 5)
// round 180..620 x -5..100. Open / Close slides everything but that spot up
// by 95 points over 0.3 s (ease in-out); the in25arrow there points up when
// open, down when closed.

// DialogPanel.Bar, the original's "Scrollbar" class over an 800 x 600 rect
// (the right 10 points): arrows 10 x 12 at the ends, the track 6 wide inside
// 4 points, the 10 x 28 thumb centred between 26 points from each end.
// Positions are the owner's units (the log's text: pixels; unit = 800-space
// points per owner unit); arrows held scroll dt x speed x 16 / unit a second.
struct ScrollBar {
	Rect rect;
	float speed = 1, maxPos = 0, pos = 0, unit = 1;
	int held = 0;  // 1 thumb, 2 up, 3 down
	float grab = 0, acc = 0;
	Rect upRect() const { return {rect.x + rect.w - 10, rect.y, 10, 12}; }
	Rect downRect() const { return {rect.x + rect.w - 10, rect.y + rect.h - 12, 10, 12}; }
	Rect trackRect() const { return {rect.x + rect.w - 8, rect.y + 4, 6, rect.h - 8}; }
	float thumbY() const;
	Rect thumbRect() const { return {rect.x + rect.w - 10, thumbY() - 14, 10, 28}; }
	void setPos(float v);
	// A press at an 800-space point: the thumb (grabbed), an arrow, else false.
	bool press(float x, float y);
	void drag(float y);
	// An arrow held for dt: whether the position moved (whole units).
	bool hold(float dt);
};

constexpr float LogSlide = 95.0f, LogSlideSeconds = 0.3f;
constexpr Rect LogText{190, 25, 420, 64};
enum class LogButton { None, Toggle, Messages, Items };
struct MessageLog {
	int mode = 0;        // 0 messages, 1 collected items
	bool open = true;
	float slide = 0;     // 0 open .. 1 closed
	ScrollBar bars[2] = {{LogText, 20.0f}, {LogText, 20.0f}};
};
// GameHUD.log_msg puts a message line in the field log's messages, whichever tab shows (GitHub #286: with the
// collected items tab open a co-op seat also put it in the chat overlay). GH-362: collapsing the log hides
// pickups and loot copies too. Other notices still have their fallback when the log cannot show them.
inline bool messageNoticeToo(bool logReady, bool logShown, int mode, bool loot = false) {
    (void)mode;
    return !loot && (!logReady || !logShown);
}
// The slide's vertical offset in points: -trunc(95 e), e = 2p^2 below 0.5,
// else 1 - 2(1 - p)^2.
float logOffset(float slide);
// The real-time slide toward open (0) or closed (1), dt / 0.3 a second.
void advanceLog(MessageLog& log, float dt);
// The Open / Close spot: its top follows the slide up to the screen's edge.
Rect logToggleRect(float slide);
// The button under an 800-space point (the tabs slide with the window).
LogButton logButtonAt(const MessageLog& log, float x, float y);
// A click on a button; the L / K keys (keyMode: a closed window opens in that
// mode, an open one in the other switches, the same closes). Both return
// whether the window opened or closed (buttons\battle\sling.wav).
bool clickLog(MessageLog& log, LogButton b);
bool keyLog(MessageLog& log, int mode);
// texts.res "tip 10200" (Open / Close), 10201 (Messages), 10202 (items).
int logTipId(LogButton b);
// The sprites at k = height / 600 (Layout): the tabs, the frame strips and
// the arrow (Open / Close), on battle00.
std::vector<Tri> logParts(const Layout& l, const MessageLog& log);

// ---- the minimap (ui/minimap.gd Minimap)
// Top right, 615..800 x 0..165 of the 800 x 600 layout against the screen's
// right edge (scaled by the height): the zone's map.txt "#maps" picture in
// 620..780 x 0..160, the whole map unzoomed (colour 0.8) over a shade and a
// 16-gon of radius 64 round (700, 80) zoomed (colour 1), north at the top
// (not turned with the camera), centred on the camera's look-at point; the
// markers (units on the player's list, quest lights, exits), the bronze ring
// (r 66) and frame, the button strip 780..800 (N, +, -), the Open / Close
// spot 780..800 x 0..30 and two in25arrow figures (the spot's direction and
// the camera's heading on the ring). Open / Close slides the panel right by
// 180 points over 0.3 s (ease in-out); the spot stays put.
// UiScale.by_height_within(size, 185 x 2 + 10) (game_hud.gd top_scale): the unit panel's and the minimap's scale.
// The original's height / 600; a portrait screen narrows it so both panels and a gap fit across (AUD-68030ba).
inline float topScale(float width, float height) {
	const float k = height / 600.0f;
	return width > 0 && width < height ? std::min(k, width / 380.0f) : k;
}
struct MapLayout {
	float width = 800, height = 600;
	float k() const { return topScale(width, height); }
	float x(float x800) const { return width + (x800 - 800.0f) * k(); }
	float y(float y800) const { return y800 * k(); }
	// A screen pixel back to the 800 x 600 layout.
	float x800(float px) const { return (px - width) / k() + 800.0f; }
	float y800(float py) const { return py / k(); }
};
constexpr Rect MinimapView{620, 0, 160, 160};
constexpr float MinimapSlide = 180.0f, MinimapSlideSeconds = 0.3f, MinimapNorthSeconds = 0.5f;
enum class MapButton { None, Toggle, North, In, Out };
struct Minimap {
	bool open = true;
	float slide = 0;     // 0 open .. 1 closed
	float zoom = 1;
	MapButton held = MapButton::None;  // In / Out while a zoom button is held
	float northLit = 0;  // seconds the N button stays lit
};
// The slide's x offset in points: trunc(180 e), e = 2p^2 below 0.5, else 1 - 2(1 - p)^2.
float minimapOffset(float slide);
// AUD-fdad8cb: whether the panel shows its markers, so that their units, quest lights and exits are gathered: open
// or sliding, not once it has closed (the toggle tab and its tips still draw).
bool minimapFeeds(const Minimap& m);
// The zoom's range: 1 .. max(1, 0.05 L), L = max(map width, height) in EI units.
float minimapMaxZoom(float l);
// _process (real time): the N light counts down, a held "+" multiplies the
// zoom by 2.5^dt, "-" divides it (the release when the mouse is up), the
// slide moves toward its goal at dt / 0.3.
void advanceMinimap(Minimap& m, float dt, float l, bool mouseDown);
// _button_at: the button under an 800 x 600 point (the spot fixed, the rest slid).
MapButton minimapButtonAt(const Minimap& m, float x, float y);
// _has_point: the spot, the slid button strip or the slid picture square.
bool minimapHas(const Minimap& m, float x, float y);
// _gui_input / key_toggle / north: Toggle flips the direction (sling.wav),
// North lights the N button for 0.5 s (click.wav, the camera turned north),
// In / Out are held (click.wav). Returns the button pressed.
MapButton pressMinimap(Minimap& m, float x, float y);
void toggleMinimap(Minimap& m);
void northMinimap(Minimap& m);
// texts.res "tip <id>": 10300 Open / Close, 10303 N, 10301 +, 10302 -; -1 none.
int minimapTipId(MapButton b);
// _to_map / _from_map: a world point (EI) to its 800 x 600 point in the
// picture, unslid, round the centre c, 80 points per unit of (p - c) 2 / L
// times the zoom, EI y up; and back.
Vec2 toMinimap(Vec2 p, Vec2 c, float l, float zoom);
Vec2 fromMinimap(Vec2 q, Vec2 c, float l, float zoom);
// _goto: a click on the picture square (unslid 800 x 600 point) lands on
// the world (inside the 16-gon of radius 65 zoomed, else unzoomed); false when
// closed, off the square or off the map (0..size exclusive).
bool minimapTarget(const Minimap& m, float x, float y, Vec2 c, Vec2 size, Vec2& world);
// _draw's pictures on the zone's minimap texture (uv = world / L, image rows
// as decoded): the unzoomed square (shade 0.8) clipped to the map, then the
// zoomed 16-gon (shade 1) clipped to the map. Empty while fully closed.
std::vector<Tri> minimapPictures(const MapLayout& l, const Minimap& m, Vec2 c, Vec2 size);
// _draw_marks: flat triangles, each one of the four battle00 marker colours
// (0 green, 1 yellow, 2 red, 3 pink).
struct MarkTri {
	float x[3] = {0, 0, 0}, y[3] = {0, 0, 0};
	int color = 0;
};
// UnitFog.listed, the minimap's marks on either seat: the party always; with the fog, what it shows (a guest's
// subjects are the host's verdict); without it, units within 100 m (EI) of the camera.
inline bool minimapListed(bool party, bool fog, bool fogged, float dx, float dy) {
	if (party) return true;
	if (fog) return !fogged;
	return dx * dx + dy * dy < 100.0f * 100.0f;
}
// The minimap dart's colour: a member of the seat's party 0 (green), hostile to the player's side 2, else 1.
// PAR-9cdabe9: game.exe 643d80 tests the party list, not the selection (Godot's minimap.gd asked `u in selected`,
// so an unselected companion turned the neutral yellow).
inline int minimapColor(bool party, bool hostile) { return party ? 0 : hostile ? 2 : 1; }
struct MapUnit {
	Vec2 pos;          // EI
	float facing = 0;  // EI radians
	int color = 1;     // 0 selected, 2 hostile to the player's side, else 1
};
// 1. units: a dart (apex 0.07 along the facing, base corners 0.04 at
//    +-135 degrees) at the zoomed point when |n zoom|^2 <= 0.56;
// 2. quest lights (colour 3) and 3. exits (colour 1): 4.8 point squares at
//    n zoom when |n zoom|^2 <= 0.6, else at n when |n|^2 >= 0.68 and |n.x|,
//    |n.y| <= 0.97 (on the rim of the unzoomed square).
// 4. (AUD-33ac017) the multiplayer list: the seat's own bodies left by an LMP respawn (game.exe 66f480 -> 5947e0, sent
//    by 66e3f0 as the object IDs after the combat flag, filtered to the player by 594a30), each a green (0) diamond
//    of radius 0.04 (x 80 points), placed by the squares' rule (643d80 402-431).
std::vector<MarkTri> minimapMarks(const MapLayout& l, const Minimap& m, Vec2 c, float mapL, const std::vector<MapUnit>& units,
	const std::vector<Vec2>& questLights, const std::vector<Vec2>& exits, const std::vector<Vec2>& bodies = {});
// The exits the minimap marks: the centre of each area whose target is not "none".
std::vector<Vec2> minimapExits(const daylight::Zone& z);
// _heading: atan2(h.x, h.y) for h = -(the view's EI (x, y)), normalized and
// stored in `kept` (initially (0, 1)); a squared length below 1e-6 stores
// (0, 1); without a camera (hasView false) `kept` stays.
float minimapHeading(Vec2 view, bool hasView, Vec2& kept);
// The battle00 sprites: the ring (16 strips of 3, UV 27,107 64 x 5) when a
// picture shows, the buttons (N UV 34,118, + 25,62, - 3,62; 1.0 lit or held,
// else 0.5), the frame (UV 4,55 86 x 5, 5 wide round 615..805 x -5..165),
// the spot's arrow (open: -pi / 2 at (850, 20), closed: pi / 2 at (713, 20),
// fixed) and the heading arrow at (694 + offset, 84) turned by `heading`.
std::vector<Tri> minimapParts(const MapLayout& l, const Minimap& m, bool picture, float heading);
// The colour atlas texels of the four markers: battle00 pixel
// ((240.5 + 4 i) w / 256, 252.5 h / 256) of the decoded image (rows as stored).
void minimapMarkTexel(int i, int width, int height, int& px, int& py);
// HudDial.gait_icon: gait g's figure (0 run .. 3 crawl) cut from the move dial's ring on "battle00": a 28-point
// square round the sector's middle at 58 points, keeping only the ring (36..76) and the sector (22.5 degrees, a
// degree of slack each side); an invalid image for another g or no atlas.
Image gaitIcon(const Image& atlas, int g);

// GameData.TipLayer, the original's tooltip: font 0 at the area's width
// (UiScale.font_px_for_width: round(w x 0.01733), 6 at least); the box is the
// widest line + 12 by the lines' heights + 8 (k = area / 800 x 600 per axis)
// at (24, 24) k past the pointer, pushed left to end at the area's right
// (never left of 0) and, past its bottom, lifted to end at the pointer (never
// above 0). Lines wider than 45% of the area wrap at spaces.
int tipFontPx(float areaW);

// FlyingHP.readable_layout (ui/flying_hp.gd): a hit number's digits and flag labels from the
// "numbers" picture. Rects in screen pixels, sources in texels of the flipped picture (y from the
// top as Godot shows it); ageMs from the entry's start (experience starts 500 ms late); nothing
// outside its life or when the block leaves the screen.
struct FlyingGlyph {
	Rect rect, source;
};
std::vector<FlyingGlyph> flyingGlyphs(float atX, float atY, int number, int flags, float ageMs,
	float viewW, float viewH, size_t sameTickIndex = 0);
Rect tipBox(float mx, float my, float textW, float textH, float areaW, float areaH);
constexpr float TipWrap = 0.45f;
// Filled 0x2b1c00 with a 1-pixel 0xffb331 frame; the title's lines (the
// first line, wrapped) 0xffb331, the rest 0xe4d7a7.
constexpr unsigned TipFill = 0x2b1c00, TipTitle = 0xffb331, TipBody = 0xe4d7a7;
// tooltip_time x 0.25 s (2 by default): how long the pointer rests before a
// tip shows; 0 turns tips off.
constexpr float TipDelay = 0.5f;
// Its timing (_process): a pointer move while no tip shows restarts the wait;
// a press or key hides it and restarts it; a shown tip follows its text and
// hides when that is empty. update returns true when the tip needs a new
// layout at the pointer (newly shown or its text changed).
struct TipTimer {
	float delay = TipDelay;
	double since = 0.0;
	float mx = -1e30f, my = -1e30f;
	bool shown = false;
	std::string text;
	bool update(double now, float x, float y, const std::string& t);
	void press(double now) { shown = false; text.clear(); since = now; }
};

// ---- the unit panel (ui/unit_panel.gd UnitPanel)
// Top left, 0..185 x 0..225 of the 800 x 600 layout scaled by the screen
// height and anchored to the screen's top-left corner (PanelLayout). The
// unit under the mouse, else the first selected one: its figure in
// PanelFigure, a view chosen by the tabs on the dark strip (x 0..20), the
// bronze frame. Open / Close (the toggle 0..20 x 0..30) slides everything but
// the toggle and its arrow left by floor(180 e) over 0.3 s (ease in-out).
struct PanelLayout {
	float height = 600;
	float width = 0;  // 0: not known, the original's height scale
	float k() const { return topScale(width, height); }
	float x(float x800) const { return x800 * k(); }
	float y(float y800) const { return y800 * k(); }
};
enum class PanelTab { None = -1, Toggle, General, Parts, Attributes, Effects };
struct UnitPanel {
	bool open = true;
	PanelTab view = PanelTab::General;
	float slide = 0;  // 0 open .. 1 closed
};
constexpr Rect PanelFigure{20, 0, 160, 220};
// The tabs' hit rects (unslid), their battle00 UVs (flipped atlas pixels) and tips 10100..10104.
Rect panelTabRect(PanelTab t);
Rect panelTabUV(PanelTab t);
int panelTipId(PanelTab t);
float panelOffset(float slide);
// UnitPanel._pick, every seat (CL-514): the examined unit while it lives, else the living unit under the pointer,
// else the first selected one (living or not); 0: none. Ids are the seat's own (a unit, an entity).
inline unsigned long long panelPick(unsigned long long examined, bool examinedAlive, unsigned long long hovered,
    bool hoveredAlive, unsigned long long firstSelected) {
	if (examined && examinedAlive) return examined;
	if (hovered && hoveredAlive) return hovered;
	return firstSelected;
}
void advancePanel(UnitPanel& p, float dt);
// The tab under an 800-space point: the toggle stays put, the views slide.
PanelTab panelTabAt(const UnitPanel& p, float x, float y);
// The tab under a screen point of a width x height canvas, at the panel's own scale (PanelLayout).
inline PanelTab panelTabAtScreen(const UnitPanel& p, float x, float y, float width, float height) {
	const float k = PanelLayout{height, width}.k();
	return k > 0 ? panelTabAt(p, x / k, y / k) : PanelTab::None;
}
// UnitPanel._has_point: the toggle and the panel's body (185 x 225, sliding with it) take a press (CL-532).
inline bool panelHasScreen(const UnitPanel& p, float x, float y, float width, float height) {
	const float k = PanelLayout{height, width}.k();
	return k > 0 && (Rect{0, 0, 20, 30}.contains(x / k, y / k) || Rect{-panelOffset(p.slide), 0, 185, 225}.contains(x / k, y / k));
}
// A click on a tab: the toggle opens / closes (true: sling.wav), a view tab
// opens on that view. keyboard.ini w_info1..4: closed -> open on that view
// (sound); open on another view -> that view; open on the same -> close (sound).
bool clickPanel(UnitPanel& p, PanelTab t);
bool keyPanel(UnitPanel& p, PanelTab view);
// What the panel shows of a unit.
struct PanelUnit {
	bool present = false, party = false;
	float health = 0, stamina = 0;  // fractions
	float ruler = 0;                // the height ruler's info scale (<= 0: none)
	int partState[6] = {};          // GameUnit.PART_KEYS order; 0 absent
	float partFraction[6] = {};
	bool partLost[6] = {};
	int effects = 0;  // effects running (the effects view marks more than six)
};
// The sprites: the view tabs (current at 1, hovered at 0.85, others at 0.5), the
// arrow (fixed: open turned pi/2 at (-50, 20), closed -pi/2 at (87, 20)), the
// general view's bars (health (40,190) 100 wide UV row 154, stamina at y 205
// row 161 for party units, frames UV 59,147 110 x 5), the hit locations'
// bars (part i at panelPartPos(i) + (25, 15), 50 wide, row by panelPartRow,
// frames UV 59,119 60 x 5) with the general bars, the height ruler (general
// view) and the frame strips (UV 4,55 86 x 5; only the right one once fully
// closed). Bars and ruler use panel coordinates. The dark strip
// (0..20 x 0..220, black at 0.7) is drawn untextured first.
std::vector<Tri> panelParts(const PanelLayout& l, const UnitPanel& p, const PanelUnit& u, PanelTab hover = PanelTab::None);
// UnitPanel.PART_POS (head, torso, left arm, right arm, left leg, right leg).
Vec2 panelPartPos(int i);
// The bar's UV row: 126 above 2/3, 133 above 1/3, else 140.
float panelPartRow(float fraction);
// _draw_height_ruler: s = 15 / height, from 220 - 220 s, 20 segments 11 s
// high, 5 wide at x 20 (UV 85.5,2.5 5 x 40); none for height <= 0.
std::vector<Rect> panelRuler(float height);
// A text rect of the figure area (x + 20), slid.
Rect panelText(const UnitPanel& p, const Rect& r);
// UnitPanel's attributes view: _armor (the 7 values, piercing .. general):
// the natural armour, each value ftol'd (nearest-even) to 16 bits; an
// unnamed unit's x the difficulty's Absorption; a named one (a hero or a
// script-named unit) adds its worn layers averaged over its present parts
// (state 2 or 3, not severed) by part type weight (head 10, torso 30, arm
// 15, leg 15). partArmor: each part type's worn layers summed.
std::array<float, 7> panelArmor(const std::array<float, 7>& natural, bool named, float absorption, const int partType[6],
	const bool partCounts[6], const std::array<std::array<float, 7>, 4>& partArmor);
// _speed's value (shown x 7.5): the race speed of the gait as a byte
// round(v x 255 / 2), the tuning_move x legs' wound factor as a byte
// round(f x 25.5), value = sb x 2 / 255 x fb x 10 / 255.
float panelSpeed(float raceSpeed, float tuningMove, float legFactor);
// The damage types (0..5) whose armour is above / below the general one (index 6).
void panelArmorLists(const std::array<float, 7>& armor, std::vector<int>& above, std::vector<int>& below);
// "string consider_more<d>" / "consider_less<d>" for the level difference clamped to +-25.
std::string panelConsiderKey(int unitLevel, int ownLevel);
// The strongest damage type (the first of the largest), -1 without any.
int panelBestDamage(const std::vector<float>& types);
// Spells.effect_spell: an effect's spell code ("invisible" is "invisibility").
std::string panelEffectSpell(const std::string& effect);
// The effects view's rows (up to 6): the icon (28, 38 + 30 i) 24 x 24, the
// name (40, 35 + 30 i) and the time left in 15-tick steps (40, 50 + 30 i).
Rect panelEffectIcon(int i);
Rect panelEffectName(int i);
Rect panelEffectTime(int i);
int panelEffectSteps(int ticks);
// _draw_buff_icons (option character_buff_icons): in the general view, the
// effects' icons in a column at the top right, `side` units square
// (min(24, 150 / count - 2)) from (178 - side, 28) down by side + 2, each
// with its seconds left (ceil(ticks x 0.055)) centred on its lower edge in
// max(6, round(min(12, side / 2) x k)) px, made smaller to fit the icon.
float panelBuffSide(int count);
Rect panelBuffIcon(int i, float side);
int panelBuffSeconds(int ticks);
int panelBuffFontPx(float side, float k);

// Paperdoll._exe_frame: the figure at interface pixel (100, 200) at depth 9,
// lowered by altitude / info_scale (an info_scale of 0 counts as 1), scaled
// 1 / info_scale, turned q(z, 0.05 h) q(x, 1.15 h) q(z, 0.4 h), h = pi / 2.
CamPoint panelFigurePoint(float infoScale, float altitude);
Quat panelFigureTurn();
float panelFigureScale(float infoScale);

// MessageBox._rects (the original's message box in 800 x 600 points): the
// title and message heights t and m (font 2 wrapped at MessageWrap) give
// H = t + m + 60 and top = floor((550 - H) / 2); the panel (200, top)-(600,
// top + H) inside a 5-point saveload frame; the title at (215, top + 15), the
// message at (215, top + t + 30); the check (263, bottom + 26) 74 x 48 (363
// when it is alone), the cross at 463. MessageBoxCheckUv / CrossUv: their
// "saveload" sprites (u0, v0, u1, v1 in 256ths from the top left).
constexpr float MessageWrap = 370;
constexpr float MessageBoxCheckUv[4] = {81, 2, 155, 50}, MessageBoxCrossUv[4] = {160, 2, 234, 50};
struct MessageBoxLayout {
	float top = 0, bottom = 0;
	Rect panel, frame, title, message, ok, cancel;
};
MessageBoxLayout messageBox(float titleH, float messageH, bool okOnly);
// A click at an 800 x 600 point: 1 the check, 0 the cross, -1 neither.
int messageBoxHit(const MessageBoxLayout& l, bool okOnly, float x, float y);

}  // namespace hud

// ui/credits_panel.gd CreditsPanel: the end of the campaign's "Crdt" screen
// (and the main menu's "Titles"): res/outro.res credits.scr "#scroll <twips
// per tick> <file>", the RTF scrolled up in the 800 x 600 box (10,150)-(790,450).
namespace credits {
struct Line {
	std::string text;  // UTF-8, trimmed; empty for a blank paragraph
	bool bold = false;
	int fs = 24;                // half points
	uint32_t color = 0xd9d9cc;  // 0xRRGGBB; Color(0.85, 0.85, 0.8) without \cf
};
// rtf_to_bbcode: \par ends a centred line, \b \fs \cf (the \colortbl, entry 0
// auto = white) and \plain set the state, \tab is a space, \'xx a byte; the
// font table, style sheet, info and \* groups are skipped. A line takes the
// state at its first visible character. `decode` turns the edition's 8-bit
// text into UTF-8.
std::vector<Line> parseRtf(const Bytes& rtf, const std::function<std::string(const std::string&)>& decode);
struct Scroll {
	float speed = 25.0f;  // twips per 55 ms tick
	std::string file = "outro.rtf";
};
// credits.scr: "#scroll <speed> <file>" (else the defaults).
Scroll parseScroll(const std::string& text);
// _process: offset (twips) += dt / 0.055 x speed, truncated toward zero (__ftol).
int advance(int offTwips, float dt, float speed);
// _line_bb: RTF half points to pixels, max(1, round(fs x 2 / 3)) (96 dpi).
int fontPx(int fs);
// The scroll ends when the text is gone: y < -h - 1000 / 15 - box height (pixels).
bool finished(float yPx, float textH, float boxH);
// MoviePlayer.ini_movies: config/movie.ini section [<name>] (any case), its
// "movies=" list, comma separated, each lower case without its extension.
std::vector<std::string> iniMovies(const std::string& ini, const std::string& section);
// GraphicsAttribution.credits_bbcode: the package's graphics SDK credits ahead of
// the scroll (English keys; empty lines are blank paragraphs). 26 / 20 / 16 px
// are fs 39 / 30 / 24. Nothing when the package carries none of them. The
// vendor artwork is left out (the NVIDIA placement awaits written approval).
std::vector<Line> graphicsCredits(bool nvidiaDlss, bool rtxdi, bool amdFsr);
}  // namespace credits

// ui/menu_scene.gd MenuScene: the main menu's signpost on the zonemainmenunew
// island; its boards are the buttons, hit by menus.reg [MainMenu]'s rectangles
// in the 800 x 600 menu space.
namespace menu {
struct Board {
	const char* reg;     // menus.reg [MainMenu] key
	const char* part;    // the signpost's board part
	const char* action;  // new, load, exit, options, credits, multiplayer
	int anim;            // its uspecial<NN> clip while hovered
};
// MenuScene.REG, in the order the original adds the click areas.
extern const std::array<Board, 6> Boards;
// to_800: a window point (w x h pixels) in the menu space: the height's
// scale, x from the centre (the 4:3 menu widened, the boards in place).
Vec2 to800(float x, float y, float w, float h);
// board_rect: a menu-space rectangle in window pixels, to800's inverse. The pointer, the gamepad's snap targets
// and the drivers all place the boards with it (AUD-abe3887: the pad letterboxed 800 x 600 instead).
std::array<float, 4> windowRect(const std::array<float, 4>& r800, float w, float h);
// board_at: the first rectangle (left, top, right, bottom; right and bottom
// outside, PtInRect) holding the point, its index in Boards; -1 none.
int boardAt(const std::vector<std::array<float, 4>>& rects, float x800, float y800);
// The expansion's projected boards can overlap. Prefer the closest vertical centre.
int closestBoardAt(const std::vector<std::array<float, 4>>& rects, float x800, float y800);
// reg_rects: menus.reg [MainMenu] in Boards order; an empty or missing
// Multiplayer area takes the restored board's (354, 265, 141 x 43).
std::vector<std::array<float, 4>> regRects(const reg::File& menusReg);
// _cam_pose: a .cam file's first keyframe, 36-byte records [time f32, u32,
// position x y z, quaternion w x y z] (EI); invalid when shorter.
struct CamPose {
	Vec3 pos;
	Quat rot;
	bool valid = false;
};
CamPose camPose(const Bytes& cam);
// _setup_weather / _weather_tick: the night rain of half the visits (the
// random bit): on at the start before 7:00, on at 0:00, off at 7:00.
bool rainAtStart(float hour, bool bit);
// _weather_tick, as the whole hour changes: with the bit, 0 starts the rain
// (1), 7 stops it (0); otherwise -1 (no change).
int rainChange(int lastHour, int hour, bool bit);
// The lightning window: the bit, not 7 < hour < 21 and the whole hour
// before 6 (the game window active is the caller's check).
bool strikeWindow(float hour, bool bit);
// MenuScene's 100 ms try: one draw in 41 (% 41 == 4) strikes.
bool strikeTry(uint32_t r);
// _strike's place: top (x = randf 20, y = randf 60, z 17), ground x and y
// +-2 at z 1; one time in four only thunder (sound 1..4), else the
// lightning (1..3) with the flash and bolts (weather::Strike: x y z the
// ground, tx ty tz the top).
weather::Strike strike(const std::function<uint32_t()>& rand);

// ui/difficulty_panel.gd DifficultyPanel (SettingsDialog "Game setup",
// 650 x 590 dialog units): the heading (32 px), the summary (the campaign and
// the profile), the Difficulty card (16 padding, 12 apart: its label, the
// Normal and Easy toggles of 46, each with its 17 px help), Back and Start
// game at the bottom; 24 padding, 16 apart. Rects in dialog units from the
// surface's corner. The remake's Mods and rules are not ported.
struct SetupLayout {
	float w = 650, h = 590;
	hud::Rect title, summary, card, label, choice[2], help[2], back, start, mods, status;
};
SetupLayout setup(float titleH, float summaryH, float labelH, float help0H, float help1H, float w = 650, float h = 590);
// The Mods and rules button under the card and the status label under it, filling down to Back.
// UiScale.dialog: the safe size's fit in 1248 x 768, between 1 and 3.
float setupScale(float safeW, float safeH);
// The surface on screen (pixels): its size min(650 x 590, safe / scale)
// times the scale, centred in the safe rect (the window less 16 a side).
hud::Rect setupSurface(float viewW, float viewH, float scale);
// MenuMultiplayerBoard: LiA's signpost has a bare skull for the Multiplayer board and an empty click area.
bool multiplayerBoardNeeded(const reg::File& menusReg);
// MenuMultiplayerBoard.skin: the donor board's painted caption (166,215 59 x 31 of a 256-unit sheet, k texels a unit)
// replaced, row by row, by the stone at the strip's left, mirrored back and forth so no seam shows.
void clearBoardCaption(std::vector<uint8_t>& rgba, int width, int height, int k);
constexpr int BoardCaptionX = 166, BoardCaptionY = 215, BoardCaptionW = 59, BoardCaptionH = 31;
// The control at a dialog point: 0 Normal, 1 Easy, 2 Back, 3 Start game, 4 Mods and rules; -1.
int setupHit(const SetupLayout& l, float x, float y);
}  // namespace menu

// game/save_info.gd SaveInfo and ui/load_panel.gd LoadPanel: the original's
// Load / Save screen and the info kept next to each save.
namespace saves {
// info.sav: u32 0x111, u32 version (3), f32 gtime (game hours), cstr allod,
// cstr zone, u32 time_t (version > 1), cstr name (version > 2; empty = the
// default name). valid: read from such a file.
struct Info {
	float gtime = 0;
	std::string allod, zone, name;
	uint32_t time = 0;
	bool valid = false;
};
Bytes writeInfo(const Info& info);
Info readInfo(const Bytes& b);
// new_slot: "save" + one more than the largest number after "save" (atoi).
std::string newSlot(const std::vector<std::string>& slots);
// The quick and auto saves keep their names (is_protected).
bool isProtected(const std::string& slot);
// day_text: "<day word>  N,  h:mm" (m = gtime x 60; N = m / 1440 + 1).
std::string dayText(float gtime, const std::string& dayWord);
// date_text: CTime::Format "%d/%m, %H:%M" of the local save time.
std::string dateText(int day, int month, int hour, int minute);
// The screen (800 x 600 points): 16 rows of 24 from (108, 108), 262 wide;
// the name (112, 111 + 24k) 178 wide, the date right in (290..365); the
// scroll bar over (108, 108)-(384, 492); the preview (410, 100) 290 x 220;
// the info lines from (440, 360) every 24, the slot right in (440..680, 460);
// the check, Delete and cross sprites.
constexpr int Rows = 16, NameMax = 60;
constexpr float NameX = 112, NameW = 178;
constexpr hud::Rect OkRect{163, 526, 74, 48}, DeleteRect{363, 526, 74, 48}, CancelRect{563, 526, 74, 48};
constexpr hud::Rect BarRect{108, 108, 276, 384}, Preview{410, 100, 290, 220};
constexpr hud::Rect ListPanel{100, 100, 290, 400}, PreviewPanel{410, 100, 290, 220}, InfoPanel{410, 340, 290, 160};
// The sprites' UVs in the flipped saveload sheet (x0, y0, x1, y1).
constexpr float OkUv[4] = {81, 2, 155, 50}, DeleteUv[4] = {2, 2, 76, 50}, CancelUv[4] = {160, 2, 234, 50};
hud::Rect rowRect(int k);
int maxTop(int count);
// The picture kept with a save (<slot>.shot.png), {width, height}: 4:3 and up to 1024 x 768, about the preview box
// (290 x 220 points) at 3840 x 2160, never larger than the captured frame (GitHub #163; the 256 x 192 of the remake
// blurred on large screens). {0, 0} without a frame.
std::pair<int, int> shotSize(int frameW, int frameH);
// _hit: what a press at an 800-space point takes.
enum class Hit { None, Ok, Delete, Cancel, Row, Thumb, Up, Down, Track };
struct HitAt {
	Hit what = Hit::None;
	int row = -1;
};
HitAt hit(float x, float y, int top, int count);
// vbar_y / vbar_value: the thumb's centre for a view top, and the top for a
// dragged thumb (grab: how far below its centre it was pressed).
float thumbY(int top, int count);
int dragTop(float y, float grab, int count);
// _place_board: the board's y below its rest place while sliding (t 0..1
// of 0.5 s): (150 Load | 80 Save) (1 - e), e = 2t^2 below 1/2 else
// 1 - 2(1 - t)^2; rest y 550 (Load) or 620 (Save), depth 4.8.
float boardDrop(float t, bool save);
inline float boardRestY(bool save) { return save ? 620.0f : 550.0f; }
// LoadPanel._select (remake): a click selects one row; Ctrl toggles one (the
// anchor moves there); Shift selects the range from the anchor (with Ctrl
// added to the others); the arrows move the selection (Shift: the range).
struct Selection {
	int sel = -1, anchor = -1;
	std::set<int> marked;
};
inline void select(Selection& s, int i, int count, bool extend = false, bool toggle = false) {
	s.sel = count > 0 ? std::clamp(i, 0, count - 1) : -1;
	if (s.sel < 0) {
		s.marked.clear();
		s.anchor = -1;
	} else if (extend && s.anchor >= 0) {
		if (!toggle) s.marked.clear();
		for (int k = std::min(s.anchor, s.sel); k <= std::max(s.anchor, s.sel); ++k) s.marked.insert(k);
	} else if (toggle) {
		if (!s.marked.erase(s.sel)) s.marked.insert(s.sel);
		s.anchor = s.sel;
	} else {
		s.marked = {s.sel};
		s.anchor = s.sel;
	}
}
// _single: one row selected (loading, saving, renaming need it).
inline bool single(const Selection& s) { return s.sel >= 0 && s.marked.size() == 1 && s.marked.count(s.sel) > 0; }
// SaveInfo.rename_to's name: at most 60 characters, no NUL or line break;
// kept stripped. False when refused.
inline bool renameName(const std::string& in, std::string& out) {
	size_t chars = 0;
	for (unsigned char c : in) {
		if (c == 0 || c == '\n' || c == '\r') return false;
		chars += (c & 0xc0) != 0x80 ? 1 : 0;
	}
	if (chars > size_t(NameMax)) return false;
	const size_t a = in.find_first_not_of(" \t"), b = in.find_last_not_of(" \t");
	out = a == std::string::npos ? std::string() : in.substr(a, b - a + 1);
	return true;
}
}  // namespace saves

// ui/esc_signpost.gd EscSignpost: the in-game Esc menu, the carved signpost
// menus.res "unmoco1" (escmenu00 / escmenu00labels) at (400, 700), depth 4.8;
// menus.reg [EscMenu]'s rectangles are its boards.
namespace esc {
struct Board {
	const char* reg;     // menus.reg [EscMenu] key
	const char* part;    // the signpost's board part
	const char* action;  // save, load, resume, exit, options
	int anim;            // its uspecial<NN> while hovered
};
// EscSignpost.REG order: SaveGame, LoadGame, ResumeGame, ExitMM, Options.
extern const std::array<Board, 5> Boards;
std::vector<std::array<float, 4>> regRects(const reg::File& menusReg);
// The arrow keys' next board from the hovered one (-1: none) in direction dir (+1 Down/Right, -1 Up/Left), skipping
// the locked boards (a network game's Save and Load); -1 when every board is locked. PAR-b0996f1: Down from nothing
// computed the locked board 0, which the hover refused, so Down never got past it.
inline int stepBoard(int hover, int dir, int count, const bool* locked) {
	if (count <= 0 || dir == 0) return -1;
	int at = hover >= 0 ? hover : dir > 0 ? -1 : 0;
	for (int i = 0; i < count; ++i) {
		at = ((at + dir) % count + count) % count;
		if (!locked || !locked[at]) return at;
	}
	return -1;
}
}  // namespace esc

// ui/travel_map.gd TravelMap: the allod's island seen through the interface
// camera, its origin 10 units in front of screen point (400, 280), turned
// 144 degrees about the view x axis times the turn angle about z (view x
// right, y down, z forward); the 800 x 600 layout keeps its left half to the
// window's left edge and its right half to the right edge.
namespace travel {
constexpr float Dist = 10.0f, CenterX = 400.0f, CenterY = 280.0f, Tilt = 2.5132742f;
// An island-space point (EI) in view space.
Vec3 viewPoint(const Vec3& island, float angle);
// A view-space point on the screen (the 4:3 frame's 800 x 600 points, x
// from the window's centre); false behind the camera.
bool project(const Vec3& view, float& x800, float& y800);
// _piece_at: the nearest piece whose triangles (island space, 3 points
// each) hold the screen point; -1 none.
int pickPiece(const std::vector<std::vector<Vec3>>& pieces, float angle, float x800, float y800);
// A figure's triangles (3 points each) in island space: every part's mesh at
// its bone offsets summed along the parent chain, scaled and moved to `at`.
std::vector<Vec3> figureTriangles(const FigModel& model, const Vec3& complexion, const Vec3& at, float scale);
// The panels' and buttons' rects: right-anchored when they start at x >= 400.
// The window's width in 800-space points (height 600).
hud::Rect anchored(const hud::Rect& r, float width800);
// _button_at: 0 turn right (737,537) 48 x 48, 1 turn left (689,537), 2 camp
// (15,525) 92 x 60 (unless noCamp); -1 none.
int buttonAt(float x800, float y800, float width800, bool noCamp);
constexpr float RightUv[4] = {134, 55, 182, 103}, LeftUv[4] = {81, 55, 129, 103}, CampUv[4] = {2, 151, 94, 211};
// The arrow's bob: z + 0.5 - 0.2 cos(5 t).
inline float arrowLift(float t) { return 0.5f - 0.2f * std::cos(t * 5.0f); }
// The clock line "<day>  N,  h:mm" for gtime hours (N = gtime / 24 + 1).
std::string dayLine(float gtime, const std::string& dayWord);
}  // namespace travel

// ui/zone_objectives.gd ZoneObjectives: a zone's quests and entrances over
// the global map (travel), or by TAB in a game zone (field) or a village
// (village: the zones with open quests, stepped by the arrows).
namespace objectives {
constexpr hud::Rect Panels[4] = {{50, 20, 340, 140}, {50, 180, 340, 340}, {410, 20, 340, 340}, {410, 380, 340, 140}};
constexpr hud::Rect Frames[4] = {{45, 15, 350, 150}, {45, 175, 350, 350}, {405, 15, 350, 350}, {405, 375, 350, 150}};
constexpr hud::Rect OkRect{163, 536, 74, 48}, BackRect{563, 536, 74, 48}, CloseRect{363, 536, 74, 48};
constexpr hud::Rect PrevRect{414, 384, 29, 20}, NextRect{717, 384, 29, 20};
constexpr float OkUv[4] = {81, 2, 155, 50}, BackUv[4] = {160, 2, 234, 50}, PrevUv[4] = {2, 114, 31, 134}, NextUv[4] = {33, 114, 62, 134};
constexpr hud::Rect ListBar{60, 30, 324, 120}, DescBar{60, 190, 324, 320}, ZoneBar{420, 405, 320, 110};
constexpr int Rows = 5;
constexpr float PicX = 580, PicY = 190;
// The quest row k's click rect (60, 30 + 24k) 300 x 24 (its bar is 310 wide).
hud::Rect rowRect(int k);
// The zone picture centred at (580, 190), half size 150 (W, H) / max: its
// rect and its UV (x0, y0, x1, y1) in the flipped 256 x 256 picture.
struct Picture {
	hud::Rect rect;
	float uv[4] = {0, 0, 256, 256};
};
Picture picture(int sectorsX, int sectorsY);
// _zone_point: a zone point (32 units a sector) on the picture; _edge_dir:
// the triangle's direction, into the map from the nearest edge.
Vec2 zonePoint(const Vec2& p, int sectorsX, int sectorsY);
Vec2 edgeDir(const Vec2& p, int sectorsX, int sectorsY);
// The entrance triangle: apex at `at`, base at at + (20 dir +- 10 side) x scale.
std::array<Vec2, 3> triangle(const Vec2& at, const Vec2& dir, float scale);
struct Entrance {
	int n = 0;
	Vec2 at, dir;
	bool ok = false;
	float hours = 0;
};
// _fill: every exit with a target and a deploy area, in exit order; ok says
// whether exit n can be reached (and its route's hours). Travel: the
// reachable one with the fewest hours is selected (else -1).
std::vector<Entrance> entrances(const daylight::Zone& z, const std::function<bool(int, float&)>& ok, bool travel, int& selected);
// Sorted row id -> original GS zone. An .mq script keeps q.<id>.<id>
// even when the quest plays in a physical campaign zone.
using QuestZones = std::map<std::string, std::string>;
QuestZones questRows(const std::vector<std::pair<std::string, float>>& vars, const std::string& zone, const QuestZones& archiveZones);
// ui_objectives SortQuests (PAR-0648c19): the screen's quest order. A quest without a quests record first (in id order),
// then by the record's order field (quests.qdb field 6, story order), the highest first; equal orders by id. Before,
// the rows stood by id alone, so the newest quest was not on top and Up/Down and the first-row fallback differed.
// `orderOf` gives a quest's order, or false when it has no record.
std::vector<std::string> sortedQuests(const QuestZones& rows, const std::function<bool(const std::string&, float&)>& orderOf);
// browse_zones: active quest zones in the vars' order, filtered to the
// campaign village's allod when requested. Fall back to the last given quest.
std::vector<std::string> browseZones(const std::vector<std::pair<std::string, float>>& vars, const std::function<std::string(const std::string&)>& allodOf,
	const std::string& allod, const std::string& lastQuest, const QuestZones& archiveZones, bool filterByAllod = true);
std::vector<Vec2> areaPoints(const std::vector<Vec2>& campaignPlaces, const std::vector<Vec2>& archivePlaces, int sectorsX, int sectorsY);
// The description (_description) as coloured runs per line: the quest text
// (0xe4d7a7), the experience / money lines (white) when > 0, then each
// objective with a state: its title (0xffb331) and "completed" (0x74dc01) /
// "failed" (0xff6048), an empty line, its text, an empty line.
struct Run {
	std::string text;
	uint32_t color = 0xe4d7a7;
};
using Line = std::vector<Run>;
struct Labels {
	std::string exp, money, completed, failed;
};
std::vector<Line> description(const play::QuestDoc& doc, float exp, float money, const Labels& labels, const std::map<int, float>& objectiveStates);
enum class Hit { None, Ok, Back, Close, Prev, Next, Row, Entrance, Area };
struct HitAt {
	Hit what = Hit::None;
	int index = -1;
};
// _hit: buttons by mode (travel: the check while it can travel, the cross;
// else the close button and, browsing several zones, the arrows), the
// rows, the entrances (20 x 20 around at + 10 dir), the areas' crosses.
HitAt hit(float x, float y, bool travel, bool canTravel, bool browse, int top, int count, const std::vector<Entrance>& es, const std::vector<Vec2>& areas);
}  // namespace objectives

namespace hud {
// ui/game_over_notice.gd GameOverNotice (remake option sp_death_notice): the
// single-player game over at the main hero's death as a small notice at the
// top centre (800 x 600 points): a panel at x 245, 310 wide from y 112 in a
// 5-point frame outside it; the title (font 2) from TOP + 6, the message
// (font 1) under it, an optional hint line block, then the buttons (92 x 20,
// spread over the panel less 10 a side) 6 below, the panel ending 7 under
// them. `hintH` is the hint's lines x line_h(1) + 2, 0 without one.
struct DeathNoticeLayout {
	Rect panel, frame, title, message, hint;
	std::vector<Rect> buttons;
};
constexpr float DeathNoticeButtonUv[4] = {122, 108, 252, 127};  // the saveload group button
DeathNoticeLayout deathNotice(float titleH, float messageH, float hintH, int buttons);
// game_over_notice.gd _buttons: Load (0) only with the load permission, then Main menu (1), Hide (2) (AUD-df92494).
inline std::vector<int> deathNoticeActions(bool allowLoad) {
    return allowLoad ? std::vector<int>{0, 1, 2} : std::vector<int>{1, 2};
}
// The button at a point (its index), -1 none.
int deathNoticeHit(const DeathNoticeLayout& l, float x, float y);
// _has_point: only the panel and its frame take the mouse.
bool deathNoticeTakes(const DeathNoticeLayout& l, float x, float y);

}  // namespace hud
}  // namespace ei
