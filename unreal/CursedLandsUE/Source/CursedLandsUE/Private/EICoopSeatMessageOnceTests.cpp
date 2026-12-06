#if WITH_DEV_AUTOMATION_TESTS
// CL-553: every field-log line of a co-op seat was written twice. FieldSeatMessage, the one message rule of every seat
// (GameHUD.log_msg), adds the line to the field log and, when no log is shown, gives it to the overlay's notice line
// too; since AUD-551d325 that call (UEICoopFrontend::Notice) also writes into the field log, so the line went in twice.
// The fallback now goes to the overlay only; a session notice still writes its one line (CoopNoticeLog).
#include "EIPlayerController.h"
#include "EICoopFrontend.h"
#include "EIPlayGameState.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopSeatMessageOnceTest, "CursedLands.Coop.Session.SeatMessageWrittenOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopSeatMessageOnceTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance() && W->GetGameInstance()->GetWorld() == W) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("a game instance"), GI)) return false;
	// The game instance's own world: the one Notice writes into (the field world in a game).
	UWorld* World = GI->GetWorld();
	AEIPlayGameState* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
	if (!TestNotNull(TEXT("the game instance's world has the field's game state"), GS)) return false;
	TestNotNull(TEXT("the co-op frontend"), UEICoopFrontend::Get(GI));
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AEIPlayerController* Seat = World->SpawnActor<AEIPlayerController>(Params);  // a seat (the host's; FieldSeatMessage is every seat's)
	if (!TestNotNull(TEXT("a seat"), Seat)) return false;
	ON_SCOPE_EXIT { Seat->Destroy(); };
	// This seat has no HUD, so no shown log: the rule also puts the line on the overlay's notice.
	const int32 Before = GS->MessagesAdded;
	const FString Line = TEXT("CL-553 one line");
	Seat->FieldSeatMessage(Line);
	TestEqual(TEXT("the line is written once (before: twice, again through the overlay fallback)"), GS->MessagesAdded, Before + 1);
	int32 Copies = 0;
	for (const FEIMessage& M : GS->Messages) Copies += M.Text == Line ? 1 : 0;
	TestEqual(TEXT("one copy in the field log"), Copies, 1);
	// A session notice (AUD-551d325) still writes its one line.
	const int32 Notices = GS->MessagesAdded;
	if (UEICoopFrontend* Frontend = UEICoopFrontend::Get(GI)) Frontend->Notice(TEXT("CL-553 notice"));
	TestEqual(TEXT("a session notice writes one line"), GS->MessagesAdded, Notices + 1);
	return !HasAnyErrors();
}
#endif
