#if WITH_DEV_AUTOMATION_TESTS
// AUD-9460209: the Mods and rules panel takes its D-pad targets from its controls, by the keyboard-focus rule; the
// stone buttons (its tabs, actions and Back, also the rule-profile and player-name dialogs) handle the mouse only and
// were left out. They are targets now; a disabled or hidden one is not.
#include "EIPadPanel.h"
#include "EIStoneButton.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "Misc/AutomationTest.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStonePadTargetTest, "CursedLands.UI.Pad.StoneButtonsAreSnapTargets",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIStonePadTargetTest::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	const auto Noop = FSimpleDelegate::CreateLambda([] {});
	const TSharedRef<SWidget> Back = EIStone::Button(TEXT("Back"), TEXT("t.back"), 1.0f, Noop);
	const TSharedRef<SWidget> Apply = EIStone::Button(TEXT("Apply changes"), TEXT("t.apply"), 1.0f, Noop, false);
	const TSharedRef<SWidget> Hidden = EIStone::Button(TEXT("Import"), TEXT("t.hidden"), 1.0f, Noop);
	Hidden->SetVisibility(EVisibility::Collapsed);
	TestTrue(TEXT("a stone button is a pad target (before: only focusable controls were)"), IEIPadPanel::IsPadTarget(*Back));
	const TSharedRef<SEIPadControls> Panel = SNew(SEIPadControls)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Back]
		+ SVerticalBox::Slot().AutoHeight()[Apply]
		+ SVerticalBox::Slot().AutoHeight()[Hidden]
	];
	// Lay out and paint once off screen, so every control has its geometry.
	const FVector2f Size(800.0f, 600.0f);
	const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(Size)).CreateTitleBar(false);
	Panel->SlatePrepass(1.0f);
	FHittestGrid Grid;
	FSlateWindowElementList List(Window);
	const FGeometry Root = FGeometry::MakeRoot(Size, FSlateLayoutTransform());
	const FPaintArgs Args(nullptr, Grid, FVector2f::ZeroVector, FSlateApplication::Get().GetCurrentTime(), 0.0f);
	Panel->Paint(Args, Root, FSlateRect(0.0f, 0.0f, Size.X, Size.Y), List, 0, FWidgetStyle(), true);
	TArray<FBox2D> Targets;
	Panel->PadTargets(Targets);
	if (!TestEqual(TEXT("the shown, enabled stone button is the panel's one target (before: none)"), Targets.Num(), 1)) return false;
	const FGeometry& G = Back->GetCachedGeometry();
	TestTrue(TEXT("at the Back button"), Targets[0].IsInside(FVector2D(G.LocalToAbsolute(G.GetLocalSize() * 0.5f))));
	return !HasAnyErrors();
}
#endif
