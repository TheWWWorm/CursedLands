// The remake's lightning bolt (game/fx/lightning.gd FxLightning, the original
// CEffectLightning / CLightning, and its native kernel
// game/src/native/source/lightning_geometry.h LightningGeometryKernel) as
// engine-independent geometry for the Unreal port. Positions are EI space
// (right-handed, Z up, metres). The noise tables are an input: the caller reads
// gfx.res entry "lightning.dat" (32 x 400 float32, 0-15 coarse, 16-31 fine)
// itself; nothing here embeds or opens original data.
//
// Per bolt the caller keeps a Lightning and, per 55 ms world tick, sets a / b
// to the tracked ends and calls updateTick; per rendered frame it calls
// ribbons (one camera-facing polyline per sub-bolt) and, for param >= 0,
// glows. Rendering, materials and camera state stay with the caller.
//
// Random numbers: Rand is Godot RandomNumberGenerator::randi() (uint32 PCG32),
// the remake's ParticleFx._rng (seed 0x55aa1234, shared with the particles).
//   u01 = double(r) * 2.3283064e-10, u2 = double(r) * 4.656613e-10 - 1,
//   index = r % 16, band = (r & 3) * 0.25.
// Draws in order: create 181 (param 0: 199), every 4th tick 56, and per
// rendered frame 14 (two fine-table picks per sub-bolt, in bolt order). The
// frame draws make the stream frame-rate dependent in the remake too.
//
// Native kernel vs GDScript: same order and arithmetic (the kernel keeps the
// script's draw order explicitly); the script's 72-point branch is dead because
// the length is clamped to 15 first. Float32 is used where both use real_t.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include "EIFormats.h"

