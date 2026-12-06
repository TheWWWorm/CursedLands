#include "../EIFormats_damageroll.h"
#include "ei_test.h"

EI_TEST_CASE(testPrototypeDamageSteps, "AUD-77162e8: a prototype's damage rolls whole hundredths of its range (54f630)") {
	using namespace ei::play;
	// Range 0.02 at minimum 5: three outcomes, 5.00, 5.01 and 5.02 (before: any float between).
	CHECK(damageSteps(0.02f) == 3);
	CHECK(damageAt(5.0f, 0) == 5.0f);
	CHECK(std::fabs(damageAt(5.0f, 1) - 5.01f) < 1e-5f);
	CHECK(std::fabs(damageAt(5.0f, 2) - 5.02f) < 1e-5f);
	// No range: no draw.
	CHECK(damageSteps(0.0f) == 0);
	// round(range x 100): 4.5 -> 451 outcomes, the last at the maximum; a range under half a hundredth has one.
	CHECK(damageSteps(4.5f) == 451);
	CHECK(std::fabs(damageAt(2.0f, damageSteps(4.5f) - 1) - 6.5f) < 1e-4f);
	CHECK(damageSteps(0.004f) == 1);
}
