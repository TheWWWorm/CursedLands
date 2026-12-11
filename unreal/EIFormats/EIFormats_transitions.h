// gfx_terrain "Natural transitions" (2): the CPU data build of the remake's
// game/fx/terrain_transition.gd (_build, _build_junction_rows, families_at,
// pair_sector_allowed) and terrain_transition_tiles.gd (Tiles.corners). The
// per-pixel rules the shader applies are in EIFormats_surface.h (ei::surface
// transition*, junctionLattice); this file produces the texture they read.
//
// ------------------------------------------------ transition_tiles texture --
// One RGBA32F texture (Godot FORMAT_RGBAF, nearest, no repeat), created only
// when Field::admitted > 0. Width W = sectorsX * 16 tiles, height H =
// sectorsY * 16, or 2 H when Field::junctions > 0 (junction plane appended
// below). Texel (x, y) of the top plane is rows[y * W + x]; texel (x, y + H)
// is junctionRows[y * W + x]. Data row 0 is the first texture row (Godot
// texelFetch / HLSL Load use the same order). Every channel is an exact
// integer stored as float (all < 2^24): pair rows decode with int(v + 0.5),
// but once junctions exist the shader decodes row.b and every junction
// channel with plain int(v) (FUNCTIONS' "int(row.b+0.5)" -> "int(row.b)").
//
// Tile x follows EI +x, tile y EI +y (Godot z = -EI y): the tile at EI
// metres (X, Y) is (floor(X / 2), floor(Y / 2)), i.e. grid = EI xy / 2 and
// cell = floor(grid). ground_sample(cell, p) gets p = grid - cell in 0..1,
// p.x along EI +x, p.y along EI +y (already un-rotated: world corners, not
// the atlas tile's own orientation). Corner k of a tile is (x + (k & 1),
// y + (k >> 1)), so k = 0 (p 0,0), 1 (1,0), 2 (0,1), 3 (1,1). Out-of-range
// cells read as all zero (transition_row / transition_junction_row bound the
// fetch to W x H). The same grid and order (id = x + y W) hold for
// Field::landTile / Field::tileGround (terrain.gd land_tile, the terrain_tiles
// texture's r / g).
//
// rows (top plane), one per land tile; all zero = original art:
//   r  donor slot of family a + 1 (slot = atlas * 64 + tile; tile_sample(r - 1))
//   g  donor slot of family b + 1; r == g: a plain (single-family) tile
//   b  packed bits: 0-3 corner mask (bit k set: corner k is family b);
//      4-11 art-edge guards, bit 4 + n set when TransitionNeighbours[n]
//      (W, E, N(-y), S(+y), NW, NE, SW, SE) is not compatible (pair tiles
//      only); 12-15 ground type of donor a; 16-19 ground type of donor b;
//      20-23 junction influence (bit 20 + k: corner k touches a junction
//      tile; only on maps with junctions)
//   a  > 0: pair id a + 64 b (a <= b family ids; a == b plain);
//      < 0: a junction of -a (3 or 4) families (then r / g / b hold its
//      first two families' donors, corner mask of family b and types as above)
//      0: no transition data
// junctionRows (second plane, present only when junctions > 0); all zero =
// no generalized metadata (pure pair path):
//   r  four 6-bit family ids, family k at bits 6 k (ascending, 0 = absent)
//   g  bits 0-7: per corner k a 2-bit index into r's families (bits 2 k);
//      bits 8-15: guard bit 8 + n when TransitionNeighbours[n] is outside
//      the map or has no junction metadata
//   b  third family: donor slot + 1 (bits 0-14) | its ground type << 15
//   a  fourth family: same packing, 0 when absent
#pragma once

#include "EIFormats.h"
#include "EIFormats_surface.h"

#include <array>
#include <cstdint>
#include <map>
#include <string_view>
#include <vector>

