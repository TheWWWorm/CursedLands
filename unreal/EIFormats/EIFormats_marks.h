#pragma once
// The ground marks of the selection and of an order (game/order_marks.gd
// OrderMarks; game/unit.gd preview_order_path / _send_motion_notice): option
// select_type's green triangle, option show_path's ghost dots and the
// target's ring or cross. Header only.
#include "EIFormats.h"
#include "EIFormats_nav.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <vector>

namespace ei::marks {
// PAR-719e62a, game.exe CUnitClientSpecific::PlayStepSounds 0x534b60: every unit the client knows (the server's
// relevance radius) leaves footprints. A print is shown at once only when its walker is in the party or seen by it
// (unit flag 0x400000, set by the party state 0x668c10 from each member and its seen units and corpses, 0x66e0f0);
// the others are made hidden. With no eyes to reveal them (no party on this seat), only a seen unit on screen
// leaves prints, as before.
enum class StepPrint { None, Shown, Hidden };
// GH-346: idle clips also have ADB step records. A walking pose played in place while turning can
// cross its markers too. Only a moving walk/run can advance a footprint trail.
inline bool walkingStep(uint32_t action, bool moving) {
    return moving && (action == 4 || action == 5);
}
// The same foot can cross a new marker during a direction or clip change without leaving its
// previous print. Keep the last accepted centre, so a series of short advances still adds up.
inline bool newFootContact(const Vec2* last, const Sole& sole) {
    if (!last) return true;
    const float dx = sole.x - last->x, dy = sole.y - last->y;
    const float radius = std::min(sole.w, sole.h);
    return dx * dx + dy * dy > radius * radius;
}

inline StepPrint stepPrint(bool seen, bool onScreen, bool relevant, bool haveEyes) {
    if (!haveEyes || !relevant) return seen && onScreen ? StepPrint::Shown : StepPrint::None;
    return seen ? StepPrint::Shown : StepPrint::Hidden;
}
// CWorldClient::MarkFootprintsInSight 0x56d740 -> 0x571d50, from each party unit's AdvanceTime 0x52fc40: a hidden
// print shows once the unit stands within the print's scale (its walker's visibility, conspicuity[0]) times its
// vision range (sight by the light: the fog's sight reach).
inline bool printRevealed(float dx, float dy, float scale, float visionRange) {
    return std::hypot(dx, dy) <= scale * visionRange;
}
// BLOOD_TYPES on every seat (ONE-hit): a blood type's hit particle, types 1 / 5 the red 0x200f, then 0x2031..0x2033;
// 0 none.
inline int bloodParticle(int bloodType) {
    static const int types[9] = {0, 0x200f, 0x2031, 0x2032, 0x2033, 0x200f, 0x2031, 0x2032, 0x2033};
    return bloodType >= 1 && bloodType <= 8 ? types[bloodType] : 0;
}

// SelectionType 1 (CornerSize 0.5): with s = size / 3 and r / u the unit's
// right and backward ground axes, an outer triangle P + 3s r + 2s u,
// P - 3s r + 2s u, P - 5s u and an inner one P + 2s r + 1.4s u,
// P - 2s r + 1.4s u, P - 4s u joined into a band of six triangles, flat at the
// ground + 0.3, green at half alpha; the apex along the figure's facing.
constexpr float SelSize = 0.5f;

// GH-248 (owner decision, a remake change): an order's dots and target mark stand on the water surface where the
// route wades, instead of on the bed under it, so the original's under-water hiding never drops them mid-route.
// `water` is the cell's water level (-inf when dry).
inline float markSurface(float ground, float water) { return std::isfinite(water) ? std::max(ground, water) : ground; }
constexpr uint32_t SelColor = 0x8000ff00u;  // ARGB (0, 1, 0, 128 / 255)
inline const std::vector<Vec2>& selVerts() {
	static const std::vector<Vec2> v = {{3, 2}, {-3, 2}, {0, -5}, {2, 1.4f}, {-2, 1.4f}, {0, -4}};
	return v;
}
inline const std::vector<int>& selTris() {
	static const std::vector<int> t = {0, 4, 3, 0, 1, 4, 1, 5, 4, 1, 2, 5, 2, 3, 5, 2, 0, 3};
	return t;
}
// The band's 18 vertices (EI metres) for a unit at `centre` facing `forward`
// (a ground direction, any length) on ground height `groundZ`.
inline std::vector<Vec3> selectionTriangle(Vec2 centre, Vec2 forward, float groundZ) {
	std::vector<Vec3> out;
	const float len = std::sqrt(forward.x * forward.x + forward.y * forward.y);
	if (len <= 0.0f) return out;
	const float s = SelSize / 3.0f;
	const Vec2 f{forward.x / len, forward.y / len};
	const Vec2 r{f.y * s, -f.x * s}, up{-f.x * s, -f.y * s};
	for (int i : selTris()) {
		const Vec2 v = selVerts()[size_t(i)];
		out.push_back({centre.x + r.x * v.x + up.x * v.y, centre.y + r.y * v.x + up.y * v.y, groundZ + 0.3f});
	}
	return out;
}

// The order's mode (preview_order_path): 0 a move, 1 follow / use, 2 attack /
// cast, 3 no dots (already in range, or no route).
enum Mode { Move = 0, Follow = 1, Attack = 2, NoDots = 3 };
// The dots' colour option k118 by mode (OrderMarks._show: [1, 0, 2][mode]):
// a move green, a follow / use grey, an attack / cast orange.
inline float pathK118(int mode) {
	static const float k[3] = {1.0f, 0.0f, 2.0f};
	return k[std::clamp(mode, 0, 2)];
}
inline uint32_t pathColor(float k118) {
	return k118 == 0.0f ? 0xb0b0b0u : k118 == 1.0f ? 0x40ff40u : k118 == 2.0f ? 0xff8028u : 0u;
}

inline float dist2(Vec2 a, Vec2 b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y); }

