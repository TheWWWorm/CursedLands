#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_spells.h"
#include "EISaveGame.h"
#include "EIFigureComponent.h"
#include "EILever.h"
#include "EIFormats.h"
#include "EIMusicSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audit AUD-9411666: steering held into a wall leaves the unit at zero velocity with an idle AI (steering starts
// with ScriptStop), so the recovery pulse took it for standing idle and restored stamina at the idle rate. unit.gd
// is_idle() is false while direct_steering is held.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDirectSteerStaminaTest, "CursedLands.Campaign.Stamina.SteeringIntoWallNotIdle",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDirectSteerStaminaTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FTransform At(FVector(1000.0, -1000.0, 100.0));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("unit"), Unit)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(At);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestNotNull(TEXT("AI"), AI)) return false;
	AI->Possess(Unit);
	Unit->Body.empty = true;
	Unit->Stats.MaxHP = Unit->HP = 100.0f;
	Unit->Stats.MaxMana = 100.0f;
	Unit->Stats.ManaRegen = 0.05f;
	Unit->Mana = 40.0f;
	if (!TestTrue(TEXT("the AI is idle and the unit stands still"), AI->IsIdle() && Unit->GetVelocity().Size2D() <= 10.0f)) return false;

	// Steering held into a wall: the input is on, nothing moves.
	Unit->ApplyDirectSteering(*AI, nullptr, FVector(1.0, 0.0, 0.0), false, TOptional<float>(), 0.05f);
	if (!TestTrue(TEXT("steering is held"), Unit->IsDirectSteering())) return false;
	Unit->RegenPulse(ei::play::RegenSeconds * 3.0f);
	TestEqual(TEXT("held steering recovers no idle stamina"), Unit->Mana, 40.0f);

	// Released: standing idle recovers as before.
	Unit->StopDirectSteering();
	Unit->RegenPulse(ei::play::RegenSeconds);
	TestTrue(TEXT("idle again, stamina recovers"), Unit->Mana > 40.0f);
	return !HasAnyErrors();
}

// Port audit AUD-e061c23: the pawn ticks after its controller, so the run drain (controller) emptied stamina before
// that tick's due recovery (pawn) and the hero was exhausted; unit.gd _tick recovers first.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRegenBeforeDrainTest, "CursedLands.Campaign.Stamina.RecoveryBeforeDrain",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRegenBeforeDrainTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FTransform At(FVector(1000.0, -1000.0, 100.0));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("unit"), Unit)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->bPlayerUnit = true;
	Unit->FinishSpawning(At);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestNotNull(TEXT("AI"), AI)) return false;
	AI->Possess(Unit);
	if (UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(World)) Music->CombatFlag = 2;  // in combat: no free running
	Unit->Body.empty = true;
	Unit->Stats.MaxHP = Unit->HP = 100.0f;
	Unit->Stats.MaxMana = 150.0f;  // one point a logic tick of running
	Unit->Stats.ManaRegen = 1.0f;
	if (!TestFalse(TEXT("the hero is not free running"), Unit->FreeRun())) return false;
	const auto RunTick = [&](float Mana, float Clock)
	{
		Unit->Mana = Mana;
		Unit->bRanLastTick = true;
		Unit->RegenClock = Clock;
		static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);  // the controller tick (protected on AEIUnitAI)
	};
	// Control: no recovery due, the drain empties 0.75 and the hero is out of stamina.
	const int32 Exhausted = Unit->OutOfStamina;
	RunTick(0.75f, 0.0f);
	if (!TestEqual(TEXT("without a due recovery the drain exhausts"), Unit->OutOfStamina, Exhausted + 1)) return false;
	// A recovery due on the same tick comes first: no exhaustion.
	const float Spent = Unit->StaminaSpent;
	RunTick(0.75f, ei::play::RegenSeconds);
	TestEqual(TEXT("the due recovery runs before the drain"), Unit->OutOfStamina, Exhausted + 1);
	TestTrue(TEXT("stamina is left after the drain"), Unit->Mana > 0.0f);
	TestTrue(TEXT("the drain still ran"), FMath::IsNearlyEqual(Unit->StaminaSpent - Spent, 1.0f, 0.01f));
	// AUD-01a3052: a small positive remainder runs on (547890 says "out of stamina" only below 0).
	RunTick(1.0005f, 0.0f);
	TestEqual(TEXT("a remainder of 0.0005 is not out of stamina (before: snapped to 0 with the word)"), Unit->OutOfStamina, Exhausted + 1);
	TestTrue(TEXT("and keeps its remainder"), Unit->Mana > 0.0f && Unit->Mana < 0.001f);
	// AUD-aebd986: a slowed run is a run and costs stamina. Before, a speed under the middle of walk and run was a walk.
	Unit->WalkSpeed = 100.0f;
	Unit->RunSpeed = 200.0f;
	Unit->bRunning = true;
	Unit->Stance = ei::play::StanceStand;
	Unit->Mana = 100.0f;
	const auto RunsAt = [&](float Speed)
	{
		Unit->GetCharacterMovement()->Velocity = FVector(Speed, 0.0, 0.0);
		Unit->GetCharacterMovement()->UpdateComponentVelocity();
		Unit->bRanLastTick = false;
		Unit->Regenerate(ei::play::LogicTick);
		return Unit->bRanLastTick;
	};
	if (!TestTrue(TEXT("the unit runs at its run speed"), RunsAt(200.0f))) return false;
	TestTrue(TEXT("a run slowed to 130 is still a run (before: a walk)"), RunsAt(130.0f));
	TestFalse(TEXT("standing is not"), RunsAt(0.0f));
	Unit->bRunning = false;
	TestFalse(TEXT("nor is the walk gait"), RunsAt(130.0f));
	return !HasAnyErrors();
}

