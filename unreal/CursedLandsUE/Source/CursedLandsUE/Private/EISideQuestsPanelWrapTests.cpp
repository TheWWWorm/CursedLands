#if WITH_DEV_AUTOMATION_TESTS
// AUD-cabe5dd: the village quests panel wrapped every offer, recomputed the list and drew every Accept button on each
// paint, rows scrolled out of the list included. Godot fills its rows on open (side_quest_panel.gd). The wrapped rows
// are kept now while the offers, the width and the font size stay; a paint or a scroll only places them, and a button
// outside the list draws nothing. A resize or a reopen wraps again. 12 offers (the catalogue's simultaneous most).
#include "EISideQuestsPanel.h"
#include "EIText.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISideQuestsPanelWrapTest, "CursedLands.Campaign.SideQuests.RowsWrapOncePerLayout",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEISideQuestsPanelWrapTest::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	const TSharedRef<SEISideQuests> Panel = SNew(SEISideQuests);
	TArray<TPair<FString, FString>> Offers;
	for (int32 I = 0; I < 12; ++I)
		Offers.Add({FString::Printf(TEXT("q%d"), I), FString::Printf(TEXT("Offer %d  (Gipat, %d experience)\n"), I, 100 * I)
			+ TEXT("A villager asks for help with a long errand that takes the party across the island, past the marsh and the old mill, and back before nightfall.")});
	Panel->OpenRows(Offers);
	ON_SCOPE_EXIT { Panel->Close(); };
	const auto Paint = [&](const FVector2f& Size)
	{
		const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(Size)).CreateTitleBar(false);
		FHittestGrid Grid;
		FSlateWindowElementList List(Window);
		const FGeometry Root = FGeometry::MakeRoot(Size, FSlateLayoutTransform());
		const FPaintArgs Args(nullptr, Grid, FVector2f::ZeroVector, FSlateApplication::Get().GetCurrentTime(), 0.0f);
		Panel->Paint(Args, Root, FSlateRect(0, 0, Size.X, Size.Y), List, 0, FWidgetStyle(), true);
	};
	const FVector2f HD(1920, 1080);
	Paint(HD);
	const TArray<FString> Lines = Panel->ShownLines;
	TestEqual(TEXT("the first paint wraps the rows"), Panel->RowLayouts, 1);
	TestTrue(TEXT("every offer wraps onto several lines"), Lines.Num() > 12 * 2);
	TestEqual(TEXT("an Accept rectangle per offer"), Panel->AcceptRects.Num(), 12);
	int32 Visible = 0;
	for (const FBox2f& B : Panel->AcceptRects) Visible += B.bIsValid ? 1 : 0;
	TestTrue(TEXT("the list scrolls: some Accept buttons are out of view"), Visible > 0 && Visible < 12);
	TestEqual(TEXT("only the buttons in view are drawn (before: all 12)"), Panel->AcceptsDrawn, Visible);

	// A still panel repainting, then a scroll: no new wrap (before: one per paint).
	for (int32 I = 0; I < 5; ++I) Paint(HD);
	const FPointerEvent Wheel(0, FVector2D(960, 540), FVector2D(960, 540), TSet<FKey>(), EKeys::MouseWheelAxis, -3.0f, FModifierKeysState());
	Panel->OnMouseWheel(FGeometry::MakeRoot(HD, FSlateLayoutTransform()), Wheel);
	Paint(HD);
	TestEqual(TEXT("repaints and a scroll reuse the wrapped rows (before: 7 wraps)"), Panel->RowLayouts, 1);
	TestEqual(TEXT("the lines are unchanged"), Panel->ShownLines, Lines);
	int32 After = 0;
	for (const FBox2f& B : Panel->AcceptRects) After += B.bIsValid ? 1 : 0;
	TestTrue(TEXT("the scroll still places the buttons"), Panel->AcceptRects.Num() == 12 && After > 0);

	// A new size (its font and width) and new offers wrap again.
	Paint(FVector2f(3840, 2160));
	TestEqual(TEXT("a resize wraps again"), Panel->RowLayouts, 2);
	Panel->OpenRows({{FString(), EIText::T(TEXT("Nobody here needs help right now."))}});
	Paint(FVector2f(3840, 2160));
	TestEqual(TEXT("new offers wrap again"), Panel->RowLayouts, 3);
	TestEqual(TEXT("the message line"), Panel->ShownLines.Num(), 1);
	TestEqual(TEXT("and no Accept"), Panel->AcceptRects.Num(), 0);
	return !HasAnyErrors();
}
#endif
