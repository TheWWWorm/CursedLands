#if WITH_DEV_AUTOMATION_TESTS && WITH_RECAST
#include "EIFigureComponent.h"
#include "EIGridNav.h"
#include "EINavAreas.h"
#include "EIPathFollowingComponent.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "AI/Navigation/NavigationDirtyArea.h"
#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NavAreas/NavArea_Null.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavModifierComponent.h"
#include "NavigationData.h"
#include "NavigationSystem.h"

class FEIRecastRouteFixtureTest : public FAutomationTestBase
{
protected:
	FEIRecastRouteFixtureTest(const FString& Name, bool bComplex) : FAutomationTestBase(Name, bComplex) {}
	bool RunFixture(bool bInvalidation);
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FEIRecastPostureRouteTest, FEIRecastRouteFixtureTest,
	"CursedLands.Campaign.Posture.ReplanRecastRoute",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
	 EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FEIRecastAlternateRouteTest, FEIRecastRouteFixtureTest,
	"CursedLands.Campaign.Navigation.InvalidatedPathAlternateRoute",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
	 EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIRecastPostureRouteTest::RunTest(const FString& Parameters)
{
	return RunFixture(false);
}

bool FEIRecastAlternateRouteTest::RunTest(const FString& Parameters)
{
	return RunFixture(true);
}

bool FEIRecastRouteFixtureTest::RunFixture(bool bInvalidation)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(true).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated native Recast world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UNavigationSystemV1* Navigation = UNavigationSystemV1::GetCurrent(World);
	if (!TestNotNull(TEXT("native runtime navigation system"), Navigation)) return false;
	TestFalse(TEXT("fixture uses Recast outside the campaign grid"), EINavQuery::UsesGrid(World));

	AActor* Floor = World->SpawnActor<AActor>();
	ANavMeshBoundsVolume* Volume = World->SpawnActor<ANavMeshBoundsVolume>();
	AActor* Water = World->SpawnActor<AActor>();
	AActor* Goal = World->SpawnActor<AActor>();
	if (!TestTrue(TEXT("real floor, bounds, navigation modifier and actor goal"), Floor && Volume && Water && Goal)) return false;
	UBoxComponent* FloorCollision = NewObject<UBoxComponent>(Floor);
	Floor->AddInstanceComponent(FloorCollision);
	Floor->SetRootComponent(FloorCollision);
	FloorCollision->SetMobility(EComponentMobility::Static);
	FloorCollision->InitBoxExtent(FVector(1600, 1200, 50));
	FloorCollision->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	FloorCollision->SetCanEverAffectNavigation(true);
	FloorCollision->SetRelativeLocation(FVector(0, 0, -50));
	FloorCollision->RegisterComponent();

	// Stock bounds volume reads registered primitive bounds, including noncolliding components.
	UBoxComponent* Bounds = NewObject<UBoxComponent>(Volume);
	Volume->AddInstanceComponent(Bounds);
	Bounds->SetupAttachment(Volume->GetRootComponent());
	Bounds->SetMobility(EComponentMobility::Static);
	Bounds->InitBoxExtent(FVector(1700, 1300, 500));
	Bounds->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Bounds->SetCanEverAffectNavigation(false);
	Bounds->RegisterComponent();
	if (!TestTrue(TEXT("bounds volume encloses the generated floor"), Volume->GetComponentsBoundingBox(true).IsInside(FVector(1500, 1150, 0)))) return false;

	// Put shallow water in the direct corridor. Standing can cross. Crawling has to go around it.
	USceneComponent* WaterRoot = NewObject<USceneComponent>(Water);
	Water->AddInstanceComponent(WaterRoot);
	Water->SetRootComponent(WaterRoot);
	WaterRoot->RegisterComponent();
	UNavModifierComponent* Modifier = NewObject<UNavModifierComponent>(Water);
	Water->AddInstanceComponent(Modifier);
	Modifier->FailsafeExtent = FVector(120, 730, 150);
	Modifier->AreaClass = EINav::WaterArea(1);
	Modifier->RegisterComponent();
	USceneComponent* GoalRoot = NewObject<USceneComponent>(Goal);
	Goal->AddInstanceComponent(GoalRoot);
	Goal->SetRootComponent(GoalRoot);
	GoalRoot->SetRelativeLocation(FVector(1100, 0, 5));
	GoalRoot->RegisterComponent();

