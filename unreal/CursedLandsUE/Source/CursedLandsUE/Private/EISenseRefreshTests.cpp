#if WITH_DEV_AUTOMATION_TESTS
// AUD-4bfc434: every buff change (AEIUnit::RefreshBuffs) sent the unit's sight to its controller, which reconfigured
// the perception sense and asked for a listener update even when the buff left every sight input alone. Strength and
// a buff that ends now leave the listener as it was; Eagle Sight (sense 0) and Detect Life (sense 2) still widen it.
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISenseConfig_Sight.h"

int32 EIUnitAISenseConfigures();

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISenseRefreshTest, "CursedLands.Campaign.AI.UnchangedSensesKeepTheListener",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEISenseRefreshTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true)
		.CreatePhysicsScene(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FTransform T(FRotator::ZeroRotator, FVector(0, 0, 100));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("unit and controller"), Unit && AI)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(T);
	Unit->Stats.Sight = 1000.0f;
	Unit->Stats.VisionArc = 120.0f;
	Unit->Stats.LifeSense = 0.0f;
	Unit->Stats.Peripheral = 0.0f;
	AI->Possess(Unit);
	int32 Count = EIUnitAISenseConfigures();
	AI->ApplySenses(Unit->SightCm(), Unit->Stats.VisionArc);
	TestEqual(TEXT("the first sight is configured"), EIUnitAISenseConfigures(), Count + 1);
	TestEqual(TEXT("its radius"), AI->SightRadius(), 1000.0f);

	// Strength, ten times: no sight input changes (before: one reconfiguration each, and one more as it ends).
	Count = EIUnitAISenseConfigures();
	ei::spells::Buff Strength;
	Strength.ticks = 1;
	Strength.hpMul = 1.5f;
	for (int32 I = 0; I < 10; ++I) Unit->AddBuff("strength", Strength);
	Unit->TickBuffs();
	TestEqual(TEXT("strength leaves the listener alone"), EIUnitAISenseConfigures(), Count);

	// Eagle Sight widens the sense, and its end narrows it again.
	ei::spells::Buff Eagle;
	Eagle.ticks = 1;
	Eagle.sense = 0;
	Eagle.senseAdd = 5.0f;
	Count = EIUnitAISenseConfigures();
	Unit->AddBuff("eagle_eye", Eagle);
	TestEqual(TEXT("eagle sight reconfigures the sense"), EIUnitAISenseConfigures(), Count + 1);
	UAIPerceptionComponent* P = AI->GetPerceptionComponent();
	const UAISenseConfig_Sight* Sight = P ? Cast<UAISenseConfig_Sight>(P->GetSenseConfig(UAISense::GetSenseID<UAISense_Sight>())) : nullptr;
	if (!TestNotNull(TEXT("sight config"), Sight)) return false;
	TestEqual(TEXT("the wider radius"), Sight->SightRadius, 1500.0f);
	Unit->AddBuff("strength", Strength);
	TestEqual(TEXT("strength under eagle sight changes nothing"), EIUnitAISenseConfigures(), Count + 1);
	for (int32 I = 0; I < 10 && Unit->SightCm() > 1000.0f; ++I) Unit->TickBuffs();
	TestEqual(TEXT("its end narrows it"), Sight->SightRadius, 1000.0f);
	TestEqual(TEXT("one more reconfiguration at the end"), EIUnitAISenseConfigures(), Count + 2);

	// Detect Life opens the cone all around.
	ei::spells::Buff Life;
	Life.ticks = 2;
	Life.sense = 2;
	Life.senseAdd = 20.0f;
	Count = EIUnitAISenseConfigures();
	Unit->AddBuff("detect_life", Life);
	TestEqual(TEXT("detect life reconfigures"), EIUnitAISenseConfigures(), Count + 1);
	TestEqual(TEXT("all around"), Sight->PeripheralVisionAngleDegrees, 180.0f);
	TestEqual(TEXT("its reach"), Sight->SightRadius, 2000.0f);
	return !HasAnyErrors();
}
#endif
