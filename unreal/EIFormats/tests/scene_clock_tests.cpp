// AUD-6fb6bf7: the scene hour accumulates in double precision (ei::play::advanceSceneHour).
#include "../EIFormats.h"
#include "ei_test.h"

#include <cmath>

EI_TEST_CASE(sceneHourKeepsTheOriginalClock, "AUD-6fb6bf7: the scene hour follows ticks x rate, not a float sum") {
	using namespace ei::play;
	// RunWorldTime(19), then 907 logic ticks: the original fixtures read 20.007778168 h.
	double precise = 0;
	float hour = 19.0f;
	float old = 19.0f;
	for (int i = 0; i < 907; ++i) {
		hour = advanceSceneHour(precise, hour, TickHours);
		old = std::fmod(old + LogicTick / (900.0f * 0.055f), 24.0f);  // the float sum it replaces
	}
	CHECK(std::fabs(hour - 20.007778168f) < 2e-6f);
	CHECK(std::fabs(old - 20.007778168f) > 5e-4f);  // the old drift, for the record
	// A value set elsewhere restarts the running clock.
	hour = 23.999f;
	hour = advanceSceneHour(precise, hour, TickHours);
	CHECK(std::fabs(hour - (23.999f + 1.0f / 900.0f) + 24.0f) < 1e-4f || std::fabs(hour - (23.999f + 1.0f / 900.0f)) < 1e-4f);
	// Midnight wraps.
	for (int i = 0; i < 2; ++i) hour = advanceSceneHour(precise, hour, TickHours);
	CHECK(hour >= 0.0f && hour < 0.01f);
	// The clock's first strict threshold: 20 h is passed on the tick the original passes it (900 ticks after 19 h).
	precise = 0;
	hour = 19.0f;
	int first = -1;
	for (int i = 1; i <= 905 && first < 0; ++i) {
		hour = advanceSceneHour(precise, hour, TickHours);
		if (hour > 20.0f) first = i;
	}
	CHECK(first == 901);
}
