#include "../EIFormats.h"
#include "../EIFormats_stepcost.h"
#include "ei_test.h"

namespace {
// A run of frames at the speed `rate` after a hitch: each frame's real time is the render R plus a world step's cost G
// for every step it plays (the early ones and its own), as UEIGameEngine::Tick plays them. Returns the mean frame
// time of the last `tail` frames.
float settledFrame(float r, float g, float rate, bool guarded, ei::play::StepCostGuard& guard, int frames = 400, int tail = 100) {
    using namespace ei::play;
    float acc = 0.0f, frame = 0.4f, sum = 0.0f;  // the reload's 400 ms hitch first
    for (int i = 0; i < frames; ++i) {
        const auto steps = worldSteps(acc, frame * rate, rate);
        const std::size_t early = steps.size() - 1;
        const std::size_t played = guarded ? guard.allow(early, rate, LogicTick) : early;
        if (guarded) for (std::size_t k = 0; k < played; ++k) guard.measured(g);
        float world = 0.0f;
        for (std::size_t k = 0; k < played; ++k) world += steps[k];
        world += played == early ? steps.back() : steps[played];  // held: the step that completes the next tick
        acc = std::fmod(acc + world, LogicTick);
        frame = r + float(played + 1) * g;
        if (i >= frames - tail) sum += frame;
    }
    return sum / float(tail);
}
}

EI_TEST_CASE(testFrameGenerationEarlyStepsKeepStreamlinesView, "CL-553: with frame generation a hitch at 2x no longer frees DLSS-G every frame") {
    using namespace ei::play;
    const float rate = 55.0f / 27.0f;  // the 2x speed
    // The owner's frames: 23 ms to render with frame generation, a world step 4 ms. A frame that moves the engine's
    // frame counter by more than 5 (early steps + 2) makes Streamline free its DLSS-G view, and the next frame pays
    // ~200 ms to rebuild it (the 2.1.0 log: a release and a rebuild every ~0.4 s after a reload hitch).
    const auto run = [&](std::size_t limit, int& rebuilds) {
        StepCostGuard guard;
        float acc = 0.0f, frame = 5.0f, tail = 0.0f;  // a 5 s reload hitch first
        rebuilds = 0;
        for (int i = 0; i < 400; ++i) {
            const auto steps = worldSteps(acc, frame * rate, rate);
            const std::size_t early = steps.size() - 1;
            const std::size_t played = guard.allow(early, rate, LogicTick, limit);
            for (std::size_t k = 0; k < played; ++k) guard.measured(0.004f);
            float world = 0.0f;
            for (std::size_t k = 0; k < played; ++k) world += steps[k];
            world += played == early ? steps.back() : steps[played];
            acc = std::fmod(acc + world, LogicTick);
            const bool freed = played + 2 > 5;
            rebuilds += freed && i >= 300;
            frame = 0.023f + float(played + 1) * 0.004f + (freed ? 0.2f : 0.0f);
            if (i >= 300) tail += frame;
        }
        return tail / 100.0f;
    };
    int before = 0, after = 0;
    // Before: every frame plays 6-7 early steps, frees the view and rebuilds it (~250 ms, 4 fps), and stays there.
    CHECK(run(static_cast<std::size_t>(-1), before) > 0.2f && before == 100);
    // Now: at most 3 early steps, the view is kept, and the frames return to the render's pace.
    CHECK(run(FrameGenerationEarlySteps, after) < 0.035f && after == 0);
    // The cap itself: the rest is dropped and counted.
    StepCostGuard g;
    CHECK(g.allow(9, rate, LogicTick, FrameGenerationEarlySteps) == 3 && g.droppedTicks == 6);
    CHECK(g.allow(2, rate, LogicTick, FrameGenerationEarlySteps) == 2 && g.droppedTicks == 6);
    CHECK(g.allow(9, rate, LogicTick) == 9);  // no frame generation: worldSteps' own budget
}

