#if WITH_DEV_AUTOMATION_TESTS
// AUD-5e0cef6: each credits paragraph was one row centred and clipped to the box, so long Lost in Astral rows lost both
// ends in a narrow window (731 px in a 351 px box at 360 x 800). The rows now wrap to the box's width.
#include "EICredits.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICreditsWrapTest, "CursedLands.Menu.Credits.LongRowsWrapToTheBox",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICreditsWrapTest::RunTest(const FString& Parameters)
{
	TSharedRef<SEICredits> C = SNew(SEICredits);
	const FString Long = TEXT("Lead programmer of the Lost in Astral additional campaign, its quests, scripts and the new monsters of the astral islands");
	C->Lines.Add({TEXT("Credits"), true, 32, FLinearColor::White});
	C->Lines.Add({Long, false, 24, FLinearColor::White});
	C->Lines.Add({FString(), false, 24, FLinearColor::White});
	C->Layout(FVector2f(800.0f, 600.0f));
	const int32 Wide = C->Rows.Num();
	const float WideH = C->TextH;
	const FVector2f Narrow(360.0f, 800.0f);
	C->Layout(Narrow);
	const float MaxW = (780.0f - 8.0f) * Narrow.X / 800.0f;
	bool bFits = true;
	FString Joined;
	for (const SEICredits::FRow& R : C->Rows)
	{
		bFits &= R.W <= MaxW + 0.5f || !R.Text.Contains(TEXT(" "));
		if (R.Line == 1) Joined += (Joined.IsEmpty() ? TEXT("") : TEXT(" ")) + R.Text;
	}
	AddInfo(FString::Printf(TEXT("rows %d at 800x600, %d at 360x800"), Wide, C->Rows.Num()));
	TestTrue(TEXT("the long row wraps in the narrow window (before: one clipped row)"), C->Rows.Num() > Wide);
	TestTrue(TEXT("every row fits the box"), bFits);
	TestEqual(TEXT("no word is lost"), Joined, Long);
	TestTrue(TEXT("the wrapped text is taller, so the roll lasts until its end"), C->TextH > WideH);
	TestEqual(TEXT("an empty line keeps its row"), C->Rows.Last().Line, 2);
	return !HasAnyErrors();
}
#endif
