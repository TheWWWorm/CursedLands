// The remake's terrain and surface graphics rules (game/gfx.gd and the code its
// gfx_terrain, gfx_materials, gfx_soft_ground, gfx_weather_surfaces,
// gfx_rain_puddles, gfx_hd_textures and gfx_sharp_units options switch:
// ei/terrain.gd TERRAIN_SHADER, game/fx/ground_surface_shader.gd,
// terrain_transition*.gd, terrain_cliff*.gd, game/surface_materials.gd,
// fx/surface_weather.gd, fx/soft_ground_deform.gd, game/tex_upscale.gd and
// ei/unit_model.gd SHARP_FETCH) as engine-independent values and small
// reference functions for the Unreal port's landscape and material graphs.
// All of them are remake enhancements, not the 2000 renderer. Shader math is
// given as it runs per pixel so a UE material can be pinned against it.
// Positions are Godot world space (x = EI x, y up, z = -EI y) unless noted.
#pragma once

#include "EIFormats.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ei::surface {

// Godot built-ins the rules are written in (@GlobalScope smoothstep / move_toward).
float smoothstep(float from, float to, float x);
float moveToward(float from, float to, float delta);
float mix(float a, float b, float t);
// Rec. 709 luminance, the shaders' vec3(0.2126, 0.7152, 0.0722).
float luminance(const std::array<float, 3>& rgb);

// ---------------------------------------------------------------- options --
// game_data.gd gfx_terrain choices: Original, Detailed, Natural transitions.
enum class TerrainMode { Original = 0, Detailed = 1, Transitions = 2 };
// terrain_transition.gd requested: transitions only at gfx_terrain 2;
// terrain_cliff.gd requested: cliffs need gfx_terrain on and gfx_terrain_cliffs;
// terrain.gd apply_gfx: puddles need gfx_weather_surfaces and gfx_rain_puddles.
inline bool transitionsOn(TerrainMode m) { return m == TerrainMode::Transitions; }
inline bool cliffsOn(TerrainMode m, bool cliffOption) { return m != TerrainMode::Original && cliffOption; }
inline bool puddlesOn(bool weatherSurfaces, bool rainPuddles) { return weatherSurfaces && rainPuddles; }

// ------------------------------------------------------------ ground types --
// The .mp tile ground types (aiinfo tiledesc ids) these rules branch on.
namespace ground {
constexpr int Sand = 3, LooseSnow = 9, Ice = 10, PackedSnow = 12, Lava = 13;
}
// ground_surface_shader.gd tile_traits: stone (2, 4, 15), soft (3, 9, 12),
// grass (0, 5, 11), ice (10), each 0 or 1; blended across tile edges.
struct Traits {
	float stone = 0, soft = 0, grass = 0, ice = 0;
};
Traits tileTraits(int groundType);
Traits mixTraits(const Traits& a, const Traits& b, float t);
// TERRAIN_SHADER: the cell's grass flag (ground 0, 5, 11) where detail is off.
bool grassGround(int groundType);
// TERRAIN_SHADER / ground_contact_shader.gd: rain and damp banks leave snow,
// ice and lava alone (land 9, 10, 12, 13 or a lava liquid 13 over the cell).
bool keepsOwnLook(int landGround, int liquidGround);

// An .mp land tile code (terrain.gd): slot in the atlas (bits 0-5), atlas
// (6-13), quarter turns (14-15); typeId = code & 0x3fff indexes tile_types.
struct TileCode {
	int slot = 0, atlas = 0, rotation = 0, typeId = 0;
};
TileCode decodeTile(uint16_t code);
// ground_surface_shader.gd tile_turn: a tile-local point (centred) turned.
Vec2 tileTurn(Vec2 p, int rotation);