// Port audit AUD-8f4d7b0: free running read the world-wide combat music flag, so one LMP player's fight stopped free
// running for every player. ai.gd _player_in_combat(p): in LMP only the player's own units and what they see count.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpFreeRunOwnFightTest, "CursedLands.Campaign.Stamina.LmpFreeRunOwnFight",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpFreeRunOwnFightTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	TMap<const AEIUnit*, int64> Owners;
	const auto Spawn = [&](const FVector& Where, bool bPlayer, int64 Owner) -> AEIUnitAI*
	{
		const FTransform At(Where);
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return nullptr;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = bPlayer;
		U->FinishSpawning(At);
		U->Stats.MaxHP = U->HP = 100.0f;
		AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
		if (AI) AI->Possess(U);
		Owners.Add(U, bPlayer ? Owner : -1);
		return AI;
	};
	AEIUnitAI* Calm = Spawn(FVector(0, 0, 100), true, 0);          // the host's hero, far from the fight
	AEIUnitAI* Fighter = Spawn(FVector(90000, 0, 100), true, 7);   // a guest's hero attacking
	AEIUnitAI* Foe = Spawn(FVector(90200, 0, 100), false, -1);
	if (!TestTrue(TEXT("units"), Calm && Fighter && Foe)) return false;
	Fighter->State = AEIUnitAI::EState::Fighting;
	Fighter->Target = Cast<AEIUnit>(Foe->GetPawn());
	if (!TestTrue(TEXT("the guest's hero attacks"), Fighter->HostileAct())) return false;
	const auto CommanderOf = [&Owners](const AEIUnit* U) { return Owners.FindRef(U); };
	TestTrue(TEXT("the fighting player is in combat"), UEIMusicSubsystem::OwnInCombat(World, 7, CommanderOf));
	TestFalse(TEXT("another LMP player is not"), UEIMusicSubsystem::OwnInCombat(World, 0, CommanderOf));
	// PAR-3b115c9: each player's music, Bored lines and guest view read that player's own flag under LMP.
	TestEqual(TEXT("LMP: the host's flag stays calm while guest 7 fights"), UEIMusicSubsystem::CombatFlagOf(World, true, 2, 0, CommanderOf), 0);
	TestEqual(TEXT("LMP: guest 7's own flag"), UEIMusicSubsystem::CombatFlagOf(World, true, 0, 7, CommanderOf), 2);
	TestEqual(TEXT("co-op: the shared flag"), UEIMusicSubsystem::CombatFlagOf(World, false, 2, 0, CommanderOf), 2);
	Fighter->State = AEIUnitAI::EState::Idle;
	TestFalse(TEXT("no fight, no combat"), UEIMusicSubsystem::OwnInCombat(World, 7, CommanderOf));
	TestEqual(TEXT("LMP: no fight, calm"), UEIMusicSubsystem::CombatFlagOf(World, true, 2, 7, CommanderOf), 0);
	// AUD-4b8b3e0: an attacker the owner's hero does not see is the owner's fight too, for its target is that hero.
	// Before, only a seen attacker counted.
	AEIUnitAI* Stalker = Spawn(FVector(-90000, 0, 100), false, -1);
	if (!TestNotNull(TEXT("the stalker"), Stalker)) return false;
	TestFalse(TEXT("calm before it attacks"), UEIMusicSubsystem::OwnInCombat(World, 0, CommanderOf));
	Stalker->State = AEIUnitAI::EState::Fighting;
	Stalker->Target = Cast<AEIUnit>(Calm->GetPawn());
	TestTrue(TEXT("the stalker attacks"), Stalker->HostileAct());
	TestFalse(TEXT("the hero does not see it"), Calm->Sees(Cast<AEIUnit>(Stalker->GetPawn())));
	TestTrue(TEXT("an unseen attacker is the hero's fight"), UEIMusicSubsystem::OwnInCombat(World, 0, CommanderOf));
	TestFalse(TEXT("and no other player's"), UEIMusicSubsystem::OwnInCombat(World, 7, CommanderOf));
	return !HasAnyErrors();
}

