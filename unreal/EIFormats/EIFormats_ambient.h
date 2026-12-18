#pragma once
// gfx_ambient_particles (game/fx/ambient_particles.gd, ambient_habitats.gd):
// at most 192 world-anchored regional particles round the focus. The map is
// cut into 8 m cells; each cell gets up to four lanes at hashed points, and a
// lane whose habitat (the highest land triangle, the drawn liquid over it,
// no floor overhead, no scenery box at its foot) admits a kind keeps one
// particle of it: pollen, falling leaves (within 6 m of a broadleaf tree),
// Dead City motes, cave dust, lava embers, desert blown dust, snow glitter
// and Gipat fireflies. The 7 x 7 cells round the focus cell are admitted
// row-major within 25 m; the shader poses each on the terrain clock, fading
// it by its phase, the distance, the night, rain, snow and nearby units.
#include "EIFormats.h"

#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace ei {
namespace ambient {
constexpr int MaxParticles = 192, Lanes = 4, Reach = 3, MaxThreats = 16;
constexpr float Spacing = 8.0f, Range = 25.0f, Bucket = 8.0f, LeafyRadius = 6.0f;
enum Kind { Pollen = 0, Leaves = 1, Motes = 2, CaveDust = 3, Embers = 4, BlownDust = 5, SnowGlitter = 6, Fireflies = 7 };

// Habitats.region_of: the biome's particle context.
std::string regionOf(const std::string& biome);
// Habitats.area: a ground type's cover class.
std::string area(int type);
// Habitats.random: the map-seeded lattice hash of a cell and a salt (0..1).
float random(uint32_t seed, int kx, int ky, int salt);
float particleSize(int kind);
// AmbientLife.night_at: 1 - smoothstep(5, 7, h) x (1 - smoothstep(18, 20, h)).
float nightAt(float hour);

struct Habitat {
	bool valid = false;
	float height = 0;
	int type = 8;
	bool wet = false, leafy = false, clear = true;
	std::string area;
	Vec3 normal{0, 0, 1};
};
// Habitats.particles: the kinds a habitat admits at a night factor.
std::vector<int> particles(const std::string& context, const std::string& biome, const Habitat& hit, float night);

// terrain_details.gd _index_scenery_box and scenery_clear (GrassChunkJob.clear): a copy of the scenery's mesh boxes
// round one region, each grown by a horizontal circle mapped into its own axes (Godot's padding by the inverse basis):
// an upright box grows sideways only, a turned one by the circle's extent along each of its axes. Built on the game
// thread, then read by a worker while the map goes on changing its scenery.
class Clearance {
public:
	// A box at `position`, turned by `inverse` (world to box), lo..hi in its own axes, grown by `radius`.
	void add(const Vec3& position, const Quat& inverse, const Vec3& lo, const Vec3& hi, float radius);
	// No grown box crosses the vertical segment z0..z1 at p.
	bool clear(Vec2 p, float z0, float z1) const;
	size_t size() const { return boxes_.size(); }

private:
	struct Box {
		Vec3 position;
		Quat inverse;
		Vec3 lo, hi;
	};
	std::vector<Box> boxes_;
};

// Scenery: every shown figure part's mesh box (bucketed by 8 m) and the
// broadleaf trees (tree_kind 1, bucketed by their 6 m reach), EI metres.
class Scenery {
public:
	// The boxes whose footprint comes within `radius` of the rectangle lo..hi, grown as Clearance does.
	Clearance clearance(Vec2 lo, Vec2 hi, float radius) const;
	void addBox(int64_t nid, const Vec3& position, const Quat& rotation, const Vec3& lo, const Vec3& hi);
	void eraseObject(int64_t nid);
	void addTree(int64_t nid, Vec2 point);
	void addBox(const Vec3& position, const Quat& rotation, const Vec3& lo, const Vec3& hi);
	void addTree(Vec2 point);
	bool leafy(Vec2 p) const;
	// clear_at: no box (grown 0.12 m) crosses the segment 0.05..0.40 m above.
	bool clearAt(Vec2 p, float height) const;
	// Any box grown by `grow` crosses the vertical segment z0..z1 at p
	// (far_grass.gd patch: the 0.56 m leaf envelope, 0.025 m under to 0.88 m over).
	bool blocks(Vec2 p, float z0, float z1, float grow) const;
	size_t boxes() const { return boxCount_; }
	size_t trees() const { return treeCount_; }

private:
	struct Box {
		Vec3 position;
		Quat inverse;
		Vec3 lo, hi;
		std::pair<int,int> first,last;
	};
	std::vector<Box> boxes_;
	std::map<std::pair<int, int>, std::vector<int>> boxBuckets_;
	struct Tree {Vec2 point;int64_t nid;};
	std::map<std::pair<int, int>, std::vector<Tree>> trees_;
	std::map<int64_t, std::vector<int>> boxesByOwner_;
	std::map<int64_t, Vec2> treeByOwner_;
	std::vector<int> freeBoxes_;
	int64_t nextKey_ = -1;
	size_t boxCount_ = 0;
	size_t treeCount_ = 0;
};
// The remake's broadleaf templates (biome_cover.gd BROADLEAF) that sway.
bool broadleaf(const std::string& templateName);

struct Ground {
	bool valid = false;
	float height = 0;
	int type = 8;
	Vec3 normal{0, 0, 1};
};
struct Liquid {
	bool valid = false;
	float height = 0;
	int type = 255;  // 13 for lava and self-lit liquids
};
using GroundAt = std::function<Ground(Vec2)>;
using LiquidAt = std::function<Liquid(Vec2)>;
using FloorAt = std::function<float(Vec2)>;  // the floor or roof overhead, -inf without
// Habitats.habitat: the ground, raised to a liquid more than 0.06 m over it;
// empty under a floor more than 0.10 m above.
Habitat habitat(const GroundAt& ground, const LiquidAt& liquid, const FloorAt& floor, const Scenery* scenery, Vec2 p);
using HabitatAt = std::function<Habitat(Vec2)>;

struct Record {
	int kx = 0, ky = 0, lane = 0;
	Vec3 point;  // EI
	int kind = 0;
	float seed = 0, size = 0;
};
// AmbientParticles._cell_records: a cell's lanes, in lane order.
std::vector<Record> cellRecords(uint32_t seed, const std::string& context, const std::string& biome, const HabitatAt& habitatAt, int kx, int ky);

// AmbientParticles.rebuild: keeps the 7 x 7 cells' records and admits those
// within 25 m of the focus cell's centre, row-major, at most 192.
class Admission {
public:
	void invalidate(Vec2 low,Vec2 high);
	// True when the admitted set was rebuilt.
	bool rebuild(Vec2 centre, uint32_t seed, const std::string& context, const std::string& biome, const HabitatAt& habitatAt, bool force = false);
	const std::vector<Record>& records() const { return records_; }
	size_t cachedCells() const { return cells_.size(); }
	int cellsBuilt = 0;

private:
	std::map<std::pair<int, int>, std::vector<Record>> cells_;
	int cx_ = 0x7fffffff, cy_ = 0x7fffffff;
	bool dirty_=false;
	std::vector<Record> records_;
};

// The SHADER's vertex program (for tests): the particle's EI point and its
// presence at the terrain clock. wind: the remake's wind_state (XZ direction,
// amplitude) with its direction already in EI (x, y); environment: night,
// rain, snow; threats: EI point and radius.
struct Pose {
	Vec3 point;
	float presence = 0;
};
Pose pose(const Record& r, float seconds, Vec2 windDir, float windAmplitude, Vec2 focus, float night, float rain, float snow,
	const std::vector<std::array<float, 4>>& threats);

// gfx_ambient_wildlife (game/fx/ambient_life.gd, ambient_models.gd): at most
// two ground residents (frogs on Gipat shores, cave rats and spiders, Dead
// City spiders, Ingos snow mice) and one flock of three birds by day, at the
// hashed anchors of the 3 x 3 cells of 32 m round the focus. They wander on
// the terrain clock round their home and flee units for 2.6 s; a resident
// that leaves its habitat, its floor or 42 m is removed and its cell rests 35 s.
constexpr float LifeCell = 32.0f, LifeRange = 42.0f, FleeSeconds = 2.6f, Cooldown = 35.0f, AdmitEvery = 0.75f;
constexpr int MaxGround = 2, MaxBirds = 3, MaxCooldowns = 128;
// AmbientModel.SPECS: the template, its texture and the body length (m).
struct Spec {
	const char* templ;
	const char* texture;
	float length;
};
const Spec* spec(const std::string& kind);
// Habitats.anchor: the cell's hashed point 4..28 m in.
Vec2 anchor(uint32_t seed, int kx, int ky);
// Habitats.shore: water or swamp within 0.8 m of the height 2 m away, in any of 8 directions (no scenery test).
bool shore(const HabitatAt& open, Vec2 p, float height);
// Habitats.species: the resident a habitat admits (empty for none).
std::string species(const std::string& region, const Habitat& hit, float roll, const std::function<bool()>& shoreHere);

// A unit the animals avoid: EI ground point, height and radius
// (AmbientLife.threat_radius: 9 attacking or casting, 1.8 sneaking,
// 5.5 running, 3.5 walking, 1.4 standing).
struct Threat {
	Vec2 p;
	float height = 0, radius = 0;
};
float threatRadius(bool action, bool moving, bool sneaking, bool running);
// CL-977: whether a body shown walking at `speed` (cm per second of game time) counts as moving, on every seat.
inline bool shownMoving(double speed) { return speed > 10.0; }
// AUD-49cc5c0 (threat_radius: action "attack", "hit" or "cast*"): the playing clip's .adb action is an attack (2), a
// cast (3) or a hit reaction (8). A stance cross (9), a script or briefing animation (1) and the rest are not.
inline bool fightingAct(int act) { return act == 2 || act == 3 || act == 8; }
// AUD-49cc5c0 (unit.near_screen, a VisibleOnScreenNotifier3D): a sphere of the given radius around a point in view
// space (forward, right, up from the eye) meets the view's pyramid of half-angle tangents tanX and tanY.
bool inView(float forward, float right, float up, float tanX, float tanY, float radius);
// AmbientLife.threat_at: the unit direction away from the nearest threat
// within its radius + margin (and 3 m of the height), (0, 0) for none.
Vec2 threatAt(const std::vector<Threat>& threats, Vec2 p, float margin = 0.0f, float height = INFINITY);

struct Resident {
	int id = 0;
	std::string kind;
	int kx = 0, ky = 0, lane = 0;
	Vec2 home, p, flee;
	float phase = 0, left = 0;
	Vec3 point;     // EI, the figure's ground point
	Vec2 heading;   // EI, the last move's direction
	bool moving = false, fleeing = false;
};

class Life {
public:
	struct World {
		HabitatAt habitat;  // with the scenery test
		HabitatAt open;     // without (Habitats.habitat(p, false))
		std::function<Ground(Vec2)> ground;
		std::function<bool(Vec2, float)> clearAt;
		std::function<bool(const std::string&)> available;  // the kind's figure builds
	};
	// One AmbientLife.step: seconds is the terrain clock; a jump back or of
	// more than 0.5 s starts over without residents.
	void step(const World& w, Vec2 centre, double seconds, float night, uint32_t seed, const std::string& region, const std::vector<Threat>& threats, bool wildlife = true);
	void clear();
	std::vector<const Resident*> all() const;
	size_t ground() const { return residents_.size(); }
	size_t birds() const { return flock_.size(); }
	size_t cooldowns() const { return cooldowns_.size(); }
	int created = 0, removed = 0, fled = 0;

private:
	bool move(const World& w, Resident& r, float dt, const std::vector<Threat>& threats);
	bool make(const World& w, const std::string& kind, Vec2 p, int kx, int ky, int lane, uint32_t seed, const std::vector<Threat>& threats, Resident& out);
	void rest(int kx, int ky);
	void admit(const World& w, Vec2 centre, float night, uint32_t seed, const std::string& region, const std::vector<Threat>& threats);

