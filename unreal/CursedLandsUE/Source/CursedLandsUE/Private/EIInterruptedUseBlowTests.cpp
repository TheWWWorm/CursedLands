#if WITH_DEV_AUTOMATION_TESTS
// PAR-2d32bee: a kneeling hero's loot countdown (the use clip's ImpactIn, also a steal's and a lever's) kept running
// when an attack order (or an NPC's Fight on being attacked) interrupted it, and FightTick landed it on the new target
// as a free blow: a hit roll with no swing and no cooldown, then the normal strike. Fight now ends the countdown as
// every other order does (DetachBlow); a committed swing still lands.
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIInterruptedUseBlowTest, "CursedLands.Campaign.Combat.InterruptedUseLandsNoBlow",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIInterruptedUseBlowTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with the original data"), Game)) return false;
	auto* Data = Game->GetSubsystem<UEIGameDataSubsystem>();
	const FEIUnitStats Human = Data->UnitStats(TEXT("Human Hero"));
	if (!TestTrue(TEXT("human prototype"), Human.bFound && !Human.Figure.IsEmpty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };

	const auto Spawn = [&](const FVector& At, double Yaw)
	{
		const FTransform Transform(FRotator(0.0, Yaw, 0.0), At);
		auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (U)
		{
			U->AutoPossessAI = EAutoPossessAI::Disabled;
			U->FinishSpawning(Transform);
			U->ApplyStats(Human);
		}
		return U;
	};
	// A hero beside an enemy, within its reach; the enemy's health shows a landed blow.
	AEIUnit* Hero = Spawn(FVector(0.0, 0.0, 200.0), 0.0);
	AEIUnit* Enemy = Spawn(FVector(90.0, 0.0, 200.0), 180.0);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("a hero, an enemy and the hero's AI"), Hero && Enemy && AI)) return false;
	Hero->bPlayerUnit = true;
	Hero->Side = 0;
	Enemy->Side = 1;
	Enemy->SetFogged(false);
	AI->Possess(Hero);

	// Kneeling to loot: the use clip's countdown runs, no swing is committed.
	AI->State = AEIUnitAI::EState::Looting;
	AI->ImpactIn = 0.05f;
	AI->bBlowCommitted = false;
	const float Health = Enemy->HP;
	AI->OrderAttack(Enemy, -1, false);
	TestTrue(TEXT("the attack order starts the fight"), AI->State == AEIUnitAI::EState::Fighting);
	TestTrue(TEXT("the loot's countdown ends with the loot (before: it kept running)"), AI->ImpactIn < 0.0f);
	// The tick the countdown would have reached: no blow lands before the hero swings.
	AI->FightTick(0.1f);
	TestEqual(TEXT("no free blow on the new target"), Enemy->HP, Health);

	// A committed swing is the swing's, not the order's: a fight already on keeps it.
	AI->ImpactIn = 0.5f;
	AI->bBlowCommitted = true;
	AI->BlowTarget = Enemy;
	AI->OrderAttack(Enemy, -1, false);
	TestTrue(TEXT("a swing in a fight keeps its blow"), AI->bBlowCommitted && AI->ImpactIn > 0.0f);
	// GPA-combat-2: a walk order keeps the swing too; the blow stays with its target and reach and lands on its clock.
	AI->State = AEIUnitAI::EState::Fighting;
	AI->Target = Enemy;
	AI->bBlowCommitted = true;
	AI->ImpactIn = 0.3f;
	AI->BlowTarget = Enemy;
	AI->BlowReach2 = FMath::Square(300.0f);
	AI->bBlowLands = true;
	AI->DetachedBlowIn = -1.0f;
	const int32 Detached = AI->BlowsDetached, Dropped = AI->BlowsDropped;
	AI->OrderMove(Hero->GetActorLocation() + FVector(4000.0, 0.0, 0.0), true);
	TestFalse(TEXT("the order ends the swing's claim on the order"), AI->bBlowCommitted);
	TestTrue(TEXT("but the blow is kept apart and counts down (before: ImpactIn was cleared, the blow was gone)"),
		AI->DetachedBlowIn > 0.0f && AI->DetachedBlowIn <= 0.3f);
	TestTrue(TEXT("on its own target"), AI->DetachedBlowTarget.Get() == Enemy);
	TestEqual(TEXT("with the planned reach"), AI->DetachedBlowReach2, FMath::Square(300.0f));
	TestTrue(TEXT("as a landing blow"), AI->bDetachedLands);
	TestEqual(TEXT("one blow was detached"), AI->BlowsDetached, Detached + 1);
	TestEqual(TEXT("and none dropped"), AI->BlowsDropped, Dropped);
	return !HasAnyErrors();
}
#endif
