#if WITH_DEV_AUTOMATION_TESTS
#include "EIGridNav.h"
#include "EIPathFollowingComponent.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NavigationData.h"
#include "NavigationSystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRecastInvalidationTest, "CursedLands.Campaign.Navigation.InvalidatedPathOrder",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
	 EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIRecastInvalidationTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated path following world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	TestFalse(TEXT("uses native path following outside the campaign grid"), EINavQuery::UsesGrid(World));
	TestNull(TEXT("no fallback navmesh so the later retry genuinely fails"), FNavigationSystem::GetCurrent<UNavigationSystemV1>(World));
	const FTransform Transform(FVector(3000, 3000, 300));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("actual gameplay unit and controller"), Unit && AI)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(Transform);
	Unit->SetActorEnableCollision(false);
	Unit->SetActorTickEnabled(false);
	Unit->GetCharacterMovement()->SetComponentTickEnabled(false);
	Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	Unit->HP = 100;
	Unit->bPlayerUnit = true;
	Unit->bAggressive = false;
	AI->SetActorTickEnabled(false);
	AI->Possess(Unit);
	auto* Following = Cast<UEIPathFollowingComponent>(AI->GetPathFollowingComponent());
	if (!TestNotNull(TEXT("real game path follower"), Following)) return false;
	TestFalse(TEXT("the grid bypass is disabled"), Following->bGridMotor);

	TArray<FPathFollowingResult> Results;
	const FDelegateHandle Handle = Following->OnRequestFinished.AddLambda(
		[&](FAIRequestID Id, const FPathFollowingResult& Result) { Results.Add(Result); });
	ON_SCOPE_EXIT { Following->OnRequestFinished.Remove(Handle); };
	const FVector Goal = Unit->GetNavAgentLocation() + FVector(2000, 0, 0);
	const auto Install = [&](const FVector& End)
	{
		TArray<FVector> Points{Unit->GetNavAgentLocation(), End};
		FNavPathSharedPtr Path = MakeShared<FNavigationPath>(Points, nullptr);
		Path->MarkReady();
		Path->EnableRecalculationOnInvalidation(false);
		FAIMoveRequest Request(End);
		Request.SetAcceptanceRadius(20.0f);
		return AI->RequestMove(Request, Path);
	};
	const auto Start = [&]()
	{
		AI->ScriptStop();
		const FAIRequestID Request = Install(Goal);
		// Fixture supplies the already active route, like a route returned by Recast.
		// Completion, invalidation, controller dispatch and all retries are native.
		AI->State = AEIUnitAI::EState::Ordered;
		AI->OrderGoal = Goal;
		AI->OrderReplans = 0;
		AI->OrderLegs = 0;
		AI->OrderIssuedAt = World->GetTimeSeconds();
		Results.Reset();
		return TestTrue(TEXT("genuine path request is active"), Request.IsValid() && AI->GetMoveStatus() == EPathFollowingStatus::Moving);
	};
	const auto Invalidate = [&]()
	{
		const FNavPathSharedPtr Path = Following->GetPath();
		if (!TestTrue(TEXT("engine owns a valid route with no repath pending"), Path.IsValid() && Path->IsValid() && !Path->IsWaitingForRepath())) return false;
		Path->Invalidate();
		Following->TickComponent(0.0f, LEVELTICK_All, &Following->PrimaryComponentTick);
		return TestTrue(TEXT("engine emits the audited Aborted/InvalidPath flags"), Results.Num() == 1 &&
			Results[0].Code == EPathFollowingResult::Aborted && Results[0].HasFlag(FPathFollowingResultFlags::InvalidPath) &&
			Results[0].HasFlag(FPathFollowingResultFlags::UserAbort) && !Results[0].HasFlag(FPathFollowingResultFlags::MovementStop | FPathFollowingResultFlags::NewRequest));
	};

	if (!Start()) return false;
	Unit->HoldActionAtLeast(0.5f);
	if (!Invalidate()) return false;
	TestTrue(TEXT("navigation invalidation retains the player goal"), AI->IsOrdered() && AI->RetryGoal == Goal);
	TestTrue(TEXT("replan queued for the normal next logic tick"), AI->RetryUntil >= AI->RetryAt &&
		FMath::IsNearlyEqual(AI->RetryAt - World->GetTimeSeconds(), double(ei::play::LogicTick), 0.000001));
	TestEqual(TEXT("first invalidation spends one existing replan"), AI->OrderReplans, 1);
	AI->RetryAt = World->GetTimeSeconds();
	AI->Tick(0);
	TestEqual(TEXT("the action lock holds the due navigation replan"), Results.Num(), 1);
	Unit->HoldActionAtMost(0);
	AI->Tick(0);
	TestTrue(TEXT("unlock actually dispatches the queued movement search"), Results.Num() == 2 && Results[1].Code == EPathFollowingResult::Invalid);
	TestEqual(TEXT("native failed search consumes the same finite budget"), AI->OrderReplans, 2);

	if (!Start()) return false;
	AI->OrderReplans = 5;
	const int32 BeforeRefusal = AI->NoPathRefusals;
	Unit->HoldActionAtLeast(0.5f);
	if (!Invalidate()) return false;
	TestEqual(TEXT("exhausted navigation recovery stays silent during the lock"), AI->NoPathRefusals, BeforeRefusal);
	Unit->HoldActionAtMost(0);
	AI->Tick(0);
	TestEqual(TEXT("exhausted navigation recovery refuses at unlock"), AI->NoPathRefusals, BeforeRefusal + 1);
	TestFalse(TEXT("exhausted recovery ends the order"), AI->IsOrdered());

	if (!Start()) return false;
	AI->StopMovement();
	TestTrue(TEXT("native explicit Stop has its own abort detail"), Results.Num() == 1 &&
		Results[0].HasFlag(FPathFollowingResultFlags::MovementStop) && !Results[0].HasFlag(FPathFollowingResultFlags::InvalidPath));
	TestTrue(TEXT("explicit Stop leaves no queued route"), !AI->IsOrdered() && AI->RetryUntil < 0.0 && AI->OrderReplans == 0);

	if (!Start()) return false;
	const FAIRequestID Replacement = Install(Goal + FVector(0, 800, 0));
	TestTrue(TEXT("actual replacement ends the old path with NewRequest"), Replacement.IsValid() && Results.Num() == 1 &&
		Results[0].HasFlag(FPathFollowingResultFlags::NewRequest) && !Results[0].HasFlag(FPathFollowingResultFlags::InvalidPath));
	TestTrue(TEXT("replacement remains active with no stale recovery"), AI->GetCurrentMoveRequestID().GetID() == Replacement.GetID() && AI->RetryUntil < 0.0);

	if (!Start()) return false;
	const FAIRequestID Updated = AI->GetCurrentMoveRequestID();
	Following->GetPath()->DoneUpdating(ENavPathUpdateType::NavigationChanged);
	Following->TickComponent(0.0f, LEVELTICK_All, &Following->PrimaryComponentTick);
	TestTrue(TEXT("engine accepted path update keeps the original request without a replan"), Results.IsEmpty() &&
		AI->GetCurrentMoveRequestID().GetID() == Updated.GetID() && AI->IsOrdered() && AI->RetryUntil < 0.0);
	return true;
}
#endif