// Port audit AUD-6fe0b99: LogicLocation kept the grid's cached spot while the actor stayed within 1 cm in XY of the
// last draw, so a vertical-only SetCP (500 cm -> 3350 cm) still read the old height.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILogicLocationVerticalMoveTest, "CursedLands.Campaign.Navigation.LogicLocationVerticalMove",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILogicLocationVerticalMoveTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FTransform At(FVector(1000.0, -1000.0, 500.0));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("unit"), Unit)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(At);
	// A finished grid walk: the logical spot a little ahead of the drawn actor, on the same floor.
	const FVector Drawn = Unit->GetActorLocation();
	Unit->SetLogicSpot(Drawn + FVector(20.0, 0.0, 0.0));
	Unit->NoteLogicDrawn(Drawn);
	TestEqual(TEXT("between draws logic reads the grid's spot"), Unit->LogicLocation(), Drawn + FVector(20.0, 0.0, 0.0));
	// A vertical-only SetCP.
	const FVector Up(Drawn.X, Drawn.Y, 3350.0);
	Unit->SetActorLocation(Up, false, nullptr, ETeleportType::TeleportPhysics);
	if (!TestEqual(TEXT("the actor moved straight up"), Unit->GetActorLocation().Z, 3350.0)) return false;
	TestEqual(TEXT("logic reads the new height"), Unit->LogicLocation().Z, 3350.0);
	// Control: a horizontal teleport.
	Unit->NoteLogicDrawn(Up);
	Unit->SetActorLocation(Up + FVector(200.0, 0.0, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
	TestEqual(TEXT("a horizontal move wins too"), Unit->LogicLocation(), Up + FVector(200.0, 0.0, 0.0));
	return !HasAnyErrors();
}
// Port audit AUD-364895b: a lever's use reach was computed from the moving body radius, which includes a party unit's
// extra 0.2 m, so a hero could work a switch from 20 cm farther than the original's use radius (figure + 0.05 m).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILeverUseReachTest, "CursedLands.Campaign.Lever.UseReachWithoutPartyPadding",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILeverUseReachTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FTransform At(FVector(1000.0, -1000.0, 100.0));
	AEIUnit* Hero = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("hero"), Hero)) return false;
	Hero->AutoPossessAI = EAutoPossessAI::Disabled;
	Hero->bPlayerUnit = true;
	Hero->FinishSpawning(At);
	if (!TestNotNull(TEXT("figure"), Hero->Figure.Get())) return false;
	Hero->Figure->FigureRadius = 0.4f;
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEILever* Lever = World->SpawnActor<AEILever>(FVector(1200.0, -1000.0, 100.0), FRotator::ZeroRotator, Spawn);
	if (!TestTrue(TEXT("AI and lever"), AI && Lever)) return false;
	AI->Possess(Hero);
	TestTrue(TEXT("the hero's movement radius carries the party's 20 cm"), FMath::IsNearlyEqual(Hero->BodyRadius(), 60.0f, 0.01f));
	const float Expected = 45.0f + Lever->UseRadius() - 10.0f;
	TestTrue(TEXT("the use reach is figure + 5 cm + the lever's radius - 10 cm"), FMath::IsNearlyEqual(AI->OrderUseReach(Lever), Expected, 0.01f));
	return !HasAnyErrors();
}
// Port audit AUD-7e96751: the constant-spell items' countdowns stayed on the old actor, so a reloaded hero with charge
// left cast a periodic Strength or Protection again on its first charge tick. The original saves them with the unit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIConstantCountdownSaveTest, "CursedLands.Campaign.Spells.ConstantCountdownSaved",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIConstantCountdownSaveTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const auto Spawn = [World](double X)
	{
		const FTransform At(FVector(X, -1000.0, 100.0));
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = true;
		U->FinishSpawning(At);
		return U;
	};
	AEIUnit* Before = Spawn(1000.0);
	AEIUnit* After = Spawn(1400.0);
	if (!TestTrue(TEXT("two heroes"), Before && After)) return false;
	Before->Armors = {TEXT("ring_strength")};
	Before->ConstantCountdowns = {{"ring_strength#0", 117}};
	FEISavedUnit Saved;
	Before->SaveState(Saved);
	TestEqual(TEXT("the save carries the countdown"), Saved.ConstantCountdowns.FindRef(TEXT("ring_strength#0")), 117);
	After->RestoreState(Saved);
	const auto It = After->ConstantCountdowns.find("ring_strength#0");
	TestTrue(TEXT("the loaded hero keeps the countdown"), It != After->ConstantCountdowns.end() && It->second == 117);
	// An older save without countdowns leaves the items due, as before.
	Saved.ConstantCountdowns.Reset();
	After->RestoreState(Saved);
	TestTrue(TEXT("an older save has none"), After->ConstantCountdowns.empty());
	return !HasAnyErrors();
}

