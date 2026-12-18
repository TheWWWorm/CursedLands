#include "EIGridNav.h"
#include "EITestRolls.h"

#include "AIController.h"
#include "Async/Async.h"
#include "Components/CapsuleComponent.h"
#include "EIArenaGameMode.h"
#include "EIArenaHooks.h"
#include "EIBriefings.h"
#include "EIFigureComponent.h"
#include "EICoopGameMode.h"
#include "EICoopSessionPlayGameMode.h"
#include "EIMapActor.h"
#include "EIPathFollowingComponent.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "NavigationInvokerComponent.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "UObject/UObjectIterator.h"

namespace
{
	UEIGridNav* GridOf(const UObject* Context)
	{
		UEIGridNav* Nav = UEIGridNav::Get(Context);
		return Nav && Nav->AppliesTo(Context) ? Nav : nullptr;
	}

	const AEIArenaGameMode* ArenaOf(const UWorld* World)
	{
		return World ? Cast<AEIArenaGameMode>(World->GetAuthGameMode()) : nullptr;
	}

	// CL-547 (arena_formation_motion.gd _advance: _do_move(dt * pace), _move_speed *= pace): a preparation walk is
	// paced, its run times clamp(run x 3.5, 7, 14) m/s / run. PrepareMove runs the walker's clips at that pace
	// (CustomTimeDilation); its steps on the grid take the same pace, or it walked at its own speed on clips 3.5 to 14
	// times too fast (tiny quick steps, a slow walk-in).
	double MovePace(const AEIUnit* Unit)
	{
		const AEIArenaGameMode* Arena = Unit ? ArenaOf(Unit->GetWorld()) : nullptr;
		return Arena && Arena->PreparationWalking(Unit) ? FMath::Max(1.0, double(Unit->CustomTimeDilation)) : 1.0;
	}

	UNavigationSystemV1* RecastOf(const UObject* Context)
	{
		UWorld* World = Context ? Context->GetWorld() : nullptr;
		return World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
	}

	ei::Vec2 ToEI(const FVector& At)
	{
		return {float(double(At.X) / 100.0), float(-double(At.Y) / 100.0)};
	}

	FVector ToUE(const ei::Vec2& At, double Z)
	{
		return FVector(At.x * 100.0, -At.y * 100.0, Z);
	}

	double FacingOf(const AEIUnit* U)
	{
		return -FMath::DegreesToRadians(double(U->GetActorRotation().Yaw));
	}

	// Where a direct unit's logic stands: the actor once it steps, else where the grid last put it
	// (ei::direct::steeredShift). The capsule's settle under a millimetre is no step.
	FVector DirectLogicSpot(const AEIUnit* U, const FVector& LastWritten)
	{
		const FVector Actor = U->GetActorLocation();
		const UCharacterMovementComponent* Move = U->GetCharacterMovement();
		const bool bInput = Move && Move->GetCurrentAcceleration().SizeSquared2D() > 0.0;
		return ei::direct::steeredShift(float((Actor.X - LastWritten.X) / 100.0), float((Actor.Y - LastWritten.Y) / 100.0), bInput)
			? Actor : FVector(LastWritten.X, LastWritten.Y, Actor.Z);
	}

	float GridYawOf(const ei::Vec2& Direction)
	{
		return float(-FMath::RadiansToDegrees(FMath::Atan2(Direction.y, Direction.x)));
	}

	float HalfHeight(const AEIUnit* U)
	{
		return U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	}
}

FString UEIGridNav::DirectStats(const AEIUnit* Unit)
{
	FRow* Row = Grid.IsValid() ? RowOf(Unit) : nullptr;
	if (!Row || Row->Handle < 0) return TEXT("no-row");
	const ei::Vec2 P = Grid->unit(Row->Handle).pos;
	FString Dirs;
	for (int32 K = 0; K < 8; ++K)
	{
		const ei::Vec2 Q{float(P.x + 0.2 * FMath::Cos(K * PI / 4)), float(P.y + 0.2 * FMath::Sin(K * PI / 4))};
		const int32 Blocker = Grid->steeringBlocker(Row->Handle, Q);
		Dirs += Blocker >= 0 ? TEXT("u") : Grid->directLine(Row->Handle, Q, false) ? TEXT("+") : TEXT("-");
		if (Blocker >= 0 && !Dirs.Contains(TEXT("{")))
		{
			FString Name = TEXT("?");
			for (const TUniquePtr<FRow>& Other : Rows)
				if (Other->Handle == Blocker && Other->Unit.IsValid()) Name = Other->Unit->Prototype + TEXT("/") + Other->Unit->DisplayName + (Other->Unit->IsAlive() ? TEXT("") : TEXT(" dead")) + (Other->Unit->bPlayerUnit ? TEXT(" player") : TEXT(""));
			Dirs += FString::Printf(TEXT("{%s at %.1f,%.1f moving%d}"), *Name, Grid->unit(Blocker).pos.x, Grid->unit(Blocker).pos.y, Grid->unit(Blocker).moving ? 1 : 0);
		}
	}
	const FString Out = FString::Printf(TEXT("dirs%s open%d steps%d refused%d grid(%.1f,%.1f) actor(%.1f,%.1f)"), *Dirs, Grid->cellOrNeighbourOpen(P, Unit->MoveClass()) ? 1 : 0,
		Row->DirectSteps, Row->DirectRefused, P.x, P.y, Unit->GetActorLocation().X / 100.0, -Unit->GetActorLocation().Y / 100.0);
	Row->DirectSteps = Row->DirectRefused = 0;
	return Out;
}

UEIGridNav* UEIGridNav::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIGridNav>() : nullptr;
}

const AEIMapActor* UEIGridNav::MapAt(const FVector& At) const
{
	if (const AEIArenaGameMode* Arena = ArenaOf(GetWorld()))
	{
		return Arena->MapAt(At);
	}
	return AEIMapActor::Find(this);
}

double UEIGridNav::StandZ(const FVector& At) const
{
	const AEIMapActor* Map = MapAt(At);
	const ei::Vec2 Spot = ToEI(At);
	const double Ground = Map ? double(Map->HeightAtEI(Spot.x, Spot.y)) : At.Z / 100.0;
	return 100.0 * (Grid.IsValid() ? FMath::Max(Ground, Grid->cellHeight(Spot)) : Ground);
}

bool UEIGridNav::PathEnd(const AEIUnit* Unit, FVector2D& Out) const
{
	const FRow* Row = Unit ? const_cast<UEIGridNav*>(this)->RowOf(Unit) : nullptr;
	if (!Row || !Row->Mover || Row->Mover->path.empty())
	{
		return false;
	}
	Out = FVector2D(Row->Mover->path.back().x, Row->Mover->path.back().y);
	return true;
}

bool UEIGridNav::LogicSpot(const AEIUnit* Unit, FVector2D& Out) const
{
	const FRow* Row = Unit ? const_cast<UEIGridNav*>(this)->RowOf(Unit) : nullptr;
	if (!Row || Row->Handle < 0 || !Grid.IsValid())
	{
		return false;
	}
	const ei::Vec2 At = Grid->unit(Row->Handle).pos;
	Out = FVector2D(At.x, At.y);
	return true;
}

float UEIGridNav::SightRay(const FVector& From, const FVector& To) const
{
	return Grid.IsValid() ? float(Grid->ray(ToEI(From), From.Z / 100.0, ToEI(To), To.Z / 100.0)) : 1.0f;
}

bool UEIGridNav::Applies() const
{
	if (AppliesCache >= 0)
	{
		return AppliesCache == 1;
	}
	UWorld* World = GetWorld();
	const AGameModeBase* Mode = World ? World->GetAuthGameMode() : nullptr;
	if (!Mode)
	{
		return false;
	}
	if (const AEIArenaGameMode* Arena = Cast<AEIArenaGameMode>(Mode))
	{
		// Godot's Autochess boards fight on NavGrid as the campaign does (arena_match.gd _build_navigation); before,
		// the arena's fighters walked on Unreal's Recast mesh (CL-186, CL-193). Not cached: an online guest joins in
		// this same world, and a guest's units follow the host's frames instead of walking themselves.
		// The command line is read once: this runs from per-unit, per-frame rules (load audit LDP-8b46ffb).
		static const bool bArenaGridOff = FParse::Param(FCommandLine::Get(), TEXT("EINoGridNav"))
			|| FParse::Param(FCommandLine::Get(), TEXT("EIArenaRecast"));
		return World->IsGameWorld() && !Arena->OnlineGuest() && !bArenaGridOff;
	}
	const bool bApplies = World->IsGameWorld() && Cast<AEIPlayGameMode>(Mode) && !Cast<AEICoopGameMode>(Mode)
		&& !FParse::Param(FCommandLine::Get(), TEXT("EINoGridNav"));
	const_cast<UEIGridNav*>(this)->AppliesCache = bApplies ? 1 : 0;
	return bApplies;
}

bool UEIGridNav::AppliesTo(const UObject* Context) const
{
	if (!Applies())
	{
		return false;
	}
	const AEIArenaGameMode* Arena = ArenaOf(GetWorld());
	if (!Arena)
	{
		return true;
	}
	const AEIUnit* Unit = Cast<AEIUnit>(Context);
	if (const UActorComponent* Component = !Unit ? Cast<UActorComponent>(Context) : nullptr)
	{
		Context = Component->GetOwner();
		Unit = Cast<AEIUnit>(Context);
	}
	if (const AController* Controller = !Unit ? Cast<AController>(Context) : nullptr)
	{
		Unit = Cast<AEIUnit>(Controller->GetPawn());
	}
	// A unit on a fighting board, and one on its preparation walk (arena_formation_motion.gd walks it with the native
	// movement command on the board's grid). CL-482: the walk went to Recast while the grid, which owns every fighter's
	// body from its spawn with the capsule's tick off, did not drive it, so a placed creature never moved in a solo
	// game; an online guest's world has no grid. A finished board's units stay off the grid.
	return Unit && (Arena->CombatActive(Unit) || Arena->PreparationWalking(Unit));
}

