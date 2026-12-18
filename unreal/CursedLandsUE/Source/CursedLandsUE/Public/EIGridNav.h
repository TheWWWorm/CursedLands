#pragma once

#include "Async/Future.h"
#include "CoreMinimal.h"
#include "EIFormats_directstep.h"
#include "EIFormats_nav.h"
#include "EIFormats_navheight.h"
#include "EIAuthoritySubsystem.h"
#include "Templates/SubclassOf.h"
#include "EIGridNav.generated.h"

class AAIController;
class AEIMapActor;
class AEIUnit;
class AEIUnitAI;
class UNavigationQueryFilter;

// Where units can go, asked in Unreal coordinates. Each answer comes from the
// grid when UEIGridNav::Applies() (campaign worlds) and from Recast otherwise
// (the arena, co-op, -EINoGridNav). The Recast* arguments are the old query's
// box and filter: the grid ignores them and takes the unit's movement class.
namespace EINavQuery
{
	struct FPathOptions
	{
		const AEIUnit* Target = nullptr;  // an attack's target: its stamp lifts
		double LimitM = 1e6;              // the search's limit; FPath::bFits reports it
		int64 ObjectKey = -1;             // find_object_path: this object's footprint lifts
		int32 FlatCost = -1;              // 0, 1 forced; -1 _path_to's rule: a target, or the order's table
		bool bWetFlat = false;            // the rule of a new move: the table of the cell the unit stands on
		bool bLiftAllUnits = false;       // terrain and scenery alone
		bool bPoints = false;             // fill FPath::Points
		bool bMotion = false;             // fill FPath::Motion (the grid only): the order preview's dots (CL-178)
		// Plan as the unit's fresh order would (Mover::plan: retry, and a party unit's reachGoal cell search), so an
		// order's preview shows the route the order then walks (GH-265: past a block-graph cut on a bridge the
		// preview stopped mid-deck and showed a cross while the order arrived).
		bool bFreshOrder = false;
		AActor* RecastContext = nullptr;  // the path's context; the unit when empty
		TSubclassOf<UNavigationQueryFilter> RecastFilter;
	};
	struct FPath
	{
		FVector End = FVector::ZeroVector;
		double LengthM = 0.0;
		bool bFits = false;     // path_fits(limit); Recast: the length is within it
		bool bPartial = false;  // Recast only: the grid relocates its goal instead
		int32 TurnCost = -1;    // NavGrid.path_cost; -1 unknown
		TArray<FVector> Points; // from the start point on, with bPoints
		// With bMotion, on the grid: NavGrid.motion_record of the route from the search's start, and the facing the
		// unit would turn from (preview_order_path's record, pos and facing). Empty on Recast.
		ei::nav::MotionRecord Motion;
		ei::Vec2 MotionFrom;
		double MotionFacing = 0.0;
	};
	CURSEDLANDSUE_API bool UsesGrid(const UObject* Context);
	// Whether this world generates the navmesh: not on the grid, except for the test
	// fixtures that choose their spots with Recast queries of their own (-EIKeepRecast too).
	CURSEDLANDSUE_API bool BuildsRecast(const UObject* Context);
	// Whether queries can be answered now: no Recast build under way, the grid joined.
	CURSEDLANDSUE_API bool Ready(const UObject* Context);
	// nearest_walkable: At when its cell is walkable, else the nearest open cell's
	// centre within RadiusM (0: At or nothing). No Unit: the standing human's class
	// with every stamp, as nearest_walkable; a Unit: its class, its own stamp lifted.
	CURSEDLANDSUE_API bool Project(const UObject* Context, const AEIUnit* Unit, const FVector& At, float RadiusM, FVector& Out,
		const FVector& RecastExtent, const AAIController* RecastAI = nullptr);
	// find_path. False: no route. A route that does not fit the limit still returns
	// true with bFits false, as Godot's callers test path_fits themselves.
	CURSEDLANDSUE_API bool FindPath(const UObject* Context, const AEIUnit* Unit, const FVector& From, const FVector& To, const FPathOptions& Options, FPath& Out);
	// The route ai.gd's find_spot and a ranged unit's retreat accept: within 3 d + 10
	// and, on the grid, a turn cost of at most d * COST_PER_M (d from the unit to the spot at height 0).
	CURSEDLANDSUE_API bool SpotPath(const UObject* Context, const AEIUnit* Unit, const FVector& To, FPath& Out, TSubclassOf<UNavigationQueryFilter> RecastFilter = nullptr);
	// A reachable spot round Centre, for orders that are no AI motivation.
	CURSEDLANDSUE_API bool RandomPoint(const UObject* Context, const AEIUnit* Unit, const FVector& Centre, float RadiusM, FVector& Out);
	// ai.gd find_spot: slope, friends and route rejected, Cooldown its spot_cool.
	// Recast: any reachable point in the radius, with the AI's filter.
	CURSEDLANDSUE_API bool FindSpot(const UObject* Context, AEIUnit* Unit, const FVector& At, float RadiusM, int32& Cooldown, FVector& Out, const AAIController* RecastAI);
	// NavGrid.direct_line from the unit's place; actors: unit stamps close it too.
	CURSEDLANDSUE_API bool LineClear(const UObject* Context, const AEIUnit* Unit, const FVector& From, const FVector& To, bool bActors,
		TSubclassOf<UNavigationQueryFilter> RecastFilter, const AController* RecastQuerier);
	// target_is_sealed; Recast has no such test.
	CURSEDLANDSUE_API bool Sealed(const UObject* Context, const AEIUnit* Unit, const AEIUnit* Target, float ReachCm);
}