// ------------------------------------------------- gfx_terrain: Detailed ----
// terrain.gd TERRAIN_GUTTER: edge-extruded pixels around each 64 px tile of
// the padded detail atlases (scaled with authored HD atlases); padded_atlas.
constexpr int TerrainGutter = 8;
// Extend the 48/64 visible square of each tile to its cell edges before filtering. The image may
// hold several square 8 x 8 atlases stacked vertically. Only the working copy loses its old mips.
void extendTileEdges(Image& atlas);
// The remake's procedural textures (Gfx.noise: FastNoiseLite simplex smooth,
// seed String.hash() & 0xffff of the key, seamless 256/512 px, mipmapped).
struct NoiseSpec {
	const char* key;
	int size;
	float frequency;
	int octaves;
	bool normalMap;
	float bump;
};
constexpr NoiseSpec DetailNormalNoise = {"ground", 512, 0.02f, 5, true, 3.0f};  // detail_nm
constexpr NoiseSpec MacroNoise = {"macro", 256, 0.015f, 3, false, 6.0f};        // macro_tex (also the puddle field)
// TERRAIN_SHADER: painted relief and sharpening fade out from 25 to 70 m.
constexpr float DetailFadeNear = 25.0f, DetailFadeFar = 70.0f;
float detailFade(float detail, float viewDistance);
// ground_sample: across the outer 0.12 of a tile the neighbour blends in
// (weight 0.5 at the edge, 0 at 0.12). blend_edges is gfx_terrain != 0.
constexpr float TileEdgeBlend = 0.12f;
float tileEdgeWeight(float edgeDistance);
// The normal perturbation from the detail noise (triplanar, power-4 weights):
// mix(mix(mix(0.13, 0.10, stone), 0.055, soft), 0.025, ice).
float noiseRelief(const Traits& t);
// The painted relief gain on the colour's height slope:
// mix(mix(mix(1.1, 2.4, stone), 0.35, soft), 0.15, ice).
float paintedRelief(const Traits& t);
// ground_height: sqrt(luminance) of the sRGB colour (bright ridges, dark cracks).
float groundHeight(const std::array<float, 3>& rgb);
// The painted height taps are 1.5 source texels apart (in tile interior units).
constexpr float ReliefTapTexels = 1.5f;
// Local contrast gain mix(0.38, 0.16, soft), clamped to the 4 taps' min/max.
float sharpenGain(const Traits& t);
// Detail noise tiling: 0.45 / m on all three planes; a fine layer on the
// ground plane at 1.7 / m + 0.37, weighted mix(0.25, 0.85, grass).
constexpr float DetailNoiseScale = 0.45f, FineNoiseScale = 1.7f, FineNoiseOffset = 0.37f;
constexpr float TriplanarPower = 4.0f;
float fineNoiseWeight(float grass);
// Macro brightness: colour x mix(1, 0.92 + 0.16 macro, detail (1 - 0.6 soft)),
// macro sampled at world xz x 0.012.
constexpr float MacroScale = 0.012f;
float macroFactor(float macro, float detail, float soft);
// Damp banks: within 0.02..0.55 m of the liquid surface the ground darkens
// by detail x mix(0.20, 0.08, grass) (not snow, ice or lava).
float bankDarkening(float groundY, float waterY, float detail, float grass, bool keepsOwnLook);

// -------------------------------------- gfx_terrain: Natural transitions ----
// terrain_transition_tiles.gd FAMILIES: index = the authored corner family
// id (0 unsupported). The per-atlas corner signatures (IDENTITIES, keyed by
// the decoded atlas's SHA-256) are data and are not reproduced here.
extern const std::array<const char*, 44> TransitionFamilies;
// terrain_transition.gd ground_allowed: grass, dirt-free natural types only.
bool transitionGroundAllowed(int groundType);
// CORNER_ORDER / world_corners: the authored NW, NE, SE, SW signature of a
// tile turned `rotation` quarter turns, in world corner order (k: x = k & 1,
// row = k >> 1). An invalid rotation yields all zero.
extern const std::array<std::array<int, 4>, 4> CornerOrder;
std::array<uint8_t, 4> worldCorners(const std::array<uint8_t, 4>& signature, int rotation);
// _families: the distinct families of a tile's corners, ascending.
std::vector<uint8_t> families(const std::array<uint8_t, 4>& corners);
// The plain (one-family) tile each family takes its texels from: the slot
// used most often as a plain tile on the map, ties to the lower slot.
// plainUses: slot -> count of plain tiles; familyOf: the slot's family.
std::map<int, int> chooseDonors(const std::map<int, int>& plainUses, const std::function<int(int)>& familyOf);
// One admitted pair tile's row: rgba = (donorA + 1, donorB + 1, packed, a + 64 b),
// packed = corner mask of family b (bit k) | typeA << 12 | typeB << 16 and,
// after neighbourGuards, bit k + 4 per incompatible Neighbours[k].
struct TransitionRow {
	int donorA = 0, donorB = 0;  // atlas slot + 1
	int packed = 0;
	int pair = 0;                // a + b x 64 (a == b: a plain tile)
};
TransitionRow transitionRow(const std::array<uint8_t, 4>& worldCorners, int familyA, int familyB, int donorA, int donorB,
	int typeA, int typeB);