void UEIGridNav::BeginBuild()
{
	if (Grid.IsValid() || BuildTask.IsValid() || bBuildFailed || !Applies())
	{
		return;
	}
	// Every Autochess courtyard is the same: one board's sources, tiled over the 3x3 layout of 64 m cells
	// (ei::arena::boardOrigin), make one grid in the world's own metres.
	const AEIArenaGameMode* Arena = ArenaOf(GetWorld());
	const AEIMapActor* Map = Arena ? Arena->NavigationSource() : AEIMapActor::Find(this);
	if (!Map || !Map->TerrainData() || !Map->MobData())
	{
		return;
	}
	const double Started = FPlatformTime::Seconds();
	// The models load here, on the game thread; the worker touches only its own
	// Grid and these copies (Grid::build, "may run on one worker thread").
	struct FSources
	{
		ei::nav::CellSource Cells;
		std::vector<ei::nav::ObjectSource> Objects;
	};
	TSharedRef<FSources> Sources = MakeShared<FSources>();
	if (!Map->NavGridSources(Sources->Cells, Sources->Objects))
	{
		bBuildFailed = true;
		UE_LOG(LogTemp, Warning, TEXT("EI grid navigation: the map's grid has no sources"));
		return;
	}
	if (Arena)
	{
		const ei::nav::CellSource Board = MoveTemp(Sources->Cells);
		const std::vector<ei::nav::ObjectSource> Objects = MoveTemp(Sources->Objects);
		if (!ei::nav::tiledSources(Board, Objects, 3, 3, Sources->Cells, Sources->Objects))
		{
			bBuildFailed = true;
			UE_LOG(LogTemp, Warning, TEXT("EI grid navigation: the Autochess boards could not be tiled"));
			return;
		}
	}
	BuildGatherMs = (FPlatformTime::Seconds() - Started) * 1000.0;
	Building = MakeUnique<ei::nav::Grid>();
	ei::nav::Grid* Target = Building.Get();
	BuildTask = Async(EAsyncExecution::Thread, [Target, Sources]() -> double
	{
		const double WorkerStarted = FPlatformTime::Seconds();
		return Target->build(Sources->Cells, Sources->Objects) ? (FPlatformTime::Seconds() - WorkerStarted) * 1000.0 : -1.0;
	});
}

bool UEIGridNav::EnsureGrid()
{
	if (Grid.IsValid() || JoinPrepare())
	{
		return true;
	}
	if (bBuildFailed || !Applies())
	{
		return false;
	}
	BeginBuild();
	if (!BuildTask.IsValid())
	{
		return false;
	}
	const double Waiting = FPlatformTime::Seconds();
	BuildWorkerMs = BuildTask.Get();
	BuildTask.Reset();
	BuildWaitMs = (FPlatformTime::Seconds() - Waiting) * 1000.0;
	if (BuildWorkerMs < 0.0)
	{
		bBuildFailed = true;
		Building.Reset();
		UE_LOG(LogTemp, Warning, TEXT("EI grid navigation: the map's grid could not be built"));
		return false;
	}
	Grid = MoveTemp(Building);
	BuildMs = BuildGatherMs + BuildWorkerMs;
	for (const TUniquePtr<FRow>& Row : Rows)
	{
		Register(*Row);
	}
	for (const TFunction<void()>& Change : PendingObjects)
	{
		Change();
	}
	PendingObjects.Reset();
	return true;
}

void UEIGridNav::BeginPrepare()
{
	if (bPrepared || !EnsureGrid())
	{
		return;
	}
	bPrepared = true;
	// The units' cells are read now, on the game thread's side of the hand-off; from here to JoinPrepare the grid
	// is the worker's alone, and the rest of the subsystem sees no grid, as it did while the build ran.
	Preparing = MoveTemp(Grid);
	RowsAtPrepare = Rows.Num();
	ei::nav::Grid* Target = Preparing.Get();
	PrepareTask = Async(EAsyncExecution::Thread, [Target]() -> double
	{
		const double Started = FPlatformTime::Seconds();
		Target->prepareStaticNavigation();
		return (FPlatformTime::Seconds() - Started) * 1000.0;
	});
}

bool UEIGridNav::JoinPrepare()
{
	if (!PrepareTask.IsValid())
	{
		return false;
	}
	const double Waiting = FPlatformTime::Seconds();
	BuildPrepareMs = PrepareTask.Get();
	PrepareTask.Reset();
	BuildPrepareWaitMs = (FPlatformTime::Seconds() - Waiting) * 1000.0;
	Grid = MoveTemp(Preparing);
	BuildMs += BuildPrepareMs;
	BuildDoneAtS = GetWorld() ? GetWorld()->GetTimeSeconds() : -1.0;
	for (int32 I = RowsAtPrepare; I < Rows.Num(); ++I)
	{
		Register(*Rows[I]);
	}
	for (const TFunction<void()>& Change : PendingObjects)
	{
		Change();
	}
	PendingObjects.Reset();
	UE_LOG(LogTemp, Log, TEXT("EI grid navigation: %.0f ms (sources %.0f, worker %.0f, join wait %.0f, routes %.0f on a worker, wait %.0f)"),
		BuildMs, BuildGatherMs, BuildWorkerMs, BuildWaitMs, BuildPrepareMs, BuildPrepareWaitMs);
	return true;
}

void UEIGridNav::FinishBuild()
{
	if (JoinPrepare() || bPrepared || !EnsureGrid())
	{
		return;
	}
	bPrepared = true;
	// prepare_static_navigation starts from the live units' cells, so it follows
	// their registration; a unit of a new class later builds its graph at first use.
	const double Started = FPlatformTime::Seconds();
	Grid->prepareStaticNavigation();
	BuildPrepareMs = (FPlatformTime::Seconds() - Started) * 1000.0;
	BuildMs += BuildPrepareMs;
	BuildDoneAtS = GetWorld()->GetTimeSeconds();
	UE_LOG(LogTemp, Log, TEXT("EI grid navigation: %.0f ms (sources %.0f, worker %.0f, join wait %.0f, routes %.0f)"),
		BuildMs, BuildGatherMs, BuildWorkerMs, BuildWaitMs, BuildPrepareMs);
}

bool UEIGridNav::EnsureReady()
{
	return EnsureGrid() || bBuildFailed;
}

void UEIGridNav::Deinitialize()
{
	if (BuildTask.IsValid())
	{
		BuildTask.Wait();  // the worker writes into Building
	}
	if (PrepareTask.IsValid())
	{
		PrepareTask.Wait();  // and this one into Preparing
	}
	Super::Deinitialize();
}

void UEIGridNav::Register(FRow& Row)
{
	AEIUnit* U = Row.Unit.Get();
	if (!U || !Grid.IsValid() || Row.Handle >= 0)
	{
		return;
	}
	ei::nav::UnitInit Init;
	Init.pos = ToEI(U->GetActorLocation());
	Init.radius = U->BodyRadius() / 100.0f;
	Init.moveClass = U->MoveClass();
	Init.standingClass = U->Figure ? U->Figure->PostureClass(ei::play::StanceStand) : Init.moveClass;
	Init.moving = false;
	Init.dead = !U->IsAlive();
	Row.Handle = Grid->addUnit(Init);
	ByHandle.Add(Row.Handle, &Row);
	Row.Mover = MakeUnique<ei::nav::Mover>(*Grid, Row.Handle);
	Row.Mover->partyUnit = U->bPlayerUnit;
	Row.Mover->facing = FacingOf(U);
	Row.LastWritten = U->GetActorLocation();
	Row.GroundFrom = Row.GroundTo = float(Row.LastWritten.Z);
	UpdateStandingFloor(Row, *U, Row.LastWritten, true);
	Grid->trackUnit(Row.Handle);
	U->bGridMotored = true;
	if (UCharacterMovementComponent* Move = U->GetCharacterMovement())
	{
		Move->SetComponentTickEnabled(false);
		Move->SetAvoidanceEnabled(false);
		Move->Velocity = FVector::ZeroVector;
	}
}

void UEIGridNav::AddUnit(AEIUnit* Unit)
{
	if (!Unit || !Applies() || ByUnit.Contains(Unit))
	{
		return;
	}
	TUniquePtr<FRow> Row = MakeUnique<FRow>();
	Row->Unit = Unit;
	FRow* Raw = Row.Get();
	Rows.Add(MoveTemp(Row));
	ByUnit.Add(Unit, Raw);
	PeakRows = FMath::Max(PeakRows, Rows.Num());
	if (Grid.IsValid())
	{
		Register(*Raw);
	}
}

void UEIGridNav::SetAbsent(AEIUnit* Unit, bool bAbsent)
{
	FRow* Row = Unit && Grid.IsValid() ? RowOf(Unit) : nullptr;
	if (!Row)
	{
		return;
	}
	if (bAbsent && Row->Handle >= 0)
	{
		Grid->removeUnit(Row->Handle);
		ByHandle.Remove(Row->Handle);
		Row->Handle = -1;
		Row->Mover.Reset();
		Row->bOrder = Row->bWritten = Row->bWasMoving = false;
	}
	else if (!bAbsent)
	{
		Register(*Row);
	}
}

UEIGridNav::FRow* UEIGridNav::RowOfHandle(int32 Handle) const
{
	FRow* const* Found = Handle >= 0 ? ByHandle.Find(Handle) : nullptr;
	return Found ? *Found : nullptr;
}

uint64 UEIGridNav::SectorEntry(const AEIUnit* Unit) const
{
	const FRow* Row = ByUnit.FindRef(Unit);
	return Grid && Row && Row->Handle >= 0 ? Grid->unit(Row->Handle).sectorEntry : 0;
}

UEIGridNav::FRow* UEIGridNav::RowOf(const AEIUnit* Unit)
{
	FRow** Found = ByUnit.Find(Unit);
	return Found ? *Found : nullptr;
}

bool UEIGridNav::PlanRoute(FRow& Row, const ei::Vec2& To, double Limit)
{
	ei::nav::Mover& Mover = *Row.Mover;
	if (Row.ObjectKey < 0)
	{
		return Mover.pathTo(To, Row.TargetHandle, -1, Limit);
	}
	Mover.path = Mover.planToObject(To, Row.ObjectKey, Limit).path;
	return !Mover.path.empty();
}

