#pragma once
// Which units the party sees (game/unit_fog.gd UnitFog, the remake's
// "unit_fog" option, default on): as the original draws them (GitHub #128),
// a unit within max(sight x sight factor, life sense) m of a living party
// member, or one it has noticed, with the remake's geometry test (an eye ray, or one of four
// body rays clearing the ground and objects, or life sense in its reach). Engine
// independent; the caller traces the scene and hides the rest.
#include "EIFormats.h"

#include <array>
#include <functional>

namespace ei {
namespace fog {
constexpr float Refresh = 0.1f;  // seconds between refreshes (REFRESH)

// World.darkness: 0 by day, (hour - 20) / 4 after 20 h, 1 before 8 h.
float darkness(float hour);
// World.weather_sight_factor: 0.9 while it rains or snows.
float weatherFactor(bool precipitation);
// GameUnit.sight_factor: (1 - dark + dark x night sight / 100) x weather.
float sightFactor(float darkness, float nightSight, float weather);
// The perception reach: max(sight x factor, life sense) m (the original's 0x5ca5a0; not the server's send
// radius 2 x that + 5, which UnitFog.range_of used).
float range(float sight, float factor, float lifeSense);
// OutOfSightRange (CanActFrom, PAR-93ec8fc): a non-player unit attacks no target beyond 1.05 x its current
// sight range (range above, m), compared on the ground plane.
bool outOfSightRange(float distance, float sightRange);
// 0x5ca5a0 per target: the sight reach (sight x factor) x the target's visibility (0.5 crawling, 0.75 kneeling,
// x 1.5 casting) x its sight detectability, or the life sense.
float reach(float sightReach, float targetVisibility, float targetDetect, float lifeSense);
// GameUnit.eye_z offset above the stand height: 1.8 x the figure's half
// height, x 0.2 dead or crawling and x 0.7 kneeling (posture).
float eyeOffset(float halfZ, bool deadOrCrawl, bool kneel);
// The original's relevance radius around an eye, 2 x its range + 5 m (the server's send radius): nothing farther is
// known to the player at all.
inline float relevance(float eyeRange) { return 2.0f * eyeRange + 5.0f; }
// UnitFog.sight_list_for and sees: an eye tests a unit in its range, and one the party has noticed within the
// relevance radius. CL-559/560/563 (owner, Q-125): before at any range, so a unit glimpsed once and later sent after a
// hero by a script or an alarm showed from places the party had never reached, as long as it pursued.
inline bool eyeTests(float distance, float eyeRange, bool noticed, float relevanceRadius) {
	return distance < eyeRange || (noticed && distance < relevanceRadius);
}
// The observer's life sense reaches a living unit within sense x detect.
bool lifeSees(float lifeSense, float lifeDetect, float distance, bool targetDead);

// A segment between two EI points (metres).
struct Ray {
	Vec3 a, b;
};
// _unoccluded's body test: two rays half the observer's radius and the
// target's radius to each side, then two to the target's near and far edge;
// eye heights az (observer, no posture) and bz (target, posture).
std::array<Ray, 4> bodyRays(float ax, float ay, float az, float observerRadius, float bx, float by, float bz, float targetRadius);
// World.terrain_ray without a nav grid: clear unless one of the round(len /
// 0.5) inner samples is at or below the ground there. (With its nav grid the
// remake's ray also meets the map objects; engines trace their scene.)
bool terrainClear(const Ray& r, const std::function<float(float, float)>& groundAt);
// GitHub #172: a unit the fog lets go shows over FadeIn game seconds and one it takes goes over FadeOut (the report:
// about a second to appear at normal speed and a short fade to go, both with the game speed). The remake's research
// reads the original's relevance list as a cut with no fade; the timing is the report's, not traced in the original.
constexpr float FadeIn = 1.0f, FadeOut = 0.1f;
// The drawn share (0 hidden .. 1 whole) after dt game seconds toward the fog's state.
float fadeStep(float shown, bool fogged, float dt);
}  // namespace fog
}  // namespace ei
