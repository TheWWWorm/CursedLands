#if WITH_DEV_AUTOMATION_TESTS
// AUD-81de05f: the Game setup screen. Its focus frame stayed on Start game while the arrows and Tab moved the focus
// (the frame now follows it, ei::menu::setupFocusFrame, native test), and open() never reset the focus or the rules
// error, because those statements sat inside a comment: a reopened screen kept the last focus, so Enter pressed the
// control left from the previous visit. Godot's open() gives Start game the focus.
#include "EIGameSetup.h"
#include "EIFormats_setupfocus.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGameSetupFocusTest, "CursedLands.Menu.GameSetup.FocusFollowsKeys",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIGameSetupFocusTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("no Slate application"));
		return true;
	}
	TSharedRef<SEIGameSetup> Setup = SNew(SEIGameSetup);
	Setup->bModsAvailable = false;  // Enter on Mods and rules must not open the profile overlay here
	Setup->Open(true, 0);
	TestEqual(TEXT("open() gives Start game the focus"), Setup->FocusControl, 3);
	const FModifierKeysState Shift(true, false, false, false, false, false, false, false, false);
	const FKeyEvent ShiftTab(EKeys::Tab, Shift, 0, false, 0, 0);
	Setup->OnKeyDown(FGeometry(), ShiftTab);
	TestEqual(TEXT("Shift+Tab from Start game reaches Mods and rules"), Setup->FocusControl, 4);
	// The frame is drawn where the focus is (before: always around Start game).
	const ei::menu::SetupLayout L = ei::menu::setup(40.0f, 60.0f, 26.0f, 40.0f, 40.0f);
	const ei::hud::Rect Frame = ei::menu::setupFocusFrame(L, Setup->FocusControl);
	TestTrue(TEXT("the frame lies on Mods and rules"), L.mods.contains(Frame.x + Frame.w * 0.5f, Frame.y + Frame.h * 0.5f)
		&& !L.start.contains(Frame.x + Frame.w * 0.5f, Frame.y + Frame.h * 0.5f));

	// The screen is opened again (Back, then Game setup once more): Start game has the focus and no old error shows.
	Setup->RulesError = TEXT("an earlier rules error");
	Setup->Open(true, 0);
	TestEqual(TEXT("a reopened screen starts on Start game (before: the last focus)"), Setup->FocusControl, 3);
	TestTrue(TEXT("a reopened screen drops the earlier rules error"), Setup->RulesError.IsEmpty());
	return !HasAnyErrors();
}
#endif