// _send_motion_notice: the mode and whether the target gets the red cross
// (0x203b) rather than the green ring (0x203a). reach < 0 is a move: a cross
// when the route ends no nearer than 10% of the unit's distance to the
// target. With a reach: already in range no dots; no route the cross; else
// the cross when the route's end is out of range.
struct Notice {
	int mode = Move;
	bool cross = false;
	bool cutoff = false;  // the dots stop at the action's contact (reachCutoff)
};
inline Notice notice(int mode, float reach, bool failed, Vec2 pos, Vec2 at, Vec2 end, bool alreadyInRange, bool endInRange) {
	Notice n;
	n.mode = mode;
	if (reach < 0.0f) {
		if (!failed) n.cross = dist2(end, at) >= dist2(pos, at) * 0.01f;
	} else if (alreadyInRange) {
		n.mode = NoDots;
	} else if (failed) {
		n.mode = NoDots;
		n.cross = true;
	} else {
		n.cross = !endInRange;
		n.cutoff = !n.cross;
	}
	if (failed && !(reach >= 0.0f && alreadyInRange)) {
		n.mode = NoDots;
		n.cross = true;
	}
	return n;
}

// unit.gd _ghost_ray (Native54bcb0, AUD-c78e0fa): what the action must see from where it would start. A weapon
// attack or a use on a creature: a terrain ray to its eye, waived within 10 m² of it; a traced spell (require_trace)
// on a creature: waived within (the two radii + 0.3)²; a traced spell on a place: to its ground + 1 m. No ray for a
// move, an attack on a place or an untraced spell.
struct GhostRay {
	bool on = false;
	Vec2 point{};
	float z = 0.0f, overlap = 0.0f;
};
inline GhostRay ghostRay(bool hasTarget, Vec2 targetPos, float targetEyeZ, float radii, bool casting, bool traced, Vec2 at,
	float groundAt) {
	GhostRay r;
	if ((casting && !traced) || (!hasTarget && !casting)) return r;
	r.on = true;
	if (hasTarget) {
		r.point = targetPos;
		r.z = targetEyeZ;
		r.overlap = casting ? (radii + 0.3f) * (radii + 0.3f) : 10.0f;
	} else {
		r.point = at;
		r.z = groundAt + 1.0f;
	}
	return r;
}
// _ghost_in_range: within reach of `at`, and the action's ray clear from the unit's eye there (rayClear: World.terrain_ray
// >= 0.1 from that eye to the ray's point at its height).
inline bool ghostInRange(Vec2 p, Vec2 at, float reach, const GhostRay& ray,
	const std::function<bool(Vec2 from, Vec2 to, float toZ)>& rayClear) {
	if (dist2(p, at) > reach * reach) return false;
	if (!ray.on || dist2(p, ray.point) < ray.overlap) return true;
	return rayClear(p, ray.point, ray.z);
}

// The ghost (OrderMarks.GHOST_BASE 0.5): 0.5 x 0.5 m = 0.25 m a logic tick on
// level ground; at most 2,500 dots, a long route resampled over the whole.
constexpr float GhostStep = 0.25f;
constexpr int MaxDots = 2500;

