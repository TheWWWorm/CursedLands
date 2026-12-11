// The remake's graphics-option rules (game/gfx.gd, game/fx/contact_shadows.gd,
// ui/camera_depth_of_field.gd) as engine-independent values for the Unreal
// port's equivalents. All of them are remake enhancements, not the 2000
// renderer; the port shows them as with every option at its maximum.
#pragma once

#include "EIFormats.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ei::gfx {

// gfx.gd FAR_CLIP / FAR_VIEW / FAR_VIEW_FOG: the original's 100 m far plane, or
// with gfx_far_view the far plane at 260 m and the fog stretched from
// fogStart x 1.4 to it (fog_range).
constexpr float FarClip = 100.0f;
constexpr float FarView = 260.0f;
struct FogRange {
	float start = 0, end = 0;
};
FogRange fogRange(float fogStart, bool farView, bool cave);

// gfx.gd sun_day / sun_warm of the [sunlight] colour (0..1 RGB).
float sunDay(float r, float g, float b);
// gfx_sky's disc at the light (sky.gd: the sun's SunCol x 4 over
// smoothstep(0.99965, 0.9999, mu) by day, the moon's (0.95, 0.97, 1) x 1.4
// over smoothstep(0.99955, 0.99975, mu) by night), as the remake's ray-traced
// water reflections see it. UE draws its reflection as the unshadowed sun
// fill's specular: a source of the disc's diameter (where the smoothstep is
// a half) whose specular scale carries the disc's energy, the luminance of
// pow(base + disc, 2.2) - pow(base, 2.2) over the disc's solid angle
// 2 pi (1 - (a + b) / 2), in units of full light / pi. `base` is the sky
// colour behind the disc (display 0..1); `lightLuminance` the fill's linear
// colour luminance x its share of full light. 0 scale for a dark light.
// DiscMirrorGain: the remake's water weighs a ray-traced reflection by
// min(fres x mix(2, 6, mirror), mix(0.2, 0.35, mirror)) (mirror 1 at
// gfx_water_reflections >= 2), several times UE's water Fresnel (F0 0.02);
// 3 matched the moon patch on zone1's route at 22:00 (brightest 5 %: remake
// 0.054, UE 0.027 at gain 1, water around it 0.013).
constexpr float DiscMirrorGain = 3.0f;
struct DiscLight {
	float specularScale = 0.0f;
	float sourceAngle = 0.0f;  // degrees
};
DiscLight discLight(const std::array<float, 3>& base, const std::array<float, 3>& sun, bool night, float lightLuminance);
float sunWarm(float r, float b);
// update_volumetric: the gfx_volumetric mist's density (Godot units, per metre):
// thicker at dawn / dusk and a little at night, thin at noon; caves + 0.0015.
float mistDensity(float r, float g, float b, bool cave);
// setup_volumetric: the mist's fixed look.
constexpr float MistAnisotropy = 0.55f;
constexpr float MistLength = 140.0f;  // metres
constexpr std::array<float, 3> MistAlbedo = {0.9f, 0.92f, 0.95f};
// game.gd _update_daylight: each frame the mist's albedo becomes the fog
// colour (env.fog_light_color, sRGB) halfway to white, replacing MistAlbedo.
std::array<float, 3> mistAlbedo(const std::array<float, 3>& fog);
// TORCH_FOG: fire lights scatter this much more in the mist (gfx_torch_glow).
constexpr float TorchFog = 8.0f;
// gfx.gd torch_fog_energy: a fire or spell light's scattering in the mist, TorchFog with the option, else the usual 1.
inline float torchFog(bool glow) { return glow ? TorchFog : 1.0f; }
// gfx.gd torch_halo / HALO_SHADER (gfx_torch_glow): an additive camera-facing
// quad of clamp(radius x 0.9, 2.5, 9) m round a fire or spell light, alpha
// (1 - r)^1.8 of the centre distance, strength 0.55 (x FIRE_HALO and the
// flutter for an enhanced fire), soft within 1.5 m of the geometry behind and
// shown by night only: 1 - smoothstep(0.45, 0.78, mean sun colour).
constexpr float HaloStrength = 0.55f;
constexpr float HaloSoftness = 1.5f;  // metres
float haloSize(float radius);
float haloNight(float r, float g, float b);

