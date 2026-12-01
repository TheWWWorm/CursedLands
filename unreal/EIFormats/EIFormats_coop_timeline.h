#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ei::coop {
// WorldSettings replicates simulation dilation; snapshot timestamps do not.
// Undo dilation before advancing presentation, retaining real elapsed hitch time.
inline double presentationFrame(double simulationDelta,double dilation,double elapsed) {
    return std::max(std::max(0.,simulationDelta)/std::max(.0001,dilation),std::max(0.,elapsed));
}
// A co-op guest's playback of one unit's host poses (CL-18). Each pose carries
// the host's clock at capture. The guest draws the unit a little behind the
// newest pose, between the two poses either side of its render clock, so late
// or bunched packets no longer stop and restart the walk: the render clock runs
// at the guest's own pace and only drifts (at most Trim of real time) to keep
// its distance from the newest pose. The distance covers the longest recent
// gap between poses plus the recent lateness of packets, both decaying back
// over a few seconds once the path is steady again.
struct TimedPose {
    double host = 0;          // the host's clock at capture, seconds
    double x = 0, y = 0, z = 0;
    float yaw = 0;            // degrees
    uint64_t id = 0;          // the caller's serial for the pose
};

class PoseTimeline {
public:
    static constexpr size_t Capacity = 32;
    static constexpr double MinDelay = .05, MaxDelay = .45, Margin = .012;
    static constexpr double Settle = 4.0;    // seconds for a peak gap or lateness to decay to 1/e
    static constexpr double Drift = .02;     // s/s: how fast the fastest path's estimate gives way
    static constexpr double Trim = .15;      // the render clock's most speed change, a fraction of real time
    static constexpr double Snap = .35;      // a render clock this far behind its target jumps to it

    static constexpr double MaxLate = .25;   // lateness beyond this is a stall, not jitter
    static constexpr double FirstGap = .1;   // SnapshotPump's period, until gaps are seen
    static constexpr double LongFrame = .1;  // a receiver frame longer than this held its poses back

    // The lateness a receiver frame `since` seconds long gave the poses it received. An
    // ordinary frame's wait stays in the jitter, as later frames wait the same way; a
    // one-off long frame held them back for all of it, and does not come back.
    static double localLateness(double since) { return since > LongFrame ? since : 0.; }

    // A teleport, a reappearance, a new body: the unit stands at this pose now.
    // A line already running keeps what it learnt of the path, and its render
    // clock resumes that far behind; the unit holds the pose until it is due.
    void reset(double now, const TimedPose& pose) {
        const bool known = started_ && std::isfinite(pose.host) && pose.host > poses_.back().host;
        poses_.assign(1, pose);
        if (known) {
            base_ = std::min(base_ + std::max(0., now - lastPush_) * Drift, now - pose.host);
            render_ = std::min(pose.host, now - base_ - delay());
        } else {
            base_ = now - pose.host; jitter_ = 0; gap_ = FirstGap;
            render_ = pose.host;
        }
        lastPush_ = lastSample_ = now; started_ = true;
    }
    bool empty() const { return !started_; }
    // False for a pose no newer than the newest already held (late or repeated).
    // `localLate`: how late the receiver's own long frame (a screenshot, a load hitch)
    // made this pose. That lateness is not the path's, so the jitter leaves it out.
    bool push(double now, const TimedPose& pose, double localLate = 0) {
        if (!started_) { reset(now, pose); return true; }
        if (!std::isfinite(pose.host) || !std::isfinite(now) || pose.host <= poses_.back().host) return false;
        const double since = std::max(0., now - lastPush_), fade = std::exp(-since / Settle);
        const double offset = now - pose.host;
        base_ = std::min(base_ + since * Drift, offset);
        const double late = std::max(0., offset - base_ - std::max(0., localLate));
        jitter_ = std::max(std::min(late, MaxLate), jitter_ * fade);
        // Recover quickly from a join or host hitch once frequent poses resume.
        // Keep the slower jitter decay for ordinary gaps of one or two packets.
        const double spacing = std::min(pose.host - poses_.back().host, MaxDelay);
        const double recovery = std::max(2.5 * spacing, gap_ * std::exp(-since / .6));
        gap_ = std::max(spacing, std::min(gap_ * fade, recovery));
        lastPush_ = now;
        if (poses_.size() == Capacity) poses_.erase(poses_.begin());
        poses_.push_back(pose);
        return true;
    }
    double delay() const { return std::clamp(gap_ + jitter_ + Margin, MinDelay, MaxDelay); }
    double render() const { return render_; }
    // The pose to draw at `now`. The render clock never runs backwards.
    TimedPose sample(double now) {
        if (!started_) return {};
        const double dt = std::max(0., now - lastSample_);
        lastSample_ = now;
        const double target = now - base_ - delay();
        render_ += dt;
        const double error = target - render_;
        if (error > Snap) render_ = target;
        else render_ += std::clamp(error * 2. * dt, -Trim * dt, Trim * dt);
        // Keep the pose at or before the render clock and everything after it.
        size_t before = 0;
        while (before + 1 < poses_.size() && poses_[before + 1].host <= render_) ++before;
        if (before) poses_.erase(poses_.begin(), poses_.begin() + std::ptrdiff_t(before));
        const TimedPose& a = poses_.front();
        if (poses_.size() == 1 || render_ <= a.host) return a;  // nothing newer yet: hold
        const TimedPose& b = poses_[1];
        const double t = std::clamp((render_ - a.host) / (b.host - a.host), 0., 1.);
        TimedPose out = a;
        out.x = a.x + (b.x - a.x) * t; out.y = a.y + (b.y - a.y) * t; out.z = a.z + (b.z - a.z) * t;
        float turn = std::fmod(b.yaw - a.yaw, 360.f);
        if (turn > 180.f) turn -= 360.f; else if (turn < -180.f) turn += 360.f;
        out.yaw = a.yaw + turn * float(t);
        out.host = render_;
        return out;
    }
    // The newest pose the render clock has reached, for what changes at a pose
    // (its clip): poses_ front after a sample.
    const TimedPose& reached() const { return poses_.front(); }
    size_t size() const { return poses_.size(); }

private:
    std::vector<TimedPose> poses_;
    double base_ = 0, jitter_ = 0, gap_ = 0;
    double lastPush_ = 0, lastSample_ = 0, render_ = 0;
    bool started_ = false;
};
} // namespace ei::coop
