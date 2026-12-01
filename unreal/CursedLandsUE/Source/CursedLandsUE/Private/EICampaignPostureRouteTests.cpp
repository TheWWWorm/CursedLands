#if WITH_DEV_AUTOMATION_TESTS
#include "EIGridNav.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationData.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignPostureRouteTest, "CursedLands.Campaign.Posture.ReplanActiveRoute",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
	 EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEICampaignPostureRouteTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated route world"), World)) return false;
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
	Ground.quadsY = 16;
	Ground.vertexWidth = 33;
	Ground.maxAltitude = 51.1;
	Ground.heights.assign(33 * 17, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(32 * 16, 0);
	auto Model = std::make_shared<ei::FigModel>();
	ei::FigModel::Part Part;
	Part.name = "body";
	Part.hasFig = true;
	Part.fig.n = 1;
	Part.fig.data.resize(80);
	const float Bounds[] = {0, 0, 0, -2, -3, .85f, 2, 3, 3, 0};
	FMemory::Memcpy(Part.fig.data.data() + 40, Bounds, sizeof(Bounds));
	Model->parts.push_back(std::move(Part));
	ei::MobObject Ceiling;
	Ceiling.kind = "OBJECT";
	Ceiling.templ = "nav_test";
	Ceiling.nid = 59;
	Ceiling.position = {16, 8, 0};
	if (!TestTrue(TEXT("flat grid has a low ceiling and open sides"), Nav->Grid->build(Ground, {{Ceiling, Model}}, 1))) return false;

	const FVector Start(500, -800, 90);
	const FVector Goal(2700, -800, 0);
	const FTransform Transform(FRotator::ZeroRotator, Start);
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("native pawn and controller"), Unit && AI)) return false;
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
	const auto RouteWidth = [&]
	{
		double Offset = 0.0;
		const auto Path = AI->GetPathFollowingComponent()->GetPath();
		if (Path.IsValid())
			for (const FNavPathPoint& Point : Path->GetPathPoints())
				Offset = FMath::Max(Offset, FMath::Abs(Point.Location.Y - Goal.Y));
		return Offset;
	};
	const auto Check = [&](int32 From, int32 To, bool bInitialDetour)
	{
		AI->ScriptStop();
		Unit->SetStance(From);
		Nav->AddUnit(Unit);
		if (auto* Row = Nav->RowOf(Unit)) Nav->UnitTick(*Row, World->GetTimeSeconds());
		AI->OrderMove(Goal, false);
		const FAIRequestID Request = AI->OrdinaryMoveRequest();
		if (!TestTrue(TEXT("actual ordered route entered path following"), Request.IsValid())) return;
		if (!TestEqual(TEXT("initial route has the expected clearance shape"), RouteWidth() > 200.0, bInitialDetour)) return;
		Unit->HoldActionAtLeast(0.5f);
		const int32 Before = Nav->Routes;
		TestTrue(TEXT("current cell accepts the requested posture"), Unit->SetStance(To));
		static_cast<AActor&>(*AI).Tick(0);
		TestEqual(TEXT("old route has not been searched again during the action"), Nav->Routes, Before);
		Unit->HoldActionAtMost(0);
		static_cast<AActor&>(*AI).Tick(0);
		TestEqual(TEXT("unlock replans once for the new movement class"), Nav->Routes, Before + 1);
		TestEqual(TEXT("resumed route uses the new clearance shape"), RouteWidth() > 200.0, !bInitialDetour);
		TestEqual(TEXT("same gameplay request and goal survive route refresh"), AI->OrdinaryMoveRequest().GetID(), Request.GetID());
		TestTrue(TEXT("same destination is still ordered"), AI->IsOrdered() && AI->ScriptMoveGoal() == Goal);
	};
	Check(ei::play::StanceCrawl, ei::play::StanceStand, false);
	Check(ei::play::StanceStand, ei::play::StanceCrawl, true);
	Unit->HoldActionAtLeast(0.5f);
	const int32 BeforeStop = Nav->Routes;
	Unit->SetStance(ei::play::StanceStand);
	AI->ScriptStop();
	Unit->HoldActionAtMost(0);
	static_cast<AActor&>(*AI).Tick(0);
	TestEqual(TEXT("cancelled movement never receives a stale posture replan"), Nav->Routes, BeforeStop);
	return true;
}