// The remake's local lights (attenuation 0, energy 1, the original falloff
// 1 - d^2 / r^2) as Unreal non-inverse-squared lights of exponent 1. The
// engine applies no unit conversion to those: the unitless intensity is the
// illuminance at the centre, times (1 - d^2 / r^2). So a light at the sun's
// intensity gives the original's full light there. (An earlier eye
// calibration, 64 x, made the hero light 64 times the remake's at night.)
constexpr float FlatLightGain = 1.0f;
// game.gd _update_hero_lights: every unit a player controls carries a light 2 m over it. Its colour and radius
// are the original CD 1.06 installer's registry values (Options\Hero Light R/G/B 216, 216, 116, Radius 5; GitHub
// #280/#285, owner decision Q-17 2026-11-24), which the disc release ran with; game.exe's built-in defaults
// (0x458d00: 255, 236, 170, radius 10) only apply where no installer wrote them (the GOG release). The original
// lights the ground through the max of the diffuse colour, so the white noon sun hides it. Unreal adds lights, so
// it shows what it adds over the day's light (mapLightOver, mapLightReach).
constexpr float HeroLightR = 216 / 255.0f, HeroLightG = 216 / 255.0f, HeroLightB = 116 / 255.0f;
constexpr float HeroLightRadius = 5.0f, HeroLightHeight = 2.0f;
// light_code: a mapped light is d = max(d, light), so by day it shows only above max(ambient, sun x up) on level
// ground. The engine adds lights: added whole, the menu's two white lamps made the tufts round them 3 x too bright
// at noon. What it adds, linear, per channel: lin(max(light, day)) - lin(day). A warm lamp at noon stays warm.
std::array<float, 3> mapLightOver(const std::array<float, 3>& light, const std::array<float, 3>& sun, const std::array<float, 3>& ambient, float up);
// And how far: light x (1 - x^2 / r^2) x f beats the day's light out to this distance. gfx.gd _wrap_term: figures have
// f = n.l from a light at this height; a cave's land, the one land still on engine lights, wraps (f 1, height 0).
float mapLightReach(const std::array<float, 3>& light, const std::array<float, 3>& sun, const std::array<float, 3>& ambient, float up, float radius, float height);
// gfx.gd update_pass_lights: the lights that reach nearest to the focus, at most four. Indices into `lights`.
struct PassLight { Vec3 pos; float range = 0.0f; };
std::vector<int> passLights(const std::vector<PassLight>& lights, Vec3 focus);
// gfx.gd swaps a pass light in one frame: as the view scrolls the land under it jumps, in Godot too. The shader has four
// places. Here a place keeps its light while it is chosen; one no longer chosen fades out over PassFade, and a newly chosen
// light takes the first empty place and fades in over the same. A share scales the light's colour.
constexpr float PassFade = 0.2f;
struct PassPlace {
	int light = -1;     // the light's index in this step's list
	int64_t key = -1;   // its identity across steps
	float share = 0.0f;
};
// keys: each listed light's identity (a map light's record, a hero's light). A place follows its key, so a light
// list that shrinks or reorders (a hero died) neither hands a place's share to another light nor moves it there
// (AUD-78b05c6: places kept list indices); a place whose key is gone is cleared. chosen: indices into the list.
void stepPassPlaces(std::array<PassPlace, 4>& places, const std::vector<int64_t>& keys, const std::vector<int>& chosen, float dt);
// The same with each light's index as its key (a list that never changes order).
void stepPassPlaces(std::array<PassPlace, 4>& places, const std::vector<int>& chosen, float dt);

// camera_depth_of_field.gd pitch_factor: the far-field lens fades in from a
// 50 degree camera depression down to 25 (smoothstep). STRENGTH 0.2.
float dofPitchFactor(float depressionDegrees);
constexpr float DofStrength = 0.2f;

// contact_shadows.gd: a blob of diameter max(0.9, figure radius x 2.6) m,
// alpha 0.55, radial gradient 1 -> 0.55 at 45 % -> 0 at the rim.
constexpr float ContactAlpha = 0.55f;
float contactSize(float figureRadius);
// The blob texture's alpha at a distance d (0 centre, 1 rim) from the centre.
float contactFalloff(float d);

// clouds.gd / cloud_volume.gd (gfx_clouds Volume): the layer from 2200 to
// 5800 m; coverage 0.62 fair (Ingos 0.55, Suslanger 0.45) towards 0.88 in
// rain or snow; daylight fades in 4-6 h and out 18-20 h; the drift speed
// 10 + 6 x wind force + 10 x storm (m/s), storm = max(rain, snow x 0.8).
constexpr float CloudBase = 2200.0f, CloudTop = 5800.0f;
float cloudCoverage(const std::string& allod, float rain, float snow);
float cloudDaylight(float hour);
float cloudStorm(float rain, float snow);
// AUD-ac192ee: path_trace_sky.gd overcast (game.gd passes the cloud storm while pt_mode is on): rain closes the sky,
// so the sampled light's palette loses energy before it is shared: in linear light the ambient goes to 65 % and the
// sun to 14 % at full storm, weighted by how much day the [sunlight] colour shows (sunDay); none in a cave.
// Display (sRGB) colours in and out.
struct OvercastLight { std::array<float, 3> ambient, sun; };
OvercastLight overcast(const std::array<float, 3>& ambient, const std::array<float, 3>& sun, float storm, bool cave);
// The engine cloud under a storm: its storm density weight (the stock material
// goes opaque at 1) and the sun's cloud shadow on the ground, so the overcast
// keeps the remake's grey daylight instead of blacking out.
float cloudStormWeight(float storm);
float cloudShadowOnSurface(float storm);
float cloudSpeed(float windForce, float storm);