// The remake's unit movement in a campaign world: NavGrid's cells, routes and
// stamps, GameUnit._do_move's 55 ms tick and the spline drawn between ticks
// (ei::nav, bit-exact with the remake's kernel). AEIUnitAI::MoveTo routes here
// and the path following component only keeps the request's state, so the AI's
// orders, status and completions are unchanged. -EINoGridNav keeps Recast and
// CharacterMovement; the arena and co-op still use them.
UCLASS()
class CURSEDLANDSUE_API UEIGridNav : public UEIAuthoritySubsystem
{
	GENERATED_BODY()

public:
	static UEIGridNav* Get(const UObject* WorldContext);
	uint64 SectorEntry(const AEIUnit* Unit) const;
	// CL-566 (owner, Q-129): a player's move order to a unit standing still takes its first step in the order's own
	// frame instead of at the next 55 ms tick (0-55 ms later, as the original and Godot). Held around a player's ground
	// order (AEIPlayerController::IssueGroundOrder, every seat's one path); a script's or an AI's order keeps the tick.
	struct FFirstStepNow
	{
		explicit FFirstStepNow(UEIGridNav* InNav) : Nav(InNav) { if (Nav) ++Nav->FirstStepScopes; }
		~FFirstStepNow() { if (Nav) --Nav->FirstStepScopes; }
		UEIGridNav* Nav;
	};
	int32 FirstStepsNow = 0;  // first steps taken in their order's frame (CL-566)
	int32 RetryWaits = 0, RetryArrivals = 0;  // GH-325: waits for a way shut by units, and orders that arrived after one
	// Whether this world's units move on the grid.
	bool Applies() const;
	// Applies() for one unit (an AEIUnit, its controller or one of their components). In the Autochess arena
	// only a unit whose board is fighting moves on the grid (CL-186); preparation keeps its sped-up walk-in.
	bool AppliesTo(const UObject* Context) const;
	// world.sight_ray: NavGrid.ray between two eyes, in Unreal coordinates.
	float SightRay(const FVector& From, const FVector& To) const;
	// The unit's logic position, EI metres; in a real frame the actor stands up to a tick behind it.
	bool LogicSpot(const AEIUnit* Unit, FVector2D& Out) const;
	// Direct steering on the grid, for smokes: the steps taken and refused, and whether the unit's cell is open.
	FString DirectStats(const AEIUnit* Unit);
	// unit.gd path[-1]: where its walk ends, EI metres; false without a path.
	bool PathEnd(const AEIUnit* Unit, FVector2D& Out) const;
	void RestartClockForCheck() { Accumulated = 0.0f; }
	// The logic ticks this frame holds, as Tick will count them: world.gd's one tick for every unit.
	int32 TicksDue(float DeltaSeconds) const;
	// world._stand_z, in Unreal's height.
	double StandZ(const FVector& At) const;
	void AddUnit(AEIUnit* Unit);
	// During map loading: gather the sources here and build on a worker thread.
	void BeginBuild();
	// Join the build, register the units, and prepare their routes on a worker (load audit #16): until the join the
	// grid reads as not built, as during the build, and any query joins first (EnsureGrid).
	void BeginPrepare();
	// Before play starts: join the build, register the units, prepare their routes (or join BeginPrepare's worker).
	void FinishBuild();
	// A move order. False when no route exists (_fail_order NO_PATH). OutPath is
	// the route from the unit's place, in Unreal coordinates. Target's stamp lifts;
	// ObjectKey's footprint lifts for each search (order.use_object).
	bool StartMove(AEIUnitAI* AI, const FVector& Goal, AEIUnit* Target, float AcceptCm, double LimitM, TArray<FVector>& OutPath, int64 ObjectKey = -1);
	// bReplaced: a new move request aborted this one (FPathFollowingResultFlags::NewRequest). The unit keeps its
	// velocity until the next grid step writes the new route's, so a replan does not flash the idle clip and restart
	// the walk cycle (GH-263: a troll's step, sound and shake played twice). A failed replacement still stops at that
	// step (bWasMoving writes zero).
	void EndMove(AEIUnit* Unit, bool bReplaced = false);
	// A script has stopped the old order and explicitly placed the capsule.
	void SyncPlacedUnit(AEIUnit* Unit);
	bool ReplanPostureRoute(AEIUnitAI* AI, TArray<FVector>& OutPath);
	// Session._simulate_absence: a party unit not placed yet stamps nothing and blocks nobody.
	void SetAbsent(AEIUnit* Unit, bool bAbsent);
	// GameUnit._moving: the unit stepped into a new cell on its last tick. A walker
	// reads as moving only on those ticks, which _do_attack and _approach rely on.
	bool Stepping(const AEIUnit* Unit);
	// The unit's own logic ticks of this frame, at the end of its AI's tick.
	void StepWithAI(AEIUnit* Unit, float DeltaSeconds, bool bHold = false);
	// GameUnit.future_pos: where its spline has it after that many ticks.
	bool FuturePos(const AEIUnit* Unit, int32 Ticks, FVector& Out);

