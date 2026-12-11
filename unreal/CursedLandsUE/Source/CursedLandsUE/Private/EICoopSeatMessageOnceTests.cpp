#if WITH_DEV_AUTOMATION_TESTS
// CL-553: every field-log line of a co-op seat was written twice. FieldSeatMessage, the one message rule of every seat
// (GameHUD.log_msg), adds the line to the field log and, when no log is shown, gives it to the overlay's notice line
// too; since AUD-551d325 that call (UEICoopFrontend::Notice) also writes into the field log, so the line went in twice.
// The fallback now goes to the overlay only; a session notice still writes its one line (CoopNoticeLog).
#include "EIPlayerController.h"
#include "EICoopFrontend.h"
#include "EIPlayGameState.h"
#include "EIGameData.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionState.h"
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISeatPickedUpStackTest, "CursedLands.Coop.Session.PickedUpStackFormat",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// PAR-c7239fd: a picked-up stack is logged with the localised format_item2 ('%s "%s" (%d)', item_texts.cpp:137-142),
// as the Collected Items tab shows it; before, the line had an English " x3" suffix. FieldSeatPickedUp is every seat's.
bool FEISeatPickedUpStackTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance() && W->GetGameInstance()->GetWorld() == W) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("a game instance"), GI)) return false;
	UWorld* World = GI->GetWorld();
	AEIPlayGameState* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	if (!TestTrue(TEXT("the field's game state and game data"), GS && Data && Data->IsOpen())) return false;
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AEIPlayerController* Seat = World->SpawnActor<AEIPlayerController>(Params);
	if (!TestNotNull(TEXT("a seat"), Seat)) return false;
	const TArray<FString> Ids = GS->TrophyIds;
	const TArray<int32> Counts = GS->TrophyCounts;
	ON_SCOPE_EXIT { Seat->Destroy(); GS->TrophyIds = Ids; GS->TrophyCounts = Counts; };
	const FString Arrow = TEXT("arrow.iron");
	const int32 Before = GS->MessagesAdded;
	Seat->FieldSeatPickedUp({Arrow, TEXT("arrow.steel")}, {3, 1}, 0);
	if (!TestEqual(TEXT("two lines"), GS->MessagesAdded, Before + 2)) return false;
	const FString Stack = GS->Messages[GS->Messages.Num() - 2].Text, Single = GS->Messages.Last().Text;
	const FString Formatted = Data->ItemLogText(Arrow, 3);
	TestTrue(TEXT("the stack is format_item2 with its count"), Formatted.Contains(TEXT("3")) && Stack.EndsWith(Formatted));
	TestFalse(TEXT("no English suffix (before: \" x3\")"), Stack.EndsWith(TEXT(" x3")));
	TestTrue(TEXT("a single item is format_item1"), Single.EndsWith(Data->ItemLogText(TEXT("arrow.steel"))));
	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOwnerMessageTest, "CursedLands.Coop.Session.OwnerLineStaysWithOwner",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// PAR-158e7c3: a guest's broken-gear line ("Broken: <item>", AEIUnit's wear) went to that guest and into the host's
// field log too; the original gives it to the owner player's text window only. A story line keeps both.
bool FEIOwnerMessageTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance() && W->GetGameInstance()->GetWorld() == W) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("a game instance"), GI)) return false;
	UWorld* World = GI->GetWorld();
	AEIPlayGameState* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
	auto* Session = GI->GetSubsystem<UEICoopSessionSubsystem>();
	if (!TestTrue(TEXT("the field's game state and no live session"), GS && Session && !Session->Authority)) return false;
	Session->Authority = MakeShared<FEICoopSessionAuthority>();
	ON_SCOPE_EXIT { Session->Authority.Reset(); };
	const int32 Before = GS->MessagesAdded;
	GS->AddOwnerMessage(TEXT("PAR-158e7c3 host's own line"));
	TestEqual(TEXT("no guest order: the host's line is logged"), GS->MessagesAdded, Before + 1);
	Session->Authority->MessageOwner = 2;  // a guest's order runs (FEICoopPurseScope)
	GS->AddOwnerMessage(TEXT("PAR-158e7c3 guest's broken gear"));
	TestEqual(TEXT("the guest's own line stays off the host's log (before: logged)"), GS->MessagesAdded, Before + 1);
	GS->AddMessage(TEXT("PAR-158e7c3 story line"));
	TestEqual(TEXT("a story line during the guest's order is still logged"), GS->MessagesAdded, Before + 2);
	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFieldLogColourTest, "CursedLands.Coop.Session.FieldLogTextColour",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// PAR-d88fda5: a field-log line without its own colour is drawn in the text window's colour 0xE4D7A7 (ei-rebuild
// ui.h:346 kUiTextColour), as the Collected Items tab; before, pure white. Every seat's FieldSeatMessage too.
bool FEIFieldLogColourTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance() && W->GetGameInstance()->GetWorld() == W) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("a game instance"), GI)) return false;
	UWorld* World = GI->GetWorld();
	AEIPlayGameState* GS = World ? World->GetGameState<AEIPlayGameState>() : nullptr;
	if (!TestNotNull(TEXT("the field's game state"), GS)) return false;
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AEIPlayerController* Seat = World->SpawnActor<AEIPlayerController>(Params);
	if (!TestNotNull(TEXT("a seat"), Seat)) return false;
	ON_SCOPE_EXIT { Seat->Destroy(); };
	const FLinearColor Text(FColor(0xe4, 0xd7, 0xa7));
	GS->AddMessage(TEXT("PAR-d88fda5 a line"));
	TestTrue(TEXT("a plain line has the text colour (before: white)"), GS->Messages.Last().Color.Equals(Text, 1e-4f));
	Seat->FieldSeatMessage(TEXT("PAR-d88fda5 a seat's line"));
	TestTrue(TEXT("and so has a seat's line"), GS->Messages.Last().Color.Equals(Text, 1e-4f));
	const FLinearColor Quest(0.2f, 0.8f, 0.3f);
	GS->AddMessage(TEXT("PAR-d88fda5 a coloured line"), Quest);
	TestTrue(TEXT("a coloured line keeps its colour"), GS->Messages.Last().Color.Equals(Quest, 1e-4f));
	return !HasAnyErrors();
}
#endif
