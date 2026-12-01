#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-5b1480d: an NPC outside the active set lost an effect on its expiry tick while staying frozen.
// Godot (the Rebirth fix) wakes the unit when an effect would run out (world.gd sleep_tick_effects, 58d5d0) so its
// ordinary update takes the end. A frozen unit with ticks left and an awake unit stay as they were.
#include "EIDaylightSubsystem.h"
#include "EIObjectActivity.h"
#include "EIPlayGameMode.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFrozenBuffExpiryWakeTest, "CursedLands.Campaign.Spells.FrozenBuffExpiryWakes",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFrozenBuffExpiryWakeTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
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
	if (!TestTrue(TEXT("campaign authority"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Day = UEIDaylightSubsystem::Get(World);
	auto* Activity = UEIObjectActivity::Get(World);
	auto* Spells = UEISpellSubsystem::Get(World);
	if (!TestTrue(TEXT("daylight, activity and spells"), Day && Activity && Spells)) return false;
	Day->Zone.type = "game";
	Day->bStarted = true;
	const auto Spawn = [&](float X, bool bParty)
	{
		const FTransform Transform(FRotator::ZeroRotator, FVector(X * 100.0, -4800.0, 90.0));
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) return Unit;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(Transform);
		Unit->bPlayerUnit = bParty;
		Unit->SetActorEnableCollision(false);
		return Unit;
	};
	AEIUnit* Ending = Spawn(300, false);    // frozen, its effect ends on the next tick
	AEIUnit* Lasting = Spawn(340, false);   // frozen, several ticks left
	AEIUnit* Near = Spawn(802, false);      // woken below: the awake control
	AEIUnit* Hero = Spawn(800, true);
	if (!TestTrue(TEXT("units"), Ending && Lasting && Near && Hero)) return false;
	if (!TestTrue(TEXT("the far NPCs are frozen"), Activity->ArmForAbsence() && Activity->IsFrozen(Ending) && Activity->IsFrozen(Lasting)))
		return false;
	Activity->WakeUnit(Near);  // an awake control
	if (!TestFalse(TEXT("the control is awake"), Activity->IsFrozen(Near))) return false;
	const auto Give = [&](AEIUnit* U, int32 Ticks)
	{
		ei::spells::Buff B;
		B.ticks = Ticks;
		B.actionsAdd = 1.0f;
		U->AddBuff("speed", B);
		Spells->RestoreBuffs(U, false);
	};
	Give(Ending, 1);
	Give(Lasting, 5);
	Give(Near, 1);
	const int32 Wakes = Spells->FrozenExpiryWakes;
	Spells->BuffTick();
	TestTrue(TEXT("the effect ran out"), Ending->Buffs.empty() && Near->Buffs.empty());
	TestFalse(TEXT("the frozen NPC whose effect ran out is awake (before: still frozen)"), Activity->IsFrozen(Ending));
	TestTrue(TEXT("one with ticks left stays frozen"), Activity->IsFrozen(Lasting) && Lasting->Buffs.count("speed") == 1);
	TestFalse(TEXT("the awake one is unchanged"), Activity->IsFrozen(Near));
	TestEqual(TEXT("one wake for the expiry"), Spells->FrozenExpiryWakes - Wakes, 1);
	return !HasAnyErrors();
}
#endif
