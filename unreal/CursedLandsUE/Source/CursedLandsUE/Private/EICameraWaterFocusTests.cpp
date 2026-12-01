#if WITH_DEV_AUTOMATION_TESTS
// AUD-96bacfd: the modern camera's focus height read the raw heightfield, so over a flooded low area it aimed at the
// bottom under the water. camera_rig.gd _camera_ground takes the higher of the ground and the water's surface for the
// look-at height as well as the clearance; the focus now does the same (the clearance already did).
#include "EICameraPawn.h"
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraWaterFocusTest, "CursedLands.Campaign.Camera.WaterFocus",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraWaterFocusTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	if (!TestTrue(TEXT("map and camera"), Map && Camera)) return false;
	Camera->SetMap(Map);

	// Flat ground at 0 m, 64 x 64 cells; a pool 1.5 m deep over cells x 20..39.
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
	Terrain->water.assign(4096, -INFINITY);
	for (int32 Y = 0; Y < 64; ++Y)
		for (int32 X = 20; X < 40; ++X) Terrain->water[size_t(Y) * 64 + X] = 1.5f;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob{}, {});
	if (!TestEqual(TEXT("the pool's surface"), Map->WaterLevelAtEI(30.5f, 30.5f), 1.5f, 0.01f)) return false;

	// EI (30.5, 30.5) is Unreal (3050, -3050).
	TestEqual(TEXT("over the pool the focus is the water line (before: its bottom)"), Camera->WalkGround(3050.0f, -3050.0f, 0.0f), 150.0f, 1.0f);
	TestEqual(TEXT("following a hero at the bottom: still the water line"), Camera->WalkGround(3050.0f, -3050.0f, -200.0f), 150.0f, 1.0f);
	TestEqual(TEXT("dry ground beside it: the ground"), Camera->WalkGround(1050.0f, -3050.0f, 0.0f), 0.0f, 1.0f);
	return !HasAnyErrors();
}
#endif