// NEIGHBOURS: W, E, N(-y), S(+y), then the four diagonals.
extern const std::array<std::array<int, 2>, 8> TransitionNeighbours;
// _compatible: a neighbour whose pair is the same, or a plain tile of a or b.
bool transitionCompatible(int neighbourPair, int pair);
// FUNCTIONS: the art-edge guard (30 cm untouched strip, smoothstep 0.15..0.40)
// of packed bits 4-11 at tile point p (0..1).
constexpr float TransitionGuardFrom = 0.15f, TransitionGuardTo = 0.40f;
float transitionGuard(int packed, Vec2 p);
// transition_weight: family b's bilinear corner weight at p.
float transitionWeight(int cornerMask, Vec2 p);
// transition_noise: value noise from the fract(sin(dot(cell, (127.1, 311.7))) x 43758.5453) hash.
float transitionNoise(Vec2 p);
// The edge warp: q = grid + 0.28 (n(grid 0.72 + (3.1, -1.7)), n(grid 0.72 + (-9.2, 7.3))) x 2 - 1.
constexpr float TransitionWarp = 0.28f, TransitionWarpFrequency = 0.72f;
Vec2 transitionWarp(Vec2 grid);
// amount x= 1 - smoothstep(0.82, 1, max(w, 1 - w)): authored endpoints stay exact.
float transitionDominance(float weight);
// The blend: width 0.42 when either type is sand or snow (3, 9, 12), else
// 0.28; score = weight + 0.16 (n(grid 2.6 + (17.7, 4.3)) - 0.5) + 0.22 clamp(lum(b - a), +-0.25).
float transitionWidth(int typeA, int typeB);
float transitionBlend(float weight, float noise, float heightDelta, int typeA, int typeB);
// JUNCTION_FUNCTIONS transition_junction_lattice: the integer corner hash (0..1).
float junctionLattice(int x, int y);

// ------------------------------------------------- gfx_terrain_cliffs -------
// terrain_cliff.gd / terrain_cliff_shader.gd: a wall projection fades in
// below 40 degrees of upness (cos 40 = 0.766) and is full below cos 55;
// facets whose flatness guard (mean of the best and average neighbouring
// facet upness) reaches 0.72..0.95 stay original. Fades at 80..140 m;
// relief 25..70 m. MIN_SPAN 3 m snowy walls are re-meshed (SUBDIV 4),
// offsets bounded by 0.6 m (snow 0.3 m).
constexpr float CliffUpFull = 0.57357644f, CliffUpNone = 0.76604444f;
constexpr float CliffGuardFrom = 0.72f, CliffGuardTo = 0.95f;
constexpr float CliffViewFrom = 80.0f, CliffViewTo = 140.0f;
constexpr float CliffEdgeBlend = 0.15f;
constexpr float CliffMinSpan = 3.0f, CliffMaxOffset = 0.6f, CliffSnowOffset = 0.3f;
constexpr int CliffSubdiv = 4;
// side_weight (admission): from a normal's |up| and its facet guard, in double
// precision like GDScript (any positive weight admits a tile).
float cliffSideWeight(float up, float facetGuard);
// The flatness guard byte of a vertex (_build guards): round(clamp((best + mean) / 2) x 255),
// in double precision like GDScript's float scalars (mean = total / facets).
uint8_t cliffGuard(double bestUp, double meanUp);
// terrain_cliff_blends.gd ground_allowed: 0..15 except snow, ice, lava, 14.
bool cliffGroundAllowed(int groundType);
// cliff_weights: x / z the two vertical projection planes, y the total side
// weight (normal = |world normal|, guard = min(vertex guard, |n.y|), eye distance).
std::array<float, 3> cliffPlanes(Vec3 normal, float guard, float eyeDistance);