bool UEIGridNav::ContinueIncomplete(FRow& Row)
{
	// 5bb900: at the end of a partial route with no nodes left, plan again toward the request's goal with limit 1e6
	// (no fresh-order reset). A plan that fails, or that makes no headway, ends the order where it stands, without
	// the cannot-reach voice (547890 sets +0x145 = 0), as an arrival did before.
	ei::nav::Mover& Mover = *Row.Mover;
	const ei::Vec2 Here = Grid->unit(Row.Handle).pos;
	Mover.incomplete = false;
	if (!PlanRoute(Row, Row.To, 1e6))
	{
		Mover.path.clear();
		Mover.incomplete = false;
		return false;
	}
	if (Mover.path.empty() || FMath::Square(Mover.path.back().x - Here.x) + FMath::Square(Mover.path.back().y - Here.y) < 0.25f * 0.25f)
	{
		Mover.path.clear();
		Mover.incomplete = false;
		return false;
	}
	return true;
}

bool UEIGridNav::StartMove(AEIUnitAI* AI, const FVector& Goal, AEIUnit* Target, float AcceptCm, double LimitM, TArray<FVector>& OutPath, int64 ObjectKey)
{
	AEIUnit* U = AI ? Cast<AEIUnit>(AI->GetPawn()) : nullptr;
	if (!U || !EnsureGrid())
	{
		return false;
	}
	FRow* Row = RowOf(U);
	if (!Row)
	{
		AddUnit(U);
		Row = RowOf(U);
	}
	if (!Row || Row->Handle < 0)
	{
		return false;
	}
	ei::nav::Mover& Mover = *Row->Mover;
	const bool bAtRest = !Row->bWasMoving && !Mover.moving;  // CL-566
	const FVector From = U->GetActorLocation();
	// A unit moved by something else since its last tick plans from there.
	if (FVector::DistSquared2D(From, Row->LastWritten) > 1.0)
	{
		Grid->setUnitPos(Row->Handle, ToEI(From));
		Mover.clear();
		Mover.path.clear();
		Row->LastWritten = From;
		++Teleports;
	}
	const FRow* TargetRow = Target ? RowOf(Target) : nullptr;
	Row->TargetHandle = TargetRow ? TargetRow->Handle : -1;
	Row->ObjectKey = ObjectKey;
	Row->To = ToEI(Goal);
	Row->Goal = Goal;
	Row->AcceptCm = AcceptCm;
	Row->Limit = LimitM;
	Mover.pathLimit = LimitM;
	Mover.facing = FacingOf(U);
	Mover.waitOn = -1;
	Mover.hasAvoidAt = false;
	// The order's first plan retries a blocked block route for the party too (ei::nav::Mover::freshOrder).
	Mover.freshOrder = true;
	// path_flat_cost: the order's first step decides from the cell it starts on.
	Mover.flatCost = ObjectKey >= 0 || Grid->cellWet(ToEI(From));
	Row->bCostStarted = true;
	Mover.path.clear();
	Mover.clear();
	// AUD-1627236: the stick's plain move walks its clear straight line (unit.gd order.line); every other request
	// (an attack, an object, a script or AI move) the ordinary search. Kept for the order's replans.
	Mover.line = !Target && ObjectKey < 0 && AI->WalksStickLine(Goal);
	// UnitServer::StartMove -> LiftNearby (ACC-89377d0): a party unit's move order in a battle zone plans past the
	// units at its goal and its moving or following party members. One rule for every seat's units: the remake's
	// co-op heroes share one party, so the party is every player unit.
	Mover.liftOnce.clear();
	if (U->bPlayerUnit && !Target && ObjectKey < 0 && !UEIBriefingSubsystem::IsVillage(this))
	{
		std::vector<ei::nav::LiftCandidate> Others;
		for (const TUniquePtr<FRow>& Other : Rows)
		{
			const AEIUnit* O = Other ? Other->Unit.Get() : nullptr;
			if (!O || Other.Get() == Row || Other->Handle < 0 || !O->IsAlive()) continue;
			const AEIUnitAI* OtherAI = Cast<AEIUnitAI>(O->GetController());
			ei::nav::LiftCandidate C;
			C.handle = Other->Handle;
			C.pos = Grid->unit(Other->Handle).pos;
			C.party = O->bPlayerUnit;
			C.moving = Other->bOrder && Other->TargetHandle < 0 && Other->ObjectKey < 0;
			C.followsMover = OtherAI && OtherAI->PartyLeaderUnit() == U;
			Others.push_back(C);
		}
		Mover.liftOnce = ei::nav::liftNearby(ToEI(From), Row->To, true, Others);
		LiftedForMoves += int32(Mover.liftOnce.size());
	}
	const double Started = FPlatformTime::Seconds();
	const bool bFound = PlanRoute(*Row, Row->To, LimitM);
	RoutesMs += (FPlatformTime::Seconds() - Started) * 1000.0;
	++Routes;
	if (!bFound)
	{
		Row->bOrder = false;
		++RouteRefusals.FindOrAdd(FString::Printf(TEXT("%s/%s"), *AI->StateName(), Target ? TEXT("attack") : TEXT("move")));
		if (RouteRefusalLogs++ < 12)
		{
			const ei::Vec2 Start = ToEI(From);
			UE_LOG(LogTemp, Log, TEXT("EI grid no route: %s %s class %d (%.2f,%.2f) to (%.2f,%.2f) limit %.1f"), *GetNameSafe(U), *AI->StateName(), U->MoveClass(),
				Start.x, Start.y, Row->To.x, Row->To.y, LimitM);
		}
		return false;
	}
	Row->bOrder = true;
	Row->OrderedTick = CompletedTicks + Row->StepsAhead;
	Row->RetryUntil = -1;  // GH-325: a new order's own retries
	Row->RetryWindows = 0;
	Row->bRetryArrives = false;
	Row->bStartNow = FirstStepScopes > 0 && bAtRest;  // CL-566: taken after this frame's ticks (TickAuthority)
	++Orders;
	OutPath.Reset(int32(Mover.path.size()) + 1);
	OutPath.Add(From);
	for (const ei::Vec2& Point : Mover.path)
	{
		OutPath.Add(ToUE(Point, From.Z));
	}
	if (OutPath.Num() < 2)
	{
		OutPath.Add(From);
	}
	return true;
}

bool UEIGridNav::Stepping(const AEIUnit* Unit)
{
	const FRow* Row = Unit ? RowOf(Unit) : nullptr;
	return Row && Row->Mover && Row->Mover->moving;
}

bool UEIGridNav::FuturePos(const AEIUnit* Unit, int32 Ticks, FVector& Out)
{
	const FRow* Row = Unit ? RowOf(Unit) : nullptr;
	if (!Row || !Row->Mover || Row->Handle < 0)
	{
		return false;
	}
	const FVector Now = Unit->GetActorLocation();
	// future_pos: past the path's end it is the end, where the unit will have stopped (inactive,
	// but still the right spot). A unit that reads its target's present spot there walks out to
	// meet a target that is already arriving, instead of letting it come.
	Out = Row->Mover->hasMotion() && !Row->Mover->path.empty() ? ToUE(Row->Mover->future(double(FMath::Max(0, Ticks))).p, Now.Z) : Now;
	return true;
}

bool UEIGridNav::ReplanPostureRoute(AEIUnitAI* AI, TArray<FVector>& OutPath)
{
	AEIUnit* Unit = Cast<AEIUnit>(AI->GetPawn());
	FRow* Row = RowOf(Unit);
	if (!Row || !Row->bOrder || Row->Handle < 0) return false;
	const int32 Class = Unit->MoveClass();
	Grid->setUnitClass(Row->Handle, Class, Unit->Figure->PostureClass(ei::play::StanceStand));
	AEIUnit* Target = nullptr;
	if (const FRow* Other = RowOfHandle(Row->TargetHandle))
	{
		Target = Other->Unit.Get();
	}
	// Changing posture rebuilds the existing order's path.
	const int64 OrderedTick = Row->OrderedTick;
	const bool bReplanned = StartMove(AI, Row->Goal, Target, Row->AcceptCm, Row->Limit, OutPath, Row->ObjectKey);
	Row->OrderedTick = OrderedTick;
	return bReplanned;
}

void UEIGridNav::EndMove(AEIUnit* Unit, bool bReplaced)
{
	FRow* Row = Unit ? RowOf(Unit) : nullptr;
	if (Row && Row->Mover)
	{
		Row->bOrder = false;
		Row->Mover->path.clear();
		Row->Mover->clear();
		Row->Mover->waitOn = -1;
		if (Unit->GetCharacterMovement() && Unit->bGridMotored && !bReplaced)
		{
			Unit->GetCharacterMovement()->Velocity = FVector::ZeroVector;
		}
	}
}

void UEIGridNav::SyncPlacedUnit(AEIUnit* Unit)
{
	FRow* Row = Unit ? RowOf(Unit) : nullptr;
	if (!Grid.IsValid() || !Row || Row->Handle < 0) return;

	const FVector At = Unit->GetActorLocation();
	if (!At.Equals(Row->LastWritten, 0.1)) ++Teleports;
	const ei::Vec2 Spot = ToEI(At);
	Grid->setUnitPos(Row->Handle, Spot);
	Grid->setUnitMoving(Row->Handle, false);
	Grid->trackUnit(Row->Handle);
	Row->DrawFrom = Row->DrawTo = Spot;
	Row->GroundFrom = Row->GroundTo = float(At.Z);
	Row->LastWritten = At;
	Row->bWasMoving = Row->bWritten = Row->bDirectGrid = false;
	Row->DirectGuide.clear();
	Row->FloorMap.Reset();
}

ei::Vec2 UEIGridNav::SearchStart(const FRow* Row, const AEIUnit* Unit, const FVector& From) const
{
	// Godot searches from u.pos: the logic tick's place, not the drawn one between ticks.
	if (Row && Row->Handle >= 0 && Unit && FVector::DistSquared2D(From, Unit->GetActorLocation()) < 1.0
		&& FVector::DistSquared2D(From, Row->LastWritten) < 1.0)
	{
		return Grid->unit(Row->Handle).pos;
	}
	return ToEI(From);
}

float UEIGridNav::GroundZ(const FVector& At, const FVector& FromFeet, const AEIUnit* Ignore) const
{
	if (const AEIMapActor* Map = MapAt(At); Map && Map->TerrainData())
	{
		return Map->GridStepGroundZ(FromFeet, At);
	}
	// A world with no authored campaign map still uses its local collision.
	FCollisionObjectQueryParams Objects;
	Objects.AddObjectTypesToQuery(ECC_WorldStatic);
	Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
	FHitResult Hit;
	const FVector Start(At.X, At.Y, FromFeet.Z + 150.0), End(At.X, At.Y, FromFeet.Z - 800.0);
	return GetWorld()->LineTraceSingleByObjectType(Hit, Start, End, Objects, FCollisionQueryParams(SCENE_QUERY_STAT(EIGridGround), false, Ignore))
		? float(Hit.ImpactPoint.Z) : float(Ignore ? FromFeet.Z : At.Z);
}