inline float routeLength(const std::vector<Vec2>& route) {
	float l = 0.0f;
	for (size_t i = 1; i < route.size(); ++i) l += std::sqrt(dist2(route[i - 1], route[i]));
	return l;
}
inline Vec2 along(const std::vector<Vec2>& route, float d) {
	if (route.empty()) return {};
	for (size_t i = 1; i < route.size(); ++i) {
		const float seg = std::sqrt(dist2(route[i - 1], route[i]));
		if (d <= seg && seg > 0.0f) {
			const float t = d / seg;
			return {route[i - 1].x + (route[i].x - route[i - 1].x) * t, route[i - 1].y + (route[i].y - route[i - 1].y) * t};
		}
		d -= seg;
	}
	return route.back();
}
// along() for distances that only grow: it keeps the segment it reached, so a sweep over the whole route visits each
// segment about once instead of walking from the first one for every point (AUD-783e8d2). `visits` counts segment
// lengths measured.
struct RouteWalk {
	const std::vector<Vec2>& route;
	size_t i = 1;
	double start = 0.0;  // the distance where segment i begins (double: no drift over a long route)
	int visits = 0;
	explicit RouteWalk(const std::vector<Vec2>& r) : route(r) {}
	Vec2 at(float d) {
		if (route.empty()) return {};
		float left = float(double(d) - start);
		for (; i < route.size(); ++i) {
			const float seg = std::sqrt(dist2(route[i - 1], route[i]));
			++visits;
			if (left <= seg && seg > 0.0f) {
				const float t = left / seg;
				return {route[i - 1].x + (route[i].x - route[i - 1].x) * t, route[i - 1].y + (route[i].y - route[i - 1].y) * t};
			}
			left -= seg;
			start += double(seg);
		}
		return route.back();
	}
};
// The first distance along the route within `reach` of `at` (the ghost's
// action contact, _ghost_cutoff), the route's length if never.
inline float reachCutoff(const std::vector<Vec2>& route, Vec2 at, float reach, int* visits = nullptr) {
	const float l = routeLength(route);
	RouteWalk walk(route);
	float found = l;
	for (float d = 0.0f; d < l; d += GhostStep * 0.5f)
		if (dist2(walk.at(d), at) <= reach * reach) { found = d; break; }
	if (visits) *visits = walk.visits;
	return found;
}
// OrderMarks._ghost_ticks over the route's motion record: the unit's own MotionSpline at GHOST_BASE 0.5 from its
// place to the route's end, with its facing. The dots follow the curve the unit walks; straight lines between the
// route's points (one a cell) zig-zagged on any course that is not a multiple of 45 degrees (CL-178).
constexpr double GhostBase = 0.5;
inline nav::Spline ghostSpline(Vec2 start, Vec2 end, const nav::MotionRecord& record, double heading) {
	nav::Spline spline;
	if (!record.cells.empty())
		spline.build(start, end, record.cells.data(), record.cells.size(), record.values.data(), record.values.size(),
			GhostBase, 1e10, std::isfinite(heading) ? heading : 0.0);
	return spline;
}
// Unit._ghost_cutoff: the spline sampled every five ticks, stopping at a repeated position or one in range.
inline double ghostCutoffTicks(const nav::Spline& spline, const std::function<bool(Vec2)>& inRange) {
	double f = 0.0;
	Vec2 previous{std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity()};
	for (int guard = 0; guard < 1000000; ++guard) {
		const Vec2 current = spline.sample(f).p;
		if ((current.x == previous.x && current.y == previous.y) || inRange(current)) return f;
		previous = current;
		f += 5.0;
	}
	return f;
}
// _ghost_ticks: one dot a tick up to the cutoff (ticks), min(last, 2499) steps over the whole spline.
inline std::vector<Vec2> ghostSplineDots(const nav::Spline& spline, double cutoffTicks) {
	std::vector<Vec2> out;
	if (spline.nodes().empty()) return out;
	double last = std::isfinite(spline.duration()) ? std::ceil(spline.duration()) : 0.0;
	last = std::max(0.0, std::min(last, std::floor(cutoffTicks)));
	const int steps = std::min(int(last), MaxDots - 1);
	for (int tick = 0; tick <= steps; ++tick) out.push_back(spline.sample(steps > 0 ? last * double(tick) / double(steps) : 0.0).p);
	return out;
}

// _ghost_ticks: the dots' points along the route (EI x, y), one a ghost tick
// up to `cutoff` metres (negative: the whole route): last = ceil(length /
// step) ticks, min(last, 2499) steps, each at last x i / steps ticks.
inline std::vector<Vec2> ghostDots(const std::vector<Vec2>& route, float cutoff, int* visits = nullptr) {
	std::vector<Vec2> out;
	if (route.empty()) return out;
	const float l = routeLength(route);
	float last = std::ceil(l / GhostStep);
	if (cutoff >= 0.0f) last = std::max(0.0f, std::min(last, std::floor(cutoff / GhostStep)));
	const int steps = std::min(int(last), MaxDots - 1);
	RouteWalk walk(route);
	for (int i = 0; i <= steps; ++i) {
		const float t = steps > 0 ? last * float(i) / float(steps) : 0.0f;
		out.push_back(walk.at(std::min(l, t * GhostStep)));
	}
	if (visits) *visits = walk.visits;
	return out;
}

}  // namespace ei::marks
