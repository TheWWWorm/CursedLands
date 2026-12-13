#include "../EIFormats_fsr.h"
#include "../EIFormats_options.h"
#include "ei_test.h"

#include <cmath>
#include <set>

namespace {
ei::fsr::Facts nvidia() {
    ei::fsr::Facts f;
    f.engine = f.api = f.sr3 = f.fg3 = true;
    return f;
}
ei::fsr::Facts radeon() {
    ei::fsr::Facts f = nvidia();
    f.sr4 = f.fg4 = true;
    return f;
}
ei::fsr::Gate playing() {
    ei::fsr::Gate g;
    g.option = g.supported = g.swapchain = g.campaignView = g.focused = true;
    return g;
}
}

EI_TEST_CASE(testFsrOptionRows, "FSR rows, their choices and saved requests") {
    using namespace ei::options;
    const auto values = defaults();
    CHECK(values.at("fsr_upscaling") == 0 && values.at("fsr_quality") == 1 && values.at("fsr_frame_generation") == 0);
    for (const char* name : {"fsr_upscaling", "fsr_quality", "fsr_frame_generation"}) {
        const auto* option = find(name);
        CHECK(option != nullptr);
        if (!option) continue;
        // Display's merged rows stand for them (owner, 2026-11-13): no row of their own, the key as it was.
        CHECK(option->group == HiddenGroup && merged::key(name));
        CHECK(applied(name) && live(name));
    }
    CHECK((choices("fsr_upscaling") == std::vector<std::string>{"Off", "FSR 3.1", "FSR 4"}));
    CHECK((choices("fsr_frame_generation") == std::vector<std::string>{"Off", "FSR 3.1", "FSR 4"}));
    CHECK((choices("fsr_quality") == std::vector<std::string>{"Native AA", "Quality", "Balanced", "Performance"}));
    CHECK(parent(FsrGroup) == -1);  // nothing opens the remake's FSR page: its rows are Display's merged ones
    // A saved request survives a build without the plugin; a bad one clamps.
    for (int version = 0; version < 3; ++version) {
        const Values request{{"fsr_upscaling", version}, {"fsr_quality", 3}, {"fsr_frame_generation", version}};
        CHECK(parse(serialize(request), {}) == request);
    }
    const auto clamped = parse("fsr_upscaling=9\nfsr_quality=-1\nfsr_frame_generation=99\n", {});
    CHECK(clamped.at("fsr_upscaling") == 2 && clamped.at("fsr_quality") == 0 && clamped.at("fsr_frame_generation") == 2);
    // No two rows of the Display page share a slot, none overflows the panel, and the merged rows' places are free.
    std::set<int> rows;
    for (const Option& o : table())
        if (o.group == ScreenGroup) {
            CHECK(rows.insert(o.row).second);
            CHECK(o.row >= 0 && o.row < Rows);
        }
    for (int row : {MethodRow, QualityRow, FramesRow}) CHECK(!rows.count(row));
    for (const Option& o : table()) CHECK(o.group != FsrGroup);
    CHECK(rowY(FramesRow) + 24.0f <= Panel.y + Panel.h);
}

EI_TEST_CASE(testFsrBlocks, "What each FSR row needs") {
    using namespace ei::fsr;
    const Facts none;
    CHECK(blockUpscaling(none, 1, false, false) == Block::NotInBuild);
    CHECK(blockFrames(none, 1) == Block::NotInBuild);
    CHECK(blockQuality(none, 1, false, false) == Block::NotInBuild);
    Facts noApi;
    noApi.engine = true;
    CHECK(blockUpscaling(noApi, 1, false, false) == Block::NeedsApi);
    CHECK(blockFrames(noApi, 1) == Block::NeedsApi);
    // NVIDIA: FSR 3.1 only.
    const Facts n = nvidia();
    CHECK(blockUpscaling(n, 1, false, false) == Block::None);
    CHECK(blockUpscaling(n, 2, false, false) == Block::NeedsUpscaler);
    CHECK(blockFrames(n, 1) == Block::None);
    CHECK(blockFrames(n, 2) == Block::NeedsFrames);
    CHECK((upscalingChoices(n) == std::vector<int>{0, 1}));
    CHECK((framesChoices(n) == std::vector<int>{0, 1}));
    // Radeon with the ML paths: both versions.
    const Facts r = radeon();
    CHECK(blockFrames(r, 2) == Block::None);
    CHECK((upscalingChoices(r) == std::vector<int>{0, 1, 2}));
    // Quality needs a selected upscaler.
    CHECK(blockQuality(n, 0, false, false) == Block::SelectFirst);
    CHECK(blockQuality(n, 1, false, false) == Block::None);
    // The upscalers exclude each other: DLSS stays the owner and keeps the frame.
    CHECK(blockUpscaling(n, 1, true, false) == Block::DlssSelected);
    CHECK(!upscalingActive(n, 1, true, false));
    CHECK(upscalingActive(n, 1, false, false));
    CHECK(!upscalingActive(n, 0, false, false));
    CHECK(!upscalingActive(n, 2, false, false));
    // A launch's -EIDLSS / -EIRender owns the upscaler.
    CHECK(blockUpscaling(n, 1, false, true) == Block::Launch);
    // Frame generation does not depend on either upscaler: it is what DLSS users get on a 3090.
    CHECK(blockFrames(n, 1) == Block::None);
}

