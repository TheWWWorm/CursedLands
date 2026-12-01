#pragma once
#include "EIFormats.h"
#include <algorithm>
#include <cmath>

// DirectPose (direct_pose.gd): one independent lower-body clock beneath the
// authored upper pose. All rotations stay in EI space until the engine adapter.
namespace ei::directpose {
constexpr float Pi = 3.14159265358979323846f;
inline float toward(float a, float b, float step) {
    return a < b ? std::min(a + step, b) : std::max(a - step, b);
}
inline float wrap(float a) {
    a = std::fmod(a + Pi, 2 * Pi);
    return (a < 0 ? a + 2 * Pi : a) - Pi;
}
inline float positiveMod(float a, float length) {
    const float value = std::fmod(a, length);
    return value < 0 ? value + length : value;
}
inline float steeringFactor(bool allowed, bool locked, bool combat) {
    return !allowed || (locked && !combat) ? 0.0f : locked && combat ? 0.65f : 1.0f;
}
// A tick ran when the motor used the run gait (requested, allowed) and the unit moved: the original tests its
// running state, Godot the previous tick's "run" action. Not a speed threshold: a slowed ordered run (turn holds,
// water, slopes) still runs (Port audit AUD-aebd986: the walk/run midpoint let it skip the drain).
inline bool runningMotion(bool runGait, float speed) {
    return runGait && speed>.1f;
}
inline Quat normalized(Quat q) {
    const float length=std::sqrt(q.w*q.w+q.x*q.x+q.y*q.y+q.z*q.z);
    return length>0 ? Quat{q.w/length,q.x/length,q.y/length,q.z/length} : Quat{};
}

struct State {
    float phase = 0, weight = 0, legYaw = 0, playbackDirection = 1, strideWeight = 0;
    bool reverse = false;

    void changeLength(float previous, float next) {
        phase = previous > 0.0f ? phase / std::max(previous, .01f) * next : 0.0f;
    }
    void step(bool eligible, bool moving, float relativeAngle, float rate, float length, float dt) {
        if (!eligible) { weight = strideWeight = 0; return; }
        dt = std::clamp(dt, 0.0f, .25f);
        weight = toward(weight, moving ? 1.0f : 0.0f, dt * 6);
        if (weight <= 0 || length <= 0) { strideWeight = 0; return; }
        float angle = moving ? wrap(relativeAngle) : legYaw;
        if (moving) {
            if (reverse && std::abs(angle) < 80 * Pi / 180) reverse = false;
            else if (!reverse && std::abs(angle) > 100 * Pi / 180) reverse = true;
            if (reverse) angle = wrap(angle - Pi);
        }
        const float wanted = std::clamp(angle, -1.35f, 1.35f);
        legYaw = wrap(legYaw + wrap(wanted - legYaw) * (1 - std::exp(-dt * 10)));
        playbackDirection = toward(playbackDirection, reverse ? -1.0f : 1.0f, dt * 8);
        phase = positiveMod(phase + dt * rate * playbackDirection, std::max(length, .01f));
    }
    void stride(bool synchronized, bool changed, float dt) {
        if (changed) strideWeight = 0;
        strideWeight = toward(strideWeight, synchronized ? 1.0f : 0.0f, std::clamp(dt,0.0f,.25f) * 6);
    }
};

// Upper is the bd subtree; every other part belongs to the lower track. Use
// parent-first arrays from FigRig, so attached weapons follow their mixed hand
// and torso orientation remains authored despite a rotating hip.
inline void compose(const std::vector<int>& parent, const std::vector<Vec3>& bone,
                    const std::vector<bool>& upper, const State& state,
                    const std::vector<Vec3>& lowerPos, const std::vector<Quat>& lowerRot,
                    std::vector<Vec3>& pos, std::vector<Quat>& rot,
                    const std::vector<Quat>* strideRot = nullptr) {
    const size_t n = parent.size();
    if (!n || bone.size()!=n || upper.size()!=n || lowerPos.size()!=n || lowerRot.size()!=n || pos.size()!=n || rot.size()!=n)
        return;
    for (size_t i=0; i<n; ++i) if (parent[i]>=int(i)) return;
    const Quat twist {std::cos(state.legYaw * .5f), 0, 0, std::sin(state.legYaw * .5f)};
    const Quat hip {std::cos(state.legYaw * .25f), 0, 0, std::sin(state.legYaw * .25f)};
    for (size_t i = 0; i < n; ++i) {
        rot[i]=normalized(rot[i]);
        if (upper[i]) {
            if (strideRot && strideRot->size()==n)
                rot[i] = anim::slerp(rot[i], (*strideRot)[i], state.weight * state.strideWeight);
        } else {
            rot[i] = anim::slerp(rot[i], anim::mul(parent[i]<0 ? hip : twist, lowerRot[i]), state.weight);
        }
        if (parent[i] < 0) {
            pos[i] = {pos[i].x+(lowerPos[i].x-pos[i].x)*state.weight,
                      pos[i].y+(lowerPos[i].y-pos[i].y)*state.weight,
                      pos[i].z+(lowerPos[i].z-pos[i].z)*state.weight};
        } else {
            const size_t p = size_t(parent[i]);
            const Vec3 offset = rotate(rot[p],bone[i]);
            pos[i] = {pos[p].x+offset.x,pos[p].y+offset.y,pos[p].z+offset.z};
        }
    }
}
} // namespace ei::directpose
