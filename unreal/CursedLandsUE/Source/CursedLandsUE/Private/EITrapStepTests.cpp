#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIFormats_traps.h"
#include "EIMapActor.h"
#include "EITraps.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audit AUD-d1fdee3: a unit's AI takes all of a frame's grid steps in its own actor tick, and the trap pass ran
// afterwards, reading every pass at the frame's last position. A unit that crossed a trap's circle between two steps
// of one 165 ms frame was never seen. world.gd runs the trap phase after each world step; each pass now reads where
// the unit stood after its step.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrapFrameStepsTest, "CursedLands.Campaign.Traps.EachStepOfAFrame",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITrapFrameStepsTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEITrapSubsystem* Traps = UEITrapSubsystem::Get(World);
	if (!TestTrue(TEXT("map and traps"), Map && Traps)) return false;
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), {}, {});

	// EI metres to the world (y is mirrored).
	const auto Ue = [](float X, float Y) { return FVector(X * 100.0, -Y * 100.0, 100.0); };
	const auto Spawn = [&](const FVector& At) -> AEIUnit*
	{
		const FTransform T(At);
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return nullptr;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->FinishSpawning(T);
		U->Side = 1;
		U->Body.empty = true;
		U->Stats.MaxHP = U->HP = 10.0f;
		return U;
	};
	AEIUnit* Walker = Spawn(Ue(9.7f, 10.1f));
	AEIUnit* Sitter = Spawn(Ue(20.0f, 20.0f));  // control: stands inside a periodic trap the whole frame
	if (!TestTrue(TEXT("two units"), Walker && Sitter)) return false;

	const auto MakeTrap = [](uint32 Nid, float X, float Y, float R, int32 Interval)
	{
		UEITrapSubsystem::FTrap F;
		F.T.nid = Nid;
		F.T.spell = "ei_test_trap_spell";
		F.T.mask = 1u << 1;
		F.T.areas = {{X, Y, R}};
		F.T.interval = Interval;
		F.T.timer = 0;
		F.T.active = true;
		F.bAwake = true;
		return F;
	};
	// An entry trap with a 0.2 m circle the walker's route passes 0.1 m from, and a ready periodic trap (every 2 ticks).
	Traps->Traps = {MakeTrap(910, 10.0f, 10.0f, 0.2f, 0), MakeTrap(911, 20.0f, 20.0f, 1.0f, 2)};
	int32 EntryCasts = 0, PeriodicCasts = 0;
	Traps->TestFire = [&](UEITrapSubsystem::FTrap& F, const std::vector<int64_t>& Ids)
	{
		(F.T.nid == 910 ? EntryCasts : PeriodicCasts) += int32(Ids.size());
		ei::traps::fired(F.T);
	};
	const auto Step = [&](float X, int64 Tick)
	{
		const FVector At = Ue(X, 10.1f);
		Walker->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
		Walker->SetLogicSpot(At);
		Walker->NoteLogicDrawn(Walker->GetActorLocation());
		Walker->NoteStep(Tick);
	};
	// One 165 ms frame: the walker's AI has taken the frame's three 55 ms steps (0.3 m apart) before the trap pass.
	// Only the middle step is inside the circle; the frame ends outside it.
	Step(9.7f, 100);
	Step(10.0f, 101);
	Step(10.3f, 102);
	TestEqual(TEXT("the trail keeps the middle step"), Walker->LogicAtStep(101).X, double(Ue(10.0f, 10.1f).X));
	Traps->TickAuthority(3.0f * ei::play::LogicTick + 0.001f);
	TestEqual(TEXT("three trap passes ran"), Traps->Ticks, 3);
	TestEqual(TEXT("the crossing between the frame's steps is seen once"), EntryCasts, 1);
	TestEqual(TEXT("the stationary occupant of a ready periodic trap is hit on its two due passes"), PeriodicCasts, 2);

	// A one-tick frame with no new step reads the current position: outside, and the entry is forgotten.
	Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("no cast once the walker is past"), EntryCasts, 1);
	TestTrue(TEXT("the walker left the entry trap's circle"), Traps->Traps[0].T.seen.empty());

	// A unit moved by anything since its last noted step (a script SetCP) reads where it is now.
	Step(9.7f, 103);
	Walker->SetActorLocation(Ue(10.0f, 10.1f), false, nullptr, ETeleportType::TeleportPhysics);
	TestEqual(TEXT("a displacement after the last step wins"), Walker->LogicAtStep(103).X, double(Ue(10.0f, 10.1f).X));

	// AUD-1608db6: a unit exactly on an entry trap's circle was let in, then forgotten as outside, every tick.
	const auto Hold = [&](AEIUnit* U, const FVector& At)
	{
		U->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
		U->SetLogicSpot(At);
		U->NoteLogicDrawn(U->GetActorLocation());
	};
	AEIUnit* Inside = Spawn(Ue(34.0f, 30.0f));
	AEIUnit* Rim = Spawn(Ue(35.0f, 30.0f));
	if (!TestTrue(TEXT("two more units"), Inside && Rim)) return false;
	Hold(Inside, Ue(34.0f, 30.0f));
	Hold(Rim, Ue(35.0f, 30.0f));
	Traps->Traps = {MakeTrap(920, 30.0f, 30.0f, 5.0f, 0)};
	TMap<int64, int32> Hits;
	Traps->TestFire = [&](UEITrapSubsystem::FTrap& F, const std::vector<int64_t>& Ids)
	{
		for (const int64_t Hit : Ids) ++Hits.FindOrAdd(int64(Hit));
		ei::traps::fired(F.T);
	};
	for (int32 I = 0; I < 3; ++I) Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("the unit inside is hit once"), Hits.FindRef(int64(Inside->GetUniqueID())), 1);
	const int32 OnRim = Hits.FindRef(int64(Rim->GetUniqueID()));
	TestTrue(FString::Printf(TEXT("the unit on the circle is not hit every tick (before: 3 times; now %d)"), OnRim), OnRim <= 1);
	Hold(Rim, Ue(37.0f, 30.0f));
	Traps->TickAuthority(ei::play::LogicTick);
	Hold(Rim, Ue(34.0f, 30.0f));
	Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("stepping in hits it once more"), Hits.FindRef(int64(Rim->GetUniqueID())), OnRim + 1);
	Traps->TestFire = nullptr;
	return !HasAnyErrors();
}
#endif
