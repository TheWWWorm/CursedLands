#if WITH_DEV_AUTOMATION_TESTS
// AUD-217aef0: the LMP character screens were a painted widget with no pad targets. The vertical keys reached only the
// character and voice lists, an empty list had no key route to New, and the faces, attribute and height steps and the
// kit needed the free pointer. Godot's mp_char_panel.gd makes every button, row, face, step, voice and kit cell a snap
// target (pad_targets), Y its OK / Next and steps aside for View, a message box and the clan box (pad_active). The
// panel now does the same from the targets it paints for the pointer; this checks what the pad dispatch reads.
#include "EINetworkPanel.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINetworkCharPadTest, "CursedLands.Menu.Network.CharacterScreensTakeThePad",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEINetworkCharPadTest::RunTest(const FString& Parameters)
{
	TSharedRef<SEINetworkPanel> Panel = SNew(SEINetworkPanel);
	ON_SCOPE_EXIT { Panel->bUp = false; Panel->CharMode = 0; };
	// The selection with an empty list: New, Back and OK as painted (mp_char_panel.gd's rectangles).
	const TPair<const TCHAR*, FVector4f> Painted[] = {
		{TEXT("char:new"), FVector4f(180, 112, 130, 24)},
		{TEXT("cancel"), FVector4f(560, 545, 110, 30)},
		{TEXT("ok"), FVector4f(680, 545, 110, 30)}};
	for (const auto& [Id, R] : Painted)
	{
		Panel->Targets.Add(Id, R);
		Panel->TargetOrder.Add(Id);
	}
	// A 1600 x 1200 desktop frame: the 800 x 600 layout at twice its size.
	Panel->PadGeometry = FGeometry::MakeRoot(FVector2f(1600.0f, 1200.0f), FSlateLayoutTransform());
	Panel->bUp = true;

	Panel->CharMode = 0;
	TestTrue(TEXT("the lobby page keeps its own keys"), IEIPadPanel::Top() != &Panel.Get());
	Panel->CharMode = 1;
	// Before: no pad panel, so the D-pad never reached New on an empty list.
	TestTrue(TEXT("the character list takes the pad"), IEIPadPanel::Top() == &Panel.Get());
	TArray<FBox2D> Snap;
	Panel->PadTargets(Snap);
	if (TestEqual(TEXT("every painted target is a snap target"), Snap.Num(), 3))
	{
		TestEqual(TEXT("New in desktop pixels (min)"), Snap[0].Min, FVector2D(360.0, 224.0));
		TestEqual(TEXT("New in desktop pixels (max)"), Snap[0].Max, FVector2D(620.0, 272.0));
	}
	// Y presses OK through the pointer's hit test; with no OK painted (this bare panel has no frontend) it presses
	// nothing, and the press stays the panel's.
	Panel->Targets.Remove(TEXT("ok"));
	Panel->TargetOrder.Remove(TEXT("ok"));
	TestTrue(TEXT("Y is OK / Next"), Panel->PadPress(TEXT("pause"), true));
	TestFalse(TEXT("the D-pad snaps between targets"), Panel->PadPress(TEXT("down"), true));
	Panel->CharMode = 2;
	TestTrue(TEXT("creation takes the pad"), IEIPadPanel::Top() == &Panel.Get());
	Panel->CharMode = 3;
	TestTrue(TEXT("the kit takes the pad"), IEIPadPanel::Top() == &Panel.Get());
	Panel->bEditClan = true;
	TestTrue(TEXT("the clan box keeps its keys"), IEIPadPanel::Top() != &Panel.Get());
	Panel->bEditClan = false;
	for (const int32 View : {4, 5})
	{
		Panel->CharMode = View;
		TestTrue(TEXT("View keeps the camp's pad"), IEIPadPanel::Top() != &Panel.Get());
	}
	Panel->CharMode = 1;
	Panel->bUp = false;
	TestTrue(TEXT("a closed panel takes nothing"), IEIPadPanel::Top() != &Panel.Get());
	return !HasAnyErrors();
}
#endif
