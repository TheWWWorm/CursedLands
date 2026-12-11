#if WITH_DEV_AUTOMATION_TESTS
// AUD-3963a30: on the campaign grid a direct-steered unit's step is its gait times the cell's speed (Grid::stepFactor,
// the table speed of the cell's value, which has the water's 880 / 1024 in it), as unit.gd _do_direct_move steps
// speed() (no water) through the grid. UpdateLocomotionSpeed also put the raw water factor into MaxWalkSpeed, which the
// grid's direct step reads, so a step in shallow water was slowed twice (about 0.86 x the cell's factor).
#include "EIGridNav.h"
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGridDirectWaterSpeedTest, "CursedLands.Campaign.Navigation.GridDirectWaterOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGridDirectWaterSpeedTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	constexpr float Level = 0.3f;  // metres of water over flat ground: shallow for a walker
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Nav = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("map and grid"), Map && Nav)) return false;
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat terrain"), bool(Terrain))) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Terrain->maxAltitude = 8.0f;
	Terrain->water.assign(size_t(Terrain->sectorsX) * ei::Terrain::SECTOR * Terrain->sectorsY * ei::Terrain::SECTOR, Level);
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});

	Nav->AppliesCache = 1;
	Nav->Grid = MakeUnique<ei::nav::Grid>();
	Nav->bPrepared = true;
	ei::nav::CellSource Ground;
	Ground.quadsX = 32; Ground.quadsY = 32; Ground.vertexWidth = 33; Ground.maxAltitude = 8.0;
	Ground.heights.assign(33 * 33, 0.f); Ground.costOf.fill(2); Ground.ground.assign(32 * 32, 0);
	Ground.water.assign(32 * 32, Level);
	if (!TestTrue(TEXT("a grid under shallow water"), Nav->Grid->build(Ground, {}, 1))) return false;

	const FTransform Start(FVector(400, -800, 90));
	auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Start, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	auto* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("unit and AI"), Unit && AI)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(Start);
	Unit->SetActorTickEnabled(false);
	Unit->SetActorEnableCollision(false);
	Unit->HP = 100;
	Unit->bPlayerUnit = true;
	Unit->bAggressive = false;
	Unit->WalkSpeed = Unit->RunSpeed = 160.f;  // the gait (Stats not found: RefreshSpeeds leaves it)
	Unit->bRunning = false;
	AI->SetActorTickEnabled(false);
	AI->Possess(Unit);
	AI->SetDirectControlled(true);
	Nav->AddUnit(Unit);
	auto* Row = Nav->RowOf(Unit);
	if (!TestTrue(TEXT("a grid row"), Row && Row->Handle >= 0)) return false;
	const int32 Class = Unit->MoveClass();
	AddInfo(FString::Printf(TEXT("class %d"), Class));
	if (!TestTrue(TEXT("a walker that wades (classes 2-7)"), Class >= 2)) return false;
	if (!TestEqual(TEXT("the map has the unit in shallow water"),
		Map->FeetWaterCellAt(Unit->FeetLocation(), ei::play::classWaterHeight(Class)), int32(ei::play::Shallow))) return false;
	if (!TestEqual(TEXT("no clip scales the steering"), Unit->DirectSteeringScale(), 1.0f)) return false;

	Unit->DirectSteer = FVector2D(1, 0);
	const double Step = 1.6 * ei::nav::TickSeconds;  // m a tick at the gait
	int32 Steps = 0, Slowed = 0;
	double WorstRatio = 1.0;
	for (int Tick = 0; Tick < 24; ++Tick)
	{
		Unit->UpdateLocomotionSpeed(true);  // the gait the direct tick asks for
		const ei::Vec2 From = Nav->Grid->unit(Row->Handle).pos;
		const double Factor = Nav->Grid->stepFactor(From, {float(From.x + Step), From.y}, Class);
		Nav->LogicTick(Tick * ei::play::LogicTick);
		const ei::Vec2 To = Nav->Grid->unit(Row->Handle).pos;
		const double Moved = FMath::Sqrt(FMath::Square(double(To.x) - From.x) + FMath::Square(double(To.y) - From.y));
		if (Moved <= 1e-6) continue;
		++Steps;
		Slowed += Factor < 0.999 ? 1 : 0;
		const double Ratio = Moved / (Step * Factor);
		if (FMath::Abs(Ratio - 1.0) > FMath::Abs(WorstRatio - 1.0)) WorstRatio = Ratio;
	}
	Unit->DirectSteer = FVector2D::ZeroVector;
	AddInfo(FString::Printf(TEXT("%d steps, %d into a new water cell, worst ratio %.4f"), Steps, Slowed, WorstRatio));
	TestTrue(TEXT("the unit steps and crosses water cells"), Steps >= 16 && Slowed >= 2);
	// Before: 0.859 (880 / 1024 once more on every step).
	TestTrue(FString::Printf(TEXT("each step is the gait times the cell's speed (worst %.4f)"), WorstRatio),
		FMath::Abs(WorstRatio - 1.0) < 0.01);
	TestEqual(TEXT("the gait carries no water on the grid"), Unit->GetCharacterMovement()->MaxWalkSpeed, 160.0f);
	return !HasAnyErrors();
}
#endif
