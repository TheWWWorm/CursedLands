#include "../EIFormats_coop_timeline.h"
#include "ei_test.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {
// A walk east at 400 cm/s, posed by the host every `period` and drawn by the
// guest at 60 frames a second. `late(i)` is pose i's extra network delay.
struct Walk {
    std::vector<double> steps;  // cm a frame over the steady part
    double maxHold = 0;         // longest run of frames without movement, seconds
    double lag = 0;             // the drawn hero's distance behind the host's, cm, at the end
};
template<class Late>
Walk walk(double period, Late late, double seconds = 6) {
    ei::coop::PoseTimeline line;
    struct Packet { double arrive; ei::coop::TimedPose pose; };
    std::vector<Packet> wire;
    for (int i = 0; i * period <= seconds; ++i) {
        const double host = 100 + i * period;  // the host's own clock: any origin
        ei::coop::TimedPose p; p.host = host; p.x = 400 * i * period; p.id = uint64_t(i + 1);
        wire.push_back({i * period + .045 + late(i), p});
    }
    std::stable_sort(wire.begin(), wire.end(), [](const Packet& a, const Packet& b) { return a.arrive < b.arrive; });
    Walk out; size_t next = 0; double last = 0, hold = 0;
    for (int frame = 0; frame * (1. / 60) <= seconds; ++frame) {
        const double now = frame / 60.;
        while (next < wire.size() && wire[next].arrive <= now) line.push(now, wire[next++].pose);
        if (line.empty()) continue;
        const double x = line.sample(now).x;
        if (now > 1.5 && now < seconds - .5) {
            out.steps.push_back(x - last);
            hold = x - last < .5 ? hold + 1. / 60 : 0;
            out.maxHold = std::max(out.maxHold, hold);
        }
        last = x;
        out.lag = 400 * now - x;
    }
    return out;
}
double spread(const std::vector<double>& v) {
    double mean = 0, sq = 0;
    for (double s : v) mean += s;
    mean /= double(v.size());
    for (double s : v) sq += (s - mean) * (s - mean);
    return std::sqrt(sq / double(v.size())) / mean;
}
}

EI_TEST_CASE(coopTimelineSteady, "Coop timeline draws an evenly posed walk at an even speed") {
    const Walk w = walk(.1, [](int) { return 0.; });
    CHECK(!w.steps.empty());
    CHECK(spread(w.steps) < .02);
    CHECK(w.maxHold == 0);
    CHECK(w.lag < 400 * (.045 + .1 + .1));  // the trip, one pose gap and the margin
}

// The playback before CL-18 (AEICoopReplica::ApplySnapshot): each arrival lerps
// from where the unit is drawn to the newest pose over the smoothed arrival gap.
static double chaseHold(double period, double (*late)(int)) {
    std::vector<std::pair<double, double>> wire;  // arrival, x
    for (int i = 0; i * period <= 6; ++i) wire.push_back({i * period + .045 + late(i), 400 * i * period});
    std::stable_sort(wire.begin(), wire.end());
    double x = 0, from = 0, to = 0, age = 0, interval = .1, lastArrive = -1, hold = 0, worst = 0;
    size_t next = 0;
    for (int frame = 0; frame <= 360; ++frame) {
        const double now = frame / 60.;
        while (next < wire.size() && wire[next].first <= now) {
            if (lastArrive >= 0) interval = std::clamp(interval + (now - lastArrive - interval) * .25, .05, .4);
            lastArrive = now; from = x; to = wire[next++].second; age = 0;
        }
        age += 1. / 60;
        const double drawn = from + (to - from) * std::min(age / interval, 1.);
        if (now > 1.5 && now < 5.5) { hold = drawn - x < .5 ? hold + 1. / 60 : 0; worst = std::max(worst, hold); }
        x = drawn;
    }
    return worst;
}
static double jitterLate(int i) { return (i * 37 % 41) / 1000. + (i % 7 == 3 ? .12 : 0.); }

EI_TEST_CASE(coopTimelineJitter, "Coop timeline keeps a walk even through late and bunched packets") {
    // Lateness 0..40 ms on every pose, and every seventh pose 120 ms late, so it
    // arrives after the next one. The old chase-to-newest playback stops dead.
    CHECK(chaseHold(.1, jitterLate) > 1.5 / 60);
    const Walk w = walk(.1, jitterLate);
    CHECK(spread(w.steps) < .12);
    CHECK(w.maxHold == 0);
    for (double s : w.steps) CHECK(s > 400. / 60 * .5 && s < 400. / 60 * 1.5);
    CHECK(w.lag < 400 * .45);
}

EI_TEST_CASE(coopTimelineSparse, "Coop timeline walks evenly between a busy zone's sparse poses") {
    // A zone of 200 units: the sweep reaches each unit every quarter second.
    const Walk w = walk(.25, [](int i) { return (i % 3) * .015; });
    CHECK(spread(w.steps) < .1);
    CHECK(w.maxHold == 0);
}

EI_TEST_CASE(coopTimelineOrder, "Coop timeline refuses stale poses and never draws backwards") {
    ei::coop::PoseTimeline line;
    ei::coop::TimedPose p; p.host = 10; p.x = 0;
    line.reset(0, p);
    p.host = 10.1; p.x = 40; CHECK(line.push(.1, p));
    p.host = 10.05; p.x = 999; CHECK(!line.push(.12, p));
    p.host = 10.1; CHECK(!line.push(.13, p));
    double last = -1;
    for (int f = 0; f < 60; ++f) { const double x = line.sample(.1 + f / 60.).x; CHECK(x >= last); CHECK(x <= 40); last = x; }
    CHECK(near(float(last), 40.f));  // holds the newest pose once it is reached
}