bool UEIGridNav::QueryPath(const AEIUnit* Unit, const FVector& From, const FVector& To, const EINavQuery::FPathOptions& Options, EINavQuery::FPath& Out)
{
	Out = EINavQuery::FPath();
	if (!EnsureGrid())
	{
		return false;
	}
	const FRow* Row = Unit ? RowOf(Unit) : nullptr;
	const bool bRow = Row && Row->Handle >= 0;
	const FRow* TargetRow = Options.Target ? RowOf(Options.Target) : nullptr;
	ei::nav::PathQuery Query;
	Query.from = SearchStart(Row, Unit, From);
	Query.to = ToEI(To);
	Query.cls = Unit ? Unit->MoveClass() : ei::nav::WalkClass;
	Query.limit = Options.LimitM;
	// find_path takes the mover's facing and radius from ignore[0]; retry is controller < 0.
	if (Unit)
	{
		Query.facing = bRow && Row->Mover->hasMotion() ? Row->Mover->facing : FacingOf(Unit);
		Query.retry = !Unit->bPlayerUnit;
		Query.moverRadius = Unit->BodyRadius() / 100.0;
		if (Options.bFreshOrder)
		{
			// Mover::plan with freshOrder set: retry = !partyUnit || freshOrder, reachGoal = partyUnit && freshOrder.
			const bool bParty = bRow ? Row->Mover->partyUnit : Unit->bPlayerUnit;
			Query.retry = true;
			Query.reachGoal = bParty;
		}
	}
	if (bRow)
	{
		Query.lifted.push_back(Row->Handle);
	}
	if (Options.bLiftAllUnits)
	{
		for (const TUniquePtr<FRow>& Other : Rows)
		{
			if (Other->Handle >= 0 && Other.Get() != Row)
			{
				Query.lifted.push_back(Other->Handle);
			}
		}
	}
	else if (TargetRow && TargetRow->Handle >= 0)
	{
		Query.lifted.push_back(TargetRow->Handle);
	}
	Query.flat = Options.FlatCost >= 0 ? Options.FlatCost != 0
		: Options.bWetFlat ? Grid->cellWet(Query.from)
		: Options.Target != nullptr || (bRow && Row->Mover->flatCost);
	const ei::nav::PathResult Result = Options.ObjectKey >= 0 ? Grid->findObjectPath(Query, Options.ObjectKey) : Grid->findPath(Query);
	++Queries;
	if (Result.path.empty())
	{
		++QueryFailures;
		return false;
	}
	ei::Vec2 Previous = Query.from;
	double Length = 0.0;
	for (const ei::Vec2& Point : Result.path)
	{
		Length += FMath::Sqrt(FMath::Square(double(Point.x) - double(Previous.x)) + FMath::Square(double(Point.y) - double(Previous.y)));
		Previous = Point;
	}
	Out.End = ToUE(Result.path.back(), To.Z);
	Out.LengthM = Length;
	if (Options.bMotion)
	{
		Out.Motion = Grid->motionRecord(Query.from, Result.path, Query.cls);
		Out.MotionFrom = Query.from;
		Out.MotionFacing = std::isfinite(Query.facing) ? Query.facing : 0.0;
	}
	Out.bFits = ei::nav::Grid::pathFits(Result, Options.LimitM);
	Out.TurnCost = Result.turnCost;
	if (Options.bPoints)
	{
		Out.Points.Reserve(int32(Result.path.size()) + 1);
		Out.Points.Add(From);
		for (const ei::Vec2& Point : Result.path)
		{
			Out.Points.Add(ToUE(Point, From.Z));
		}
	}
	return true;
}

bool UEIGridNav::NearestWalkable(const AEIUnit* Unit, const FVector& At, float RadiusM, FVector& Out)
{
	if (!EnsureGrid())
	{
		return false;
	}
	const FRow* Row = Unit ? RowOf(Unit) : nullptr;
	const int32 Class = Unit ? Unit->MoveClass() : ei::nav::WalkClass;
	const ei::Vec2 From = ToEI(At);
	const bool bLift = Row && Row->Handle >= 0;
	const ei::Vec2 Spot = bLift ? Grid->nearestWalkableFor(Row->Handle, From, RadiusM, Class) : Grid->nearestWalkable(From, RadiusM, Class);
	// nearest_walkable gives the point back when nothing within the radius is open.
	if (Spot.x == From.x && Spot.y == From.y && !(bLift ? Grid->walkableFor(Row->Handle, From, Class) : Grid->walkable(From, Class)))
	{
		return false;
	}
	Out = ToUE(Spot, At.Z);
	Out.Z = GroundZ(Out, At);
	return true;
}

// ai.gd find_spot's d: to the spot at height 0 from the mover's ground, world.ground_at (terrain, then authored floor
// planes; AUD-a383380: the terrain alone, so on a deck over low land the route budget and the failure cooldown were
// shorter than Godot's). Shared by the route budget and the cooldown.
static double SpotDistanceM(const AEIMapActor* Map, const FVector& From, const FVector& To)
{
	const double Ground = Map ? Map->StandableHeightAtEI(float(From.X / 100.0), float(-From.Y / 100.0)) : 0.0;
	return FMath::Sqrt(FVector::DistSquared2D(From, To) / 10000.0 + Ground * Ground);
}

bool UEIGridNav::SpotPath(const AEIUnit* Unit, const FVector& To, EINavQuery::FPath& Out)
{
	const AEIMapActor* Map = Unit ? MapAt(Unit->GetActorLocation()) : nullptr;
	if (!Unit || !Map)
	{
		return false;
	}
	const FVector From = Unit->GetActorLocation();
	const double D = SpotDistanceM(Map, From, To);
	EINavQuery::FPathOptions Options;
	Options.LimitM = D * 3.0 + 10.0;
	constexpr double CostPerM = 10000.0;  // NavGrid.COST_PER_M
	return QueryPath(Unit, From, To, Options, Out) && Out.bFits && Out.TurnCost >= 0 && double(Out.TurnCost) <= D * CostPerM;
}

bool UEIGridNav::RandomSpot(const AEIUnit* Unit, const FVector& Centre, float RadiusM, FVector& Out)
{
	if (!EnsureGrid())
	{
		return false;
	}
	const int32 Class = Unit ? Unit->MoveClass() : ei::nav::WalkClass;
	const double R = RadiusM;
	for (int32 Try = 0; Try < 16; ++Try)
	{
		const FVector2D Offset(EITestRolls::RollRange(EITestRolls::EPurpose::Spot, Unit, float(-R), float(R), [&] { return FMath::FRandRange(-R, R); }),
			EITestRolls::RollRange(EITestRolls::EPurpose::Spot, Unit, float(-R), float(R), [&] { return FMath::FRandRange(-R, R); }));
		if (Offset.SizeSquared() > R * R)
		{
			continue;
		}
		const FVector Spot = Centre + FVector(Offset.X * 100.0, Offset.Y * 100.0, 0.0);
		if (!Grid->cellOpen(ToEI(Spot), Class))
		{
			continue;
		}
		EINavQuery::FPath Route;
		EINavQuery::FPathOptions Options;
		if (QueryPath(Unit, Centre, Spot, Options, Route) && FVector::DistSquared2D(Route.End, Spot) < 10000.0)
		{
			Out = Route.End;
			Out.Z = GroundZ(Out, Centre);
			return true;
		}
	}
	return false;
}

bool UEIGridNav::FindSpot(AEIUnit* Unit, const FVector& At, float RadiusM, int32& Cooldown, FVector& Out)
{
	if (!Unit || !EnsureGrid())
	{
		return false;
	}
	if (Cooldown > 0)
	{
		--Cooldown;
		return false;
	}
	const AEIMapActor* Map = MapAt(At);
	const double R = RadiusM;
	auto Roll = [&]
	{
		if (EITestRolls::On())
		{
			const double X = EITestRolls::Value(EITestRolls::EPurpose::Spot, Unit);
			return FVector2D(FMath::Lerp(-R, R, X), FMath::Lerp(-R, R, EITestRolls::Value(EITestRolls::EPurpose::Spot, Unit)));
		}
		return FVector2D(FMath::Lerp(-R, R, double(EIArenaHooks::Random(Unit))), FMath::Lerp(-R, R, double(EIArenaHooks::Random(Unit))));
	};
	FVector2D Offset = Roll();
	for (int32 Try = 0; Try < 10 && Offset.SizeSquared() > R * R; ++Try)
	{
		Offset = Roll();
	}
	// x and y are EI axes here: At's EI point plus the roll, y negated into Unreal.
	const FVector Spot = At + FVector(Offset.X * 100.0, -Offset.Y * 100.0, 0.0);
	if (Grid->cellSlope(ToEI(Spot)) > 0.3)
	{
		return false;
	}
	const float Friend = Unit->BodyRadius() * 2.5f;
	for (const TUniquePtr<FRow>& Row : Rows)
	{
		const AEIUnit* Other = Row->Unit.Get();
		if (Other && Other->IsAlive() && FVector::DistSquared2D(Other->GetActorLocation(), Spot) < FMath::Square(Friend)
			&& (Other == Unit || (Map && Map->Relation(Other->Side, Unit->Side) == 0)))
		{
			return false;
		}
	}
	EINavQuery::FPath Route;
	if (!SpotPath(Unit, Spot, Route))
	{
		Cooldown = FMath::Min(10, FMath::RoundToInt(SpotDistanceM(MapAt(Unit->GetActorLocation()), Unit->GetActorLocation(), Spot) / 3.0));
		return false;
	}
	Out = Spot;
	Out.Z = GroundZ(Out, At);
	return true;
}

bool UEIGridNav::LineClear(const AEIUnit* Unit, const FVector& To, bool bActors)
{
	const FRow* Row = Unit && EnsureGrid() ? RowOf(Unit) : nullptr;
	if (!Row || Row->Handle < 0)
	{
		return false;
	}
	// Steering moves the actor between logic ticks; a walking unit's place is the grid's.
	const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController());
	// A unit the grid steers (bDirectGrid) is already where the grid put it: the drawn actor trails that by a tick.
	if (AI && AI->bDirectControlled && !Row->bOrder && !Row->bDirectGrid)
	{
		Grid->setUnitPos(Row->Handle, ToEI(DirectLogicSpot(Unit, Row->LastWritten)));
	}
	return Grid->directLine(Row->Handle, ToEI(To), bActors);
}

