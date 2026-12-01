#include "../EIFormats_maplightpass.h"
#include "ei_test.h"

// AUD-310a5e4: an authored map light at base intensity 8 and daylight peak 0.5 (the audit's case).
EI_TEST_CASE(testMapLightPassFactor, "authored map lights keep their strength where the land is not on the raster pass") {
	using ei::maplightpass::factor;
	const float base = 8.0f * 0.5f, share = 0.75f;
	// Desktop raster: the engine copy carries the pass's share, none when the pass left the light out.
	CHECK(base * factor(true, true, false, &share) == 3.0f);
	CHECK(base * factor(true, true, false, nullptr) == 0.0f);
	// The phone (the land on channel 0, no pass): the whole light. Before: 0.
	CHECK(base * factor(true, false, false, nullptr) == 4.0f);
	// A scene override or the land light table, and the sampled modes: whole as well.
	CHECK(base * factor(true, true, true, nullptr) == 4.0f);
	CHECK(base * factor(false, true, false, nullptr) == 4.0f);
}
