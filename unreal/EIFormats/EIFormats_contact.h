#pragma once
// gfx_ground_contact (game/fx/ground_contact.gd, ground_contact_shader.gd):
// placed scenery takes on the ground's appearance in a thin band where it
// meets the terrain. Each placed part gets a band of 1/8 of its vertical
// extent (0.01..0.4 m); within it the ground's colour, normal and surface
// replace the figure's by a noisy, facing- and grass-dependent weight that
// fades out over 2.5 bands, and a contact shade darkens the foot. A wall's
// band samples the ground folded out from it by the height above the ground,
// so the strip continues the land. BASE parts (floors, bridge decks) keep
// their walking faces. The engine-independent rules; the material samples
// the terrain (in Unreal through a runtime virtual texture of it).
#include "EIFormats.h"

#include <array>
#include <string>

namespace ei {
namespace contact {
constexpr float Strength = 0.7f;           // contact_strength
constexpr float FadeStart = 30.0f, FadeEnd = 45.0f;  // view distance (m)
constexpr float MinBand = 0.01f, MaxBand = 0.4f, BandShare = 0.125f;
constexpr float Reach = 2.5f;               // the band's farthest rise, in bands

// contact_band: 1/8 of the part's vertical extent (its local box size turned
// by the placement), 0.01..0.4 m.
float band(const Vec3& size, const Quat& rotation);
// BASE parts are walking surfaces (bridges, floors, lifts).
bool floorPart(const std::string& part);
// contact_noise: warped three-octave value noise of the lattice hash (0..1).
float noise(float x, float y);
float noise1(float x, float y);
// The grass share of the ground's broad (mip-biased) colour.
float grass(float r, float g, float b);
// contact_weight: (weight, dark) at a rise over the ground, for the band,
// the face's up component, the noise, grass and the colour's local detail.
std::array<float, 2> weight(float rise, float band, float up, float noise, float grass, float detail);
// The strength before the weight: contact_strength, faded from 30 to 45 m,
// off on BASE parts' upward faces, eased in from a band under the ground and
// out near the water's surface (heightOverWater: ground minus liquid level).
float strength(float distance, bool floor, float up, float clearance, float band, float heightOverWater);
// The ground point a face samples: folded out by the rise along its
// horizontal normal (EI xy), faded in from horizontal 0.2 to 0.7.
Vec2 fold(Vec2 p, const Vec3& normal, float rise);
}  // namespace contact
}  // namespace ei
