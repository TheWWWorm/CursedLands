#pragma once
#include <algorithm>
#include <array>
#include <limits>
#include <cmath>
#include <optional>

namespace ei::direct {
// DirectControl.look/step: identical input interpretation before the local or
// network command sink. World direction uses UE's X/Y plane; wire conversion
// belongs to the remote sink. Pointer mode stops steering; the aim wheel only
// stops mouse look. A mode/pointer transition waits for neutral movement.
struct ControlInput {
    float mouseX = 0, mouseY = 0, right = 0, forward = 0;
    int mode = 2, sensitivity = 50;
    bool invertX = false, invertY = false, pointer = false, aimWheel = false;
    bool steerable = true;
};
struct ControlFrame {
    float heading = 0, tilt = 0, x = 0, y = 0;
    bool moving = false;
};
inline ControlFrame interpret(const ControlInput& in, float heading, float tilt, bool& waitNeutral) {
    constexpr float radians = 0.017453292519943295f;
    if (!in.pointer && !in.aimWheel) {
        const float gain = (.0025f / radians) * std::pow(2.f, (std::clamp(in.sensitivity,0,100)-50)/25.f);
        heading += in.mouseX * gain * (in.invertX ? -1.f : 1.f);
        heading = std::remainder(heading,360.f);
        tilt = std::clamp(tilt + in.mouseY * gain * (in.invertY ? -1.f : 1.f),
            in.mode == 3 ? -83.1f : -63.f, in.mode == 3 ? 77.35f : 45.84f);
    }
    float right=in.right, forward=in.forward;
    const float length=std::hypot(right,forward);
    if (length > 1.f) { right/=length; forward/=length; }
    if (length <= .0001f) waitNeutral=false;
    ControlFrame out{heading,tilt};
    if (!waitNeutral && !in.pointer && in.steerable && length > .0001f) {
        const float c=std::cos(heading*radians), s=std::sin(heading*radians);
        out.x=c*forward-s*right; out.y=s*forward+c*right; out.moving=true;
    }
    return out;
}
// DirectControl.attack: each new press is an input even during the held-repeat
// interval. Repeating a held button is throttled; a quick second tap is not.
// Callers supply a monotonic wall clock so game speed cannot change wire rate.
struct AttackRepeat {
    double next = 0;
    bool due(double now, bool held, bool pressed) const {
        return std::isfinite(now) && (pressed || (held && now >= next));
    }
    void fired(double now) { if(std::isfinite(now))next=now+.2; }
    void cancel() { next=0; }
};
// A pressed-and-released attack during recovery remains one trailing input.
// New taps replace its direction/aim; cancellation never touches a committed hit.
struct MeleeInput { float x = 1, y = 0, z = 0; int aim = -1; };
struct TapBuffer {
    MeleeInput input;
    bool pending = false;
    void post(MeleeInput value) { input = value; pending = true; }
    void cancel() { pending = false; }
    bool take(bool ready, MeleeInput& result) {
        if (!pending || !ready) return false;
        result = input; pending = false; return true;
    }
};
// Godot DirectCombat.body_fraction, with UE's X/Y ground plane and Z height.
// Coordinates share any one unit; callers use centimetres for native sweeps.
struct RayPoint { float x, y, z; };
inline float bodyFraction(RayPoint a, RayPoint b, RayPoint foot, float radius, float height) {
    const float inf = std::numeric_limits<float>::infinity();
    const RayPoint d{b.x-a.x,b.y-a.y,b.z-a.z}, o{a.x-foot.x,a.y-foot.y,a.z-foot.z};
    if (!std::isfinite(d.x+d.y+d.z+o.x+o.y+o.z+radius+height) || radius <= 0 || height <= 0) return inf;
    float lo = 0, hi = 1;
    if (std::fabs(d.z) < .00001f) { if (o.z < 0 || o.z > height) return inf; }
    else { const float f0=-o.z/d.z, f1=(height-o.z)/d.z; lo=std::max(lo,std::min(f0,f1)); hi=std::min(hi,std::max(f0,f1)); }
    const float aa=d.x*d.x+d.y*d.y, cc=o.x*o.x+o.y*o.y-radius*radius;
    if (aa < .00001f) { if (cc > 0) return inf; }
    else {
        const float bb=o.x*d.x+o.y*d.y, disc=bb*bb-aa*cc;
        if (disc < 0) return inf;
        lo=std::max(lo,(-bb-std::sqrt(disc))/aa); hi=std::min(hi,(-bb+std::sqrt(disc))/aa);
    }
    return lo <= hi ? lo : inf;
}
inline bool validView(RayPoint offset, RayPoint direction) {
    const float offset2=offset.x*offset.x+offset.y*offset.y+offset.z*offset.z;
    const float length2=direction.x*direction.x+direction.y*direction.y+direction.z*direction.z;
    return std::isfinite(offset2) && offset2<=144.0f && std::isfinite(length2) && length2>=.5f;
}
struct Accuracy {
    int rating = 0;
    float spread = 0;
};
struct Shot {
    float raw = 1;
    std::array<float,7> types{};
    int aim = -1;
    std::optional<Accuracy> accuracy = std::nullopt;  // free-aim weapon at strike commitment
    bool allLocations = false;  // a scripted whole-body hit, fixed at launch
};
// unit.gd _do_direct_move: a direct unit's pos changes by its own steps alone. UE's capsule also settles on
// the ground with no input: 0.1 mm put an idle hero across a half-metre cell edge, and every path planned to
// him with it (direct_bow_orc). A shift is a step with steering input or over a millimetre. Metres.
inline bool steeredShift(float dx, float dy, bool input) {
    return input || dx * dx + dy * dy > 1e-6f;
}
inline bool inPlaceOutOfRange(bool inPlace, float distance, float range) { return inPlace && distance>range; }
// Godot DirectCombat.melee_target, in metres. Geometry is evaluated at impact;
// the camera's distant ray target never becomes a movement order.
inline bool meleeContact(float x, float y, float dx, float dy, float dz,
    float radius, float reach, float sourceFloor, float sourceHeight,
    float targetFloor, float targetHeight) {
    const float distance = std::hypot(x, y), flat = std::hypot(dx, dy);
    if (flat < 0.00001f || distance > reach) return false;
    dx /= flat; dy /= flat;
    if (x * dx + y * dy < 0 || std::fabs(x * dy - y * dx) > radius + distance * .35f) return false;
    const float gap = std::max(sourceFloor - targetFloor - targetHeight, targetFloor - sourceFloor - sourceHeight);
    if (gap > reach) return false;
    const float sweep = std::max(.3f, sourceHeight * .7f);
    const float aimed = sourceFloor + sweep + dz * distance / std::max(flat, .1f);
    return aimed >= targetFloor - sweep && aimed <= targetFloor + targetHeight + sweep;
}
}
