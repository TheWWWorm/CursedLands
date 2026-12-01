#pragma once
// unit.gd _do_direct_move and _direct_terrain_step: one logic tick of a steered (direct control) unit on the
// navigation grid. The port first moved the hero with the engine's capsule and refused any step whose straight
// line was not clear: no corner guidance, no slide along a blocker, no single axis. In the starting ruins the
// hero could not leave. Godot moves it here, on the grid, and so does the port now.
#include "EIFormats_nav.h"

#include <cmath>
#include <vector>

namespace ei::direct {

// _direct_terrain: the guided route a blocked step follows (a short spline round a corner or up a stair).
struct TerrainGuide {
    bool active = false;
    nav::Spline motion;
    double time = 0;
    Vec2 direction, at;
    double speed = 0;
    int revision = -1, cls = -1;
    void clear() { active = false; time = 0; }
};

namespace detail {
inline Vec2 add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 sub(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 mul(Vec2 a, double k) { return {float(a.x * k), float(a.y * k)}; }
inline double dot(Vec2 a, Vec2 b) { return double(a.x) * b.x + double(a.y) * b.y; }
inline double cross(Vec2 a, Vec2 b) { return double(a.x) * b.y - double(a.y) * b.x; }
inline double len(Vec2 a) { return std::sqrt(dot(a, a)); }
inline Vec2 norm(Vec2 a) { const double l = len(a); return l > 0 ? mul(a, 1.0 / l) : Vec2{}; }
inline bool approxEq(Vec2 a, Vec2 b) { return std::fabs(a.x - b.x) < 1e-5f && std::fabs(a.y - b.y) < 1e-5f; }
}  // namespace detail

// _direct_terrain_step: the next point of the guided route, or none (finite false) to fall back to plain steps.
// `speed` in metres per second; `facing` the unit's facing (radians, EI axes).
inline bool terrainStep(nav::Grid& g, int unit, Vec2 v, double speed, double dt, bool mayStart, int cls, double radius,
        double facing, TerrainGuide& guide, Vec2& out) {
    using namespace detail;
    const Vec2 pos = g.unit(unit).pos;
    const Vec2 forward = norm(v);
    const double velocity = speed * len(v);
    if (guide.active && (!approxEq(pos, guide.at) || dot(forward, guide.direction) < 0.98
            || std::fabs(velocity - guide.speed) > 1e-6 * std::max(1.0, velocity) || g.revision() != guide.revision || cls != guide.cls))
        guide.clear();
    if (!guide.active) {
        if (!mayStart || velocity <= 0.001) return false;
        nav::PathQuery q;
        q.from = pos;
        q.to = add(pos, forward);
        q.cls = cls;
        q.flat = false;
        q.facing = facing;
        q.moverRadius = radius;
        q.lifted.push_back(unit);
        const nav::PathResult route = g.findPath(q);
        if (route.empty()) return false;
        const double progress = dot(sub(route.path.back(), pos), forward);
        if (progress < 0.25 || progress > 1.5) return false;
        const nav::MotionRecord record = g.motionRecord(pos, route.path, cls);
        nav::Spline spline;
        spline.build(pos, route.path.back(), record.cells.data(), record.cells.size(), record.values.data(), record.values.size(),
            velocity * nav::TickSeconds / nav::CellMetres, 1e8, std::atan2(double(forward.y), double(forward.x)));
        if (!std::isfinite(spline.duration())) return false;
        // Bound the actual curve: cell centres overstate a corner's detour.
        double length = 0;
        Vec2 previous = pos;
        for (int i = 1; i <= 32; ++i) {
            const Vec2 point = spline.sample(spline.duration() * double(i) / 32.0).p;
            length += len(sub(point, previous));
            previous = point;
            const Vec2 offset = sub(point, pos);
            if (dot(offset, forward) < -0.05 || std::fabs(cross(offset, forward)) > 0.75) return false;
        }
        if (length > 2.0) return false;
        guide.active = true;
        guide.motion = spline;
        guide.time = 0;
        guide.direction = forward;
        guide.speed = velocity;
        guide.revision = g.revision();
        guide.cls = cls;
        guide.at = pos;
    }
    const double time = std::min(guide.time + dt / nav::TickSeconds, guide.motion.duration());
    const Vec2 next = guide.motion.sample(time).p;
    if (dot(sub(next, pos), v) < -0.01 * len(v) || g.steeringBlocker(unit, next) >= 0) {
        guide.clear();
        return false;
    }
    guide.time = time;
    guide.at = next;
    if (time >= guide.motion.duration()) guide.clear();
    out = next;
    return true;
}

// _do_direct_move's step: the guided corner first, then the straight step, a slide along the unit in the way, and
// each axis alone (the larger first). `outside` is _outside_village_move (a step that would leave a village's
// circle); null when there is none. Returns the new position (the old one when every step is refused).
template <class Outside>
inline Vec2 gridStep(nav::Grid& g, int unit, Vec2 v, double speed, double dt, int cls, double radius, double facing,
        TerrainGuide& guide, Outside&& outside) {
    using namespace detail;
    const Vec2 pos = g.unit(unit).pos;
    const Vec2 offset = mul(v, speed * dt);
    Vec2 guided;
    const bool hasGuided = terrainStep(g, unit, v, speed, dt, !g.directLine(unit, add(pos, offset), false), cls, radius, facing, guide, guided);
    if (hasGuided && !outside(guided)) return guided;
    std::vector<Vec2> steps{offset};
    const int obstacle = g.steeringBlocker(unit, add(pos, offset));
    if (obstacle >= 0) {
        const Vec2 normal = norm(sub(pos, g.unit(obstacle).pos));
        const Vec2 slide = sub(offset, mul(normal, std::min(0.0, dot(offset, normal))));
        if (std::fabs(slide.x) > 1e-6f || std::fabs(slide.y) > 1e-6f) steps.push_back(slide);
    }
    if (std::fabs(offset.x) > 0.0001f && std::fabs(offset.y) > 0.0001f) {
        const Vec2 x{offset.x, 0}, y{0, offset.y};
        const bool xFirst = std::fabs(offset.x) >= std::fabs(offset.y);
        steps.push_back(xFirst ? x : y);
        steps.push_back(xFirst ? y : x);
    }
    for (const Vec2& step : steps) {
        const Vec2 q = add(pos, mul(step, g.stepFactor(pos, add(pos, step), cls)));
        if (outside(q) || !g.directLine(unit, q, false)) continue;
        if (g.steeringBlocker(unit, q) >= 0) continue;
        return q;
    }
    return pos;
}

}  // namespace ei::direct
