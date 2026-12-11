#if WITH_DEV_AUTOMATION_TESTS
// AUD-ce94b93: on a unit without body parts, Weakness capped HP to the lowered maximum as it was applied. Godot's
// _set_max_hp leaves the scalar HP alone and the next healing, the regeneration pulse's heal, caps it; a Weakness that
// ends before that pulse leaves the HP as it was.
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScalarWeaknessTest, "CursedLands.Campaign.Spells.ScalarWeaknessWaitsForRegen",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScalarWeaknessTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const auto Spawn = [&]
	{
		const FTransform Transform(FVector(0, 0, 100));
		AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Unit)
		{
			Unit->AutoPossessAI = EAutoPossessAI::Disabled;
			Unit->FinishSpawning(Transform);
			Unit->SetActorTickEnabled(false);
			Unit->Stats.MaxHP = 100.0f;
			Unit->Stats.HealthRegen = 0.0f;
			Unit->HP = 100.0f;
		}
		return Unit;
	};
	ei::spells::Buff Weakness;
	Weakness.hpMul = 0.5f;

	AEIUnit* Long = Spawn();
	if (!TestTrue(TEXT("a unit without body parts"), Long && Long->Body.empty)) return false;
	Weakness.ticks = 100;
	Long->AddBuff("weakness", Weakness);
	TestEqual(TEXT("Weakness halves the maximum"), Long->Stats.MaxHP, 50.0f);
	TestEqual(TEXT("the HP waits for the next healing (before: capped at once to 50)"), Long->HP, 100.0f);
	Long->RegenPulse(ei::play::RegenSeconds);
	TestEqual(TEXT("the regeneration pulse's heal caps it"), Long->HP, 50.0f);

	AEIUnit* Short = Spawn();
	if (!TestNotNull(TEXT("second unit"), Short)) return false;
	Weakness.ticks = 1;
	Short->AddBuff("weakness", Weakness);
	TestEqual(TEXT("a short Weakness halves the maximum"), Short->Stats.MaxHP, 50.0f);
	Short->TickBuffs();
	Short->TickBuffs();
	TestEqual(TEXT("it ends before the pulse: the maximum returns"), Short->Stats.MaxHP, 100.0f);
	Short->RegenPulse(ei::play::RegenSeconds);
	TestEqual(TEXT("and the HP was never cut (before: 50)"), Short->HP, 100.0f);

	// ACC-3b3fc42: effects of one kind stack. The strongest acts, and each ends on its own.
	const auto Copy = [](float HpMul, int32 Ticks, float Value)
	{
		ei::spells::Buff B;
		B.hpMul = HpMul;
		B.ticks = Ticks;
		B.value = Value;
		return B;
	};
	AEIUnit* Strong = Spawn();
	AEIUnit* Weak = Spawn();
	if (!TestTrue(TEXT("two more units"), Strong && Weak)) return false;
	Strong->AddBuff("weakness", Copy(0.5f, 100, 10.0f));
	Strong->AddBuff("weakness", Copy(0.8f, 5, 5.0f));
	TestEqual(TEXT("a weaker recast does not replace the stronger (before: 80)"), Strong->Stats.MaxHP, 50.0f, 0.01f);
	for (int32 I = 0; I < 7; ++I) Strong->TickBuffs();
	TestEqual(TEXT("nor does its end take the stronger away (before: 100)"), Strong->Stats.MaxHP, 50.0f, 0.01f);
	Weak->AddBuff("weakness", Copy(0.8f, 100, 5.0f));
	Weak->AddBuff("weakness", Copy(0.5f, 2, 10.0f));
	TestEqual(TEXT("a stronger one over a weaker acts"), Weak->Stats.MaxHP, 50.0f, 0.01f);
	for (int32 I = 0; I < 4; ++I) Weak->TickBuffs();
	TestEqual(TEXT("at its end the weaker acts again (before: 100)"), Weak->Stats.MaxHP, 80.0f, 0.01f);
	return !HasAnyErrors();
}
#endif
