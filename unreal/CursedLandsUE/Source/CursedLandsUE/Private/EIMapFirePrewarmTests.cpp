#if WITH_DEV_AUTOMATION_TESTS
// GitHub #327 (item 2): a campfire looked put out after a save loaded while paused. The map's lasting fires (a
// TORCH's 0x2001 and the PARTICL records) were made on every load with no particles: none came before the first
// running tick, so a paused load showed a dead fire, and unpausing grew it again from nothing. They are now made
// prewarmed (the original remakes a loaded effect with 30 prewarm updates) and drawn at once while paused, as the
// zone exit's stars are (GitHub #320).
#include "EIFormats.h"
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIWorldPresentation.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMapFirePrewarmTest, "CursedLands.Campaign.Particles.MapFiresLitOnPausedLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMapFirePrewarmTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };

	// A flat zone 6 m up, paused as a save loaded in a pause is.
	constexpr float Ground = 6.0f;
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map"), Map)) return false;
	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[Offset + I] = uint8(Value >> (I * 8)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("terrain"), Terrain != nullptr)) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), Ground);
	Map->InitializeQueryFixture(std::move(Terrain), {}, {});
	auto* Pauser = World->SpawnActor<APlayerState>();
	if (!TestNotNull(TEXT("a pauser"), Pauser)) return false;
	World->GetWorldSettings()->SetPauserPlayerState(Pauser);
	if (!TestTrue(TEXT("the world is paused"), World->IsPaused())) return false;

	// A player looking at the fires (the drawing reads the first player's camera; an isolated world starts none).
	APlayerController* PC = World->SpawnActor<APlayerController>();
	if (PC && !PC->PlayerCameraManager)
	{
		PC->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
		if (PC->PlayerCameraManager) PC->PlayerCameraManager->InitializeFor(PC);
	}
	if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);
	if (!TestTrue(TEXT("a player and its camera"), PC && PC->PlayerCameraManager && World->GetFirstPlayerController() == PC)) return false;
	FMinimalViewInfo POV;
	POV.FOV = 60.0f;
	POV.Location = FVector(0.0, -2000.0, 900.0);  // EI (0, 20) 9 m up, looking along +X at both fires
	PC->PlayerCameraManager->SetCameraCachePOV(POV);

	AEIParticles* Fx = World->SpawnActor<AEIParticles>();
	if (!TestNotNull(TEXT("particles"), Fx)) return false;
	// A campfire (a burning TORCH object) and a base's statue flame (a PARTICL record).
	ei::Mob Mob;
	ei::MobObject Campfire;
	Campfire.kind = "TORCH";
	Campfire.nid = 4321;
	Campfire.torchStrength = 1.0f;
	Campfire.position = {20.0f, 20.0f, 0.0f};
	Campfire.torchOffset = {0.0f, 0.0f, 0.3f};
	Mob.objects.push_back(Campfire);
	ei::MobParticle Flame;
	Flame.type = 0x2001;
	Flame.size = 0.8f;
	Flame.position = {30.0f, 20.0f, Ground + 1.0f};
	Mob.particles.push_back(Flame);
	Fx->DrawnParticles = 0;
	EIWorldPresentation::SpawnTorchFires(*Fx, *Map, Mob);

	if (!TestEqual(TEXT("both fires are made"), Fx->FireEffects(nullptr, nullptr), 2)) return false;
	int32 Near[2] = {0, 0};
	Fx->ForEachOrderMarkParticle(0x2001, [&](const ei::Vec3& P) { ++Near[P.x < 25.0f ? 0 : 1]; });
	AddInfo(FString::Printf(TEXT("campfire %d particles, statue flame %d, drawn %d while paused"), Near[0], Near[1], Fx->DrawnParticles));
	// Before: 0 and 0 (and nothing drawn) until the game ran.
	TestTrue(TEXT("the campfire burns at once"), Near[0] > 0);
	TestTrue(TEXT("the map's lasting flame burns at once"), Near[1] > 0);
	TestTrue(TEXT("and both are drawn while paused"), Fx->DrawnParticles > 0);
	return !HasAnyErrors();
}
#endif