EI_TEST_CASE(coopTimelineYaw, "Coop timeline turns the short way across north") {
    ei::coop::PoseTimeline line;
    ei::coop::TimedPose p; p.host = 0; p.yaw = 170;
    line.reset(0, p);
    p.host = .1; p.yaw = -170; line.push(.1, p);
    p.host = .2; p.yaw = -170; line.push(.2, p);
    bool between = false;
    for (int f = 0; f < 60; ++f) {
        float yaw = std::fmod(line.sample(f / 60.).yaw + 360.f, 360.f);  // -170 is 190
        CHECK(yaw >= 169.9f && yaw <= 190.1f);
        between |= yaw > 175.f && yaw < 185.f;
    }
    CHECK(between);
}

EI_TEST_CASE(coopTimelineReset, "Coop timeline reset places the unit at once and forgets the old path") {
    ei::coop::PoseTimeline line;
    ei::coop::TimedPose p; p.host = 5; p.x = 0;
    line.reset(0, p);
    p.host = 5.1; p.x = 50; line.push(.1, p);
    p.host = 9; p.x = 5000; line.reset(.2, p);
    CHECK(line.size() == 1);
    CHECK(near(float(line.sample(.2).x), 5000.f));
    CHECK(line.reached().host == 9);
}

EI_TEST_CASE(coopTimelineDelayBounds, "Coop timeline delay stays within its bounds after a stall") {
    ei::coop::PoseTimeline line;
    ei::coop::TimedPose p; p.host = 0;
    line.reset(0, p);
    for (int i = 1; i < 10; ++i) { p.host = i * .1; line.push(i * .1, p); }
    CHECK(line.delay() >= ei::coop::PoseTimeline::MinDelay && line.delay() < .2);
    // A two-second stall, then its poses all at once.
    for (int i = 10; i < 30; ++i) { p.host = i * .1; line.push(3.0, p); }
    CHECK(line.delay() <= ei::coop::PoseTimeline::MaxDelay);
    line.sample(3.0);
    // Steady again: the delay settles back within a few seconds.
    for (int i = 30; i < 130; ++i) { p.host = i * .1; line.push(3.0 + (i - 29) * .1, p); line.sample(3.0 + (i - 29) * .1); }
    CHECK(line.delay() < .2);
}

// A one-second guest frame (a screenshot at 2560x1440, a load hitch) in a steady walk:
// the poses sent meanwhile all arrive in the frame after it. `forgive` passes the
// lateness that frame explains; without it the delay rose to its cap and took the
// next seconds to settle, the playback speeding up all that while (2026-11-15).
struct StallWalk { double delay = 0, speedSpread = 0; };
static StallWalk guestStall(bool forgive) {
    ei::coop::PoseTimeline line;
    std::vector<double> steps;
    double last = 0, prev = -1, delay = 0;
    int sent = 0;
    for (int frame = 0; frame <= 6 * 60; ++frame) {
        const double now = frame / 60.;
        if (now > 2 && now < 3) continue;  // the long frame: nothing received or drawn
        for (; (sent + 1) / 30. + .045 <= now; ++sent) {
            ei::coop::TimedPose p; p.host = 50 + (sent + 1) / 30.; p.x = 400 * (sent + 1) / 30.; p.id = uint64_t(sent + 1);
            const double frameLength = prev < 0 ? 0 : now - prev;
            line.push(now, p, forgive ? ei::coop::PoseTimeline::localLateness(frameLength) : 0);
        }
        prev = now;
        if (line.empty()) continue;
        const double x = line.sample(now).x;
        if (now > 3.5 && now < 4.5) { steps.push_back(x - last); delay = line.delay(); }
        last = x;
    }
    return {delay, spread(steps)};
}

EI_TEST_CASE(coopTimelineGuestStall, "Coop timeline keeps its delay through the guest's own long frame") {
    const StallWalk before = guestStall(false), after = guestStall(true);
    CHECK(before.delay > .2);         // the old estimate, a second and more on
    CHECK(before.speedSpread > 3 * after.speedSpread);  // and the playback hurrying after it
    CHECK(after.delay < .12);
    CHECK(after.speedSpread < .01);
}

EI_TEST_CASE(coopTimelineDilation, "Coop playback real clock is unchanged at normal double and slow simulation speed") {
    for(const double dilation:{.5,1.,55./27.,4.}) {
        double now=0,old=0;
        for(int frame=0;frame<600;++frame) {
            now+=ei::coop::presentationFrame(dilation/60.,dilation,1./60.);
            old+=std::max(dilation/60.,1./60.);
        }
        CHECK(std::abs(now-10.)<.00001);
        if(dilation>1.)CHECK(old-now>10.);
    }
    CHECK(ei::coop::presentationFrame(.2,2.,1.)==1.); // a clamped long guest frame
    CHECK(ei::coop::presentationFrame(0,2.,.1)==.1); // presentation during shared pause
}

EI_TEST_CASE(coopTimelineJoinGap, "An isolated join gap does not delay a later 2x walk on a steady connection") {
    ei::coop::PoseTimeline line;
    ei::coop::TimedPose pose;
    line.reset(0, pose);
    // A long gap during join, then 30 Hz hero poses for two seconds.
    for (int i = 0; i <= 60; ++i) {
        pose.host = .55 + i / 30.;
        pose.x = 800 * std::max(0., pose.host - 1.5);
        line.push(pose.host + .025, pose);
        line.sample(pose.host + .025);
    }
    CHECK(line.delay() < .10);
    CHECK(pose.x - line.sample(pose.host + .025).x < 800 * .12);
}
