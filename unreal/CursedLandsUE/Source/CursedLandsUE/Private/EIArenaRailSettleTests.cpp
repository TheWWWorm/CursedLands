#if WITH_DEV_AUTOMATION_TESTS
// CL-581: a newly shown Autochess rail (the creature inspector) is painted at render opacity 0 for two frames while it
// settles (CL-189), but its panel, image and portrait painters drew with fixed colours, so its frame and pictures
// showed during those frames. They now draw nothing at opacity 0 and follow the opacity otherwise.
#include "EIArenaUi.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaRailSettleTest, "CursedLands.Arena.Ui.SettlingRailPaintsNothing",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIArenaRailSettleTest::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(400, 400)).CreateTitleBar(false);
	const FGeometry Root = FGeometry::MakeRoot(FVector2f(400, 300), FSlateLayoutTransform());
	const auto Count = [&](const auto& Widget, float Opacity)
	{
		FHittestGrid Grid;
		FSlateWindowElementList List(Window);
		const FPaintArgs Args(nullptr, Grid, FVector2f::ZeroVector, FSlateApplication::Get().GetCurrentTime(), 0.02f);
		Widget.OnPaint(Args, Root, FSlateRect(0, 0, 400, 300), List, 0, FWidgetStyle().BlendOpacity(Opacity), true);
		int32 N = 0;
		VisitTupleElements([&N](const auto& Elements) { N += Elements.Num(); }, List.GetUncachedDrawElements());
		return N;
	};
	const TSharedRef<SEIArenaPanel> Framed = SNew(SEIArenaPanel).Strip(nullptr)[SNullWidget::NullWidget];
	const TSharedRef<SEIArenaPanel> Accented = SNew(SEIArenaPanel).Strip(nullptr).Accented(true).Edge(FLinearColor::Red)[SNullWidget::NullWidget];
	const TSharedRef<SEIArenaImage> Image = SNew(SEIArenaImage).Brush(FCoreStyle::Get().GetBrush("WhiteBrush"));
	const auto Check = [&](const TCHAR* Name, const auto& Widget)
	{
		TestTrue(FString::Printf(TEXT("%s paints when shown"), Name), Count(Widget, 1.0f) > 0);
		// Before: the same elements at full strength.
		TestEqual(FString::Printf(TEXT("%s paints nothing while the rail settles at opacity 0"), Name), Count(Widget, 0.0f), 0);
	};
	Check(TEXT("the framed panel"), *Framed);
	Check(TEXT("the accented panel"), *Accented);
	Check(TEXT("an image"), *Image);
	return !HasAnyErrors();
}
#endif
