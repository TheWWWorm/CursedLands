#include "../EIFormats_dlssg.h"
#include "../EIFormats_options.h"
#include "ei_test.h"
#include <string>

EI_TEST_CASE(testDlssGenerationWindow, "CL-717: generated presents must resume after every resize") {
    ei::dlssg::PresentWindow w;
    CHECK(!w.observe(7, 0, true));
    CHECK(!w.observe(7, .125, true));
    CHECK(!w.observe(7, .25, true));
    CHECK(!w.observe(8, 1, true));
    CHECK(!w.observe(9, 1.125, true));
    CHECK(w.observe(10, 1.25, true));
    w = {}; // final resize, only the previous window had presents
    for (unsigned i = 0; i < 60; ++i) CHECK(!w.observe(i, i / 60., i == 0));
    CHECK(!w.observe(60, 1, true));
    CHECK(!w.observe(61, 1.125, true));
    CHECK(w.observe(62, 1.25, true));
}

EI_TEST_CASE(testDlssFrameGenerationRules, "rtx_frame_generation: RtxGraphics.reason_for order and its Off/On row") {
    using namespace ei::dlssg;
    Facts f;
    CHECK(block(f, 2) == Block::Unavailable);  // a build without Streamline (stock engine)
    f.engine = true;
    CHECK(block(f, 2) == Block::NeedSr);
    f.sr = true;
    CHECK(block(f, 2) == Block::NeedFg);       // an RTX 30 card: DLSS runs, DLSS-G does not
    f.fg = true;
    CHECK(block(f, 2) == Block::NeedFg);       // DLSS-G without Reflex
    f.reflex = true;
    CHECK(block(f, 0) == Block::EnableSr);
    CHECK(block(f, 1) == Block::None);
    f.runtimeError = true;  // a supported card that stopped producing frames
    CHECK(block(f, 1) == Block::FailedFg);
    CHECK(text(Block::None) == nullptr);
    CHECK(std::string(text(Block::NeedFg)) == "Frame generation is unavailable. Check GPU compatibility, the driver and Windows GPU scheduling.");
    const auto* row = ei::options::find("rtx_frame_generation");
    CHECK(row && row->group == ei::options::HiddenGroup && ei::options::merged::key("rtx_frame_generation") && row->max == 2 && row->def == 0);
    CHECK(ei::options::applied("rtx_frame_generation") && ei::options::live("rtx_frame_generation"));
    CHECK((ei::options::choices("rtx_frame_generation") == std::vector<std::string>{"Off", "On"}));
}

EI_TEST_CASE(testDlssFrameGenerationWatchdog, "DLSS-G watchdog: a hitch or a silent Streamline pause is not a session failure (UPS-72d1cea)") {
    using namespace ei::dlssg;
    Watch w;
    start(w, 0.0);
    // One frame of a long hitch (a shader compile in the campaign view) is not a stall.
    CHECK(!observe(w, false, 9.0));
    CHECK(!w.held && w.stalls == 0);
    // Many fast frames without a generated present, but under StallSeconds: not yet.
    start(w, 10.0);
    for (int i = 0; i < StallFrames * 3; ++i) CHECK(!observe(w, false, 10.0 + i * 0.001));
    // A generated present restarts the count.
    CHECK(!observe(w, true, 12.0));
    CHECK(w.frames == 0 && w.since == 12.0);
    // StallFrames and StallSeconds without one (Streamline silently off, e.g. a view below its minimum size): a stall
    // that holds generation off, not a runtime failure.
    bool stalled = false;
    for (int i = 1; i <= StallFrames && !stalled; ++i) stalled = observe(w, false, 12.0 + i * (StallSeconds / StallFrames));
    CHECK(stalled && w.held && w.stalls == 1 && !failed(w));
    // A gate block retries at the same size; repeated stalls there are a failure.
    for (int n = 2; n <= StallsToFail; ++n) {
        viewChanged(w, false);
        CHECK(!w.held);
        start(w, 100.0 * n);
        stalled = false;
        for (int i = 1; i <= StallFrames && !stalled; ++i) stalled = observe(w, false, 100.0 * n + i * (StallSeconds / StallFrames));
        CHECK(stalled && w.stalls == n);
    }
    CHECK(failed(w));
    // A new window size is a new attempt.
    viewChanged(w, true);
    CHECK(!w.held && w.stalls == 0 && !failed(w));
}

