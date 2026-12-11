#if WITH_DEV_AUTOMATION_TESTS
// PAR-53ffd64: the mod panel's pad Apply (Y, the "pause" action) tested a widget pointer that was never set, so it
// never applied. Y now reads the Apply button's own rule (mod_panel.gd: Y presses _apply when it is shown and enabled).
// An unknown option key is applied here: ModStore refuses it before writing anything, and says so in the status line.
#include "EIModPanel.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIModPanelPadApplyTest, "CursedLands.Menu.Mods.PadYApplies",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIModPanelPadApplyTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the mod panel is not built"));
		return true;
	}
	TSharedRef<SEIModPanel> Panel = SNew(SEIModPanel, 1.0f);
	Panel->Page = TEXT("options");
	Panel->DraftValues = {{"__pad_apply_test__", 1.0}};
	Panel->Status.Reset();
	TestTrue(TEXT("Y is the panel's"), Panel->PadPress(TEXT("pause"), true));
	TestFalse(TEXT("Y applied the changes (before: nothing happened)"), Panel->Status.IsEmpty());
	// Apply disabled (no change): Y does nothing.
	Panel->Status.Reset();
	Panel->DraftValues.clear();
	Panel->PadPress(TEXT("pause"), true);
	TestTrue(TEXT("a disabled Apply is not pressed"), Panel->Status.IsEmpty());
	// Apply hidden (the profiles page): Y does nothing.
	Panel->Page = TEXT("profiles");
	Panel->DraftValues = {{"__pad_apply_test__", 1.0}};
	Panel->PadPress(TEXT("pause"), true);
	TestTrue(TEXT("a hidden Apply is not pressed"), Panel->Status.IsEmpty());
	return !HasAnyErrors();
}
#endif
