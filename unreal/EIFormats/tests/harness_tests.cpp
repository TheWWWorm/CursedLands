// The per-feature test registration itself (ei_test.h).
#include "ei_test.h"

#include <cstring>

EI_TEST_CASE(testRegistry, "test registry") {
	bool found = false;
	for (const ei_test::Case& c : ei_test::registry()) found = found || std::strcmp(c.first, "test registry") == 0;
	CHECK(found);
	CHECK(near(1.0f, 1.00001f) && !near(1.0f, 1.1f));
}