bool UEIGridNav::TargetSealed(const AEIUnit* Unit, const AEIUnit* Target, float ReachCm)
{
	const FRow* Row = Unit && EnsureGrid() ? RowOf(Unit) : nullptr;
	const FRow* TargetRow = Target && Row ? RowOf(Target) : nullptr;
	return Row && TargetRow && Row->Handle >= 0 && TargetRow->Handle >= 0 && Grid->targetIsSealed(Row->Handle, TargetRow->Handle, ReachCm / 100.0);
}

bool UEIGridNav::PostureOpen(const AEIUnit* Unit, int32 MoveClass, bool bNeighbours)
{
	if (!Unit || !EnsureGrid())
	{
		return true;
	}
	const ei::Vec2 At = ToEI(Unit->GetActorLocation());
	return !bNeighbours || Grid->cellOpen(At, Unit->MoveClass()) ? Grid->cellOpen(At, MoveClass) : Grid->cellOrNeighbourOpen(At, MoveClass);
}

bool UEIGridNav::PredictMove(const AEIUnit* Unit, std::array<ei::Vec2, 100>& Out)
{
	const FRow* Row = Unit && EnsureGrid() ? RowOf(Unit) : nullptr;
	// unit.gd future_pos: _ensure_motion builds the route's spline when the walk has not stepped on it yet, a leader
	// turning before its route or just ordered (AUD-dd3f833).
	if (!Row || Row->Handle < 0 || !Row->bOrder)
	{
		return false;
	}
	if (!Row->Mover->hasMotion())
	{
		// The unit's speed() and facing, as its next step sets them before it builds the spline.
		Row->Mover->base = Unit->GridMoveBase(false) * MovePace(Unit);
		Row->Mover->turn = Unit->GridMoveBase(true) * ei::nav::RotateSpeedMult * MovePace(Unit);
		Row->Mover->facing = FacingOf(Unit);
		if (!Row->Mover->ensureMotion())
		{
			return false;
		}
	}
	for (int32 Tick = 0; Tick < int32(Out.size()); ++Tick)
	{
		const ei::nav::SplineSample Sample = Row->Mover->future(double(Tick));
		const ei::Vec2 At = Sample.active ? Sample.p : Grid->unit(Row->Handle).pos;
		Out[size_t(Tick)] = {At.x, -At.y};
	}
	return true;
}

const AEIUnit* UEIGridNav::UnitAt(const FVector& At) const
{
	for (const TUniquePtr<FRow>& Row : Rows)
	{
		const AEIUnit* Other = Row->Unit.Get();
		if (Other && FVector::DistSquared2D(Other->GetActorLocation(), At) < 1.0)
		{
			return Other;
		}
	}
	return nullptr;
}

namespace EINavQuery
{
	bool UsesGrid(const UObject* Context)
	{
		return GridOf(Context) != nullptr;
	}

	bool BuildsRecast(const UObject* Context)
	{
		static const bool bFixture = []
		{
			for (const TCHAR* Flag : {TEXT("-EIKeepRecast"), TEXT("-EICampaignAIProbe="), TEXT("-EIPlayDirectMotion="),
				TEXT("-EIFigureHierarchyQualityPlacement"), TEXT("-EIPlayNearCaster"), TEXT("-EIPlayRevenge")})
			{
				if (FCString::Stristr(FCommandLine::Get(), Flag))
				{
					return true;
				}
			}
			return false;
		}();
		return bFixture || !UsesGrid(Context);
	}

	bool Ready(const UObject* Context)
	{
		if (UEIGridNav* Nav = GridOf(Context))
		{
			return Nav->EnsureReady();
		}
		UNavigationSystemV1* Nav = RecastOf(Context);
		return !Nav || !Nav->IsNavigationBuildInProgress();
	}

	bool Project(const UObject* Context, const AEIUnit* Unit, const FVector& At, float RadiusM, FVector& Out, const FVector& RecastExtent, const AAIController* RecastAI)
	{
		if (UEIGridNav* Grid = GridOf(Context))
		{
			return Grid->NearestWalkable(Unit, At, RadiusM, Out);
		}
		UNavigationSystemV1* Nav = RecastOf(Context);
		if (!Nav)
		{
			return false;
		}
		FNavLocation Spot;
		bool bFound = false;
		if (RecastAI)
		{
			const ANavigationData* Data = Nav->GetDefaultNavDataInstance();
			bFound = Data && Nav->ProjectPointToNavigation(At, Spot, RecastExtent, Data, UNavigationQueryFilter::GetQueryFilter(*Data, RecastAI, RecastAI->GetDefaultNavigationFilterClass()));
		}
		else
		{
			bFound = Nav->ProjectPointToNavigation(At, Spot, RecastExtent);
		}
		if (bFound)
		{
			Out = Spot.Location;
		}
		return bFound;
	}

	bool FindPath(const UObject* Context, const AEIUnit* Unit, const FVector& From, const FVector& To, const FPathOptions& Options, FPath& Out)
	{
		if (UEIGridNav* Grid = GridOf(Context))
		{
			return Grid->QueryPath(Unit, From, To, Options, Out);
		}
		Out = FPath();
		AActor* PathContext = Options.RecastContext ? Options.RecastContext : const_cast<AEIUnit*>(Unit);
		const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(const_cast<UObject*>(Context), From, To, PathContext, Options.RecastFilter);
		if (!Path || !Path->IsValid() || Path->PathPoints.IsEmpty())
		{
			return false;
		}
		Out.End = Path->PathPoints.Last();
		Out.LengthM = Path->GetPathLength() / 100.0;
		Out.bFits = Out.LengthM <= Options.LimitM;
		Out.bPartial = Path->IsPartial();
		if (Options.bPoints)
		{
			Out.Points = Path->PathPoints;
		}
		return true;
	}

	bool SpotPath(const UObject* Context, const AEIUnit* Unit, const FVector& To, FPath& Out, TSubclassOf<UNavigationQueryFilter> RecastFilter)
	{
		if (UEIGridNav* Grid = GridOf(Context))
		{
			return Grid->SpotPath(Unit, To, Out);
		}
		const FVector From = Unit->GetActorLocation();
		FPathOptions Options;
		Options.LimitM = FVector::Dist(From, To) / 100.0 * 3.0 + 10.0;
		Options.RecastFilter = RecastFilter;
		return FindPath(Context, Unit, From, To, Options, Out) && !Out.bPartial && Out.bFits;
	}

	bool RandomPoint(const UObject* Context, const AEIUnit* Unit, const FVector& Centre, float RadiusM, FVector& Out)
	{
		if (UEIGridNav* Grid = GridOf(Context))
		{
			return Grid->RandomSpot(Unit, Centre, RadiusM, Out);
		}
		FNavLocation Spot;
		const UNavigationSystemV1* Nav = RecastOf(Context);
		if (!Nav || !Nav->GetRandomReachablePointInRadius(Centre, RadiusM * 100.0f, Spot))
		{
			return false;
		}
		Out = Spot.Location;
		return true;
	}

	bool FindSpot(const UObject* Context, AEIUnit* Unit, const FVector& At, float RadiusM, int32& Cooldown, FVector& Out, const AAIController* RecastAI)
	{
		if (UEIGridNav* Grid = GridOf(Context))
		{
			return Grid->FindSpot(Unit, At, RadiusM, Cooldown, Out);
		}
		UNavigationSystemV1* Nav = RecastOf(Context);
		const ANavigationData* Data = Nav ? Nav->GetDefaultNavDataInstance() : nullptr;
		FSharedConstNavQueryFilter Filter = Data && RecastAI ? UNavigationQueryFilter::GetQueryFilter(*Data, RecastAI, RecastAI->GetDefaultNavigationFilterClass()) : nullptr;
		FNavLocation Spot;
		if (!Nav || !Nav->GetRandomReachablePointInRadius(At, RadiusM * 100.0f, Spot, nullptr, Filter))
		{
			return false;
		}
		Out = Spot.Location;
		return true;
	}

	bool LineClear(const UObject* Context, const AEIUnit* Unit, const FVector& From, const FVector& To, bool bActors, TSubclassOf<UNavigationQueryFilter> RecastFilter, const AController* RecastQuerier)
	{
		if (UEIGridNav* Grid = GridOf(Context))
		{
			return Grid->LineClear(Unit, To, bActors);
		}
		FVector Boundary;
		return !UNavigationSystemV1::NavigationRaycast(const_cast<UObject*>(Context), From, To, Boundary, RecastFilter, const_cast<AController*>(RecastQuerier));
	}

	bool Sealed(const UObject* Context, const AEIUnit* Unit, const AEIUnit* Target, float ReachCm)
	{
		UEIGridNav* Grid = GridOf(Context);
		return Grid && Grid->TargetSealed(Unit, Target, ReachCm);
	}
}

void UEIGridNav::Displace(const std::vector<ei::nav::RelocatedUnit>& Units)
{
	// Units whose cell closed stand where the grid placed them.
	for (const ei::nav::RelocatedUnit& Moved : Units)
	{
		FRow* Row = RowOfHandle(Moved.unit);
		if (AEIUnit* U = Row ? Row->Unit.Get() : nullptr)
		{
			++Displaced;
			if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
			{
				AI->OnGridDisplaced();
			}
			EndMove(U);
			const FVector Now = U->GetActorLocation();
			FVector To = ToUE(Moved.pos, Now.Z);
			To.Z = StandZ(U, Now, To);
			U->SetActorLocation(To, false, nullptr, ETeleportType::TeleportPhysics);
			Row->LastWritten = To;
			Row->GroundFrom = Row->GroundTo = float(To.Z);
			Row->FloorMap.Reset();
		}
	}
}

void UEIGridNav::ObjectSettled(int64 Key)
{
	if (Grid.IsValid())
	{
		Displace(Grid->placeUnitsAtObject(Key));
	}
}

void UEIGridNav::ObjectMorph(int64 Key, float Morph)
{
	if (Grid.IsValid())
	{
		Displace(Grid->setObjectMorph(Key, Morph));
	}
	else if (Applies())
	{
		// Restored with the map: the join applies it.
		PendingObjects.Add([this, Key, Morph] { ObjectMorph(Key, Morph); });
	}
}

