#pragma once
// Engine-independent port of the Godot remake's unit navigation rules:
// game/src/game/nav_grid.gd, nav_blocks.gd, nav_turn.gd, nav_spline.gd, the
// movement parts of unit.gd and the kernels in game/src/native/source (the
// code Godot actually runs: nav_build.h, nav_topology.h, nav_kernel.cpp,
// window_frontier.h, nav_turn.h, motion_spline.h, unit_query.h).
//
// Integer costs, tie order, float32 stores and binary64 intermediates follow
// the source; see unreal/handoff/records/nav-port.md for the motor
// contract and for what was compared against Godot.
//
// Dropped because Godot's exact_search no longer reaches them: AStarGrid2D and
// its weights, the region labels (Layer.comp), the band / cost search with its
// bmin bounds, the line-of-sight smoothing and _stamp_descent. The path memo
// is a validated cache that cannot change a result, and is left to the caller.
// `extra` in find_path only stamped the A* layer, so it has no counterpart.
//
// No engine types here. A Grid is used from one thread at a time except where
// a function says otherwise; each movement class owns a separate route graph.
#include "EIFormats.h"

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace ei {
namespace nav {

constexpr double CellMetres = 0.5;
constexpr double TickSeconds = 0.055;       // GameUnit.TICK
constexpr double RotateSpeedMult = 100.0;   // ai.reg RotateSpeedMult
constexpr double SpeedScale = 0.5 / 0.055;  // cells per tick to metres per second
constexpr int Border = 3;
constexpr int WalkClass = 3;
constexpr int BlockCells = 8;
constexpr int WindowCells = 32;
constexpr int DirectCells = 25;
constexpr int SlopeMid = 1023;
constexpr int FlatCost = 0x400;
constexpr int StepStraight = 0x400;
constexpr int StepDiagonal = 0x5a8;
constexpr int TurnCostPer45 = 600;
constexpr int FloorGround = 7;
constexpr int SpanMax = 1020;
constexpr int NoRoute = 0x7fffffff;
constexpr int SplineBatch = 32;             // GameUnit._build_motion
constexpr double ReferenceRadius = 0.5;     // NavGrid.R_REF
constexpr double ClassHeight[8] = {2.0, 0.4, 1.0, 1.6, 2.2, 1.7, 3.0, 6.0};
constexpr int StepCostTable[16] = {-1, 0x6400, 0x77ec, 0x8bd8, 0x2ff8, 0x37f0, 0x3ffc, 0xdfc,
	0xfff, 0x11fd, 0x1400, 0x666, 0x732, 0x800, 0x400, 0x4cc};
// AIMap::StandsOnCheapCell (rebuild ai/ai_movement.cpp:109-123): a unit may run only on a cell whose pass cost
// is above 0 and below 12000 (kExpensive); values 1-6 (0x6400 ... 0x3ffc) are too costly, 0 is closed.
inline bool runsOnCell(int cellValue) {
	const int cost = cellValue > 0 && cellValue < 16 ? StepCostTable[cellValue] : -1;
	return cost > 0 && cost < 12000;
}
// UnitServer::UpdateSneak (rebuild combat/combat_motion.cpp:217-262), once a tick: a walking unit that wants to
// run starts only on a cheap cell; a running one keeps running while the cell is cheap, and on a costly cell
// (or once it stops wanting to) walks after 5 more ticks; back on cheap ground it runs again (ACC-7fcc3b4).
struct TerrainGait {
	bool running = false;
	int wait = 0;
};
inline bool terrainGaitStep(TerrainGait& g, bool wantsRun, bool cheapCell) {
	if (g.running) {
		if (wantsRun && cheapCell) {
			g.wait = 0;
			return true;
		}
		if (++g.wait <= 5 && wantsRun) return true;
		g.running = false;
		return false;
	}
	if (!wantsRun || !cheapCell) return false;
	g.running = true;
	g.wait = 0;
	return true;
}
constexpr int SpeedByValue[16] = {-1, 512, 614, 716, 614, 716, 819, 716, 819, 921, 1024, 819, 921,
	1024, 1024, 1228};

struct CellPos {
	int x = -1, y = -1;
	bool operator==(const CellPos& o) const { return x == o.x && y == o.y; }
	bool operator!=(const CellPos& o) const { return !(*this == o); }
};

// Rect2i: half open, with its grow / intersection / merge / expand rules.
struct CellRect {
	int x = 0, y = 0, w = 0, h = 0;
	int endX() const { return x + w; }
	int endY() const { return y + h; }
	bool hasArea() const { return w > 0 && h > 0; }
	bool hasPoint(CellPos p) const { return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h; }
	bool intersects(const CellRect& o) const {
		return x < o.x + o.w && x + w > o.x && y < o.y + o.h && y + h > o.y;
	}
	CellRect grown(int by) const { return {x - by, y - by, w + 2 * by, h + 2 * by}; }
	CellRect intersection(const CellRect& o) const;
	CellRect merged(const CellRect& o) const;
	CellRect expandedTo(CellPos p) const;
	bool operator==(const CellRect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
	bool operator!=(const CellRect& o) const { return !(*this == o); }
};

// NavGrid.round_even (x87 FISTP, ties to even) and roundi (ties away from zero).
int64_t roundEven(double value);
int64_t roundAway(double value);
CellPos cellOf(Vec2 metres);
Vec2 centerOf(CellPos cell);
int octileCells(int dx, int dy);  // NavBlocks._octile

// Unit stamps.
int stampKey(double radius);
int stampThreshold(double radius);
int stampValue(int key, int dx, int dy);
int signedStamp(int value);
// 0 a free step, 1 blocked by the standing layer, 2 by the moving layer.
int stampStepLayer(int primaryNow, int primaryNext, int movingNow, int movingNext, double radius);

// GameUnit._class_of / body_radius / _movement_byte + _move_base.
int moveClassOf(float width, float height);
float bodyRadius(float radiusBase, bool partyUnit, bool highFlyer);
int movementByte(double value, double scale);
double moveBase(double postureSpeed, double tuningMove, double woundFactor);
int headingIndex(double facing);       // NavTurn.heading
int turnEndCost(Vec2 endMetres);       // NavTurn.end_cost
// PAR-e2b513d, game.exe's ground heights in float (ei-rebuild ai_map_load.cpp:185-198, 218-231, 256): a vertex is
// altitude x maxZ x 32769 / 2^31; a cell its own corner x 0.5 + the two beside it x 0.25; its level
// RoundEven(height x (511 / maxZ)).
inline float navVertexHeight(uint16_t altitude, float maxZ) { return float(altitude) * maxZ * (32769.0f / 2147483648.0f); }
inline float navCellHeight(float own, float beside1, float beside2) { return own * 0.5f + (beside1 + beside2) * 0.25f; }
inline int navHeightUnits(float height, float maxZ) {
	return maxZ > 0.0f ? int(std::nearbyint(height * (511.0f / maxZ))) : int(std::nearbyint(height));
}

// What EITerrain hands NavGrid._build_cells.
struct CellSource {
	int quadsX = 0, quadsY = 0, vertexWidth = 0;
	double maxAltitude = 0;
	std::vector<float> heights;               // vertexWidth * (quadsY + 1)
	std::vector<float> water;                 // quads; -inf none; empty allowed
	std::vector<uint8_t> ground;              // quads; empty: every cost 2
	std::vector<uint8_t> liquidGround;        // quads; 255 none
	std::vector<uint8_t> waterMaterial;       // quads
	std::array<uint8_t, 256> liquidApplies{}; // material type 2 or 3: the tile's ground applies
	std::array<int, 32> costOf{};             // tiledesc CostMul per ground type
};
// Terrain stores float products; Godot stores double products narrowed to
// float. The heights use the raw samples and the water levels are recovered
// from their 16-bit values, so the narrowing matches.
CellSource cellSource(const Terrain& terrain, const reg::File& tiledesc);

struct ObjectSource;
// Several copies of one board side by side in one grid (the Autochess arena: every courtyard is the
// same, each in its own 64 m cell). Godot gives each board its own NavGrid, whose edge ends every
// route; here a one-quad seam ring of an otherwise unused ground type with a negative cost
// (valueOf: no step for any class) closes each copy, so no unit walks into a neighbour's board.
// The objects are copied once per board, offset by the board's size. False when the board cannot
// be tiled (bad sizes, or no free ground type for the seam).
bool tiledSources(const CellSource& board, const std::vector<ObjectSource>& objects, int across, int down,
	CellSource& cells, std::vector<ObjectSource>& placed);

struct ObjectSource {
	MobObject record;
	std::shared_ptr<const FigModel> model;
};
// The objects a map places (world.gd / NavGrid.build_start): no units, a
// template with a non-empty model, in record order. `lookup` is called once per
// template, on the calling thread. `mobFile`, the bytes Mob::load read, restores
// each record's authored rotation: Mob normalizes it once by division and Godot
// once by the reciprocal, and that last ulp moved a floor sample across a cell
// boundary (zone18 cell 504,200). Without it a few boundary samples may differ.
// questFile: an active side quest's own .mob, whose merged records keep their authored rotations too (AUD-0c1192d).
std::vector<ObjectSource> mapObjects(const Mob& mob,
	const std::function<std::shared_ptr<const FigModel>(const std::string&)>& lookup,
	const Bytes* mobFile = nullptr, const Bytes* questFile = nullptr);

struct Span {
	int bottom = 0, top = 0, kind = 0;
	int64_t key = 0;
	bool operator==(const Span& o) const { return bottom == o.bottom && top == o.top && kind == o.kind; }
};

// One movement class's passability.
struct Layer {
	int cls = WalkClass;
	std::vector<uint8_t> raw, land;
	std::vector<int> cost;  // the step cost table entry; 1024 in cells never open
};

struct UnitInit {
	Vec2 pos;
	float radius = 0.5f;
	int moveClass = WalkClass;      // GameUnit.move_class() at the current posture
	int standingClass = WalkClass;  // GameUnit._classes[2]
	bool moving = false, dead = false;
};
struct UnitRow {
	Vec2 pos;
	float radius = 0.5f;
	int moveClass = WalkClass, standingClass = WalkClass;
	bool moving = false, dead = false, registered = false;
	CellPos occupied;     // _occ_cell, -1 while moving
	double occupiedRadius = 0;
	// track_unit's early-out key
	bool trackedValid = false, trackedStanding = false, trackedDead = false;
	Vec2 trackedPos;
	float trackedRadius = 0;
	// Spell searches traverse the sector's most recent arrivals first.
	int sectorX = 0, sectorY = 0;
	uint64_t sectorEntry = 0;
};

struct PathQuery {
	Vec2 from, to;
	int cls = WalkClass;
	bool flat = false;
	// The mover's facing. NaN: no turn pass (a query without a unit or facing).
	double facing = std::numeric_limits<double>::quiet_NaN();
	double limit = 1e6;
	double minRadius = 0;
	bool retry = false;
	// A party unit's fresh order (Mover::partyUnit && freshOrder): when the block graph stops short of the goal,
	// look over every cell once (GitHub #260). Not set for AI searches or replans.
	bool reachGoal = false;
	bool hasMovingAt = false;
	Vec2 movingAt;
	double moverRadius = ReferenceRadius;
	std::vector<int> lifted;  // the mover first, then an attack's target
	std::vector<int> avoid;   // stamped once more as standing (arena formations)
};
struct PathResult {
	std::vector<Vec2> path;     // metres, one per cell; the last is the real end
	std::vector<int32_t> cells; // flat indices, parallel to path
	Vec2 end;
	int blocks = 0;
	int turnCost = -1;
	bool cellSearch = false;  // the fresh order's full cell search found it (GitHub #260)
	// GitHub #137: the carrier's window failed more than 15 cells out (5b9c90 sets the request's +0x6d and stores
	// this end); the walk goes on toward the requested goal from there (5bb900).
	bool partial = false;
	bool empty() const { return path.empty(); }
};

// NavGrid.motion_record: cells from the unit's own cell, ushort step factors.
struct MotionRecord {
	std::vector<CellPos> cells;
	std::vector<int> values;
};

struct BlockHit {
	int unit = -1;
	bool standing = false;
	explicit operator bool() const { return unit >= 0; }
};

struct RelocatedUnit {
	int unit = -1;
	Vec2 pos;
	bool ok = false;  // place_unit found a spot; orders must be dropped either way
};

struct Placement {
	bool ok = false;
	Vec2 point;
};

// NavBlocks.relocate. `point` is in cell space (metres x 2): the goal itself when
// its own cell is open, else inside the new cell, 0.49 towards the goal.
struct GoalRelocation {
	bool ok = false;
	CellPos cell;
	Vec2 point;
};

struct Graph;
struct Footprint;

// One movement class's arrays for Grid::refineSupplied.
struct TurnFixture {
	int width = 0, height = 0, cls = WalkClass, threshold = 0;
	std::vector<uint8_t> land;        // 1 closed
	std::vector<int> cost, heightSteps, stamps, slope;
};

class Grid {
public:
	Grid();
	~Grid();
	Grid(const Grid&) = delete;
	Grid& operator=(const Grid&) = delete;

	// ---- loading. Everything here may run on one worker thread while the
	// caller places objects, as NavGrid.build_start does; it touches only this
	// Grid and the sources. `threads` 0 uses the hardware count.
	bool build(const CellSource& source, const std::vector<ObjectSource>& objects, unsigned threads = 0);
	// The layers of `classes` not built yet, one lane per class.
	void buildLayers(const std::vector<int>& classes, unsigned threads = 0);
	// prepare_static_navigation: one lane per class over its own route graph,
	// from the live units' cells. Call after restoring doors and actors and
	// before play resumes; nothing else may use this Grid until it returns.
	void prepareStaticNavigation(unsigned threads = 0);
	// The last preparation's lanes for each class's block edges and the blocks they took (the load profile).
	unsigned preparedEdgeLanes() const { return preparedEdgeLanes_; }
	size_t preparedEdgeBlocks() const { return preparedEdgeBlocks_; }

	int width() const { return width_; }
	int height() const { return height_; }
	double altitude() const { return altitude_; }
	bool in(CellPos c) const { return c.x >= 0 && c.y >= 0 && c.x < width_ && c.y < height_; }
	int indexOf(CellPos c) const { return c.y * width_ + c.x; }
	CellPos cellAt(int index) const { return {index % width_, index / width_}; }
	int revision() const { return revision_; }  // map_rev

	// Raw arrays for tools and tests.
	const std::vector<int>& heightSteps() const { return steps_; }
	const std::vector<float>& heightMetres() const { return metres_; }
	const std::vector<int>& groundCost() const { return cost_; }
	const std::vector<float>& depth() const { return depth_; }
	const std::vector<uint8_t>& steep() const { return steep_; }
	const std::vector<uint8_t>& dryClosed() const { return dryRaw_; }
	const std::vector<uint8_t>& special() const { return special_; }
	const std::vector<uint8_t>& liquidType() const { return liquid_; }
	const std::vector<int>& slopeTable(int cls) const { return slopes_[cls == 0 ? 0 : 1]; }
	const std::vector<Span>* spansAt(int index) const;
	size_t floorCells() const { return floors_.size(); }
	size_t footprints() const;
	const Layer& layer(int cls);

	// ---- per-class passability and step cost
	int cellValue(int index, int cls) const;   // _cell_value (wet or spanned cells)
	bool walkable(Vec2 p, int cls = WalkClass);    // land and the R_REF stamps
	bool walkableFor(int unit, Vec2 p, int cls);   // the same with the unit's own stamp lifted
	bool cellOpen(Vec2 p, int cls);
	bool cellOrNeighbourOpen(Vec2 p, int cls);
	bool cellWet(Vec2 p) const;
	int cellGround(Vec2 p) const;                  // -1 off the map
	double cellHeight(Vec2 p) const;
	// NavGrid.max_step: the largest height difference (m) between successive cells on
	// a -> b, walked in round(|b - a| / 0.5) steps of 16.16 fixed-point cells; 100 when
	// an end is off the map, 1 for a = b.
	double maxStep(Vec2 a, Vec2 b) const;
	double quantizedCellHeight(Vec2 p) const;
	double cellSlope(Vec2 p) const;
	// The per-cell speed factor of the step from p's cell into q's, 1 = ground.
	double stepFactor(Vec2 p, Vec2 q, int cls) const;
	// NavGrid.ray: 0 where the segment (heights in metres), walked in round(|b - a| / 0.5) steps,
	// runs at or below a cell's height or off the map; else 0.99 per crown span and 0 per other
	// span it passes, at least 0.0001 once it has passed any.
	double ray(Vec2 a, double za, Vec2 b, double zb) const;
	// _step_cost: the cost of the step between flat indices, -1 refused.
	int stepCost(int from, int to, int cls, bool flat);
	Vec2 nearestWalkable(Vec2 p, double radius = 6.0, int cls = WalkClass);
	Vec2 nearestWalkableFor(int unit, Vec2 p, double radius = 6.0, int cls = WalkClass);
	Placement placeUnit(Vec2 start, Vec2 goal, int cls, double radius, const std::vector<int>& lifted = {});
	bool directLine(int unit, Vec2 to, bool actors = true);

	// ---- search
	PathResult findPath(const PathQuery& query);
	// GitHub #260: the cheapest route over every cell (stepCost, no unit stamps) from start to goal; empty
	// when the goal cannot be reached. findPath uses it for a fresh order the block graph does not reach.
	// A failed search's flood is remembered (until the grid changes): another start inside it fails at once, so a
	// group ordered to an unreachable spot floods once.
	std::vector<int32_t> cellRoute(CellPos start, CellPos goal, int cls, bool flat);
	int cellSearches = 0, cellSearchRoutes = 0, cellSearchMemoHits = 0;
	// The goal relocation findPath applies first; `connected` also requires the
	// mover's block component, as its second attempt does.
	GoalRelocation relocateGoal(const PathQuery& query, bool connected = false);
	// find_object_path: lifts the object's own footprint for the search.
	PathResult findObjectPath(PathQuery query, int64_t objectKey, std::vector<int>* liftedCells = nullptr);
	MotionRecord motionRecord(Vec2 from, const std::vector<Vec2>& path, int cls) const;
	// cells_cost: NavTurn.refine's cost of an existing route for a new facing.
	int cellsCost(const std::vector<int32_t>& cells, double facing, Vec2 end, int cls, bool flat, const PathQuery& stamps);
	// NavTurn.refine over supplied arrays alone (the parity adapter): no terrain,
	// objects or units. False when the supplied stamps do not cover the route.
	static bool refineSupplied(const struct TurnFixture& fixture, const std::vector<int32_t>& cells, double facing, Vec2 end,
		bool flat, std::vector<int32_t>* out, int* cost);
	bool targetIsSealed(int mover, int target, double reach);
	// path_fits, from the query's limit and the result's block count.
	static bool pathFits(const PathResult& result, double limit);

	// ---- units. A handle is the registration order, GameUnit._seq - 1.
	int addUnit(const UnitInit& init);
	void removeUnit(int unit);   // untrack_unit
	const UnitRow& unit(int handle) const { return units_[size_t(handle)]; }
	size_t unitCount() const { return units_.size(); }
	void setUnitPos(int unit, Vec2 pos);         // GameUnit.pos setter (rebuckets)
	void setUnitMoving(int unit, bool moving);   // _moving
	void setUnitDead(int unit, bool dead);
	void setUnitRadius(int unit, float radius);  // body_radius() changed
	void setUnitClass(int unit, int moveClass, int standingClass);
	void trackUnit(int unit);                    // track_unit, after each unit tick
	// units_around (alive) / units_all_around, in registration order.
	std::vector<int> unitsAround(Vec2 p, double radius, bool alive = true) const;

	// The unit stopping `unit` stepping to q, NavGrid.step_blocker. The spline
	// walker passes its next node's cell.
	BlockHit stepBlocker(int unit, Vec2 q, CellPos nextCell = {}) const;
	int steeringBlocker(int unit, Vec2 q) const;  // direct control sweep; -1 none

	// ---- region updates: objects, levers, lifts
	int64_t addObject(const MobObject& record, std::shared_ptr<const FigModel> model);
	bool removeObject(int64_t key);
	bool moveObject(int64_t key, Vec3 position);
	// SetCP (0x4b6760 case 0x8e): after an object's move, each unit within twice its radius whose cell it closed is
	// put on the nearest open cell (CanLeaveCell -> 0x5ba9d0). SetCPFast (0xad) skips this.
	std::vector<RelocatedUnit> placeUnitsAtObject(int64_t key);
	// set_object_t. Units whose cell closed are returned already placed: the
	// motor must drop their orders, path and motion, and stand them idle.
	std::vector<RelocatedUnit> setObjectMorph(int64_t key, float morph);
	double objectRadius(int64_t key) const;  // NaN for an unknown object
	void updateRegion(CellRect region);      // _update_region
	// A lasting spell area over these cells (delta +1 when it starts, -1 when it ends; areas may overlap).
	// AIMap's kind-3 occluder (rebuild ai/ai_refresh.cpp:55-57, :237-241): a covered cell's cost doubles after the
	// impassable test, so units plan around the area where they can but may still cross it (ACC-92a542a).
	void markSpellArea(const std::vector<int>& cells, int delta);
	bool spellAreaAt(int index) const { return spellArea_.count(index) != 0; }
	uint64_t spellAreaRevision() const { return spellAreaRevision_; }
	// No Godot counterpart: SetWaterLevel moves only the presentation there and
	// nav_grid.gd keeps the depths of the build. Call only to diverge on purpose.
	void setWaterLevels(const std::vector<float>& quads);
	// Godot's graph keeps its relocation bounds across update_region although the component numbers they are keyed
	// by are renewed there (AUD-b50ee82: a later relocation can use another component's bounds; the original has no
	// such cache). The port renews them; true keeps Godot's lifetime, for the comparison with its nav goldens only.
	void keepRelocationBoundsAcrossEdits(bool keep) { keepRelocationBounds_ = keep; }
	// PAR-a549e05: game.exe LimitSteepCells (FUN_005b8710) takes levels 5 and 6 from
	// one cell per steep cell, not its four neighbours: over 60 degrees the first neighbour (+x, -x, +y, -y) past the
	// climb limit, for a 40-60 degree cell the one two to +x (table entry 4 at 0x7916bc, a read past the four).
	// The port follows it exactly (owner, Q-175). False keeps Godot's four neighbours, for the comparison with its nav
	// goldens only; set before build.
	void useOriginalSteepClosing(bool on) { originalSteep_ = on; }
	// The cell a steep cell takes from classes 5 and 6 under the original's rule, or -1.
	int originalSteepClosed(int index) const;

private:
	// One cell's water as the build sets it (AUD-53b0729): its depth, and its liquid ground type and base cost where
	// a liquid lies deep enough, else its own ground's cost. Returns whether any of them changed.
	bool setCellWater(size_t i, size_t q, double dep);
	friend struct Graph;
	unsigned preparedEdgeLanes_ = 0;
	size_t preparedEdgeBlocks_ = 0;
	bool keepRelocationBounds_ = false;
	bool originalSteep_ = true;
	friend class Mover;
	enum class RegionEdit { Permanent, ObjectSearch, ObjectProbe };
	void refreshRegion(CellRect region, RegionEdit edit);
	CellRect objectLayerRegion(int64_t objectKey) const;
	std::vector<int> closedCells(CellRect region, int cls);
	void retainOpenedCells(std::vector<int>& cells, int cls);
	std::vector<int> cellsOpenedByObjectLift(int64_t objectKey, int cls);
	struct StampContext;
	void buildCells(const CellSource& source);
	void buildRest();
	void buildSlopeTables();
	int steepAt(int index) const;
	void dryCell(int index);
	void applyFloor(int index);
	std::vector<uint8_t> fixedSet(int cls) const;
	void buildLayerInto(Layer& out, const std::vector<uint8_t>& fixed) const;
	int closedAt(CellPos c, int group, const std::vector<uint8_t>& raw) const;
	Layer& mutableLayer(int cls);
	Graph& graphFor(int cls);
	std::shared_ptr<Footprint> footprintOf(const MobObject& record, const FigModel& model, float morph) const;
	void putFootprint(int64_t key, const Footprint& fp);
	void takeFootprint(int64_t key, const Footprint& fp);
	int64_t nextObjectKey(int64_t wanted);
	void stampOccupied(CellPos cell, double radius, int add);
	bool solid(CellPos c, int cls);
	std::vector<int> paintStamps(CellRect rect, const StampContext& context) const;
	std::array<std::vector<int>, 2> placementLayers(CellRect rect, const std::vector<int>& lifted) const;
	StampContext contextOf(const PathQuery& query) const;
	GoalRelocation relocate(const PathQuery& query, const StampContext& context, bool connected);
	PathResult findNative(const PathQuery& query, const StampContext& context);
	bool refineTurn(const std::vector<int32_t>& cells, double facing, Vec2 end, int cls, bool flat,
		const StampContext& context, std::vector<int32_t>* out, int* cost);
	bool legClear(int cls, Vec2 a, Vec2 b, bool actors);
	int lineCost(int cls, Vec2 a, Vec2 b, bool actors);
	BlockHit stepBlockerPass(int unit, Vec2 q, CellPos cq, bool excludeSeparating, const std::vector<int>& rows) const;
	void rebucket(int unit);
	void unbucket(int unit);

	int width_ = 0, height_ = 0;
	int revision_ = 0;
	// Temporary object lifting refreshes queries but does not alter these fences.
	uint64_t topologyRevision_ = 0;
	// cellRoute's last failed search (GitHub #260): its goal, class and the cells its flood reached; cleared by any
	// grid edit (refreshRegion, buildCells).
	struct CellMiss {
		bool valid = false;
		int goal = -1, cls = -1;
		bool flat = false;
		std::vector<uint8_t> reached;
	} cellMiss_;
	std::array<std::unordered_map<int, uint64_t>, 8> closureRevisions_;
	std::unordered_map<int, uint64_t> editedChunks_;
	double altitude_ = 1;
	int floorCost_ = 1;
	int64_t nextKey_ = -1;
	int quadsX_ = 0;
	std::array<std::vector<int>, 2> slopes_;
	std::vector<float> baseMetres_, metres_, baseDepth_, depth_;
	std::vector<int> baseSteps_, steps_, baseCost_, cost_, dryCost_, occupancy_;
	std::vector<uint8_t> liquid_, steep_, dryRaw_, special_, ground_;
	std::unordered_map<int, int> spellArea_;  // cell -> number of live spell areas over it
	uint64_t spellAreaRevision_ = 0;
	CellSource source_;
	std::unordered_map<int, std::vector<Span>> spans_;
	std::unordered_map<int, std::vector<std::pair<int, int64_t>>> floors_;
	struct ObjectRow;
	std::unordered_map<int64_t, std::unique_ptr<ObjectRow>> objects_;
	std::array<std::vector<uint8_t>, 8> fixed_;  // by group 0, 1, 5, 7
	std::array<std::unique_ptr<Layer>, 8> layers_;
	std::array<std::unique_ptr<Graph>, 8> graphs_;
	std::vector<UnitRow> units_;
	uint64_t sectorSequence_ = 0;
	std::unordered_map<int64_t, std::vector<int>> buckets_;
	std::vector<int64_t> unitBucket_;
};

// ---------------------------------------------------------------- spline ----
struct SplineSample {
	Vec2 p, d;
	double v = 0;
	CellPos cell{0, 0};
	int index = 0;
	bool turning = false, active = false;
};

// MotionSplineKernel: an immutable cubic Hermite route over at most one batch.
class Spline {
public:
	struct Node { Vec2 p, d; double v = 0; CellPos cell; int pathIndex = 0; };
	struct Control { Vec2 p; int n = 0; };
	void build(Vec2 from, Vec2 to, const CellPos* cells, size_t cellCount, const int* values, size_t valueCount,
		double base, double turn, double facing, bool centerLine = false);
	SplineSample sample(double tick) const;
	double duration() const { return duration_; }
	double segmentEndAfter(double tick) const;
	double initialTurn() const { return initialTurn_; }
	const std::vector<Node>& nodes() const { return nodes_; }
	const std::vector<Control>& controls() const { return controls_; }

private:
	void buildCubicNodes(Vec2 to, const CellPos* cells, size_t cellCount, const int* values, size_t valueCount, double base);
	struct Segment { double length = 0, interval = 0; Vec2 cx, cy; };
	std::vector<Control> controls_;
	std::vector<Node> nodes_;
	std::vector<Segment> segments_;
	Vec2 start_;
	bool centerLine_ = false;
	double heading_ = 0, initialTurn_ = 0, turnRate_ = 0, turningTime_ = 0, duration_ = 0;
};

// ---------------------------------------------------------------- blocked ---
// GameUnit._blocked_by as data. The motor fills this from its own orders.
struct BlockInput {
	int self = -1, blocker = -1;
	bool standing = false;
	// party_of equal and >= 0, the blocker's held follow target is this unit,
	// and this unit's order started under two ticks ago.
	bool freshLeaderOfBlocker = false;
	// The order's type is attack or cast with a live target ...
	bool hasAttackTarget = false;
	// ... and the blocker's order is attack or cast on the same target, in the
	// same faction and movement class.
	bool blockerSharesTarget = false;
	double distanceToTarget = 0;   // dist3
	bool blockerSwinging = false;  // action == "attack" and _anim_lock > 0
	double speed = 0, blockerSpeed = 0;
	int64_t uid = 0, blockerUid = 0;
	bool headOn = false;           // headOn() of both units' next path points
	// _waiting_for: the live unit a handle queues behind, -1 none.
	std::function<int(int)> waitingFor;
};
struct BlockDecision {
	enum Action { Idle, Queue, Replan };
	Action action = Idle;
	bool cancelWaits = false;   // clear both units' _wait_on: a queue cycle
	bool hasMovingAt = false;   // pass the blocked point to the next search
};
BlockDecision decideBlocked(const BlockInput& input);
bool headOn(bool hasPath, Vec2 pathNext, Vec2 pos, bool blockerHasPath, Vec2 blockerNext, Vec2 blockerPos);

// _retry_group_move's clock. `memberStillMoving` is the scan of the same click's
// other members within 6 m. Returns true while the failed order should wait.
struct GroupRetry {
	bool armed = false;
	double until = 0, nextAt = -std::numeric_limits<double>::infinity();
	bool retry(double now, bool hasGroup, bool memberStillMoving);
	void reset() { armed = false; nextAt = -std::numeric_limits<double>::infinity(); }  // the unit moved
};

// ----------------------------------------------------------------- mover ---
// The path and spline state of one unit: GameUnit._path_to, _ensure_motion,
// _build_motion, _step_along_path and _motion_future_sample.
// UnitServer::LiftNearby (rebuild combat/combat_motion.cpp:356-386, called by StartMove and PlanMove): a party
// unit's move order in a battle zone plans with, when the goal is more than 4 m away, every unit within 4 m of the
// goal that is not in the party lifted off the map, and the party members that are moving or following the mover.
// The lifted units are back once the plan is made. Positions in metres (EI plane).
struct LiftCandidate {
	int handle = -1;
	Vec2 pos;
	bool party = false;         // in the mover's player's group
	bool moving = false;        // a party member walking a move order
	bool followsMover = false;  // a party member whose leader is the mover
};
std::vector<int> liftNearby(Vec2 moverPos, Vec2 goal, bool moving, const std::vector<LiftCandidate>& others);

class Mover {
public:
	Mover(Grid& grid, int unit) : grid_(&grid), unit_(unit) {}
	double facing = 0;
	std::vector<Vec2> path;     // the public remaining path; empty when arrived
	bool flatCost = false;      // path_flat_cost
	bool partyUnit = false;     // controller >= 0 (no block-route retry)
	// A fresh order's first plan: the block-route retry for every unit. Native 5b23a0 (called before the
	// planner 5bb350 by the order starts 548700 / 54df50 / 54e600 / 554830) sets the request's +0x6f, which
	// 5bb350 passes on as the retry with +0x6e (no controller) and clears after the plan; the walk's own
	// replan (547890) does not set it. Cleared by the next plan (GitHub #137).
	bool freshOrder = false;
	// GitHub #137: the last plan ended at a partial route's end (PathResult::partial). Arriving there, the walk
	// plans on toward the order's goal (5bb900 -> 5bb350 with limit 1e6) and ends only if that plan fails.
	bool incomplete = false;
	double base = 0, turn = 0;  // _move_base(), _move_base(true) * RotateSpeedMult
	double pathLimit = 1e6;
	int planBlocks = 0;
	bool hasAvoidAt = false;
	Vec2 avoidAt;
	bool moving = false;        // stepped this tick
	double moveSpeed = 0;       // metres per second, for gait and animation
	int waitOn = -1;
	// Lifted for the next plan only (liftNearby on a party move order's first plan), then cleared.
	std::vector<int> liftOnce;
	// AUD-1627236: the stick's move order (unit.gd order.line, a remake input mode). Its plan is the straight line to
	// the goal when the unit can walk it as it stands (Grid::directLine) and no blocker is being planned round
	// (hasAvoidAt); the walk then goes straight at the unit's speed, turning its facing at its turn rate and stopping
	// at a movement blocker (unit.gd _step_line_path). Otherwise the ordinary search and spline.
	bool line = false;
	bool walkingLine() const { return lineWalk_ && !path.empty(); }

	// _path_to. `target` is the attack target's handle (-1 none); flatOverride
	// -1 keeps the rule: a target or the order's path_flat_cost. It does not
	// replace `path`; as in Godot its plan is still picked up by the next step.
	PathResult plan(Vec2 to, int target = -1, int flatOverride = -1, double limit = 1e6);
	PathResult planToObject(Vec2 to, int64_t objectKey, double limit = 1e6);
	// `path = _path_to(...)`.
	bool pathTo(Vec2 to, int target = -1, int flatOverride = -1, double limit = 1e6);
	struct Step {
		bool arrived = false;
		bool blocked = false;
		bool topologyBlocked = false;  // permanent static closure on the cached route
		bool topologyRetry = false;    // one recovery per durable geometry revision
		bool vetoed = false;  // `allowed` refused the point: fail the order (arrived is set)
		BlockHit blocker;
		Vec2 blockedAt;
	};
	// _step_along_path for `ticks` logic ticks (1 for the 55 ms tick). The unit's
	// position is written through the Grid. The motor resets `moving` and
	// `moveSpeed` at the start of the unit's tick and calls Grid::trackUnit at
	// its end. `allowed`, when set, returns false for _outside_village_move's points.
	Step stepAlongPath(double ticks, const std::function<bool(Vec2)>& allowed = {});
	// _motion_future_sample, ticks ahead; the current position with no motion.
	SplineSample future(double ticks) const;
	bool hasMotion() const { return active_ || walkingLine(); }
	// _ensure_motion: the current path's spline, built now if the walk has not stepped since it was planned (as the
	// step builds it). future_pos builds it the same way (AUD-dd3f833: a leader that has not moved yet).
	bool ensureMotion();
	const Spline& spline() const { return spline_; }
	double motionTick() const { return tick_; }
	int motionOffset() const { return offset_; }
	int motionCount() const { return count_; }
	const std::vector<CellPos>& motionCells() const { return cells_; }
	void clear();

private:
	void remember(const PathResult& result, double limit, std::optional<int64_t> objectKey = std::nullopt,
		std::vector<int> liftedCells = {});
	bool crossesNewClosure(Vec2 from, Vec2 to, int cls);
	void buildBatch(Vec2 from, double angle);
	Step stepLine(double ticks, const std::function<bool(Vec2)>& allowed);
	Grid* grid_;
	int unit_;
	bool active_ = false, planned_ = false, pathCurrent_ = false, lineWalk_ = false;
	std::vector<Vec2> plannedPath_;
	MotionRecord plannedRecord_;
	Vec2 plannedFrom_;
	uint64_t plannedRevision_ = 0, motionRevision_ = 0;
	std::optional<int64_t> plannedObjectKey_, motionObjectKey_;
	std::vector<int> plannedLiftedCells_, motionLiftedCells_;
	uint64_t currentLiftedRevision_ = 0;
	int currentLiftedClass_ = -1;
	bool recoveringTopology_ = false, motionCenterLine_ = false;
	uint64_t topologyRetryRevision_ = 0;
	std::vector<int> currentLiftedCells_;
	Spline spline_;
	std::vector<CellPos> cells_;
	std::vector<int> values_;
	Vec2 goal_;
	int publicFirst_ = -1, offset_ = 0, count_ = 0;
	double motionBase_ = 0, motionTurn_ = 0, tick_ = 0;
};

// ACC-53f4846 (rebuild combat_tick.cpp:558-578): a chase heads for where the target will be in
// round((distance - reach) / closing) ticks, 2 .. 64, closing at least 0.1. The original divides metres by its mode
// speed, which is AI cells (0.5 m) a tick, so it leads half as far as metres / (metres a tick) would.
inline int chaseLeadTicks(float gapMetres, float closingMetresPerTick) {
	const float cells = closingMetresPerTick * 2.0f;
	const float divisor = cells <= 0.1f ? 0.1f : cells;
	const int ticks = int(std::nearbyint(gapMetres / divisor));
	return ticks > 64 ? 64 : ticks < 2 ? 2 : ticks; }

}  // namespace nav
}  // namespace ei
