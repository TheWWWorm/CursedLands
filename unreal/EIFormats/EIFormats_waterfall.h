#pragma once
// gfx_waterfalls (game/fx/waterfall_field.gd, waterfalls.gd): waterfalls
// classified from the authored liquid vertices, not the ground slope or the
// current field. The field keeps each liquid grid vertex's rest height and
// owning material; a drop of at least 0.9 m between exposed cardinal
// neighbours is a lip vertex, and an 8-connected cluster of lips is a fall
// when its surrounding river and pool differ by 2.5 m or more over a short,
// steep run no wider than 30 m. The shell (foam over the drop's own water
// triangles) and the bounded spray billboards (lip, impact, mist) follow.
// EI metres: the grid is the terrain's vertex grid, heights EI z.
#include "EIFormats.h"

#include <array>
#include <cstdint>
#include <vector>

namespace ei {
namespace falls {
constexpr float EdgeDrop = 0.9f, MinDrop = 2.5f, MinSteepness = 1.4f, MaxWidth = 30.0f;
constexpr int MaxFalls = 32;
constexpr int MaxShellVertices = 24576, MaxSiteVertices = 2046, MaxSprites = 1536;
constexpr float VisibleRange = 110.0f;  // visibility_range_end (metres)
constexpr float ShellLift = 0.045f;     // VERTEX += NORMAL * 0.045
constexpr float ClockPeriod = 16.0f;    // fall_clock = wave seconds mod 16

struct Fall {
	int id = 0;           // the cluster's lowest grid index
	Vec2 lip, direction;  // the lip's centre and the downstream direction
	float width = 0, top = 0, bottom = 0, run = 0, steepness = 0;
	int topOwner = -1, bottomOwner = -1, vertices = 0;
};
bool operator==(const Fall& a, const Fall& b);

// The liquid materials that may fall: types 2, 3 and 4, not self-lit, not lava.
bool fallMaterial(const Terrain& t, const std::array<bool, 64>& lava, int material);

class Field {
public:
	Field() = default;
	// The authored snapshot of every non-lava, non-swamp liquid vertex.
	Field(const Terrain& t, const std::array<bool, 64>& lava);
	// Reclassifies for the materials' level offsets (64); false when unchanged.
	bool refresh(const std::vector<float>& levels);
	// (height, exposed share) bilinear over the layer; height inf off it.
	Vec2 sample(Vec2 p) const;
	float groundAt(Vec2 p) const;
	bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < sizeX && y < sizeY; }

	int sizeX = 0, sizeY = 0;
	std::vector<float> rest, bed, layer, exposed, levels;
	std::vector<int> owners;  // -1 none, -2 conflicting owners
	std::vector<Fall> falls;
	int conflicts = 0, builds = 0, candidates = 0;

private:
	void index();
	bool valid(int x, int y) const;
	bool classify(const std::vector<int>& cluster, const std::vector<uint8_t>& edges, Fall& out) const;
	bool indexed_ = false;
	std::vector<int> eligible_, cardinal_;
};

// The highest authored (undeformed) water triangle under a point, with the
// materials' level offsets (water_surface.gd sample with waves off).
struct SurfaceHit {
	bool valid = false, lava = false;
	float height = 0;
	int material = 0;
};
class Surface {
public:
	Surface(const Terrain& t, const std::array<bool, 64>& lava, const std::vector<float>& levels);
	SurfaceHit sample(Vec2 p) const;
	// The liquids' current offsets from their authored levels (a flood moves them).
	void setLevels(const std::vector<float>& levels);
	// The drawn vertex waves (water_surface.gd _vertex; the water material's WAVE_HLSL): with a state each vertex
	// sways and rises as the shader moves it, its cell's phase from phaseGrid (33 x 33). A type-4 liquid gets no
	// wave, as the shader's (its UV1 wave is 0). Null: the still surface. The pointers must outlive the samples.
	void setWaves(const waves::State* state, const std::vector<float>* phaseGrid);

private:
	struct Bucketed {
		const MeshArrays* mesh = nullptr;
		std::vector<std::vector<uint32_t>> buckets;  // 2 m cells over the sector, first index of each triangle
		int x0 = 0, y0 = 0, w = 0, h = 0;
	};
	const Bucketed* sector(int sx, int sy) const;
	Vec3 posed(const MeshArrays& m, uint32_t index, int material) const;
	const Terrain& terrain_;
	const std::array<bool, 64>& lava_;
	std::vector<float> levels_;
	const waves::State* waves_ = nullptr;
	const std::vector<float>* phaseGrid_ = nullptr;
	float sway_ = 0;  // the farthest a vertex sways in x or y (3 x amplitude x the largest wave)
	mutable std::vector<Bucketed> sectors_;
	mutable std::vector<uint8_t> built_;
};

// The foam shell of a fall: its water triangles within the drop, each vertex
// with (across, travel seconds) UVs and an alpha that fades at the sides, the
// lip and the foot and is 0 under the ground or off the fall's liquid.
struct Shell {
	std::vector<Vec3> positions, normals;
	std::vector<Vec2> uv;
	std::vector<uint16_t> material;
	std::vector<float> alpha;
	std::vector<uint32_t> indices;  // 0, 1, 2, ... (the source triangles, in order)
};
Shell shell(const Field& field, const Terrain& t, const std::array<bool, 64>& lava, const Fall& fall, int limit);

// The spray billboards: role 0 lip, 1 impact, 2 mist; anchor (EI, 0.09 m over
// the water), seed 0..1. counts clamp(ceil(width x 7 / 8 / 3)) in 12..36 / 14..40 / 6..20.
struct Sprite {
	Vec3 anchor;
	float seed = 0;
	int role = 0;
};
std::vector<Sprite> spray(const Field& field, const Surface& surface, const Fall& fall, int limit);
// The spray's anchor search along the fall (13 steps of 0.1 m): +inf when none.
Vec3 anchor(const Field& field, const Surface& surface, const Fall& fall, float across, bool impact);

// SPRAY vertex program, for tests: a billboard's centre offset (EI) and
// half-size at the clock, and its opacity.
struct SprayPose {
	Vec3 offset;
	float extent = 0, opacity = 0;
};
SprayPose sprayPose(float seed, int role, Vec2 direction, float clock);
// The shell's foam (FOAM fragment): 0..1 at (across, travel) and the clock.
float foam(Vec2 uv, float clock);
}  // namespace falls
}  // namespace ei
