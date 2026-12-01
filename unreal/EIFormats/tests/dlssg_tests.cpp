#include "../EIFormats_dlssg.h"
#include "../EIFormats_options.h"
#include "ei_test.h"
#include <string>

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
