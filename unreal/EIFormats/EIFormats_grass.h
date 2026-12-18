#pragma once
// gfx_grass (game/fx/terrain_details.gd TerrainDetails): deterministic grass
// tufts on green ground, streamed in 8 m chunks round the view focus. This is
// the engine-independent part: the blade mesh, the exact land triangle under a
// point (the jittered sector mesh, not a bilinear height), the ground's atlas
// colour test and the per-chunk tuft list. The remake seeds Godot's RNG and
// FastNoiseLite, which no other engine reproduces, so the jitter, the
// acceptance draws and the growth field are this port's own deterministic
// streams with the same ranges and rules.
#include "EIFormats.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace ei {
namespace ambient {
class Clearance;
}
namespace grass {
constexpr float Chunk = 8.0f;       // metres per streamed chunk (CHUNK)
constexpr float Spacing = 0.30f;    // jittered grid step (SPACING)
constexpr float Range = 36.0f;      // grass fades out from 20 to 36 m (RANGE)
constexpr float FadeStart = 20.0f;
constexpr float NearRange = 18.0f;  // the detailed blades within it (NEAR_RANGE)
constexpr float PathShadowRange = 24.0f;  // outer extent of Godot's traced grass shadows

inline bool sampledShadowChunk(float distanceSquared, float range, bool wasVisible, float hysteresis) {
    const float threshold = range + (wasVisible ? hysteresis : -hysteresis);
    return distanceSquared < threshold * threshold;
}

// CL-989. Applied to each traced root separately. The streaming budget
// includes the chunk diagonal so a whole tile never disappears mid-fade.
inline float pathShadowFade(float metres, float hysteresis) {
    const float remaining = PathShadowRange - hysteresis - metres;
    if (remaining <= 0) return 1;
    if (remaining >= Chunk) return 0;
    const float t = remaining / Chunk;
    return 1 - t * t * (3 - 2 * t);
}
// CL-989. One map-space contact field shared by all lighting modes. R holds
// near tufts, G the fine patches, B patches that survive the 96 m fade.
// The two beds coexist during the 28..36 m handoff. Replacing a streamed
// square must not clear the other bed underneath it.
struct ContactField {
    struct Rect { int x, y, w, h; };
    int side = 0, density = 0;
    std::vector<uint8_t> pixels;
    void init(int extent);
    Rect clear(int x, int y, int metres, bool far);
    void stamp(Rect area, float x, float y, int channel);
};

constexpr int Blades = 14, BladeRows = 8;
constexpr int MaxChunks = 128;
// scenery_clear: the full leaf envelope round a root (SCENERY_RADIUS, plus the interaction's PUSH while it is on) and
// its segment from 0.025 m under to 0.88 m over the ground (SCENERY_HEIGHT).
constexpr float SceneryRadius = 0.56f, SceneryHeight = 0.88f, SceneryUnder = 0.025f;
// MAX_GRASS_JOBS: chunks placed by workers at once.
// At full zoom W/S can uncover a complete 11-chunk row in one long frame.
constexpr int MaxJobs = 12;
constexpr float StreamRange = Range + Chunk;

// terrain_details.gd _camera_focus, in EI space (z up): a shoulder view keeps its bed round the eye, an elevated one
// follows the ground under the sight line, with a bounded horizon limit. `ray` is the unit view direction.
Vec3 cameraFocus(Vec3 eye, Vec3 ray, const std::function<float(float, float)>& groundAt);
// The ground types that grow grass (GRASS_TYPES 0, 5, 11).
bool grassType(int type);
// green_colour: a green, not grey or brown, authored ground texel (0..1 sRGB).
bool greenColour(float r, float g, float b);

// blade_mesh: a tuft of 14 curved blades (8 rows; 6 x 4 for the far LOD) in
// EI space (z up), UV (blade index, height share), shade 0.88..1 at the tip.
struct BladeMesh {
	std::vector<Vec3> positions, normals;
	std::vector<Vec2> uv;
	std::vector<float> shade;
	std::vector<uint32_t> indices;
};
BladeMesh bladeMesh(bool detailed = true);
// Preserve blade identities at the visual LOD boundary. The sparse six-blade
// mesh remains available separately for the invisible traced silhouette.
BladeMesh meadowMesh(bool detailed);

// surface_sample: the land triangle under (x, y) in the sector meshes.
struct Surface {
	bool valid = false;
	int atlas = 0;      // the ground atlas (texture <prefix>NNN)
	Vec2 uv;            // atlas-local
	float height = 0;
	Vec3 normal;        // EI, z up
};
class Field {
public:
	explicit Field(const Terrain& terrain);
	// The same land index over another water snapshot: a scripted level change gives the workers a new field and
	// never writes the one they read (Godot's grass_chunk copy-on-write inputs; AUD-4490298).
	Field(const Field& base, std::vector<float> water);
	Surface sample(float x, float y) const;
	const Terrain& terrain() const { return *terrain_; }
	// Terrain::waterAt over the snapshot taken with the field, not the map's live cells.
	float waterAt(float x, float y) const;

private:
	struct Tri {
		uint32_t sector, first;
	};
	struct Index {
		std::vector<uint32_t> start;  // per 1 m cell: first entry in tris
		std::vector<Tri> tris;
	};
	const Terrain* terrain_;
	int width_ = 0, height_ = 0;
	std::shared_ptr<const Index> index_;
	std::shared_ptr<const std::vector<float>> water_;
};

// growth: the lush patches, smoothstep(-0.45, 0.55) of two octaves of value
// noise at 0.1 per metre seeded by the map.
float growth(uint32_t seed, float x, float y);
// The map seed (weather_wind.gd map_seed: FNV-1a of the name).
uint32_t mapSeed(const std::string& name);

// One tuft: its root (EI), turn, width and height scale, colour (sRGB 0..1)
// and the shader's shape (seed, blade count 10..14, lean, width).
struct Tuft {
	Vec3 root;
	float yaw = 0, width = 1, height = 1;
	float r = 0, g = 0, b = 0;
	std::array<float, 4> shape{};
};
// The ground colour at an atlas texel (uv in 0..1, sRGB 0..1), or alpha 0.
using ColourAt = std::function<std::array<float, 4>(int atlas, Vec2 uv)>;
// grass_allowed without the scenery test (the engine checks its own scene).
bool allowed(const Field& field, const ColourAt& colour, float x, float y);
// instances_script: the tufts of chunk (kx, ky).
std::vector<Tuft> chunk(const Field& field, const ColourAt& colour, uint32_t seed, int kx, int ky);
// GrassChunkJob.run: the same tufts less those under scenery (scenery_clear at the root's ground height). `scenery`
// is the chunk's own copy of the boxes, so this reads nothing the game thread changes. `under` counts the dropped.
std::vector<Tuft> chunk(const Field& field, const ColourAt& colour, uint32_t seed, int kx, int ky, const ambient::Clearance& scenery, int* under = nullptr);
// CL-487: a tuft at a cliff lip or a steep bank's edge, where the ground falls more than LipDrop within LipReach of
// its root. Its blades cast no sun shadow: theirs ran the whole drop down the face below as long thin streaks.
constexpr float LipReach = 1.0f, LipDrop = 0.9f;
bool onLip(const Field& field, Vec3 root);
// prepare_grass: the ground atlases a chunk can sample (the land vertices' atlases), to load before any job runs.
std::vector<int> atlases(const Terrain& terrain);

// _stream: the chunks to have, in build order. Inside the map (width x height metres; 0 for no bound) with their
// square within radius of the focus. Nearest first by the gap to the focus; a moving focus also ranks a chunk by its gap
// to where the focus is heading (focus + lead), so the chunks ahead of the view come before those beside and behind it.
// With no lead this is nearest first.
std::vector<std::pair<int, int>> buildOrder(Vec2 focus, Vec2 lead, float width, float height, float radius = Range);
// The lead of a focus moving at `velocity` m/s: LeadSeconds of travel, at most MaxLead metres.
constexpr float LeadSeconds = 0.75f, MaxLead = 12.0f;
Vec2 lead(Vec2 velocity);
// The gap from p to chunk (kx, ky)'s square.
float reach(int kx, int ky, Vec2 p);

// gfx_vegetation_interaction (vegetation_interaction.gd): the grass pressure
// of up to 32 visible units near the focus in a 128 x 128 toroidal RGBA8
// texture of 0.5 m world cells (64 m wide), every 0.05 s: R, G the push
// direction (x 0.5 + 0.5, EI x / y) and B the pressure; it relaxes by
// exp(-dt / 0.55), a body's presence eases in over 0.2 s and a move is
// stamped every quarter cell along its path (a jump over 2 m restarts it).
struct Contact {
	uint64_t id = 0;
	Vec2 p;            // EI metres: the root, or a crawling body's centre
	Vec2 extent;       // along / across its facing (metres)
	float angle = 0;   // its facing, EI radians
};
class Pressure {
public:
	static constexpr int Side = 128, MaxUnits = 32, MaxCells = 4096;
	static constexpr float Cell = 0.5f, Width = Side * Cell, Interval = 0.05f, Relax = 0.55f, Push = 0.35f;
	Pressure();
	void clear();
	void advance(const std::vector<Contact>& inputs, Vec2 centre, float dt);
	const std::vector<uint8_t>& pixels() const { return pixels_; }
	Vec2 focus;
	int updates = 0, lastContacts = 0;
	size_t cells() const { return cells_.size(); }

private:
	struct Previous {
		Vec2 p;
		float presence = 0;
	};
	void write(int x, int y, const Vec3& v);
	void stamp(Vec2 p, Vec2 extent, float angle, float presence);
	std::vector<uint8_t> pixels_;
	std::map<std::pair<int, int>, Vec3> cells_;
	std::map<uint64_t, Previous> previous_;
};
// A grass contact's footprint (contacts_script): radius clamp(0.7 x figure
// radius, 0.18, 0.8); a crawling body stretches along its posed box,
// clamp(0.45 x its longer side, radius, 1.2). False when its posed box is not
// at the grass (levitating, or on a bridge over it): bottom over 0.22 m above
// or top below the ground.
bool contactExtent(float figureRadius, bool crawling, float boxLongSide, float boxBottom, float boxTop, float ground, Vec2& extent);
}  // namespace grass
}  // namespace ei
