#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-c486963 (campaign_state.gd merc_party_active, session.gd 1288): a companion waiting after a farewell
// (merc_travel) belongs to the party that hired it. Switching to another party used to leave it in WaitingMercs, so
// the other party's next zone deployed it and its saves carried it. It now parks with its own party and waits again
// when that party is current.
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EISaveGame.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMercWaitingPartyTest, "CursedLands.Campaign.Party.WaitingMercStaysWithItsParty",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMercWaitingPartyTest::RunTest(const FString& Parameters)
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
	Mode->CurrentZone = TEXT("bz7g");
	// The main party's companion said farewell in bz7g and waits there.
	FEISavedUnit Waiting;
	Waiting.Prototype = TEXT("Human Hero");
	Waiting.Merc = 1;
	Waiting.bTravelWaiting = true;
	Waiting.TravelWaitingZone = TEXT("bz7g");
	Mode->WaitingMercs.Add(Waiting);
	// Another party with one member of its own.
	FEISavedParty Other;
	Other.Name = TEXT("Other");
	FEISavedUnit Member;
	Member.Prototype = TEXT("Human Hero");
	Other.Members.Add(Member);
	Mode->StoredParties.Add(Other);
	if (!TestTrue(TEXT("switch to the other party"), Mode->SetCurrentParty(TEXT("Other")))) return false;
	TestEqual(TEXT("the other party has no waiting companion"), Mode->WaitingMercs.Num(), 0);
	const FEISavedParty* Main = Mode->StoredParties.FindByPredicate([](const FEISavedParty& P) { return P.Name.IsEmpty(); });
	if (!TestNotNull(TEXT("the main party is parked"), Main)) return false;
	TestTrue(TEXT("the companion parks with the party that hired it"),
		Main->Members.ContainsByPredicate([](const FEISavedUnit& U) { return U.Merc == 1 && U.bTravelWaiting; }));
	TestFalse(TEXT("the other party's records do not carry it"),
		Mode->SwappedRecords.ContainsByPredicate([](const FEISavedUnit& U) { return U.Merc == 1; }));
	if (!TestTrue(TEXT("back to the main party"), Mode->SetCurrentParty(TEXT("")))) return false;
	TestEqual(TEXT("the companion waits again with its own party"), Mode->WaitingMercs.Num(), 1);
	TestTrue(TEXT("still waiting in bz7g"), Mode->WaitingMercs.Num() == 1 && Mode->WaitingMercs[0].Merc == 1
		&& Mode->WaitingMercs[0].TravelWaitingZone == TEXT("bz7g"));
	const FEISavedParty* Parked = Mode->StoredParties.FindByPredicate([](const FEISavedParty& P) { return P.Name == TEXT("Other"); });
	TestTrue(TEXT("the other party parked without it"), Parked && !Parked->Members.ContainsByPredicate([](const FEISavedUnit& U) { return U.Merc == 1; }));
	return true;
}
#endif
