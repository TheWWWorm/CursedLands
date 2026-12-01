#if WITH_DEV_AUTOMATION_TESTS
// AUD-b7e8e20: Field of Vision drew its cells just above the raw terrain, so on a deck the overlay lay under the
// floor the target stands on. vision_fog.gd places them over world.ground_at (authored floors included); both seats
// draw through UEISpellSubsystem::DrawVisionCells.
#include "EIFormats_arena_terrain.h"
#include "EIFormats_progression.h"
#include "EIMapActor.h"
#include "EIAudioSubsystem.h"
#include "EIRainSnow.h"
#include "EIUnit.h"
#include "EISpells.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"

namespace
{
// A deck 1 m above flat land, 4 m square around (8, 6); WaterLevel > 0 floods the land to it.
void BuildDeckMap(AEIMapActor& InMap, float WaterLevel = 0.0f)
{
	AEIMapActor* Map = &InMap;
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
	ei::Mob Mob;
	Mob.objects = {Lift};
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	check(Terrain);
	Terrain->maxAltitude = 64.0f;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	if (WaterLevel > 0.0f) Terrain->water.assign(size_t(Terrain->sectorsX * ei::Terrain::SECTOR) * size_t(Terrain->sectorsY * ei::Terrain::SECTOR), WaterLevel);
	Map->InitializeQueryFixture(std::move(Terrain), Mob, {{"test_lift", Model}});
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVisionFogFloorTest, "CursedLands.Campaign.Spells.VisionFogOverFloors",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIVisionFogFloorTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;

	BuildDeckMap(*Map);
	if (!TestTrue(FString::Printf(TEXT("the deck stands 1 m over the land (%.2f, land %.2f)"), Map->StandableHeightAtEI(8, 6), Map->HeightAtEI(8, 6)),
		FMath::IsNearlyEqual(Map->StandableHeightAtEI(8, 6), 1.0f) && FMath::IsNearlyEqual(Map->HeightAtEI(8, 6), 0.0f))) return false;

	AActor* Holder = World->SpawnActor<AActor>();
	UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(Holder);
	const FVector2D Size = Map->SizeEI();
	const auto Draw = [&](float X, float Y, double& MinZ, double& MaxZ)
	{
		ei::progression::VisionParams V;
		V.x = X;
		V.y = Y;
		V.sight = 1.0f;
		V.visionArcDegrees = 360.0f;
		V.height = 1.5f;
		V.gridX = int32(Size.X * 2.0);
		V.gridY = int32(Size.Y * 2.0);
		const FVector Eye(X * 100.0, -Y * 100.0, double(Map->StandableHeightAtEI(X, Y)) * 100.0 + 150.0);
		const int32 Cells = UEISpellSubsystem::DrawVisionCells(*Mesh, V, Eye, *Map);
		MinZ = TNumericLimits<double>::Max();
		MaxZ = TNumericLimits<double>::Lowest();
		if (const FProcMeshSection* Section = Mesh->GetProcMeshSection(0))
		{
			for (const FProcMeshVertex& Vertex : Section->ProcVertexBuffer)
			{
				MinZ = FMath::Min(MinZ, Vertex.Position.Z);
				MaxZ = FMath::Max(MaxZ, Vertex.Position.Z);
			}
		}
		return Cells;
	};
	double MinZ = 0, MaxZ = 0;
	TestTrue(TEXT("cells seen on the deck"), Draw(8.0f, 6.0f, MinZ, MaxZ) > 0);
	TestTrue(FString::Printf(TEXT("the overlay lies over the deck, 108 cm (%.1f..%.1f; before: 8 cm, under it)"), MinZ, MaxZ),
		FMath::IsNearlyEqual(MinZ, 108.0, 1.0) && FMath::IsNearlyEqual(MaxZ, 108.0, 1.0));
	TestTrue(TEXT("cells seen on open land"), Draw(30.0f, 30.0f, MinZ, MaxZ) > 0);
	TestTrue(FString::Printf(TEXT("off the deck it lies over the land, 8 cm (%.1f..%.1f)"), MinZ, MaxZ),
		FMath::IsNearlyEqual(MinZ, 8.0, 1.0) && FMath::IsNearlyEqual(MaxZ, 8.0, 1.0));
	return !HasAnyErrors();
}

// AUD-afe434b: a weather bolt took the terrain under a raised floor as its ground (Weather._strike_at: world.ground_at).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStrikeOverFloorTest, "CursedLands.Campaign.Weather.StrikeOverFloors",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIStrikeOverFloorTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	BuildDeckMap(*Map);
	TestEqual(TEXT("a bolt over the deck strikes its floor, 1 m (before: the land under it, 0 m)"), AEIRainSnow::StrikeGround(*Map, 8.0f, 6.0f), 1.0f);
	TestEqual(TEXT("over open land the terrain"), AEIRainSnow::StrikeGround(*Map, 30.0f, 30.0f), 0.0f);
	// The bolt as Weather._strike_at builds it from that ground: 5 m under it, its top 40 m above.
	const ei::weather::Strike S = ei::weather::strike([] { return 7u; }, [Map](float X, float Y) { return AEIRainSnow::StrikeGround(*Map, X, Y); });
	TestTrue(TEXT("the bolt's foot is the ground less 5 m"), FMath::IsNearlyEqual(S.z, AEIRainSnow::StrikeGround(*Map, S.x, S.y) - 5.0f, 0.001f));
	return !HasAnyErrors();
}