// particle_system.gd LIT_TYPES / GLOW_TYPES: gfx_lit_particles tints only the
// matter (blood, poison clouds, stench) by min(1, ambient + sun) per channel;
// the self-lit glow types are boosted 1.35 x for the bloom. Others unchanged.
constexpr float GlowBoost = 1.35f;
bool litParticle(int type);
bool glowParticle(int type);
// particle_system.gd _apply_material_options: a glow type's gain is GlowBoost with gfx_bloom on, else 1; the
// campfire (0x2001) keeps 1 while gfx_firelight is on, as its atlas already has a bright yellow core and more
// gain clips the painted flame into a flat yellow shape (CL-123).
float particleGain(int type, bool bloom, bool firelight);
std::array<float, 3> particleTint(const std::array<float, 3>& ambient, const std::array<float, 3>& sun);
// gfx.gd heat_haze: a 1 x 2 upright quad (scaled 0.6 + size x 0.8) 0.3 m
// over a fire, bending the picture behind it.
float hazeWidth(float fireSize);

// The lightning strike's soft flash (gfx_sky, fx/particle_system.gd
// _flash_light / _update_flashes): the 80 m white light at the bolt's middle
// rises over 0.05 s to 0.55 (the original's sRGB level) and decays by
// exp(-t / 0.12 s) from the script's delete (or the light's own 6 ticks); the
// sky mixes to FlashSky by FlashSkyNear at the camera .. FlashSkyFar from 300 m.
constexpr float FlashPeak = 0.55f, FlashAttack = 0.05f, FlashDecay = 0.12f, FlashMaxSecs = 2.0f;
constexpr float FlashSkyNear = 0.4f, FlashSkyFar = 0.12f, FlashRadius = 80.0f;
constexpr int FlashTicks = 6;
constexpr std::array<float, 3> FlashSky = {0.78f, 0.82f, 0.9f};
struct Flash {
	float t0 = 0.0f, rel = -1.0f, life = FlashTicks * 0.055f, sky = FlashSkyFar;
	// gfx_sky off (_flash_light's `not soft`): the original's hard light, full until the script's delete or its own
	// ticks, then gone; no sky brighten.
	bool hard = false;
};
// A flash started at `now` `dist` metres from the camera (dist < 0 unknown).
Flash startFlash(float now, float dist);
// The original's hard flash started at `now`.
Flash hardFlash(float now);
// Its envelope k (0..1) at `now`; < 0 once it is over (drop the light).
float flashLevel(Flash& f, float now);
// The light's level (FlashPeak x k) as linear energy, as Gfx.light_code reads it.
float flashEnergy(float k);
// The flash's light energy at level k: flashEnergy, or the original's 1 for a hard one.
inline float flashLight(const Flash& f, float k) { return f.hard ? 1.0f : flashEnergy(k); }

// The water ripple normals (EIFormats_water WaveANoise / WaveBNoise): the
// remake bakes Godot FastNoiseLite textures, which no other engine reproduces,
// so the port bakes a tileable fbm value noise of the same size, frequency
// (rounded to whole lattice cells across the tile) and octaves, its height x
// bump as a tangent-space normal map (RGB, 128 128 255 flat) with the 0..1
// height in alpha (the terrain's MacroNoise puddle field, EIFormats_surface).
int noiseCells(int size, float frequency);
Image noiseNormalMap(int size, int cells, int octaves, float bump, uint32_t seed);

// The caustic pattern (EIFormats_water CausticPattern: FastNoiseLite
// cellular distance2-sub, frequency 0.035 over 256 px, ramp white to 0.025,
// black from 0.13): a tileable Worley F2 - F1 field over `cells` jittered
// cells (normalised by the cell size), ramped to grey (RGB, A 255).
Image cellularPattern(int size, int cells, uint32_t seed);
float causticRamp(float f2MinusF1);

