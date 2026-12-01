#if WITH_DEV_AUTOMATION_TESTS
// AUD-551d325: a co-op session notice (a player joined or left) went into the chat overlay's twelve-row, twenty-second
// buffer, so newer chat, Backspace or time wiped it. session.gd sends it as a "msg" that each seat writes in its field
// message log; UEICoopFrontend::Notice (both seats) now does, and keeps the overlay only where there is no field.
#include "EICoopFrontend.h"
#include "EIPlayGameState.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopNoticeLogTest, "CursedLands.Coop.Session.NoticeInFieldLog",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopNoticeLogTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FString Joined = TEXT("Kel has joined the game.");
	TestFalse(TEXT("without a field the notice stays for the chat overlay"), UEICoopFrontend::FieldNotice(World, Joined));

	AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
	if (!TestNotNull(TEXT("field game state"), GS)) return false;
	World->SetGameState(GS);
	const int32 Before = GS->MessagesAdded;
	TestTrue(TEXT("on the field the notice is written"), UEICoopFrontend::FieldNotice(World, Joined));
	TestEqual(TEXT("one line in the field message log (before: the chat buffer only)"), GS->MessagesAdded, Before + 1);
	TestTrue(TEXT("the line is the notice"), GS->Messages.Num() > 0 && GS->Messages.Last().Text == Joined);
	// Chat rows that would have pushed it out of the overlay leave the field log alone.
	TestFalse(TEXT("an empty notice writes nothing"), UEICoopFrontend::FieldNotice(World, FString()));
	TestEqual(TEXT("still one line"), GS->MessagesAdded, Before + 1);
	return !HasAnyErrors();
}
#endif
