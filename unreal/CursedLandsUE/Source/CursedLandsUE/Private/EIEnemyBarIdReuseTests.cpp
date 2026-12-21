#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-e8320de: the HUD keys enemy bars by GetUniqueID, which the engine reuses after an object dies. A
// unit taking a dead unit's id while that unit's bar was fading inherited the fade: with no wanted entry of its own
// the old alpha went on fading and the paint lookup drew it on the newcomer. Rebinding an id now drops its old rows.
#include "EIHUD.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIEnemyBarIdReuseTest, "CursedLands.Campaign.Hud.EnemyBarIdReuse",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIEnemyBarIdReuseTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIHUD* Hud = World->SpawnActor<AEIHUD>(Spawn);
	AEIUnit* Old = World->SpawnActor<AEIUnit>(Spawn);
	AEIUnit* Newcomer = World->SpawnActor<AEIUnit>(Spawn);
	if (!TestTrue(TEXT("a HUD and two units"), Hud && Old && Newcomer)) return false;
	using namespace ei::enemybars;
	const uint32 Id = Newcomer->GetUniqueID();
	// The id was the old unit's, whose bar is still fading out (0.8 left) with its health and paint.
	Hud->EnemyBarActors.Add(Id, {Old, 7});
	Hud->EnemyBarState.alpha[Id] = 0.8;
	Hud->EnemyBarState.alphaOrder.push_back(Id);
	Hud->EnemyBarState.health[Id] = {7, 0.3, 0.3, 0.3, HealthSeconds};
	Hud->EnemyBarPaints.Add(Id, {});
	if (!TestTrue(TEXT("the old unit retires"), Old->Destroy() && !IsValid(Old))) return false;
	// The newcomer is read under that id, full health and not eligible.
	const Unit Read = Hud->EnemyBarUnit(Newcomer);
	TestTrue(TEXT("the newcomer has its own identity"), Read.id == Id && Read.instance != 7);
	TestFalse(TEXT("the old bar's fade is dropped (before: it went on fading on the newcomer)"), Hud->EnemyBarState.alpha.count(Id) > 0);
	TestFalse(TEXT("and its health row"), Hud->EnemyBarState.health.count(Id) > 0);
	TestFalse(TEXT("and its paint"), Hud->EnemyBarPaints.Contains(Id));
	Hud->EnemyBarState.step({}, 0.05);
	TestTrue(TEXT("an ineligible newcomer shows no bar"), Hud->EnemyBarState.alpha.empty());
	// An eligible newcomer starts its own fade from nothing.
	Hud->EnemyBarState.step({{Read, 1, 0}}, 0.05);
	TestTrue(TEXT("an eligible newcomer fades in from zero"), FMath::IsNearlyEqual(Hud->EnemyBarState.alpha[Id], 0.2, 1e-6));
	// The same object read again keeps its rows.
	Hud->EnemyBarUnit(Newcomer);
	TestTrue(TEXT("the same unit read again keeps its bar"), Hud->EnemyBarState.alpha.count(Id) == 1);

	// AUD-7161977: a candidate whose bar never showed (healthy, not fighting) leaves no health row behind when it goes out
	// of range; back at a quarter of its health its bar starts there (before: the kept row eased it down from full).
	AEIUnit* Idle = World->SpawnActor<AEIUnit>(Spawn);
	if (!TestNotNull(TEXT("an idle enemy"), Idle)) return false;
	Idle->Stats.MaxHP = Idle->HP = 100.0f;
	const Unit Healthy = Hud->EnemyBarUnit(Idle);
	Hud->EnemyBarState.step({{Healthy, 0, 0}}, 0.05);
	TestTrue(TEXT("an idle candidate has a health row and no bar"),
		Hud->EnemyBarState.health.count(Healthy.id) == 1 && Hud->EnemyBarState.alpha.count(Healthy.id) == 0);
	Hud->EnemyBarState.step({}, 0.05);
	TestTrue(TEXT("out of range: its health row goes too"), Hud->EnemyBarState.health.count(Healthy.id) == 0);
	Idle->HP = 25.0f;
	const Unit Hurt = Hud->EnemyBarUnit(Idle);
	TestTrue(TEXT("the unit is read at a quarter of its health"), FMath::IsNearlyEqual(fraction(Hurt), 0.25, 1e-6));
	Hud->EnemyBarState.step({{Hurt, 1, 0}}, 0.03);
	TestTrue(TEXT("back in range: the bar starts at a quarter"), FMath::IsNearlyEqual(Hud->EnemyBarState.health[Healthy.id].value, 0.25, 1e-6));
	return !HasAnyErrors();
}
#endif