// ------------------------------------------------------- gfx_materials ------
// surface_materials.gd: xyz = highlight strength, roughness, metalness;
// relief = shallow relief from the colour atlas (0 none).
struct Profile {
	float highlight = 0, roughness = 1, metal = 0, relief = 0;
};
constexpr Profile Skin = {0.08f, 0.92f, 0.0f, 0.0f};
constexpr Profile Dull = {0.04f, 0.96f, 0.0f, 0.0f};
constexpr Profile Stone = {0.20f, 0.84f, 0.0f, 0.70f};
constexpr Profile Masonry = {0.20f, 0.84f, 0.0f, 0.45f};
constexpr Profile Plaster = {0.18f, 0.86f, 0.0f, 0.30f};
constexpr Profile Wood = {0.16f, 0.86f, 0.0f, 0.45f};
constexpr Profile Timber = {0.16f, 0.86f, 0.0f, 0.30f};
constexpr Profile Iron = {0.90f, 0.42f, 0.85f, 0.0f};
constexpr Profile Gold = {0.95f, 0.36f, 0.90f, 0.0f};
constexpr Profile Clay = {0.10f, 0.80f, 0.0f, 0.0f};
constexpr Profile Bone = {0.27f, 0.72f, 0.0f, 0.0f};
constexpr Profile Leather = {0.24f, 0.76f, 0.0f, 0.0f};
constexpr Profile Cloth = {0.04f, 0.96f, 0.0f, 0.0f};
// equipment: the database material type of worn armour / weapons (case-insensitive).
Profile equipmentProfile(std::string_view type);
// OBJECT_FAMILIES, the atlas name (lower case, no .mmp) -> family.
const std::map<std::string, Profile>& objectFamilies();
// object_profile: stone* / columnruins* are Stone; a metal record (19, 25)
// keeps Iron inside a non-metal family; else the family, else the figure's
// materials.res record (RECORD_FAMILIES), else Dull with no relief.
Profile objectProfile(std::string_view texture, int materialRecord = 0);
// object_surface: hadoganchest00's metal lid / frame texels (256 px atlas
// pixel x, y, row 0 at the top) take the metal equipment profile.
bool hadaganChestMetal(int x, int y);
// figure.gd FOLIAGE_SHADER: flora response mix((0.16, 0.86, 0), (0.13, 0.82, 0), leaf)
// and bark relief 0.45 x the mask's bark channel (leaf mask: EIFormats_lights).
Profile foliageProfile(float leaf);
constexpr float BarkRelief = 0.45f;
// gfx.gd light_code: the material highlight added over the original diffuse
// per light: min(L / pi, 1.5) x tint x pow(n.h, power) x n.l x attenuation x
// highlight x 0.22, power = mix(128, 10, r^2), r = clamp(roughness, 0.2, 1),
// tint = mix(0.4, clamp(albedo x 1.8, 0.06, 0.9), metal).
constexpr float HighlightGain = 0.22f, HighlightLightCap = 1.5f;
float specularPower(float roughness);
std::array<float, 3> specularTint(const std::array<float, 3>& albedo, float metal);
float highlightTerm(float nDotH, float nDotL, float roughness);
// SurfaceMaterials.RELIEF_SHADER: the colour-derived relief slope is clamped
// to +-0.12 (gain 2 on the luminance difference) and fades with minification
// (1.2..4 texels per pixel) and distance (14..40 m).
constexpr float ReliefSlopeClamp = 0.12f, ReliefSlopeGain = 2.0f;
float reliefVisibility(float texelsPerPixel, float viewDistance);
// Fingerprint of an atlas with authored tangent-normal and roughness data, empty for others.
std::string_view detailFingerprint(std::string_view name);
// Bounded UV slopes of the authored image for other profiled scenery, with linear mips.
Image objectRelief(const Image& source, const Profile& profile);

