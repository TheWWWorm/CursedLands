#pragma once
// CL-547 (the EID3D renderer's desert weather, first part): sand storms over Suslanger's outdoor game zones. The
// remake's own weather beside the original's rain and snow (ei::weather): the host draws its own 64-tick chance
// (not the rain's shared countdown), the change fades in and out over FadeTicks on every seat through the same
// ei::weather::Shown, and the storm's strength (0..1) drives the blowing sand streaks and a sand-coloured haze that
// pulls the fog in. Nothing here is the original's; the original's deserts have no weather of their own.
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <string>

#include "EIFormats.h"

namespace ei::weather::sand {
constexpr int RunMask = 0x3f, RunAt = 3;  // host_tick's slot: every 64th tick
// One in StartOdds checks a calm desert starts a storm (about 6.5 min of play on average), one in StopOdds a storm
// ends (about 2.3 min); both fade over FadeTicks (4.4 s).
constexpr uint32_t StartOdds = 110, StopOdds = 40;
constexpr float FadeTicks = 80.0f;
// The streaks a full storm draws (the grid is built once at its size).
constexpr int MaxStreaks = 1500;
// The sand's colour in daylight (sRGB, as the fog's) and the haze's pull: at full strength the fog starts at
// NearStartM and is HazeDensity times as thick, its colour mixed HazeTint of the way to the lit sand.
constexpr std::array<float, 3> Sand = {0.80f, 0.66f, 0.47f};
constexpr float NearStartM = 6.0f, HazeDensity = 6.0f, HazeTint = 0.75f;

// The sand as lit now: Sand dimmed with the fog's brightest channel (the hour's light), never below 15 %, so a
// storm at night is dark sand, not a glowing one.
inline std::array<float, 3> litSand(const std::array<float, 3>& fog) {
	const float top = std::max({fog[0], fog[1], fog[2]});
	const float k = std::clamp(top / Sand[0], 0.15f, 1.0f);
	return {Sand[0] * k, Sand[1] * k, Sand[2] * k};
}

// A sand storm can blow here: an outdoor game zone of Suslanger (ei::daylight::allodOf: an id ending in 'h').
inline bool desertZone(const std::string& zoneId, const std::string& zoneType, bool cave) {
	return !cave && zoneType == "game" && daylight::allodOf(zoneId) == "Suslanger";
}

struct Host {
	int state = 0;  // 0 calm, 1 storm
};
struct Step {
	bool changed = false;
	float fade = 0.0f;
};
// One world tick on the host: at the slot, a calm desert may start a storm and a storm may end; elsewhere nothing,
// and a storm that is up where none may blow ends at once.
inline Step hostTick(Host& host, int tick, bool desert, const std::function<uint32_t()>& rand) {
	Step out;
	if (!desert) {
		if (host.state != 0) {
			host.state = 0;
			out.changed = true;
		}
		return out;
	}
	if ((tick & RunMask) != RunAt) return out;
	const uint32_t r = rand();
	if (host.state == 0 ? r % StartOdds == 0 : r % StopOdds == 0) {
		host.state = host.state == 0 ? 1 : 0;
		out.changed = true;
		out.fade = FadeTicks;
	}
	return out;
}

// The storm's strength now (0..1): the shown change's (1 - cos(f pi)) / 2 fade, as the rain's precipitation.
inline float strength(const Shown& shown, float now) { return precipitation(shown, now, 1); }

// The streaks drawn at a strength (none at 0, MaxStreaks at 1).
inline int streaks(float s) { return int(std::clamp(s, 0.0f, 1.0f) * float(MaxStreaks) + 0.5f); }

// The fog under a storm of strength s: its start (m) pulled in towards NearStartM, its density raised up to
// HazeDensity times, its colour mixed towards Sand. s 0 leaves all three as they are.
struct Haze {
	float startM = 0.0f, density = 0.0f;
	std::array<float, 3> colour{};
};
inline Haze haze(float startM, float density, const std::array<float, 3>& colour, float s) {
	const float k = std::clamp(s, 0.0f, 1.0f);
	Haze h;
	h.startM = startM + (std::min(startM, NearStartM) - startM) * k;
	h.density = density * (1.0f + (HazeDensity - 1.0f) * k);
	const std::array<float, 3> lit = litSand(colour);
	for (int i = 0; i < 3; ++i) h.colour[size_t(i)] = colour[size_t(i)] + (lit[size_t(i)] - colour[size_t(i)]) * HazeTint * k;
	return h;
}
}  // namespace ei::weather::sand
