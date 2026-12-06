#pragma once
// gfx_weather_mist (game/fx/weather_mist.gd, weather_mist_sources.gd): thin
// local mist over verified open water and swamp, strongest on misty
// mornings (a deterministic 60 % of days, 3..10 h), at night and after rain.
// 12 m cells round the camera (at most 6 within 24 m, 16 cached) each get a
// 6 x 6 mask of 2 m texels (water share, swamp share, surface height) from
// the authored liquid; the fog volume's density is a 4 m layer over the
// surface with broad wind-drifted wisps, capped so that the longest ray
// through all six volumes stays below an optical depth of 1. Only the
// Gipat, Gipat2, Dead City, Ingos (swamp only) and Suslanger regions.
#include "EIFormats.h"

#include <array>
#include <functional>
#include <string>

namespace ei {
namespace mist {
constexpr float Cell = 12.0f, Step = 2.0f, LayerHeight = 4.0f, MaxHeight = 8.0f, Range = 24.0f;
constexpr int Grid = 6, MaxVolumes = 6, CacheCells = 16;
constexpr int WaterGround = 6, SwampGround = 14, LavaGround = 13;
// MAX_DENSITY: 1 / sqrt(18 x Cell^2 + (MaxVolumes x MaxHeight)^2) per metre.
float maxDensity();

// Cover.region: the zone's allod, "dead_city" for Gipat's zone9, "cave" under a cave sky.
std::string region(const std::string& allod, const std::string& mpr, bool cave);
bool allowedRegion(const std::string& region);

// R1's per-day misty morning: 0 on 40 % of days, else 3..5 h up, 7.5..10 h down.
float morning(double gameHours);
// (water, swamp) density weights for the hour and the wetness.
std::array<float, 2> densityWeights(double gameHours, float wet);

// A mist source at a point: the liquid's surface over the ground by more
// than 0.06 m, of liquid ground 6 (water, not in Ingos) or 14 (swamp).
struct Liquid {
	bool valid = false;
	float height = 0;
	int type = 255;  // the cell's liquid ground (13 for lava and self-lit liquids)
};
struct Source {
	bool valid = false;
	float height = 0;
	int type = 0;
};
using LiquidAt = std::function<Liquid(Vec2)>;
using GroundAt = std::function<float(Vec2)>;  // +inf off the land
// The highest authored solid surface at a point (a bridge deck, a floor), -inf or the land where there is none.
// weather_mist_sources.gd: a surface more than FloorClearance over the liquid covers it, and no mist rises there
// (AUD-61f92cb). Without one, nothing is covered.
using FloorAt = std::function<float(Vec2)>;
constexpr float FloorClearance = 0.10f;
Source source(const std::string& region, const LiquidAt& liquid, const GroundAt& ground, Vec2 p, const FloorAt& floor = {});

// One cell's mask: RGBA per texel (water, swamp, height, 1), row-major from
// the cell's EI origin; a texel needs its centre and four corners (0.99 m
// in) on the same liquid type within 0.3 m. Empty when nothing qualifies or
// the surface spread plus the layer exceeds 8 m.
struct Mask {
	std::array<float, Grid * Grid * 4> texels{};
	int count = 0;
	float low = 0, high = 0;
	bool empty() const { return count == 0; }
};
Mask cellMask(const std::string& region, const LiquidAt& liquid, const GroundAt& ground, int cx, int cy, const FloorAt& floor = {});

// The rain (eased in 0.25 game hours) and the wetness (following rain up at
// once, drying by exp(-1.5 x hours)), and the wisps' wind drift.
struct Climate {
	float rain = 0, wetness = 0;
	Vec2 drift;
	void advance(float intensity, float elapsedHours, float seconds, float windX, float windY, float gust);
};
// The mist's game hours (weather_mist.gd _process): the campaign day (gtime, which a scripted FixWorldTime or
// RunWorldTime leaves alone) and the scene hour. Before, the day was guessed from a drop of the scene hour by more
// than 12 h, so a scripted 23.95 -> 0.05 read as 0.1 h of ordinary progress (AUD-03acbb3).
double sceneHours(double campaignHours, double worldHour);
// The mist starts over (load, script time change): the wave clock went back or jumped past 0.5 s, or the game hours
// went back or jumped past 0.25 h. clock < 0 is the first step.
bool restarts(double clock, double seconds, double hours, double gameHours);
// A volume's reveal: eased in over its first second, out from 16 to 24 m.
float reveal(float age, float distance);
// The FOG shader's density at a point over a texel (for tests): the layer
// over the surface and the wisps, without the edge taper.
float density(const std::array<float, 4>& texel, Vec2 xy, float z, Vec2 drift, const std::array<float, 2>& weights, float reveal);
}  // namespace mist
}  // namespace ei
