#if WITH_DEV_AUTOMATION_TESTS
// GitHub #320 (item 3): after a save loaded while paused, a zone exit's floating stars were missing, and unpausing
// played their appearance as on a first visit. The exit's effect (0x2038) is made on every load and prewarmed 20
// ticks; the prewarm ran with no ground bound, so every star stood at height 0, under the zone's terrain, until a
// running tick spawned new ones at the ground. The prewarm now reads the zone's ground.
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIExitStarsGroundTest, "CursedLands.Campaign.Travel.ExitStarsOnTheGround",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIExitStarsGroundTest::RunTest(const FString& Parameters)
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

	// A zone whose ground stands 6 m up.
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
	const ei::Vec3 Exit{20.0f, 20.0f, Ground};
	if (!TestTrue(FString::Printf(TEXT("the fixture's ground is raised (%.2f m)"), Map->HeightAtEI(Exit.x, Exit.y)),
		FMath::IsNearlyEqual(Map->HeightAtEI(Exit.x, Exit.y), Ground, 0.01f))) return false;

	AEIParticles* Fx = World->SpawnActor<AEIParticles>();
	if (!TestNotNull(TEXT("particles"), Fx)) return false;
	const int32 Id = Fx->SpawnZoneExit(Exit, 2.0f, 2.0f, 0);
	if (!TestTrue(TEXT("the exit's stars"), Id > 0 && Fx->EffectParticles(Id) > 0)) return false;
	int32 Stars = 0, Under = 0;
	float Lowest = 1e9f, Highest = -1e9f;
	Fx->ForEachOrderMarkParticle(0x2038, [&](const ei::Vec3& P)
	{
		++Stars;
		Under += P.z < Ground ? 1 : 0;
		Lowest = FMath::Min(Lowest, P.z);
		Highest = FMath::Max(Highest, P.z);
	});
	AddInfo(FString::Printf(TEXT("%d prewarmed stars between %.2f and %.2f m over a ground of %.1f m"), Stars, Lowest, Highest, Ground));
	// Before: every star at about 0.1 m, under the 6 m ground.
	TestTrue(TEXT("the prewarmed stars stand"), Stars > 0);
	TestEqual(TEXT("no prewarmed star is under the ground"), Under, 0);
	return !HasAnyErrors();
}
#endif