// PAR-7750584: a Regeneration effect of power 0 leaves the natural health regeneration as it was (before: it stopped it).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIZeroRegenerationTest, "CursedLands.Campaign.Stamina.ZeroRegenerationLeavesNaturalRegen",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIZeroRegenerationTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FTransform At(FVector(1000.0, -1000.0, 100.0));
	AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("unit"), U)) return false;
	U->AutoPossessAI = EAutoPossessAI::Disabled;
	U->FinishSpawning(At);
	U->Body.empty = true;
	U->Stats.MaxHP = 100.0f;
	U->Stats.HealthRegen = 0.01f;   // 1 HP a pulse
	U->Stats.MaxMana = 0.0f;
	U->Stats.ManaRegen = 0.0f;
	const auto Gain = [&](float Mul)
	{
		U->Buffs.clear();
		if (Mul >= 0.0f)
		{
			ei::spells::Buff B;
			B.ticks = 100000;
			B.regenMul = Mul;
			ei::spells::addBuff(U->Buffs, "regeneration", B);
		}
		U->HP = 50.0f;
		U->RegenPulse(ei::play::RegenSeconds);
		return U->HP - 50.0f;
	};
	const float Plain = Gain(-1.0f);
	if (!TestTrue(TEXT("natural regeneration heals"), Plain > 0.5f)) return false;
	TestEqual(TEXT("a Regeneration of power 0 changes nothing (before: no healing)"), Gain(0.0f), Plain, 0.001f);
	TestEqual(TEXT("a real Regeneration still multiplies"), Gain(3.0f), Plain * 3.0f, 0.001f);
	return !HasAnyErrors();
}
#endif
