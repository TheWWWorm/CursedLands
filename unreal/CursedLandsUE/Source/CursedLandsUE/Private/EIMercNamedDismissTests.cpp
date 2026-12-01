#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-899f19d: a named party slot such as merc2 (an LiA script's named mercenary, no recruited number) gets
// the n2 dismissal topic at its home, like a recruited merc2. Its completion used to look only for MercNumber == 2,
// so the member stayed. The original's topic dispatch passes the named actor ID to the roster remover
// (FUN_00591de0 -> FUN_006620b0 match by ID); the named member now leaves through RemoveFromParty.
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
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
#endif
