#if WITH_DEV_AUTOMATION_TESTS
// ACC-8174a24: the original's peripheral vision (game.exe 5ca5a0, LAB_005ca794) needs no line of sight: when the sight
// test fails, a unit in the observer's front half within its peripheral range is seen. The port asked for a clear ray
// there too. A watcher (sight 10 m, peripheral 5 m) with a wall 1.5 m in front: a unit 3 m ahead behind the wall is
// seen, one 8 m ahead behind it is not (its sight needs the ray), and one 3 m behind the watcher is not (rear half).
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPeripheralSightTest, "CursedLands.Campaign.AI.PeripheralSightNeedsNoRay",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIPeripheralSightTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true)
		.CreatePhysicsScene(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("cube mesh"), Cube)) return false;
	// Walls 1.5 m in front of and behind the watcher: 10 cm thick, 40 m wide, 10 m tall (the cube is 1 m).
	for (const double X : {150.0, -150.0})
	{
		AStaticMeshActor* Wall = World->SpawnActor<AStaticMeshActor>(FVector(X, 0, 200), FRotator::ZeroRotator);
		if (!TestNotNull(TEXT("wall"), Wall)) return false;
		Wall->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
		Wall->GetStaticMeshComponent()->SetStaticMesh(Cube);
		Wall->SetActorScale3D(FVector(0.1, 40.0, 10.0));
		Wall->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("BlockAll"));
	}
	auto Spawn = [&](const FVector& At)
	{
		const FTransform T(FRotator::ZeroRotator, At);
		AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
		if (!Unit || !AI) return (AEIUnitAI*)nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(T);
		Unit->Stats.LifeSense = 0.0f;
		Unit->Stats.Peripheral = 500.0f;
		AI->Possess(Unit);
		AI->Configure(1, 500.0f, FVector::ZeroVector);
		AI->ApplySenses(1000.0f, 120.0f);
		return AI;
	};
	AEIUnitAI* Watcher = Spawn(FVector(0, 0, 100));
	AEIUnitAI* Near = Spawn(FVector(300, 0, 100));
	AEIUnitAI* Far = Spawn(FVector(800, 0, 100));
	AEIUnitAI* Behind = Spawn(FVector(-300, 0, 100));
	AEIUnitAI* Open = Spawn(FVector(50, 300, 100));  // between the walls, ahead and to the side
	if (!TestTrue(TEXT("units"), Watcher && Near && Far && Behind && Open)) return false;
	const AEIUnit* NearU = Near->GetPawn<AEIUnit>();
	TestTrue(TEXT("3 m ahead behind a wall: seen by peripheral vision (before: not)"), Watcher->SensesNow(NearU));
	TestFalse(TEXT("8 m ahead behind a wall: the sight's ray is blocked, beyond peripheral range"),
		Watcher->SensesNow(Far->GetPawn<AEIUnit>()));
	TestFalse(TEXT("3 m behind, behind a wall: the rear half has no peripheral vision"), Watcher->SensesNow(Behind->GetPawn<AEIUnit>()));
	TestTrue(TEXT("3 m to the side in the open: peripheral vision"), Watcher->SensesNow(Open->GetPawn<AEIUnit>()));
	return !HasAnyErrors();
}
#endif