// ------------------------------------------------ gfx_weather_surfaces ------
// surface_weather.gd: wetness rises to the rain in 18 s and dries in 80 s
// (full scale), caves stay dry; the rain is the precipitation's cosine fade.
constexpr float WetSeconds = 18.0f, DrySeconds = 80.0f;
float advanceWetness(float wetness, float rain, float dt);
// rain_intensity of the client weather (EIFormats.h weather::Shown), `now`
// in world ticks; snow gives no rain.
float rainIntensity(const weather::Shown& shown, float now);
bool zoneStaysDry(std::string_view sky);
// rasterize_cover: static OBJECTs (not trees nafl*, effects ef*, nask*)
// shelter 1 m cells under triangles with |normal.y| >= 0.25 that lie more
// than 0.45 m above the ground; the cell keeps the highest such cover.
constexpr float CoverMinUp = 0.25f, CoverClearance = 0.45f, Uncovered = -10000.0f;
bool coverCandidate(std::string_view kind, std::string_view templ);
// One placed triangle (EI space) into the width x height cover grid (filled
// with Uncovered): each cell centre (x + 0.5, y + 0.5) inside its xy
// projection takes the plane's height when that is above groundAt + clearance.
// Same raster samples with an owned sink, for incremental scenery changes.
void rasterizeCoverSamples(Vec3 a, Vec3 b, Vec3 c, int width, int height, const std::function<float(float, float)>& groundAt,
	const std::function<void(size_t, float)>& emit);
void rasterizeCover(Vec3 a, Vec3 b, Vec3 c, int width, int height, const std::function<float(float, float)>& groundAt,
	std::vector<float>& heights);
// TERRAIN_SHADER rain: wet = wetness x exposed (cover 0.08..0.40 m above)
// x above water (-0.04..0.10 m) x slope (|n.y| 0.05..0.65); colour x
// (1 - wet mix(0.23, 0.08, grass)); highlight wet mix(0.65, 0.15, grass),
// roughness mix(0.35, 0.65, grass), no metal.
struct Wet {
	float wet = 0, darken = 1;
	Profile surface;
};
Wet groundWetness(float wetness, float coverY, float groundY, float waterY, float normalUp, float grass, bool keepsOwnLook);

// ---------------------------------------------------- gfx_rain_puddles ------
// gfx.gd ei_puddle_mask: only nearly level (|n.y| 0.94..0.995), wet
// (0.35..0.95), non-grass ground collects water. `field` samples the macro
// noise (MacroNoise, repeating) at a uv; p is world (x, z).
float puddleAmount(float wet, float up, float grass);
float puddleMask(float wet, float up, float grass, const std::function<float(float, float)>& field, float px, float pz);
// ei_puddle_colour (linear output): mix(ground x 0.72, sheen, 0.22 + 0.78
// (1 - |up_view|)^5), sheen = mix(lum(sky), sky, 0.15).
std::array<float, 3> puddleColour(const std::array<float, 3>& ground, float upView, const std::array<float, 3>& sky);
// The pool's highlight 0.95, roughness 0.07; the normal turns up by the mask.
constexpr float PuddleHighlight = 0.95f, PuddleRoughness = 0.07f;
Profile puddleSurface(const Profile& wet, float puddle);