// Two-sided figure lighting. The original lights figures per vertex with the
// stored normal whatever the triangle's facing, under a max(ambient, sun)
// floor (Gfx.light_code), so many leaf cards (nafltr*) store normals on the
// back of their faces. A per-pixel two-sided shader flips the normal by the
// facing instead, which turns such cards away from the sun and the sky (black
// canopies). Flips each vertex normal that opposes the area-weighted normal
// of its triangles to the convention of closed meshes (rocks, houses): in
// remake index order the outward face normal is -(b - a) x (c - a). Vertices
// whose faces cancel (|sum| below `minAgreement` of their area) are kept.
// Returns the number of flipped normals.
// The dome-mode sky light (a scene capture of the sky dome, which a real-time
// capture does not draw). A capture stalls the GPU for tens of milliseconds, and it
// sees one flat ambient colour, so between captures a per-channel tint gives the
// same light. Recaptured on the first colouring, and then only when a channel of
// the ambient (linear) leaves what the tint can carry: past `most` times the
// captured value, under `least` times it, or rising from nothing.
bool skyRecapture(int captures, const std::array<float, 3>& captured, const std::array<float, 3>& now, float most = 1.9f, float least = 0.25f);
// USkyLightComponent keeps its colour in 8 bits and clamps it at 1, so a tint cannot
// brighten. The capture is taken this many times too bright and the tint starts from
// its inverse, which leaves room for the ambient to rise up to `most`.
constexpr float SkyCaptureHeadroom = 2.0f;
inline float skyTint(float ambient, float captured) {
	const float ratio = captured > 0.0f ? std::min(std::max(ambient / captured, 0.0f), SkyCaptureHeadroom) : 1.0f;
	return ratio / SkyCaptureHeadroom;
}

int alignNormals(const std::vector<Vec3>& positions, std::vector<Vec3>& normals, const std::vector<uint32_t>& indices,
	float minAgreement = 0.1f);

// camera_rig.gd shake / _shake_tick: a shake at EI xy (p2 duration in
// seconds, amp metres, decay per tick) is ignored 20 m or more from the
// camera and fades linearly from 8 m; each lifts the camera by
// exp(-decay t) cos(pi / 2 x t x 0.26666668) amp at age t ticks (55 ms),
// summed, until t reaches p2 x 30. Held / scripted views add nothing.
struct CameraShake {
	float t = 0, duration = 0, amp = 0, decay = 0;
};
// The amplitude at a camera distance, 0 when out of reach.
float shakeAmplitude(float distance, float amp);
// Appends the shake unless it is out of reach; returns whether it did.
bool addShake(std::vector<CameraShake>& shakes, float distance, float p2, float amp, float decay);
// The lift now, then every shake ages by dt / 0.055 ticks (expired ones go).
float advanceShakes(std::vector<CameraShake>& shakes, float dt);

// scene_raytrace.gd (rt_shadows, outside path tracing): the sun's soft shadow
// with the solar disc's half-angle 0.00465 rad, and _collect_lights: the
// shown, lit, non-negative point lights whose reach comes within Scene.RADIUS
// 96 m of the camera (distance to the centre less the range, 0 inside it),
// nearest first and by id on ties; the first 7 trace their shadows, each at
// least 4 cm across (max(light_size, 0.04)).
constexpr float RayShadowRadius = 96.0f;
constexpr int RayShadowLimit = 7;
constexpr float RaySunHalfAngle = 0.00465f;
// arena_pve_field.gd _build_stage: the arena's sun is its own light at rotation (-52, -35, 0), not the
// hour's. Towards the sun in EI metres (x, y, up): basis.z, with Godot's z as -y.
std::array<float, 3> arenaToSun();
// Godot's raster light_code from the engine's sum of sky and sun, for the arena and every Lumen world. Level ground
// is lin(d), d = max(ambient, sun x up), and its shadow lin(d x shadow) (mix(0.5, 1, 1 - shadow_opacity): 0.575 in the
// arena, opacity 0.85; 0.5 in the zones), in the same hue: the sky carries the shadow (display value) and the sun
// the rest. Faces turned from the sun show lin(ambient) unoccluded, more than that sky: figures take the difference
// as emission (fill). Land keeps shadow on its back faces, figures do not (light_code's facing guard).
struct ArenaLight {
	std::array<float, 3> sun{}, skyDisplay{}, fill{};
};
ArenaLight arenaLight(const std::array<float, 3>& sun, const std::array<float, 3>& ambient, float up, float shadow = 0.575f);
// CL-576: whether the figures take the raster light above (MPC_EIArena Fill, ToSun, SunLight, AmbientLight). The arena's
// scene keeps its raster sun and sky in every mode, but under a traced mode (lightingMode > 0) its figures are left to
// the tracer, as the campaign's are: the raster fill on top of the traced light made them look flat (fullbright).
inline bool figuresRasterLit(bool rasterLit, bool arenaScene, int lightingMode) { return rasterLit && !(arenaScene && lightingMode > 0); }
// shadow_blur 1.8 on an orthogonal map: about a quarter metre on the snow under a tree. Degrees of disc.
constexpr float ArenaSunSourceAngle = 8.0f;
constexpr float ArenaShadow = 0.575f;
// Godot's TONE_MAPPER_FILMIC (renderer tonemap_filmic) at white 1, the arena's curve.
float arenaFilmic(float linear);
constexpr float RayLightMinSize = 0.04f;
struct RayLight {
	int64_t id = 0;
	Vec3 pos;
	float range = 0, energy = 0;
	bool shown = true;
};
// The ids of the shadow-tracing lights, in the remake's order.
std::vector<int64_t> rayShadowLights(const std::vector<RayLight>& lights, Vec3 focus, int limit = RayShadowLimit);

