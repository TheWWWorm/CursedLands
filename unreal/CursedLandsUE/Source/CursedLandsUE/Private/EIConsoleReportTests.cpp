#if WITH_DEV_AUTOMATION_TESTS
// AUD-facb16d: "report" ran "status" into the console's capped output and copied the lines added after its count. At
// the line limit the count never rose, so the report took none of the status, and the status lines evicted the
// oldest output, which "rollback" (SetNum) could not restore. game_console.gd collects the status response apart from
// the captured log; UEIConsoleSubsystem::Capture does the same. This fills a 20-line console and captures three lines.
#include "EIConsoleSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIConsoleReportTest, "CursedLands.Development.Console.ReportStatusAtTheLineLimit",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIConsoleReportTest::RunTest(const FString& Parameters)
{
	// The game's own console, its output and limit restored afterwards.
	UEIConsoleSubsystem* Console = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance() && (Console = W->GetGameInstance()->GetSubsystem<UEIConsoleSubsystem>())) break;
	if (!TestNotNull(TEXT("console"), Console)) return false;
	const TArray<FString> Saved = Console->Lines;
	const int32 SavedLimit = Console->LineLimit;
	ON_SCOPE_EXIT { Console->Lines = Saved; Console->LineLimit = SavedLimit; };
	const TArray<FString> Status = {TEXT("Zone: zone1"), TEXT("Time: 12:00"), TEXT("Party: 1")};
	for (const int32 Room : {0, 1})
	{
		Console->LineLimit = 20;
		Console->Lines.Reset();
		for (int32 I = 0; I < 20 - Room; ++I) Console->Append(FString::Printf(TEXT("line %d"), I));
		const TArray<FString> Before = Console->Lines;
		const TArray<FString> Printed = Console->Capture([&] { for (const FString& Row : Status) Console->Append(Row); });
		const FString Case = Room ? TEXT("one line free: ") : TEXT("full: ");
		// Before: none of them when full, one of three with one line free.
		TestEqual(Case + TEXT("the report gets every status line"), Printed, Status);
		TestEqual(Case + TEXT("the console keeps all its earlier lines"), Console->Lines, Before);
		TestEqual(Case + TEXT("and its line limit"), Console->LineLimit, 20);
	}
	// Ordinary output past the limit still evicts the oldest lines.
	Console->Append(TEXT("next"));
	Console->Append(TEXT("last"));
	TestEqual(TEXT("ordinary output keeps the limit"), Console->Lines.Num(), 20);
	TestEqual(TEXT("and drops from the front"), Console->Lines.Last(), FString(TEXT("last")));
	return !HasAnyErrors();
}
#endif