	// The queries behind EINavQuery, for a world the grid applies to.
	bool QueryPath(const AEIUnit* Unit, const FVector& From, const FVector& To, const EINavQuery::FPathOptions& Options, EINavQuery::FPath& Out);
	bool NearestWalkable(const AEIUnit* Unit, const FVector& At, float RadiusM, FVector& Out);
	bool SpotPath(const AEIUnit* Unit, const FVector& To, EINavQuery::FPath& Out);
	bool RandomSpot(const AEIUnit* Unit, const FVector& Centre, float RadiusM, FVector& Out);
	bool FindSpot(AEIUnit* Unit, const FVector& At, float RadiusM, int32& Cooldown, FVector& Out);
	bool LineClear(const AEIUnit* Unit, const FVector& To, bool bActors);
	bool TargetSealed(const AEIUnit* Unit, const AEIUnit* Target, float ReachCm);
	// _posture_open: the unit's cell open to its class must be open to the new one;
	// a unit already on a closed cell also accepts a neighbour (not with bNeighbours false: set_gait's own-cell check).
	bool PostureOpen(const AEIUnit* Unit, int32 MoveClass, bool bNeighbours = true);
	// The walking unit's position i logic ticks ahead (future_pos), as (X, Y) / 100
	// in Unreal axes. False when it has no motion.
	bool PredictMove(const AEIUnit* Unit, std::array<ei::Vec2, 100>& Out);
	// The registered unit standing at this point, if any: a target order's unit.
	const AEIUnit* UnitAt(const FVector& At) const;
	bool EnsureReady();

	// Levers, lifts and scripted scenery.
	void ObjectMorph(int64 Key, float Morph);
	// SetCP's object move: the units it now covers stand beside it (AUD-d0aea87, ei::nav::Grid::placeUnitsAtObject).
	void ObjectSettled(int64 Key);
	void ObjectMoved(int64 Key, const ei::Vec3& Position);
	void ObjectRemoved(int64 Key);
	void ObjectAdded(const ei::MobObject& Record, std::shared_ptr<const ei::FigModel> Model);

