#if WITH_DEV_AUTOMATION_TESTS
// AUD-ee34f88: every trap tick gathered the world's units into a fresh list, also while every trap in the zone was
// asleep (no player had come near its cell). Only an awake trap looks for targets (MagicTraps.tick: trap_awake), so
// now a pass with every trap asleep gathers nothing; a hero coming near wakes the trap and the passes look again.
#include "EIDaylightSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_traps.h"
#include "EIMapActor.h"
#include "EITraps.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrapsAsleepTest, "CursedLands.Campaign.Traps.SleepingTrapsGatherNoUnits",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITrapsAsleepTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEITrapSubsystem* Traps = UEITrapSubsystem::Get(World);
	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
	if (!TestTrue(TEXT("map, traps and daylight"), Map && Traps && Day)) return false;
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), {}, {});
	Day->Zone.type = "game";  // a campaign zone: traps wait for a player near their cell

	const auto Ue = [](float X, float Y) { return FVector(X * 100.0, -Y * 100.0, 100.0); };
	const auto Spawn = [&](const FVector& At, bool bPlayer) -> AEIUnit*
	{
		const FTransform T(At);
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return nullptr;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = bPlayer;
		U->FinishSpawning(T);
		U->Side = bPlayer ? 0 : 1;
		U->Body.empty = true;
		U->Stats.MaxHP = U->HP = 10.0f;
		return U;
	};
	// A crowd of monsters around the trap, no hero.
	for (int32 I = 0; I < 20; ++I)
	{
		if (!Spawn(Ue(30.0f + float(I % 5), 30.0f + float(I / 5)), false)) return false;
	}
	UEITrapSubsystem::FTrap F;
	F.T.nid = 920;
	F.T.spell = "ei_test_trap_spell";
	F.T.mask = 1u << 1;
	F.T.pos = {30.0f, 30.0f, 0.0f};
	F.T.areas = {{30.0f, 30.0f, 2.0f}};
	F.T.active = true;
	F.bAwake = false;
	Traps->Traps = {F};
	int32 Fired = 0;
	Traps->TestFire = [&](UEITrapSubsystem::FTrap& T, const std::vector<int64_t>& Ids) { Fired += int32(Ids.size()); ei::traps::fired(T.T); };

	for (int32 I = 0; I < 10; ++I) Traps->TickAuthority(ei::play::LogicTick);
	AddInfo(FString::Printf(TEXT("asleep: %d ticks, %d unit lists, %d awake"), Traps->Ticks, Traps->UnitListsBuilt, Traps->AwakeCount()));
	TestEqual(TEXT("ten trap ticks"), Traps->Ticks, 10);
	TestEqual(TEXT("the trap sleeps"), Traps->AwakeCount(), 0);
	TestEqual(TEXT("a sleeping zone gathers no units (before: every tick)"), Traps->UnitListsBuilt, 0);
	TestEqual(TEXT("and fires nothing"), Fired, 0);

	// A player comes near (the wake a hero's sight gives, ObjectActivity): the trap wakes and its passes gather again.
	Traps->WakeAt(Ue(31.0f, 29.0f), 10.0f);
	for (int32 I = 0; I < 3; ++I) Traps->TickAuthority(ei::play::LogicTick);
	AddInfo(FString::Printf(TEXT("woken: %d unit lists, %d awake, %d fired"), Traps->UnitListsBuilt, Traps->AwakeCount(), Fired));
	TestEqual(TEXT("the trap wakes"), Traps->AwakeCount(), 1);
	TestEqual(TEXT("each awake pass gathers the units"), Traps->UnitListsBuilt, 3);
	return !HasAnyErrors();
}
#endif
