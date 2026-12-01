#include "../EIFormats_options.h"
#include "../EIFormats_graphics_options.h"
#include "ei_test.h"

EI_TEST_CASE(testDlssPlayerOptions, "DLSS player choices and saved requests") {
    using namespace ei::options;
    const auto defaultsBefore = defaults();
    for (const char* name : {"rtx_upscaling", "pt_ray_reconstruction"}) {
        const auto option = find(name);
        CHECK(option != nullptr);
        if (!option) continue;
        // DLSS is a choice of Display's "Anti-aliasing and upscaling" row and its modes are the row under it; Ray
        // Reconstruction stands on the path tracing page (owner's menu, 2026-11-13).
        const bool sr = std::string(name) == "rtx_upscaling";
        CHECK(option->group == (sr ? HiddenGroup : PathGroup));
        CHECK(applied(name) && live(name));
        CHECK(defaultsBefore.at(name) == (sr ? 0 : ReconstructionAutomatic));
    }
    CHECK((choices("rtx_upscaling") == std::vector<std::string>{"Off", "DLAA", "Quality", "Balanced", "Performance", "Ultra Performance"}));
    CHECK((choices("pt_ray_reconstruction") == std::vector<std::string>{"Off", "On", "Automatic"}));
    for (int quality = 0; quality < 6; ++quality) {
        const Values request{{"rtx_upscaling", quality}, {"pt_ray_reconstruction", 1}};
        const auto loaded = parse(serialize(request), {});
        CHECK(loaded == request); // Keep unsupported requests intact across builds.
    }
    const auto clamped = parse("rtx_upscaling=999\npt_ray_reconstruction=-1\n", {});
    CHECK(clamped.count("rtx_upscaling") && clamped.at("rtx_upscaling") == 5);
    CHECK(clamped.count("pt_ray_reconstruction") && clamped.at("pt_ray_reconstruction") == 0);
    CHECK(defaults() == defaultsBefore);
}

EI_TEST_CASE(testAutomaticRayReconstruction, "automatic DLSS ray reconstruction follows active path tracing") {
    using namespace ei::options;
    const auto defaultsForPlayer = defaults();
    const int fresh = parse("pt_mode=2\nrtx_upscaling=4\n", defaultsForPlayer).at("pt_ray_reconstruction");
    CHECK(reconstruct(fresh, 4, true, true));
    CHECK(!reconstruct(fresh, 4, true, false));
    CHECK(!reconstruct(fresh, 4, false, true));
    CHECK(!reconstruct(fresh, 0, true, true));
    const int savedOff = parse("pt_ray_reconstruction=0\n", defaultsForPlayer).at("pt_ray_reconstruction");
    CHECK(!reconstruct(savedOff, 4, true, true));
    CHECK(reconstruct(ReconstructionOn, 1, true, false));
}

EI_TEST_CASE(testVendorUpscalerAntiAliasingMethod, "DLSS and FSR draw under TSR whatever q_aa says (UPS-8c444f1)") {
    using namespace ei::graphics_options;
    // The engine upscales a view temporally only under TSR (4) or upsampling TAA (2); the plugins run only then.
    CHECK(UpscalerAaMethod == 4);
    for (const int stored : {0, 1, 4, 5}) {
        CHECK(effectiveAaMethod(stored, true) == UpscalerAaMethod);
        CHECK(effectiveAaMethod(stored, false) == aaMethod(stored));
    }
    CHECK(effectiveAaMethod(0, false) == 0 && effectiveAaMethod(1, false) == 1);  // Off and FXAA stay theirs without an upscaler
}
