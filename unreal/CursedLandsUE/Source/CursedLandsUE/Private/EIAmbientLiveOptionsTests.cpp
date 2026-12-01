#if WITH_DEV_AUTOMATION_TESTS
// AUD-109d77f: the ambient layer read gfx_ambient_wildlife and gfx_ambient_particles once at zone setup, and the
// graphics refresh had no owner for it, so a change applied only from the next zone (off kept drawing and simulating,
// on stayed disabled or without its particle mesh). ambient_life.gd refresh clears the layer and resumes for the rows
// now in effect; AEIAmbientLife::RefreshGraphics does the same, called from EIGraphicsSettings::RefreshWorld.
#include "EIAmbientLife.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIGraphicsSettings.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAmbientLiveOptionsTest, "CursedLands.Options.Graphics.AmbientRowsApplyLive",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIAmbientLiveOptionsTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const int32 OldWildlife = EIOptions::Get("gfx_ambient_wildlife"), OldParticles = EIOptions::Get("gfx_ambient_particles");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("gfx_ambient_wildlife", OldWildlife);
		EIOptions::Set("gfx_ambient_particles", OldParticles);
	};
	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
	if (!TestNotNull(TEXT("daylight subsystem"), Day)) return false;
	Day->Zone.allod = "gipat";  // a region with both layers

	// Flat 64 x 64 m ground.
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("fixture terrain"), bool(Terrain))) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	AEIAmbientLife* Life = World->SpawnActor<AEIAmbientLife>();
	if (!TestTrue(TEXT("map and ambient layer"), Map && Life)) return false;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob{}, {});

	// Both rows off at zone entry: nothing runs.
	EIOptions::Set("gfx_ambient_wildlife", 0);
	EIOptions::Set("gfx_ambient_particles", 0);
	Life->Setup(Map, TEXT("zone1"));
	TestEqual(TEXT("the zone's ambient region"), Life->Context, FString(TEXT("outdoor")));
	TestFalse(TEXT("both off: no simulation"), Life->IsActorTickEnabled());
	TestNull(TEXT("both off: no particle mesh"), Life->Component.Get());

	// Regional particles on in the live zone. Before: still disabled and without its mesh until the next zone.
	EIOptions::Set("gfx_ambient_particles", 1);
	Life->RefreshGraphics();
	TestTrue(TEXT("particles on: simulating"), Life->IsActorTickEnabled());
	TestTrue(TEXT("particles on: the layer"), Life->bParticles);
	TestNotNull(TEXT("particles on: the particle mesh"), Life->Component.Get());
	TestFalse(TEXT("wildlife still off"), Life->bWildlife);
	UProceduralMeshComponent* FirstMesh = Life->Component.Get();

	// Wildlife on as well: the layer starts over with both (ambient_life.gd clear on any change).
	EIOptions::Set("gfx_ambient_wildlife", 1);
	Life->RefreshGraphics();
	TestTrue(TEXT("wildlife on"), Life->bWildlife);
	TestTrue(TEXT("particles kept"), Life->bParticles && Life->Component.Get() != nullptr);
	TestTrue(TEXT("the old mesh went"), FirstMesh && FirstMesh->IsBeingDestroyed());

	// Nothing changed: no rebuild.
	UProceduralMeshComponent* Mesh = Life->Component.Get();
	Life->RefreshGraphics();
	TestTrue(TEXT("an unchanged refresh keeps the layer"), Life->Component.Get() == Mesh);

	// Particles off, wildlife on: still simulating, no particle mesh. Before: the particles kept drawing.
	EIOptions::Set("gfx_ambient_particles", 0);
	Life->RefreshGraphics();
	TestTrue(TEXT("wildlife only: simulating"), Life->IsActorTickEnabled());
	TestNull(TEXT("wildlife only: no particle mesh"), Life->Component.Get());
	TestEqual(TEXT("wildlife only: no particles"), Life->Particles, 0);

	// Both off again: nothing runs and no animal is left.
	EIOptions::Set("gfx_ambient_wildlife", 0);
	Life->RefreshGraphics();
	TestFalse(TEXT("both off again: no simulation"), Life->IsActorTickEnabled());
	TestEqual(TEXT("both off again: no animals"), Life->Critters(), 0);
	return !HasAnyErrors();
}
#endif
