#if WITH_DEV_AUTOMATION_TESTS
// PAR-943bd1d: under LMP the unit fog showed a unit only within an eye's sight reach; the units the player's own party
// had noticed (sight_list_for) never showed beyond it, though the campaign and co-op pass shows them within the
// relevance radius and Godot's and the original's network relevance always include them.
#include "EIGameData.h"
#include "EILmp.h"
#include "EIOptions.h"
#include "EICoopFrontend.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnitFog.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpPlayerFogTest, "CursedLands.Campaign.Fog.LmpNoticedWithinRelevance",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpPlayerFogTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(World);
	if (!TestTrue(TEXT("the unit fog is on"), Fog && Fog->IsActive())) return false;
	// PAR-b19cdfc: the single-player option off leaves a network game's fog on (unit_fog.gd sight_active).
	{
		const int32 OldFog = EIOptions::Get("unit_fog");
		ON_SCOPE_EXIT { EIOptions::Set("unit_fog", OldFog); };
		EIOptions::Set("unit_fog", 0);
		TestFalse(TEXT("single player with the option off: no fog"), Fog->IsActive());
		if (UEICoopFrontend* Coop = UEICoopFrontend::Get(World); TestNotNull(TEXT("the co-op frontend"), Coop))
		{
			const bool bWas = Coop->InGame();
			Coop->SetInGameForTest(true);
			TestTrue(TEXT("a co-op game keeps its fog with the option off (before: none)"), Fog->IsActive());
			Coop->SetInGameForTest(bWas);
		}
	}
	auto Spawn = [World](const FVector& At, bool bParty, const TCHAR* Name)
	{
		const FTransform T(FRotator::ZeroRotator, At);
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = bParty;
		U->Prototype = Name;
		U->FinishSpawning(T);
		U->HP = 100;
		U->Stats.LifeSense = 0.0f;
		return U;
	};
	AEIUnit* Hero = Spawn(FVector(0.0, 0.0, 100.0), true, TEXT("hero"));
	if (!TestNotNull(TEXT("hero"), Hero)) return false;
	Hero->Stats.Sight = 3000.0f;  // 30 m
	Hero->SpawnDefaultController();
	AEIUnitAI* Eye = Cast<AEIUnitAI>(Hero->GetController());
	if (!TestNotNull(TEXT("the hero's AI"), Eye)) return false;
	AEIUnit* Near = Spawn(FVector(1000.0, 0.0, 100.0), false, TEXT("near"));      // 10 m: in reach
	AEIUnit* Far = Spawn(FVector(-10000.0, 0.0, 100.0), false, TEXT("far"));     // 100 m, noticed
	AEIUnit* Chaser = Spawn(FVector(0.0, -5000.0, 100.0), false, TEXT("chaser"));  // 50 m, noticed
	AEIUnit* Stranger = Spawn(FVector(0.0, 9000.0, 100.0), false, TEXT("stranger"));  // 90 m, not noticed
	if (!TestTrue(TEXT("units"), Near && Far && Chaser && Stranger)) return false;
	Eye->RestoreNoticed(Near);
	Eye->RestoreNoticed(Far);
	Eye->RestoreNoticed(Chaser);

	UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(World);
	if (!TestNotNull(TEXT("the LMP subsystem"), Lmp)) return false;
	const bool bWasActive = Lmp->bActive;
	Lmp->bActive = true;
	ON_SCOPE_EXIT { Lmp->bActive = bWasActive; };
	Fog->TickAuthority(0.1f);
	TestFalse(TEXT("LMP: the near one is seen"), Near->bFogged);
	TestFalse(TEXT("LMP: a noticed one within the relevance radius (50 m) is seen (before: hidden)"), Chaser->bFogged);
	TestFalse(TEXT("LMP: and in the player's own verdict"), Fog->FoggedFor(Chaser, 0));
	TestTrue(TEXT("LMP: a noticed one beyond the relevance radius (100 m) is hidden"), Far->bFogged);
	TestTrue(TEXT("LMP: an unnoticed one that far stays hidden"), Stranger->bFogged);
	return !HasAnyErrors();
}
#endif
