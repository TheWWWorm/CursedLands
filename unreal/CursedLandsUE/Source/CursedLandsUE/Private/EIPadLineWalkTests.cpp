// AUD-1627236: the tactical stick's move order walks the straight line to its goal (unit.gd order.line,
// _step_line_path) and the stick's turned goals keep the side they last took (PadField._side).
#if WITH_DEV_AUTOMATION_TESTS
#include "EICameraPawn.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPathFollowingComponent.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EIFormats_arena_terrain.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPadLineWalkTest, "CursedLands.Campaign.Movement.PadStickLine",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPadLineWalkTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated campaign world"), World)) return false;
	auto* Game = NewObject<UGameInstance>(GEngine);
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.OwningGameInstance = Game;
	Context.SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* PC = World->SpawnActor<AEIPlayerController>();
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Nav = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("campaign controller, map and grid"), Mode && PC && Camera && Map && Nav)) return false;

	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 3);
	Put(12, 3);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestNotNull(TEXT("flat terrain"), Terrain.get())) return false;
	ei::Mob Mob;
	Map->InitializeQueryFixture(std::move(Terrain), Mob, {});
	Mode->Map = Map;

	// A flat 80 m grid (quads of 1 m, EI x = UE X / 100, EI y = -UE Y / 100).
	Nav->AppliesCache = 1;
	Nav->Grid = MakeUnique<ei::nav::Grid>();
	Nav->bPrepared = true;
	ei::nav::CellSource Ground;
	Ground.quadsX = Ground.quadsY = 80;
	Ground.vertexWidth = 81;
	Ground.maxAltitude = 8;
	Ground.heights.assign(81 * 81, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(80 * 80, 0);
	if (!TestTrue(TEXT("flat native campaign grid"), Nav->Grid->build(Ground, {}, 1))) return false;

	const auto Spawn = [&](const FVector& At, bool bPlayer) -> AEIUnit*
	{
		const FTransform Transform(FRotator::ZeroRotator, At);
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, Map, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		auto* AI = World->SpawnActor<AEIUnitAI>();
		if (!Unit || !AI) return nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(Transform);
		Unit->SetActorEnableCollision(false);
		Unit->SetActorTickEnabled(false);
		Unit->HP = 100;
		Unit->bPlayerUnit = bPlayer;
		Unit->bAggressive = false;
		Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
		AI->SetActorTickEnabled(false);
		AI->Possess(Unit);
		Nav->AddUnit(Unit);
		return Unit;
	};
	const FVector Start(3600, -2050, 90);
	auto* Hero = Spawn(Start, true);
	if (!TestNotNull(TEXT("hero"), Hero)) return false;
	auto* AI = CastChecked<AEIUnitAI>(Hero->GetController());
	Mode->Party.Add(Hero);
	PC->Possess(Camera);
	PC->SetViewTarget(Camera);
	PC->SetParty({Hero});
	PC->SelectOnly(Hero);
	auto* Row = Nav->RowOf(Hero);
	if (!TestTrue(TEXT("the hero has a grid row"), Row && Row->Mover)) return false;

	FVector Goal;
	// Which side of the stick's heading a goal lies on (+1 / -1, 0 straight ahead).
	const auto SideOf = [](const FVector& From, const FVector& Direction, const FVector& At)
	{
		const double Cross = Direction.X * (At.Y - From.Y) - Direction.Y * (At.X - From.X);
		return FMath::Abs(Cross) < 1.0 ? 0 : (Cross > 0 ? 1 : -1);
	};

	// 1. The remembered side. A unit stands three metres straight ahead, so the stick's goal turns 25 degrees; with
	// both turns open it takes the side last taken (PadField._walk_goal tries `25 * _side` first).
	const FVector East(1, 0, 0);
	auto* Ahead = Spawn(Start + East * 300.0, false);
	if (!TestNotNull(TEXT("the unit ahead"), Ahead)) return false;
	if (!TestTrue(TEXT("the stick issues a move with the way ahead shut"), AEIPlayerController::IssuePadWalk(Hero, East, Goal))) return false;
	const int32 FirstSide = SideOf(Start, East, Goal);
	TestTrue(TEXT("the goal turns to a side"), FirstSide != 0);
	// Nothing was taken before: the first turn is the default side (+25 degrees), and stays remembered.
	const int32 RememberedFirst = int32(FMath::Sign(AI->PadTurnSide));
	TestEqual(TEXT("the first turn is the default side"), RememberedFirst, 1);
	// Shut that side too: the goal takes the other one, and that side is remembered.
	auto* Beside = Spawn(Goal, false);
	if (!TestNotNull(TEXT("the unit on the first side"), Beside)) return false;
	if (!TestTrue(TEXT("the stick issues a move with the first side shut"), AEIPlayerController::IssuePadWalk(Hero, East, Goal))) return false;
	const int32 SecondSide = SideOf(Start, East, Goal);
	TestEqual(TEXT("the goal turns to the other side"), SecondSide, -FirstSide);
	TestEqual(TEXT("the remembered side changes with it"), int32(FMath::Sign(AI->PadTurnSide)), -RememberedFirst);
	// The first side opens again: the goal stays on the side last taken instead of flipping back.
	Nav->SetAbsent(Beside, true);
	Beside->Destroy();
	if (!TestTrue(TEXT("the stick issues a move with both sides open"), AEIPlayerController::IssuePadWalk(Hero, East, Goal))) return false;
	TestEqual(TEXT("the goal keeps the side last taken (no flip round the obstacle)"), SideOf(Start, East, Goal), SecondSide);
	Nav->SetAbsent(Ahead, true);
	Ahead->Destroy();
	AI->ScriptStop();

	// 2. The line. On open ground at an oblique heading the order is a line order and the grid walks its straight
	// line (no cell spline), a speed's length a tick, to the goal.
	const FVector Oblique = FVector(1, -0.57735, 0).GetSafeNormal();  // 30 degrees off the grid's axes
	if (!TestTrue(TEXT("the stick issues a move on open ground"), AEIPlayerController::IssuePadWalk(Hero, Oblique, Goal))) return false;
	TestEqual(TEXT("the goal is three metres straight ahead"), SideOf(Start, Oblique, Goal), 0);
	TestTrue(TEXT("the goal is three metres away"), FMath::IsNearlyEqual(FVector::Dist2D(Start, Goal), 300.0, 1.0));
	TestTrue(TEXT("the stick's order is a line order"), AI->WalksStickLine(Goal) && Row->Mover->line);
	if (!TestTrue(TEXT("the grid walks the straight line (one point, no spline)"),
		Row->Mover->walkingLine() && Row->Mover->path.size() == 1)) return false;
	const ei::Vec2 From{float(Start.X / 100.0), float(-Start.Y / 100.0)}, To{float(Goal.X / 100.0), float(-Goal.Y / 100.0)};
	const double Dx = double(To.x - From.x), Dy = double(To.y - From.y), Length = FMath::Sqrt(Dx * Dx + Dy * Dy);
	double Worst = 0.0;
	int32 Ticks = 0;
	bool bSteady = true;
	ei::Vec2 Previous = Nav->Grid->unit(Row->Handle).pos;
	for (; Ticks < 60 && Row->bOrder; ++Ticks)
	{
		Nav->LogicTick(Ticks * ei::play::LogicTick);
		Nav->Draw(*Row, 1.0f);
		const ei::Vec2 At = Nav->Grid->unit(Row->Handle).pos;
		Worst = FMath::Max(Worst, FMath::Abs((double(At.x - From.x) * Dy - double(At.y - From.y) * Dx) / Length));
		const double Moved = FMath::Sqrt(FMath::Square(double(At.x - Previous.x)) + FMath::Square(double(At.y - Previous.y)));
		const double Speed = Row->Mover->base * ei::nav::SpeedScale * ei::nav::TickSeconds;
		if (Row->bOrder && Moved > 0.0 && !FMath::IsNearlyEqual(Moved, Speed, 0.001)) bSteady = false;
		Previous = At;
	}
	AddInfo(FString::Printf(TEXT("line walk: %d ticks, %.4f m off the line at most"), Ticks, Worst));
	TestTrue(TEXT("every step lies on the straight line to the goal"), Worst < 0.001);
	TestTrue(TEXT("each step is the unit's speed for a tick"), bSteady);
	const ei::Vec2 End = Nav->Grid->unit(Row->Handle).pos;
	TestTrue(TEXT("the walk arrives at the goal"), !Row->bOrder
		&& FMath::IsNearlyEqual(End.x, To.x, 0.01f) && FMath::IsNearlyEqual(End.y, To.y, 0.01f));

	// 3. Near its goal the walk is re-aimed at once (PadField._direct_move's `near`), on the host's tick for every
	// seat's stick: the hero keeps walking past the first goal without the stick issuing again, and the stick's
	// release still stops the re-aimed walk.
	Hero->SetActorLocation(Start, false, nullptr, ETeleportType::TeleportPhysics);
	if (!TestTrue(TEXT("the stick issues a walk"), AEIPlayerController::IssuePadWalk(Hero, Oblique, Goal))) return false;
	const uint32 FirstSerial = AI->PadWalkSerial;
	TestTrue(TEXT("the walk owns this generation"), FirstSerial != 0 && FirstSerial == AI->MoveOrderSerial());
	const FVector FirstGoal = Goal;
	bool bReaimed = false, bStopped = false;
	bool bLineAfterAim = true;
	for (int32 Tick = 0; Tick < 150; ++Tick)
	{
		Nav->LogicTick((100 + Tick) * ei::play::LogicTick);
		Nav->Draw(*Row, 1.0f);
		if (!Row->bOrder) bStopped = true;
		AI->PadWalkAimedAt = -1.0;  // the test's ticks do not advance the world clock
		AI->PadWalkTick(Hero);
		bReaimed |= AI->MoveOrderSerial() != FirstSerial;
		if (AI->MoveOrderSerial() != FirstSerial && Row->bOrder) bLineAfterAim &= Row->Mover->walkingLine();
	}
	TestTrue(TEXT("the walk is re-aimed near its goal"), bReaimed && AI->StickWalking());
	TestFalse(TEXT("and never stops at the first goal"), bStopped);
	TestTrue(TEXT("the re-aimed walks are line orders too"), bLineAfterAim);
	TestTrue(TEXT("the hero walked past the first goal"),
		FVector::Dist2D(Hero->GetActorLocation(), Start) > FVector::Dist2D(FirstGoal, Start) + 50.0);
	TestTrue(TEXT("the new goal lies ahead on the stick's heading"),
		FVector::DotProduct((AI->PadWalkGoal - Hero->GetActorLocation()).GetSafeNormal2D(), Oblique) > 0.999
		&& FVector::DotProduct(AI->PadWalkGoal - FirstGoal, Oblique) > 100.0);
	AEIPlayerController::StopPadWalk(Hero);
	TestFalse(TEXT("the stick's release stops the re-aimed walk"), AI->OnPlainMove() && Row->bOrder);

	// 4. Another order is not a line: an ordinary move searches and walks the cell spline.
	Hero->SetActorLocation(Start, false, nullptr, ETeleportType::TeleportPhysics);
	AI->OrderMove(Goal, false);
	TestFalse(TEXT("a plain ground order is not a line order"), Row->Mover->line || Row->Mover->walkingLine());
	AI->ScriptStop();

	// GPA-movement-5: an ordered walk is slower uphill and quicker downhill than on level ground, cell by cell
	// (nav_grid.gd step_factor). Before, it went at one speed everywhere but in water. Two ramps of 0.3 m a metre:
	// y 50 to 58 rises from x 10 to 30, y 64 to 72 falls.
	for (int32 Y = 50; Y <= 72; ++Y)
	{
		if (Y > 58 && Y < 64) continue;
		for (int32 X = 0; X <= 80; ++X)
		{
			const float Run = float(FMath::Clamp(Y <= 58 ? X - 10 : 30 - X, 0, 20));
			Ground.heights[size_t(Y) * 81 + X] = 0.3f * Run;
		}
	}
	Nav->Rows.Empty();
	Nav->ByUnit.Empty();
	Nav->ByHandle.Empty();
	Nav->Grid = MakeUnique<ei::nav::Grid>();
	if (!TestTrue(TEXT("the grid with two ramps"), Nav->Grid->build(Ground, {}, 1))) return false;
	int32 Clock = 1000;
	const auto WalkTicks = [&](double Y, const TCHAR* Where) -> int32
	{
		auto* Walker = Spawn(FVector(1425, -Y * 100.0, 90), true);
		auto* WalkerRow = Walker ? Nav->RowOf(Walker) : nullptr;
		if (!TestTrue(FString::Printf(TEXT("%s: a walker"), Where), WalkerRow && WalkerRow->Mover)) return 0;
		CastChecked<AEIUnitAI>(Walker->GetController())->OrderMove(FVector(2425, -Y * 100.0, 90), false);
		int32 Count = 0;
		for (; Count < 900 && WalkerRow->bOrder; ++Count)
		{
			Nav->LogicTick(Clock++ * ei::play::LogicTick);
			Nav->Draw(*WalkerRow, 1.0f);
		}
		TestTrue(FString::Printf(TEXT("%s: the walk arrives"), Where),
			FMath::Abs(Nav->Grid->unit(WalkerRow->Handle).pos.x - 24.25f) < 0.3f);
		return Count;
	};
	const int32 Level = WalkTicks(30.25, TEXT("level")), Up = WalkTicks(54.25, TEXT("uphill")), Down = WalkTicks(68.25, TEXT("downhill"));
	TestTrue(FString::Printf(TEXT("10 m take longer uphill (%d ticks) than level (%d) and less downhill (%d); before: all alike"), Up, Level, Down),
		Up > Level && Level > Down);
	return true;
}
// GAP-6751287: unit.gd _do_direct_move on the grid. The hero steers diagonally into a 3 m cliff from x = 16 m: the wall-side axis is
// refused and the other carries it along the wall (native testDirectGridStep, here through the campaign's grid motor).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDirectWallSlideTest, "CursedLands.Campaign.Movement.DirectStepSlidesAlongAWall",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIDirectWallSlideTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated campaign world"), World)) return false;
	auto* Game = NewObject<UGameInstance>(GEngine);
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.OwningGameInstance = Game;
	Context.SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Nav = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("campaign mode, map and grid"), Mode && Map && Nav)) return false;
	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 3);
	Put(12, 3);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestNotNull(TEXT("flat terrain"), Terrain.get())) return false;
	ei::Mob Mob;
	Map->InitializeQueryFixture(std::move(Terrain), Mob, {});
	Mode->Map = Map;

	// A 32 m square grid with a 3 m cliff from x = 16 m (the native NavStep): 10 height steps a metre.
	Nav->AppliesCache = 1;
	Nav->Grid = MakeUnique<ei::nav::Grid>();
	Nav->bPrepared = true;
	ei::nav::CellSource Ground;
	Ground.quadsX = Ground.quadsY = 32;
	Ground.vertexWidth = 33;
	Ground.maxAltitude = 51.1;
	Ground.heights.assign(33 * 33, 0.0f);
	for (int32 Y = 0; Y <= 32; ++Y)
		for (int32 X = 16; X <= 32; ++X) Ground.heights[size_t(Y) * 33 + size_t(X)] = 3.0f;
	Ground.costOf.fill(2);
	Ground.ground.assign(32 * 32, 0);
	if (!TestTrue(TEXT("the cliff grid"), Nav->Grid->build(Ground, {}, 1))) return false;

	const FVector Start(1375.0, -1025.0, 90.0);  // EI (13.75, 10.25)
	const FTransform Transform(FRotator::ZeroRotator, Start);
	auto* Hero = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, Map, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	auto* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("hero and its mind"), Hero && AI)) return false;
	Hero->AutoPossessAI = EAutoPossessAI::Disabled;
	Hero->FinishSpawning(Transform);
	Hero->SetActorEnableCollision(false);
	Hero->SetActorTickEnabled(false);
	Hero->HP = 100;
	Hero->bPlayerUnit = true;
	Hero->bAggressive = false;
	Hero->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	AI->SetActorTickEnabled(false);
	AI->Possess(Hero);
	Nav->AddUnit(Hero);
	UEIGridNav::FRow* Row = Nav->RowOf(Hero);
	if (!TestTrue(TEXT("the hero has a grid row"), Row && Row->Mover && Row->Handle >= 0)) return false;
	AI->SetDirectControlled(true);
	ON_SCOPE_EXIT { AI->SetDirectControlled(false); };
	if (!TestTrue(TEXT("the hero is steered by the grid"), AI->bDirectControlled)) return false;

	const ei::Vec2 From = Nav->Grid->unit(Row->Handle).pos;
	Hero->DirectSteer = FVector2D(0.70710678, -0.70710678);  // EI (+x, +y): into the cliff and along it
	for (int32 Tick = 0; Tick < 40; ++Tick) Nav->LogicTick(World->GetTimeSeconds());
	const ei::Vec2 To = Nav->Grid->unit(Row->Handle).pos;
	TestTrue(TEXT("the hero stepped on the grid (before: the capsule moved it, not the grid)"), Row->DirectSteps > 0);
	TestTrue(TEXT("it slid along the wall (before: the diagonal was refused whole)"), To.y - From.y > 1.5f);
	TestTrue(TEXT("and never into the cliff"), To.x < 16.0f);
	return !HasAnyErrors();
}

#endif