namespace ei::transitions {

// MAX_TILES: maps over 262144 tiles are left original.
constexpr int MaxTiles = 262144;

// Per atlas: 64 tiles x 4 authored family ids (NW, NE, SE, SW of the
// original atlas image), 256 bytes; empty = unknown artwork.
using Signatures = std::vector<uint8_t>;

// SHA-256 (HashingContext.HASH_SHA256).
std::array<uint8_t, 32> sha256(const uint8_t* data, size_t size);
// IDENTITIES: the signatures of an exact atlas digest (lower-case hex), else empty.
Signatures identity(std::string_view digestHex);
size_t identityCount();
// EIMmp.decode as the remake's Godot 4.7 runs it: DXT1 / DXT3 through
// Image.decompress (bcdec: 565 endpoints (x 527 + 23) >> 6, (x 259 + 33) >> 6,
// interpolants from the 5 / 6-bit values), other formats through
// mmp::decode. The digests in IDENTITIES are of these bytes; mmp::decode's
// DXT colours (bit replication, byte interpolation) differ by a level on many
// texels, so its images never match.
Image decodeAtlas(const Bytes& mmp);
// Tiles.corners: a 512 x 512 original atlas, RGBA8 level 0 exactly as
// decodeAtlas gives it -> its signatures, else empty.
Signatures corners(const Image& atlas);
// _build's own rule loading (when no rules are passed): corners of each
// original atlas <prefix><nnn> (GameData.load_original_image: textures.res,
// else menus.res; decodeAtlas) for nnn < texturesCount (at most 256).
std::map<int, Signatures> atlasRules(const GameData& data, const Terrain& terrain);

// Store relief in the terrain atlas alpha channel, leaving RGB unchanged.
// Unclassified texels have alpha 255 and retain the ordinary colour detail.
bool encodeMaterialHeights(Image& atlas, const std::vector<int32_t>& tileTypes, const std::map<int, Signatures>& rules,
	const std::map<int, int>& donors);

// The terrain.gd fields _build reads, on the global grids. ei::Terrain keeps
// no land_tile / land_xy / land_n, so landGrid derives them from the
// sectors' land meshes (Terrain::load withMeshes): each tile's 9 vertices
// carry its code (tile from the centre vertex's UV, rotation from the NW
// vertex's ROT_PERM corner, atlas from MeshArrays::atlas) and the vertices'
// EI positions / normals, written in authored sector order so shared border
// vertices end as terrain.gd's. Missing sectors keep code 0 and zero
// normals (invalid geometry), like terrain.gd. Difference: an all-zero raw
// .sec normal decodes to (0, 0, 1) in EIFormats (terrain.gd: zero, rejected).
struct LandGrid {
	int width = 0, height = 0;    // tiles (sectorsX * 16, sectorsY * 16)
	std::vector<int32_t> codes;   // land_tile, id = x + y width
	std::vector<float> heights;   // heights (EI z), (2 width + 1) x (2 height + 1) vertices
	std::vector<Vec2> xy;         // EI x, y of each vertex with its jitter (gx + land_xy.x, gy + land_xy.y)
	std::vector<Vec3> normals;    // land_n (only finiteness / length are used)
	int gridW() const { return width * 2 + 1; }
};
LandGrid landGrid(const Terrain& terrain);

struct Float4 {
	float r = 0, g = 0, b = 0, a = 0;
	bool operator==(const Float4& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
};

struct Field {
	int width = 0, height = 0;           // tile_size
	std::vector<Float4> rows;            // width x height (empty when the input was rejected)
	std::vector<Float4> junctionRows;    // width x height, only when junctions > 0
	std::vector<int32_t> landTile;       // the land tile code per tile (tile = code & 63, atlas = (code >> 6) & 255, rotation = code >> 14)
	std::vector<int32_t> tileGround;     // tile_types[code & 16383], 0 when out of range (terrain_tiles g)
	std::map<int, int> donors;           // family -> plain atlas slot
	int classified = 0, admitted = 0, conflicting = 0, missingDonor = 0, rejectedGeometry = 0;
	int junctions = 0, rejectedSupportGeometry = 0;
	std::array<int, 5> admittedFamilies{};  // [2], [3], [4] used
	// The texture exists only with admitted transitions (tiles != null).
	bool hasTexture() const { return admitted > 0; }
	int textureHeight() const { return junctions > 0 ? height * 2 : height; }
	// rows then junctionRows: width x textureHeight() texels, empty without a texture.
	std::vector<Float4> texture() const;
	// families_at: the distinct families of tile `index` (ascending), empty without data.
	std::vector<uint8_t> familiesAt(int index) const;
	// pair_sector_allowed: the 16 x 16 tile sector at `origin` and its one-tile
	// halo have no junction influence, so the pair-only shader is exact there.
	bool pairSectorAllowed(int originX, int originY) const;
};

// _build on explicit inputs. textureSize / tileSize are the .mp header's;
// anything but 512 / 64, a malformed grid or more than MaxTiles tiles gives
// a Field with only width / height set. Rules are not loaded here (atlasRules).
Field build(const LandGrid& land, const std::vector<int32_t>& tileTypes, const std::map<int, Signatures>& atlasRules,
	int textureSize = 512, int tileSize = 64);
// _build(terrain, verified) with landGrid(terrain).
Field build(const Terrain& terrain, const std::map<int, Signatures>& atlasRules);
// The tile grid alone, as build starts: width / height, landTile and tileGround, nothing classified. The terrain's
// tile info (ground traits, cliff albedo) without the transition field (Original terrain, the mobile shader).
Field tiles(const LandGrid& land, const std::vector<int32_t>& tileTypes);
Field tiles(const Terrain& terrain);

}  // namespace ei::transitions
