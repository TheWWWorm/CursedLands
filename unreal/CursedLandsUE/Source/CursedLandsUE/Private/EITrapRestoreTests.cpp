#if WITH_DEV_AUTOMATION_TESTS
#include "EIDaylightSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_traps.h"
#include "EIMapActor.h"
#include "EISaveGame.h"
#include "EITraps.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

struct FEITrapRestoreWorld
{
	UWorld* World = nullptr;
	UEITrapSubsystem* Traps = nullptr;
	AEIMapActor* Map = nullptr;

	bool Make()
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
			.CreateNavigation(false).CreateAISystem(false);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return false;
		Map = World->SpawnActor<AEIMapActor>();
		Traps = UEITrapSubsystem::Get(World);
		if (!Map || !Traps) return false;
		ei::Bytes Header(38, 0);
		const auto Put = [&Header](int At, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
		Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
		Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), {}, {});
		Traps->TestFire = [this](UEITrapSubsystem::FTrap& F, const std::vector<int64_t>& Ids)
		{
			Traps->Casts += int32(Ids.size());
			ei::traps::fired(F.T);
		};
		return true;
	}
	AEIUnit* Unit(const FVector& At, int64 ScriptId, bool bPlayer = false)
	{
		const FTransform T(At);
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return nullptr;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->FinishSpawning(T);
		U->Side = 1;
		U->Body.empty = true;
		U->Stats.MaxHP = U->HP = 10.0f;
		U->ScriptId = ScriptId;
		U->bPlayerUnit = bPlayer;
		return U;
	}
	static UEITrapSubsystem::FTrap Trap(uint32 Nid, int32 Interval, float X, float Y)
	{
		UEITrapSubsystem::FTrap F;
		F.T.nid = Nid;
		F.T.spell = "ei_test_trap_spell";
		F.T.mask = 1u << 1;
		F.T.areas = {{X, Y, 5.0f}};
		F.T.pos = {X, Y};
		F.T.interval = Interval;
		F.T.timer = 0;
		F.bAwake = true;
		return F;
	}
	void Place(AEIUnit* U, const FVector& At)
	{
		U->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
		U->SetLogicSpot(At);
		U->NoteLogicDrawn(At);
	}
};

// Port audit AUD-c224519: an on-entry trap (interval 0) casts once per unit that enters. The original saves the
// units already cast at with the trap (0x52b070, read back by 0x52adc0 / 0x52ae80); Unreal cleared the list on every
// load, so a unit still standing in the trap was cast at again on the first tick after loading.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrapSeenRestoreTest, "CursedLands.Campaign.Traps.EntrySeenSurvivesLoad",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITrapSeenRestoreTest::RunTest(const FString& Parameters)
{
	FEITrapRestoreWorld W;
	if (!TestTrue(TEXT("world, map and traps"), W.Make())) return false;
	ON_SCOPE_EXIT { W.World->DestroyWorld(false); };
	const FVector Inside(1000.0, -1000.0, 100.0), Outside(3000.0, -1000.0, 100.0);
	AEIUnit* Stays = W.Unit(Inside, 501);
	AEIUnit* Leaves = W.Unit(Inside, 502);
	if (!TestTrue(TEXT("two occupants"), Stays && Leaves)) return false;
	W.Place(Stays, Inside);
	W.Place(Leaves, Inside);
	W.Traps->Traps = {FEITrapRestoreWorld::Trap(900, 0, 10.0f, 10.0f)};
	W.Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("both occupants are cast at on entry"), W.Traps->Casts, 2);

	TArray<FEISavedTrap> Saved;
	W.Traps->Save(Saved);
	if (!TestEqual(TEXT("one saved trap"), Saved.Num(), 1)) return false;
	TestTrue(TEXT("the seen list is saved by script id"), Saved[0].Seen == TArray<int64>({501, 502}));

	// A load: the trap is rebuilt from the map with an empty list; the restore brings the list back.
	W.Traps->Traps = {FEITrapRestoreWorld::Trap(900, 0, 10.0f, 10.0f)};
	TestEqual(TEXT("the trap row is restored"), W.Traps->Restore(Saved), 1);
	W.Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("no second cast at the occupants still inside"), W.Traps->Casts, 2);

	// One leaves and comes back: a new entry, cast at once.
	W.Place(Leaves, Outside);
	W.Traps->TickAuthority(ei::play::LogicTick);
	W.Place(Leaves, Inside);
	W.Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("a returning occupant is a new entry"), W.Traps->Casts, 3);

	// An older save without the list: the occupants count as new, as before.
	TArray<FEISavedTrap> Old = Saved;
	Old[0].Seen.Reset();
	W.Traps->Traps = {FEITrapRestoreWorld::Trap(900, 0, 10.0f, 10.0f)};
	W.Traps->Restore(Old);
	W.Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("an older save casts at the occupants again"), W.Traps->Casts, 5);
	// AUD-0733951: an older Godot row (active and cooldown, no mask) keeps the mask the map gave the trap; a newer row's
	// own mask, zero and all bits alike, is restored (before: -1, every living faction in range).
	{
		FEISavedTrap Row;
		Row.Nid = 900; Row.bActive = true; Row.Timer = 0; Row.Mask = -1; Row.bHasMask = false;
		W.Traps->Traps = {FEITrapRestoreWorld::Trap(900, 0, 10.0f, 10.0f)};
		TestEqual(TEXT("the older row is restored"), W.Traps->Restore(TArray<FEISavedTrap>({Row})), 1);
		TestEqual(TEXT("it keeps the map's mask"), W.Traps->Traps[0].T.mask, uint32(1u << 1));
		Row.bHasMask = true; Row.Mask = 0;
		W.Traps->Traps = {FEITrapRestoreWorld::Trap(900, 0, 10.0f, 10.0f)};
		W.Traps->Restore(TArray<FEISavedTrap>({Row}));
		TestEqual(TEXT("a newer row's explicit zero mask is kept"), W.Traps->Traps[0].T.mask, uint32(0));
		Row.Mask = -1;
		W.Traps->Traps = {FEITrapRestoreWorld::Trap(900, 0, 10.0f, 10.0f)};
		W.Traps->Restore(TArray<FEISavedTrap>({Row}));
		TestEqual(TEXT("and an all-bits mask"), W.Traps->Traps[0].T.mask, 0xffffffffu);
	}
	return !HasAnyErrors();
}