namespace ei::lightning {

using Rand = std::function<uint32_t()>;

// lightning.dat: TableCount tables of TableSize float32 (1600 bytes each).
constexpr int TableCount = 32, TableSize = 400, CoarseTables = 16;
using NoiseTable = std::array<float, TableSize>;
using NoiseTables = std::array<NoiseTable, TableCount>;
constexpr const char* TablesArchive = "res/gfx.res";
constexpr const char* TablesEntry = "lightning.dat";
// _load_tables: little-endian float32 rows; a table past the end of the data is zero.
NoiseTables decodeTables(const Bytes& data);

// CLIP_W_SCALE = sin(pi/7): the original projection's clip W is
// CLIP_W_SCALE x view depth (its horizontal half-FOV is pi/7), so a point's
// RHW is 1 / (CLIP_W_SCALE x depth).
constexpr double ClipWScale = 0.4338837391175581;
// BRANCH_F: the six branches start at b.lerp(a, f) (f = 0.2 is near b).
constexpr std::array<float, 6> BranchF = {0.2f, 0.3f, 0.5f, 0.8f, 0.9f, 0.9f};
constexpr int Branches = 6;
constexpr int KeyTicks = 4;            // update_tick: a new noise key every 4 ticks
constexpr double PixelScale = 15.0;    // strip half-width = width x 15 x RHW pixels
constexpr double RepeatPerMetre = 0.6; // draw: tu repeat = chord length x 0.6 (param >= 0)
constexpr float FixedTu = 0.875f;      // _draw_strip: tu when the repeat is 0 (param < 0)
constexpr float BandHeight = 0.25f;    // tv band: band .. band + 0.25
constexpr double WeatherParam = -7.0;  // particle_system.gd: the weather strike bolts

// One noise key (_key / noise_key): coarse tables first / second (0..15),
// weights (wx, wy) of length amplitude.
struct Key {
	int first = 0, second = 0;
	float wx = 0, wy = 0;
};
// One sub-bolt (_new_bolt / noise_bolt): keys[axis][0..2] the spline window.
struct Bolt {
	float f = 0;       // start fraction, 0 = a
	Vec3 shift;        // offset of both ends (param 0 only)
	double width = 0;  // strip width parameter
	float band = 0;    // tv band 0 / 0.25 / 0.5 / 0.75
	std::array<std::array<Key, 3>, 2> keys{};
};

// _init _amp: 1.5 for param > 0, 2 for param 0, 1 for param < 0.
float amplitude(double param);
// _init: |param| (x 1.5 for param < 0); param 0 is width 4.
double mainWidth(double param);
// _key: Vector2(u2, u2) normalised x amplitude ((amplitude, 0) when its length
// is <= 0.0001), then first = r % 16, second = r % 16. Four draws.
Key newKey(const Rand& rand, float amplitude);
// _new_bolt: band (r & 3) x 0.25, then keys axis 0 then 1, three each (25 draws).
Bolt newBolt(float f, Vec3 shift, double width, float amplitude, const Rand& rand);
// _init / new_bolts: the main bolt (f 0), then six: param 0 full-length bolts
// shifted by (u2, u2, u2) x 0.05 x |b - a| with width 2.45 + u01 x 2.8; else
// branches f = BranchF[i] with width (0.7 + u01 x 0.8) x |param| x 0.5.
std::vector<Bolt> newBolts(Vec3 a, Vec3 b, double param, const Rand& rand);
// update_tick / advance_keys: per bolt and axis drop key 0 and append a new key.
void advanceKeys(std::vector<Bolt>& bolts, float amplitude, const Rand& rand);

// _points: L = min(|pb - pa|, 15); 48 points below 10 m, else
// clamp(round(5 L) & ~3, 4, 400). Returns the segment count n (n + 1 points).
int segmentCount(double length);
// _points: quadratic B-spline weights of t = fmod(tick + frac, 4) / 4.
std::array<double, 3> splineWeights(int tick, double frac);
// _points: the two fine tables 16 + r % 16 (axis 0, then axis 1). Two draws.
std::array<int, 2> fineTables(const Rand& rand);
// _points / LightningGeometryKernel.points: pa = (f > 0 ? b.lerp(a, f) : a) +
// shift, pb = b + shift, d = pb - pa; P = (d.y + 0.0666 d.z, 0.013 d.z - d.x,
// -0.0666 d.x - 0.013 d.y), Q = normalize(d x P) |P|; point i = pa + d i / n +
// P off0 + Q off1, off = sum_k w_k (wx T[first][i] + wy T[second][i]) + T[fine][i].
// Empty for out-of-range table indices.
std::vector<Vec3> points(Vec3 a, Vec3 b, const Bolt& bolt, int tick, double frac,
                         const NoiseTables& tables, std::array<int, 2> fine);

// One ribbon point: EI position, tu along the bolt, vertex alpha.
struct RibbonPoint {
	Vec3 position;
	float tu = 0;
	float alpha = 1;
};
// A camera-facing strip: both sides at tv0 / tv1, half-width halfWidthPixels(width, depth).
struct Ribbon {
	std::vector<RibbonPoint> points;
	double width = 0;
	double repeat = 0;
	float tv0 = 0, tv1 = BandHeight;
};
// draw + _draw_strip: repeat = param < 0 ? 0 : |last - first| x 0.6; tv0 =
// param < 0 ? 0 : band; tu_0 = repeat 0 ? 0.875 : 0, tu_i = float(tu_(i-1) +
// float(repeat / (n - 1))); alpha 0 at the first and last point, else 1.
Ribbon ribbon(const std::vector<Vec3>& points, const Bolt& bolt, double param);

// ribbon / strip: RHW = 1 / (CLIP_W_SCALE x view depth).
double rhw(double viewDepth);
// projected_strip extent: float(width x RHW x 15) pixels each side of the centre
// line, independent of the viewport size (the strip is 2x this wide).
float halfWidthPixels(double width, double viewDepth);
// The same half-width in world units for a perspective camera of horizontal
// FOV tan(hfov / 2) over viewportWidth pixels (depth cancels):
// width x 15 x 2 tanHalfFov / (CLIP_W_SCALE x viewportWidth).
float halfWidthWorld(double width, double tanHalfFov, double viewportWidth);

// Screen-space strip point: pixel x, y, view depth z, RHW w.
struct ScreenPoint {
	float x = 0, y = 0, z = 0, w = 0;
};
// projected_strip (00502ac0 / 00502b90): tangent last - first (ends one
// segment, inner points both neighbours); vertices 2i = centre + (t.y, -t.x) k,
// 2i + 1 = centre - (t.y, -t.x) k, k = halfWidthPixels / |t| (0 for |t| = 0).
std::vector<ScreenPoint> projectedStrip(const std::vector<ScreenPoint>& points, double width);
// _quad order per segment i (1..n-1): 2i-2, 2i-1, 2i, 2i, 2i-1, 2i+1.
std::vector<uint32_t> stripIndices(int pointCount);

// glow_ends: param > 0 glows at b, param 0 at b then a, param < 0 none.
std::vector<Vec3> glowEnds(Vec3 a, Vec3 b, double param);
// glow_size: float(|b - a| x float(0.11)), clamped to 0.5 .. float(1.2) for param > 0.
float glowSize(Vec3 a, Vec3 b, double param);
constexpr int GlowSlices = 8;
constexpr float GlowAlpha = 160.0f / 255.0f;
// One camera-facing glow billboard: centre (EI), extent (size units), halfSize
// = extent / cos(pi/7) metres, atlas rect u0, v0, u1, v1, alpha 160 / 255.
struct GlowSlice {
	Vec3 centre;
	float extent = 0, halfSize = 0;
	std::array<float, 4> uv{};
	float alpha = GlowAlpha;
};
// glow_slices / glows: slice i at point + normalize(eye - point) x i/8 x size,
// extent sqrt(1 - (i/8)^2) x size; frame = (worldTick + fistp(float(x x 15)) +
// 2i) mod 15 (round half to even), u = (frame & 3) / 4, v = 0.75 - (frame >> 2) / 4.
// point and eye are absolute EI space (the phase uses the absolute x).
std::array<GlowSlice, GlowSlices> glowSlices(Vec3 point, Vec3 eye, float size, int64_t worldTick);

// strip / glow textures (_strip_mat / _glow_mat; demon = "curse_magic"):
// additive, unshaded, two-sided, no depth write, drawn after the particles,
// colour x 1.35 (ParticleFx.GLOW_BOOST) with gfx_bloom. The strip texture repeats.
inline const char* stripTexture(bool demon) { return demon ? "demonlightning" : "lightning"; }
inline const char* glowTexture(bool demon) { return demon ? "demonlight" : "smtglight"; }

// FxLightning state: ends, param, amplitude, sub-bolts, tick, lifetime.
struct Lightning {
	Vec3 a, b;
	double param = 0;
	bool demon = false;
	float amp = 1;
	std::vector<Bolt> bolts;
	int tick = 0;
	int until = -1;  // world tick of removal, -1 none
	bool shown = false;  // drawn in a frame since it was made
};
// add_bolt: until = -1 for secs < 0, else tick + max(1, round(secs / 0.055)).
int untilTick(int worldTick, double secs);
// The particle tick loop: remove when until >= 0 and worldTick >= until (before updateTick).
inline bool expired(const Lightning& l, int worldTick) { return l.until >= 0 && worldTick >= l.until; }
// GitHub #287: a bolt leaves once expired and drawn at least once. The bolt ticks and removes before the frame draws,
// so a one-tick bolt (Celestial lightning's two strikes) made in a frame whose time crossed a tick was removed
// undrawn, and the spell sometimes showed its blast with no bolt. The original and Godot draw each tick's bolts.
inline bool removable(const Lightning& l, int worldTick) { return expired(l, worldTick) && l.shown; }
// FxLightning._init (consumes the setup draws).
Lightning create(Vec3 a, Vec3 b, double param, const Rand& rand, int worldTick = 0, double secs = -1);
// update_tick: tick + 1, then on tick % 4 == 0 advanceKeys. Set a / b to the
// tracked ends first (from: cast point, to: unit point 0).
void updateTick(Lightning& l, const Rand& rand);
// draw: per sub-bolt fineTables, points (frac = the tick lerp fraction 0..1) and ribbon.
std::vector<Ribbon> ribbons(const Lightning& l, double frac, const NoiseTables& tables, const Rand& rand);
// draw glow pass: glowSlices for each glowEnds point, size glowSize(a, b).
// worldTick = round(world time / 0.055); eye = camera position, EI space.
std::vector<GlowSlice> glows(const Lightning& l, Vec3 eye, int64_t worldTick);

}  // namespace ei::lightning
