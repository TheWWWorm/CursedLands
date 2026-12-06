#pragma once
// CL-557: what a slow frame's early world steps cost. ei::play::worldSteps splits a frame holding two or more 55 ms
// ticks into whole world steps, each a full world tick (UEIGameEngine::RunEarlySteps). When a world tick costs more
// real time than the world time it plays (a tick's 55 ms / the game speed: 27 ms at 2x), every early step makes the
// next frame longer than the time it caught up, so the next frame holds more ticks, and the frames grow until the
// cap: after a reload hitch at 2x, 30 -> 11 fps until the speed was switched off and on (owner, Q-109). This guard
// plays no early steps while they cost more than they cover: the frame plays only the step that completes its next
// tick and drops the rest of its time, so the game slows (as worldSteps' cap does) instead of spiralling. After
// RetryFrames held frames it plays one early step again to measure what a step costs now. No engine.
#include <algorithm>
#include <cstddef>

namespace ei::play {

struct StepCostGuard {
    float cost = 0.0f;     // the measured real seconds of one world step (a running mean); 0 before any
    bool holding = false;  // early steps are held back (they cost more than they cover)
    int heldFrames = 0;    // frames played without their early steps
    long long droppedTicks = 0;  // world ticks dropped by them
    int sinceMeasured = 0;       // frames held since a step was last measured
    static constexpr int RetryFrames = 30;  // then one step is played again (about a second), so a cheaper world returns

    // The early steps (of `early` worldSteps offered) the frame plays at the speed `rate`.
    std::size_t allow(std::size_t early, float rate, float tick) {
        if (early == 0) return 0;
        const float covers = tick / std::max(rate, 1e-3f);  // the real time one step plays
        if (cost >= covers && ++sinceMeasured < RetryFrames) {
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
    }
};

} // namespace ei::play