	// Use the normal invoker generation policy without editing the global navigation config.
	if (Navigation->IsActiveTilesGenerationEnabled()) Navigation->RegisterNavigationInvoker(Floor, 3600.0f, 4600.0f);
	World->InitializeActorsForPlay(FURL());
	if (!Navigation->IsInitialized()) Navigation->InitializeForWorld(*World, FNavigationSystemRunMode::GameMode);
	Navigation->OnNavigationBoundsUpdated(Volume);
	Navigation->Tick(0.0f);
	Navigation->Build();  // completes the generators before returning
	ARecastNavMesh* Mesh = Cast<ARecastNavMesh>(Navigation->GetDefaultNavDataInstance(FNavigationSystem::DontCreate));
	if (!TestNotNull(TEXT("stock dynamic Recast mesh generated from the fixture collision"), Mesh)) return false;
	const auto PopulateTiles = [&]()
	{
		// Rebuild creates a generator with an empty active set. The cached invokers
		// can populate it without advancing the world's clock.
		if (Navigation->IsActiveTilesGenerationEnabled())
		{
			const auto& Invokers = Navigation->GetInvokerLocations();
			if (!TestTrue(TEXT("navigation cached the fixture invoker"), !Invokers.IsEmpty())) return false;
			Mesh->UpdateActiveTiles(Invokers);
			Mesh->EnsureBuildCompletion();
		}
		return TestTrue(TEXT("the stock Recast mesh contains populated tiles"), Mesh->GetNumActiveTiles() > 0);
	};
	if (!PopulateTiles()) return false;
	const int32 WaterArea = Mesh->GetAreaID(EINav::WaterArea(1).Get());
	if (!TestTrue(TEXT("production shallow-water area was registered"), WaterArea != INDEX_NONE)) return false;