// AUD-0d7f95e: steps on a low authored floor sounded the land under it (the figure's height against 15 cm); as
// unit_sounds.gd, the map's floor-aware ground against its terrain, more than 1 cm apart, is stone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStepsOnFloorTest, "CursedLands.Campaign.Audio.StepsOnFloors",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIStepsOnFloorTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	BuildDeckMap(*Map);
	TestTrue(TEXT("on the deck the steps are stone"), UEIAudioSubsystem::StepsOffTerrain(*Map, 8.0f, 6.0f));
	TestFalse(TEXT("on open land the ground's own"), UEIAudioSubsystem::StepsOffTerrain(*Map, 30.0f, 30.0f));
	return !HasAnyErrors();
}
// AUD-dab6481: a unit on a bridge deck over water walked at the water's speed: the locomotion factor read the water
// over the terrain bed under it. The grid's BASE floor clears its cell's depth (nav_grid.gd, Grid::applyFloor).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDeckOverWaterTest, "CursedLands.Campaign.Movement.DeckOverWaterIsDry",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIDeckOverWaterTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	BuildDeckMap(*Map, 0.3f);
	const FVector OnDeck(800.0, -600.0, 100.0), InWater(3000.0, -3000.0, 0.0), UnderDeck(800.0, -600.0, 0.0);
	TestEqual(TEXT("open water 30 cm deep is shallow"), Map->FeetWaterCellAt(InWater), int32(ei::play::Shallow));
	TestEqual(TEXT("the land under the deck is flooded too"), Map->WaterCellAt(OnDeck), int32(ei::play::Shallow));
	TestEqual(TEXT("on the deck the feet are dry (before: the water under it)"), Map->FeetWaterCellAt(OnDeck), int32(ei::play::Dry));
	TestEqual(TEXT("wading under the deck stays in the water"), Map->FeetWaterCellAt(UnderDeck), int32(ei::play::Shallow));

	// The unit's walking speed: full on the deck, 880/1024 in the water.
	const FTransform Transform(FVector(800.0, -600.0, 200.0));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("a unit"), Unit)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(Transform);
	Unit->SetActorTickEnabled(false);
	Unit->WalkSpeed = 400.0f;
	if (!TestTrue(TEXT("a walking class"), Unit->MoveClass() != 0)) return false;
	const auto SpeedAt = [&](const FVector& Feet)
	{
		Unit->SetActorLocation(Feet + FVector(0.0, 0.0, Unit->GetSimpleCollisionHalfHeight()));
		Unit->UpdateLocomotionSpeed(false);
		return Unit->GetCharacterMovement()->MaxWalkSpeed;
	};
	TestEqual(TEXT("on the deck the full walk"), SpeedAt(OnDeck), 400.0f, 0.01f);
	TestEqual(TEXT("in the water the shallow step"), SpeedAt(InWater), 400.0f * 880.0f / 1024.0f, 0.01f);
	return !HasAnyErrors();
}
#endif