void UEIGridNav::ObjectMoved(int64 Key, const ei::Vec3& Position)
{
	if (Grid.IsValid())
	{
		Grid->moveObject(Key, Position);
	}
	else if (Applies())
	{
		PendingObjects.Add([this, Key, Position] { ObjectMoved(Key, Position); });
	}
}

void UEIGridNav::ObjectRemoved(int64 Key)
{
	if (Grid.IsValid())
	{
		Grid->removeObject(Key);
	}
	else if (Applies())
	{
		PendingObjects.Add([this, Key] { ObjectRemoved(Key); });
	}
}

void UEIGridNav::ObjectAdded(const ei::MobObject& Record, std::shared_ptr<const ei::FigModel> Model)
{
	if (Grid.IsValid())
	{
		Grid->addObject(Record, MoveTemp(Model));
	}
	else if (BuildTask.IsValid())
	{
		PendingObjects.Add([this, Record, Model] { ObjectAdded(Record, Model); });
	}
	// Not started yet: the build's sources will hold it.
}

float UEIGridNav::StandZ(const AEIUnit* Unit, const FVector& From, const FVector& At) const
{
	const float Half = HalfHeight(Unit);
	return GroundZ(At, From - FVector(0.0, 0.0, Half), Unit) + Half;
}

void UEIGridNav::Block(FRow& Row, const ei::nav::Mover::Step& Step)
{
	ei::nav::Mover& Mover = *Row.Mover;
	AEIUnit* U = Row.Unit.Get();
	++Blocks;
	const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
	FRow* Other = RowOfHandle(Step.blocker.unit);
	const AEIUnit* OtherUnit = Other ? Other->Unit.Get() : nullptr;
	const AEIUnitAI* OtherAI = OtherUnit ? Cast<AEIUnitAI>(OtherUnit->GetController()) : nullptr;
	ei::nav::BlockInput In;
	In.self = Row.Handle;
	In.blocker = Step.blocker.unit;
	In.standing = Step.blocker.standing;
	In.uid = U->GetUniqueID();
	In.blockerUid = OtherUnit ? OtherUnit->GetUniqueID() : 0;
	In.speed = U->GetCharacterMovement()->GetMaxSpeed() / 100.0;
	In.blockerSpeed = OtherUnit ? OtherUnit->GetCharacterMovement()->GetMaxSpeed() / 100.0 : 0.0;
	// 547890 admits an attack or a cast order (command ids 3-5) on both units, also while walking into range: a
	// caster's target is its cast's, not only a Fighting state's (AUD-9d50b8d).
	const AEIUnit* Goal = AI ? AI->ActTarget() : nullptr;
	In.hasAttackTarget = Goal != nullptr;
	if (Goal)
	{
		In.distanceToTarget = FVector::Dist(U->GetActorLocation(), Goal->GetActorLocation()) / 100.0;
		In.blockerSharesTarget = OtherAI && OtherAI->ActTarget() == Goal && OtherUnit->Side == U->Side && OtherUnit->MoveClass() == U->MoveClass();
	}
	In.blockerSwinging = OtherUnit && OtherUnit->InAction();
	In.freshLeaderOfBlocker = CompletedTicks + Row.StepsAhead - Row.OrderedTick < 2
		&& OtherAI && OtherAI->FollowsOwnPartyLeader(U);
	const bool bHasPath = !Mover.path.empty();
	const bool bOtherPath = Other && Other->Mover && !Other->Mover->path.empty();
	In.headOn = ei::nav::headOn(bHasPath, bHasPath ? Mover.path[0] : ei::Vec2{}, Grid->unit(Row.Handle).pos,
		bOtherPath, bOtherPath ? Other->Mover->path[0] : ei::Vec2{}, Other && Other->Handle >= 0 ? Grid->unit(Other->Handle).pos : ei::Vec2{});
	In.waitingFor = [this](int32 Handle)
	{
		const FRow* R = RowOfHandle(Handle);
		return R && R->Mover ? int(R->Mover->waitOn) : -1;
	};
	const ei::nav::BlockDecision Decision = ei::nav::decideBlocked(In);
	if (Decision.action == ei::nav::BlockDecision::Queue)
	{
		Mover.waitOn = Step.blocker.unit;
		++Queues;
	}
	else if (Decision.action == ei::nav::BlockDecision::Replan)
	{
		if (Decision.cancelWaits)
		{
			Mover.waitOn = -1;
			if (Other && Other->Mover)
			{
				Other->Mover->waitOn = -1;
			}
		}
		// 547890's blocked replan aims at the request's goal (+0x60): after a partial plan that is the order's goal,
		// not the partial route's end (GitHub #137).
		const ei::Vec2 To = !Mover.incomplete && !Mover.path.empty() ? Mover.path.back() : Row.To;
		Mover.hasAvoidAt = Decision.hasMovingAt;
		Mover.avoidAt = Step.blockedAt;
		++Replans;
		const int32 PlainTarget = Row.TargetHandle;
		// Only a follow move aims at the leader: a party member keeps its leader through loot or steal walks (ACC-2457ef6).
		// CL-478: the follow walk is named by OrderKind(); StateName() says "order", so this never held and the
		// leader's stamp moved the replanned end off its cell (unit.gd _blocked_by lifts _order_target() for a follow).
		const bool bFollowing = AI && AI->PartyLeaderUnit() && FCString::Strcmp(AI->OrderKind(), TEXT("follow")) == 0;
		if (const FRow* Leader = bFollowing ? RowOf(AI->PartyLeaderUnit()) : nullptr; Leader && PlainTarget < 0)
		{
			Row.TargetHandle = Leader->Handle;
		}
		const bool bPlanned = PlanRoute(Row, To, Mover.pathLimit);
		Row.TargetHandle = PlainTarget;
		if (!bPlanned)
		{
			++BlockedRoutes;
			// GH-325: a unit shuts the way: wait and plan again toward the order's goal before giving up.
			if (!StartRetry(Row, false))
			{
				// The AI plans again from here (_retry_group_move, _fail_order after that).
				Finish(Row, false, false);
			}
		}
	}
}

namespace
{
// GH-325: a wait of RetryTicks (about two seconds) with a fresh plan every RetryEvery ticks, at most RetryMaxWindows
// an order.
constexpr int32 RetryTicks = 36, RetryEvery = 3, RetryMaxWindows = 4;
}

bool UEIGridNav::StartRetry(FRow& Row, bool bArrives)
{
	// GH-325 (owner, Q-126): only a player's unit waits (the AI's own replans stay the original's), only for a way shut
	// by other units, and a bounded number of times an order.
	const AEIUnit* U = Row.Unit.Get();
	if (!U || !U->bPlayerUnit || Row.RetryWindows >= RetryMaxWindows || !UnitsNear(Row)) return false;
	++Row.RetryWindows;
	++RetryWaits;
	Row.RetryUntil = CompletedTicks + RetryTicks;
	Row.bRetryArrives = bArrives;
	Row.Mover->path.clear();
	Row.Mover->incomplete = false;
	return true;
}

bool UEIGridNav::FarFromGoal(const FRow& Row) const
{
	const ei::Vec2 Here = Grid->unit(Row.Handle).pos;
	return FMath::Square(Row.To.x - Here.x) + FMath::Square(Row.To.y - Here.y) > 0.75f * 0.75f;
}

bool UEIGridNav::UnitsNear(const FRow& Row) const
{
	// Another unit, not the players' (a companion's slot is no shut way), within 6 m of the waiting unit or its goal.
	const ei::Vec2 Here = Grid->unit(Row.Handle).pos;
	for (const TUniquePtr<FRow>& Other : Rows)
	{
		if (Other.Get() == &Row || Other->Handle < 0 || !Other->Unit.IsValid() || !Other->Unit->IsAlive() || Other->Unit->bPlayerUnit) continue;
		const ei::Vec2 P = Grid->unit(Other->Handle).pos;
		if (FMath::Square(P.x - Here.x) + FMath::Square(P.y - Here.y) < 36.0f
			|| FMath::Square(P.x - Row.To.x) + FMath::Square(P.y - Row.To.y) < 36.0f) return true;
	}
	return false;
}

void UEIGridNav::Finish(FRow& Row, bool bArrived, bool bCounted)
{
	AEIUnit* U = Row.Unit.Get();
	Row.bOrder = false;
	Arrivals += bArrived ? 1 : 0;
	Failures += bArrived || !bCounted ? 0 : 1;
	AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
	if (UEIPathFollowingComponent* Path = AI ? Cast<UEIPathFollowingComponent>(AI->GetPathFollowingComponent()) : nullptr)
	{
		Path->FinishGridMove(bArrived);
	}
}

void UEIGridNav::UpdateStandingFloor(FRow& Row, AEIUnit& Unit, const FVector& At, bool bAcquire)
{
	const AEIMapActor* Map = Row.FloorMap.Get();
	if (bAcquire || !Map)
	{
		Map = MapAt(At);
		Row.FloorMap = Map;
		Row.FloorRevision = Map ? Map->AuthoredFloorRevision() : 0;
		constexpr float ContactTolerance = 0.2f;  // physical contact and the capsule's small clearance, in metres
		Row.StandingFloor = Map ? Map->AuthoredFloorNearEI(float(At.X / 100.0), float(-At.Y / 100.0),
			float((At.Z - HalfHeight(&Unit)) / 100.0), ContactTolerance) : std::nullopt;
		return;
	}
	const uint64 Revision = Map->AuthoredFloorRevision();
	if (Revision == Row.FloorRevision) return;
	Row.FloorRevision = Revision;
	if (!Row.StandingFloor) return;

	const float X = float(At.X / 100.0), Y = float(-At.Y / 100.0);
	const auto Height = Map->AuthoredFloorHeightAtEI(X, Y, Row.StandingFloor->surface);
	if (!Height || *Height < Map->HeightAtEI(X, Y))
	{
		Row.StandingFloor.reset();
		return;
	}
	// Carry a stationary occupant on its own face, keeping any small clearance.
	// A new higher deck at the same XY is a different support.
	const float Delta = (*Height - Row.StandingFloor->height) * 100.0f;
	Row.StandingFloor->height = *Height;
	if (FMath::IsNearlyZero(Delta, 0.001f)) return;
	const FVector Carried = At + FVector(0.0, 0.0, Delta);
	Unit.SetActorLocation(Carried, false, nullptr, ETeleportType::TeleportPhysics);
	Unit.NoteLogicDrawn(Carried);
	Row.LastWritten = Carried;
	Row.GroundFrom = Row.GroundTo = float(Carried.Z);
	Row.bWritten = false;
}

