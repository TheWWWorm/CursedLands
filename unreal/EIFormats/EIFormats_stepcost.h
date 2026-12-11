#pragma once
// CL-557: what a slow frame's early world steps cost. ei::play::worldSteps splits a frame holding two or more 55 ms
// ticks into whole world steps, each a full world tick (UEIGameEngine::RunEarlySteps). When a world tick costs more
// real time than the world time it plays (a tick's 55 ms / the game speed: 27 ms at 2x), every early step makes the
// next frame longer than the time it caught up, so the next frame holds more ticks, and the frames grow until the
// cap: after a reload hitch at 2x, 30 -> 11 fps until the speed was switched off and on (owner, Q-109). This guard
// plays no early steps while they cost more than they cover: the frame plays only the step that completes its next
// tick and drops the rest of its time, so the game slows (as worldSteps' cap does) instead of spiralling. After
// RetryFrames held frames, or RetrySeconds of held real time, it plays one early step again to measure what a step
// costs now. No engine.
#include <algorithm>
#include <cstddef>

namespace ei::play {

// CL-553: while DLSS frame generation runs, a frame plays at most this many early steps. Each early step advances the
// engine's frame counter (UEIGameEngine::RunEarlySteps), and the frame's own tick and the engine loop advance it once
// more each, so a frame moves it by early + 2. Streamline frees a view's DLSS-G when the counter has passed the frame
// that last set its constants by more than 5 (StreamlineViewExtension: 3 back buffers + 2 frames of slack). Recreating
// it takes about 200 ms, and at 2x such a frame holds 7 ticks, so after a reload or Alt+Tab hitch every frame freed and
// rebuilt it again: 30 -> 10 fps until the speed was switched off and on (owner, CL-553; 1x frames held too few ticks).
// 3 early steps move the counter by 5. The rest of a longer frame is dropped, as the guard's held steps.
constexpr std::size_t FrameGenerationEarlySteps = 3;

struct StepCostGuard {
    float cost = 0.0f;     // the measured real seconds of one world step (a running mean); 0 before any
    bool holding = false;  // early steps are held back (they cost more than they cover)
    int heldFrames = 0;    // frames played without their early steps
    long long droppedTicks = 0;  // world ticks dropped by them
    int sinceMeasured = 0;       // frames held since a step was last measured
    float heldSeconds = 0.0f;    // the real time those frames took
    static constexpr int RetryFrames = 30;  // then one step is played again (about a second), so a cheaper world returns
    // CL-669: or after this much held real time. A cost measured in a reload's hitch (45 ms) held a cheap world's early
    // steps for 30 frames: 2.3 s at 13 fps, the fast clock at 0.7x real time after the load.
    static constexpr float RetrySeconds = 0.25f;

    // The early steps (of `early` worldSteps offered) the frame plays at the speed `rate`, at most `limit`
    // (FrameGenerationEarlySteps while frame generation runs). `frameSeconds`: the frame's real time (0: unknown).
    std::size_t allow(std::size_t early, float rate, float tick, std::size_t limit = static_cast<std::size_t>(-1),
                      float frameSeconds = 0.0f) {
        const std::size_t played = allowAll(early, rate, tick, frameSeconds);
        if (played <= limit) return played;
        droppedTicks += static_cast<long long>(played - limit);
        return limit;
    }
    std::size_t allowAll(std::size_t early, float rate, float tick, float frameSeconds = 0.0f) {
        if (early == 0) return 0;
        const float covers = tick / std::max(rate, 1e-3f);  // the real time one step plays
        if (cost >= covers && ++sinceMeasured < RetryFrames && (heldSeconds += std::max(frameSeconds, 0.0f)) < RetrySeconds) {
            holding = true;
            ++heldFrames;
            droppedTicks += static_cast<long long>(early);
            return 0;
        }
        if (!holding && cost < covers) return early;
        holding = true;
        droppedTicks += static_cast<long long>(early - 1);  // back from holding: one step, to measure it
        return 1;
    }
    // A played early step took `seconds` of real time.
    void measured(float seconds) {
        if (!(seconds >= 0.0f)) return;
        if (holding || cost <= 0.0f) cost = seconds;
        else cost = 0.75f * cost + 0.25f * seconds;
        holding = false;
        sinceMeasured = 0;
        heldSeconds = 0.0f;
    }
};

} // namespace ei::play
