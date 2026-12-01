#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-4224610: alarms carry the hostility tick they were raised on (AlarmTime, which scripts compare).
// A save kept the stamps but not the counter, so a load started new alarms from tick 0 and an alarm raised after the
// load read earlier than one raised before it. The restore now carries the counter on from the latest stamp.
#include "EIHostilitySubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAlarmClockReloadTest, "CursedLands.Campaign.AI.AlarmClockReload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAlarmClockReloadTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UEIHostilitySubsystem* Net = World->GetSubsystem<UEIHostilitySubsystem>();
	if (!TestNotNull(TEXT("hostility"), Net)) return false;

	// Saved: alarm 2 raised at tick 120. The load is a fresh world, its counter at 0.
	TArray<bool> On;
	TArray<int32> Time;
	TArray<FVector> Pos;
	On.Init(false, ei::play::AlarmSlots);
	Time.Init(0, ei::play::AlarmSlots);
	Pos.Init(FVector::ZeroVector, ei::play::AlarmSlots);
	On[2] = true;
	Time[2] = 120;
	Pos[2] = FVector(500.0, -300.0, 0.0);
	Net->LogicTicks = 0;
	Net->RestoreAlarms(On, Time, Pos);
	TestEqual(TEXT("the restored alarm keeps its time"), Net->AlarmTime(2), 120);
	Net->RaiseAlarm(3, FVector(100.0, 100.0, 0.0), false);
	TestTrue(TEXT("an alarm raised after the load is not earlier than one raised before it"), Net->AlarmOn(3) && Net->AlarmTime(3) >= Net->AlarmTime(2));

	// A counter already past the stamps is left as it is.
	Net->LogicTicks = 500;
	Net->RestoreAlarms(On, Time, Pos);
	TestEqual(TEXT("a later counter stays"), Net->LogicTicks, 500);
	return !HasAnyErrors();
}
#endif
