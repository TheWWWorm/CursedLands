#if WITH_DEV_AUTOMATION_TESTS
// ACC-8174a24: the original's think (game.exe 5d53b0) updates a unit's perception (5cb700) before it returns for a unit
// in an action, so an NPC mid-swing still notices who comes into view. The port looked through a clip only for the
// party. An NPC held in an action notices a party unit 3 m in front of it on its next think.
#include "EIHostilitySubsystem.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIActionPerceptionTest, "CursedLands.Campaign.AI.NpcLooksThroughAction",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIActionPerceptionTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const auto& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
			{
				Game = Existing->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Hostility = World->GetSubsystem<UEIHostilitySubsystem>();
	if (!TestTrue(TEXT("mode and hostility"), Mode && Hostility)) return false;
	auto Spawn = [&](const FVector& At, bool bParty)
	{
		const FTransform T(FRotator::ZeroRotator, At);
		AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
		if (!Unit || !AI) return (AEIUnitAI*)nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->Side = bParty ? 0 : 1;
		Unit->bPlayerUnit = bParty;
		Unit->FinishSpawning(T);
		Unit->Stats.LifeSense = 0.0f;
		Unit->Stats.Peripheral = 0.0f;
		AI->Possess(Unit);
		AI->SetGenericTeamId(Unit->GetGenericTeamId());
		AI->Configure(1, 500.0f, At);
		AI->ApplySenses(1000.0f, 120.0f);
		Hostility->Register(Unit, 0.0f);
		Mode->Units.Add(Unit);
		return AI;
	};
	AEIUnitAI* Npc = Spawn(FVector(0, 0, 100), false);
	AEIUnitAI* Hero = Spawn(FVector(300, 0, 100), true);
	if (!TestTrue(TEXT("units"), Npc && Hero)) return false;
	AEIUnit* U = Npc->GetPawn<AEIUnit>();
	AEIUnit* H = Hero->GetPawn<AEIUnit>();
	TestTrue(TEXT("the NPC senses the hero"), Npc->SensesNow(H));
	U->HoldActionAtLeast(5.0f);
	TestTrue(TEXT("in an action"), U->InAction());
	for (int32 I = 0; I < 3; ++I) static_cast<AActor*>(Npc)->Tick(ei::play::LogicTick);  // AActor::Tick is public
	TestTrue(TEXT("still in the action"), U->InAction());
	TArray<AEIUnit*> Known;
	Npc->NoticedUnits(Known);
	TestTrue(TEXT("the NPC noticed the hero through its action (before: not until the clip ended)"), Known.Contains(H));
	return !HasAnyErrors();
}
#endif