// local_lighting.gd's shadow budget, which keeps a shadow from popping as the view scrolls: a light is chosen only while
// its reach is in view and it stands within 65 m of the camera (4 m more once chosen), keeps its place for 2 s, and after
// that a rival must score 1.25 x better. A light leaving the selection fades over 0.4 s and holds its place until it has;
// its replacement waits, so the budget is never exceeded. A light that stops being eligible goes at once.
constexpr float ShadowScan = 0.25f, ShadowHold = 2.0f, ShadowFade = 0.4f, ShadowHysteresis = 1.25f;
constexpr float ShadowDistance = 65.0f, ShadowDistanceMargin = 4.0f;
constexpr int ShadowLavaLimit = 2;
// local_lighting.gd SHADOW_LIMIT: conventional shadows for 4 fire and lava lights. The 7 traced ones are scene_raytrace.gd's,
// which runs only with rt_shadows on (default off) or under path tracing; under Lumen with rt_shadows off the port traced
// 7 anyway, each with a full-view NRD pass (0.4 ms in zone10 for one light).
constexpr int RasterShadowLimit = 4;
// game.gd: the sun's shadow is a 4-split cascaded map to 220 m (SHADOW_PARALLEL_4_SPLITS, directional_shadow_max_distance).
// Under Lumen the port drew it as a virtual shadow map: 0.6 to 0.7 ms more GPU in zone10 and zone1 at 1440p, stills within
// 2 levels (records/pt-performance-2026-11-05.md, "Cascaded sun shadows under Lumen").
constexpr float SunShadowDistance = 220.0f;
inline bool tracedLocalShadows(int lightingMode, bool rtShadows) { return lightingMode > 0 || rtShadows; }
inline int shadowBudgetLimit(bool traced) { return traced ? RayShadowLimit : RasterShadowLimit; }
// _light_quality: distance_fade_begin 65, distance_fade_length 20: whole at 65 m from the camera, gone at 85 m.
constexpr float LightFadeBegin = 65.0f, LightFadeLength = 20.0f;
float lightDistanceFade(float distance);
// A camera's view volume: outward normals, so a sphere is outside once its centre is further than its radius from a
// plane. Side planes and the near plane; Godot's far plane stands at 2000 m and never decides anything here.
struct ViewPlane {
	Vec3 normal;
	float d = 0;  // the plane is normal . p = d
};
using ViewPlanes = std::array<ViewPlane, 5>;
// tanWide, tanHigh: tan of half the horizontal and vertical field of view.
ViewPlanes viewPlanes(Vec3 eye, Vec3 forward, Vec3 right, Vec3 up, float tanWide, float tanHigh);
bool sphereInView(const ViewPlanes& planes, Vec3 centre, float radius);
// CL-552: the view the shadow budget tests its lights against. A direct view (first or third person) turns faster than a
// shadow fades in: a lamp left the budget whenever its reach left the frame and came back with no shadow, fading in over
// ShadowFade, so turning the look made the lamps' light and shadows flicker. There every light within reach of the camera
// stays eligible whatever the facing (an empty plane set keeps every sphere in view); the tactical view keeps
// local_lighting.gd's frustum test. viewAlways (-EIShadowsViewAlways) restores the frustum test in direct views too.
ViewPlanes shadowBudgetView(const ViewPlanes& view, bool directView, bool viewAlways = false);
// _shadow_score: lower is better; infinite for a light that gives nothing. strength: the brightest linear colour channel
// x energy x authored shadow opacity. distanceSquared: to the focus, plus 0.15 x that to the camera.
float shadowScore(float range, float strength, float distanceSquared);
struct ShadowLight {
	int64_t id = 0;
	Vec3 pos;
	float range = 0, strength = 0;
	bool shown = true, lava = false;
};
class ShadowBudget {
public:
	explicit ShadowBudget(int limit = RayShadowLimit) : limit_(limit) {}
	struct Resident {
		int64_t id = 0;
		float strength = 0;  // the shadow's share: 0 just chosen, 1 whole
		bool lava = false;
	};
	// Every frame, before any assign: _process's clock and _advance_shadows.
	void advance(float dt);
	// Every ShadowScan: _assign_shadows and _set_shadow_targets. Any light not passed is ineligible and goes at once.
	void assign(const std::vector<ShadowLight>& lights, Vec3 camera, Vec3 focus, const ViewPlanes& view);
	// The light has gone or was hidden between scans.
	void release(int64_t id);
	void clear();
	const std::vector<Resident>& residents() const { return residents_; }
	// The residents' shadow share, or a negative number for any other light.
	float share(int64_t id) const;
	bool wanted(int64_t id) const;

private:
	struct Want {
		int64_t id;
		bool lava;
	};
	void step(float dt);
	bool resident(int64_t id) const;
	int limit_;
	double now_ = 0;
	std::vector<Resident> residents_;
	std::vector<Want> wanted_;
	std::vector<std::pair<int64_t, double>> since_;
};

