#pragma once
// Conversations ("briefings", game/src/game/script/briefings.gd Briefings,
// ui/dialog_panel.gd DialogPanel): the texts.res "briefing <id>" text parsed
// into phrases, the cast, the pending topics of a unit from the campaign
// variables b.<owner>.<id> = 1, and the phrase box's justified text layout.
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "EIFormats.h"
#include "EIFormats_hud.h"

namespace ei {
namespace talk {

struct Phrase {
	std::string speaker;   // as written after #phrase ("Hero", "Vor"); speakerName() resolves it
	std::string actor;     // the speaker lower-cased
	int n = 0;             // the speech.res index
	std::string text;      // its lines joined with "\n"
	std::string desc;      // #desc
	int anim = -1;         // #animation before the phrase, -1 none
	int camera = -1;       // #camera preset before the phrase, -1 none
	std::vector<float> camArgs;  // "#camera N angle distance height": the free angle's three values
	std::vector<std::pair<std::string, int>> shows;  // "#show name N" / "#hide name" (0) before it
	bool nolips = false;   // #nolips: grey, no lips
};

struct Briefing {
	std::string title;                 // the first line
	std::vector<std::string> actors;   // the #show names in order of appearance
	std::vector<Phrase> phrases;
};

// Briefings.parse: #animation / #camera / #show / #hide / #nolips lines apply
// to the next #phrase only; #desc to the current one; other lines are the
// current phrase's text. Directives are case-insensitive.
Briefing parse(const std::string& text);

// Native _stricmp over bytes (only ASCII A..Z fold): <0, 0, >0.
int topicCompare(const std::string& a, const std::string& b);

// A pending conversation: the variable's owner and id (b.<owner>.<id>).
struct Topic {
	std::string owner, id;
};
// Briefings.pending_for: every b.<owner>.<id> == 1 (keys in the GS table's
// order) whose owner matches the eligible map name (case-insensitive) or
// whose nameId(owner) is the unit's id. An empty name matches by id only.
// A "constr*" entry (the trader) goes last
// (the last one found); sorted by topicCompare in a network game.
std::vector<Topic> pending(const std::vector<std::pair<std::string, float>>& vars, const std::string& unitName, int64_t unitId,
	bool network = false);

// Briefings.interact / visible_for: the topics with a title, the first trimmed
// line of texts.res "briefing <id>" ("constr" for the trader); `textOf` gets
// that key and the others keep their variable but no row.
struct TopicRow {
	Topic topic;
	std::string title;
};
// Briefings.interact's row title for topic `id`: the first trimmed line of texts.res "briefing <id>" ("constr"
// for the trader); empty when it has none. A guest titles the host's rows with it in its own language.
std::string topicTitle(const std::string& id, const std::function<std::string(const std::string&)>& textOf);
std::vector<TopicRow> visibleTopics(const std::vector<Topic>& topics, const std::function<std::string(const std::string&)>& textOf);

// Briefings.cast: a the protagonist, b the first other #show actor present,
// c the last distinct third one; the partner only when nothing else is.
// `idOf` gives an actor's unit id (-1 absent); "hero" is the protagonist.
struct Cast {
	int64_t a = -1, b = -1, c = -1;
};
Cast castOf(const std::vector<std::string>& actors, const std::function<int64_t(const std::string&)>& idOf, int64_t partner);

// Briefings.tick: the first variable b.<zone>.<id> == 1 in the variables' order
// (`zone` lower-cased, the key compared exactly), "" when none; its id, which
// may be empty, follows the zone's prefix.
std::string zoneBriefing(const std::vector<std::pair<std::string, float>>& vars, const std::string& zone);

// Briefings._rewards / DialogPanel._reward_lines: the briefings.db row's
// rewards. "unknown" is the party's experience, then money; give_quests and
// open_zones are raised to 1 (GSSetVarMax), give_quests2 and unknown2 set to
// 2; give_items / take_items are item specs (lower-cased); bonus picks
// "string brief_get_specials_<n>". Briefings._list: a string list, else the
// text split on ';', trimmed, empty entries dropped.
struct Reward {
	bool found = false;
	float experience = 0;
	int money = 0;
	std::vector<std::string> giveItems, takeItems;
	std::vector<std::pair<std::string, int>> sets;  // in the fields' order: (var, 1) raises to 1, (var, 2) sets 2
	std::vector<std::string> giveQuests, completeQuests;  // the quest vars of the lines
	int bonus = 0;
	bool grantsReward() const { return experience > 0.0f || money > 0 || !giveItems.empty(); }
};
std::vector<std::string> list(const DbValue& v, bool normalize = true);
Reward reward(const DbRow* row);

// DialogPanel._show: a phrase without speech advances after
// (13 + len(name) + len(text)) x 0.05 s, plus 1 s for the first phrase
// (lengths in characters).
float phraseSeconds(int nameChars, int textChars, bool first);

// DialogPanel._process (AUD-7f21755): a voiced phrase lasts while its line is still being prepared or plays
// (game_sound.speaking) and is over when the playback is, early or late, or when the line never started. With no
// playback to follow (no sound device, or a voice the player muted: a silent one-shot is dropped) and for an
// unvoiced phrase, its timer (phraseSeconds, or the line's length) counts down.
bool phraseOver(bool voiced, bool followsPlayback, bool speechHeld, float timer);

// EIAudio.speech: phrase n's voice in speech.res, "briefing/<id>/<n>.mp3"
// (the English / German archives), else the Russian edition's "t/" or "s/"
// copy of it (pick 0 or 1, random in the original); empty when it has none.
std::string speechKey(const std::function<bool(const std::string&)>& has, const std::string& id, int n, int pick);

// DialogPanel._layout_text over its items: words with their pixel widths
// and newline items. A word joins the line while the widths so far plus a
// space after each stay under the width (a line's first word always does);
// a newline item ends the line and the paragraph (an empty paragraph is an
// empty line). Every line but a paragraph's last, and not the text's last,
// with two or more words is justified: gap = floor((width - words) / (n - 1)).
struct Item {
	std::string text;
	float width = 0;
	bool newline = false;
};
struct Line {
	int from = 0, to = 0;  // items [from, to)
	bool paragraphEnd = false;
	float gap = 0;         // after each word but the last
};
std::vector<Line> layout(const std::vector<Item>& items, float width, float space);
// The items of text (words split on spaces and tabs, a line break a newline
// item), measured by `measure`.
void addText(std::vector<Item>& items, const std::string& text, const std::function<float(const std::string&)>& measure);

// ---- the dialog box's geometry (DialogPanel, TopicList)
// The 800 x 600 frame fitted to the window (Interface800.fit_rect): scale
// min(w / 800, h / 600), centred.
struct Rect {
	float x = 0, y = 0, w = 0, h = 0;
	bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};
struct Frame {
	float k = 1, ox = 0, oy = 0;
	float x(float x800) const { return ox + x800 * k; }
	float y(float y800) const { return oy + y800 * k; }
	float toX(float px) const { return (px - ox) / k; }
	float toY(float py) const { return (py - oy) / k; }
};
Frame fitFrame(float width, float height);
constexpr Rect PhraseBox{155, 416, 490, 164}, PhraseFrame{150, 411, 500, 174}, PhraseText{165, 426, 470, 144};
constexpr Rect PhraseWheel{165, 426, 460, 144}, TopicBox{200, 430, 400, 140}, TopicFrame{195, 425, 410, 150};
constexpr Rect TopicBar{584, 440, 10, 120};
constexpr float PhraseTextWidth = 456, FontEm = 15;
constexpr int TopicRows = 5;
// The text's pixel em at frame scale k: max(6, round(15 k)); the shadow
// offset max(1, round(k)).
int fontPx(float k);
float shadowPx(float k);
// TopicList: row i of the five shown (210, 440 + 24 i, 360 x 24) takes the
// mouse; its text goes in (215, 442 + 24 i, 365 x 22). topicAt: the row
// (top + i) under an 800 x 600 point, -1 none.
Rect topicRow(int i);
Rect topicText(int i);
int topicAt(float x800, float y800, int top, int count);
// DialogPanel._frame: four mitred strips w wide inside r, each a quad from
// two outer corners to the inner ones; the "saveload" sheet's u 2..180 along
// the side, v 254 on the outer edge and 249 on the inner one (pixels of the
// flipped 256 sheet). Corners in 800 x 600 points: outer a, outer b, inner b,
// inner a.
struct Quad {
	float x[4], y[4], u[4], v[4];
};
std::vector<Quad> frameQuads(const Rect& r, float w = 5);

// DialogPanel quest-item shows ("#show <item> N" before a phrase): slot
// N - 1, centred at (ShowX, ShowY)[slot % 7] of the 800 x 600 frame. Slots
// 0..6 get a black 0xa0 square of 120 x 120 in a 130 x 130 saveload frame;
// from slot 8 on the figure is drawn at alpha 0x82. An item stays until its
// "#hide" (N 0), its next "#show" (it moves to the end of the list) or the
// conversation's end; only quest items with a look are shown.
constexpr float ShowX[7] = {300, 500, 200, 400, 600, 75, 725};
constexpr float ShowY[7] = {300, 300, 300, 300, 300, 500, 500};
struct ItemShow {
	std::string item;
	int slot = 0;
};
void applyShows(std::vector<ItemShow>& shown, const std::vector<std::pair<std::string, int>>& shows,
	const std::function<bool(const std::string&)>& showable);
inline bool showBacked(int slot) { return slot >= 0 && slot < 7; }
inline float showAlpha(int slot) { return slot > 7 ? float(0x82) / 255.0f : 1.0f; }
Rect showSquare(int slot);  // the black square (slots 0..6)
Rect showFrame(int slot);   // its frame
// _layout_shows: the figure at (x, y, 12) at scale 1, turned pi about x, seen
// through the interface camera over the 240 x 240 point view round its centre.
hud::ItemPlace showPlace(int slot, const Frame& frame);

// ---- conversation camera (game/dialog_camera.gd DialogCamera)
// EI ground coordinates (x, y; z up; metres): the cast's staged places and
// heights, and each unit's prototype "dialog cam distance" / "dialog cam height".
struct ShotCast {
	bool hasB = false, hasC = false;
	float pos[3][2] = {{0, 0}, {0, 0}, {0, 0}};  // a, b, c
	float z[3] = {0, 0, 0};
	float facingA = 0;  // a's facing (radians), used without b
	float camDistance[3] = {0, 0, 0}, camHeight[3] = {1.5f, 1.5f, 1.5f};
};
struct Shot {
	float eye[3] = {0, 0, 0}, target[3] = {0, 0, 0};
	std::string hide;  // the actors taken out of view ("b", "ba", ...)
	// PAR-74d614e: the camera stays where the last shot put it (only `hide` applies). game.exe views an actor only
	// when it is there (ViewPreset 2-12: `if (third) view(third, ...)`), and only for a phrase whose speaker is one
	// of the shown speakers (ei-rebuild ui_briefing_dialogue.cpp:174-218, ui_briefing_phrases.cpp:255-287).
	bool keep = false;
};
// Briefings._face: the protagonist's mark is d = the partner's "dialog cam
// distance" + 2.5 m in front of the partner (along its facing), facing it; in
// a #cage zone the partner goes as far in front of the protagonist instead.
// The third actor's mark is the middle of the two turned by a right angle,
// mid + (b.y - mid.y, mid.x - b.x), facing the middle. EI ground metres,
// facings in radians (Vector2.from_angle).
struct Stage {
	float a[2] = {0, 0}, b[2] = {0, 0}, c[2] = {0, 0};
	float angleA = 0, angleB = 0, angleC = 0;
	bool moveA = false, moveB = false, moveC = false;
};
Stage stage(const float a[2], float facingA, const float b[2], float facingB, float camDistanceB, bool cage, const float* c = nullptr);

// DialogCamera.shot without the obstruction search (the caller traces):
// "#camera N angle distance height" places a free shot (N 2 / 3 / 4 = a / b /
// c, else the two-shot); otherwise preset N (1..12), or, without one, 1 on
// the first phrase, else 2 / 4 / 3 by the speaker (0 a, 1 b, 2 c, -1 other).
// speaker: the cast slot (0 a, 1 b, 2 c), ShownSpeaker for a shown speaker who is none of them (the partner's preset,
// game.exe's else branch), NotShown for a name that is no shown speaker (the camera stays, PAR-74d614e).
constexpr int NotShown = -1;
constexpr int ShownSpeaker = 3;
Shot shot(const ShotCast& cast, int camera, const std::vector<float>& camArgs, int speaker, bool first);
// DialogCamera._clear_shot's eyes in the order tried: the shot's own, then
// turned about the target by 0, 30, -30, 60, -60, 90, -90, 135, -135 and 180
// degrees (counter-clockwise from above) for each lift of 0, 1 and 2 m within
// each distance scale of 1, 0.75 and 0.5 (the height difference scaled too).
std::vector<std::array<float, 3>> eyeCandidates(const float eye[3], const float target[3]);
// DialogCamera._clear's probe ends: the target, then 0.35 m up and 0.18 m to
// either side of the line of sight. An eye less than 0.3 m above the ground
// is not clear either (the caller's test).
std::array<std::array<float, 3>, 3> probeTargets(const float eye[3], const float target[3]);
// CL-180 (remake): when no eye is clear, the camera never goes back to the authored eye unchecked (it can be under
// the ground or inside a house, a black view under path tracing). The candidate above the ground with the most clear
// probe lines (the first of equals), else -1: the caller then lifts the authored eye above the ground.
int fallbackEye(const std::vector<int>& clearProbes, const std::vector<bool>& aboveGround);
// CL-485: a phrase's shot is a cut when it comes from the game's own view or its eye or target moved more than
// CutReach (m) from the shot before. A cut drops the renderer's history (temporal upscaling, the path tracer's
// reservoirs and denoiser): carried over from the last shot, the new shot's shadows faded in over many frames.
constexpr float CutReach = 0.05f;
bool shotIsCut(const float lastEye[3], const float lastTarget[3], const float eye[3], const float target[3], bool fromGameView);

// ---- the actors' presentation (DialogPanel._pose_actors, unit_model.gd begin_dialogue, dialogue_mouth.gd)
// unit_model.gd dialogue_clip: the special's modifier. A phrase's #animation (>= 1) for the speaker; else unhuma
// picks one of four speaking / listening specials (roll), other templates 1 speaking, 2 listening.
int dialogueSpecial(const std::string& templateName, bool speaking, int special, uint32_t roll);

// DialogueMouth.specification: <mask>mouth[_<skin>] (race type 0x32) and the mouth's rectangle in the 256-space
// body atlas (x, 256 - mouth_y - h, w, h); empty name when the race has no mouth.
struct MouthSpec {
	std::string name;
	float x = 0, y = 0, w = 0, h = 0;
	bool valid() const { return !name.empty(); }
};
MouthSpec mouthSpec(const DbRow* proto, const DbRow* race);
// DialogueMouth.prepare / _composite: the strip of the mouth atlas (closed the bottom row, open the one above it),
// in that image's pixels; false when the atlas cannot hold it.
struct MouthStrip {
	int x = 0, y = 0, w = 0, h = 0;
};
bool mouthStrip(int imageW, int imageH, float rectW, float rectH, bool open, MouthStrip& out);
// _composite: the base atlas with the strip stretched (bilinear) over the spec's rectangle, mips rebuilt: the
// 256-space body atlas, or a detailed head's 128-space face painting (y - 28). Invalid when it cannot be made.
// With sharper artwork, level 1 is the original artwork and the mouth is drawn there too.
Image composeMouth(const Image& base, const Image& mouth, const MouthSpec& spec, bool detailedHead, bool open,
	bool authoredLevel = false);
// DialogueMouth.advance: the lips toggle after 3..10 updates of 55 ms (native 5341a0's countdown).
inline float mouthToggleSeconds(uint32_t roll) { return float(3 + roll % 8) * 0.055f; }

// The walk back after a conversation (native 608410 / LiA53bd80 restore the third actor, then a #cage partner;
// briefings.gd complete, world.gd _tick_dialog_movers): the unit walks to the spot it stood on, then turns to the
// facing it had, at 1 / tick radians per second. It turns once it is within 0.1 m or has stood idle for two
// ticks (a blocked route); after 30 s it is placed and faced at once. Before 2026-11-14 the port only walked it
// back, so the NPC kept the walk's heading and stood with its back to where it used to look (GitHub #183).
struct ReturnWalk {
	float elapsed = 0.0f;
	bool turning = false;
};
enum class ReturnAction { Walk, StartTurn, Turn, Place, Done };
constexpr float ReturnTick = 0.055f;
constexpr float ReturnDeadline = 30.0f;
constexpr float ReturnTurnRate = 1.0f / ReturnTick;  // radians per second
// distance: metres from the spot; facingError: radians between the unit's facing and the one to restore.
inline ReturnAction returnStep(ReturnWalk& r, float dt, float distance, bool idle, float facingError) {
	r.elapsed += dt;
	if (r.elapsed > ReturnDeadline) return ReturnAction::Place;
	if (!r.turning) {
		if (distance < 0.1f || (idle && r.elapsed > ReturnTick * 2.0f)) {
			r.turning = true;
			return ReturnAction::StartTurn;
		}
		return ReturnAction::Walk;
	}
	// world.gd: done when the two facing vectors are within 0.1 (squared distance 0.01), about 0.1 rad.
	const float e = facingError < 0.0f ? -facingError : facingError;
	return e < 0.1f ? ReturnAction::Done : ReturnAction::Turn;
}

}  // namespace talk
}  // namespace ei
