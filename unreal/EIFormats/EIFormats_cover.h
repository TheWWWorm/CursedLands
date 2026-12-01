#pragma once
// gfx_grass ground cover (game/fx/biome_cover.gd, biome_cover_mesh.gd): small
// opaque plants and litter merged into one mesh per 8 m grass chunk. A
// jittered 0.8 m lattice of roots on dry, level, uncovered ground rolls each
// species against its habitat density (per region and ground type): flowers
// in sparse 8 m patches on green meadow, dry tufts on dry or sandy ground,
// fallen leaves, needles and twigs under broadleaf, conifer and wooded trees,
// stones, and bushes; a stone reserves its root. Within 6 m of verified
// river, swamp or sea water a second lattice adds reeds and cattails on the
// banks and wrack and shells on sea beaches. Every root's footprint must be
// dry and even. The remake hashes Godot strings and draws Godot's RNG; this
// port's streams are its own with the same ranges. The sea bed (seagrass,
// kelp, sea shells) and the regional sets (caves, Dead City) are below. Not
// ported yet: the soft-ground root anchors.
#include "EIFormats.h"
#include "EIFormats_grass.h"
#include "EIFormats_transitions.h"

#include <array>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ei {
namespace cover {
enum Kind { Flower = 0, Dry, Leaf, Needles, Twig, Stone, Bush, Reed, Cattail, Wrack, Shell, Seagrass, Kelp, SeaShell, Kinds };
constexpr int DryKinds = 7, Lattice = 10;
constexpr float Spacing = 0.8f, Chunk = 8.0f, TreeRange = 6.0f, ShoreRange = 6.0f, BankHeight = 2.0f, SceneryHeight = 0.88f, SceneryRadius = 0.56f;
extern const float Radii[Kinds];

// dry_surface: the land at a point (level within 25 degrees, no floor
// 0.08 m over it, no water within 0.06 m), its ground type and atlas colour
// (sRGB, alpha >= 0.5).
struct Land {
	bool valid = false;
	float height = 0;
	Vec3 normal{0, 0, 1};  // EI
	int type = 8;
	std::array<float, 4> colour{};
	int mask = 0;      // family_mask: the atlas slot's bare (0..3) / sand (4..7) corners
	float bare = 0;    // bare_share at the point
	float depth = 0;   // sea_surface: the mean water over the ground
};
using DryAt = std::function<Land(Vec2)>;
// The slot byte of an atlas's verified family masks (familyMasks), else 0.
using MaskAt = std::function<int(int atlas, int slot)>;
// dry_surface on the sector meshes (the floors are the map's height grid).
Land dry(const grass::Field& field, const grass::ColourAt& colour, Vec2 p, const MaskAt& mask = {});

// biome_cover_tiles.gd: the remake's verified original atlas identities (the
// SHA-256 of a 512 x 512 atlas's RGBA8 as cliffs::originalImage decodes it)
// -> 64 slot bytes (bare NW / NE / SE / SW bits 0..3, sand bits 4..7);
// modified or unknown artwork gives none.
std::vector<uint8_t> familyIdentity(std::string_view digestHex);
size_t familyCount();
std::vector<uint8_t> familyMasks(const Image& atlas);
// The atlas slot (8 x 8 tiles) of an atlas-local UV; the metadata rows run
// in the original atlas's V, flipped from the decoded image's.
int slotOf(Vec2 uv);
// bare_share: the bare corners' bilinear share inside the slot's 48 texel
// interior (8 texel gutter), 0 none .. 1 all.
float bareShare(int mask, Vec2 uv);
// beach_sand: ground type 3 or a slot with sand corners.
bool beachSand(const Land& hit);
// TerrainDetails.green_colour on an sRGB colour.
bool green(const std::array<float, 4>& c);

// _prepare_shores: wet tile centres at their level (channel 1 river, 2 swamp,
// 3 sea), bucketed by 8 m within the 6 m shore range.
class Shores {
public:
	void add(Vec2 p, float level, int channel);
	bool has(int kx, int ky) const { return buckets_.count({kx, ky}) > 0; }
	// shore(): (distance to the nearest centre less 1 m, its level, channel); distance inf for none.
	Vec3 nearest(Vec2 p) const;
	size_t points() const { return count_; }
	size_t points(int channel) const { return channel >= 1 && channel <= 3 ? channels_[channel - 1] : 0; }
	// From the sector water meshes: every 2 m tile whose nine vertices share
	// one unlit liquid material over a 6 / 14 liquid tile, above its ground
	// by 0.10 m and over the height grid (no water offsets: SetWaterLevel
	// is not followed). None in caves or unknown regions.
	static Shores of(const Terrain& terrain, const grass::Field& field, const std::string& biome);

private:
	struct Point {
		Vec2 p;
		float level;
		int channel;
	};
	std::map<std::pair<int, int>, std::vector<Point>> buckets_;
	size_t count_ = 0, channels_[3] = {0, 0, 0};
};

// tree_kind: 1 swaying broadleaf, 2 swaying conifer (nafltr59), 3 wood
// (the WOOD set, or either kind that does not sway), 0 none.
int treeKind(const std::string& templateName, bool sways);
// The map's trees by kind, bucketed by 8 m within their 6 m reach.
class Trees {
public:
	void add(int64_t nid, Vec2 p, int kind);
	void erase(int64_t nid);
	void add(Vec2 p, int kind);
	// tree_influence: per kind 1 - smoothstep(1, 6, distance) of the nearest.
	Vec3 influence(Vec2 p) const;
	size_t count() const { return count_; }
	size_t count(int kind) const { return kind >= 1 && kind <= 3 ? kinds_[kind - 1] : 0; }

private:
	struct Tree {
		Vec2 p;
		int kind;
		int64_t nid;
	};
	std::map<std::pair<int, int>, std::vector<Tree>> buckets_;
	std::map<int64_t,Tree> owners_;
	int64_t nextKey_=-1;
	size_t count_ = 0, kinds_[3] = {0, 0, 0};
};

// The region's per-species densities (per square metre) at a root.
std::array<float, DryKinds> weights(const std::string& biome, const Land& hit, Vec3 influence, Vec3 flowers);
// patch: the 8 m cell's flower patch (strength, colour 0 / 1, spare).
Vec3 patch(uint32_t seed, Vec2 p);
// bank_weights: reed, cattail, wrack, shell probabilities by the shore.
std::array<float, 4> bankWeights(const std::string& biome, uint32_t seed, Vec2 p, const Land& hit, Vec3 nearby);
// footprint: four points at the radius are dry, within 0.12 m (litter: on the root's plane within 0.025 m).
bool footprint(const DryAt& dry, Vec2 p, const Land& hit, int kind, float radius);

struct Record {
	int kind = 0;
	Vec2 p;
	float height = 0;
	Vec3 normal{0, 0, 1};
	std::array<float, 4> colour{};
	float angle = 0, scale = 1, seed = 0, flower = 0;
	bool snow = false, cold = false, deadCity = false;
};
// Trees::influence (broadleaf, conifer, wood).
using InfluenceAt = std::function<Vec3(Vec2)>;
using Blocked = std::function<bool(Vec2 p, float z0, float z1)>;
// records + bank_records: the chunk's placed cover.
// Bank lattice diagnostics: roots tried, on dry land, by a shore (any
// channel within the range), by the sea, on a slot with any family corner,
// on sand, by the sea on sand, and with a bank density.
struct BankCounts {
	int roots = 0, land = 0, shore = 0, sea = 0, family = 0, sand = 0, seaSand = 0, weighted = 0;
};
std::vector<Record> records(uint32_t seed, const std::string& biome, int kx, int ky, const DryAt& dry, const InfluenceAt& trees,
	const Blocked& blocked, const Shores* shores, BankCounts* counts = nullptr);

// The merged geometry (EI world metres): per vertex the normal, the sRGB
// colour with alpha 1 for plants that bend in the wind and 0 for litter,
// and the plant's root (EI) and thinning seed.
struct Mesh {
	std::vector<Vec3> positions, normals, roots;
	std::vector<Color> colours;
	std::vector<float> seeds;
	std::vector<uint32_t> indices;
	// biome_cover_mesh.gd far_indices / lod_error: the distant copy over the
	// same vertices (bent ribbons, leaves and shells joined at their ends, the
	// stones' decimated model) and its detail size in metres for the
	// projected-error selector; empty / 0 without one (lods()).
	std::vector<uint32_t> farIndices;
	float lodError = 0;
	bool hasFar() const { return lodError > 0.0f && farIndices.size() < indices.size(); }
};
Mesh build(const std::vector<Record>& records);
// The remake's four beach pebbles (tools/art_sources/beach_pebbles/
// create_beach_pebbles.py): a radius 1 icosphere of 320 triangles (Blender
// subdivisions 3) eroded per variant into a rounded stone about 0.2 m long,
// smooth (angle-weighted) normals, local y up as the cover shapes. Shade:
// the stone texture's mottling as a per-vertex multiplier (about 0.9..1.1)
// from the undeformed direction.
struct PebbleModel {
	std::vector<Vec3> positions, normals;  // x, y up, z (Godot frame)
	std::vector<float> shade;
	std::vector<uint32_t> indices;
};
const PebbleModel& pebbleModel(int variant);
// The distant copy: Blender's Decimate (ratio 0.15 of 320 triangles) stands
// as the same eroded stone from the icosahedron split once (80 triangles).
const PebbleModel& pebbleFarModel(int variant);
// beach_stone_albedo.png's mean linear colour (0.386, 0.329, 0.256), the
// remake's ALBEDO multiplier, as the sRGB factor on the vertex colour.
constexpr float PebbleTintR = 0.656f, PebbleTintG = 0.610f, PebbleTintB = 0.545f;

// ------------------------------------------------------------ sea bed ---
// biome_cover_water.gd: the authored mean-water geometry of the sea. Every
// 2 m tile whose nine vertices share one unlit sea material (water::
// seaMaterial) over a type 6 liquid tile, with its lowest point less a
// quarter of the material's wave drop (none on type 4 shore water), its
// wave reach and its depth coefficient; and the 8 m chunks it touches.
class Sea {
public:
	struct Tile {
		std::array<Vec3, 9> points{};
		int owner = 0;
		bool regular = true;
		float low = 0, reach = 0, coefficient = 0;
	};
	void add(int tx, int ty, const Vec3* positions, int owner, const TerrainMaterial& material, float offset = 0.0f);
	bool has(int kx, int ky) const { return chunks_.count({kx, ky}) > 0; }
	bool empty() const { return tiles_.empty(); }
	size_t tiles() const { return tiles_.size(); }
	size_t chunks() const { return chunks_.size(); }
	bool jittered() const { return jittered_; }
	// sample: the mean-water plane under p as (x slope, y slope, intercept,
	// depth coefficient), height = x * [0] + y * [1] + [2]; all 0 off the sea.
	// Regular grids pick the tile's triangle; jittered maps search the 3 x 3
	// tiles for the highest containing triangle.
	std::array<float, 4> sample(Vec2 p) const;
	// ceiling: the lowest wave-dropped surface over the radius plus the wave
	// reach, -inf unless every tile there is the same sea material.
	float ceiling(Vec2 p, float radius) const;
	// From the sector water meshes (no water offsets: SetWaterLevel is not
	// followed); none in caves or unknown regions.
	static Sea of(const Terrain& terrain, const std::string& biome);

private:
	std::map<std::pair<int, int>, Tile> tiles_;
	std::map<std::pair<int, int>, bool> chunks_;
	bool jittered_ = false;
};
// sea_surface: level ground (normal within 25 degrees) under the sea with
// no floor 0.08 m over it, a decorated ground type, atlas alpha >= 0.5 and
// at least 0.12 m of mean water (Land::depth).
Land seaSurface(const Sea& sea, const grass::Field& field, const grass::ColourAt& colour, Vec2 p);
// sea_records: a fourth 0.8 m lattice per sea chunk with its own stream.
// Seagrass 0.4..3.5 m deep, kelp 1.5..6.5 m in the 8 m flower patches,
// shells in the shallows; each sized under the wave-dropped ceiling (0.70 /
// 1.40 / 0.13 m tall, at least a quarter), its four edge points under water
// within 0.12 m (shells on the root's plane within 0.025 m) and clear of
// scenery up to the bank height.
void seaRecords(uint32_t seed, const Sea& sea, int kx, int ky, const DryAt& seaAt, const Blocked& blocked, std::vector<Record>& out);

// ------------------------------------------------------- regional sets ---
// biome_cover_regions.gd / biome_cover_region_mesh.gd: in caves, ash,
// scoria, obsidian and crust by the lava, moss, ferns, mushrooms and wet
// patches by damp ground (water within 5 m, a wall within 3 m on dark ground,
// green tints), roots and webs (in corners) by the walls, lichen, slabs,
// rubble and crystals on rock; in caves and the Dead City, bones and skulls
// within 20 m of an undead unit's .mob site. A third 0.8 m lattice per chunk.
// The remake's ground-art materials (atlas-textured patches, the mushrooms'
// faint emission) are vertex colours here; the kind numbers follow the remake
// (11..13 are its sea bed kinds).
enum RegionKind { Ash = 14, Scoria, Obsidian, Crust, Moss, Lichen, Fern, Roots, Mushroom, Wet, Slab, Rubble, Bones, Skull, Web, Crystal, RegionEnd };
constexpr int RegionFirst = Ash, RegionCount = 16;
constexpr float RegionRange = 6.0f, SiteRange = 20.0f;
extern const float RegionRadii[RegionCount];
extern const Vec2 RegionScales[RegionCount];
// undead: unhusk / unhuzm / unhuzf or an unmoba / unmosh / unmosk / unmozo / unmocu model.
bool undead(const std::string& model);
// material: 3 mushroom (emissive), 5 wet patch, 4 ash / moss / lichen, 1 scoria / obsidian / crust / slab / rubble, else 0.
int regionMaterial(int kind);
// The raw land height at a point (NaN off the land), for the wall probe.
using HeightAt = std::function<float(Vec2)>;
class Regions {
public:
	bool cave = false, deadCity = false;
	void addSite(Vec2 p);
	// A cave pool's 2 m tile centre at its level (lava or water).
	void addLiquid(Vec2 p, float level, bool lava);
	size_t sites() const { return siteCount_; }
	size_t liquids() const { return liquidCount_; }
	// wall: over 8 directions the nearest of 0.5 / 1 / 2 / 4 m where the land
	// rises 0.8 x the radius or a scenery box crosses 0.2 .. max(1, 0.8 r) m
	// over the height (x, 5 for none) and a corner flag (y: two solid
	// directions more than ~73 degrees apart).
	Vec2 wall(Vec2 p, float height, const HeightAt& land, const Blocked& solid) const;
	// habitat: (lava distance, signed wall distance (negative in a corner),
	// damp, undead site 1 - d / 20); outside caves (inf, 5, 0, site).
	std::array<float, 4> habitat(Vec2 p, const Land& hit, const HeightAt& land, const Blocked& solid) const;
	// The cave pools: lava and water tiles (liquid ground 6 / 13 / 14) with one
	// material over the ground by 0.10 m; plus the undead .mob sites.
	static Regions of(const Terrain& terrain, const grass::Field& field, const std::string& biome, const std::vector<std::pair<std::string, Vec2>>& units);

private:
	struct Liquid {
		Vec2 p;
		float level;
		bool lava;
	};
	std::map<std::pair<int, int>, std::vector<Vec2>> sites_;
	std::map<std::pair<int, int>, std::vector<Liquid>> liquids_;
	size_t siteCount_ = 0, liquidCount_ = 0;
};
std::array<float, RegionCount> regionWeights(const Regions& regions, const Land& hit, const std::array<float, 4>& habitat, float patch);
// The regional lattice of a chunk, appended to out.
void regionalRecords(uint32_t seed, const Regions& regions, int kx, int ky, const DryAt& dry, const Blocked& blocked, const HeightAt& land,
	std::vector<Record>& out);

// ---------------------------------------------------------- contacts ---
// biome_cover_contact.gd: a soft ambient contact under every stone, whose
// height the sun shadow's normal bias exceeds: a disc of 0.14 m x the
// stone's scale, 16 sectors in three rings, draped on the land 0.002 m up
// (the remake clips it to the authored triangles; at this size the land's
// own interpolation follows them). UV is the offset over the radius, the
// seed thins it like the cover beyond 18 m; the material multiplies the
// ground by 1 - 0.42 x (1 - smoothstep(0.35, 1, |uv|)) until 36 m.
constexpr float ContactRadius = 0.14f, ContactLift = 0.002f;
constexpr int ContactSectors = 16, ContactRings = 3;
struct ContactMesh {
	std::vector<Vec3> positions;  // EI
	std::vector<Vec2> uv;
	std::vector<float> seeds;
	std::vector<uint32_t> indices;
	size_t discs = 0;
};
ContactMesh contacts(const std::vector<Record>& records, const HeightAt& land);

// ------------------------------------------------------------ mounds ---
// Sparse receive-only snow piles on loose or packed snow in Ingos and caves.
// Each 8 m chunk tries four jittered
// candidates (caves: a metre lattice of 64 at 0.04), at most two piles; a
// pile's 16-way subdivided land triangles must all be level (normal within
// 25 degrees), of its kind, within 0.65 m of height, dry and clear of
// scenery. The shape: a wobbling quartic dome with a slight lean.
namespace mounds {
constexpr int Subdiv = 16, MaxMounds = 2, MaxVertices = 4096;
enum Kind { None = 0, Snow = 1 };
bool snowBiome(std::string_view biome);
std::vector<uint8_t> kinds(const transitions::LandGrid& grid, const std::vector<int32_t>& tileTypes, std::string_view biome);
struct Triangle {
	int cx = 0, cy = 0, side = 0;  // the 1 m cell and its triangle (0: SW-NE-NW, 1: NE-SW-SE in grid steps)
	std::array<std::array<int, 2>, 3> grid{};
	std::array<Vec3, 3> vertices{};  // EI
};
struct Mound {
	Vec2 p;
	float radius = 0, height = 0, phase = 0;
	std::vector<Triangle> triangles;
};
// The cell's kind; 0 off the grid.
int kindAt(const transitions::LandGrid& grid, const std::vector<uint8_t>& kinds, int cx, int cy);
// The land triangles a radius touches, or none when any fails the gates.
// Water at a cell: EI z, -inf for none. Blocked: scenery in the pile's box.
using WaterAt = std::function<float(int cx, int cy)>;
using BoxBlocked = std::function<bool(Vec2 p, float z0, float z1, float radius)>;
std::vector<Triangle> footprint(const transitions::LandGrid& grid, const std::vector<uint8_t>& kinds, Vec2 p, float radius,
	const WaterAt& water, const BoxBlocked& blocked);
// The pile's rise at an offset from its centre.
float rise(Vec2 delta, float radius, float height, float phase);
std::vector<Mound> records(uint32_t seed, bool cave, int kx, int ky, const transitions::LandGrid& grid, const std::vector<uint8_t>& kinds,
	const WaterAt& water, const BoxBlocked& blocked);
// The land's vertices of a tile (its 9 sector-mesh vertices: atlas UV,
// atlas, colour), false when the sector is missing.
struct TileArt {
	std::array<Vec2, 9> uv{};
	std::array<Color, 9> colours{};
	int atlas = 0;
};
using TileArtAt = std::function<bool(int tx, int ty, TileArt& out)>;
// The piles' land-material mesh (EI, raised by the rise less 0.005 so the
// rim stays buried): per vertex the land's interpolated atlas UV, atlas and
// colour, the normal shaped by the dome over the first 0.035 m, the tile
// (x, y) and the rise (the material lowers it beyond 24 to 32 m).
struct MoundMesh {
	MeshArrays arrays;
	std::vector<Vec2> tiles;
	std::vector<float> rises;
	size_t count = 0;
};
MoundMesh build(const std::vector<Mound>& placed, const transitions::LandGrid& grid, const TileArtAt& art);
}  // namespace mounds
}  // namespace cover
}  // namespace ei
