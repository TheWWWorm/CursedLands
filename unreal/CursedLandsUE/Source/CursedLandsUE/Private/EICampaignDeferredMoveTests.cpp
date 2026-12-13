#if WITH_DEV_AUTOMATION_TESTS
#include "EIScriptSubsystem.h"
#include "EIGridNav.h"
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "Components/CapsuleComponent.h"
#include "Components/BoxComponent.h"
#include "EIPathFollowingComponent.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignDeferredMoveTest, "CursedLands.Campaign.Navigation.DeferredMove",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
	 EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEICampaignDeferredMoveTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated navigation world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};

	UEIGridNav* Nav = UEIGridNav::Get(World);
	if (!TestNotNull(TEXT("actual campaign grid subsystem"), Nav)) return false;
	Nav->AppliesCache = 1;
	Nav->Grid = MakeUnique<ei::nav::Grid>();
	Nav->bPrepared = true;
	ei::nav::CellSource Ground;
	Ground.quadsX = 32;
	Ground.quadsY = 12;
	Ground.vertexWidth = 33;
	Ground.maxAltitude = 51.1;
	Ground.heights.assign(33 * 13, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(32 * 12, 0);
	auto Model = std::make_shared<ei::FigModel>();
	ei::FigModel::Part Part;
	Part.name = "body";
	Part.hasFig = true;
	Part.fig.n = 1;
	Part.fig.data.resize(80);
	const float Bounds[] = {0, 0, 0, -1, -7, 0, 1, 7, 9, 0};
	FMemory::Memcpy(Part.fig.data.data() + 40, Bounds, sizeof(Bounds));
	Model->parts.push_back(std::move(Part));
	ei::MobObject Gate;
	Gate.kind = "OBJECT";
	Gate.templ = "nav_test";
	Gate.nid = 73;
	Gate.position = {16, 6, 0};
	if (!TestTrue(TEXT("flat grid with a full-width removable obstruction"), Nav->Grid->build(Ground, {{Gate, Model}}, 1))) return false;

	const FVector Start(400, -600, 90);
	const FVector Near(1000, -600, 0);
	const FVector Far(2700, -600, 0);
	const FTransform Transform(FRotator::ZeroRotator, Start);
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("native campaign pawn and controller"), Unit && AI)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(Transform);
	Unit->SetActorEnableCollision(false);
	Unit->SetActorTickEnabled(false);
	Unit->HP = 100;
	Unit->bPlayerUnit = true;
	Unit->bAggressive = false;
	Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	AI->SetActorTickEnabled(false);
	AI->Possess(Unit);
	auto* Path = Cast<UEIPathFollowingComponent>(AI->GetPathFollowingComponent());
	if (!TestNotNull(TEXT("actual campaign path follower"), Path)) return false;

	EINavQuery::FPath Query;
	const auto CanReachFar = [&]
	{
		return EINavQuery::FindPath(AI, Unit, Start, Far, {}, Query) && FVector::Dist2D(Query.End, Far) < 75.0f;
	};
	if (!TestFalse(TEXT("closed gate blocks the far destination"), CanReachFar())) return false;
	AI->OrderMove(Near, false);
	const FAIRequestID Original = AI->OrdinaryMoveRequest();
	if (!TestTrue(TEXT("ordinary near order started an actual grid request"), Original.IsValid())) return false;
	Unit->HoldActionAtLeast(0.5f);
	Unit->MovingHitMove = Original;
	TestFalse(TEXT("moving flinch continues its exact request"), Unit->BlocksOrderedMovement());
	AI->Tick(0);
	TestEqual(TEXT("unchanged moving order keeps the same request"), AI->OrdinaryMoveRequest().GetID(), Original.GetID());

	const int32 BeforeReplacement = Nav->Routes;
	const int32 BeforeRefusal = AI->NoPathRefusals;
	AI->OrderMove(Far, false);
	AI->Tick(0);
	TestTrue(TEXT("replacement remains ordered for campaign and group callers"), AI->IsOrdered());
	TestTrue(TEXT("queued story goal is already visible"), AI->ScriptMoveGoal() == Far);
	TestFalse(TEXT("explicit replacement stops the old request"), AI->OrdinaryMoveRequest().IsValid());
	TestEqual(TEXT("replacement does not search while the flinch holds it"), Nav->Routes, BeforeReplacement);
	TestEqual(TEXT("closed route makes no premature refusal"), AI->NoPathRefusals, BeforeRefusal);
	Nav->ObjectRemoved(Gate.nid);
	if (!TestTrue(TEXT("removing the live obstacle opens the far destination"), CanReachFar())) return false;
	AI->Tick(0);
	TestEqual(TEXT("opening the gate alone cannot release the lock"), Nav->Routes, BeforeReplacement);
	Unit->HoldActionAtMost(0);
	AI->Tick(0);
	TestEqual(TEXT("unlock starts exactly one route search"), Nav->Routes, BeforeReplacement + 1);
	TestTrue(TEXT("far replacement starts a new movement request"), AI->OrdinaryMoveRequest().IsValid() && AI->IsOrdered());
	TestEqual(TEXT("opening in time prevents the refusal"), AI->NoPathRefusals, BeforeRefusal);

	// A failed active request can queue an ordinary replan. It remains due
	// while the lock holds, with no additional search or retry-budget charge.
	if (!AI->OrdinaryMoveRequest().IsValid()) AI->OrderMove(Far, false);
	if (!TestTrue(TEXT("retry control has an open active route"), AI->OrdinaryMoveRequest().IsValid())) return false;
	Unit->HoldActionAtLeast(0.5f);
	Path->FinishGridMove(false);
	TestTrue(TEXT("failure schedules a bounded retry"), AI->RetryUntil >= AI->RetryAt);
	AI->RetryAt = World->GetTimeSeconds();
	const int32 BeforeRetry = Nav->Routes;
	AI->Tick(0);
	TestEqual(TEXT("due retry does not search while locked"), Nav->Routes, BeforeRetry);
	Unit->HoldActionAtMost(0);
	AI->Tick(0);
	TestEqual(TEXT("due retry searches at unlock"), Nav->Routes, BeforeRetry + 1);

	if (!TestTrue(TEXT("exhausted-retry control has an active route"), AI->OrdinaryMoveRequest().IsValid())) return false;
	AI->OrderReplans = 5;
	Unit->HoldActionAtLeast(0.5f);
	const int32 BeforeExhausted = AI->NoPathRefusals;
	Path->FinishGridMove(false);
	TestEqual(TEXT("exhausted retries stay silent during the lock"), AI->NoPathRefusals, BeforeExhausted);
	Unit->HoldActionAtMost(0);
	AI->Tick(0);
	TestEqual(TEXT("exhausted retries refuse exactly once at unlock"), AI->NoPathRefusals, BeforeExhausted + 1);

	AI->ScriptStop();
	Nav->ObjectAdded(Gate, Model);
	if (!TestFalse(TEXT("restored gate again blocks the destination"), CanReachFar())) return false;
	Unit->HoldActionAtLeast(0.5f);
	const int32 BeforeStop = Nav->Routes;
	AI->OrderMove(Far, false);
	AI->ScriptStop();
	Unit->HoldActionAtMost(0);
	AI->Tick(0);
	TestEqual(TEXT("explicit stop discards the queued route"), Nav->Routes, BeforeStop);
	TestFalse(TEXT("stopped order stays cancelled"), AI->IsOrdered());

	// The full-width gate can still admit a partial path up to the gate.
	// Seal the entire fixture for the distinct no-path control.
	auto SealModel = std::make_shared<ei::FigModel>(*Model);
	const float SealBounds[] = {0, 0, 0, -17, -7, 0, 17, 7, 9, 0};
	FMemory::Memcpy(SealModel->parts[0].fig.data.data() + 40, SealBounds, sizeof(SealBounds));
	ei::MobObject Seal = Gate;
	Seal.nid = 74;
	Nav->ObjectAdded(Seal, SealModel);
	if (!TestFalse(TEXT("fully sealed fixture has no partial path"), EINavQuery::FindPath(AI, Unit, Start, Far, {}, Query))) return false;
	Unit->HoldActionAtLeast(0.5f);
	const int32 BeforeClosedOrder = AI->NoPathRefusals;
	const int32 BeforeClosedSearch = Nav->Routes;
	AI->OrderMove(Far, false);
	AI->Tick(0);
	TestEqual(TEXT("still blocked route does not refuse during action"), AI->NoPathRefusals, BeforeClosedOrder);
	TestEqual(TEXT("fully sealed route stays unsearched while locked"), Nav->Routes, BeforeClosedSearch);
	Unit->HoldActionAtMost(0);
	AI->Tick(0);
	TestEqual(TEXT("still blocked route refuses exactly once at unlock"), AI->NoPathRefusals, BeforeClosedOrder + 1);
	TestFalse(TEXT("real refusal clears the order"), AI->IsOrdered());
	Nav->ObjectRemoved(Seal.nid);

	Unit->HoldActionAtLeast(0.5f);
	const int32 BeforeLatest = Nav->Routes;
	AI->OrderMove(Far, false);
	AI->OrderSwarm(Near, Near, false);
	TestTrue(TEXT("latest order retains swarm intent and goal while queued"), AI->IsOrdered() && AI->bSwarm && AI->ScriptMoveGoal() == Near);
	Unit->HoldActionAtMost(0);
	AI->Tick(0);
	TestEqual(TEXT("only the most recent route is searched"), Nav->Routes, BeforeLatest + 1);
	TestTrue(TEXT("latest swarm route starts"), AI->IsOrdered() && AI->bSwarm && AI->GetMoveStatus() == EPathFollowingStatus::Moving);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStationaryFloorRiderTest, "CursedLands.Campaign.Navigation.StationaryFloorRider",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIStationaryFloorRiderTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated native navigation world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};

	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Nav = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("actual map and Grid movement subsystem"), Map && Nav)) return false;
	auto Model = std::make_shared<ei::FigModel>();
	ei::FigModel::Part Deck;
	Deck.name = "base_deck";
	Deck.hasFig = true;
	Deck.fig.n = 8;
	Deck.fig.data.resize(40 + 8 * 40, 0);
	float Bounds[80] = {};
	for (int Index = 0; Index < 8; ++Index)
	{
		Bounds[24 + 3 * Index] = Bounds[25 + 3 * Index] = -2.f;
		Bounds[48 + 3 * Index] = Bounds[49 + 3 * Index] = 2.f;
		Bounds[50 + 3 * Index] = (Index & 2) ? 30.f : 1.f;
		Bounds[72 + Index] = 3.f;
	}
	FMemory::Memcpy(Deck.fig.data.data() + 40, Bounds, sizeof(Bounds));
	Model->parts.push_back(std::move(Deck));

	ei::MobObject Lift;
	Lift.kind = "OBJECT";
	Lift.templ = "test_lift";
	Lift.nid = 42;
	Lift.position = {8, 6, 0};
	ei::MobObject Other = Lift;
	Other.nid = 43;
	Other.position = {16, 6, 34};
	ei::Mob Mob;
	Mob.objects = {Lift, Other};
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat decoded fixture terrain"), bool(Terrain))) return false;
	Terrain->maxAltitude = 64.0f;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Map->InitializeQueryFixture(std::move(Terrain), Mob, {{"test_lift", Model}});
	if (!TestTrue(TEXT("the lower deck is exposed above the fixture terrain"),
		FMath::IsNearlyEqual(Map->StandableHeightAtEI(8, 6), 1.0f))) return false;
	Nav->AppliesCache = 1;
	Nav->Grid = MakeUnique<ei::nav::Grid>();
	Nav->bPrepared = true;
	ei::nav::CellSource Ground;
	Ground.quadsX = 32;
	Ground.quadsY = 12;
	Ground.vertexWidth = 33;
	Ground.maxAltitude = 64.0;
	Ground.heights.assign(33 * 13, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(32 * 12, 0);
	if (!TestTrue(TEXT("native movement grid built with the same two lift models"),
		Nav->Grid->build(Ground, {{Lift, Model}, {Other, Model}}, 1))) return false;

	const auto Spawn = [&](double X, double Feet) -> AEIUnit*
	{
		const FTransform Transform(FVector(X, -600, 500));
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Unit)
		{
			Unit->AutoPossessAI = EAutoPossessAI::Disabled;
			Unit->FinishSpawning(Transform);
			Unit->SetActorTickEnabled(false);
			Unit->SetActorEnableCollision(false);
			Unit->HP = 100;
			Unit->SetActorLocation(FVector(X, -600, Feet + Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
			Nav->AddUnit(Unit);
		}
		return Unit;
	};
	auto* Rider = Spawn(800, 102);
	auto* Airborne = Spawn(900, 180);
	auto* Bystander = Spawn(1200, 2);
	if (!TestTrue(TEXT("stationary Grid rows registered"), Rider && Airborne && Bystander &&
		Nav->RowOf(Rider) && Nav->RowOf(Airborne) && Nav->RowOf(Bystander))) return false;
	const auto Check = [&](const TCHAR* Label, AEIUnit& Unit, double X, double Feet)
	{
		const double Half = Unit.GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		const FVector Expected(X, -600, Feet + Half);
		const FVector Actor = Unit.GetActorLocation(), Logic = Unit.LogicLocation();
		const auto& Support = Nav->RowOf(&Unit)->StandingFloor;
		TestTrue(FString::Printf(TEXT("%s (expected %s, actor %s, logic %s, floor %s)"), Label,
			*Expected.ToString(), *Actor.ToString(), *Logic.ToString(),
			Support ? *FString::SanitizeFloat(Support->height) : TEXT("none")),
			Actor.Equals(Expected, 0.25) && Logic.Equals(Expected, 0.25));
	};
	Nav->LogicTick(0.0);
	Check(TEXT("unchanged lower deck keeps the rider's capsule clearance"), *Rider, 800, 102);
	if (!TestTrue(TEXT("unrelated upper deck moved above rider by actual scenery API"),
		Map->SetQueryObjectPosition(Other.nid, {9, 6, 34}))) return false;
	Nav->LogicTick(0.055);
	Check(TEXT("unrelated stacked deck does not acquire a rider below"), *Rider, 800, 102);

	Map->SetQueryObjectMorph(Lift.nid, 1.f);
	const double MapHeight = Map->QuantizedHeightAtEI(6.25f, 6.25f);
	const double GridHeight = Nav->Grid->cellHeight({6.25f, 6.25f});
	if (!TestTrue(FString::Printf(TEXT("lift morph committed in map (%.2f m) and movement Grid (%.2f m)"),
		MapHeight, GridHeight), MapHeight > 29.0 && GridHeight > 29.0)) return false;
	Nav->LogicTick(0.110);
	Check(TEXT("idle rider follows its own lift up, below the unrelated deck"), *Rider, 800, 3002);
	Check(TEXT("unit suspended over the deck does not become a rider"), *Airborne, 900, 180);
	Check(TEXT("unit off the footprint stays on the terrain"), *Bystander, 1200, 2);

	// AUD-a383380: find_spot's d is taken from world.ground_at, the raised deck (30 m) and not the land below it (0 m):
	// a failed probe 9 m away waits round(sqrt(81 + 30^2) / 3) = 10 ticks (before: round(9 / 3) = 3).
	{
		const double Raised = Map->StandableHeightAtEI(8.0f, 6.0f);
		int32 Cooldown = 0;
		FVector Spot;
		const bool bFound = Nav->FindSpot(Rider, FVector(800, 300, 0), 0.0f, Cooldown, Spot);
		TestFalse(TEXT("a probe off the movement grid fails"), bFound);
		TestTrue(FString::Printf(TEXT("the deck under the rider (%.2f m)"), Raised), Raised > 29.0);
		TestEqual(TEXT("the failed probe's cooldown counts the deck's height"), Cooldown,
			int32(FMath::Min(10, int32(FMath::RoundToInt(FMath::Sqrt(81.0 + Raised * Raised) / 3.0)))));
		TestEqual(TEXT("a cooldown tick refuses at once"), (Nav->FindSpot(Rider, FVector(800, 300, 0), 0.0f, Cooldown, Spot), Cooldown), int32(9));
	}

	// AUD-551213c: SetCP on a switched lift keeps the switched deck in the movement grid and the height query.
	{
		const float CellX = 6.25f, CellY = 6.25f;
		if (!TestTrue(TEXT("the switched deck stands in the movement grid"), Nav->Grid->cellHeight({CellX, CellY}) > 29.0)) return false;
		TestTrue(TEXT("SetCP writes the lift's own position again"), Map->SetQueryObjectPosition(Lift.nid, {8, 6, 0}));
		TestTrue(TEXT("the movement grid still has the switched deck (before: the authored 1 m deck)"),
			Nav->Grid->cellHeight({CellX, CellY}) > 29.0);
		TestTrue(TEXT("and the height query agrees"), Map->QuantizedHeightAtEI(CellX, CellY) > 29.0);
		// A move: the switched deck covers the cell it moved onto and leaves the one it left.
		TestTrue(TEXT("SetCP moves the lift 1 m west"), Map->SetQueryObjectPosition(Lift.nid, {7, 6, 0}));
		TestTrue(TEXT("the cell it now covers has the switched deck (before: the authored deck)"),
			Nav->Grid->cellHeight({5.25f, CellY}) > 29.0);
		TestTrue(TEXT("and so does the height query"), Map->QuantizedHeightAtEI(5.25f, CellY) > 29.0);
		TestTrue(TEXT("SetCP moves it back"), Map->SetQueryObjectPosition(Lift.nid, {8, 6, 0}));
		TestTrue(TEXT("the cell it left is ground again"), Nav->Grid->cellHeight({5.25f, CellY}) < 5.0);
	}
	Map->SetQueryObjectMorph(Lift.nid, 0.f);
	Nav->LogicTick(0.165);
	Check(TEXT("same stationary rider follows the lift down"), *Rider, 800, 102);
	TestEqual(TEXT("vertical carry posts no Grid path"), Nav->Orders, 0);
	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGridAuthoredStandingFloorTest, "CursedLands.Campaign.Navigation.GridAuthoredStandingFloor",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
     EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIGridAuthoredStandingFloorTest::RunTest(const FString& Parameters)
{
    if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated real movement world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };

    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Nav = UEIGridNav::Get(World);
    if (!TestTrue(TEXT("native map and Grid"), Map && Nav)) return false;
    auto Model = std::make_shared<ei::FigModel>();
    ei::FigModel::Part Deck;
    Deck.name = "base_deck";
    Deck.hasFig = true;
    Deck.fig.n = 1;
    Deck.fig.data.resize(80, 0);
    const float Bounds[] = {0, 0, 0, -3, -3, 0, 3, 3, 1, 4.5f};
    FMemory::Memcpy(Deck.fig.data.data() + 40, Bounds, sizeof(Bounds));
    Model->parts.push_back(std::move(Deck));

    ei::MobObject Lower;
    Lower.kind = "OBJECT";
    Lower.templ = "test_deck";
    Lower.nid = 42;
    Lower.position = {8, 16, 0};
    ei::MobObject Upper = Lower;
    Upper.nid = 43;
    Upper.position.z = 0.8f;
    ei::Mob Mob;
    Mob.objects = {Lower, Upper};
    ei::Bytes Header(38, 0);
    const auto Put = [&Header](int At, uint32 Value)
    {
        for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("decoded flat terrain"), bool(Terrain))) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Map->InitializeQueryFixture(std::move(Terrain), Mob, {{"test_deck", Model}});

    Nav->AppliesCache = 1;
    Nav->Grid = MakeUnique<ei::nav::Grid>();
    Nav->bPrepared = true;
    ei::nav::CellSource Ground;
    Ground.quadsX = 32; Ground.quadsY = 32; Ground.vertexWidth = 33; Ground.maxAltitude = 8.0;
    Ground.heights.assign(33 * 33, 0.f); Ground.costOf.fill(2); Ground.ground.assign(32 * 32, 0);
    if (!TestTrue(TEXT("actual movement grid with both authored decks"),
        Nav->Grid->build(Ground, {{Lower, Model}, {Upper, Model}}, 1))) return false;

    const auto CollisionBox = [&](const FVector& Centre, const FVector& Extent, ECollisionChannel Channel) -> AActor*
    {
        auto* Actor = World->SpawnActor<AActor>();
        if (!Actor) return nullptr;
        auto* Box = NewObject<UBoxComponent>(Actor);
        Actor->SetRootComponent(Box);
        Box->SetBoxExtent(Extent);
        Box->SetCollisionObjectType(Channel);
        Box->SetCollisionResponseToAllChannels(ECR_Block);
        Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        Box->RegisterComponent();
        Actor->SetActorLocation(Centre);
        return Actor;
    };
    auto* Clutter = CollisionBox(FVector(800, -825, 45), FVector(200, 75, 5), ECC_WorldStatic);
    auto* Ceiling = CollisionBox(FVector(800, -1600, 175), FVector(250, 250, 5), ECC_WorldDynamic);
    if (!TestTrue(TEXT("actual non-BASE clutter and the upper deck's blocking geometry"), Clutter && Ceiling)) return false;
    FCollisionObjectQueryParams Objects;
    Objects.AddObjectTypesToQuery(ECC_WorldStatic);
    Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
    const auto TraceHits = [&](double Y, AActor* Actor)
    {
        FHitResult Hit;
        return World->LineTraceSingleByObjectType(Hit, FVector(800, Y, 240), FVector(800, Y, -800), Objects)
            && Hit.GetActor() == Actor;
    };
    if (!TestTrue(TEXT("legacy physics trace sees the clutter and close ceiling"),
        TraceHits(-825, Clutter) && TraceHits(-1525, Ceiling))) return false;

    const auto Walk = [&](const TCHAR* Name, double Y, double GroundCm)
    {
        const FTransform Start(FVector(700, Y, GroundCm + 90));
        auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Start, Map, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        auto* AI = World->SpawnActor<AEIUnitAI>();
        if (!TestTrue(TEXT("native pawn and AI for Grid steering"), Unit && AI)) return;
        Unit->AutoPossessAI = EAutoPossessAI::Disabled;
        Unit->FinishSpawning(Start);
        Unit->SetActorTickEnabled(false);
        Unit->SetActorEnableCollision(false);
        Unit->HP = 100;
        Unit->bPlayerUnit = true;
        Unit->bAggressive = false;
        Unit->GetCharacterMovement()->MaxWalkSpeed = 160.f;
        AI->SetActorTickEnabled(false);
        AI->Possess(Unit);
        AI->SetDirectControlled(true);
        Nav->AddUnit(Unit);
        auto* Row = Nav->RowOf(Unit);
        if (!TestTrue(TEXT("actual native Grid row"), Row && Row->Handle >= 0)) return;
        Unit->DirectSteer = FVector2D(1, 0);
        const float Half = Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        double Worst = 0.0;
        for (int Tick = 0; Tick < 16; ++Tick)
        {
            Nav->LogicTick(Tick * ei::play::LogicTick);
            Nav->Draw(*Row, 1.0f);
            Worst = FMath::Max(Worst, FMath::Abs(Unit->LogicLocation().Z - Half - GroundCm));
            Worst = FMath::Max(Worst, FMath::Abs(Unit->GetActorLocation().Z - Half - GroundCm));
        }
        Unit->DirectSteer = FVector2D::ZeroVector;
        TestTrue(FString(Name) + TEXT(" uses real steps"), Row->DirectSteps > 5 && Unit->GetActorLocation().X > 740);
        TestTrue(FString::Printf(TEXT("%s stays at the intended logical and drawn height (worst %.2f cm)"), Name, Worst), Worst <= 0.5);
    };
    FVector Projected;
    TestTrue(TEXT("terrain projection excludes ordinary collision"),
        Nav->NearestWalkable(nullptr, FVector(800, -825, 0), 0.0f, Projected) && FMath::Abs(Projected.Z) <= 0.5);
    TestTrue(TEXT("projection at lower deck retains its specified level"),
        Nav->NearestWalkable(nullptr, FVector(800, -1525, 100), 0.0f, Projected) && FMath::Abs(Projected.Z - 100.0) <= 0.5);
    TestTrue(TEXT("projection at upper deck retains its specified level"),
        Nav->NearestWalkable(nullptr, FVector(800, -1725, 180), 0.0f, Projected) && FMath::Abs(Projected.Z - 180.0) <= 0.5);
    Walk(TEXT("terrain below low static clutter"), -825, 0);
    Walk(TEXT("lower BASE deck below a close stacked deck"), -1525, 100);
    Walk(TEXT("upper BASE deck remains valid when already on it"), -1725, 180);

    return !HasAnyErrors();
}
// AUD-3656874: a widening lever relocates the unit only its switched stamp encloses (4.25 m away: beyond the old radius + 0.5 m).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGrowingLeverRelocationTest, "CursedLands.Campaign.Navigation.GrowingLeverRelocatesWhatItEncloses",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGrowingLeverRelocationTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated native navigation world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Nav = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("actual map and Grid movement subsystem"), Map && Nav)) return false;

	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat decoded fixture terrain"), bool(Terrain))) return false;
	Terrain->maxAltitude = 64.0f;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Map->InitializeQueryFixture(std::move(Terrain), {}, {});

	// The lever's model: a 3 m block, 1 m half width at rest and 6 m switched (nav_tests.cpp NavGrow).
	auto Model = std::make_shared<ei::FigModel>();
	ei::FigModel::Part Body;
	Body.name = "body";
	Body.hasFig = true;
	Body.fig.n = 8;
	Body.fig.data.resize(40 + 8 * 40, 0);
	float Bounds[80] = {};
	for (int Index = 0; Index < 8; ++Index)
	{
		const float Half = (Index & 2) ? 6.f : 1.f;
		Bounds[24 + 3 * Index] = Bounds[25 + 3 * Index] = -Half;
		Bounds[48 + 3 * Index] = Bounds[49 + 3 * Index] = Half;
		Bounds[50 + 3 * Index] = 3.f;
	}
	FMemory::Memcpy(Body.fig.data.data() + 40, Bounds, sizeof(Bounds));
	Body.bone.resize(24, 0);
	Model->parts.push_back(std::move(Body));
	ei::MobObject Lever;
	Lever.kind = "LEVER";
	Lever.templ = "grow_lever";
	Lever.nid = 10;
	Lever.position = {16, 16, 0};

	Nav->AppliesCache = 1;
	Nav->Grid = MakeUnique<ei::nav::Grid>();
	Nav->bPrepared = true;
	ei::nav::CellSource Ground;
	Ground.quadsX = Ground.quadsY = 32;
	Ground.vertexWidth = 33;
	Ground.maxAltitude = 51.1;
	Ground.heights.assign(33 * 33, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(32 * 32, 0);
	if (!TestTrue(TEXT("flat grid with the resting lever"), Nav->Grid->build(Ground, {{Lever, Model}}, 1))) return false;

	// EI metres (x east, y south) to Unreal centimetres: (X * 100, -Y * 100).
	const auto Spawn = [&](double X, double Y) -> AEIUnit*
	{
		const FTransform Transform(FVector(X * 100.0, -Y * 100.0, 500.0));
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Unit)
		{
			Unit->AutoPossessAI = EAutoPossessAI::Disabled;
			Unit->FinishSpawning(Transform);
			Unit->SetActorTickEnabled(false);
			Unit->SetActorEnableCollision(false);
			Unit->HP = 100;
			Unit->SetActorLocation(FVector(X * 100.0, -Y * 100.0, Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
			Nav->AddUnit(Unit);
		}
		return Unit;
	};
	AEIUnit* Inner = Spawn(20.25, 16.25);  // 4.25 m from the lever: outside the resting stamp, inside the switched one
	AEIUnit* Away = Spawn(28.25, 28.25);   // outside both
	if (!TestTrue(TEXT("both units have grid rows"), Inner && Away && Nav->RowOf(Inner) && Nav->RowOf(Away))) return false;
	const FVector InnerFrom = Inner->GetActorLocation(), AwayFrom = Away->GetActorLocation();
	const int32 Displaced = Nav->Displaced;

	Nav->ObjectMorph(Lever.nid, 1.0f);
	TestEqual(TEXT("exactly one unit is relocated (before: none, the stamp sealed it in)"), Nav->Displaced, Displaced + 1);
	const FVector InnerTo = Inner->GetActorLocation();
	const double Dx = InnerTo.X / 100.0 - 16.0, Dy = -InnerTo.Y / 100.0 - 16.0;
	TestTrue(TEXT("the unit moved"), FVector::Dist2D(InnerFrom, InnerTo) > 100.0);
	TestTrue(TEXT("and stands outside the 6 m stamp"), FMath::Max(FMath::Abs(Dx), FMath::Abs(Dy)) >= 5.9);
	TestTrue(TEXT("the far unit stays"), Away->GetActorLocation().Equals(AwayFrom, 1.0));

	// Shrinking back encloses nobody.
	const int32 AfterGrow = Nav->Displaced;
	Nav->ObjectMorph(Lever.nid, 0.0f);
	TestEqual(TEXT("shrinking back relocates nobody"), Nav->Displaced, AfterGrow);
	return !HasAnyErrors();
}

// AUD-d0aea87 (0x4b6760 case 0x8e): SetCP stands the units its object now covers beside it; SetCPFast does not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIObjectSettledTest, "CursedLands.Campaign.Navigation.SetCPStandsTheCoveredUnit",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIObjectSettledTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated native navigation world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Nav = UEIGridNav::Get(World);
	auto* Script = UEIScriptSubsystem::Get(World);
	if (!TestTrue(TEXT("actual map, Grid movement and script subsystems"), Map && Nav && Script)) return false;

	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat decoded fixture terrain"), bool(Terrain))) return false;
	Terrain->maxAltitude = 64.0f;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);

	// A 3 m block, 1.5 m half width, named "body" (nav_tests.cpp NavBox): it blocks like a pillar.
	auto Model = std::make_shared<ei::FigModel>();
	ei::FigModel::Part Body;
	Body.name = "body";
	Body.hasFig = true;
	Body.fig.n = 1;
	Body.fig.data.resize(80, 0);
	float Bounds[10] = {};
	Bounds[3] = Bounds[4] = -1.5f;
	Bounds[5] = 0.0f;
	Bounds[6] = Bounds[7] = 1.5f;
	Bounds[8] = 3.0f;
	FMemory::Memcpy(Body.fig.data.data() + 40, Bounds, sizeof(Bounds));
	Model->parts.push_back(std::move(Body));
	const auto Pillar = [](uint32 Nid, float X, float Y)
	{
		ei::MobObject O;
		O.kind = "OBJECT";
		O.templ = "settle_pillar";
		O.nid = Nid;
		O.position = {X, Y, 0};
		return O;
	};
	const ei::MobObject Moved = Pillar(11, 8, 8), Fast = Pillar(12, 48, 8);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Mob.objects = {Moved, Fast};
	Map->InitializeQueryFixture(std::move(Terrain), Mob, {{"settle_pillar", Model}});

	Nav->AppliesCache = 1;
	Nav->Grid = MakeUnique<ei::nav::Grid>();
	Nav->bPrepared = true;
	ei::nav::CellSource Ground;
	Ground.quadsX = Ground.quadsY = 32;
	Ground.vertexWidth = 33;
	Ground.maxAltitude = 51.1;
	Ground.heights.assign(33 * 33, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(32 * 32, 0);
	if (!TestTrue(TEXT("flat grid with both pillars"), Nav->Grid->build(Ground, {{Moved, Model}, {Fast, Model}}, 1))) return false;
	if (!TestTrue(TEXT("the script starts on the fixture map"), Script->Start(Map, {}, {}))) return false;

	// EI metres (x east, y south) to Unreal centimetres: (X * 100, -Y * 100).
	const auto Spawn = [&](double X, double Y) -> AEIUnit*
	{
		const FTransform Transform(FVector(X * 100.0, -Y * 100.0, 500.0));
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Unit)
		{
			Unit->AutoPossessAI = EAutoPossessAI::Disabled;
			Unit->FinishSpawning(Transform);
			Unit->SetActorTickEnabled(false);
			Unit->SetActorEnableCollision(false);
			Unit->HP = 100;
			Unit->SetActorLocation(FVector(X * 100.0, -Y * 100.0, Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
			Nav->AddUnit(Unit);
		}
		return Unit;
	};
	AEIUnit* ForSetCP = Spawn(16.25, 16.25);
	AEIUnit* ForFast = Spawn(56.25, 16.25);
	if (!TestTrue(TEXT("both units have grid rows"), ForSetCP && ForFast && Nav->RowOf(ForSetCP) && Nav->RowOf(ForFast))) return false;
	const FVector FastFrom = ForFast->GetActorLocation(), SetCPFrom = ForSetCP->GetActorLocation();

	// SetCPFast: the pillar lands on the unit and the unit stays (the original's case 0xad).
	const int32 Before = Nav->Displaced;
	TestTrue(TEXT("SetCPFast dispatches"), Script->RunSnippet(TEXT("SetCPFast(GetObject(12),56.25,16.25,0)"), nullptr, true));
	Script->Tick(0.055f);
	TestEqual(TEXT("SetCPFast displaces nobody"), Nav->Displaced, Before);
	TestTrue(TEXT("and the unit stays under the pillar"), ForFast->GetActorLocation().Equals(FastFrom, 1.0));

	// SetCP: the same move stands the covered unit beside the pillar (case 0x8e).
	TestTrue(TEXT("SetCP dispatches"), Script->RunSnippet(TEXT("SetCP(GetObject(11),16.25,16.25,0)"), nullptr, true));
	Script->Tick(0.055f);
	TestEqual(TEXT("SetCP relocates exactly one unit (before: none)"), Nav->Displaced, Before + 1);
	const FVector To = ForSetCP->GetActorLocation();
	TestTrue(TEXT("the unit moved off the pillar's centre"), FVector::Dist2D(SetCPFrom, To) > 100.0);
	const double Dx = To.X / 100.0 - 16.25, Dy = -To.Y / 100.0 - 16.25;
	TestTrue(TEXT("and stands outside its 3 m block"), FMath::Max(FMath::Abs(Dx), FMath::Abs(Dy)) >= 1.5);
	return !HasAnyErrors();
}

#endif
