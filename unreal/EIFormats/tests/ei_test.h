// The EIFormats test harness shared by eiformats_tests.cpp and the per-feature
// test files (tests/*_tests.cpp). A feature file defines its cases with
//   EI_TEST_CASE(testName, "case name") { CHECK(...); }
// which registers them; main runs the built-in list, then every registered
// case by name, and prints "PASS <case name>" / "FAIL <case name>".
// unreal/tools/harness/native_tests.py compiles every EIFormats/*.cpp
// and tests/*.cpp (only what changed) and runs them; test_unreal_prototype_formats.py
// builds through it and expects a PASS line for each EI_TEST_CASE it finds.
#pragma once

#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

inline int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)
inline bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

namespace ei_test {
using Case = std::pair<const char*, void (*)()>;
inline std::vector<Case>& registry() {
	static std::vector<Case> cases;
	return cases;
}
struct Register {
	Register(const char* name, void (*fn)()) { registry().push_back({name, fn}); }
};
}  // namespace ei_test

#define EI_TEST_CASE(id, name) \
	static void id(); \
	static const ei_test::Register id##Registered(name, id); \
	static void id()
