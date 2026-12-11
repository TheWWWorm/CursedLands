#if WITH_DEV_AUTOMATION_TESTS
// PAR-b1b92f5: a theft landed although the victim had walked out of reach during the thief's turn and steal clip:
// LootTick only re-checked that the victim lived. game.exe drops an acting unit's plan once its target is beyond the
// plan's range (UpdateState 5499f0 -> ActionInReach 549d40 -> EndOrder 549690), so UseSkill (54f000) never runs and
// nothing changes hands, not even the failed theft's hostility mark. A victim that stays in reach is still robbed.
#include "EIPlayGameState.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStealLeftReachTest, "CursedLands.Campaign.Interaction.StealNeedsTheVictimInReach",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIStealLeftReachTest::RunTest(const FString& Parameters)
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

	double LaneY = -1000.0;
	const auto Run = [&](bool bVictimWalksOff, const TCHAR* Label) -> bool
	{
		const FVector From(1000.0, LaneY, 150.0);
		LaneY -= 600.0;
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
		AEIUnit* Thief = SpawnUnit(From, true);
		AEIUnit* Victim = SpawnUnit(From + FVector(10.0, 0.0, 0.0), false);
		AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
		ON_SCOPE_EXIT
		{
			if (IsValid(AI)) AI->Destroy();
			if (IsValid(Thief)) Thief->Destroy();
			if (IsValid(Victim)) Victim->Destroy();
		};
		if (!TestTrue(FString(Label) + TEXT(": thief, victim and AI"), Thief && Victim && AI)) return false;
		AI->Possess(Thief);
		const int32 Tried = GS->TheftsTried;
		AI->OrderSteal(Victim, false);
		if (!TestEqual(FString(Label) + TEXT(": in reach at once, the turn and the clip"), AI->LootPhase, 1)) return false;
		AI->LootTick(ei::play::LogicTick);
		if (!TestEqual(FString(Label) + TEXT(": the steal clip runs to its hit frame"), AI->LootPhase, 2)) return false;
		if (bVictimWalksOff)
			Victim->SetActorLocation(Victim->GetActorLocation() + FVector(400.0, 0.0, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
		AI->LootTick(10.0f);
		if (bVictimWalksOff)
		{
			// Before: StealsDone 1 and a theft (TakeTheft) from 4 m away.
			TestEqual(FString(Label) + TEXT(": no theft lands"), AI->StealsDone, 0);
			TestEqual(FString(Label) + TEXT(": the plan is dropped"), AI->StealsLeftReach, 1);
			TestEqual(FString(Label) + TEXT(": nothing is tried, not even a failure's mark"), GS->TheftsTried, Tried);
		}
		else
		{
			TestEqual(FString(Label) + TEXT(": the theft lands"), AI->StealsDone, 1);
			TestEqual(FString(Label) + TEXT(": and is tried once"), GS->TheftsTried, Tried + 1);
			TestEqual(FString(Label) + TEXT(": nothing dropped"), AI->StealsLeftReach, 0);
		}
		TestFalse(FString(Label) + TEXT(": the order ends"), AI->LootTarget.IsValid());
		return true;
	};
	Run(false, TEXT("a victim that stays"));
	Run(true, TEXT("a victim that walks 4 m off during the clip"));
	return !HasAnyErrors();
}
#endif