// ------------------------------------------------------ gfx_soft_ground -----
// soft_ground_deform.gd: loose (9) and packed (12) snow take tracks; their
// terrain.gd _ground_tile_image profile is the raised loose thickness and
// the compression the track depth is scaled by.
struct LooseProfile {
	float thickness = 0, compression = 0;
};
LooseProfile looseProfile(int groundType);
constexpr float SoftDepth = 0.30f;      // DEPTH, the deepest loose-snow depression
constexpr float TrackLife = 240.0f, TrackFade = 60.0f;  // seconds
constexpr int TrackResolution = 512, TrackSector = 32;  // texels per 32 m sector
constexpr int SoftMaxSectors = 8, SoftMaxTiles = 128, SoftMaxSteps = 384, SoftMaxWalkers = 1024, SoftSubdiv = 16;
constexpr float LinkTime = 8.0f, LinkDistance = 2.5f, LinkMinMove = 0.08f, LinkSampleStep = 0.15f;
constexpr float TrailSupport = 2.6f;
// step_allowed (inside the map): snow, no floor 4 cm above, water 2.5 cm below.
bool stepAllowed(int groundType, float groundAt, float height, float waterAt);
// add_step: a foot's half-extents clamped to (0.025..0.32, 0.045..0.46).
Vec2 clampStepExtent(Vec2 extent);
// The pressure of a footprint: clamp(sqrt(x y / 0.009), 0.35, 1).
float stepPressure(Vec2 extent);
// add_travel: the trail band, clamp(1.8 x + 0.5 y + 0.14, 0.18, 0.65).
float trailWidth(Vec2 footprint);
// strength_at: a stamp's remaining weight at `now`.
float stampStrength(float stamp, float now);
// paint: a footprint's depression / bank at r = |rotated local / extent| (<= 1.8).
struct Stamp {
	float depression = 0, rim = 0;
};
Stamp footStamp(float r, float pressure, float strength = 1.0f);
// paint_trail: r = distance to the segment / width, roughened r /= 1 + rough
// (rough = trailRoughness of two edge-noise taps); nothing past 2.05.
constexpr int EdgeNoiseSeed = 73129;
// The engine's Perlin noise stands in for FastNoiseLite's simplex. Measured over 60000 samples at 2.4: std 0.263 against
// 0.417, correlation at 0.1 m 0.78 against 0.58, at 0.2 m 0.32 against -0.02. These two bring it to the simplex's.
constexpr float PerlinEdgeFrequencyScale = 1.5f, PerlinEdgeGain = 1.59f;
constexpr float EdgeNoiseFrequency = 2.4f;  // simplex smooth, no fractal; 2nd tap at q 3.7 + (43, -17)
float trailRoughness(float noise1, float noise2);
Stamp trailStamp(float r, float strength);
// add_travel: each walker's last contact. A contact within LinkTime of the
// last and LinkMinMove..LinkDistance away, with every 0.15 m sample between
// allowed, links a trail from the last contact (the band trailWidth of the
// larger footprint, pressure stepPressure of it); a nearer contact keeps the
// start (slow walkers still link); a disallowed contact forgets the walker.
struct Walker {
	bool valid = false;
	Vec2 p, extent;
	float time = 0;
};
struct TrailSegment {
	bool valid = false;
	Vec2 from, to;
	float width = 0, pressure = 0;
};
TrailSegment linkTravel(Walker& walker, Vec2 p, Vec2 extent, float now, const std::function<bool(Vec2)>& allowed);

// One track texel after a stamp: r = max(old r x fade, depression),
// g = max(old g x fade, rim), b = stamp time, a = 1; fade = stampStrength(old b, stamp).
struct TrackTexel {
	float r = 0, g = 0, b = 0, a = 0;
};
TrackTexel applyStamp(const TrackTexel& old, const Stamp& s, float stamp);
// ground_surface_shader.gd soft_height / soft_sample: a texel's height
// change (x compression), faded (240 - age) / 60 by age.
float softHeight(float r, float g);
float trackAgeFade(float age);
// soft_surface: the loose layer tapers to 0 over 0.6 m at hard tiles and
// within 2.5..10 cm of the water; dense track tiles taper over 0.25 m.
constexpr float SoftHardTaper = 0.6f, SoftTrackTaper = 0.25f;
float softWaterGuard(float height, float waterY);
// TERRAIN_SHADER: compacted texels darken by r x (sand 0.12, else 0.16);
// without gfx_materials the trail's relief tints by clamp(1 + 0.5 relief, 0.78, 1.06).
float trackDarkening(int groundType, float r);
float trackReliefTint(float relief);

