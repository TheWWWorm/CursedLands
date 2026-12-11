#if WITH_DEV_AUTOMATION_TESTS
// PAR-38858e1: game.exe's attack distance to a unit (decompile 0x54c070; rebuild combat.cpp:250-257 ActionDistance) is
// both body radii plus max(the weapon's or natural range, 0.6 m / 0.2 m), for a bow or a spitting monster as for a
// sword. The port gave a ranged attacker its bare range, so archers walked about a metre closer before the first shot.
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRangedReachTest, "CursedLands.Campaign.Combat.RangedReachTakesBothRadii",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRangedReachTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };

	const auto Spawn = [&](const FVector& At, bool bPlayer, bool bRanged, float Range)
	{
		const FTransform Pose(At);
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Pose, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = bPlayer;
		U->Side = bPlayer ? 0 : 1;
		U->Stats.bRanged = bRanged;
		U->Stats.Range = Range;
		U->Stats.Reach = bRanged ? FMath::Max(100.0f, Range) : FMath::Max(130.0f, Range + 130.0f);  // EIFormats' reach
		U->FinishSpawning(Pose);
		return U;
	};
	AEIUnit* Archer = Spawn(FVector::ZeroVector, true, true, 2000.0f);
	AEIUnit* Swordsman = Spawn(FVector(0.0, 5000.0, 0.0), true, false, 150.0f);
	AEIUnit* Foe = Spawn(FVector(3000.0, 0.0, 0.0), false, false, 0.0f);
	AEIUnitAI* ArcherAI = Archer ? World->SpawnActor<AEIUnitAI>() : nullptr;
	AEIUnitAI* SwordAI = Swordsman ? World->SpawnActor<AEIUnitAI>() : nullptr;
	if (!TestTrue(TEXT("fixture"), ArcherAI && SwordAI && Foe)) return false;
	ArcherAI->Possess(Archer);
	SwordAI->Possess(Swordsman);
	const float Radii = Archer->BodyRadius() + Foe->BodyRadius();
	if (!TestTrue(TEXT("the bodies have a size (the fixture is meaningful)"), Radii > 10.0f)) return false;
	AddInfo(FString::Printf(TEXT("radii %.1f cm, archer reach %.1f cm"), Radii, ArcherAI->Reach(Foe)));
	// Before: 2000 cm, the bare bow range.
	TestEqual(TEXT("a bow shoots from both radii plus its range"), ArcherAI->Reach(Foe), Radii + 2000.0f, 0.01f);
	TestEqual(TEXT("the same rule as a sword's"), SwordAI->Reach(Foe), Swordsman->BodyRadius() + Foe->BodyRadius() + 150.0f, 0.01f);
	return !HasAnyErrors();
}
#endif
