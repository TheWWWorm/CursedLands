#if WITH_DEV_AUTOMATION_TESTS
// AUD-9a236c8: the reload's action replay walked the roster once for every saved spawn reference. The index keeps the
// rule: a unique spawn resolves to its unit, a shared spawn to none, a party hero (not a pet) and a destroyed unit never.
// The test also times a dense save's worth of lookups both ways.
#include "EISavedSpawnIndex.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISavedSpawnIndexTest, "CursedLands.Campaign.Saves.SpawnIndexKeepsTheRule",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEISavedSpawnIndexTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	TArray<TObjectPtr<AEIUnit>> Units;
	auto Spawn = [&](int32 SpawnIndex, bool bPlayer, bool bPet)
	{
		const FTransform T(FRotator::ZeroRotator, FVector(Units.Num() * 10.0, 0, 0));
		AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(T);
		Unit->SpawnIndex = SpawnIndex;
		Unit->bPlayerUnit = bPlayer;
		Unit->bPet = bPet;
		Units.Add(Unit);
		return Unit;
	};
	AEIUnit* Npc = Spawn(3, false, false);
	Spawn(5, false, false);
	Spawn(5, false, false);
	Spawn(7, true, false);
	AEIUnit* Pet = Spawn(8, true, true);
	AEIUnit* Gone = Spawn(9, false, false);
	Gone->Destroy();
	const TMap<int32, AEIUnit*> Index = EISavedSpawnIndex::Build(Units);
	TestTrue(TEXT("a unique spawn resolves to its unit"), Index.FindRef(3) == Npc);
	TestNull(TEXT("a spawn two units share resolves to none"), Index.FindRef(5));
	TestNull(TEXT("a party hero is never a spawn reference"), Index.FindRef(7));
	TestTrue(TEXT("a pet keeps its spawn"), Index.FindRef(8) == Pet);
	TestNull(TEXT("a destroyed unit never matches"), Index.FindRef(9));
	TestNull(TEXT("a missing spawn and -1 resolve to none"), Index.FindRef(42) ? Index.FindRef(42) : Index.FindRef(-1));

	// A dense save: 400 units, 12 references each.
	while (Units.Num() < 400) Spawn(Units.Num() + 100, false, false);
	const auto Walk = [&](int32 S) -> AEIUnit*
	{
		AEIUnit* Match = nullptr;
		for (AEIUnit* Unit : Units)
		{
			if (!IsValid(Unit) || Unit->IsActorBeingDestroyed() || (Unit->bPlayerUnit && !Unit->bPet) || Unit->SpawnIndex != S) continue;
			if (Match) return nullptr;
			Match = Unit;
		}
		return Match;
	};
	int32 Same = 0;
	double T0 = FPlatformTime::Seconds();
	for (int32 R = 0; R < 400 * 12; ++R) Same += Walk(100 + (R * 37) % 400) != nullptr;
	const double Before = FPlatformTime::Seconds() - T0;
	T0 = FPlatformTime::Seconds();
	const TMap<int32, AEIUnit*> Dense = EISavedSpawnIndex::Build(Units);
	for (int32 R = 0; R < 400 * 12; ++R) Same -= Dense.FindRef(100 + (R * 37) % 400) != nullptr;
	const double After = FPlatformTime::Seconds() - T0;
	TestEqual(TEXT("both ways resolve the same references"), Same, 0);
	AddInfo(FString::Printf(TEXT("4800 references over 400 units: roster walk %.3f ms, index %.3f ms"), Before * 1000, After * 1000));
	for (int32 R = 0; R < 400; ++R)
	{
		const int32 S = 100 + R;
		if (Walk(S) != Dense.FindRef(S)) AddError(FString::Printf(TEXT("spawn %d differs"), S));
	}
	return !HasAnyErrors();
}
#endif