// ---------------------------------------------------- gfx_hd_textures -------
// terrain.gd: authored HD atlases (square, a multiple of the map's texture
// size, up to 8192) are used as they are; only original-size atlases are
// upscaled. Map objects / foliage (Gfx.texture_3d) are always upscaled.
int atlasSourceSize(int textureSize, const std::vector<std::array<int, 2>>& atlasSizes);
bool upscaleAtlases(bool hdOption, int atlasSourceSize, int textureSize);
// The same rule for any texture a pack replaces (CL-200): a replacement wider than the archive's own image is
// already authored HD and is used as it is, never upscaled again; one no wider (or with no original) is.
inline bool upscaleReplacement(int replacementWidth, int originalWidth) { return originalWidth <= 0 || replacementWidth <= originalWidth; }
// tex_upscale.gd: Lanczos-2 on premultiplied colour, clamped to the 2 x 2
// source texels around the output pixel with half the overshoot kept
// (keep_ring 0.5); nearly transparent outputs (a <= 0.004) keep the nearest
// source colour. `wrap` repeats, else edges clamp (terrain atlases).
constexpr float UpscaleKeepRing = 0.5f;
float lanczos2(float x);
Image upscale2x(const Image& source, bool wrap);
// Restore authored detail in a 2x prediction, in place, before compositing and mip generation.
void reconstruct2x(const Image& source, Image& prediction, bool wrap);
// The authored chain starts at level 1. Keep the 2x image for close-ups only.
void authoredMips2x(Image& enlarged, Image authored, bool alphaIsCoverage = true);
// upscale2x in row bands, for a caller's own workers (the atlas layers' bands share one ParallelFor: threads started
// inside the engine's task workers were starved). The source must outlive it; run() bands may run concurrently, each
// output row once; take() after all. upscale2x(source, wrap) is run(0, rows()) on one thread.
class Upscaler2x {
public:
	Upscaler2x(const Image& source, bool wrap);
	int rows() const { return out_.height; }
	void run(int firstRow, int endRow);
	Image take();
private:
	const Image& src_;
	bool wrap_;
	Image out_;
	std::vector<std::array<float, 4>> pre_;  // the premultiplied source
	float weights_[2][2][4][4] = {};         // [row phase][column phase][j + 1][i + 1]
};

// ------------------------------------------------ gfx_terrain_surface -------
// fx/terrain_surface_maps.gd TerrainSurfaceMaps ("Ground relief maps"): an
// RGBA8 map in the colour atlas's exact layout, derived from the atlas at
// load. RG: the painted slope in atlas pixel axes (x right, y down), the
// brightness change across three source texels of height = fine - broad,
// where broad is the atlas mip eight source texels across (the baked painted
// light and shadow removed), encoded 0.5 + slope / (2 SlopeRange); B: the
// perceptual roughness, the ground type's base varied by cavities, crests and
// bright sand grains; A: the loose-sand weight (ground type 3). Every tap is
// clamped to its own atlas slot. `packed` is the AtlasCount square atlases
// stacked vertically with their box mips (ei::mmp::generateMips); tileTypes
// is indexed atlas x perRow^2 + tile, tile rows counted from the image bottom.
namespace relief {
constexpr float SlopeRange = 0.6f, BroadTexels = 8.0f;
// TerrainSurfaceMaps.tuning: relief gain, ripple gain, ripple reach (metres
// per pixel where the sand ripples have faded), roughness contrast.
constexpr float ReliefGain = 1.6f, RippleGain = 2.5f, RippleReach = 0.25f, RoughContrast = 2.0f;
// mix(mix(mix(mix(0.94, 0.84, stone), 0.98, soft), 0.96, grass), 0.25, ice).
float baseRoughness(const Traits& t);
// Rows [y0, y1) of the map into out (width x height x 4, preallocated).
void buildRows(const Image& packed, int perRow, const std::vector<int32_t>& tileTypes, std::vector<uint8_t>& out,
	int y0, int y1, bool materialHeights = false);
Image build(const Image& packed, int perRow, const std::vector<int32_t>& tileTypes);
// The land shader's use: the dry roughness mix(base, clamp(base + (map - base)
// x RoughContrast, 0.05, 1), coverage) and its highlight 0.6 x (1 -
// smoothstep(0.5, 0.85, rough)) x fade.
float mappedRoughness(float base, float map, float coverage);
float highlight(float rough, float fade);
}  // namespace relief

