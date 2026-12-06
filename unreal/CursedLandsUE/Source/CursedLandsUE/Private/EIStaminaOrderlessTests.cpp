#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ACC-24b89a2: game.exe's unit tick (0x552300) regenerates through 0x523740 with "busy" = the order kind (+0x190) != 0:
// stamina comes back whenever the unit has no order. A hit reaction (0x553ac0 -> 0x548de0) sets the action state, not
// an order, so an idle unit struck while standing regains stamina through its reaction clip. Ours (Godot _stamina_idle)
// also asked for no clip playing and a speed under 10 cm/s, so it lost those pulses. Held steering still counts as busy
// (AUD-9411666, the remake's own control).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStaminaOrderlessTest, "CursedLands.Campaign.Stamina.OrderlessClipRecovers",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIStaminaOrderlessTest::RunTest(const FString& Parameters)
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
	if (!TestTrue(TEXT("no order"), AI->IsIdle())) return false;

	// A reaction clip with no order: the pulse restores stamina, as with no clip.
	Unit->HoldActionAtLeast(2.0f * ei::play::RegenSeconds);
	if (!TestTrue(TEXT("a clip is playing"), Unit->InAction())) return false;
	Unit->RegenPulse(ei::play::RegenSeconds);
	const float AfterClip = Unit->Mana;
	TestTrue(FString::Printf(TEXT("stamina recovers through a clip with no order (40 -> %.2f)"), AfterClip), AfterClip > 40.0f);
	Unit->HoldActionAtMost(0.0f);
	Unit->RegenPulse(ei::play::RegenSeconds);
	TestTrue(TEXT("the same step as standing with no clip"), FMath::IsNearlyEqual(Unit->Mana - AfterClip, AfterClip - 40.0f, 1e-4f));

	// An order: no idle stamina (control).
	Unit->Mana = 40.0f;
	AI->OrderMove(Unit->GetActorLocation() + FVector(2000.0, 0.0, 0.0), false);
	if (!TestFalse(TEXT("an order is under way"), AI->IsIdle())) return false;
	Unit->RegenPulse(ei::play::RegenSeconds);
	TestEqual(TEXT("busy with an order, no idle stamina"), Unit->Mana, 40.0f);
	return !HasAnyErrors();
}
#endif
