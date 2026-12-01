// gfx_terrain_cliffs: the CPU side of the remake's game/fx/terrain_cliff.gd
// (TerrainCliff._build, snow_geometry, _valid_tile, side_weight),
// terrain_cliff_tiles.gd (atlas identities), terrain_cliff_blends.gd
// (Blends.build), terrain_cliff_ground_tiles.gd (dry ground identities),
// terrain_cliff_mesh.gd (WallMesh) and terrain_snow_bevel.gd (its SnowBevel).
// terrain_cliff_cache.gd only memoizes these results and is not ported. The
// per-pixel constants and rules are ei::surface Cliff*, cliffSideWeight,
// cliffGuard, cliffGroundAllowed and cliffPlanes (EIFormats_surface.h); the
// atlas SHA-256, the natural-transition corners (Natural.corners) and the
// land grid come from ei::transitions (EIFormats_transitions.h).
//
// ================================================== shader consumer notes ==
// terrain_cliff_shader.gd is a patch of the land shader (CliffShader.source),
// applied only when Field::admitted > 0; otherwise the land material stays
// byte-identical and none of the three textures is bound. Positions in the
// shader are Godot world space: x = EI x, y = EI z (up), z = -EI y.
//
// Grids. W = sectorsX * 16, H = sectorsY * 16 land tiles; tile (tx, ty)
// covers EI x 2tx..2tx+2, EI y 2ty..2ty+2 and has id tx + ty W (the mesh's
// UV2.y: sectorTiles / WallMesh::Result::tiles). Grid vertex (gx, gy) of
// the (2W + 1) x (2H + 1) height grid sits at EI (gx, gy) plus its jitter.
// Every texture below is nearest-filtered, unrepeated, without mips; data
// row r is texture row r (Godot texelFetch / HLSL Load order).
//
// cliff_tiles  R8 UNORM, W x H = Field::eligible (255 = projected wall
//   tile, 0 = original). cliff_eligible(cell) reads 0 outside 0..W-1 x
//   0..H-1, else .r; the shader tests < 0.5.
// cliff_flatness  R8 UNORM, (2W + 1) x (2H + 1) = Field::guards: per grid
//   vertex round(clamp((best + mean) / 2, 0, 1) x 255) of the upness |n.y|
//   of the up to six source triangles touching it (cliffGuard); 255 where
//   none was evaluated. cliff_guard(grid), grid = (cell + p) x 2 in metres:
//   a = clamp(floor(grid), 0, size - 2), q = clamp(grid - a, 0, 1),
//   ne = T(a + (1, 0)), sw = T(a + (0, 1)); q.x + q.y > 1:
//   ne (1 - q.y) + sw (1 - q.x) + T(a + 1) (q.x + q.y - 1), else
//   T(a) (1 - q.x - q.y) + ne q.x + sw q.y (the mesh's own diagonal).
// cliff_blends  RGBA32F, W x H = Field::blendRows: four exact integer
//   donor codes + 1 for corners k = r, g, b, a at p = (k & 1, k >> 1)
//   (NW, NE, SW, SE: p.x along EI +x, p.y along EI +y). code = atlas x 64 +
//   atlas tile, rotation 0, so tile_sample(row[k] - 1) reads the plain donor
//   unturned. r < 0.5: no blend, cliff_projected_surface reads the tile's
//   own code tile_info(cell).r (with its rotation). Weights: q =
//   smoothstep(0.2, 0.8, clamp(p)), bilinear ((1-q.x)(1-q.y), q.x(1-q.y),
//   (1-q.x)q.y, q.x q.y); equal donors merge onto the lower k (blendWeights).
//
// Inputs of the patched land fragment:
//   tile    ivec2 cell from UV2.y (id % W, id / W);
//   local   the tile-local point 0..1 with the tile's rotation undone (the
//           TERRAIN_SHADER fragment's `local`), clamped for every cliff call;
//   wpos    world position; length(VERTEX) the eye distance;
//   detail  the terrain detail amount (gfx_terrain), multiplying the planes.
// CliffShader.source inserts, in this order:
//   1. #define EI_TERRAIN_CLIFFS; FUNCTIONS before ground_height.
//   2. before `float stone = traits.x;`:
//      cliff_normal = normalize(cross(dFdx(wpos), dFdy(wpos)));
//      cliff_planes = cliff_weights(tile, clamp(local), cliff_normal,
//      length(VERTEX)) x detail. planes.y is the total side weight; planes.x
//      the projection onto the plane (-world.z, world.y) = (EI y, EI z)
//      (walls facing +-x), planes.z onto world.xy = (EI x, EI z) (walls
//      facing +-EI y); x + z = y (cliffWeights / ei::surface::cliffPlanes).
//      cliff_weights: 0 on an ineligible cell; side = (1 - smoothstep(
//      0.5736, 0.7660, |n.y|)) (1 - smoothstep(80, 140, eye)) (1 -
//      smoothstep(0.72, 0.95, min(cliff_guard, |n.y|))); edge weight w =
//      0.5 (1 - smoothstep(0, 0.15, min(p, 1 - p))) per axis toward the
//      nearer neighbour s = sign(p - 0.5): an ineligible x / y / diagonal
//      neighbour scales side by 1 - 2 w.x, 1 - 2 w.y, 1 - 4 w.x w.y; axes =
//      n.xz^2 normalized, minus 0.02, normalized again.
//   3. painted relief normal term "* fade" x (1 - planes.y); the derived
//      roughness coverage x (1 - planes.y).
//   4. before the macro brightness variation: c = cliff_albedo(c, tile,
//      clamp(local), wpos, planes); the world shading normal becomes
//      cliff_relief_normal(wpos, n, cliff_normal, world view direction,
//      planes, eye, max(|dFdx(wpos)|, |dFdy(wpos)|)).
// cliff_albedo: projections at 0.5 per metre, x plane coordinates
//   (-world.z, world.y) / 2, z plane world.xy / 2 (derivatives alike).
//   cliff_project warps by noise (0.43, offsets (7.1, -3.7), warp (0.55,
//   -0.385)), mirrors with period 2 and adds a second read turned by
//   ((0.8, -0.6), (0.6, 0.8)) + (0.37, 0.83); blend 0.15 + 0.7 smoothstep(
//   0.15, 0.85, noise(p 0.63 + (-11.3, 4.9))). The tile's projected
//   surface mixes in the eligible neighbours' with the same edge weights
//   (x neighbour, then y neighbour mixed with the diagonal); result =
//   original (1 - planes.y) + sum of the planes' projected colours.
// cliff_hash / cliff_noise: the uint lattice hash (73856093, 19349663,
//   0x7feb352d, 0x846ca68b; 24-bit result) and smooth value noise with
//   analytic derivatives (ei::surface::junctionLattice is the same hash).
// cliff_relief_normal: fades over 25..70 m, none at footprint >= 0.6;
//   rock slope noise (0.85 + (3.1, -7.9) ridged, 2.3 + (-12.7, 9.2) x 0.34)
//   perturbs tangentially, length <= 0.6, bounded to 0.8 of the geometric
//   and view hemispheres; falls back to the input normal otherwise.
//
// Re-meshed walls (WallMesh) need no shader change: patch vertices carry
// the barycentric interpolation of the source's UV, UV2 (atlas = UV2.x,
// tile id = UV2.y, both constant per tile) and COLOR; positions / normals
// as computed. Authored vertices keep their positions; only normals of
// snowy tiles' authored vertices may change.
#pragma once