// gfx.gd apply_env: the play view's display transform. The original palette
// goes out linearly (TONE_MAPPER_LINEAR, exposure 1, white 1: no tone curve);
// only an active path-traced output takes AgX with a gentle shoulder at
// exposure 1.2 (contrast 1.15, white 16.29). Unreal's film curve is darker in the
// mid-tones than AgX, so the same picture takes about 0.6 stops more: 1.82.
struct DisplayTransform {
	bool curve = false;  // a tone curve (the remake's AgX) instead of linear
	float exposure = 1.0f;
};
DisplayTransform displayTransform(bool pathTracing);
// gfx.gd update_original: tonemap_exposure 1.2, tonemap_agx_contrast 1.15, tonemap_agx_white 16.29.
// Under real-time path tracing the picture takes that curve itself (M_EIPathTraceTonemap, y(x) of
// one channel here): nearly linear up to mid grey, then a long shoulder. Unreal's film curve at any
// exposure crushes grass (x near 0.05) and whitens rock (x near 0.2) under the same light.
// path_trace_terrain_sun.gd / .hlsl: the remake's tracer does not let the land shadow itself per
// pixel, which shows every triangle. Each grid vertex takes the sun's visibility over the land
// (seven taps over the disc, weights 1/4 and 1/8 at sqrt(2/3) of the radius) and a pixel
// interpolates it; other objects keep their exact rays. Rows [rowBegin, rowEnd) of width x height.
constexpr float SunAngularRadius = 0.00465f;
void landSunVisibility(const float* heights, int width, int height, float highest, const std::array<float, 3>& toSun, float* out, int rowBegin, int rowEnd);
// terrain_cliff_shader.gd cliff_relief_normal turns a steep tile's normal by up to 0.6 in rounded rock ridges, on grass
// as on rock. The remake's light is max(ambient, sun n.L): a wall mostly sits on that floor and the ridges barely show.
// A path tracer sums sun and sky, so every ridge turned from the sun went dark: wavy blots on steep grass and stripes
// on rock (zone1 noon; gone with gfx_terrain_cliffs off, there with the land's sun field off and with smoothed vertex
// normals). Under sampled lighting a ridge changes a wall's sun by at most TracedReliefSwing of its n.L, so the ridges
// fade out towards the terminator and stay off the unlit side; ground that is not stone keeps TracedReliefGround of them.
// zone1 noon, Balanced: 0.35 left rock flat, 0.8 brought waves back to steep grass; a ground share of 0.2 to 0.35 reads clean.
constexpr float TracedReliefSwing = 0.65f;
constexpr float TracedReliefGround = 0.2f;
// cliff_relief_normal's `limit` for the sun: base is n.L before the ridge, turn is |ridge . L|.
inline float tracedReliefLimit(float base, float turn, float swing = TracedReliefSwing) {
	return turn > 0.0f ? std::min(1.0f, swing * std::max(base, 0.0f) / turn) : 1.0f;
}
// NoiseTexture2D's normalize: the noise's height (alpha) stretched over 0..1. The water's foam
// thresholds (surf 0.55 .. 0.75) assume it; raw fractal noise stays near 0.5 and fills in solid.
Image normalizedNoiseMap(int size, int cells, int octaves, uint32_t seed);
constexpr float AgXExposure = 1.2f;
float agxCurve(float x);