	virtual void Deinitialize() override;
	virtual void TickAuthority(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIGridNav, STATGROUP_Tickables); }

	bool IsBuilt() const { return Grid.IsValid(); }
	// The built grid for read-only queries (ground type, water, max_step); null before the build.
	const ei::nav::Grid* View() const { return Grid.Get(); }
	// The lasting spell areas' cells on the grid (ei::nav::Grid::markSpellArea; ACC-92a542a).
	void MarkSpellArea(const std::vector<int>& Cells, int32 Delta) { if (Grid) Grid->markSpellArea(Cells, Delta); }
	double BuildMs = 0.0;         // sources, build and routes, wherever they ran
	double BuildGatherMs = 0.0;   // the sources, on the game thread while loading
	double BuildWorkerMs = 0.0;   // Grid::build on the worker
	double BuildWaitMs = 0.0;     // the game thread waiting for the worker
	double BuildPrepareMs = 0.0;  // prepareStaticNavigation
	double BuildPrepareWaitMs = 0.0;  // the game thread waiting for BeginPrepare's worker
	double BuildDoneAtS = -1.0;   // the world's clock when the routes were ready
	int32 Queries = 0, QueryFailures = 0, BlockedRoutes = 0;
	int32 DrawPasses = 0;         // frames whose units were drawn (CL-566: marks read the units after this)
	int32 RecastTasksPeak = 0;    // Recast build tasks seen by this world's ticks
	int32 RecastInvokersPeak = 0; // and navigation invokers
	TMap<FString, int32> RouteRefusals;
	int32 RouteRefusalLogs = 0;
	int32 Orders = 0, Arrivals = 0, Failures = 0, Blocks = 0, Replans = 0, Queues = 0, Teleports = 0, Displaced = 0;
	int32 Continuations = 0;  // GitHub #137: partial routes walked on toward their goal
	int32 PeakRows = 0;
	double RoutesMs = 0.0;
	int32 Routes = 0;
	int32 LiftedForMoves = 0;  // units liftNearby lifted for party move orders (ACC-89377d0)
	// The map under a point: the campaign's map, or the Autochess board whose 64 m cell holds it.
	const AEIMapActor* MapAt(const FVector& At) const;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEIScriptedLeaderFollowTest;
	friend class FEIMoveThroughWandererTest;  // GitHub #325
	friend class FEIGridReplanKeepsStrideTest;
	friend class FEIDirectIdleOnDeckTest;
	friend class FEICampaignDeferredMoveTest;
	friend class FEIShortHitReactionTest;
	friend class FEITacticalVillageExitTest;
	friend class FEICampaignMechanismCastTest;
	friend class FEIBriefingWalkBackTest;  // CL-654
	friend class FEICastSightTest;
	friend class FEIScriptUnitFloorTest;
	friend class FEICampaignEntryPlacementTest;
	friend class FEIScriptFuturePositionTest;
	friend class FEIStationaryFloorRiderTest;
	friend class FEIFollowWalkBudgetTest;
	friend class FEIGridAuthoredStandingFloorTest;
	friend class FEICampaignPostureRouteTest;
	friend class FEICampaignGaitNeighbourAckTest;
	friend class FEIGridCasterQueueTest;  // CursedLands.Campaign.Movement.CastersQueueOnSharedTarget (AUD-9d50b8d)
	friend class FEIGridHandleRowsTest;  // CursedLands.Campaign.Movement.RowsByHandle (AUD-7388ed7)
	friend class FEIPadLineWalkTest;  // CursedLands.Campaign.Movement.PadStickLine (AUD-1627236)
	friend class FEIGridDirectWaterSpeedTest;  // CursedLands.Campaign.Navigation.GridDirectWaterOnce (AUD-3963a30)
	friend class FEIGrowingLeverRelocationTest;  // CursedLands.Campaign.Navigation.GrowingLeverRelocatesWhatItEncloses (AUD-3656874)
	friend class FEIDirectWallSlideTest;  // CursedLands.Campaign.Movement.DirectStepSlidesAlongAWall (GAP-6751287)
	friend class FEIObjectSettledTest;  // CursedLands.Campaign.Navigation.SetCPStandsTheCoveredUnit (AUD-d0aea87)