#include "EIFormats.h"
#include "EIFormats_surface.h"
#include "EIFormats_transitions.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string_view>
#include <vector>

namespace ei::cliffs {

using transitions::Float4;
using transitions::LandGrid;
using transitions::Signatures;

// TerrainCliff.MAX_VERTICES: larger grids are left original.
constexpr int MaxVertices = 1100000;
// terrain_cliff_ground_tiles.gd FIRST_FAMILY / FAMILIES (dry ground, rubble).
constexpr int GroundFirstFamily = 200;
extern const std::array<const char*, 22> GroundFamilies;

// --------------------------------------------- terrain_cliff_tiles.gd ------
// supported (= Blends.supported): reserved cave 253 / 254, dry ground
// 200..221, natural grass / rock / stone / sand families without snow.
bool supported(int family);
// IDENTITIES: the 64 plain-rock slot bytes of an exact atlas digest
// (lower-case hex), else empty.
std::vector<uint8_t> maskIdentity(std::string_view digestHex);
// CAVE_CORNERS / Ground.IDENTITIES: 256 corner bytes, else empty.
Signatures caveCorners(std::string_view digestHex);
Signatures groundCorners(std::string_view digestHex);
// blend_corners: a decoded 512 x 512 original atlas (RGBA8 level 0, as
// originalImage gives it) -> cave, then ground, then natural corners.
Signatures blendCorners(const Image& atlas);
// masks' corner branch: 1 where all four corners are one supported family.
std::vector<uint8_t> masksFromCorners(const Signatures& corners);
// masks: from blend_corners when known, else the IDENTITIES fingerprint.
std::vector<uint8_t> masks(const Image& atlas);

// GameData.load_original_image as the identity digests were taken: the
// remake's EIMmp.decode with Godot 4.7's BC1 / BC2 decompression (endpoints
// and the 2/3, 1/3 and 1/2 mixes rounded half up from the exact 8-bit
// values, 3-colour index 3 transparent black, BC2 always 4 colours, alpha
// nibble x 17). ei::mmp::decode mixes the 8-bit endpoints instead and
// differs by one in about 14% of the bytes, so its atlases match no digest.
// Other MMP formats use mmp::decode. Level 0 only.
Image originalImage(const Bytes& mmp);
Image originalImage(const GameData& data, const std::string& name);  // textures, else menus

// One atlas's rules: mask (64 bytes, Tiles.masks) and corners (256 bytes,
// Tiles.blend_corners), each empty when unknown. A `verified` dictionary
// of _build is masks only (no corners: no blends, no snow geometry).
struct AtlasRules {
	std::vector<uint8_t> mask;
	Signatures corners;
};
AtlasRules classify(const Image& atlas);  // both, from one digest
// _build's own loading: originalImage(<prefix><nnn>) for nnn < clamp(
// texturesCount, 0, 256); atlases with neither rule are left out.
std::map<int, AtlasRules> atlasRules(const GameData& data, const std::string& prefix, int texturesCount);
inline std::map<int, AtlasRules> atlasRules(const GameData& data, const Terrain& terrain) {
	return atlasRules(data, terrain.prefix, terrain.texturesCount);
}
std::map<int, AtlasRules> verified(const std::map<int, std::vector<uint8_t>>& masks);

// TerrainCliff.snow_geometry: an identified snowy natural tile (all corners
// snow / rock-snow or supported, at least one snowy) on snow (9, 12) or
// cliff ground. `slot` is the atlas tile 0..63; corners its atlas's 256 bytes.
bool snowGeometry(const Signatures& corners, int slot, int ground);

// -------------------------------------------- terrain_cliff_blends.gd ------
// Blends.build: per land tile (id = x + y width) the four on-map plain
// donors (code + 1) of a multi-material natural cliff tile, else zero.
// rules: atlas -> corners (256 bytes).
std::vector<Float4> blendRows(const LandGrid& land, const std::vector<int32_t>& tileTypes,
	const std::map<int, Signatures>& rules);

// ------------------------------------------------- terrain_cliff.gd --------
struct Example {
	int tx = 0, ty = 0;
	Vec3 point;   // EI position of the steepest vertex
	Vec3 normal;  // its authored (EI) normal
	float weight = 0;
};

struct Field {
	int tileW = 0, tileH = 0;   // tile_size (W, H)
	int gridW = 0, gridH = 0;   // grid_size (2W + 1, 2H + 1)
	// Empty when the input was rejected; guards also while nothing is eligible.
	std::vector<uint8_t> eligible;          // tiles: 255 projected (cliff_tiles)
	std::vector<uint8_t> geometryEligible;  // tiles: 255 projected or snowy, valid geometry
	// tiles: 255 where steep land outside the rock takes the tile's own picture through the rock's side projection
	// (CL-8): ground the rock allows, no snow, art identified by its mask, blend row or four supported corners.
	// Elsewhere (snow, ice, unidentified art) the tile mean, whose painted shapes cannot repeat (2026-11-12).
	std::vector<uint8_t> ownFill;
	std::vector<uint8_t> guards;            // grid vertices (cliff_flatness)
	std::vector<Float4> blendRows;          // tiles (cliff_blends); rejected geometry cleared
	int classified = 0, admitted = 0, rejectedGeometry = 0, mixed = 0;
	bool snowTall = false;  // a valid snowy tile has a triangle spanning > 3 m
	std::vector<Example> examples;  // the first 20 admitted tiles
	// tiles / flatness / blends exist only with admitted walls.
	bool hasTextures() const { return admitted > 0; }
	// _init: a WallMesh is built when admitted > 0 or snowTall.
	bool needsGeometry() const { return admitted > 0 || snowTall; }
};

// _build on explicit inputs. Anything but 512 / 64 atlases, a malformed
// grid or more than MaxVertices vertices yields only the sizes. (Pass a named
// map: a braced {} would also match ei::transitions::build through ADL.)
Field build(const LandGrid& land, const std::vector<int32_t>& tileTypes, const std::map<int, AtlasRules>& atlases,
	int textureSize = 512, int tileSize = 64);
// _build(terrain, verified) with transitions::landGrid(terrain). Terrain::load
// rounds heights as u16 x float(maxAltitude / 65535) in float; terrain.gd
// multiplies in double first, so a few heights differ by one ulp (e.g. one
// admitted tile or a guard byte on a map). readMap reads them exactly.
Field build(const Terrain& terrain, const std::map<int, AtlasRules>& atlases);

// The terrain.gd fields _build reads, straight from maps/<name>.mpr with
// GDScript's arithmetic (_parse_header, _read_vertices, _record_ground):
// heights = float(u16 x (maxAltitude / 65535.0)), xy = grid + float(o / 252),
// normals normalized in Godot's component order. Missing or malformed
// sectors keep code 0, zero normals and zero heights, like terrain.gd.
struct MapInput {
	std::string prefix;
	int texturesCount = 0, textureSize = 0, tileSize = 0;
	std::vector<int32_t> tileTypes;
	LandGrid land;
	bool valid() const { return !prefix.empty() && land.width > 0; }
};
MapInput readMap(const ResArchive& mpr, const std::string& name);
Field build(const MapInput& map, const std::map<int, AtlasRules>& atlases);

// The Unreal port's shading normal bends by wall weights that must not break at
// triangle edges (the remake clamps that light to its ambient, the engine's
// Lambert does not). Per grid vertex, in EI axes: the angle-weighted normal of
// the incident land triangles (_geometry_normal's triangles) and the up of the
// steepest of them, so a wall's weights reach its vertices. Interpolating these
// is continuous everywhere. A vertex with no valid triangle faces straight up.
struct SlopeTexel {
	float x = 0.0f, y = 0.0f, z = 1.0f, steepUp = 1.0f;
};
std::vector<SlopeTexel> slopeField(const LandGrid& land);

// The Field per vertex of sector (sx, sy)'s land MeshArrays (9 per tile,
// MeshArrays order): its tile id (UV2.y), grid vertex index, and the
// eligible / geometryEligible byte of its tile and guard byte of its vertex.
std::vector<int32_t> sectorTiles(int tileW, int sx, int sy);
std::vector<int32_t> sectorGridVertices(const Field& field, int sx, int sy);
struct SectorVertexBytes {
	std::vector<uint8_t> eligible, geometryEligible, guards;
};
SectorVertexBytes sectorVertexBytes(const Field& field, int sx, int sy);

// Shader reference values (terrain_cliff_shader.gd), to pin an HLSL port.
float eligibleAt(const Field& field, int tx, int ty);              // cliff_eligible
float guardAt(const Field& field, float gx, float gy);             // cliff_guard
// cliff_weights: normal in Godot world space; p the clamped tile point.
std::array<float, 3> cliffWeights(const Field& field, int tx, int ty, Vec2 p, Vec3 normal, float eyeDistance);
// cliff_projected_surface's merged corner weights for a blend row.
std::array<float, 4> blendWeights(const Float4& row, Vec2 p);

// ------------------------------------------- terrain_cliff_mesh.gd ---------
// WallMesh: tall (> 3 m) walls of geometry-eligible tiles are refined along
// a smoothed height contour (SUBDIV 4, offsets <= 0.6 m, anchors and every
// edge next to an unsupported tile stationary); snowy non-projected tiles
// also get PN-curved convex ridges and a quarter-metre bevel (offsets
// <= 0.3 m, heights exact). Meshes are EI-space MeshArrays as Terrain::load
// builds them, with `tiles` = the global tile id of every vertex (UV2.y).
class WallMesh {
public:
	static constexpr int Subdiv = surface::CliffSubdiv;
	static constexpr int DenseSubdiv = 16, DenseTriVertices = 153, MaxDenseSnow = 128;
	static constexpr int AuthoredSectorVertices = 16 * 16 * 9;