// The original's fixed-function sun (light_code, the remake's
// ei_draw_colour): a fully lit face shows its texture colour, albedo x 1. In
// a physically based renderer a Lambert face under illuminance E shows
// albedo x E x exposure / pi, so the sun's illuminance is pi / exposure. With
// manual exposure the scale is 2^(bias - camera EV100), the camera's EV100
// log2(f-stop^2 x shutter x 100 / ISO) (the engine's defaults f/4, 1/60 s,
// ISO 100: 9.907).
float cameraEV100(float fstop, float shutter, float iso);
float sunIlluminance(float exposureBiasEV, float cameraEV);
// The sun's colour under that illuminance. The remake's light is texture x
// max(ambient, sun x n.L): [ambient] is the floor of the same light, not added to
// it. The engine adds its sky light (decoded [ambient]) under every normal, so the
// sun carries [sunlight] (the file's value, a multiplier as before) less decoded
// [ambient], never below 0: a face turned to a full sun shows its texture x 1, not
// x 1.2. [sunlight] itself stays undecoded: decoding it too left the night 30 %
// under the remake (zone1 hour 0, world mean green 23.6 against 33.3), the sky
// light being occluded where the remake's ambient is not.
std::array<float, 3> sunLight(const std::array<float, 3>& sunlight, const std::array<float, 3>& ambient);
// The path tracer's light (fx/path_trace_sky.gd palette, scene_raytrace.gd _frame):
// the original ambient is a floor, and path tracing adds sky transport to the sun, so
// the whole floor must not be added again. The sky is a part of decoded [ambient],
// tinted a little by the [sky] colour, darker towards the horizon and nearly black
// below it, and the sun is decoded [sunlight]. fill is the upper sky as one colour
// with the same light on level ground, cos-weighted lerp(horizon, zenith, up).
// A wall sees 10 % more of it than of the gradient, which a flat capture can not avoid.
struct PathSky {
	std::array<float, 3> zenith, horizon, ground, fill, sun;
};
PathSky pathSky(const std::array<float, 3>& sunlight, const std::array<float, 3>& ambient, const std::array<float, 3>& sky);

