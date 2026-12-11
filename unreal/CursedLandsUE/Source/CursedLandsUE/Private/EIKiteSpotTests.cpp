#if WITH_DEV_AUTOMATION_TESTS
// ACC-46dcd5b: a kiting archer took any reachable retreat spot; the original's FindFlightPoint takes one only where the
// unit can plan its attack on the foe from (CanReachAndPlanFrom). The port checks the reach, the height and the sight
// line from the spot (AEIUnitAI::KiteSpotUsable). Here an archer of 10 m reach and its foe on open ground: a spot 8 m
// from the foe is usable, one 14 m away is not.
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIKiteSpotTest, "CursedLands.Campaign.AI.KiteSpotMustShoot",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIKiteSpotTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto Spawn = [&](const FVector& At)
	{
		const FTransform T(FRotator::ZeroRotator, At);
		AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
		if (!Unit || !AI) return (AEIUnitAI*)nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(T);
		AI->Possess(Unit);
		return AI;
	};
	AEIUnitAI* Archer = Spawn(FVector(0, 0, 200));
	AEIUnitAI* FoeAI = Spawn(FVector(-600, 0, 200));
	if (!TestTrue(TEXT("archer and foe"), Archer && FoeAI)) return false;
	AEIUnit* U = Archer->GetPawn<AEIUnit>();
	AEIUnit* Foe = FoeAI->GetPawn<AEIUnit>();
	U->Stats.bRanged = true;
	U->Stats.Range = U->Stats.Reach = 1000.0f;  // a 10 m bow, as EIFormats derives an archer (reach = max(1 m, range))
	// PAR-38858e1: the reach is both body radii plus the range (ActionDistance), so the limit lies that far out.
	const float Limit = Archer->Reach(Foe);
	TestEqual(TEXT("the reach is both radii plus the range"), Limit, U->BodyRadius() + Foe->BodyRadius() + 1000.0f, 0.01f);
	TestTrue(TEXT("a spot 8 m from the foe: usable"), Archer->KiteSpotUsable(Foe, FVector(200, 0, 200)));
	TestFalse(TEXT("a spot 14 m from the foe: out of reach (before: taken)"), Archer->KiteSpotUsable(Foe, FVector(800, 0, 200)));
	TestTrue(TEXT("the reach is the limit"), Archer->KiteSpotUsable(Foe, FVector(-600.0 + Limit - 1.0, 0, 200)));
	TestFalse(TEXT("and just past it is out"), Archer->KiteSpotUsable(Foe, FVector(-600.0 + Limit + 1.0, 0, 200)));
	return !HasAnyErrors();
}
#endif