	WallMesh() = default;
	WallMesh(const LandGrid& land, const Field& field);
	bool valid() const { return impl_ != nullptr; }

	// prepare: once per sector on its authored 9-vertex / 24-index tiles.
	void prepare(const MeshArrays& source, const std::vector<int32_t>& tiles);
	struct Result {
		MeshArrays mesh;
		std::vector<int32_t> tiles;  // per vertex
		bool changed = false;        // false: mesh / tiles are the source
	};
	// arrays: the source with every prepared tile's triangles replaced by its
	// patch (appended vertices). Indices >= AuthoredSectorVertices of a snowy
	// patched tile are the soft-ground footprint's appended 16-way tiles
	// (8 x DenseTriVertices contiguous vertices); they are re-sampled from
	// the patch instead.
	Result arrays(const MeshArrays& source, const std::vector<int32_t>& tiles) const;
	// prepare + arrays for an authored Terrain sector.
	Result sector(const TerrainSector& sector);

	int refinedTriangles() const;
	size_t patchCount() const;
	bool hasPatch(int tile) const;
	std::vector<int> patchTiles() const;  // ascending
	const MeshArrays* patch(int tile) const;  // the tile's replacement triangles, else null
	bool snowTile(int tile) const;
	size_t snowInsets() const;    // ridge anchors inset
	size_t snowEdges() const;     // PN-curved edges
	size_t snowBevelled() const;  // bevel points moved

private:
	struct Impl;
	std::shared_ptr<Impl> impl_;
};

}  // namespace ei::cliffs