EI_TEST_CASE(testStepCostGuardBreaksTheSpiral, "CL-557: early world steps that cost more than they cover are held back after a hitch at 2x") {
    const float rate = 55.0f / 27.0f;  // the 2x speed
    // A world step of 30 ms (more than the 27 ms a tick takes at 2x), 6 ms to render.
    ei::play::StepCostGuard unguarded, guard;
    const float before = settledFrame(0.006f, 0.030f, rate, false, unguarded);
    const float after = settledFrame(0.006f, 0.030f, rate, true, guard);
    // Before: the frames grow to the cap (11 steps, ~336 ms, 3 fps) and stay there.
    CHECK(before > 0.25f);
    // Now: one step a frame (36 ms) with a measuring step now and then.
    CHECK(after < 0.045f);
    CHECK(guard.heldFrames > 50 && guard.droppedTicks >= guard.heldFrames);  // frames of 36 ms hold one or two ticks
    // A world that costs less than it covers keeps every early step and its full speed, hitch or not.
    ei::play::StepCostGuard cheap;
    CHECK(settledFrame(0.006f, 0.010f, rate, true, cheap) < 0.03f && cheap.heldFrames == 0 && cheap.droppedTicks == 0);
    // At normal speed a 30 ms step covers its 55 ms tick: nothing held.
    ei::play::StepCostGuard normal;
    settledFrame(0.006f, 0.030f, 1.0f, true, normal);
    CHECK(normal.heldFrames == 0);
    // The rule itself: held while the cost reaches a step's real time, then one step to measure again.
    ei::play::StepCostGuard g;
    CHECK(g.allow(3, rate, ei::play::LogicTick) == 3);
    g.measured(0.030f);
    CHECK(g.allow(3, rate, ei::play::LogicTick) == 0 && g.holding && g.droppedTicks == 3);
    int held = 1;
    while (g.allow(3, rate, ei::play::LogicTick) == 0) ++held;
    CHECK(held == ei::play::StepCostGuard::RetryFrames - 1);  // then one step, to measure a world that may be cheaper
    g.measured(0.030f);  // still dear: held again
    CHECK(g.allow(3, rate, ei::play::LogicTick) == 0);
    while (g.allow(3, rate, ei::play::LogicTick) == 0) {}
    g.measured(0.005f);
    CHECK(!g.holding && g.allow(3, rate, ei::play::LogicTick) == 3);
    CHECK(g.allow(0, rate, ei::play::LogicTick) == 0);
}

EI_TEST_CASE(testStepCostGuardForgetsALoadHitchSoon, "CL-669: a step measured in a reload's hitch no longer holds a cheap world's early steps for 30 frames") {
    using namespace ei::play;
    const float rate = 55.0f / 27.0f;  // the 2x speed
    // The dev run's frames: 80 ms each (13 fps on a shared GPU), a world step 5 ms, but the last step measured before
    // the load took 45 ms (more than the 27 ms it covers at 2x).
    StepCostGuard guard;
    guard.measured(0.045f);
    float acc = 0.0f, real = 0.0f;
    int frames = 0;
    for (; frames < 100; ++frames) {
        const auto steps = worldSteps(acc, 0.080f * rate, rate);
        const std::size_t early = steps.size() - 1;
        const std::size_t played = guard.allow(early, rate, LogicTick, static_cast<std::size_t>(-1), 0.080f);
        for (std::size_t k = 0; k < played; ++k) guard.measured(0.005f);
        float world = 0.0f;
        for (std::size_t k = 0; k < played; ++k) world += steps[k];
        world += played == early ? steps.back() : steps[played];
        acc = std::fmod(acc + world, LogicTick);
        real += 0.080f;
        if (played > 0 && !guard.holding) break;
    }
    // Before: 30 held frames, 2.4 s of the world at about a third of its speed. Now a quarter of a second.
    CHECK(frames < 30);
    CHECK(real < 0.4f);
    CHECK(!guard.holding && guard.cost < 0.01f);
}