void UEIGridNav::UnitTick(FRow& Row, double Now)
{
	AEIUnit* U = Row.Unit.Get();
	if (!U || Row.Handle < 0)
	{
		return;
	}
	Row.StartPhase = -1.0f;  // CL-566: a tick's step is drawn over a whole interval
	ON_SCOPE_EXIT
	{
		// The next unit in the rows reads this tick's step, as in unit.gd, though the actor is drawn behind it.
		if (Row.Handle >= 0)
		{
			U->SetLogicSpot(ToUE(Grid->unit(Row.Handle).pos, Row.GroundTo));
		}
	};
	if (!U->IsAlive())
	{
		if (!Grid->unit(Row.Handle).dead)
		{
			Grid->setUnitDead(Row.Handle, true);
			Row.FloorMap.Reset();
		}
		return;
	}
	if (Grid->unit(Row.Handle).dead)
	{
		Grid->setUnitDead(Row.Handle, false);  // risen
	}
	if (U->bActivityFrozen)
	{
		return;  // the active set: no ticks, its stamp stays
	}
	ei::nav::Mover& Mover = *Row.Mover;
	AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
	UCharacterMovementComponent* Move = U->GetCharacterMovement();
	const FVector Actor = U->GetActorLocation();
	// Direct control keeps its own steering: the grid only follows it. An order the
	// unit got under direct control (E on a lever, a loot) walks on as any other.
	if (AI && AI->bDirectControlled && !Row.bOrder && !U->DirectSteer.IsNearlyZero())
	{
		Row.FloorMap.Reset();
		// unit.gd _do_direct_move on the grid: the step is the grid's, as Godot's, and the actor is drawn between
		// the logic ticks as an ordered walk is. The engine's capsule does not move it.
		if (Move->IsComponentTickEnabled())
		{
			Move->SetComponentTickEnabled(false);
		}
		// Moved by something else (the capsule before the grid took it, a teleport, a script): the grid follows.
		const bool bExternalXY = FVector::DistSquared2D(Actor, Row.LastWritten) > 4.0;
		if (bExternalXY)
		{
			Grid->setUnitPos(Row.Handle, ToEI(Actor));
			Row.DirectGuide.clear();
			++Teleports;
		}
		const ei::Vec2 From = Grid->unit(Row.Handle).pos;
		const ei::Vec2 V{float(U->DirectSteer.X), float(-U->DirectSteer.Y)};
		const double Speed = Move->MaxWalkSpeed / 100.0;
		const ei::Vec2 Next = ei::direct::gridStep(*Grid, Row.Handle, V, Speed, ei::nav::TickSeconds, U->MoveClass(),
			U->BodyRadius() / 100.0, FacingOf(U), Row.DirectGuide, [](ei::Vec2) { return false; });
		Grid->setUnitPos(Row.Handle, Next);
		const bool bStepped = Next.x != From.x || Next.y != From.y;
		Row.DirectSteps += bStepped;
		Row.DirectRefused += !bStepped;
		const bool bMoved = (double(Next.x) - From.x) * (double(Next.x) - From.x) + (double(Next.y) - From.y) * (double(Next.y) - From.y) > 1e-8;
		Grid->setUnitMoving(Row.Handle, bMoved);
		Grid->trackUnit(Row.Handle);
		Row.DrawFrom = From;
		Row.DrawTo = Next;
		const FVector Flat = ToUE(Next, Actor.Z);
		const bool bExternalZ = !FMath::IsNearlyEqual(Actor.Z, Row.LastWritten.Z, 0.1);
		const double FromZ = Row.bDirectGrid && !bExternalXY && !bExternalZ ? Row.GroundTo : Actor.Z;
		Row.GroundFrom = float(Actor.Z);
		Row.GroundTo = StandZ(U, ToUE(From, FromZ), Flat);
		Move->Velocity = bMoved ? (Flat - ToUE(From, Actor.Z)) / ei::nav::TickSeconds : FVector::ZeroVector;
		Row.bWritten = true;
		Row.bDirectGrid = true;
		Row.bWasMoving = bMoved;
		return;
	}
	if (Row.bDirectGrid)
	{
		Row.bDirectGrid = false;
		Row.DirectGuide.clear();
		Move->Velocity = FVector::ZeroVector;
		Row.LastWritten = Actor;
	}
	if (AI && AI->bDirectControlled && !Row.bOrder)
	{
		Row.FloorMap.Reset();
		// CL-144: an idle direct unit stands where its last step left it, as any idle unit; the engine's capsule does not
		// settle it. Left to its gravity and floor sweep, a first-person hero sank into a bridge deck, slid down banks,
		// and where the deck's mesh let the capsule through, fell to the ground under the bridge.
		if (Move->IsComponentTickEnabled())
		{
			Move->SetComponentTickEnabled(false);
			Move->Velocity = FVector::ZeroVector;
		}
		// unit.gd _do_direct_move moves pos by its steps only; an idle direct hero drifted 0.1 mm into
		// the next cell row as the capsule settled, and the orc's path to him with it (direct_bow_orc).
		const FVector Spot = DirectLogicSpot(U, Row.LastWritten);
		if (Spot != Actor)
		{
			U->SetActorLocation(Spot);
		}
		Grid->setUnitPos(Row.Handle, ToEI(Spot));
		Grid->setUnitMoving(Row.Handle, Move->Velocity.SizeSquared2D() > 1.0);
		Grid->trackUnit(Row.Handle);
		Row.LastWritten = Spot;
		return;
	}
	if (Move->IsComponentTickEnabled())
	{
		Move->SetComponentTickEnabled(false);
		Move->Velocity = FVector::ZeroVector;
	}
	// Moved by something else: a teleport, a script, a load, a deployment.
	const bool bExternalXY = FVector::DistSquared2D(Actor, Row.LastWritten) > 4.0;
	const bool bExternalZ = !FMath::IsNearlyEqual(Actor.Z, Row.LastWritten.Z, 0.1);
	if (bExternalXY)
	{
		Grid->setUnitPos(Row.Handle, ToEI(Actor));
		Mover.clear();
		Mover.path.clear();
		++Teleports;
		if (Row.bOrder && AI)
		{
			PlanRoute(Row, Row.To, Row.Limit);
		}
	}
	Row.LastWritten = Actor;
	const int32 Class = U->MoveClass();
	const ei::nav::UnitRow& Rec = Grid->unit(Row.Handle);
	if (Rec.moveClass != Class)
	{
		Grid->setUnitClass(Row.Handle, Class, U->Figure ? U->Figure->PostureClass(ei::play::StanceStand) : Class);
	}
	const float Radius = U->BodyRadius() / 100.0f;
	if (!FMath::IsNearlyEqual(float(Rec.radius), Radius, 0.001f))
	{
		Grid->setUnitRadius(Row.Handle, Radius);
	}
	Row.DrawFrom = Grid->unit(Row.Handle).pos;
	Grid->setUnitMoving(Row.Handle, false);
	Mover.moving = false;
	Mover.moveSpeed = 0.0;
	if (!Mover.hasMotion())
	{
		Mover.facing = FacingOf(U);
	}
	const bool bWalking = Row.bOrder && AI && AI->GetMoveStatus() == EPathFollowingStatus::Moving && !U->BlocksOrderedMovement();
	if (bWalking)
	{
		Mover.base = U->GridMoveBase(false) * MovePace(U);
		Mover.turn = U->GridMoveBase(true) * ei::nav::RotateSpeedMult * MovePace(U);
		if (Row.AcceptCm > 25.0f && FVector::DistSquared2D(Actor, Row.Goal) <= FMath::Square(Row.AcceptCm))
		{
			Finish(Row, true);
		}
		else if (Row.RetryUntil >= 0 && Mover.path.empty())
		{
			// GH-325: waiting for a way shut by units; every few ticks a fresh order's plan (retry and goal search).
			if ((Row.RetryUntil - CompletedTicks) % RetryEvery == 0)
			{
				Mover.freshOrder = true;
				const ei::Vec2 Here = Grid->unit(Row.Handle).pos;
				if (PlanRoute(Row, Row.To, Row.Limit) && !Mover.path.empty()
					&& FMath::Square(Mover.path.back().x - Here.x) + FMath::Square(Mover.path.back().y - Here.y) >= 0.25f * 0.25f)
				{
					Row.RetryUntil = -1;
					++RetryArrivals;
				}
				else
				{
					Mover.path.clear();  // no headway yet: keep waiting
					Mover.incomplete = false;
				}
			}
			if (Row.RetryUntil >= 0 && CompletedTicks >= Row.RetryUntil)
			{
				Row.RetryUntil = -1;
				Finish(Row, Row.bRetryArrives);
			}
		}
		else if (Mover.path.empty() && !PlanRoute(Row, Row.To, Row.Limit))
		{
			Finish(Row, false);
		}
		else
		{
			const ei::nav::Mover::Step Step = Mover.stepAlongPath(1.0);
			const bool bPartialEnd = Mover.incomplete;  // GH-325: a partial route's end (before ContinueIncomplete)
			if (Step.blocked)
			{
				Block(Row, Step);
			}
			else if (Step.topologyBlocked)
			{
				Replans += Step.topologyRetry ? 1 : 0;
				if (!Step.topologyRetry || !PlanRoute(Row, Row.To, Mover.pathLimit))
				{
					Finish(Row, false);
				}
			}
			else if (Step.arrived && Mover.incomplete && ContinueIncomplete(Row))
			{
				++Continuations;  // GitHub #137: the walk goes on toward the order's goal
			}
			else if (Step.arrived && (bPartialEnd || (Row.TargetHandle < 0 && Row.ObjectKey < 0)) && FarFromGoal(Row)
				&& StartRetry(Row, true))
			{
				// GH-325: a plain move's route (or a partial one without headway) that ended short of the goal because
				// units shut the way in: wait for it (it ends there silently after the wait, as before).
			}
			else if (Step.arrived)
			{
				if (Mover.moving)
				{
					FRotator Rot = U->GetActorRotation();
					Rot.Yaw = FMath::RadiansToDegrees(-float(Mover.facing));
					U->SetActorRotation(Rot);
				}
				Finish(Row, true);
			}
		}
	}
	Grid->trackUnit(Row.Handle);
	// Where the unit is now, on the logic tick; Draw interpolates towards it.
	const ei::Vec2 Here = Grid->unit(Row.Handle).pos;
	Row.DrawTo = Here;
	if (Mover.moving || Row.bWasMoving)
	{
		const FVector Flat = ToUE(Here, Actor.Z);
		const double FromZ = bExternalXY || bExternalZ ? Actor.Z : Row.GroundTo;
		Row.GroundFrom = float(Actor.Z);
		Row.GroundTo = StandZ(U, ToUE(Row.DrawFrom, FromZ), Flat);
		const FVector Velocity = (Flat - Actor).GetSafeNormal2D() * Mover.moveSpeed * 100.0;
		Move->Velocity = Mover.moving ? (Velocity.IsNearlyZero() ? U->GetActorForwardVector() * Mover.moveSpeed * 100.0 : Velocity) : FVector::ZeroVector;
		Row.bWritten = true;
	}
	if (Mover.moving)
	{
		Row.FloorMap.Reset();
	}
	else
	{
		const bool bRepositioned = bExternalXY || bExternalZ;
		if (!Row.bWasMoving && (bRepositioned || !Row.bWritten))
		{
			Row.GroundFrom = Row.GroundTo = float(Actor.Z);
			if (bRepositioned) U->NoteLogicDrawn(Actor);
			Row.bWritten = false;
		}
		UpdateStandingFloor(Row, *U, ToUE(Here, Row.GroundTo), Row.bWasMoving || bRepositioned);
	}
	Row.bWasMoving = Mover.moving;
}

