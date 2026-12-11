#if WITH_DEV_AUTOMATION_TESTS
// PAR-47bbadd: an alarm switched a far, frozen NPC to a descriptor that is always active (a GuardAlarm guard sent to
// the alarm point) without waking it, so it stood still until the party came within its wake radius. The original's
// descriptor switch (5d6630 -> 58d5d0) and Godot's (ai.gd wake_unit) put such a unit in the update set at once. A
// switch to a descriptor that is not always active leaves a frozen unit frozen.
#include "EIDaylightSubsystem.h"
#include "EIMapActor.h"
#include "EIObjectActivity.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAlarmWakesAlwaysActiveTest, "CursedLands.Campaign.AI.AlarmWakesAlwaysActiveUnit",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAlarmWakesAlwaysActiveTest::RunTest(const FString& Parameters)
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
	if (!TestTrue(TEXT("daylight and activity"), Day && Activity)) return false;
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
	// Two far guards: descriptor 0 is their post; on the alarm, one switches to an always-active descriptor (1),
	// the other to one that is not (2).
	const auto Guard = [&](float X) -> AEIUnitAI*
	{
		AEIUnit* U = Spawn(X, false);
		AEIUnitAI* AI = U ? World->SpawnActor<AEIUnitAI>() : nullptr;
		if (!AI) return nullptr;
		AI->Possess(U);
		FEIUnitLogic Post, Alarm, Calm;
		Post.Home = Alarm.Home = Calm.Home = U->GetActorLocation();
		Alarm.LogicModel = 5;
		Alarm.bAlwaysActive = true;
		AI->Logics = {Post, Alarm, Calm};
		AI->LogicIdx = 0;
		return AI;
	};
	AEIUnitAI* Called = Guard(300);
	AEIUnitAI* Staying = Guard(340);
	AEIUnit* Hero = Spawn(800, true);
	if (!TestTrue(TEXT("two guards and a hero"), Called && Staying && Hero)) return false;
	AEIUnit* CalledUnit = Cast<AEIUnit>(Called->GetPawn());
	AEIUnit* StayingUnit = Cast<AEIUnit>(Staying->GetPawn());
	if (!TestTrue(TEXT("the far guards are frozen"), Activity->ArmForAbsence() && Activity->IsFrozen(CalledUnit) && Activity->IsFrozen(StayingUnit)))
		return false;

	const FVector Point = Hero->GetActorLocation();
	Called->SwitchLogic(1, Point);
	Staying->SwitchLogic(2, Point);
	TestTrue(TEXT("the switch took the new descriptors"), Called->AlwaysActive() && !Staying->AlwaysActive());
	TestFalse(TEXT("the guard sent to the alarm is awake (before: frozen until the party came near)"), Activity->IsFrozen(CalledUnit));
	TestTrue(TEXT("a switch to a descriptor that is not always active keeps the far guard frozen"), Activity->IsFrozen(StayingUnit));
	return !HasAnyErrors();
}
#endif
