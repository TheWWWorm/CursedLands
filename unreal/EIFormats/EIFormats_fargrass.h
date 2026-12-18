#pragma once
// gfx_grass far field (game/fx/far_grass.gd FarGrass): a bounded distant
// grass bed beyond the near tufts. The map is a quadtree of 24 m tiles at
// level 0 (side 24 x 2^level); each tile holds 40 x 40 roots, one per cell of
// its level's grid. A coarse cell keeps one of its four children's roots (a
// hashed choice per level), so every coarse root is also a fine root with
// the same placement, colour and wind: a root's membership is the highest
// level that keeps it. Each root is a low-poly patch on allowed green
// ground whose 0.36 m support ring is allowed and on its plane, clear of the
// scenery. Tiles nearer than 96 m are level 0, farther ones level 1, one
// level coarser everywhere while the plan exceeds 128 tiles. The material
// fades the patches in from 20 to 36 m (the near tufts collapse there),
// fine-only roots out from 80 to 96 m and all of them before the fog's end.
// The remake hashes Godot strings and draws Godot's RNG and FastNoiseLite;
// this port's streams are its own, with the same ranges and nesting.
#include "EIFormats.h"
#include "EIFormats_grass.h"

#include <array>
#include <functional>
#include <map>
#include <vector>

namespace ei {
namespace fargrass {
constexpr float Tile = 24.0f, Spacing = Tile / 40.0f, Footprint = 0.36f, CoarseDepth = 96.0f;
constexpr float NearFadeStart = grass::FadeStart, NearFadeEnd = grass::Range, FineFadeStart = 80.0f, FineFadeEnd = 96.0f;
constexpr float SceneryRadius = 0.56f, SceneryHeight = 0.88f;
constexpr int Cells = 40, MaxTiles = 128, CoreBlades = 6, Triangles = CoreBlades + 12, MaxLevel = 12;

struct Key {
	int x = 0, y = 0, z = 0;
	bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
	bool operator<(const Key& o) const { return z != o.z ? z < o.z : (y != o.y ? y < o.y : x < o.x); }
};
// contains_tile: outer covers inner (or is it).
bool contains(const Key& outer, const Key& inner);

// The level's choice of which child keeps its root (0..3: x bit, y bit).
int choice(uint32_t seed, int level, int cx, int cy);
// root_cell: the fine (level 0) cell of a tile-local cell of a level-z tile.
std::array<int, 2> rootCell(uint32_t seed, const Key& key, int lx, int ly);
// membership: the highest level whose coarse cell keeps this fine cell's root.
int membership(uint32_t seed, int cx, int cy);

struct Patch {
	Vec3 root;            // EI
	float yaw = 0, tall = 1;
	float r = 0, g = 0, b = 0;  // sRGB 0..1
	float seed = 0;
	int member = 0;
};
// A scenery test: does any box (grown by `grow`) cross the vertical segment?
using Blocked = std::function<bool(Vec2 p, float z0, float z1)>;
// Field.patch: the root's ground (allowed, colour) when its support ring is
// allowed and within 0.10 m of the root's plane and no scenery box crosses
// 0.025 m under to 0.88 m over it; returns false otherwise.
bool patch(const grass::Field& field, const grass::ColourAt& colour, const Blocked& blocked, Vec2 p, grass::Surface& out, std::array<float, 4>& rgb);
// Job.step: the tile's patches.
std::vector<Patch> tile(const grass::Field& field, const grass::ColourAt& colour, const Blocked& blocked, uint32_t seed, const Key& key, int* attempted = nullptr);

// Planner.select by the focus instead of the camera frustum (the engine culls
// the instanced tiles itself): every tile within `range` of the focus is a
// leaf at level bias (+1 from 96 m), the bias raised until at most `limit`.
struct Plan {
	std::vector<Key> tiles;  // nearest first
	int bias = 0, root = 0;
};
Plan plan(Vec2 focus, int sizeX, int sizeY, float range, int limit = MaxTiles);

// far_grass.gd _commit_ready (AUD-1cb5b21): which built tiles to show and which to retire this frame. `built` maps
// each built tile to whether it is shown. A refinement shows a shown ancestor's planned descendants only all together,
// retiring the ancestor then; a tile with no shown ancestor is shown at once, retiring the shown tiles it covers (a
// coarsening). A tile no longer planned is retired once no planned tile it overlaps waits hidden (a hidden one at
// once). So a parent and its child are never shown together, and an area never goes bare between them.
struct Publication {
	std::vector<Key> show, retire;
};
Publication publish(const std::vector<Key>& plan, const std::map<Key, bool>& built);

// mesh(): the core tuft and outer blades (EI, z up); UV (blade, tip 0 / 1).
struct Mesh {
	std::vector<Vec3> positions, normals;
	std::vector<Vec2> uv;
	std::vector<uint32_t> indices;
};
Mesh mesh();

// The vertex program's visibility (for tests): near fade from the focus,
// fine-only roots by ground distance, fog by eye distance.
float fade(float focusDistance, float depth, int member, float fogStart, float fogEnd);
}  // namespace fargrass
}  // namespace ei
