// The remake's local-lighting rules (game/fx/local_lighting.gd LocalLighting,
// game/fx/spell_lighting.gd SpellLighting, and the gfx_foliage_light data of
// game/surface_materials.gd / gfx.gd) as engine-independent values for the
// Unreal port. All of them are remake enhancements, not the 2000 renderer:
//   gfx_firelight     identified torches/fires flicker and turn warm, timed
//                     spell lights fade out, magic particles get pooled lights,
//                     and nearby fire/lava lights share four shadow maps;
//   gfx_lava_light    a pool of at most six lights along exposed lava banks
//                     near the camera focus;
//   gfx_foliage_light sunlight transmitted through leaf texels (a per-atlas
//                     leaf mask) but not through bark.
// Positions are Godot world space (x = EI x, y up, z = -EI y) unless noted;
// times are seconds. Node, shader and renderer plumbing is left to the caller.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ei::lights {

struct Vec3 {
	float x = 0, y = 0, z = 0;
};
struct Rgb {
	float r = 0, g = 0, b = 0;
};
float distanceSquared(Vec3 a, Vec3 b);

// Godot built-ins the rules are written in (@GlobalScope smoothstep /
// move_toward, Color.srgb_to_linear per channel).
float smoothstep(float from, float to, float x);
float moveToward(float from, float to, float delta);
float srgbToLinear(float c);

// local_lighting.gd constants.
constexpr float Scan = 0.25f;                 // SCAN: seconds between placement / shadow scans
constexpr int ShadowLimit = 4;                // SHADOW_LIMIT: fire + lava shadow maps
constexpr int LavaLimit = 6;                  // LAVA_LIMIT: pooled lava lights
constexpr int LavaShadowLimit = 2;            // LAVA_SHADOW_LIMIT: of ShadowLimit
constexpr float ShadowHold = 2.0f;            // SHADOW_HOLD: minimum tenure, seconds
constexpr float ShadowFade = 0.4f;            // SHADOW_FADE: seconds for a 0..1 shadow fade
constexpr float ShadowHysteresis = 1.25f;     // SHADOW_HYSTERESIS: incumbent score bonus
constexpr float ShadowDistance = 65.0f;       // SHADOW_DISTANCE: from the camera
constexpr float ShadowDistanceMargin = 4.0f;  // SHADOW_DISTANCE_MARGIN: incumbents
constexpr float LavaScanRadius = 46.0f;       // LAVA_SCAN_RADIUS: around the focus
constexpr float LavaSpacing = 7.0f;           // LAVA_SPACING: minimum between lava lights
constexpr float LavaRadius = 6.0f;            // LAVA_RADIUS: omni_range, attenuation 0
// GitHub #237: omni_attenuation 0 lights flatly over the range (Godot's window (1 - (d/r)^4)^2). The port's
// inverse-square candela light (LavaRadius x energy) gave 24 x full light 0.5 m under it, a hot spot on the lava
// surface. Now an unlit-centre (unitless, non-inverse-square) light: the illuminance at its centre is full light x
// energy, falling off as (1 - (d/r)^2)^LavaFalloffExponent.
constexpr float LavaFalloffExponent = 1.0f;
inline float lavaIlluminance(float energy, float distance) {
	const float x = distance / LavaRadius;
	return x >= 1.0f ? 0.0f : energy * (1.0f - x * x);
}
constexpr float LavaCameraDistance = 85.0f;   // _scan_lava: max distance from the camera
constexpr float LavaEnergy = 0.58f;           // _process: an active lava light's energy
constexpr float LavaFadeRate = 2.0f;          // _process: energy per second towards it
constexpr int LavaCellStep = 2;               // liquid atlas tiles cover 2 x 2 cells
constexpr Rgb FireColor = {1.0f, 0.70f, 0.42f};    // FIRE_COLOR (sRGB)
constexpr float FireEnergy = 1.7f;                 // FIRE_ENERGY
constexpr float FireHalo = 0.24f;                  // FIRE_HALO: halo billboard strength scale
constexpr float DefaultHaloStrength = 0.55f;       // prepare_particle: halo without "strength"
constexpr Rgb LavaColor = {1.0f, 0.25f, 0.055f};   // LAVA_COLOR (sRGB)
constexpr float LocalSpecular = 0.012f;            // gfx.gd LOCAL_SPECULAR marker
constexpr float LocalSpecularPass = 0.0128f;       // LOCAL_SPECULAR_PASS: shadowed, GLES3
constexpr float ParticleTick = 0.055f;             // ParticleFx.TICK