EI_TEST_CASE(testFsrScales, "FSR quality rows match the Godot scales") {
    using namespace ei::fsr;
    CHECK(std::fabs(scale(0) - 1.0f) < 1e-6f);
    CHECK(std::fabs(scale(1) - 2.0f / 3.0f) < 1e-6f);
    CHECK(std::fabs(scale(2) - 1.0f / 1.7f) < 1e-6f);
    CHECK(std::fabs(scale(3) - 0.5f) < 1e-6f);
    CHECK(std::fabs(scale(99) - 0.5f) < 1e-6f);
    // RCAS: off at native AA, on for every upscaled row (the plugin's 0 left the view soft, 2026-11-16).
    CHECK(sharpness(0) == 0.0f && sharpness(1) == UpscaleSharpness && sharpness(3) == UpscaleSharpness && UpscaleSharpness > 0.0f);
    CHECK(upscalerProvider(1) == 3 && upscalerProvider(2) == 4);
    CHECK(framesProvider(1) == 3 && framesProvider(2) == 0);
}

EI_TEST_CASE(testFsrFrameGate, "Frames are generated only in live campaign gameplay") {
    using namespace ei::fsr;
    CHECK(generates(playing()));
    const struct { bool Gate::*field; bool value; const char* blocker; } Cases[] = {
        {&Gate::option, false, "option_off"}, {&Gate::supported, false, "unsupported"}, {&Gate::swapchain, false, "restart_required"},
        {&Gate::campaignView, false, "no_active_campaign_view"}, {&Gate::loading, true, "loading"}, {&Gate::movie, true, "movie"},
        {&Gate::conversation, true, "conversation"}, {&Gate::focused, false, "window_unfocused"},
    };
    for (const auto& c : Cases) {
        Gate g = playing();
        g.*c.field = c.value;
        CHECK(!generates(g));
        CHECK((blockers(g) == std::vector<std::string>{c.blocker}));
    }
    // CL-565: an open panel or a pause keeps generating (before: hud_panel / paused stopped it, and each switch made
    // the UI blink).
    Gate panel = playing();
    panel.hudPanel = true;
    panel.paused = true;
    CHECK(generates(panel));
    CHECK(wantsSwapChain(1, nvidia()) && !wantsSwapChain(0, nvidia()) && !wantsSwapChain(1, Facts()));
}

EI_TEST_CASE(testFsrRestartNotice, "choosing FSR frame generation in a session without its swap chain says to restart") {
    using namespace ei::fsr;
    // The choice being made, not the saved one: a session started without frame generation (2026-11-14 report).
    CHECK(restartNeeded(2, radeon(), false));
    CHECK(!restartNeeded(2, radeon(), true));
    CHECK(!restartNeeded(0, radeon(), false));
    CHECK(!restartNeeded(1, Facts(), false));
    // After the check mark: Off to FSR 4, and a version change still waiting for the restart.
    CHECK(restartNotice(0, 2, radeon(), false));
    CHECK(restartNotice(1, 2, radeon(), false));
    CHECK(!restartNotice(2, 2, radeon(), false));
    CHECK(!restartNotice(0, 2, radeon(), true));
    CHECK(!restartNotice(2, 0, radeon(), false));
}