#endif
	struct FRow
	{
		TWeakObjectPtr<AEIUnit> Unit;
		int32 Handle = -1;
		TUniquePtr<ei::nav::Mover> Mover;
		bool bOrder = false;
		bool bCostStarted = false;
		ei::Vec2 To;
		int32 TargetHandle = -1;
		int64 ObjectKey = -1;
		double Limit = 1e6;
		float AcceptCm = 0.0f;
		FVector Goal = FVector::ZeroVector;
		int64 OrderedTick = 0;
		FVector LastWritten = FVector::ZeroVector;
		float GroundFrom = 0.0f, GroundTo = 0.0f;
		TWeakObjectPtr<const AEIMapActor> FloorMap;
		uint64 FloorRevision = 0;
		std::optional<ei::navheight::FloorContact> StandingFloor;
		// The logic positions of the last two ticks: the unit is drawn between them.
		ei::Vec2 DrawFrom, DrawTo;
		bool bWasMoving = false;
		bool bWritten = false;
		int32 StepsAhead = 0;  // ticks its AI has stepped it this frame, before the world's pass
		// GH-325 (owner, Q-126): a way shut by units keeps the order's goal for a while (bounded retries) instead of
		// ending it: the tick the wait ends (-1: not waiting), how many waits this order had, and whether the wait
		// came from a partial route without headway (that one still ends silently, as an arrival).
		int64 RetryUntil = -1;
		int32 RetryWindows = 0;
		bool bRetryArrives = false;
		// CL-566: ordered from standing still under FFirstStepNow; its first step is drawn from the frame's phase.
		bool bStartNow = false;
		float StartPhase = -1.0f;
		// Direct control steered on the grid (_do_direct_move): the guided corner route, and whether Draw places it.
		ei::direct::TerrainGuide DirectGuide;
		bool bDirectGrid = false;
		int32 DirectSteps = 0, DirectRefused = 0;
	};
	bool EnsureGrid();
	bool JoinPrepare();  // BeginPrepare's worker, if one runs: wait, then the grid is live again
	bool PlanRoute(FRow& Row, const ei::Vec2& To, double Limit);
	bool ContinueIncomplete(FRow& Row);  // GitHub #137
	ei::Vec2 SearchStart(const FRow* Row, const AEIUnit* Unit, const FVector& From) const;
	float GroundZ(const FVector& At, const FVector& FromFeet, const AEIUnit* Ignore = nullptr) const;
	void Register(FRow& Row);
	FRow* RowOf(const AEIUnit* Unit);
	// The row registered with the grid under a unit handle (AUD-7388ed7: the blocker, the wait chain and the
	// relocations searched every row for it).
	FRow* RowOfHandle(int32 Handle) const;
	void LogicTick(double Now);
	void UnitTick(FRow& Row, double Now);
	void UpdateStandingFloor(FRow& Row, AEIUnit& Unit, const FVector& At, bool bAcquire);
	void Block(FRow& Row, const ei::nav::Mover::Step& Step);
	void Finish(FRow& Row, bool bArrived, bool bCounted = true);
	void Draw(FRow& Row, float Fraction);
	float StandZ(const AEIUnit* Unit, const FVector& From, const FVector& At) const;
	void Displace(const std::vector<ei::nav::RelocatedUnit>& Units);

	TUniquePtr<ei::nav::Grid> Grid;
	TUniquePtr<ei::nav::Grid> Building;  // the worker's until the join
	TFuture<double> BuildTask;           // the build's milliseconds, negative on failure
	TUniquePtr<ei::nav::Grid> Preparing;  // BeginPrepare's worker's until the join (Grid is null meanwhile)
	TFuture<double> PrepareTask;          // prepareStaticNavigation's milliseconds
	int32 RowsAtPrepare = 0;              // rows added during the prepare register at the join
	TArray<TFunction<void()>> PendingObjects;  // object changes before the join, in order
	bool bPrepared = false;
	TArray<TUniquePtr<FRow>> Rows;
	TMap<TWeakObjectPtr<const AEIUnit>, FRow*> ByUnit;
	TMap<int32, FRow*> ByHandle;  // the rows with a handle (>= 0); the grid never reuses one
	int64 CompletedTicks = 0;
	float Accumulated = 0.0f;
	int32 FirstStepScopes = 0;
	bool StartRetry(FRow& Row, bool bArrives);
	bool FarFromGoal(const FRow& Row) const;
	bool UnitsNear(const FRow& Row) const;
	friend class FEIFirstStepNowTest;
	bool bBuildFailed = false;
	int8 AppliesCache = -1;
};
