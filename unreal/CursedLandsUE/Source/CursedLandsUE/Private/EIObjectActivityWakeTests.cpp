#if WITH_DEV_AUTOMATION_TESTS
#include "EIPlayGameMode.h"
#include "EICoopSessionPlayGameMode.h"
#include "EIArenaGameMode.h"
#include "EICoopGameMode.h"
#include "Misc/ScopeExit.h"
#include "Engine/World.h"
#include "EIObjectActivity.h"
#include "EIFormats_activity.h"
#include "EIUnit.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIObjectActivityBuffedWakeTest, "CursedLands.Development.ObjectActivity.BuffedWake",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIObjectActivityBuffedWakeTest::RunTest(const FString& Parameters)
{
	// Port audit AUD-459a381: Detect Life widens the party's wake radius, as it widens its perception and the trap
	// wake pass. Before, the actor wake pass read the base life sense: 15 m sight and 10 m life sense woke to 50 m
	// with or without a 40 m Detect Life.
	AEIUnit* U = NewObject<AEIUnit>(GetTransientPackage());
	if (!TestNotNull(TEXT("a unit"), U)) return false;
	U->Stats.Sight = 1500.0f;
	U->Stats.LifeSense = 10.0f;
	const float Factor = U->SightFactor();
	const float Base = UEIObjectActivity::WakeRadiusOf(*U);
	TestEqual(TEXT("unbuffed: 2 x max(sight, life) + 20"), Base, ei::activity::wakeRadius(15.0f * Factor, 10.0f), 1e-3f);
	ei::spells::Buff Detect;
	Detect.sense = 2;
	Detect.senseAdd = 30.0f;
	U->Buffs["detect_life"] = Detect;
	const float Buffed = UEIObjectActivity::WakeRadiusOf(*U);
	TestEqual(TEXT("Detect Life: the buffed life sense (40 m) sets the radius"), Buffed, ei::activity::wakeRadius(15.0f * Factor, 40.0f), 1e-3f);
	TestTrue(TEXT("wider than before"), Buffed > Base + 1.0f);
	ei::spells::Buff Eagle;
	Eagle.sense = 0;
	Eagle.senseAdd = 50.0f;  // + 50 m sight
	U->Buffs.clear();
	U->Buffs["eagle"] = Eagle;
	TestEqual(TEXT("a sight buff counts too (no controller: SightCm)"), UEIObjectActivity::WakeRadiusOf(*U),
		ei::activity::wakeRadius(65.0f * U->SightFactor(), 10.0f), 1e-3f);
	U->MarkAsGarbage();
	return true;
}
// Port audit AUD-d7b0275: the menu-backed co-op campaign host was excluded from the active set, and the absence runner
// exits when the active set cannot arm, so a shared campaign's revisits skipped the catch-up that Godot's authority
// (object_activity.gd applies(): world.authority) runs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHostActiveSetTest, "CursedLands.Campaign.Absence.CoopHostActiveSet",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopHostActiveSetTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const auto* Solo = World->SpawnActor<AEIPlayGameMode>(Params);
	const auto* CoopHost = World->SpawnActor<AEICoopSessionPlayGameMode>(Params);
	const auto* Arena = World->SpawnActor<AEIArenaGameMode>(Params);
	const auto* Lan = World->SpawnActor<AEICoopGameMode>(Params);
	if (!TestTrue(TEXT("the four modes"), Solo && CoopHost && Arena && Lan)) return false;
	TestTrue(TEXT("the solo campaign keeps an active set"), UEIObjectActivity::ModeKeepsActiveSet(Solo));
	TestTrue(TEXT("the co-op campaign host keeps one too"), UEIObjectActivity::ModeKeepsActiveSet(CoopHost));
	TestFalse(TEXT("the arena updates everything"), UEIObjectActivity::ModeKeepsActiveSet(Arena));
	TestFalse(TEXT("the LAN prototype updates everything"), UEIObjectActivity::ModeKeepsActiveSet(Lan));
	TestFalse(TEXT("no authority, no active set"), UEIObjectActivity::ModeKeepsActiveSet(nullptr));
	return !HasAnyErrors();
}
#endif