EI_TEST_CASE(testAutoUpscale,"A player who never chose an upscaler gets DLSS, else FSR 4, else TSR") {
    using namespace ei::fsr;
    Facts none;
    Facts fsr4; fsr4.engine = fsr4.api = fsr4.sr3 = fsr4.sr4 = true;
    Facts fsr3 = fsr4; fsr3.sr4 = false;
    // DLSS first, its quality by the window's height.
    CHECK(autoUpscale(true, fsr4, false, 1080).rtx == 2 && autoUpscale(true, fsr4, false, 1080).fsr == 0);
    CHECK(autoUpscale(true, none, false, 1440).rtx == 2 && autoUpscale(true, none, false, 2160).rtx == 4 && autoUpscale(true, none, false, 4320).rtx == 5);
    // FSR 4 only where it runs; FSR 3.1 alone is not chosen.
    // CL-718: only the quality was chosen. The adapter can still change on the next launch.
    for (int quality : {0, 1, 2, 3}) {
        const auto choice = autoUpscale(false, fsr4, false, 1440, quality);
        CHECK(choice.fsr == 2 && choice.fsrQuality == quality);
        CHECK(autoUpscale(true, fsr4, false, 1440, quality).rtx == 2);
    }
    const AutoUpscale amd = autoUpscale(false, fsr4, false, 1440);
    CHECK(amd.rtx == 0 && amd.fsr == 2 && amd.fsrQuality == 1 && autoUpscale(false, fsr4, false, 2160).fsrQuality == 3);
    CHECK(autoUpscale(false, fsr3, false, 1440).fsr == 0 && autoUpscale(false, none, false, 1440).fsr == 0);
    Facts noApi = fsr4; noApi.api = false;
    CHECK(autoUpscale(false, noApi, false, 1440).fsr == 0);
    // A launch option owns the upscaler: nothing chosen.
    CHECK(autoUpscale(true, fsr4, true, 1440).rtx == 0 && autoUpscale(false, fsr4, true, 1440).fsr == 0);
}

EI_TEST_CASE(testFsrFramesFollowProvider, "AUD-c4942a9: frame generation follows a provider-only change while it stays on") {
    using namespace ei::fsr;
    FramesState s;
    FramesState::Write w = s.update(true, 1);  // FSR 3.1 on
    CHECK(w.any && w.enabled && w.provider == 3);
    CHECK(!s.update(true, 1).any);  // unchanged: nothing written
    w = s.update(true, 2);  // FSR 4 while the gate stays open (before: nothing written, provider 3 kept)
    CHECK(w.any && w.enabled && w.provider == 0);
    w = s.update(false, 2);  // the gate closes
    CHECK(w.any && !w.enabled);
    CHECK(!s.update(false, 1).any);  // closed: an option change waits
    w = s.update(true, 1);
    CHECK(w.any && w.enabled && w.provider == 3);
    w = s.update(true, 0);  // the option turned off
    CHECK(w.any && !w.enabled && s.request == 0);
}

EI_TEST_CASE(testFsrStaleStoredFrames, "UPS-6f40884: a stored FSR frame generation this computer cannot run is stored as Off") {
	using namespace ei::fsr;
	Facts nvidia;  // FSR 3.1 frame generation only
	nvidia.engine = nvidia.api = nvidia.sr3 = nvidia.fg3 = true;
	// FSR 4 from an AMD machine's profile: the row reads Off, the early module would install the swap chain.
	CHECK(storedFramesStale(nvidia, 2));
	CHECK(!storedFramesStale(nvidia, 1) && !storedFramesStale(nvidia, 0));
	Facts amd = nvidia;
	amd.sr4 = amd.fg4 = true;
	CHECK(!storedFramesStale(amd, 2));
	// A driver that dropped every frame generation: any stored version.
	Facts none = nvidia;
	none.fg3 = false;
	CHECK(storedFramesStale(none, 1) && storedFramesStale(none, 2));
	// Facts not known (a build without FSR, another API, a null renderer): the stored value stays.
	Facts noPlugin;
	CHECK(!storedFramesStale(noPlugin, 2));
	Facts d3d11 = nvidia;
	d3d11.api = false;
	CHECK(!storedFramesStale(d3d11, 2));
}