	const FVector Start(-1100, 0, 5);
	const FTransform Transform(FRotator::ZeroRotator, Start + FVector(0, 0, 90));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("actual unit and controller use the generated floor"), Unit && AI)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(Transform);
	Unit->SetActorTickEnabled(false);
	Unit->SetCanAffectNavigationGeneration(false);
	Unit->HP = 100;
	Unit->bPlayerUnit = true;
	Unit->bAggressive = false;
	Unit->GetCharacterMovement()->SetComponentTickEnabled(false);
	Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	Unit->SetActorLocation(Unit->GetActorLocation() + (Start - Unit->GetNavAgentLocation()));
	AI->SetActorTickEnabled(false);
	AI->Possess(Unit);
	AI->SetMoveClass(Unit->MoveClass());
	auto* Following = Cast<UEIPathFollowingComponent>(AI->GetPathFollowingComponent());
	if (!TestTrue(TEXT("actual path follower runs Recast instead of the grid motor"), Following && !Following->bGridMotor)) return false;

	const auto CrawlClass = Unit->Figure->PostureClass(ei::play::StanceCrawl);
	const auto StandFilterClass = EINav::FilterFor(Unit->MoveClass());
	const auto CrawlFilterClass = EINav::FilterFor(CrawlClass);
	const FSharedConstNavQueryFilter StandFilter = UNavigationQueryFilter::GetQueryFilter(*Mesh, AI, StandFilterClass);
	const FSharedConstNavQueryFilter CrawlFilter = UNavigationQueryFilter::GetQueryFilter(*Mesh, AI, CrawlFilterClass);
	if (!TestTrue(TEXT("standing and crawling use distinct production query filters"), StandFilter.IsValid() && CrawlFilter.IsValid() && StandFilter != CrawlFilter)) return false;
	const auto UsesWater = [&](const FNavMeshPath& Path)
	{
		return Path.PathCorridor.ContainsByPredicate([&](NavNodeRef Poly) { return int32(Mesh->GetPolyAreaID(Poly)) == WaterArea; });
	};
	const auto Width = [](const FNavMeshPath& Path)
	{
		double Extent = 0.0;
		for (const FNavPathPoint& Point : Path.GetPathPoints()) Extent = FMath::Max(Extent, FMath::Abs(Point.Location.Y));
		return Extent;
	};

	if (bInvalidation)
	{
		const FVector OriginalGoal = Goal->GetActorLocation();
		AI->OrderMove(OriginalGoal, false);
		const FAIRequestID InitialRequest = AI->OrdinaryMoveRequest();
		const FNavPathSharedPtr OldPath = Following->GetPath();
		const auto* OldMeshPath = OldPath.IsValid() ? OldPath->CastPath<FNavMeshPath>() : nullptr;
		if (!TestTrue(TEXT("ordinary player order installed a complete Recast corridor through the water band"),
			AI->IsOrdered() && InitialRequest.IsValid() && OldMeshPath && OldPath->IsValid() &&
			!OldPath->IsPartial() && OldPath->GetNavigationDataUsed() == Mesh && UsesWater(*OldMeshPath) &&
			Width(*OldMeshPath) < 150.0 && FVector::Dist2D(OldPath->GetEndLocation(), OriginalGoal) < 25.0)) return false;

		// Identify rebuilt tiles that carried water polys used by this real path.
		// Save their original refs before regeneration changes the Detour salts.
		TSet<NavNodeRef> WaterPolys;
		for (const NavNodeRef Poly : OldMeshPath->PathCorridor)
		{
			if (int32(Mesh->GetPolyAreaID(Poly)) == WaterArea) WaterPolys.Add(Poly);
		}
		TArray<FNavTileRef> AllTiles, ChangedOldTiles;
		Mesh->GetAllNavMeshTiles(AllTiles);
		for (const FNavTileRef Tile : AllTiles)
		{
			TArray<FNavPoly> Polys;
			if (Mesh->GetPolysInTile(Tile, Polys) && Polys.ContainsByPredicate(
				[&](const FNavPoly& Poly) { return WaterPolys.Contains(Poly.Ref); }))
			{
				ChangedOldTiles.Add(Tile);
			}
		}
		if (!TestTrue(TEXT("real Detour tile refs captured for the traversed water polys"),
			!WaterPolys.IsEmpty() && !ChangedOldTiles.IsEmpty())) return false;

		int32 Invalidations = 0;
		const FDelegateHandle PathObserver = OldPath->AddObserver(FNavigationPath::FPathObserverDelegate::FDelegate::CreateLambda(
			[&](FNavigationPath*, ENavPathEvent::Type Event) { Invalidations += Event == ENavPathEvent::Invalidated ? 1 : 0; }));
		ON_SCOPE_EXIT { OldPath->RemoveObserver(PathObserver); };
		TArray<FPathFollowingResult> Completions;
		const FDelegateHandle FinishObserver = Following->OnRequestFinished.AddLambda(
			[&](FAIRequestID Id, const FPathFollowingResult& Result)
			{
				if (Id.GetID() == InitialRequest.GetID()) Completions.Add(Result);
			});
		ON_SCOPE_EXIT { Following->OnRequestFinished.Remove(FinishObserver); };
		// Test the engine's InvalidPath completion branch. A successful native
		// automatic repath would deliberately exercise a different branch.
		OldPath->EnableRecalculationOnInvalidation(false);
		const int32 BeforeReplans = AI->MoveReplans, BeforeRefusals = AI->NoPathRefusals;
		Unit->SetActorLocation(Unit->GetActorLocation() + FVector(150, 0, 0));
		const FVector RetryStart = Unit->GetNavAgentLocation();

		// Block the original corridor on the same live mesh. Leave room to
		// go around either side of the shallow-water modifier.
		const FVector Centre = Water->GetActorLocation(), Extent = Modifier->FailsafeExtent;
		Modifier->SetAreaClass(UNavArea_Null::StaticClass());
		Navigation->FlushPendingOperations();
		Mesh->RebuildDirtyAreas({FNavigationDirtyArea(FBox(Centre - Extent, Centre + Extent), ENavigationDirtyFlag::All)});
		Mesh->EnsureBuildCompletion();
		FPathFindingQuery DetourQuery(AI, *Mesh, RetryStart, OriginalGoal, StandFilter);
		DetourQuery.SetAllowPartialPaths(false);
		const FPathFindingResult Detour = Navigation->FindPathSync(DetourQuery);
		const auto* DetourPath = Detour.Path.IsValid() ? Detour.Path->CastPath<FNavMeshPath>() : nullptr;
		if (!TestTrue(TEXT("regenerated stock tiles supply a complete alternate route to the same goal"),
			Detour.IsSuccessful() && DetourPath && !Detour.Path->IsPartial() && !UsesWater(*DetourPath) &&
			Width(*DetourPath) > 500.0 && FVector::Dist2D(Detour.Path->GetEndLocation(), OriginalGoal) < 25.0)) return false;

		// UE 5.8's synchronous build barrier discards the tile-update refs.
		// Deliver the recorded old refs to the stock notification entry point,
		// which matches them against actual active Recast corridors.
		Mesh->OnNavMeshTilesUpdated(ChangedOldTiles);
		if (!TestTrue(TEXT("stock tile notification invalidates the actual old Recast path"),
			Invalidations == 1 && !OldPath->IsValid() && !OldPath->IsWaitingForRepath())) return false;
		Following->TickComponent(0.0f, LEVELTICK_All, &Following->PrimaryComponentTick);
		if (!TestTrue(TEXT("stock follower ends the original request with engine InvalidPath"),
			Completions.Num() == 1 && Completions[0].Code == EPathFollowingResult::Aborted &&
			Completions[0].HasFlag(FPathFollowingResultFlags::InvalidPath) &&
			!Completions[0].HasFlag(FPathFollowingResultFlags::MovementStop | FPathFollowingResultFlags::NewRequest))) return false;
		if (!TestTrue(TEXT("the invalid completion keeps the original player goal and queues one replan"),
			AI->IsOrdered() && AI->ScriptMoveGoal() == OriginalGoal && AI->MoveReplans == BeforeReplans + 1 &&
			!AI->OrdinaryMoveRequest().IsValid())) return false;

		// Advance past the normal deferred deadline without synthesizing a
		// controller callback or mutating private order state.
		const double BeforeTick = World->GetTimeSeconds();
		World->Tick(LEVELTICK_TimeOnly, 2.0f * ei::play::LogicTick);
		if (!TestTrue(TEXT("isolated world advanced past one full logic interval"),
			World->GetTimeSeconds() > BeforeTick + ei::play::LogicTick)) return false;
		static_cast<AActor*>(AI)->Tick(0.0f);
		const FAIRequestID Replanned = AI->OrdinaryMoveRequest();
		const FNavPathSharedPtr NewPath = Following->GetPath();
		const auto* NewMeshPath = NewPath.IsValid() ? NewPath->CastPath<FNavMeshPath>() : nullptr;
		TestTrue(TEXT("normal AI retry installs one new complete Recast request to the retained goal"),
			AI->IsOrdered() && AI->ScriptMoveGoal() == OriginalGoal && Replanned.IsValid() &&
			Replanned.GetID() != InitialRequest.GetID() && NewPath != OldPath && NewMeshPath && NewPath->IsValid() &&
			!NewPath->IsPartial() && NewPath->GetNavigationDataUsed() == Mesh &&
			AI->MoveReplans == BeforeReplans + 1 && AI->NoPathRefusals == BeforeRefusals && Completions.Num() == 1);
		if (NewMeshPath && NewPath->IsValid())
		{
			TestTrue(TEXT("replacement starts from current feet and goes around the newly blocked route"),
				FVector::Dist2D(NewPath->GetStartLocation(), RetryStart) < 25.0 &&
				FVector::Dist2D(NewPath->GetEndLocation(), OriginalGoal) < 25.0 &&
				!UsesWater(*NewMeshPath) && Width(*NewMeshPath) > 500.0);
		}
		return !HasAnyErrors();
	}

	FAIMoveRequest Move(Goal);
	Move.SetNavigationFilter(StandFilterClass).SetAcceptanceRadius(24.0f).SetAllowPartialPath(false)
		.SetRequireNavigableEndLocation(false).SetApplyCostLimitFromHeuristic(true, 5.0f, 3000.0f);
	FNavPathSharedPtr Active;
	const FPathFollowingRequestResult Request = static_cast<AAIController*>(AI)->MoveTo(Move, &Active);
	auto* InitialPath = Active.IsValid() ? Active->CastPath<FNavMeshPath>() : nullptr;
	const FString RequestDetails = FString::Printf(TEXT("code=%d, id=%u, tiles=%d, from %s to %s, path=%d, mesh=%d, goal=%d, follower=%d"),
		int32(Request.Code), uint32(Request.MoveId), Mesh->GetNumActiveTiles(), *Unit->GetNavAgentLocation().ToString(),
		*Goal->GetActorLocation().ToString(), InitialPath != nullptr, Active && Active->GetNavigationDataUsed() == Mesh,
		Active && Active->GetGoalActor() == Goal, Active && Following->GetPath() == Active);
	if (!TestTrue(TEXT("actual actor-goal move started on the stock Recast mesh: ") + RequestDetails, Request.Code == EPathFollowingRequestResult::RequestSuccessful &&
		Request.MoveId.IsValid() && InitialPath && Active->GetNavigationDataUsed() == Mesh && Active->GetGoalActor() == Goal && Following->GetPath() == Active)) return false;
	if (!TestTrue(TEXT("standing takes the short route through shallow water"), UsesWater(*InitialPath) && Width(*InitialPath) < 150.0)) return false;
	const TArray<NavNodeRef> StandingCorridor = InitialPath->PathCorridor;
	const FPathFindingQueryData StandingQuery = Active->GetQueryData();
	if (!TestTrue(TEXT("request installed nondefault partial, goal and cost policies"), !StandingQuery.bAllowPartialPaths &&
		!StandingQuery.bRequireNavigableEndLocation && StandingQuery.CostLimit < TNumericLimits<double>::Max())) return false;
	FPathFindingQuery CrawlOracle(AI, *Mesh, Start, Goal->GetActorLocation(), CrawlFilter);
	CrawlOracle.SetAllowPartialPaths(false);
	const FPathFindingResult CrawlRoute = Mesh->FindPath(Mesh->GetConfig(), CrawlOracle);
	const auto* CrawledPath = CrawlRoute.Path.IsValid() ? CrawlRoute.Path->CastPath<FNavMeshPath>() : nullptr;
	if (!TestTrue(TEXT("same mesh provides a longer complete dry corridor to crawlers"), CrawlRoute.IsSuccessful() && CrawledPath &&
		!UsesWater(*CrawledPath) && Width(*CrawledPath) > 500.0)) return false;

	int32 Updated = 0;
	const FDelegateHandle Observer = Active->AddObserver(FNavigationPath::FPathObserverDelegate::FDelegate::CreateLambda(
		[&](FNavigationPath*, ENavPathEvent::Type Event) { Updated += Event == ENavPathEvent::UpdatedDueToNavigationChanged ? 1 : 0; }));
	ON_SCOPE_EXIT { Active->RemoveObserver(Observer); };
	const float GoalTether = Active->GetGoalActorTetherDistance();
	Unit->HoldActionAtLeast(0.5f);
	if (!TestTrue(TEXT("standing start cell permits crawl while the action holds"), Unit->SetStance(ei::play::StanceCrawl))) return false;
	static_cast<AActor*>(AI)->Tick(0.0f);
	TestTrue(TEXT("locked request keeps its original corridor and filter"), Updated == 0 && InitialPath->PathCorridor == StandingCorridor &&
		Active->GetFilter() == StandFilter && AI->GetMoveStatus() == EPathFollowingStatus::Paused);
	const FVector UpdatedGoal = Goal->GetActorLocation() + FVector(80, 25, 0);
	Goal->SetActorLocation(UpdatedGoal);
	Unit->HoldActionAtMost(0.0f);
	static_cast<AActor*>(AI)->Tick(0.0f);
	const FPathFindingQueryData Refreshed = Active->GetQueryData();
	TestTrue(TEXT("unlock refreshes once in place and resumes the exact request"), Updated == 1 &&
		AI->GetCurrentMoveRequestID().GetID() == Request.MoveId.GetID() && Following->GetPath() == Active &&
		AI->GetMoveStatus() == EPathFollowingStatus::Moving);
	TestTrue(TEXT("actual Recast corridor switches to the new posture's complete dry route"), Active->IsValid() && !Active->IsPartial() &&
		!UsesWater(*InitialPath) && Width(*InitialPath) > 500.0 && Active->GetFilter() == CrawlFilter);
	TestTrue(TEXT("replan preserves actor tether and follows its current position"), Active->IsValid() && Active->GetGoalActor() == Goal &&
		Active->GetGoalActorTetherDistance() == GoalTether && FVector::Dist2D(Active->GetPathPoints().Last().Location, UpdatedGoal) < 30.0);
	TestTrue(TEXT("replan preserves original query owner, flags and limits"), Refreshed.Owner == StandingQuery.Owner &&
		Refreshed.bAllowPartialPaths == StandingQuery.bAllowPartialPaths && Refreshed.bRequireNavigableEndLocation == StandingQuery.bRequireNavigableEndLocation &&
		Refreshed.CostLimit == StandingQuery.CostLimit && Refreshed.NavDataFlags == StandingQuery.NavDataFlags);
	static_cast<AActor*>(AI)->Tick(0.0f);
	TestEqual(TEXT("unchanged posture does not refresh again"), Updated, 1);

	// The complete-corridor case above runs on the original mesh. Widen the
	// water only for this control, so no dry path connects the two sides.
	AI->StopMovement();
	Modifier->FailsafeExtent.Y = 1400.0;
	Modifier->UpdateNavigationBounds();
	Modifier->RefreshNavigationModifiers();
	Navigation->Tick(0.0f);
	Navigation->Build();
	if (!TestTrue(TEXT("full-width area rebuilds on the same stock Recast mesh"),
		Navigation->GetDefaultNavDataInstance(FNavigationSystem::DontCreate) == Mesh) || !PopulateTiles()) return false;
	// Force a fresh nav-location projection after replacing the tile data.
	Unit->SetActorLocation(Unit->GetActorLocation() + FVector(0, 40, 0));
	FPathFindingQuery PartialOracle(AI, *Mesh, Unit->GetNavAgentLocation(), Goal->GetActorLocation(), CrawlFilter);
	PartialOracle.SetAllowPartialPaths(false);
	const FPathFindingResult Forbidden = Mesh->FindPath(Mesh->GetConfig(), PartialOracle);
	PartialOracle.SetAllowPartialPaths(true);
	const FPathFindingResult Allowed = Mesh->FindPath(Mesh->GetConfig(), PartialOracle);
	if (!TestTrue(TEXT("real crawl path is partial and Recast reports the requested admission policy"),
		!Forbidden.IsSuccessful() && Forbidden.IsPartial() && Allowed.IsSuccessful() && Allowed.IsPartial())) return false;
	const auto CheckPartial = [&](bool bAllowPartial)
	{
		AI->StopMovement();
		Unit->SetStance(ei::play::StanceStand);
		FAIMoveRequest Control = Move;
		Control.SetAllowPartialPath(bAllowPartial);
		FNavPathSharedPtr Path;
		const FPathFollowingRequestResult Started = static_cast<AAIController*>(AI)->MoveTo(Control, &Path);
		if (!TestTrue(TEXT("standing reaches the other side of the full-width water band"),
			Started.Code == EPathFollowingRequestResult::RequestSuccessful && Path.IsValid() && Path->IsValid() && !Path->IsPartial())) return;
		int32 Completions = 0;
		EPathFollowingResult::Type Result = EPathFollowingResult::Success;
		const FDelegateHandle Completion = Following->OnRequestFinished.AddLambda(
			[&](FAIRequestID Id, const FPathFollowingResult& Finished)
			{
				if (Id.GetID() != Started.MoveId.GetID()) return;
				++Completions;
				Result = Finished.Code;
			});
		ON_SCOPE_EXIT { Following->OnRequestFinished.Remove(Completion); };
		Unit->HoldActionAtLeast(0.5f);
		TestTrue(TEXT("open start cell accepts crawl for the partial control"), Unit->SetStance(ei::play::StanceCrawl));
		static_cast<AActor*>(AI)->Tick(0.0f);
		TestTrue(TEXT("the original complete route is paused until the lock ends"),
			Completions == 0 && !Path->IsPartial() && AI->GetMoveStatus() == EPathFollowingStatus::Paused);
		Unit->HoldActionAtMost(0.0f);
		static_cast<AActor*>(AI)->Tick(0.0f);
		if (bAllowPartial)
		{
			TestTrue(TEXT("an allowed partial route retains the same request and path"), Completions == 0 &&
				Path->IsPartial() && Following->GetPath() == Path && AI->GetCurrentMoveRequestID().GetID() == Started.MoveId.GetID() &&
				AI->GetMoveStatus() == EPathFollowingStatus::Moving);
		}
		else
		{
			TestTrue(TEXT("a disallowed partial route ends once with native Invalid"), Completions == 1 &&
				Result == EPathFollowingResult::Invalid && !AI->GetCurrentMoveRequestID().IsValid() &&
				AI->GetMoveStatus() == EPathFollowingStatus::Idle);
		}
	};
	CheckPartial(false);
	CheckPartial(true);
	return true;
}
#endif