// Steep land outside the wall projection (snow, ice, art the atlas table does not identify): the tile's own
// projection stretches its picture down the wall, and a side projection repeats its painted shapes as spots
// (tried and withdrawn, handoff/records/slope-textures-2026-11-12.md). The port shows the tile's mean colour
// there. Per atlas x perRow^2 + tile (tile rows counted from the image bottom, as relief's tileTypes): the mean
// of the tile's interior, its border eighth left out, in linear light, r g b. Empty for an invalid image.
std::vector<float> tileMeans(const Image& packed, int perRow);

// ---------------------------------------------------- gfx_sharp_units -------
// unit_model.gd SHARP_FETCH: unit textures sample with a -0.5 mip bias;
// magnified texels take Catmull-Rom bicubic (clamped to the bilinear 2 x 2),
// faded in by k = clamp(-2 lod, 0, 1) (full at lod -0.5).
constexpr float SharpMipBias = -0.5f;
float sharpWeight(float lod);
std::array<float, 4> catmullRomWeights(float f);

// ---------------------------------------------- gfx_soft_ground geometry ---
// terrain.gd LAND vertex() / GroundSurfaceShader soft_surface: the soft
// layer of sand (3), loose (9) and packed (12) snow is raised by its
// thickness (EITerrain._build_surface_data B channel), smoothed across tile
// borders, tapered within 0.6 m of hard tiles and to nothing within 0.025 to
// 0.10 m over water. Tracks press the subdivided snow tiles down (the
// remake's installed dense tiles; here every loose / packed snow tile),
// tapered within 0.25 m of coarse neighbours (corners included) so their
// shared edges stay closed (soft_track_mask).
struct SoftProfile {
	float thickness = 0, compression = 0;
};
SoftProfile softProfile(int groundType);  // ambient_ground.gd profile
class SoftLayer {
public:
	using TypeAt = std::function<int(int tx, int ty)>;        // a 2 m tile's land ground type (-1 off the map)
	using WaterAt = std::function<float(float x, float y)>;   // the 1 m cell's liquid level, -inf none
	SoftLayer(TypeAt type, WaterAt water) : type_(std::move(type)), water_(std::move(water)) {}
	static SoftLayer of(const Terrain& t);
	// soft_surface(p, height): (thickness, compression) at an EI point.
	SoftProfile surface(Vec2 p, float height) const;
	// The tile is subdivided to take tracks (loose or packed snow).
	bool dense(int tx, int ty) const;
	// soft_track_mask at an EI point: 0 off dense tiles, smoothstep(0, 0.25) of
	// the distance to each coarse neighbour's edge or corner.
	float trackMask(Vec2 p) const;
	// The same against an installed subset of the dense tiles (soft_ground_deform:
	// only the tiles the tracks touched are split; the others stay coarse).
	float trackMask(Vec2 p, const std::function<bool(int tx, int ty)>& installed) const;

private:
	SoftProfile at(int tx, int ty) const { return softProfile(type_(tx, ty)); }
	TypeAt type_;
	WaterAt water_;
};
// Splits every triangle whose tile `dense` admits into n x n (positions,
// normals, UVs, colours and atlas interpolated; material kept); `tiles` is
// the per-vertex tile id of `mesh` (width tileW) and gets the new vertices'.
MeshArrays subdivideTiles(const MeshArrays& mesh, std::vector<int32_t>& tiles, int tileW, int n, const std::function<bool(int tx, int ty)>& dense);
// The triangles of the tiles `keep` admits, as a compact mesh (per-vertex
// tiles in outTiles); the vertices of the land are owned by one tile each.
MeshArrays extractTiles(const MeshArrays& mesh, const std::vector<int32_t>& tiles, int tileW, const std::function<bool(int tx, int ty)>& keep, std::vector<int32_t>& outTiles);

}  // namespace ei::surface