void UEIGridNav::LogicTick(double Now)
{
	// Registration order, as the remake's unit rows.
	for (int32 I = Rows.Num() - 1; I >= 0; --I)
	{
		if (!Rows[I]->Unit.IsValid())
		{
			if (Rows[I]->Handle >= 0)
			{
				Grid->removeUnit(Rows[I]->Handle);
				ByHandle.Remove(Rows[I]->Handle);
			}
			ByUnit.Remove(Rows[I]->Unit);
			Rows.RemoveAt(I);
		}
	}
	for (int32 I = 0; I < Rows.Num(); ++I)
	{
		if (Rows[I]->StepsAhead > 0)
		{
			--Rows[I]->StepsAhead;  // its AI's tick has moved it (StepWithAI)
			continue;
		}
		UnitTick(*Rows[I], Now);
		if (AEIUnit* U = Rows[I]->Unit.Get()) U->NoteStep(CompletedTicks);  // the trap pass reads each step (AUD-d1fdee3)
	}
	++CompletedTicks;
}

int32 UEIGridNav::TicksDue(float DeltaSeconds) const
{
	int32 Due = 0;
	for (float Left = Accumulated + DeltaSeconds; Left >= float(ei::nav::TickSeconds); Left -= float(ei::nav::TickSeconds))
	{
		++Due;
	}
	return Due;
}

void UEIGridNav::StepWithAI(AEIUnit* Unit, float DeltaSeconds, bool bHold)
{
	// unit.gd tick: a unit thinks and takes its step in its own tick, and the next unit in the
	// rows sees that step (its _moving, its future_pos). This frame's logic ticks are counted as
	// Tick below will count them; each is taken here once, and that pass leaves this unit out.
	UWorld* World = GetWorld();
	FRow* Row = Grid.IsValid() && World && Applies() ? RowOf(Unit) : nullptr;
	if (!Row)
	{
		return;
	}
	for (const int32 Due = TicksDue(DeltaSeconds); Row->StepsAhead < Due; ++Row->StepsAhead)
	{
		if (!bHold)
		{
			UnitTick(*Row, World->GetTimeSeconds());
		}
		Unit->NoteStep(CompletedTicks + Row->StepsAhead);  // this step's place, held or moved (AUD-d1fdee3)
		if (!bHold && EITestRolls::TickFrames())
		{
			Draw(*Row, 1.0f);  // the checks read logic: the next unit sees this step at once
		}
	}
}

void UEIGridNav::Draw(FRow& Row, float Fraction)
{
	AEIUnit* U = Row.Unit.Get();
	if (!U || Row.Handle < 0 || !Row.Mover || !Row.bWritten || U->bActivityFrozen)
	{
		return;
	}
	ei::nav::Mover& Mover = *Row.Mover;
	const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
	if (!U->IsAlive() || (AI && AI->bDirectControlled && !Row.bOrder && !Row.bDirectGrid))
	{
		return;
	}
	const FVector Actor = U->GetActorLocation();
	if (FVector::DistSquared2D(Actor, Row.LastWritten) > 4.0 && FVector::DistSquared2D(Actor, ToUE(Grid->unit(Row.Handle).pos, Actor.Z)) > 4.0)
	{
		return;  // moved by something else since the tick: UnitTick follows it
	}
	const bool bLive = Mover.hasMotion() && !U->BlocksOrderedMovement();
	// (The exact checks stand on the tick itself, and the tick's own heading is its facing.)
	const ei::nav::SplineSample Sample = bLive ? Mover.future(EITestRolls::TickFrames() ? 0.0 : double(Fraction)) : ei::nav::SplineSample{};
	// Game logic reads this position. Drawn ahead of the logic tick, a unit passed its
	// strike check early and stepped back when it stopped; between the last two ticks it
	// walks on to the logic position (unit.gd: pos), as a stop does there.
	const ei::Vec2 Logic = Grid->unit(Row.Handle).pos;
	if (Logic.x != Row.DrawTo.x || Logic.y != Row.DrawTo.y)
	{
		Row.DrawFrom = Row.DrawTo = Logic;  // moved between ticks: a displacement
	}
	// CL-566: a first step taken in its order's frame is drawn from that frame's phase to the next tick.
	const float Along = Row.StartPhase >= 0.0f && Row.StartPhase < 1.0f
		? FMath::Clamp((Fraction - Row.StartPhase) / (1.0f - Row.StartPhase), 0.0f, 1.0f) : FMath::Clamp(Fraction, 0.0f, 1.0f);
	const ei::Vec2 At{FMath::Lerp(Row.DrawFrom.x, Row.DrawTo.x, Along), FMath::Lerp(Row.DrawFrom.y, Row.DrawTo.y, Along)};
	const FVector To = ToUE(At, FMath::Lerp(Row.GroundFrom, Row.GroundTo, Along));
	U->SetActorLocation(To, false, nullptr, ETeleportType::None);
	U->NoteLogicDrawn(To);
	Row.LastWritten = To;
	if (Sample.active && (Sample.d.x != 0.0 || Sample.d.y != 0.0))
	{
		FRotator Rot = U->GetActorRotation();
		Rot.Yaw = GridYawOf(Sample.d);
		U->SetActorRotation(Rot);
		Mover.facing = FacingOf(U);
	}
	if (!Mover.moving && !bLive && Row.DrawFrom.x == Row.DrawTo.x && Row.DrawFrom.y == Row.DrawTo.y)
	{
		Row.bWritten = false;
	}
}

void UEIGridNav::TickAuthority(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay() || World->IsPaused() || !Applies())
	{
		return;
	}
	if (ArenaOf(World) && !Grid.IsValid())
	{
		// Autochess has no load span that starts the build (the campaign's StartPlay does): start it on the worker
		// here and join only once the worker is done. A fighting board's own queries join it at once (EnsureGrid);
		// before, the first tick built the 3x3 courtyard grid on the game thread (load audit LDP-8b46ffb).
		BeginBuild();
		if (BuildTask.IsValid() && !BuildTask.IsReady())
		{
			return;
		}
	}
	FinishBuild();
	if (!Grid.IsValid())
	{
		return;
	}
	if (const UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World))
	{
		RecastTasksPeak = FMath::Max(RecastTasksPeak, Nav->GetNumRemainingBuildTasks() + Nav->GetNumRunningBuildTasks());
		if (const int32 Invokers = Nav->GetInvokerLocations().Num(); Invokers > RecastInvokersPeak)
		{
			RecastInvokersPeak = Invokers;
			if (!EINavQuery::BuildsRecast(this))
			{
				for (TObjectIterator<UNavigationInvokerComponent> It; It; ++It)
				{
					if (It->GetWorld() == World && It->IsActive())
					{
						UE_LOG(LogTemp, Warning, TEXT("EI grid navigation: %s still generates a navmesh"), *GetNameSafe(It->GetOwner()));
						break;
					}
				}
			}
		}
	}
	for (Accumulated += DeltaTime; Accumulated >= float(ei::nav::TickSeconds); Accumulated -= float(ei::nav::TickSeconds))
	{
		LogicTick(World->GetTimeSeconds());
	}
	// CL-566 (owner, Q-129): a unit a player ordered from standing still takes its step now, through the same UnitTick,
	// unless a tick since the order has already stepped it (its AI's or the world's pass). It is one step ahead, as if
	// the click had come just before a tick, and that step is drawn over the rest of this interval. Not under the exact
	// checks' fixed frames, nor so near the next tick that the step would be drawn in a jump.
	for (const TUniquePtr<FRow>& Row : Rows)
	{
		if (!Row->bStartNow) continue;
		Row->bStartNow = false;
		if (EITestRolls::TickFrames() || !Row->bOrder || Row->OrderedTick != CompletedTicks || Row->StepsAhead != 0
			|| Accumulated > 0.75f * float(ei::nav::TickSeconds)) continue;
		UnitTick(*Row, World->GetTimeSeconds());
		if (AEIUnit* U = Row->Unit.Get()) U->NoteStep(CompletedTicks);  // the trap pass (AUD-d1fdee3): the coming tick's place
		Row->StartPhase = Accumulated / float(ei::nav::TickSeconds);
		++FirstStepsNow;
	}
	// A fixed 55 ms frame ends exactly on a tick: without this every actor would read the tick before
	// (its fraction 0), where a real frame stands somewhere between the two. The exact checks read logic.
	const float Fraction = EITestRolls::TickFrames() ? 1.0f : Accumulated / float(ei::nav::TickSeconds);
	for (const TUniquePtr<FRow>& Row : Rows)
	{
		Draw(*Row, Fraction);
	}
	++DrawPasses;
}
