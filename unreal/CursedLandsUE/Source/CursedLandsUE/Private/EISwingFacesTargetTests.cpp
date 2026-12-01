#if WITH_DEV_AUTOMATION_TESTS
// CL-410 (Q-55, owner 2026-11-29): a target that ran behind the striker during the wind-up was hit while the striker
// still faced the old spot (the original's 549d40 tests distance only). The hit rule stays; the striker now turns
// toward its blow's target during the swing.
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISwingFacesTargetTest, "CursedLands.Campaign.Combat.SwingFacesTarget",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISwingFacesTargetTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const auto Spawn = [&](const FVector& At, float Yaw)
	{
		const FTransform Transform(FRotator(0.0f, Yaw, 0.0f), At);
		auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->FinishSpawning(Transform);
		U->Stats.MaxHP = U->HP = 100.0f;
		U->Body.empty = true;
		U->TurnRate = 360.0f;
		return U;
	};
	AEIUnit* Striker = Spawn(FVector(0.0, 0.0, 100.0), 0.0f);       // faces +X
	AEIUnit* Target = Spawn(FVector(-100.0, 0.0, 100.0), 0.0f);     // ran round behind it
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("striker, target and controller"), Striker && Target && AI)) return false;
	AI->Possess(Striker);
	AI->State = AEIUnitAI::EState::Fighting;
	AI->Target = Target;
	AI->bBlowCommitted = true;
	AI->BlowTarget = Target;
	AI->BlowReach2 = 1.0f;  // a tiny limit: the blow escapes, the wind-up is all this test reads
	AI->ImpactIn = 0.4f;     // the swing's hit frame comes in 0.4 s
	Striker->StartActionLock(1.0f);  // in the swing's clip
	const float Before = FMath::Abs(FMath::FindDeltaAngleDegrees(Striker->GetActorRotation().Yaw, 180.0f));
	AI->FightTick(0.1f);
	const float After = FMath::Abs(FMath::FindDeltaAngleDegrees(Striker->GetActorRotation().Yaw, 180.0f));
	TestTrue(TEXT("the striker turns toward its blow's target during the wind-up (before: it stood as it was)"),
		FMath::IsNearlyEqual(Before - After, 36.0f, 0.5f));
	AI->FightTick(0.1f);
	TestTrue(TEXT("and keeps turning at its rate"), FMath::IsNearlyEqual(
		FMath::Abs(FMath::FindDeltaAngleDegrees(Striker->GetActorRotation().Yaw, 180.0f)), 180.0f - 72.0f, 0.5f));
	// A target that died ends the turn: nothing to face.
	Target->HP = 0.0f;
	Target->bDead = true;
	const float Yaw = Striker->GetActorRotation().Yaw;
	AI->FightTick(0.1f);
	TestTrue(TEXT("a dead target: no wind-up turn"), FMath::IsNearlyEqual(Striker->GetActorRotation().Yaw, Yaw, 0.01f));
	return !HasAnyErrors();
}
#endif
