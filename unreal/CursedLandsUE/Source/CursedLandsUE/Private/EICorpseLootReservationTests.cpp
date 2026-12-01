#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-c89332d: two actors in reach of one corpse both started the loot use (clip and order); only a repeat
// click by the same looter was coalesced. The original's use entry (54d960) refuses the use while another living
// actor is already using that corpse (54c760) and ends the order; the first to start the use takes the body.
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICorpseLootReservationTest, "CursedLands.Campaign.Interaction.CorpseLootReservation",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICorpseLootReservationTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	const auto SpawnBody = [&](const FVector& At, float Yaw, bool bPlayer)
	{
		const FTransform Transform(FRotator(0.0f, Yaw, 0.0f), At);
		auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = bPlayer;
		U->bAggressive = false;
		U->FinishSpawning(Transform);
		U->Stats.MaxHP = U->HP = 100.0f;
		U->Body.empty = true;
		U->TurnRate = 720.0f;
		U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
		if (U->Figure) U->Figure->FigureRadius = 0.4f;
		if (!bPlayer) U->Kill();
		return U;
	};
	const FVector At(0.0, 0.0, 150.0);
	AEIUnit* Corpse = SpawnBody(At, 0.0f, false);
	AEIUnit* A = SpawnBody(At - FVector(30.0, 0.0, 0.0), 0.0f, true);   // faces the corpse from the west
	AEIUnit* B = SpawnBody(At + FVector(30.0, 0.0, 0.0), 180.0f, true); // and from the east
	AEIUnitAI* AiA = World->SpawnActor<AEIUnitAI>();
	AEIUnitAI* AiB = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("a corpse and two looters"), Corpse && A && B && AiA && AiB && Corpse->IsLootable())) return false;
	Corpse->Loot = {TEXT("money [7]")};
	AiA->Possess(A);
	AiB->Possess(B);
	const auto InUse = [](const AEIUnitAI* AI) { return AI->State == AEIUnitAI::EState::Looting && AI->LootPhase >= 2; };

	// Both arrive on the same tick: both orders start in reach.
	AiA->OrderLoot(Corpse, false);
	AiB->OrderLoot(Corpse, false);
	if (!TestTrue(TEXT("both looters are in reach and about to use the corpse"), AiA->LootPhase == 1 && AiB->LootPhase == 1)) return false;
	AiA->LootTick(0.055f);
	AiB->LootTick(0.055f);
	TestTrue(TEXT("the first starts the use"), InUse(AiA));
	TestFalse(TEXT("the second does not (before: both played the loot clip)"), InUse(AiB));
	TestTrue(TEXT("its order ends"), AiB->State == AEIUnitAI::EState::Idle && !AiB->LootTarget.IsValid() && AiB->LootsRefusedTaken == 1);

	// A repeat click by the first looter keeps its use going.
	AiA->OrderLoot(Corpse, false);
	AiA->LootTick(0.0f);
	TestTrue(TEXT("a repeat click by the user keeps its use"), InUse(AiA) && AiA->LootsRefusedTaken == 0);

	// The first looter is interrupted: the corpse is free again.
	AiA->OrderMove(At - FVector(500.0, 0.0, 0.0), false);
	TestFalse(TEXT("the first looter left the use"), InUse(AiA));
	AiB->OrderLoot(Corpse, false);
	AiB->LootTick(0.055f);
	TestTrue(TEXT("the second now uses the corpse"), InUse(AiB));
	return !HasAnyErrors();
}
#endif