// gfx.gd update_original / setup_original_env (gfx_far_view): depth fog,
// linear in view depth from fog_range's start to its end, toward the sky
// colour blended into the dome's horizon: [sky] lerped by HorizonFog to the
// mean Sky00 row at HorizonV (sRGB) x [ambient].
constexpr float HorizonV = 0.383f;
constexpr float HorizonFog = 0.59f;
std::array<float, 3> skyHorizon(const Image& sky00);
std::array<float, 3> horizonFog(const std::array<float, 3>& sky, const std::array<float, 3>& row, const std::array<float, 3>& ambient);
// The engine's exponential height fog (density / 1000 per centimetre, base 2,
// no height falloff) with the linear ramp's mean opacity over [start, end]:
// (1 - e^-x) / x = 1/2 at x = 1.59362, so density = 10 x / ln 2 / (end - start).
float depthFogDensity(float start, float end);
// The mist (update_volumetric, per metre) in the engine's volumetric fog,
// which takes the height fog's density x 1/2 x its extinction scale.
float mistExtinctionScale(float mistPerMetre, float fogDensity);
// setup_volumetric volumetric_fog_ambient_inject: the mist takes the
// ambient light at this strength (the engine's sky light scatters into
// volumetric fog at 1 by default).
constexpr float MistAmbientInject = 0.2f;
// gfx.gd light_code (EI_TERRAIN_LIGHT): the sun's shadow only halves the
// light, mix(0.5, 1.0, ATTENUATION) (the original has no sun shadow at all).
// The engine's ShadowAmount does not reach virtual shadow maps, so the sun is
// split: this share casts shadows, the rest is an unshadowed fill. The halving is of the
// display colour (gfx.gd ei_draw_factor: ei_lin(ei_draw_colour * shadow)), so 0.22 of the light stays
// (0.5 ^ 2.2); a linear share of 0.5 left a hero's shadow 4 levels under the lit ground against 21.
constexpr float SunShadowAmount = 0.78f;
// Under path tracing the remake's shadows are traced with no such halving: all of the
// sun is shadowed (scene_raytrace_shader.gd LIGHT, the traced direct sun x ATTENUATION).
constexpr float SampledSunShadowAmount = 1.0f;
// r.SampledLighting.Direct.Temporal under RTXDI direct lighting (the Quality preset, pt_restir). NvRTX's temporal pass
// takes its history from a random pixel within Temporal.SearchRadius (32) of the reprojected one and normalises without
// that pixel's visibility, so a lit pixel beside shadowed ones loses light. Zone1 noon: leaf crown 8 10 6 against
// 23 26 17 without direct sampling, grass 32 49 14 against 38 56 18; a radius of 16, 8, 4, 0 gave the crown 10, 12, 15,
// 20. Off: 23 24 16 and 37 55 17, and 3 ms less of 25. Spatial reuse stays.
constexpr int SampledDirectTemporal = 0;
// Traced sun (the sampled modes): the shadow ray's start along the shading normal,
// centimetres. The engine's 0.1 lets rays leaving a metre-wide land triangle at a
// grazing angle hit that triangle: dark diagonal streaks. 10 keeps them, 20 removes them.
constexpr float TracedSunNormalBias = 1.0f;
// The remake's tracer has one dielectric for every object: surface_profile 0.5 (water_raytrace_scene.gd), f0 = 0.08 x 0.5
// (path_trace.hlsl). The raster light's highlight gain 0.1 + 0.4 x highlight left a figure a fifth of that lobe.
constexpr float TracedSpecular = 0.5f;
// scene_raytrace_shader.gd CAPTURE (EI_UNIT_CUTOUT): a unit drawn in white (OrderMarks._lighten: the selected units
// under selection_glow, a quest light's carrier, a talk carrier, the electric flash; unit_highlight 1) keeps no white
// emission under path tracing, but its traced light, diffuse and glossy, is taken x (1 + 0.35 x unit_highlight). The
// selected hero is drawn so by default, so it stood 26 % under Godot's at the same albedo and light (bz9k noon).
// The sampled path tracing modes (EIRenderLighting 2 and 3) only; elsewhere the figure has its white emission.
constexpr float TracedHighlightGain = 0.35f;
// game.gd glow_hdr_threshold: Godot's glow takes only light above 1.0. The engine's default bloom (threshold -1)
// spreads every pixel, which lifted lit scenery 5-12 display levels over Godot's with gfx_bloom on.
constexpr float BloomThreshold = 1.0f;
inline float tracedLight(bool lit, int lightingMode) {
	return lit && (lightingMode == 2 || lightingMode == 3) ? 1.0f + TracedHighlightGain : 1.0f;
}
constexpr float TracedFloraRoughness = 0.86f;
// Leaves under real-time path tracing, where the remake's tracer left a crown at 23 26 17 beside grass at 38 56 18 (zone1
// noon). The tracer's dielectric (TracedSpecular) on flat leaf cards is one grey sheet over the whole crown: flora takes
// TracedFloraSpecular. A lit leaf passes TracedLeafShare of its light and reflects the rest (the tracer's 0.40 is hardly
// seen from the game's camera and cost the lit side as much). With upright crowns (ei::fig::ZeroNormal): 33 45 20.
constexpr float TracedFloraSpecular = 0.1f;
constexpr float TracedLeafShare = 0.2f;
// The part of a leaf card that traced rays pass (create_assets.py LEAF_SUN_HLSL): a crown is leaves and gaps, a card a
// solid sheet, and the tiers under it stood in full shade (the base menu's firs: 22.4 % of their area under luma 14,
// 17.3 % with this).
constexpr float TracedLeafSun = 0.4f;
// Under the raster light only; elsewhere the engine default 0 stays (the old summed light doubled up with it).
// gfx.gd AMBIENT_SOURCE_COLOR: no geometry occludes the ambient, where Lumen occludes the sky light per ray:
// tufts in shade 3 8 0 against 15 25 3. This share of the sky comes back on every blocked ray, the rest stays
// for the occlusion Lumen adds. Patches at 0 and 1 place the raster's level at 0.41 (rock in shade), 0.55 (grass in
// shade) and 0.8 (tufts and grass under trees); open sand gains 145 to 152 at 0.6 against 140.
// 1, the owner's choice (2026-11-14; GitHub #178): at 0.5 the shade under zone1's cliffs stood at 0.4-0.7 of the
// remake's and read black; at 1 the scenes' median luma against the remake went 0.67 -> 0.99 (cliff, 17 h),
// 0.87 -> 0.98 (path, 17 h), 0.85 -> 1.07 (cliff, noon), and 1.07 -> 1.41 at a cliff whose water and a stone were
// already over the remake's. -EISkyLeaking=0.5 shows the old look.
constexpr float LumenSkyLeaking = 1.0f;
// What Lumen shows of the sky in the open above its nominal level, as a share of that level (leaking included):
// open sand 150 against 140, a path 103 against 101. The land's raster response divides it out.
constexpr float LumenSkyOver = 0.3f;
// The water's: Lumen's translucency volume lights it above the level WaterLight divides by: 37 60 79 against 31 55 73 at noon.
constexpr float LumenWaterOver = 1.15f;
// gfx.gd's shadow_blur is a filter on the shadow map, the same width at any distance. A source angle widens with the
// caster's distance: at dusk the arena's 8 degrees smeared a tree's 30 m shadow away.
constexpr float RasterSunSourceAngle = 1.5f;

// gfx.gd BORDER_FOG / ei_fog_of (always on in play maps): the map perimeter
// fades to the distance fog's colour, opaque across the outer 4 m, then
// falling off quadratically to clear 17 m in (the distance d past the band's
// inner edge, (min(d, 13) / 13)^2). sky.gd continues that colour into the
// lower sky: weight 1 - smoothstep(0, 0.35, the view ray's elevation), so
// dome clouds do not outline the map.
constexpr float BorderFog = 16.0f;
// gfx.gd ei_fog_of: the play maps' band is quadratic and 3 m is solid; menu_scene.gd asks for 6 m, linear.
constexpr float MenuBorderFog = 6.0f;
float borderFog(float x, float y, float sizeX, float sizeY, float dist = BorderFog, float quadratic = 1.0f);
float lowerSkyFog(float rayUp);

}  // namespace ei::gfx
