// Follow-order decision geometry from GameUnit._follow_tick/_follow_step_aside.
// Engine adapters supply predictions from their actual active movement path.
#pragma once
#include "EIFormats.h"

namespace ei::partyfollow {
using Prediction = std::array<Vec2, 100>;
inline float squared(Vec2 a, Vec2 b) {
    const float x = a.x-b.x, y = a.y-b.y;
    return x*x+y*y;
}

// Sample the native active route once, in O(points+ticks), at its current
// ground speed. Repeated points are harmless, corners are respected, and the
// prediction stops at the route end. This is not Godot's spline interpolator.
inline Prediction sampleSegments(Vec2 origin, const Vec2* route, size_t count,
                                 float speed, float tick) {
    Prediction out;
    out.fill(origin);
    if (!route || !count || !(speed > 0) || !std::isfinite(speed) ||
        !(tick > 0) || !std::isfinite(tick)) return out;
    size_t next = 0;
    Vec2 from = origin;
    float travelled = 0;
    for (size_t i = 1; i < out.size(); ++i) {
        const float distance = float(i)*speed*tick;
        while (next < count) {
            const Vec2 to = route[next];
            const float length = std::sqrt(squared(from,to));
            if (!(length > 0)) { from = to; ++next; continue; }
            if (travelled+length >= distance) {
                const float k = (distance-travelled)/length;
                out[i] = {from.x+(to.x-from.x)*k,from.y+(to.y-from.y)*k};
                break;
            }
            travelled += length;
            from = to;
            ++next;
        }
        if (next == count) out[i] = from;
    }
    return out;
}

enum class Kind { Hold, Lead, Aside };
struct Decision {
    Kind kind = Kind::Hold;
    Vec2 goal{}, fallback{};
    float limit = 0, fallbackLimit = 0;
    bool allowFallback = false;
};

// Source arithmetic stays separate from native path admission. In particular
// closeness must keep decreasing through ticks6..99; a later path bend is not
// permission to ignore an earlier turn away. Equality at1.3 does not sidestep.
inline Decision walking(Vec2 self, Vec2 leader, Vec2 goal, float distance3,
                        float minimum, float maximum, const Prediction& p) {
    const float e = squared(self,p[5]);
    if (e >= distance3*distance3 || e >= minimum*minimum) {
        if (squared(p[5],goal) > maximum*maximum)
            return {Kind::Lead,p[5],{},3*distance3+10,0,false};
        return {};
    }
    float previous = e;
    for (size_t i = 6; i < p.size(); ++i) {
        const float d = squared(self,p[i]);
        if (d > previous) return {};
        if (d < 1.3f) {
            const Vec2 dv{p[40].x-leader.x,p[40].y-leader.y};
            const float length2 = dv.x*dv.x+dv.y*dv.y;
            if (!(length2 > 0)) return {};
            const float scale = 1.365f/std::sqrt(length2);
            Vec2 side{-dv.y*scale,dv.x*scale};
            if ((self.x-leader.x)*side.x+(self.y-leader.y)*side.y < 0)
                side = {-side.x,-side.y};
            return {Kind::Aside,{p[40].x+side.x,p[40].y+side.y},p[40],
                    10,20,squared(goal,p[40]) > 0.5f};
        }
        previous = d;
    }
    return {};
}
} // namespace ei::partyfollow
