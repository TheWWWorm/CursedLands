#if WITH_DEV_AUTOMATION_TESTS
// CL-673: the online Autochess session's messages ("Connecting…", "Could not connect to the host.", the host's refusal)
// were never drawn: the network page drew only the co-op front end's, so a refused join looked like nothing happened.
// arena_online_panel.gd draws its session's (_status_text).
#include "EIArenaOnline.h"
#include "EICoopFrontend.h"
#include "EINetworkPanel.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINetworkChessStatusTest, "CursedLands.Menu.Network.AutochessSaysWhyAJoinFailed",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEINetworkChessStatusTest::RunTest(const FString& Parameters)
{
	using ei::netmenu::Page;
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* W = Context.World(); W && W->GetGameInstance()) {Game = W->GetGameInstance(); break;}
	auto* Fe = Game ? Game->GetSubsystem<UEICoopFrontend>() : nullptr;
	auto* Online = Game ? Game->GetSubsystem<UEIArenaOnline>() : nullptr;
	if (!TestNotNull(TEXT("front end"), Fe) || !TestNotNull(TEXT("online Autochess"), Online)) return false;
	if (!TestFalse(TEXT("no Autochess session yet"), Online->Active())) return false;
	const Page WasPage = Fe->Page;
	const FString WasStatus = Fe->Status;
	TSharedRef<SEINetworkPanel> Panel = SNew(SEINetworkPanel);
	Panel->Setup(Fe);
	ON_SCOPE_EXIT {Online->Close(); Online->Status.Reset(); Fe->Page = WasPage; Fe->Status = WasStatus;};
	Fe->Status.Reset();
	Panel->ShowPage(Page::JoinChess);
	TestEqual(TEXT("nothing to say yet"), Panel->StatusLine(), FString());
	// Nobody listens there: the session is connecting until its own time limit.
	FString Error;
	if (!TestTrue(TEXT("the join starts"), Online->Join(TEXT("127.0.0.1:9"), Error))) return false;
	TestFalse(TEXT("the session has a message"), Online->Status.IsEmpty());
	TestEqual(TEXT("the join page says it is connecting (before: nothing)"), Panel->StatusLine(), Online->Status);
	// What Fail leaves: the session closed, its reason kept.
	Online->Close();
	Online->Status = TEXT("refused");
	TestEqual(TEXT("the join page says why the join failed (before: nothing)"), Panel->StatusLine(), FString(TEXT("refused")));
	Fe->Status = TEXT("page");
	TestEqual(TEXT("the page's own message comes first"), Panel->StatusLine(), FString(TEXT("page")));
	Fe->Status.Reset();
	Panel->ShowPage(Page::JoinCoop);
	TestEqual(TEXT("another page does not show it"), Panel->StatusLine(), FString());
	Panel->ShowPage(Page::JoinChess);
	TestEqual(TEXT("nor does the page opened again"), Panel->StatusLine(), FString());
	return !HasAnyErrors();
}
#endif