// _light_quality: applied to every enhanced fire / spell / lava light. Fires
// then override the blur with FireShadowBlur. Off-screen units are removed from
// the shadow casters (not from the light's cull mask).
struct LightQuality {
	float shadowBias, shadowNormalBias, shadowBlur, fadeBegin, fadeShadow, fadeLength;
};
constexpr LightQuality Quality = {0.025f, 0.35f, 1.25f, 65.0f, 55.0f, 20.0f};
constexpr float FireShadowBlur = 2.5f;

// ---- gfx_firelight: fires ("kind" fire: identified torches / campfires).
// Spell lights ("kind" spell) keep colour/energy and only get Quality plus the
// end fade below; script point lights are never touched. Off restores the
// original light verbatim.

// prepare_particle phase: fposmod(x 0.713 + y 1.117 + z 0.379, TAU) of the
// light record's particle-space position d.pos (not the Godot position).
float firePhase(Vec3 particlePos);
// _process flutter: 1 + 0.045 sin(8.3t + ph) + 0.025 sin(13.7t + 2.3ph) + 0.02 sin(3.1t + ph).
float fireFlutter(double time, float phase);
// apply_particle: the emitting point rises min(range x 0.1, 0.45) m into the flame.
float fireLift(float range);
// apply_particle PATH_SOURCE_RADIUS: the flame's extent, clamp(range x 0.04, 0.08, 0.24) m.
float fireSourceRadius(float range);
// CL-123: the enhanced fire's falloff. Godot's fire omni keeps omni_attenuation 1, (1 - (d/r)^4)^2 / d x energy
// (godotFireIlluminance). The port lit it as an inverse-square candela light, a hot spot that bleached the logs
// and the sand under the flame (the flame then showed pale over them) and went dark farther out. The engine's
// unitless non-inverse-squared light, (1 - (d/r)^2)^FireFalloffExponent x the centre illuminance, fits that curve
// over the lit ground with exponent 2 and a centre of FireCentreGain / r x energy (fireIlluminance).
constexpr float FireFalloffExponent = 2.0f;
constexpr float FireCentreGain = 3.5f;
float godotFireIlluminance(float energy, float range, float distance);
float fireIlluminance(float energy, float range, float distance);
// An enhanced fire at a time: FireColor, energy x FireEnergy x flutter, lifted
// position, halo colour FireColor at strength x FireHalo x flutter.
struct FireLight {
	Rgb color;
	float energy = 0;
	Vec3 position;
	float sourceRadius = 0;
	float shadowBlur = FireShadowBlur;
	Rgb haloColor;
	float haloStrength = 0;
};
FireLight fireLight(Vec3 originalPosition, float range, float energy, float haloStrength, double time, float phase);

// _process spell end fade: smoothstep(0, min(6, max(1, duration x 0.25)),
// ticks left) with ticks left = until - tick - acc / TICK. Only for lights with
// a lifetime (until >= 0); the light and halo are scaled by it.
float spellFade(int until, int tick, float acc, int durationTicks);
// apply_particle: an externally faded spell's halo, clamp(light / record energy, 0, 1).
float spellHaloScale(float lightEnergy, float recordEnergy);

// ---- gfx_firelight: SpellLighting, pooled lights for magic particle emitters.
constexpr int SpellLimit = 24;          // LIMIT
constexpr int SpellSamples = 12;        // SAMPLES
constexpr float SpellDistance = 65.0f;  // from the camera
struct SpellProfile {
	uint32_t type;
	Rgb color;
	float radius, energy;  // metres, peak energy
};
// PROFILES by emitter type; nullptr for types without emitted light.
const SpellProfile* spellProfile(uint32_t type);
// One particle as sample reads it: previous (p[4..6]) and current (p[0..2])
// position, previous (p[0x17] >> 24) and current (p[0x16] >> 24) alpha 0..255,
// and size p[3].
struct SpellParticle {
	Vec3 previous, current;
	float alphaPrevious = 0, alphaCurrent = 0;
	float size = 0;
};
struct SpellSample {
	bool valid = false;
	Vec3 position;  // particle space, as the input
	Rgb color;
	float radius = 0, energy = 0;
};
// sample: alpha-weighted mean of up to SAMPLES evenly picked particles; energy
// = peak x min(1, count / 8) x mean alpha.
SpellSample sampleSpell(const SpellProfile& profile, const std::vector<SpellParticle>& parts, float fraction);
// update: one light per (carrier, type); beyond SpellLimit the brightest by
// energy / (1 + d^2 to the eye) stay. Rows farther than SpellDistance from the
// eye are dropped first. Positions here are Godot space.
void limitSpellLights(std::vector<SpellSample>& rows, Vec3 eye);

