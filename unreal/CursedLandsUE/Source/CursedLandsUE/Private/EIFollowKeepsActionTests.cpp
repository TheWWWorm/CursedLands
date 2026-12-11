#if WITH_DEV_AUTOMATION_TESTS
// PAR-3c9dfe4: a Follow order broke off the unit's fight, cast, loot or theft at once (the fight target and the blow
// in progress dropped, the use clip and its walk stopped). game.exe's CommandFollow (5d3de0; ei-rebuild OnFollow ->
// SetLeader) resets the action only when it is a walk and names the leader; the attack, cast or use runs on and the
// unit follows once it ends.
#include "EIPlayGameState.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFollowKeepsActionTest, "CursedLands.Campaign.Party.FollowKeepsTheAction",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFollowKeepsActionTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (Context.World() && Context.World()->GetGameInstance())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
	if (!TestNotNull(TEXT("theft settlement state"), GS)) return false;
	World->SetGameState(GS);

	const auto SpawnUnit = [&](const FVector& At, bool bPlayer)
	{
		const FTransform Transform(FRotator::ZeroRotator, At);
		auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = bPlayer;
		U->FinishSpawning(Transform);
		U->Stats.MaxHP = U->HP = 100.0f;
		U->TurnRate = 720.0f;
		U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
		return U;
	};
	const FVector From(1000.0, -1000.0, 150.0);
	AEIUnit* Follower = SpawnUnit(From, true);
	AEIUnit* Leader = SpawnUnit(From + FVector(0.0, 500.0, 0.0), true);
	AEIUnit* Victim = SpawnUnit(From + FVector(10.0, 0.0, 0.0), false);
	AEIUnit* Foe = SpawnUnit(From + FVector(0.0, -500.0, 0.0), false);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("units and AI"), Follower && Leader && Victim && Foe && AI)) return false;
	AI->Possess(Follower);

	// A theft under way: Follow names the leader, the clip lands, then the unit is idle under its leader.
	AI->OrderSteal(Victim, false);
	AI->LootTick(ei::play::LogicTick);
	if (!TestEqual(TEXT("the steal clip runs"), AI->LootPhase, 2)) return false;
	AI->OrderFollow(Leader);
	TestTrue(TEXT("the theft runs on (before: stopped, Idle)"), AI->State == AEIUnitAI::EState::Looting && AI->LootTarget.Get() == Victim);
	TestTrue(TEXT("the leader is named"), AI->PartyLeaderUnit() == Leader);
	AI->LootTick(10.0f);
	TestEqual(TEXT("the theft lands"), AI->StealsDone, 1);
	TestTrue(TEXT("then the unit is free to follow"), AI->State == AEIUnitAI::EState::Idle && AI->PartyLeaderUnit() == Leader);

	// A fight: Follow keeps the target.
	AI->Fight(Foe);
	if (!TestTrue(TEXT("fighting the foe"), AI->State == AEIUnitAI::EState::Fighting && AI->Target.Get() == Foe)) return false;
	AI->OrderFollow(Leader);
	TestTrue(TEXT("the fight runs on (before: the target dropped)"), AI->State == AEIUnitAI::EState::Fighting && AI->Target.Get() == Foe);
	TestEqual(TEXT("both orders kept their action"), AI->FollowsKeptAction, 2);

	// A walk is the action Follow does reset.
	AI->OrderMove(From + FVector(-800.0, 0.0, 0.0), false);
	if (!TestTrue(TEXT("walking"), AI->State == AEIUnitAI::EState::Ordered)) return false;
	AI->OrderFollow(Leader);
	TestTrue(TEXT("a walk is replaced by the follow"), AI->State == AEIUnitAI::EState::Idle && !AI->Target.IsValid());
	TestEqual(TEXT("no action kept for a walk"), AI->FollowsKeptAction, 2);
	return !HasAnyErrors();
}
#endif