// AUD-8440791: set_gait says "change position" only when the unit's own cell admits the new posture; a change that
// only an open neighbour admits (a unit left standing on a closed cell) is made silently, and a refused one says
// "can't change position". Before, the port said "change position" for the neighbour-only change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignGaitNeighbourAckTest, "CursedLands.Campaign.Posture.GaitNeighbourAck",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
	 EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEICampaignGaitNeighbourAckTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated gait world"), World)) return false;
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
	Ground.quadsY = 16;
	Ground.vertexWidth = 33;
	Ground.maxAltitude = 51.1;
	Ground.heights.assign(33 * 17, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(32 * 16, 0);
	// A ceiling too low to kneel under (0.5 m to 3 m) over x 14..18, y 5..11.
	auto Model = std::make_shared<ei::FigModel>();
	ei::FigModel::Part Part;
	Part.name = "body";
	Part.hasFig = true;
	Part.fig.n = 1;
	Part.fig.data.resize(80);
	const float Bounds[] = {0, 0, 0, -2, -3, .5f, 2, 3, 3, 0};
	FMemory::Memcpy(Part.fig.data.data() + 40, Bounds, sizeof(Bounds));
	Model->parts.push_back(std::move(Part));
	ei::MobObject Ceiling;
	Ceiling.kind = "OBJECT";
	Ceiling.templ = "nav_test";
	Ceiling.nid = 59;
	Ceiling.position = {16, 8, 0};
	if (!TestTrue(TEXT("flat grid with a low ceiling"), Nav->Grid->build(Ground, {{Ceiling, Model}}, 1))) return false;

	const FTransform Transform(FRotator::ZeroRotator, FVector(500, -800, 90));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("native pawn"), Unit)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(Transform);
	Unit->SetActorEnableCollision(false);
	Unit->SetActorTickEnabled(false);
	Unit->HP = 100;
	Unit->bPlayerUnit = true;
	Nav->AddUnit(Unit);
	Unit->SetStance(ei::play::StanceStand, false, false);
	const int32 Stand = Unit->MoveClass();
	Unit->SetStance(ei::play::StanceKneel, false, false);
	const int32 Kneel = Unit->MoveClass();
	Unit->SetStance(ei::play::StanceCrawl, false, false);
	const int32 Crawl = Unit->MoveClass();
	Unit->SetStance(ei::play::StanceStand, false, false);
	if (!TestTrue(TEXT("the postures move with different classes"), Stand != Kneel || Kneel != Crawl)) return false;

	// Find, along y = 8, a cell closed to standing and kneeling whose neighbour admits kneeling (the ceiling's edge),
	// one closed to kneeling everywhere around, and one open to everything (outside).
	const auto Open = [&](double X, int32 Class) { return Nav->Grid->cellOpen({float(X), 8.0f}, Class); };
	const auto Around = [&](double X, int32 Class) { return Nav->Grid->cellOrNeighbourOpen({float(X), 8.0f}, Class); };
	double Edge = -1, Deep = -1;
	for (double X = 10.0; X < 16.0; X += 0.05)
	{
		if (!Open(X, Stand) && !Open(X, Kneel))
		{
			if (Edge < 0 && Around(X, Kneel)) Edge = X;
			if (Deep < 0 && !Around(X, Kneel)) Deep = X;
		}
	}
	FString Profile = FString::Printf(TEXT("classes %d/%d/%d:"), Stand, Kneel, Crawl);
	for (double X = 12.0; X < 17.0; X += 0.25)
	{
		Profile += FString::Printf(TEXT(" %.2f=%d%d%d%d"), X, Open(X, Stand), Open(X, Kneel), Open(X, Crawl), Around(X, Kneel));
	}
	if (!TestTrue(FString::Printf(TEXT("an edge cell (%.2f) and a deep cell (%.2f) under the ceiling (%s)"), Edge, Deep, *Profile), Edge > 0 && Deep > 0)) return false;
	const auto Place = [&](double X, int32 Stance)
	{
		Unit->SetStance(Stance, false, false);
		Unit->SetActorLocation(FVector(X * 100.0, -800, Unit->GetActorLocation().Z));
		Unit->GaitAcks = Unit->PostureAcksRefused = 0;
	};

	Place(5.0, ei::play::StanceStand);
	TestTrue(TEXT("in the open the unit kneels"), Unit->SetGait(1) && Unit->Stance == ei::play::StanceKneel);
	TestEqual(TEXT("and says change position"), Unit->GaitAcks, 1);

	Place(Edge, ei::play::StanceStand);
	TestTrue(TEXT("on the ceiling's edge a neighbour admits kneeling"), Unit->SetGait(1) && Unit->Stance == ei::play::StanceKneel);
	TestEqual(TEXT("the neighbour-only change is silent (before: change position)"), Unit->GaitAcks, 0);
	TestEqual(TEXT("and is not refused"), Unit->PostureAcksRefused, 0);

	Place(Deep, ei::play::StanceStand);
	TestFalse(TEXT("deep under the ceiling kneeling is refused"), Unit->SetGait(1));
	TestEqual(TEXT("the refusal says can't change position"), Unit->PostureAcksRefused, 1);
	TestEqual(TEXT("and not change position"), Unit->GaitAcks, 0);
	return !HasAnyErrors();
}
#endif