// ---- gfx_lava_light: placement.
constexpr int Sector = 32;          // EITerrain.SECTOR cells per sector side
constexpr uint8_t LavaGround = 13;  // EITerrain.LAVA liquid ground
// The parts of EITerrain _exposed_lava reads, as plain data: per-cell liquid
// ground and water level (non-finite = none), width = sectors_x x Sector,
// height = sectors_y x Sector, and height_at(x, y) in EI cell coordinates.
struct LavaField {
	int width = 0, height = 0;
	std::vector<uint8_t> liquidGround;
	std::vector<float> water;
	std::function<float(float x, float y)> heightAt;
};
// _exposed_lava: a lava cell whose surface is more than 4 cm above the ground.
bool exposedLava(const LavaField& field, int x, int y);
// Godot Plane: signed distance = normal . p - d (positive outside a frustum plane).
struct Plane {
	Vec3 normal;
	float d = 0;
};
// _in_view: inside every plane, with a radius of slack. An empty frustum is all in view.
bool inView(const std::vector<Plane>& frustum, Vec3 p, float radius);
struct LavaCandidate {
	int cell = -1;  // y x width + x
	Vec3 pos;       // (x + 0.5, water + 0.5, -(y + 0.5))
	float score = 0;
};
// _scan_lava: every second cell within LavaScanRadius of the focus, within
// LavaCameraDistance of the camera and in view; bank cells only (not all four
// neighbours two cells away exposed); nearest to the focus first, previously
// active cells scored x 0.8; then greedily LavaSpacing apart, at most LavaLimit.
// Equal scores keep scan order (Godot's sort is not stable).
std::vector<LavaCandidate> chooseLava(const LavaField& field, Vec3 camera, const std::vector<Plane>& frustum, Vec3 focus,
	const std::vector<int>& previousActiveCells);
// A pooled lava light.
struct LavaSlot {
	int cell = -1;
	bool active = false;
	float energy = 0;
	Vec3 pos;
};
// _sync_lava: a slot already on a chosen cell stays (keeping its energy);
// other chosen cells take the first inactive slot (or a new one) at energy 0.
// Returns the slots that lose shadow tenure (reassigned or inactive).
std::vector<std::size_t> syncLava(std::vector<LavaSlot>& pool, const std::vector<LavaCandidate>& chosen);
// syncLava moves a lit slot to its new bank at energy 0, so the old bank's light goes out at once: a visible pop as the
// view scrolls past lava, in Godot too (local_lighting.gd _sync_lava). What the slot still held goes on burning down at
// the old bank in fading, at the same 2 / s; step those with stepLava. Empty ones leave fading here.
std::vector<std::size_t> syncLavaFading(std::vector<LavaSlot>& pool, const std::vector<LavaCandidate>& chosen, std::vector<LavaSlot>& fading);
// _process: active slots approach LavaEnergy, inactive ones 0, at LavaFadeRate per second.
void stepLava(std::vector<LavaSlot>& pool, float dt);
// _process: energy x (1 + 0.035 sin(2.1 t + cell x 0.37)); visible above 0.001.
float lavaLightEnergy(const LavaSlot& slot, double time);

// ---- Shadow budget (both options).
// _shadow_score: (1 + d^2) / (range^2 x max(linear colour) x energy x opacity);
// lower is better, +inf for no light. Use the authored opacity, not a live fade.
float shadowScore(Rgb srgbColor, float energy, float range, float distanceSquared, float opacity);
// _assign_shadows: fires weigh the focus and 0.15 x the camera distance; lava uses the focus only.
float fireShadowDistanceSquared(Vec3 light, Vec3 focus, Vec3 camera);
// _shadow_candidate: within ShadowDistance of the camera (+ margin for a
// shadowed incumbent) and in view by its range.
bool shadowCandidate(Vec3 light, float range, Vec3 camera, const std::vector<Plane>& frustum, bool incumbent);

