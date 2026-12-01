#if WITH_DEV_AUTOMATION_TESTS
// AUD-2b6da5d: credits with no lines (no usable archive entry, no graphics attribution) waited for a positive text
// height that never came and stayed open until dismissed. They now finish at once, as a roll that ended.
#include "EICredits.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICreditsEmptyTest, "CursedLands.Menu.Credits.EmptyCreditsFinish",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICreditsEmptyTest::RunTest(const FString& Parameters)
{
	int32 Closes = 0;
	bool bByUser = true;
	const auto Make = [&]
	{
		TSharedRef<SEICredits> C = SNew(SEICredits);
		C->OnClose = [&](bool bUser) { ++Closes; bByUser = bUser; };
		C->Open();
		return C;
	};
	TSharedRef<SEICredits> Empty = Make();
	Empty->Tick(FGeometry(), 0.0, 0.1f);
	TestEqual(TEXT("empty credits finish (before: open until dismissed)"), Closes, 1);
	TestFalse(TEXT("as an ended roll, not a dismissal"), bByUser || Empty->bOpen);
	// Credits with a line still wait for their layout and roll.
	TSharedRef<SEICredits> Full = Make();
	Full->Lines.Add({TEXT("Credits"), false, 24, FLinearColor::White});
	Full->Tick(FGeometry(), 0.0, 0.1f);
	TestTrue(TEXT("a document with lines waits for its layout"), Full->bOpen && Closes == 1);
	Full->TextH = 40.0f;
	Full->Tick(FGeometry(), 0.0, 0.1f);
	TestTrue(TEXT("then rolls"), Full->bOpen && Full->bStarted);
	Full->Close(true);
	return !HasAnyErrors();
}
#endif
