#pragma once
// The player's control rules, from the remake: Game.order_on, _forced_mode,
// _click, _box_select, pick_lever, _spell_shortcut (game/game.gd);
// Session.command_allowed, _arm_exit, _check_exits, village_move_limit,
// _double_stand, _lever_unit, lever_requirement (game/session.gd);
// CameraRig.speed_factor and its held zoom (ui/camera_rig.gd). Header only.
#include "EIFormats.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace ei {
namespace controls {

// Session.command_allowed: what a village ("brief" zone) refuses. Scripted
// attacks and casts bypass it; only the player's commands come through here.
enum class Command { Attack, Cast, Steal, Use, Aggression, Gait, Move, Other };
inline bool commandAllowed(bool village, Command c, int gait = 2, bool swarm = false) {
	if (!village) return true;
	switch (c) {
		case Command::Attack:
		case Command::Cast:
		case Command::Steal:
		case Command::Use:
		case Command::Aggression:
			return false;
		case Command::Gait:
			return gait >= 2;
		case Command::Move:
			return !swarm;
		default:
			return true;
	}
}

// Game.set_speed: villages and the route map take the pause sector only.
inline bool speedAllowed(int sector, bool village, bool mapOpen) {
	return sector >= 0 && sector <= 2 && (sector == 0 || !(village || mapOpen));
}
// Session.zone_speed: the field's chosen rate, masked by a village or the route map.
inline int zoneSpeed(int fieldSpeed, bool village, bool mapOpen) {
	return village || mapOpen ? 0 : fieldSpeed;
}

// Game._forced_mode: only with a selection; Alt, then an aim, then Ctrl.
enum class Forced { None, Alt, Aim, Ctrl };
inline Forced forcedMode(bool selection, bool alt, int aim, bool ctrl) {
	if (!selection) return Forced::None;
	if (alt) return Forced::Alt;
	if (aim >= 0) return Forced::Aim;
	return ctrl ? Forced::Ctrl : Forced::None;
}
// Game._forced_mode with the touch controls' Force move / Force attack (touch_force: 1 "alt", 2 "ctrl"): it comes first,
// with or without a selection.
inline Forced forcedMode(bool selection, bool alt, int aim, bool ctrl, int touchForce) {
	if (touchForce == 1) return Forced::Alt;
	if (touchForce == 2) return Forced::Ctrl;
	return forcedMode(selection, alt, aim, ctrl);
}
// CL-382: Game._unhandled_input / Game._cast_at: a picked choice (a spell, a belt item, Follow or Use/Steal)
// takes the click, so no selection box starts, unless a forced order is held; then it stays picked. Both seats.
inline bool pickedTakesClick(Forced force, bool spell, bool belt, bool follow, bool science) {
	return force == Forced::None && (spell || belt || follow || science);
}

// Game._click: an aim armed by a key press is spent on a living unit; anywhere
// else the click only cancels it (no swarm move).
inline bool armedAimCancels(bool armedByKey, bool selection, bool livingUnit) {
	return armedByKey && selection && !livingUnit;
}

// Game.order_on: what a plain left click on a known target does.
enum class Order { None, Revive, Talk, VillageMove, Select, Loot, Attack, Lever, Move };
struct Click {
	bool village = false, add = false, selection = false;
	bool unit = false, alive = false, own = false;
	bool revivable = false, talkable = false, lootable = false, hostile = false, lever = false;
	// A village unit ready to talk (no orders it holds), topics or none: the original's click test (game.exe 6030f0).
	bool talkReady = false;
};
inline Order orderOn(const Click& c) {
	if (!c.add && c.revivable) return Order::Revive;
	if (c.village) {
		if (c.unit && c.alive) return c.talkable ? Order::Talk : Order::None;
		return Order::VillageMove;
	}
	if (c.unit && c.own) return Order::Select;
	if (!c.selection) return Order::None;
	if (c.unit && !c.alive && c.lootable) return Order::Loot;
	if (c.unit && c.alive && c.hostile) return Order::Attack;
	return c.lever ? Order::Lever : Order::Move;
}

// GH-274: the original's village click on a living unit ready to talk plays buttons\base\click1.wav (6030f0 ->
// 5f7e60 at 0x603215) before 608b20 builds the topics, so a unit with none clicks and opens nothing. A click with
// topics plays it as the list opens (the dialog box's click); this is the one that has none.
inline bool talkClickSounds(const Click& c, Order order) {
	return order == Order::None && c.village && c.unit && c.alive && c.talkReady;
}

// Session._double_stand: a double-clicked order stands a unit up when the
// target is out of reach from where it is.
inline bool doubleStands(bool run, bool standing, float distance, float reach) {
	return run && !standing && distance > reach;
}
constexpr float LeverStandReach = 3.0f;  // apply_command "use_lever", metres

// Game.my_units: the commanded units in roster order (the heroes, then the active companions), and any
// other commanded unit after them in the order given. select1..3, the faces and the pad's cycle use it on
// every seat; a guest once ordered its party by entity id.
template <class Id>
std::vector<Id> rosterOrder(std::vector<Id> units, const std::vector<Id>& roster) {
	std::vector<Id> out;
	out.reserve(units.size());
	for (const Id& member : roster)
		for (size_t i = 0; i < units.size(); ++i)
			if (units[i] == member) { out.push_back(member); units.erase(units.begin() + std::ptrdiff_t(i)); break; }
	out.insert(out.end(), units.begin(), units.end());
	return out;
}

// The selection's aggression for the mode toggle (FieldToggleAggression): -1 with none of the seat's units selected,
// 0 or 1 when they all agree, -2 when mixed (CL-380: both seats fold their own units' flags here).
inline int selectionAggression(const std::vector<bool>& aggressive) {
	int v = -1;
	for (const bool flag : aggressive) {
		const int a = flag ? 1 : 0;
		v = v == -1 ? a : v == a ? v : -2;
	}
	return v;
}

// pad_field.gd _gait_entries' preselected mode (CL-470): GameHUD._selected_gait, the selected units' gait when they
// all agree (-1 none, -2 mixed, game_hud.gd:1039-1045); else the leader's (-1 without one).
inline int selectionGait(const std::vector<int>& gaits, int leaderGait) {
	int v = -1;
	for (const int g : gaits) v = v == -1 ? g : v == g ? v : -2;
	return v >= 0 ? v : leaderGait;
}

// Game.my_units, select1..3: the n-th living member, not the roster slot. -1 none.
inline int livingMember(const std::vector<bool>& alive, int index) {
	int seen = 0;
	for (size_t i = 0; i < alive.size(); ++i) {
		if (alive[i] && seen++ == index) return int(i);
	}
	return -1;
}

// Game._key_action select1..3 (cases 0x37-0x39): the camera goes to the chosen member when Ctrl or Alt
// is held, and always in the modern camera style. Every co-op seat uses this one rule.
inline bool selectMemberFollows(bool modifierHeld, bool modernCamera) {
	return modifierHeld || modernCamera;
}

// Game._key_action pause / decel / accel (sector 0 / 1 / 2): only pause acts while the game is paused,
// on every co-op seat. The clock dial's own clicks are not keys and keep their rules.
inline bool clockKeyAllowed(int sector, bool paused) {
	return sector == 0 || !paused;
}

// Game._box_select: a body rectangle meets the frame.
struct ScreenRect {
	float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	bool has(float x, float y) const { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
	bool meets(const ScreenRect& o) const { return x0 <= o.x1 && o.x0 <= x1 && y0 <= o.y1 && o.y0 <= y1; }
};

// flying_hp.gd _anchor (AUD-e76d8fc): a unit's floating numbers stand at the centre of the drawn screen rectangle of
// the first of its parts hd / bd / hp, else of the union of its drawn parts' rectangles. Each rectangle is clipped
// to the screen, and one wholly off it is not drawn. Without such a part (`hasPart` false), or with nothing drawn,
// there is no number.
inline bool flyingAnchor(bool hasPart, const ScreenRect* part, const std::vector<ScreenRect>& drawn, float width,
	float height, float& x, float& y) {
	const auto clip = [&](ScreenRect r, ScreenRect& out) {
		r.x0 = r.x0 > 0.0f ? r.x0 : 0.0f;
		r.y0 = r.y0 > 0.0f ? r.y0 : 0.0f;
		r.x1 = r.x1 < width ? r.x1 : width;
		r.y1 = r.y1 < height ? r.y1 : height;
		if (!(r.x0 < r.x1 && r.y0 < r.y1)) return false;
		out = r;
		return true;
	};
	if (!hasPart) return false;
	ScreenRect at;
	bool any = part && clip(*part, at);
	if (!any) {
		for (const ScreenRect& r : drawn) {
			ScreenRect c;
			if (!clip(r, c)) continue;
			if (!any) {
				at = c;
				any = true;
				continue;
			}
			at.x0 = c.x0 < at.x0 ? c.x0 : at.x0;
			at.y0 = c.y0 < at.y0 ? c.y0 : at.y0;
			at.x1 = c.x1 > at.x1 ? c.x1 : at.x1;
			at.y1 = c.y1 > at.y1 ? c.y1 : at.y1;
		}
	}
	if (!any) return false;
	x = (at.x0 + at.x1) * 0.5f;
	y = (at.y0 + at.y1) * 0.5f;
	return true;
}

// Game.pick_lever: the nearest lever with a part rectangle under the pointer,
// else the nearest origin within 40 pixels. -1 none.
constexpr float LeverAssistPixels = 40.0f;
struct LeverSight {
	bool inRect = false;
	float depth = 0;
	bool inFront = false;
	float originPixels = 0;
};
inline int pickLever(const std::vector<LeverSight>& levers) {
	int best = -1, nearby = -1;
	float depth = 0, assist = LeverAssistPixels;
	for (size_t i = 0; i < levers.size(); ++i) {
		const LeverSight& l = levers[i];
		if (l.inRect && (best < 0 || l.depth < depth)) {
			best = int(i);
			depth = l.depth;
		}
		if (l.inFront && l.originPixels < assist) {
			assist = l.originPixels;
			nearby = int(i);
		}
	}
	return best >= 0 ? best : nearby;
}
// Session._lever_unit: the first selected unit able and in reach of the
// lever; none: the first, whose order then fails normally.
struct LeverActor {
	bool capable = false, reaches = false;
};
inline int leverOperator(const std::vector<LeverActor>& actors) {
	for (size_t i = 0; actors.size() > 1 && i < actors.size(); ++i) {
		if (actors[i].capable && actors[i].reaches) return int(i);
	}
	return 0;
}
// Session.lever_requirement: the skill a lever's plain key asks for, 0 when it has none.
inline int leverSkillRequired(const std::vector<int32_t>& science) {
	return science.size() >= 3 && (science[0] & 1) != 0 && science[2] > 0 ? science[2] : 0;
}
// direct_control.gd active() on every seat: a direct view (2 third person, 3 first person; Auto already resolved)
// is chosen, whether or not a leader is usable now.
inline bool directView(int viewMode) { return viewMode > 1; }
// Game.world_tooltip's actors on every seat (CL-361): a direct view without the pointer asks direct.leader() alone,
// the first living own selected unit (none without one); any other view every living own selected unit.
inline int leverTipActors(int viewMode, bool pointer, int ownSelectedLiving) {
	return directView(viewMode) && !pointer ? (ownSelectedLiving > 0 ? 1 : 0) : ownSelectedLiving;
}

// Game._spell_shortcut: a repeat of the armed spell's key within 350 ms.
constexpr double SpellDoubleTapSeconds = 0.35;
inline bool spellRepeated(bool mod, bool option, bool sameKey, bool stillArmed, double age) {
	return !mod && option && sameKey && stillArmed && age <= SpellDoubleTapSeconds;
}
// Game._self_cast_key_blocked: a burst belongs to its first self-cast. Taps do
// nothing until that cast's midpoint, or while it waits to start.
inline bool selfCastTapBlocked(bool castStarted, float clipTime, float clipLength, bool orderWaiting, double age) {
	if (castStarted) return clipTime < clipLength * 0.5f;
	return orderWaiting || age <= SpellDoubleTapSeconds;
}

// An exit rectangle (x0, y0, x1, y1) turned by `angle` radians about its centre, grown by `pad` on each side.
// PAR-38a191b: the point is turned back by the angle (ei-rebuild ZoneExit::Contains); Rect2.has_point's
// half-open bounds otherwise. Angle 0 is the plain axis-aligned test.
inline bool exitRectHas(const float* r, float angle, float x, float y, float pad = 0.0f) {
	if (angle != 0.0f) {
		const float cx = (r[0] + r[2]) * 0.5f, cy = (r[1] + r[3]) * 0.5f;
		const float c = std::cos(angle), s = std::sin(angle), dx = x - cx, dy = y - cy;
		x = cx + dx * c + dy * s;
		y = cy - dx * s + dy * c;
	}
	return x >= r[0] - pad && x < r[2] + pad && y >= r[1] - pad && y < r[3] + pad;
}
// Session._exit_at's rectangle: #remove, else a #deploy that doubles as the
// trigger (campaign_map.gd); an exit to "none" has none.
inline bool exitHas(const daylight::ZoneExit& e, float x, float y) {
	if (e.to == "none" || e.to.empty()) return false;
	if (e.hasRemove) return exitRectHas(e.removeRect, e.removeAngle, x, y);
	return e.hasDeployRect && exitRectHas(e.deployRect, e.deployRectAngle, x, y);
}
inline int exitAt(const daylight::Zone& zone, float x, float y) {
	for (size_t i = 0; i < zone.exits.size(); ++i) {
		if (exitHas(zone.exits[i], x, y)) return int(i);
	}
	return -1;
}

// The leave-zone flow: Session._arm_exit, _check_exits, _auto_exit_check, _village_exit_check.
struct ExitWatch {
	int armed = -1;   // _leave_armed
	int shown = -1;   // _auto_exit
	bool seen = false;  // _auto_world == world
};
// Every move order re-arms: a deliberate click inside an open exit, or any move there with auto_exit.
inline void armExit(ExitWatch& w, int openExit, bool hasUnits, bool autoExit, int clickedExit) {
	w.armed = -1;
	if (hasUnits && openExit >= 0 && (autoExit || clickedExit == openExit)) w.armed = openExit;
}
struct FieldExits {
	bool autoExit = false;
	int partyExit = -1;     // _party_exit: the open exit holding every living hero
	bool busy = false;      // the route map or a briefing is up
	bool armedOpen = false, anyHero = false, allInArmed = false;
};
// The exit whose leave box opens now, -1 none.
inline int checkFieldExit(ExitWatch& w, const FieldExits& v) {
	if (v.autoExit) {
		if (!w.seen) {
			w.seen = true;
			w.shown = v.partyExit;  // entering or loading inside an exit does not ask
		} else if (v.partyExit < 0) {
			w.shown = -1;
		} else if (v.partyExit != w.shown && w.armed < 0 && !v.busy) {
			w.shown = v.partyExit;
			return v.partyExit;
		}
	}
	if (w.armed < 0 || v.busy) return -1;
	if (!v.armedOpen) {
		w.armed = -1;
		return -1;
	}
	if (!v.anyHero || !v.allInArmed) return -1;
	const int n = w.armed;
	w.shown = n;
	w.armed = -1;
	return n;
}
struct VillageExits {
	bool automatic = false;  // auto_exit, or the leader under direct control
	int first = -1;          // the village's first exit
	bool inside = false;     // the party's first record stands in it
	bool busy = false, closed = false;
};
// The one village-exit decision (Session._village_exit_check for the campaign's leader, LmpTravel.check_exits'
// brief branch for every network player; CL-321 merged the two copies): `exit` the exit the party stands in, -1
// none; `shown` the exit it stood in when last decided, -2 never seen (entering inside an exit does not leave
// automatically); `armed` a clicked exit. A busy talk or a closed exit holds the decision without consuming it.
inline bool villageExitLeaves(int& shown, int& armed, int exit, bool automatic, bool busy, bool closed) {
	if (shown == -2) {
		shown = exit;
		if (automatic) return false;
	}
	if (exit < 0) {
		shown = -1;
		return false;
	}
	if ((automatic && exit == shown) || (!automatic && armed != exit) || busy || closed) return false;
	shown = exit;
	armed = -1;
	return true;
}
// A village leaves by its own rule: at once, the leader alone. The exit to leave by, -1 none.
inline int checkVillageExit(ExitWatch& w, const VillageExits& v) {
	int shown = w.seen ? w.shown : -2;
	w.seen = true;
	const bool leaves = villageExitLeaves(shown, w.armed, v.inside ? v.first : -1, v.automatic, v.busy, v.closed);
	w.shown = shown;
	return leaves ? v.first : -1;
}

// A zone's ".restrict x y r" circle (Session.village_move_limit, CameraRig.clamp_look_at).
struct Circle {
	float x = 0, y = 0, r = 0;
};
inline Circle villageCircle(const daylight::Zone& zone) {
	if (zone.type != "brief" || !zone.hasRestrict || zone.restrict[2] <= 0.0f) return {};
	return {zone.restrict[0], zone.restrict[1], zone.restrict[2]};
}
inline void clampToCircle(const Circle& c, float& x, float& y) {
	if (c.r <= 0.0f) return;
	const float dx = x - c.x, dy = y - c.y, d2 = dx * dx + dy * dy;
	if (d2 <= c.r * c.r) return;
	const float k = c.r / std::sqrt(d2);
	x = c.x + dx * k;
	y = c.y + dy * k;
}
// GameUnit._outside_village_move: a step that leaves the circle, or goes further out once
// outside. A character outside the circle in an older save can walk back in.
inline bool outsideCircle(const Circle& c, float fromX, float fromY, float toX, float toY) {
	if (c.r <= 0.0f) return false;
	const float d = (toX - c.x) * (toX - c.x) + (toY - c.y) * (toY - c.y);
	const float was = (fromX - c.x) * (fromX - c.x) + (fromY - c.y) * (fromY - c.y);
	return d > c.r * c.r + 0.001f && d >= was;
}
// Session.village_exit_path: the walkable corridor from the circle to an open exit, which
// steering may use without a click on the exit. `open`: that exit is open to this player.
inline bool onExitPath(const Circle& c, const daylight::ZoneExit& e, bool open, float x, float y) {
	if (c.r <= 0.0f || !e.hasRemove || !open) return false;
	const float* a = e.removeRect;
	if (exitRectHas(a, e.removeAngle, x, y, 0.5f)) return true;
	const float endX = (a[0] + a[2]) * 0.5f, endY = (a[1] + a[3]) * 0.5f;
	float startX = endX, startY = endY;
	clampToCircle(c, startX, startY);
	const float dx = endX - startX, dy = endY - startY, l = dx * dx + dy * dy;
	const float t = l > 0.0f ? std::fmax(0.0f, std::fmin(1.0f, ((x - startX) * dx + (y - startY) * dy) / l)) : 0.0f;
	const float px = startX + dx * t - x, py = startY + dy * t - y;
	return px * px + py * py <= 1.5f * 1.5f;
}
// Session._play_clock / restore_play_clock: the speed a save keeps, whatever a village or the
// route map was masking; an older save without it starts at the normal rate.
inline int savedFieldSpeed(int stored) { return stored < 0 ? 0 : stored > 1 ? 1 : stored; }

// CameraRig.speed_factor: a slider 0..100, 50 = x1, as x0.25 .. x4.
inline float speedFactor(int slider) { return std::pow(2.0f, (float(slider) - 50.0f) / 25.0f); }
// The zoom keys held: exp(rate), in and out; `held` > 0 zooms in.
inline float heldZoom(float distance, float held, float dt, float factor) {
	return distance * std::exp(-held * dt * 1.6f * factor);
}
// _process_modern: the camera runs on real time, at most 0.1 s a step.
inline float cameraStep(float realDelta) { return realDelta < 0.1f ? realDelta : 0.1f; }

}  // namespace controls
}  // namespace ei
