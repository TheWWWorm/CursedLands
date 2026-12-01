#include "../EIFormats.h"
#include "ei_test.h"

namespace {
// Plays the frames through the sim clock's own rule (UEIHostilitySubsystem::SimTickStart): each step adds its time
// and completes a tick at every LogicTick. Returns the ticks each world step completed.
std::vector<int> stepTicks(float& acc, const std::vector<float>& steps) {
    std::vector<int> out;
    for (float s : steps) {
        int n = 0;
        for (acc += s; acc >= ei::play::LogicTick; acc -= ei::play::LogicTick) ++n;
        out.push_back(n);
    }
    return out;
}
}

EI_TEST_CASE(testWorldSteps, "world steps: a slow frame is played as whole 55 ms ticks, capped as world.gd") {
    using namespace ei::play;
    // AUD-f89ab3a: one tick a frame needs no split (60 fps, 30 fps).
    CHECK(worldSteps(0.0f, 1.0f / 60.0f, 1.0f).size() == 1);
    CHECK(worldSteps(0.03f, 1.0f / 30.0f, 1.0f).size() == 1);
    // 9 fps (0.111 s): two ticks, each its own world step (before: both inside one frame's systems).
    for (float acc : {0.0f, 0.01f, 0.03f, 0.054f}) {
        float clock = acc;
        const auto steps = worldSteps(acc, 1.0f / 9.0f, 1.0f);
        const auto ticks = stepTicks(clock, steps);
        int total = 0;
        for (int t : ticks) { CHECK(t <= 1); total += t; }
        CHECK(total == int((acc + 1.0f / 9.0f) / LogicTick));
        CHECK(int(steps.size()) == total || int(steps.size()) == total + 1);
        float sum = 0.0f; for (float s : steps) sum += s;
        CHECK(std::abs(sum - 1.0f / 9.0f) < 1e-5f);  // nothing lost below the cap
    }
    // Fast speed (rate 55/27): a 15 fps frame holds two ticks of world time, one a step.
    {
        float clock = 0.0f;
        const float rate = 55.0f / 27.0f;
        const auto ticks = stepTicks(clock, worldSteps(0.0f, rate / 15.0f, rate));
        CHECK(ticks.size() == 2 && ticks[0] == 1 && ticks[1] == 1);
    }
    // The cap: at most ceil(5 x rate) ticks a frame; a 1 s hitch at normal speed plays 5 and drops the rest.
    {
        float clock = 0.0f;
        const auto steps = worldSteps(0.0f, 1.0f, 1.0f);
        const auto ticks = stepTicks(clock, steps);
        int total = 0; for (int t : ticks) { CHECK(t <= 1); total += t; }
        CHECK(total == 5);
        float sum = 0.0f; for (float s : steps) sum += s;
        CHECK(sum <= 5.0f * LogicTick + 2e-4f);
    }
    // Nothing to play: a paused or zero frame, and bad input, stay a single harmless step.
    CHECK(worldSteps(0.0f, 0.0f, 1.0f).size() == 1 && worldSteps(0.0f, 0.0f, 1.0f)[0] == 0.0f);
    CHECK(worldSteps(0.0f, -1.0f, 1.0f)[0] == 0.0f);
    CHECK(worldSteps(0.0f, NAN, 1.0f)[0] == 0.0f);
}