	std::map<std::pair<int, int>, Resident> residents_;
	std::vector<Resident> flock_;
	std::map<std::pair<int, int>, double> cooldowns_;
	std::map<std::string, bool> unavailable_;
	std::pair<int, int> flockKey_{0x7fffffff, 0x7fffffff};
	double clock_ = -INFINITY, nextAdmission_ = 0;
	int nextId_ = 1;
};

// quest_bird.gd (the original CEffectMoshka): the messenger bird that visits
// the player's hero when a whole quest completes ("q.<zone>.<quest>" = 2).
// Times are logic ticks (+ the frame's fraction); a frame's dt is at most 5.
// Phase 0 flies to a point 1.5 m beside the hero and 3.2 m up; within 5 m
// it circles (phase 1, 100 ticks, radius 1.5 at 0.2 rad a tick), then leaves
// 50 m along the tangent and 30 m up (phase 2, 150 ticks) once the terrain
// ray there is clear, rising 0.5 m a try; phase 0 timing out (200 ticks)
// also leaves. The target stays 0.5 m over the ground; a step is at most
// (fourth root of the hero distance x 0.03 + 0.3) x dt.
class QuestBird {
public:
	using GroundAt = std::function<float(float x, float y)>;
	using RayClear = std::function<bool(Vec3 from, Vec3 to)>;  // World.terrain_ray > 0.5
	using Random = std::function<float()>;                     // [0, 1)
	// _start_point: a random direction 50 m out and 30 m up; while the ray from
	// the hero's stand height + 1.5 m is blocked, 3 m higher and 5 m nearer
	// (at least 4 m); after 200 tries the last point (the remake's guard).
	static Vec3 startPoint(Vec3 hero, float standZ, const RayClear& clear, const Random& random);
	// visit: (re)starts the bird for the hero at the tick count.
	void visit(Vec3 hero, float standZ, double ticks, const RayClear& clear, const Random& random);
	// One frame at the tick count; false once the bird is gone. Step: its
	// motion this frame (the figure faces it); dt: the clip's advance in ticks.
	bool update(double ticks, Vec3 hero, float standZ, const GroundAt& ground, const RayClear& clear, const Random& random, Vec3& step, float& dt);
	void stop() { flying_ = false; }
	bool flying() const { return flying_; }
	int phase() const { return phase_; }
	Vec3 position() const { return p_; }
	Vec3 exit() const { return exit_; }

private:
	Vec3 p_, exit_;
	double last_ = 0;
	float timer_ = 0, angle_ = 0, height_ = 0;
	int phase_ = 0;
	bool flying_ = false;
};
}  // namespace ambient
}  // namespace ei