struct ShadowCandidate {
	uint64_t id = 0;  // stable light id; ties go to the lower id
	float score = 0;
	bool lava = false;
	float opacity = 1;           // authored shadow opacity
	bool shadowEnabled = false;  // the light currently casts a shadow
};
struct ShadowWant {
	uint64_t id = 0;
	bool lava = false;
	float opacity = 1;
};
// A resident shadow map: the light casts at opacity x strength.
struct ShadowFadeState {
	uint64_t id = 0;
	bool lava = false;
	float opacity = 1;
	float strength = 0;
};
// LocalLighting _shadow_since / _shadow_wanted / _shadow_fades (insertion order kept).
struct ShadowBudget {
	std::map<uint64_t, double> since;
	std::vector<ShadowWant> wanted;
	std::vector<ShadowFadeState> fades;
	bool fading(uint64_t id) const;
	// _shadow_candidate's incumbent test.
	bool incumbent(uint64_t id, bool shadowEnabled) const;
};
// _select_shadows: held incumbents (shadowed, admitted < ShadowHold ago) first,
// then by score (incumbents / ShadowHysteresis), then id; the first `limit`.
// Forgets the tenure of candidates without a shadow.
std::vector<ShadowCandidate> selectShadows(std::vector<ShadowCandidate> candidates, int limit,
	std::map<uint64_t, double>& since, double time);
// _assign_shadows: up to LavaShadowLimit lava lights, then fires up to ShadowLimit in all.
std::vector<ShadowCandidate> chooseShadows(const std::vector<ShadowCandidate>& fire,
	const std::vector<ShadowCandidate>& lava, ShadowBudget& budget, double time);
// _assign_shadows without fades: exactly the selected lights cast, tenure kept.
void commitShadows(ShadowBudget& budget, const std::vector<ShadowCandidate>& selected, double time);
// _set_shadow_targets: ineligible maps are released at once; the selection
// becomes the wanted set; then advanceShadows(0).
using LightAlive = std::function<bool(uint64_t id)>;  // exists and is visible
void setShadowTargets(ShadowBudget& budget, const std::vector<ShadowCandidate>& selected,
	const std::vector<uint64_t>& eligible, double time, const LightAlive& alive);
// _advance_shadows: resident maps fade towards 1 (wanted) or 0 over ShadowFade
// and are released at 0; wanted lights are admitted at strength 0 while fewer
// than ShadowLimit maps (LavaShadowLimit lava) are resident.
void advanceShadows(ShadowBudget& budget, float dt, double time, const LightAlive& alive);
// _release_shadow / _forget_shadow (the latter also drops the wish).
void releaseShadow(ShadowBudget& budget, uint64_t id);
void forgetShadow(ShadowBudget& budget, uint64_t id);

// ---- gfx_foliage_light: the leaf mask (SurfaceMaterials.foliage_mask).
// The texture name as foliage_mask keys it: lower case, without ".mmp".
std::string foliageName(std::string_view texture);
// FOLIAGE_MASKED or a FOLIAGE_RECOLOURS key.
bool foliageMasked(std::string_view name);
// The atlas layout: the recolour donor (tree01/05/06 -> tree02) or the name.
std::string_view foliageLayout(std::string_view name);
// leaf_region / bark_region of a layout at normalized atlas coordinates.
float leafRegion(std::string_view layout, float u, float v);
bool barkRegion(std::string_view layout, float u, float v);
// One mask texel: R leaf transmission, G bark relief (B 0, A 255). rgb is the
// pigment source (the donor's texel when the recolour has the donor's exact
// coverage), alpha the texture's own; warm = a recolour without that donor.
struct FoliageTexel {
	uint8_t leaf = 0, bark = 0;
};
FoliageTexel foliageTexel(std::string_view layout, float u, float v, uint8_t r, uint8_t g, uint8_t b, uint8_t alpha, bool warm);
// _same_coverage: two RGBA8 atlases of one size whose texels agree on alpha >
// 127 everywhere (a recolour that may take its donor's pigment).
bool sameCoverage(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b);
// gfx.gd light(): transmission = max(dot(-N, L), 0)^1.5; added light =
// albedo x colour / PI x transmission x attenuation x leaf x LeafGain, where
// leaf = mask R x FigureLeaf on flora figures (grass/details use GrassLeaf,
// biome cover COLOR.a x CoverLeaf).
constexpr float LeafGain = 0.22f;
constexpr float FigureLeaf = 0.75f;
constexpr float GrassLeaf = 0.35f;
constexpr float CoverLeaf = 0.25f;
float leafTransmission(Vec3 normal, Vec3 lightDir);
Rgb leafLight(Rgb albedo, Rgb lightColor, float transmission, float attenuation, float leaf);

}  // namespace ei::lights
