#if WITH_DEV_AUTOMATION_TESTS
#include "EIDaylightSubsystem.h"
#include "EIFormats_activity.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_spells.h"
#include "EIObjectActivity.h"
#include "EIPlayGameMode.h"
#include "EISpells.h"
#include "EITraps.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITimedSpellActivityTest, "CursedLands.Campaign.Combat.TimedSpellActivity",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITimedSpellActivityTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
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
	auto* Day = UEIDaylightSubsystem::Get(World);
	auto* Activity = UEIObjectActivity::Get(World);
	auto* Spells = UEISpellSubsystem::Get(World);
	auto* Traps = UEITrapSubsystem::Get(World);
	if (!TestTrue(TEXT("native daylight, object activity, spells and traps"), Day && Activity && Spells && Traps))
		return false;
	// The fixture needs the active-field policy, with no renderer or archive startup.
	Day->Zone.type = "game";
	Day->bStarted = true;

	const auto Spot = [](float X) { return FVector(X * 100.0, -4800.0, 90.0); };
	const auto Spawn = [&](float X, bool bParty)
	{
		const FTransform Transform(FRotator::ZeroRotator, Spot(X));
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) return Unit;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(Transform);
		Unit->bPlayerUnit = bParty;
		Unit->SetActorEnableCollision(false);
		return Unit;
	};

	auto* FireInner = Spawn(52, false);
	auto* FireMargin = Spawn(88, false);
	auto* FireOutside = Spawn(104, false);
	auto* ClairInner = Spawn(372, false);
	auto* ClairMargin = Spawn(408, false);
	auto* ClairOutside = Spawn(424, false);
	auto* Late = Spawn(240, false);
	auto* AfterExpiry = Spawn(272, false);
	auto* Caster = Spawn(800, true);
	auto* Watch = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("dormant-zone actors and real suspicion recipient"), FireInner && FireMargin
		&& FireOutside && ClairInner && ClairMargin && ClairOutside && Late && AfterExpiry && Caster && Watch))
		return false;
	Watch->Possess(FireInner);
	if (!TestTrue(TEXT("real campaign active set starts with eight frozen NPCs and a distant caster"),
		Activity->ArmForAbsence() && Activity->FrozenUnits() == 8 && !Activity->IsFrozen(Caster)))
		return false;

	// ACC-53f4846 (58d3d0): 16 m sectors, radius x 0.03125 in sectors. A difference of two sectors needs
	// a radius strictly greater than 32 m. Radius 30 + 5 includes the margin while 30 alone does not.
	constexpr float Radius = 30.0f;
	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index)
			Header[Offset + Index] = uint8(Value >> (Index * 8));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	const auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestNotNull(TEXT("terrain sample for trap registration"), Terrain.get())) return false;
	ei::Mob Mob;
	for (const int32 X : {88, 104, 408, 424})
	{
		auto& Trap = Mob.objects.emplace_back();
		Trap.kind = "MAGIC_TRAP";
		Trap.nid = X;
		Trap.position = {float(X), 48.0f, 0.0f};
	}
	Traps->AddFromMob(Mob, *Terrain);
	TestEqual(TEXT("registered four dormant traps"), Traps->Count(), 4);
	TestEqual(TEXT("no trap starts awake"), Traps->AwakeCount(), 0);

	ei::spells::Spell Fireworks;
	Fireworks.code = Fireworks.id = "fireworks";
	Fireworks.radius = Radius;
	Fireworks.duration = 2;
	TestTrue(TEXT("Fireworks dispatches through the timed spell implementation"),
		Spells->StartTimed(Caster, Fireworks, Spot(48)));
	TestTrue(TEXT("Fireworks still sets suspicion"), Watch->SuspicionLevel() > 0);
	TestFalse(TEXT("Fireworks wakes the suspicious NPC"), Activity->IsFrozen(FireInner));
	TestTrue(TEXT("Fireworks restores the suspicious NPC's AI tick"), Watch->IsActorTickEnabled());
	TestFalse(TEXT("Fireworks wakes the NPC in the extra five metre cell margin"), Activity->IsFrozen(FireMargin));
	TestTrue(TEXT("Fireworks leaves the NPC beyond the wake cells asleep"), Activity->IsFrozen(FireOutside));
	TestEqual(TEXT("Fireworks still wakes only the in-range trap"), Traps->AwakeCount(), 1);

	ei::spells::Spell Clairvoyance;
	Clairvoyance.code = Clairvoyance.id = "clairvoyence";
	Clairvoyance.radius = Radius;
	Clairvoyance.duration = 2;
	TestTrue(TEXT("Clairvoyance dispatches through the timed spell implementation"),
		Spells->StartTimed(Caster, Clairvoyance, Spot(368)));
	TestEqual(TEXT("Clairvoyance runs its initial update"), Spells->ClairvoyanceTicks, 1);
	TestFalse(TEXT("Clairvoyance wakes the NPC at its point"), Activity->IsFrozen(ClairInner));
	TestFalse(TEXT("Clairvoyance wakes the NPC in the extra five metre cell margin"), Activity->IsFrozen(ClairMargin));
	TestTrue(TEXT("Clairvoyance leaves the NPC beyond the wake cells asleep"), Activity->IsFrozen(ClairOutside));
	TestEqual(TEXT("Clairvoyance still wakes only its in-range trap"), Traps->AwakeCount(), 2);

	Late->SetActorLocation(Spot(376), false, nullptr, ETeleportType::TeleportPhysics);
	TestTrue(TEXT("moving a frozen NPC by itself leaves it frozen"), Activity->IsFrozen(Late));
	Spells->Tick(ei::play::LogicTick);
	TestFalse(TEXT("an active Clairvoyance update also wakes newly present NPCs"), Activity->IsFrozen(Late));
	TestEqual(TEXT("five NPCs woke through the actual activity set"), Activity->Wakes, 5);

	Spells->Tick(ei::play::LogicTick);
	AfterExpiry->SetActorLocation(Spot(380), false, nullptr, ETeleportType::TeleportPhysics);
	Spells->Tick(ei::play::LogicTick);
	TestEqual(TEXT("Clairvoyance stops after the last valid update"), Spells->ClairvoyanceTicks, 3);
	TestTrue(TEXT("expired Clairvoyance leaves a newly present NPC asleep"), Activity->IsFrozen(AfterExpiry));

	// PAR-a9395ab: a caster killed while his Clairvoyance runs keeps revealing until its duration ends.
	if (auto* Dying = Spawn(810, true))
	{
		Dying->Stats.MaxHP = 10;
		Dying->HP = 10;
		Clairvoyance.duration = 3;
		const int32 TicksBefore = Spells->ClairvoyanceTicks;
		TestTrue(TEXT("a second Clairvoyance starts"), Spells->StartTimed(Dying, Clairvoyance, Spot(368)));
		Dying->TakeDamage(1000.0f, FDamageEvent(), nullptr, nullptr);
		TestFalse(TEXT("its caster is dead"), Dying->IsAlive());
		Spells->Tick(ei::play::LogicTick);
		TestEqual(TEXT("it keeps updating after the death (before: it ended)"), Spells->ClairvoyanceTicks, TicksBefore + 2);
		TArray<FVector> Areas;
		Spells->ClairvoyanceAreas([](const AEIUnit* C) { return C->bPlayerUnit; }, Areas);
		TestEqual(TEXT("and its circle still reveals"), Areas.Num(), 1);
		Clairvoyance.duration = 2;
	}

	// AUD-1312a78: repeated Fireworks keep their diagnostics bounded (before: both strings grew with every cast).
	const int32 SuspectsBefore = Spells->FireworkSuspects;
	for (int32 Cast = 0; Cast < 400; ++Cast)
	{
		Spells->StartTimed(Caster, Fireworks, Spot(48));
		Spells->Tick(ei::play::LogicTick);
		Spells->Tick(ei::play::LogicTick);
	}
	TestTrue(TEXT("the casts still reach their suspects"), Spells->FireworkSuspects >= SuspectsBefore + 400);
	TestTrue(FString::Printf(TEXT("the suspicion trace stays within its cap (%d)"), Spells->FireworkTrace.Len()),
		Spells->FireworkTrace.Len() <= UEISpellSubsystem::FireworkTraceCap + 64);
	TestTrue(FString::Printf(TEXT("the levels are the latest cast's (%s)"), *Spells->LastFireworkLevels.Left(200)),
		!Spells->LastFireworkLevels.IsEmpty() && Spells->LastFireworkLevels.Len() < 400);
	return !HasAnyErrors();
}
#endif
