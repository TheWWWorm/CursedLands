#pragma once
// platform/pad_gyro.gd PadGyro: a controller's angular velocity (rad/s) moves
// the pointer while the option is on. The first use calibrates: 1.5 s in which
// readings under 0.15 rad/s count as still; at least half that time still
// makes the bias (their mean) and ends the calibration. Rates under 0.008 rad/s
// are noise. The pointer moves (-yaw, -pitch) x height x 2^((s - 50) / 25) x dt
// (dt at most 0.1 s), whatever the frame rate.
#include <algorithm>
#include <cmath>
#include <map>

namespace ei::gyro {

constexpr float CalibrationSec = 1.5f;
constexpr float StillRate = 0.15f;
constexpr float NoiseRate = 0.008f;

struct Vec3 { float x = 0, y = 0, z = 0; };

struct State {
    bool calibrated = false, calibrating = false, calibrationOk = false;
    float remaining = 0, still = 0;
    Vec3 sum, bias, rate;
    // PadGyro.source and _calibrated: the pad whose sensor is read (-1 none) and each pad's measured bias.
    int source = -1;
    std::map<int, Vec3> biases;
};

// PadGyro.stop: the rate is gone and a running calibration is abandoned with its source (pad_input.gd _owns on a
// takeover, and focus loss). The measured biases stay.
inline void stop(State& s) {
    s.rate = {};
    s.calibrating = false;
    s.source = -1;
}

// PadGyro._select: another pad's sensor stops the old one first; a pad measured before keeps its bias.
inline void select(State& s, int device) {
    if (s.source == device) return;
    if (s.calibrated && s.source >= 0) s.biases[s.source] = s.bias;
    stop(s);
    s.source = device;
    const auto it = s.biases.find(device);
    s.calibrated = it != s.biases.end();
    s.bias = s.calibrated ? it->second : Vec3{};
}

// The motion events' last sample: which pad sent it and when. A pad that stops sending leaves no rate behind
// (PadGyro reads the sensor each frame; an event stream only says what changed).
constexpr double StaleSec = 0.25;
struct Sample { int device = -1; double at = -1; Vec3 raw; };
inline void sample(Sample& s, int device, const Vec3& raw, double now) { s.device = device; s.raw = raw; s.at = now; }
// What the owning pad's sensor reads now: no reading (not finite, as PadGyro's) from another device or from a
// stream that went quiet.
inline Vec3 reading(const Sample& s, int owner, double now) {
    if (owner < 0 || s.device != owner || s.at < 0 || now - s.at > StaleSec) return {NAN, NAN, NAN};
    return s.raw;
}

inline float length(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

// update: raw angular velocity for this frame; `wanted` the option on and a pad in use.
inline void update(State& s, const Vec3& raw, float dt, bool wanted) {
    s.rate = {};
    if (!wanted && !s.calibrating) return;
    if (!s.calibrated && !s.calibrating) {
        s.calibrating = true;
        s.remaining = CalibrationSec;
        s.sum = {};
        s.still = 0;
    }
    if (!std::isfinite(raw.x) || !std::isfinite(raw.y) || !std::isfinite(raw.z)) {
        if (s.calibrating) s.remaining -= dt;  // no reading: the calibration's time still runs out (PadGyro.update)
        return;
    }
    if (s.calibrating) {
        s.remaining -= dt;
        if (length(raw) < StillRate) {
            s.sum.x += raw.x * dt; s.sum.y += raw.y * dt; s.sum.z += raw.z * dt;
            s.still += dt;
        }
        if (s.remaining <= 0) {
            s.calibrationOk = s.still >= CalibrationSec * 0.5f;
            if (s.calibrationOk) {
                s.bias = {s.sum.x / s.still, s.sum.y / s.still, s.sum.z / s.still};
                s.calibrated = true;
            }
            s.calibrating = false;
        }
        return;
    }
    if (!wanted) return;
    s.rate = {raw.x - s.bias.x, raw.y - s.bias.y, raw.z - s.bias.z};
    if (std::sqrt(s.rate.x * s.rate.x + s.rate.y * s.rate.y) < NoiseRate) s.rate = {};
}

// PadGyro.calibrate (_begin): the Gamepad page's "Calibrate gyro" measures the bias again. update() carries a started
// calibration to its end with the option off too.
inline void calibrate(State& s) {
    s.calibrated = false;
    s.calibrating = true;
    s.calibrationOk = false;
    s.remaining = CalibrationSec;
    s.sum = {};
    s.still = 0;
    s.rate = {};
}

struct Delta { float x = 0, y = 0; };
inline Delta delta(const State& s, float dt, float height, float sensitivity) {
    if (dt <= 0) return {};
    const float gain = height * std::pow(2.0f, (sensitivity - 50.0f) / 25.0f) * std::min(dt, 0.1f);
    return {-s.rate.y * gain, -s.rate.x * gain};
}

} // namespace ei::gyro
