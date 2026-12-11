#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-899f19d: a named party slot such as merc2 (an LiA script's named mercenary, no recruited number) gets
// the n2 dismissal topic at its home, like a recruited merc2. Its completion used to look only for MercNumber == 2,
// so the member stayed. The original's topic dispatch passes the named actor ID to the roster remover
// (FUN_00591de0 -> FUN_006620b0 match by ID); the named member now leaves through RemoveFromParty.
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMercNamedDismissTest, "CursedLands.Campaign.Party.NamedMercDismissal",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMercNamedDismissTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (Context.World() && Context.World()->GetGameInstance())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("a game instance"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated campaign world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
	Mode->CurrentZone = TEXT("bz1g");  // merc2's home
	// The current party as records: the hero and a roster member named merc2.
	FEISavedUnit Hero;
	Hero.Prototype = TEXT("Human Hero");
	FEISavedUnit Named;
	Named.Prototype = TEXT("Human Hero");
	Named.bRoster = true;
	Named.MobName = TEXT("merc2");
	Mode->SwappedRecords = {Hero, Named};
	Mode->bPartySwapped = true;
	Mode->MercBriefingDone(TEXT("b.merc2.n2_2"), 0);
	TestEqual(TEXT("the dismissal removes the named member"), Mode->SwappedRecords.Num(), 1);
	TestFalse(TEXT("merc2 is no longer in the party"),
		Mode->SwappedRecords.ContainsByPredicate([](const FEISavedUnit& U) { return U.MobName == TEXT("merc2"); }));
	TestEqual(TEXT("counted as a dismissal"), Mode->MercBriefingDismissals, 1);
	// Another companion's dismissal topic leaves the party alone.
	Mode->MercBriefingDone(TEXT("b.merc3.n2_3"), 0);
	TestEqual(TEXT("no merc3 to dismiss"), Mode->SwappedRecords.Num(), 1);
	return true;
}

// AUD-e792917: a pending party record that is dead took a place in the party, so a mercenary's topic was "the party
// is full" with a hero and one companion. Only living members count.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMercDeadPendingTest, "CursedLands.Campaign.Party.DeadPendingKeepsHireTopic",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMercDeadPendingTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (Context.World() && Context.World()->GetGameInstance())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("a game instance"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated campaign world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int32 At, uint32 Value)
	{
		for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	Mode->Map = Map;
	Mode->CurrentZone = TEXT("gz1g");  // no mercenary's home
	if (!TestTrue(TEXT("the level script runs"), Script->Start(Map, {}, {}) && Script->IsRunning())) return false;
	for (int32 I = 0; I < 2; ++I)
	{
		AEIUnit* Member = World->SpawnActor<AEIUnit>(FVector(1000.0 * I, 0.0, 200.0), FRotator::ZeroRotator);
		if (!TestNotNull(TEXT("a party member"), Member)) return false;
		Mode->Party.Add(Member);
	}
	FEISavedUnit Fallen;
	Fallen.Prototype = TEXT("Human Hero");
	Fallen.MobName = TEXT("a companion");
	Fallen.bPending = true;
	Fallen.bDead = true;
	Mode->PendingRecords = {Fallen};
	Script->SetVar("amerc_1", 1.0f);
	Mode->RecalcMercBriefings();
	TestEqual(TEXT("a hero, a companion and a dead record leave a place (before: none)"), Script->Var("b.merc1.n1_1"), 1.0f);
	TestEqual(TEXT("so the party is not full"), Script->Var("b.merc1.n9_1"), 0.0f);
	Mode->PendingRecords[0].bDead = false;
	Mode->RecalcMercBriefings();
	TestEqual(TEXT("a living record fills the party"), Script->Var("b.merc1.n9_1"), 1.0f);
	TestEqual(TEXT("and no hire is offered"), Script->Var("b.merc1.n1_1"), 0.0f);
	return !HasAnyErrors();
}
#endif