// Port audit AUD-a7d34b6: a loaded zone arms the traps it has when it starts (object_activity.gd _arm). Unreal kept
// its restored flag for the rest of the zone, so a trap AddMob brought in later woke at once instead of waiting for
// a player to come near its cell.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrapLaterAfterLoadTest, "CursedLands.Campaign.Traps.LaterTrapWaitsAfterLoad",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITrapLaterAfterLoadTest::RunTest(const FString& Parameters)
{
	FEITrapRestoreWorld W;
	if (!TestTrue(TEXT("world, map and traps"), W.Make())) return false;
	ON_SCOPE_EXIT { W.World->DestroyWorld(false); };
	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(W.World);
	if (!TestNotNull(TEXT("daylight"), Day)) return false;
	Day->Zone.type = "game";
	AEIUnit* Hero = W.Unit(FVector(1000.0, -1000.0, 100.0), (int64(1) << 32) + 1, true);
	if (!TestNotNull(TEXT("hero"), Hero)) return false;
	W.Place(Hero, FVector(1000.0, -1000.0, 100.0));

	UEITrapSubsystem::FTrap Far = FEITrapRestoreWorld::Trap(900, 15, 200.0f, 200.0f);
	Far.bAwake = false;
	W.Traps->Traps = {Far};
	W.Traps->Restore({});
	W.Traps->WakePass();
	TestTrue(TEXT("a trap present at the load is armed"), W.Traps->Traps[0].bAwake);

	UEITrapSubsystem::FTrap Later = FEITrapRestoreWorld::Trap(901, 15, 210.0f, 200.0f);
	Later.bAwake = false;
	W.Traps->Traps.push_back(Later);
	W.Traps->WakePass();
	TestFalse(TEXT("a later far trap waits for a player near its cell"), W.Traps->Traps[1].bAwake);
	W.Place(Hero, FVector(21000.0, -20000.0, 100.0));
	W.Traps->WakePass();
	TestTrue(TEXT("it wakes when a player comes near"), W.Traps->Traps[1].bAwake);
	return !HasAnyErrors();
}
// Port audit AUD-fe51fd4: Unreal left every script-hidden unit out of the trap's target list. The original's HideObject
// (0xc2) only sets a flag, and its trap query (0x5c0bd0, 0x52a920) does not read it, as Godot's world query does not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrapHiddenTargetTest, "CursedLands.Campaign.Traps.HiddenUnitIsATarget",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITrapHiddenTargetTest::RunTest(const FString& Parameters)
{
	FEITrapRestoreWorld W;
	if (!TestTrue(TEXT("world, map and traps"), W.Make())) return false;
	ON_SCOPE_EXIT { W.World->DestroyWorld(false); };
	const FVector Inside(1000.0, -1000.0, 100.0);
	AEIUnit* Hidden = W.Unit(Inside, 601);
	if (!TestNotNull(TEXT("unit"), Hidden)) return false;
	W.Place(Hidden, Inside);
	Hidden->bScriptHidden = true;
	W.Traps->Traps = {FEITrapRestoreWorld::Trap(900, 15, 10.0f, 10.0f)};
	W.Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("a hidden living unit in the trap is cast at"), W.Traps->Casts, 1);
	TestEqual(TEXT("the trap's cooldown started"), W.Traps->Traps[0].T.timer, 15);
	return !HasAnyErrors();
}
#endif
