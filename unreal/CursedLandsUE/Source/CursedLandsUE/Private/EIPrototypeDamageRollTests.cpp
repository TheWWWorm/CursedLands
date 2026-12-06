#if WITH_DEV_AUTOMATION_TESTS
// AUD-77162e8: a prototype's damage roll (54f630) is its minimum plus whole hundredths of its range, and no draw when
// the range is 0; the port sampled the float range, so a narrow spread gave values between the original's outcomes.
// A unit of damage 5 .. 5.02 strikes 300 times here: only 5.00, 5.01 and 5.02 come out, each of them.
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPrototypeDamageRollTest, "CursedLands.Campaign.Combat.PrototypeDamageSteps",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIPrototypeDamageRollTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FTransform At(FRotator::ZeroRotator, FVector(0, 0, 200));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("unit and controller"), Unit && AI)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(At);
	AI->Possess(Unit);
	Unit->Stats.DamageMin = 5.0f;
	Unit->Stats.DamageMax = 5.02f;
	TSet<int32> Seen;
	bool bOff = false;
	for (int32 I = 0; I < 300; ++I)
	{
		const float Raw = AI->SampleBlowDamage(false, nullptr).Raw;
		const int32 Hundredths = FMath::RoundToInt(Raw * 100.0f);
		Seen.Add(Hundredths);
		bOff |= FMath::Abs(Raw * 100.0f - float(Hundredths)) > 0.01f || Hundredths < 500 || Hundredths > 502;
	}
	TestFalse(TEXT("only whole hundredths between 5.00 and 5.02 (before: any float)"), bOff);
	TestEqual(TEXT("all three outcomes come out"), Seen.Num(), 3);
	// No range: the minimum itself.
	Unit->Stats.DamageMax = 5.0f;
	TestEqual(TEXT("no range: the minimum"), AI->SampleBlowDamage(false, nullptr).Raw, 5.0f);
	return !HasAnyErrors();
}
#endif