EI_TEST_CASE(testDlssFrameGenerationWatchdogLoadHitch, "CL-556: a load hitch after generation starts is one frame of stall time, not 13 seconds") {
    using namespace ei::dlssg;
    // RTX 4090 Laptop, first launch: generation on at frame 8, then a 13 s map load and DLSS-G setup, then about 120
    // fast frames before Streamline reports its first generated present.
    Watch w;
    start(w, 0.0);
    CHECK(!observe(w, false, 13.0));
    double now = 13.0;
    for (int i = 0; i < StallFrames + 10; ++i) CHECK(!observe(w, false, now += 0.009));
    CHECK(!w.held && w.stalls == 0);
    // A real stall after the hitch is still one: StallSeconds of steady frames without a generated present.
    bool stalled = false;
    for (int i = 0; i < 1000 && !stalled; ++i) stalled = observe(w, false, now += 0.009);
    CHECK(stalled && w.held && w.stalls == 1);
}

EI_TEST_CASE(testDlssFrameGenerationWatchdogForgetsRecoveredStalls, "CL-665: stalls that generation recovered from do not add up to a session failure") {
    using namespace ei::dlssg;
    Watch w;
    double now = 0.0;
    const auto stall = [&] {
        start(w, now);
        for (int i = 0; i < 400; ++i) if (observe(w, false, now += 0.025)) return true;
        return false;
    };
    // Many stalls over a session, each retried and followed by working generation: never a failure.
    for (int n = 0; n < StallsToFail * 2; ++n) {
        CHECK(stall() && w.stalls == 1 && !failed(w));
        CHECK(retryDue(w, now += RetrySeconds));
        start(w, now);
        for (int i = 0; i < StallFrames; ++i) CHECK(!observe(w, true, now += 0.025));
        CHECK(w.stalls == 0);
    }
    // A few generated presents between stalls are no recovery.
    CHECK(stall() && retryDue(w, now += RetrySeconds));
    for (int i = 0; i < StallFrames - 1; ++i) CHECK(!observe(w, true, now += 0.025));
    CHECK(stall() && w.stalls == 2);
    // Turning the option off and on is a new attempt.
    turnedOff(w);
    CHECK(!w.held && w.stalls == 0);
    for (int n = 1; n <= StallsToFail; ++n) {
        CHECK(stall() && w.stalls == n);
        if (n < StallsToFail) CHECK(retryDue(w, now += RetrySeconds));
    }
    CHECK(failed(w));
}

EI_TEST_CASE(testDlssFrameGenerationWatchdogStillViewRetries, "CL-643: a stall in a still view is retried after a while, and only repeated stalls fail") {
    using namespace ei::dlssg;
    // 4K path tracing on an RTX 4090 Laptop: about 40 rendered fps, and once no generated present for 5 s after a
    // reload. The view stays still, so no gate block or resize comes.
    Watch w;
    double now = 0.0;
    start(w, now);
    bool stalled = false;
    for (int i = 0; i < 400 && !stalled; ++i) stalled = observe(w, false, now += 0.025);
    CHECK(stalled && w.held && w.stalls == 1);
    // Held for a while, then retried without any view change.
    CHECK(!retryDue(w, now + 1.0));
    CHECK(w.held);
    now += RetrySeconds;
    CHECK(retryDue(w, now));
    CHECK(!w.held && !failed(w));
    // The retry generates: the count starts over and nothing is held.
    start(w, now);
    CHECK(!observe(w, true, now += 0.025));
    CHECK(!w.held && w.stalls == 1);
    // A view where Streamline never generates: each retry stalls again, and the third stall is the reported failure,
    // after which nothing is retried.
    for (int round = 2; round <= StallsToFail; ++round) {
        start(w, now);
        stalled = false;
        for (int i = 0; i < 400 && !stalled; ++i) stalled = observe(w, false, now += 0.025);
        CHECK(stalled && w.stalls == round);
        if (round < StallsToFail) CHECK(retryDue(w, now += RetrySeconds));
    }
    CHECK(failed(w));
    CHECK(!retryDue(w, now += 100.0));
    CHECK(w.held);
}
