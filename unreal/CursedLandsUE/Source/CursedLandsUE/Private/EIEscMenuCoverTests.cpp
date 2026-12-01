#if WITH_DEV_AUTOMATION_TESTS
// CL-528: Options opened straight over the field (no Esc menu up yet) opens the menu first, which waits a frame for
// its frozen frame; FieldOpenOptions covers it at once, but the menu's late Open reset the cover, showed itself and
// took the keyboard (and the pad, as the top panel) from Options: a pad A on a binding row went to the hidden menu
// and no capture started. A cover asked for before the menu is up now holds through its Open, on every seat (the
// host's and a guest's Esc menu are this one widget).
#include "EISaveScreens.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIEscMenuCoverTest, "CursedLands.Coop.Architecture.EscMenuCoverBeforeOpen",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIEscMenuCoverTest::RunTest(const FString& Parameters)
{
	TSharedRef<SEIEscMenu> Menu = SNew(SEIEscMenu);
	TSharedRef<SWidget> Other = SNew(SEIEscMenu);  // the keyboard's holder before (stands in for Options)
	const bool bSlate = FSlateApplication::IsInitialized();
	if (bSlate) FSlateApplication::Get().SetKeyboardFocus(Other, EFocusCause::SetDirectly);

	// Options covers the menu before the menu's frame arrives.
	Menu->SetCovered(true);
	TestFalse(TEXT("not up yet"), Menu->IsUp());
	Menu->Open(nullptr);
	TestTrue(TEXT("the late Open shows the menu"), Menu->IsUp());
	TestTrue(TEXT("still covered (before: uncovered by its Open)"), Menu->IsCovered());
	TestFalse(TEXT("a covered menu takes no pad presses"), Menu->PadActive());
	TestEqual(TEXT("not clickable under Options"), Menu->GetVisibility(), EVisibility::HitTestInvisible);
	if (bSlate)
		TestFalse(TEXT("the keyboard stays where it was (before: the menu took it)"),
			FSlateApplication::Get().GetKeyboardFocusedWidget() == StaticCastSharedRef<SWidget>(Menu));

	// Options closes: the menu is uncovered and takes the keys and the pad.
	Menu->SetCovered(false);
	TestTrue(TEXT("uncovered, the menu takes the pad"), Menu->PadActive());

	// A plain open after a close is not covered by an old request.
	Menu->SetCovered(true);
	Menu->Close();
	Menu->Open(nullptr);
	TestFalse(TEXT("a plain open is uncovered"), Menu->IsCovered());
	TestTrue(TEXT("and takes the pad"), Menu->PadActive());
	Menu->Close();
	return !HasAnyErrors();
}
#endif
