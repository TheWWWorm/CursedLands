// Compares EIFormats_nav with unreal/godot/nav_oracle.gd's dump.
//   nav_probe GAME_ROOT GOLDENS_DIR MAP...
#include "../tests/nav_golden.h"

#include <chrono>
#include <cstdio>

int main(int argc, char** argv) {
	if (argc < 4) {
		std::fprintf(stderr, "usage: nav_probe GAME_ROOT GOLDENS_DIR MAP...\n");
		return 2;
	}
	ei::GameData game;
	std::string error;
	if (!game.open(argv[1], &error)) {
		std::fprintf(stderr, "%s\n", error.c_str());
		return 3;
	}
	int failures = 0;
	for (int at = 3; at < argc; ++at) {
		const auto started = std::chrono::steady_clock::now();
		ei_nav_golden::Report report;
		if (!ei_nav_golden::compareMapFromGame(argv[2], game, argv[at], {}, report)) {
			std::fprintf(stderr, "%s: cannot read inputs\n", argv[at]);
			return 4;
		}
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
		std::printf("== %s: %lld checks, %lld failures, %.0f ms\n", argv[at], report.checks(), report.failures(), ms);
		for (const auto& row : report.tally)
			std::printf("  %-28s %10lld checks %8lld failures\n", row.first.c_str(), row.second.first, row.second.second);
		for (const auto& row : report.coverage)
			std::printf("  covered %-26s %10lld\n", row.first.c_str(), row.second);
		for (const std::string& line : report.first) std::printf("  FIRST %s\n", line.c_str());
		if (report.failures()) ++failures;
	}
	std::printf(failures ? "NAV PROBE FAILED\n" : "NAV PROBE PASS\n");
	return failures ? 1 : 0;
}
