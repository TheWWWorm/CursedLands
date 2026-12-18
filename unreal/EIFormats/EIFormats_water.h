// The remake's enhanced water (option gfx_water with gfx_water_current,
// gfx_water_caustics and gfx_water_interaction; ei/terrain.gd WATER_FX_SHADER,
// ei/object_water.gd, game/fx/water_current*.gd, water_caustics.gd,
// water_interaction*.gd) as engine-independent rules for the Unreal port's
// water material. The original vertex waves are ei::waves (EIFormats.h).
// Geometry (positions, flow, slopes, headings) is EI space: x, y horizontal,
// z up, metres. Texture-space constants (UV scales, drifts, offsets) are in the
// remake's surface plane: plane(p) = (EI x, -EI y), its Godot world x / z.
// Times are seconds of the terrain wave clock (waves::State::timeTicks x Tick,
// paused with the game). Colours are 0..1; "sRGB" ones go through linear().
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "EIFormats.h"

namespace ei::water {

using Rgb = std::array<float, 3>;

// GLSL smoothstep / Godot smoothstep.
float smoothstep(float e0, float e1, float x);
// gfx.gd ei_lin: the exact sRGB -> linear curve (clamped to 0..1).
float linear(float srgb);
Rgb linear(const Rgb& srgb);
// The remake's texture plane of an EI point (Godot world x, z).
inline Vec2 plane(const Vec3& p) { return {p.x, -p.y}; }
// WATER_FX_SHADER water_time: wave ticks x EIWaterWaves.TICK.
inline float clockSeconds(double waveTicks) { return float(waveTicks * waves::Tick); }

// ------------------------------------------------------------ SURFACE ----
// terrain.gd LAVA, tiledesc.reg ground types of the liquid tile (255 none).
constexpr int LavaGround = 13, SwampGround = 14, NoGround = 255;
constexpr int Materials = 64;  // the shader's per-material tables
constexpr float WaveAmplitude = 0.30000001192092896f;  // EIWaterWaves.AMPLITUDE
// terrain.gd load: a map material is lava when any 1 m cell's liquid tile
// with that material (< 64) is of ground type 13.
std::array<bool, Materials> lavaMaterials(const Terrain& t);
enum class Surface { Water, Swamp, Lava };
// WATER_FX_SHADER fragment: lava by material; else a swamp where the cell's
// liquid tile is ground type 14 (cell = floor of EI x / y, clamped to the map).
Surface surface(bool lavaMaterial, int liquidGround);
Surface surfaceAt(const Terrain& t, const std::array<bool, Materials>& lava, int material, float x, float y);
// GitHub #237: a point (EI metres) below the surface of a lava cell. Some lava maps set fires (TORCH records) in
// the lava bed; their sprites would show through the remake's translucent lava.
bool underLava(const Terrain& t, const std::array<bool, Materials>& lava, const Vec3& at);
// The water vertex's surface flag in UV1.y for M_EIWater: + 16 swamp, + 32 lava, + 48 surf. Only with gfx_water
// (terrain.gd sets lava and surf for WATER_FX_SHADER alone): off, every liquid is the original water and lava keeps
// only its material's own E, with no churning glow (GitHub #196).
float surfaceFlag(Surface kind, bool surf, bool waterFx);
// terrain.gd material_e: E = min(1, self_illum x rgb); non-zero E excludes
// a material from currents and caustics.
Rgb materialE(const TerrainMaterial& m);
// GitHub #266: a water vertex's UV2.y for M_EIWater, 1 + the material's self_illum (>= 0). The shore fade reads
// y > 0.5 as "has a depth"; the surface takes E = min(1, rgb x (y - 1)) from it and the vertex colour, so lava
// glows by its own E with or without gfx_water, as the original's light model (d = max(ambient, min(E + sun, 1))).
float vertexEmission(const TerrainMaterial& m);
// terrain.gd SEA_MATERIALS, by the map's internal resource prefix. The Unreal
// surf follows the shoreline of all three seas, never lava.
bool seaMaterial(const std::string& prefix, int material);
bool surfMaterial(const std::string& prefix, int material, bool lava);
// UV3 on the sea mesh. Signed metres out to sea and the offshore heading
// (radians in EI space). All sectors share one field, built once at load.
struct Coast {
	int width = 0, height = 0;
	std::vector<float> distance;
	Vec2 at(float x, float y) const;
};
Coast buildCoast(const Terrain& t, int seaMaterialIndex);
// terrain.gd _build_surface_data: ripple strength clamp(0.25 + wave x 0.65,
// 0.25, 1); surf materials 1; slots without a map material 0.35.
constexpr float DefaultRipple = 0.35f;
float rippleAmount(float wave, bool surf);
// terrain.gd _underwater (the original's bed absorption): a land vertex
// `depth` m under a liquid of alpha a is dimmed by k = depth^2 / (15 (1 - a));
// ambient x max(0, 1 - k), sun x max(0, 1 - Lz^2 k). The vertex stores min(1, k / 4).
float underwaterK(float depth, float alpha);
// The same per cell for a shader: k = depth^2 x bedAbsorption(alpha).
float bedAbsorption(float alpha);
// gfx.gd ei_vertex_colours: the sun on the bed is scaled by
// max(0, 1 - Lz^2 k) (Lz: the light direction's vertical part), ambient by
// max(0, 1 - k). A renderer that lights the albedo once takes the sun's.
float bedLight(float k, float sunUp2);
// The SunUp2 a renderer that lights the bed's albedo once passes to bedLight (CL-486). Godot's bed keeps
// ambient x (1 - k) + sun x N.L x (1 - Lz^2 k): its ambient, most of a deep bed's light, is gone from k = 1,
// and so is the bed under deep water. Taking the sun's factor alone (sunOnly, the port's old raster rule)
// left a deep riverbed lit by the sky: its low triangles showed through the water as hard dark facets.
// So every renderer takes 1 - k; sunOnly keeps Lz^2 (-EIBedSunOnly) for comparison.
float bedSunUp2(float sunZ, bool sunOnly);
// light_code ei_draw_colour: the water's per-vertex wave specular s (display
// bytes) is added to the lit display colour, clamp(srgb(albedo) x d + s), with
// d the original diffuse min(max([ambient], [sunlight] x N.L), 1). Returns the
// linear light that s adds there (on dark night water many times pow(s, 2.2)).
float waveSpecularLinear(float albedoLinear, float d, float s);

// The shore and depth: vertical depth = view-ray thickness x |view dir z|;
// alpha fades in over 0.25 m (swamp 0.55 m) of it.
constexpr float ShoreFade = 0.25f, SwampShoreFade = 0.55f;
float verticalDepth(float thickness, float viewDirZ);
float shoreFade(float depth, bool swamp);
// Fresnel (WATER_FX_SHADER fres): 0.02 + 0.98 (1 - |n.v|)^5. A negative cosine
// is the back face, not grazing incidence.
constexpr float FresnelF0 = 0.02f, FresnelPower = 5.0f;
float fresnel(float nDotV);

// Ripple normals: two drifting normal maps, (a x 0.6 + b x 0.4) x ripple x
// 0.35 added to the surface normal's horizontal part (swamp ripple 0.18).
// They drive only the reflection and glints, never the diffuse light.
struct NormalLayer {
	float scale;  // UV per metre
	Vec2 drift;   // UV per second
	float weight;
};
constexpr NormalLayer RippleA{0.055f, {0.010f, 0.006f}, 0.6f};
constexpr NormalLayer RippleB{0.13f, {-0.008f, 0.012f}, 0.4f};
constexpr float RippleGain = 0.35f, SwampRipple = 0.18f;
// gfx.gd noise(): seamless 256 px simplex-smooth textures (wave_a / wave_b are
// normal maps of that bump strength; foam is greyscale).
struct NoiseSpec {
	int size;
	float frequency;
	int octaves;
	float bump;  // 0: not a normal map
};
constexpr NoiseSpec WaveANoise{256, 0.018f, 4, 5.0f};
constexpr NoiseSpec WaveBNoise{256, 0.03f, 3, 4.0f};
constexpr NoiseSpec FoamNoise{256, 0.03f, 4, 0.0f};

// Liquid tiles: the enhanced water shows each 2 x 2 m tile's average colour
// (terrain.gd WATER_TILE_COLOUR, the code's bit 16), cross-faded with its
// neighbours over a foam-noise wobble (foam at plane x 0.5 x 0.23 and + (0.37,
// 0.61), - 0.5, x 0.9 tiles); tileBlend is the neighbour weight per axis at
// the wobbled position's in-tile fraction q.
constexpr uint32_t TileColourBit = 1u << 16;
constexpr float TileWobbleScale = 0.23f, TileWobble = 0.9f;
float tileBlend(float q);
// The average colour of each liquid tile (RGBA8, sRGB bytes, width x height tiles):
// the mip of the vertically packed atlases where a tile is one texel, as tile_sample
// reads it. No material colour: in the original that is only E and the wave specular
// (terrain.gd). Empty tiles take the nearest liquid's, so bilinear filtering never
// pulls in black at a shore.
struct TileColours {
	int width = 0, height = 0;
	std::vector<uint8_t> rgba;
};
TileColours tileColours(const Terrain& terrain, const Image& packedAtlases);

// Swamp (WATER_FX_SHADER swamp branch): no atlas, a depth-absorbing green
// body. Sediment from two foam samples (broad at plane x 0.023, eddy at x 0.071)
// also scales ripples x mix(1.05, 1.9, sediment).
constexpr NormalLayer SwampBroad{0.023f, {0.0006f, -0.0004f}, 0.7f};
constexpr NormalLayer SwampEddy{0.071f, {-0.001f, -0.0007f}, 0.3f};
float swampSediment(float broad, float eddy);
float swampRippleScale(float sediment);
struct Body {
	Rgb colour;  // linear
	float alpha = 0;
};
// Body colour mix(shallow, deep, 1 - exp(-depth mix(0.6, 0.9, s))) in linear
// light; alpha (0.72 + 0.25 (1 - exp(-1.8 depth))) x shore.
Body swampBody(float depth, float sediment);
// water_sky_colour: saturated blue sky turns olive over the bog.
Rgb swampSky(const Rgb& sky);

// Breaking surf (surf materials, not swamps): two foam samples, plane x 0.32
// drifting (0.015, -0.01) and x 0.7 drifting -(0.01, 0.02); the colour goes
// to 0.85 grey and alpha to 0.9 by foam x 0.7.
constexpr NormalLayer SurfA{0.32f, {0.015f, -0.01f}, 0.6f};
constexpr NormalLayer SurfB{0.7f, {-0.01f, -0.02f}, 0.5f};
constexpr float FoamGrey = 0.85f, FoamAlpha = 0.9f, FoamMix = 0.7f;
float surfFoam(float a, float b, float depth, float surf);

// rain_rings: one expanding ring per 0.8 m cell (nine taps), 0.85 cycles/s;
// returns the EI slope (x, y) and the crest (z). pixelWidth: the projected
// size of a pattern unit (max |d plane / d screen| x 1.25).
Vec3 rainRings(const Vec3& p, float now, float pixelWidth);
// The rings' weight (rain x exposure x resolution): exposure fades over 0.08 ..
// 0.40 m of rain cover above the surface, resolution over 0.25 .. 0.6 pixels.
float rainWeight(float rain, float coverAboveSurface, float pixelWidth);
constexpr float RainSlope = 0.28f, RainCrest = 0.12f;

// Reflection weight: Fresnel + max(min(|rain slope| 0.6, 0.18), rain crest);
// a swamp at least mix(0.03, 0.055, sediment). The scene reflection's floor is
// min(fresnel x mix(2, 6, mirror), mix(0.2, 0.35, mirror)) (mirror: 1 for the
// Mirror option, 0 Natural); its normal uses ripples x mix(1, 0.25, mirror).
float reflectionWeight(float fres, float rainSlopeLength, float rainCrest, bool swamp, float sediment);
float sceneReflectionFloor(float fres, float mirror);
float mirrorRippleScale(float mirror);
// reflection_over_sky: sky and scene radiance blended with their strengths
// (scene rgb, a coverage); returns rgb and the resulting weight.
std::array<float, 4> reflectionOverSky(const Rgb& sky, float weight, const std::array<float, 4>& scene, float minimumWeight);
// The final weight: w x (1 - foam) x shore, a swamp capped at 0.45.
float finalReflection(float w, float foam, float shore, bool swamp);
constexpr float SwampReflectionCap = 0.45f;

// Sun glint: linear(min(sun, 1)) x 0.4 x 20 / 255 x max(n.h, 0)^900 x (1 -
// foam) x shore (swamp x 0.4), only with the sun above the horizon (the
// original vertex specular cap; never reaches bloom).
constexpr float GlintPeak = 0.4f * 20.0f / 255.0f, GlintPower = 900.0f;
float glint(float nDotH, float foam, float shore, bool swamp, bool sunUp);

// The composition (alpha-blended): A = 1 - (1 - a)(1 - w); albedo = body x k,
// k = (1 - w) a / A; emission = (w R + G) / A; the vertex specular x k (0 for
// swamps and lava).
struct Composite {
	float alpha = 0, albedoScale = 0, emissionScale = 0;
};
Composite compose(float a, float w);

// Lava: a crust heated by three foam samples; opaque, without the native vertex specular. GitHub #237: it lies on
// the wave-free position (it sways with the vertex waves, as the original's tile texture) and churns in place: the
// n1 and grain layers drift by -LavaChurn x t, the eddy by -0.5 x, n2 by +1.5 x, so the plane does not slide one way
// (the remake drifted it all by -(0.24, 0.16) m/s; the original's lava has no texture motion).
constexpr Vec2 LavaChurn{0.06f, 0.04f};
constexpr float LavaEddyChurn = -0.5f, LavaN1Churn = -1.0f, LavaN2Churn = 1.5f, LavaGrainChurn = -1.0f;
constexpr float LavaEddyScale = 0.04f, LavaEddyWarp = 0.035f, LavaN1Scale = 0.045f;
constexpr float LavaN2Scale = 0.11f, LavaGrainScale = 0.48f, LavaGrainWarp = 0.08f;
constexpr Vec2 LavaN2Drift{0.003f, 0.002f};  // subtracted, UV per second
float lavaHeat(float n1, float n2, float grain);
struct LavaShade {
	Rgb albedo, emission;
};
// albedo = tile x mix(0.08, 0.25, heat); emission = tile x mix(0.08, 3.8,
// heat^2) x (1, 0.75, 0.55) + (1, 0.35, 0.05) x heat^4 x 1.8.
LavaShade lavaShade(const Rgb& tile, float heat);

// object_water.gd: the stst101 fountain's pool00 basin (texture case-
// insensitive) splits off its horizontal water triangles (|dz| < 0.001) whose
// UVs all lie in the atlas's lower left (u < 0.37, v > 0.37). They use the
// water shader with a fixed teal body, ripple 0.65, alpha 1, no vertex waves,
// no swamp, no Mirror and full rain exposure.
bool basinWater(const std::string& templ, const std::string& texture);
bool basinTriangle(const Vec3& a, const Vec3& b, const Vec3& c, const Vec2& ua, const Vec2& ub, const Vec2& uc);
// object_water.gd attach: the part's mesh in two on its whole vertex list, the stone (every other triangle) and the
// basin water (basinTriangle). The map's first build and its later chunk rebuilds both split through this.
struct BasinSplit {
	FigMesh stone, water;
};
BasinSplit splitBasin(const FigMesh& mesh);
constexpr Rgb PoolTint{0.12f, 0.38f, 0.36f};  // sRGB
constexpr float PoolRipple = 0.65f;

// ------------------------------------------------------------ CURRENT ----
// water_current.gd: the mean surface flow on the global (sectorsX x 32 + 1) x
// (sectorsY x 32 + 1) vertex grid, independent of the wave phase.
constexpr float BuriedTolerance = 0.05f;
constexpr int Conflict = -2;  // a vertex with contradictory liquid copies
struct CurrentGrid {
	int width = 0, height = 0;
	std::vector<float> base;    // rest surface (EI z), +inf none
	std::vector<int> owners;    // material, -1 none, Conflict
	std::vector<float> ground;  // the bed (Terrain::heights)
	int conflicts = 0;
};
// _init: the 9 vertices of each liquid tile; admitted are clear (liquid ground
// not 13 / 14 / 255), non-lava, non-sea materials of type 2 or 3 with E 0.
CurrentGrid currentGrid(const Terrain& t, const std::array<bool, Materials>& lava);
// build_script: per vertex (downhill EI x, downhill EI y, bend, valid). The
// remake stores (x, -y) (Godot x / z); levels are SetWaterLevel offsets per material.
std::vector<float> buildCurrent(const CurrentGrid& g, const std::vector<float>& levels);
std::vector<float> buildCurrent(int width, int height, const std::vector<float>& rest, const std::vector<int>& material,
	const std::vector<float>& bed, const std::vector<float>& levels);
// difference: the central difference, else the one-sided one, else 0.
float difference(float centre, float left, float right);
// sample: the bilinear, clamped grid fetch at EI (x, y): (flow x, flow y, bend);
// zero off the grid or without values.
Vec3 sampleCurrent(const std::vector<float>& values, int width, int height, float x, float y);
// velocity: current x min(0.5 + 2.5 s, 4) x smoothstep(0.015, 0.08, s) / s, s = |current|.
Vec2 riverVelocity(const Vec2& current);
// terrain.gd river_phase: (seconds / 0.9) mod 1.
constexpr float RiverPeriod = 0.9f;
float riverPhase(float seconds);
// water_current_shader.gd river_surface: ripple normals advected along the
// flow in two cross-faded phases (phase, phase + 0.5; the second sampled at
// plane + (3.7, 1.9)); still water keeps the drifting ripples x (1 - running).
struct RiverDetail {
	float running = 0;   // 0 still .. 1 running water
	float widening = 0;  // mip footprint growth (bend x gain x 0.9 x fold)
	Vec2 shift;          // EI metres per phase
	float weightB = 0;   // mix(A, B, weightB)
	float phaseA = 0, phaseB = 0;
};
RiverDetail riverDetail(const Vec3& flow, float riverPhaseValue, bool swamp);
// river_normals: the plane-space offset and footprint of one phase's layer.
Vec2 riverOffset(const RiverDetail& d, float phase);
float riverFootprint(const RiverDetail& d, float phase);
constexpr Vec2 RiverOffsetB{3.7f, 1.9f};

// ----------------------------------------------------------- CAUSTICS ----
// water_caustics.gd: a conservative bed mask per 2 x 2 m tile; each texel is
// (lowest surface - drop, material, highest surface + drop, valid).
struct CausticBed {
	int width = 0, height = 0;
	std::vector<std::array<float, 4>> texels;
	int tiles = 0, admitted = 0;
};
// The tile ring a material needs and its wave drop: wave = |wave| x 0.3;
// shore materials (type 4) shift 128 / 252 + wave, others 3 wave; ring
// max(1, ceil((1.001 + shift) / 2)); drop 0 for shores, else wave / 4.
int causticRing(const TerrainMaterial& m);
float causticDrop(const TerrainMaterial& m);
// _init: texels whose whole ring is one clear, E-free material.
CausticBed causticBed(const Terrain& t);
// bed_value: (amount, depth) of a texel for a receiver at `height`:
// smoothstep(0.04, 0.25, depth) x exp(-0.45 max(ceiling - height, 0)); depth
// -10000 off the mask. levels: SetWaterLevel offsets per material (64).
Vec2 bedValue(const CausticBed& bed, int x, int y, const std::vector<float>& levels, float height);
// The bed's texels with each material's SetWaterLevel offset folded into the
// surface (x) and ceiling (z), so a shader without level[] reads what
// bed_value reads with it: bedValue(levelledBed(b, l), zeros) == bedValue(b, l).
std::vector<std::array<float, 4>> levelledBed(const CausticBed& bed, const std::vector<float>& levels);
// terrain_bed: the bilinear amount and the deepest depth at an EI point.
Vec2 terrainBed(const CausticBed& bed, const std::vector<float>& levels, const Vec3& p);
// scroll: plane UV offsets (s / 61, s / 83, -s / 97, s / 53) mod 1.
std::array<float, 4> causticScroll(float seconds);
// The pattern: two layers of one cellular texture, plane x 0.13 + scroll.xy
// and rotated (0.8 x + 0.6 y, -0.6 x + 0.8 y) x 0.17 + scroll.zw.
std::array<Vec2, 2> causticUV(const Vec3& p, const std::array<float, 4>& scroll);
// APPLY: the sun's strength is the luminance of the clamped [sunlight] colour
// (it follows the hour through daylight::Lights; at night the moonlight);
// caustics need a sun direction and fade out from 35 to 65 m from the camera
// and on slopes (world normal z 0.6 .. 0.85).
float causticSun(const daylight::Rgb& sunlight);
float causticSunAt(const daylight::Lights& lights, float hour);
float causticAmount(float bedAmount, float normalZ, float sun, float viewDistance, bool sunDirection);
// The receiver colour x (1 + 0.65 min(a + b, 1) x amount).
float causticGain(float a, float b, float amount);
// pattern(): FastNoiseLite cellular, distance2-sub, euclidean, seed 73621,
// frequency 0.035, no fractal; ramp white 0 .. 0.025, black from 0.13; 256 px seamless.
struct CausticPattern {
	int size = 256, seed = 73621;
	float frequency = 0.035f;
	std::array<float, 4> rampOffsets{0.0f, 0.025f, 0.13f, 1.0f};
	std::array<float, 4> rampValues{1.0f, 1.0f, 0.0f, 0.0f};
};
constexpr float CausticStrength = 0.65f;

// -------------------------------------------------------- INTERACTION ----
// water_interaction.gd: visual contacts of visible units wading in water;
// no simulation, saves or packets.
constexpr int MaxUnits = 16, MaxCandidates = 32, RecheckFrames = 8;
constexpr float ContactDistance = 55.0f;  // camera range
constexpr float EnterSeconds = 0.35f, LeaveSeconds = 0.7f, TurnSeconds = 0.22f;
constexpr float TeleportDistance = 2.0f, MovingSpeed = 0.25f, MaxContactSpeed = 6.0f;
constexpr float AdmitTolerance = 0.04f, KnownScore = 0.85f, MaxPause = 0.5f;
struct Contact {
	Vec3 root, position;  // position: root x / y at the surface height
	Vec2 heading{0, -1};  // EI unit vector
	float radius = 0.2f, speed = 0, motion = 0, presence = 0, phase = 0;
};
// A new contact: heading (cos facing, sin facing), radius clamp(figure radius
// x 0.6, 0.06, 1.5), phase (uid x 2.399963) mod tau.
Contact newContact(const Vec3& root, float facing, float figureRadius, int uid);
// advance: presence eases in over 0.35 s; motion in over 0.35 s while moving
// (> 0.25 m/s) and out over 0.7 s; the heading turns with 1 - exp(-dt / 0.22)
// and the speed (cap 6) updates while moving; a jump over 2 m resets them.
void advance(Contact& c, const Vec3& root, float surfaceHeight, float dt);
// water_interaction.gd step: a frame over MaxPause (0.5 s) clears the contact and wave history and the new samples
// start with zero elapsed time, so a stale retained sample never turns into a full wake (AUD-1e4212b). True: the
// caller clears its history; dt is then 0.
bool resumeAfterPause(float& dt);
// step: an unadmitted contact fades presence and motion out over 0.7 s;
// false once its presence is 0 (removed).
bool fadeOut(Contact& c, float dt);
// near_water (broad phase): water in the cell or one of its eight neighbours.
bool nearWater(const Terrain& t, float x, float y);
// _admit: a surface under the root, not lava, the cell's liquid ground not 13
// / 14, and the posed model's vertical extent crossing the surface +- 0.04 m.
bool admitContact(bool lava, int liquidGround, float modelLow, float modelHigh, float surfaceHeight);
// step: candidates sorted by squared camera distance (x 0.85 for a known
// contact), then id; a rejected, unmoved actor is retried on (frame + id) % 8 == 0.
float candidateScore(float distanceSquared, bool known);
bool candidateBefore(float scoreA, int64_t idA, float scoreB, int64_t idB);
bool recheckRejected(float movedSquared, int64_t frame, int64_t id);
// _bind: water_contact_phase = (clock x 4) mod tau.
float contactPhase(float clock);
// water_unit_contact: the summed EI slope (x, y, clamped +-0.35) and foam (z,
// 0 .. 0.8) at a surface point from a ring at each body and a diverging wake
// behind it. With a current (river_flow xy at the point) the height test
// follows its slope and a downstream foam streak is added.
Vec3 unitContact(const Vec3& p, float footprint, const std::vector<Contact>& contacts, float phase,
	const Vec2* current = nullptr, float riverPhaseValue = 0.0f);
// Contacts fade from 30 to 55 m from the camera; not on swamps. Contact foam x
// shore turns the colour and alpha to 0.85 by foam x 0.55.
float contactViewFade(float viewDistance);
constexpr float ContactFoamGrey = 0.85f, ContactFoamMix = 0.55f;

// ---------------------------------------------------- PROPAGATING WAVES --
// gfx_water_waves (water_wave_field.gd, water_wave_shader.gd): a bounded
// visual wave history shared by the admitted contacts, never saved. A 128 x
// 128 window of 0.25 m cells (Godot X / Z, so Unreal x / y in metres) holds
// per cell (height, previous height, trail, mean surface); the domain holds
// (mean surface, river velocity x / z, material + 1, 0 dry). Each 1/30 s step
// is a damped wave equation between compatible neighbours (same material,
// mean surfaces within 0.75 m), the trail advected down the current and
// decaying, both faded within 6 cells of the window's edge; then each source
// pushes the height down over its footprint and raises the trail.
namespace waves {
constexpr int Size = 128, CellsPerMetre = 4, MaxSteps = 8;
constexpr float Cell = 0.25f, Step = 1.0f / 30.0f, Courant = 0.0175f, Damping = 0.955f, TrailDecay = 0.9908f;
constexpr float QuietSeconds = 25.0f;  // no sources this long clears the field
// A source: Godot x / z, body radius, speed x motion (m/s); presence, phase.
struct Source {
	float x = 0, z = 0, radius = 0.2f, speed = 0, presence = 0, phase = 0;
};
Source source(const Contact& c);  // EI -> Godot x, -y
// _domain per original metre cell: the mean surface, its slope (Godot x / z),
// the river velocity (Godot x / z) and the material (-1 dry).
struct DomainCell {
	float height = 0, slopeX = 0, slopeZ = 0, flowX = 0, flowZ = 0;
	int material = -1;
};
// The admitted liquid of EI cell (cx, cy): liquid ground not 13 / 14 / 255,
// a type 2 / 3, non-emissive, non-lava material and a surface 0.04 m above
// the ground. The port keeps one surface height per metre (Terrain::water),
// so the slope is the central difference of compatible neighbours. `flow`:
// the current per grid vertex (buildCurrent), or null.
DomainCell domainCell(const Terrain& t, const std::array<bool, Materials>& lava, const std::vector<float>* flow, int cx, int cy);
using DomainFn = std::function<DomainCell(int eiCellX, int eiCellY)>;
struct Field {
	std::vector<float> state, domain;
	int originX = 0, originZ = 0;  // wave cells, Godot X / Z
	bool valid = false;
	double clock = -1, quietSince = -1;
	float accumulator = 0;
	int stepsDone = 0, domainBuilds = 0;
	// water_wave_field.gd _levels / _flow_build: the material levels and the current build the domain was sampled
	// from. `follow` before `advance`: changed levels (a flood) clear the field, so no old-level history survives;
	// a new current rebuilds the domain and keeps the history (AUD-2f86e83).
	std::vector<float> levels;
	int flowBuild = -1;
	bool domainStale = false;
	void follow(const std::vector<float>& materialLevels, int currentBuild);
	void clear();
	// advance: true when the state changed (upload it). `centre` is the
	// nearest source's Godot x / z; the window recentres when it is 16 cells off.
	bool advance(double seconds, float centreX, float centreZ, const std::vector<Source>& sources, const DomainFn& sample);
	void buildDomain(const DomainFn& sample);
};
// shifted: both heights and the trail moved by whole cells; zero outside.
std::vector<float> shifted(const std::vector<float>& previous, int dx, int dz);
bool compatible(const std::vector<float>& domain, int a, int b);
// solve: `steps` steps ending at `seconds`; origin in Godot metres. Empty on bad input.
std::vector<float> solve(const std::vector<float>& previous, const std::vector<float>& domain, const std::vector<Source>& sources,
	float originX, float originZ, int steps, double seconds);
// water_propagating_wave at a texel: the slope -gradient over 0.5 m clamped
// to +-0.3 and the trail foam x 0.22, x the mean-height match
// 1 - smoothstep(0.35, 0.7, |y - mean|) x the footprint fade 1 - smoothstep(0.25, 0.8, footprint).
float levelMatch(float y, float mean);
float footprintFade(float footprint);
}  // namespace waves

// GitHub #236: the original's animated liquid tiles. game.exe 0x6c1bc0 builds, per liquid tile whose code is in
// Terrain::animatedTiles, an entry starting at rand() % frames. 0x6c3e40 runs from the map tick 0x6cb1a0 (one
// waves::Tick, the wave phase's step). On every TileAnimEvery-th tick it moves each entry to (frame + 1) % frames and
// gives its 9 vertices tile code + frame of the same atlas. An entry of a ground type whose TileAnimSpeed is below
// 1000 leaves frame 0 only when rand() % 1000 + 1 <= speed (type 14: speed 5). The original's random table is
// not reproduced: the start frames and pauses use their own generator.
constexpr std::array<int, 16> TileAnimSpeed{1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000, 1000,
	1000, 1000, 5, 9};  // game.exe 0x796954, by the tile's ground type (Terrain::tileTypes)
constexpr int TileAnimEvery = 3;
struct TileAnim {
	int width = 0, height = 0;          // tiles, as Terrain::waterTile
	std::vector<int32_t> cells;         // the animated tiles' indices in waterTile
	std::vector<uint8_t> frame, frames, place;  // per entry: shown frame, frame count, the tile's place (code & 63)
	std::vector<int16_t> speed;
	uint32_t random = 1;
	int steps = 0, moved = 0;           // diagnostics: steps run, frames moved
	bool empty() const { return cells.empty(); }
};
TileAnim tileAnim(const Terrain& terrain, uint32_t seed);
// One map tick (its count since the map started); true when a frame changed.
bool stepTileAnim(TileAnim& anim, int mapTick);
// Two bytes per tile, width x height: the frame and the tile's place in its atlas (code & 63), 0 0 for still tiles.
std::vector<uint8_t> tileAnimTexels(const TileAnim& anim);

// SetWaterLevel moves one liquid material (terrain.gd set_water_offset):
// a sector's water mesh in parts by material (a triangle takes its first
// vertex's), sorted by material; and the 1 m cells whose liquid tile has the
// material (terrain.gd water_cells), whose level becomes base + offset.
std::vector<std::pair<int, MeshArrays>> byMaterial(const MeshArrays& water);
std::vector<int> levelCells(const Terrain& t, int material);
void applyLevel(Terrain& t, const std::vector<float>& base, const std::vector<int>& cells, float offset);

}  // namespace ei::water
