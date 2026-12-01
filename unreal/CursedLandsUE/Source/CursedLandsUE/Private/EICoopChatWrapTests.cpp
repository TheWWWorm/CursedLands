#if WITH_DEV_AUTOMATION_TESTS
// AUD-3868a0b: chat rows wrapped at the original 780 units while paint moved their left edge right of the unit panel,
// so on a 4:3 or narrow window a full row ran off the view, and a notice was one unwrapped row. The rows now wrap to
// the width left of the view there (ei::netmenu::chatWrapWidth), notices included.
#include "EINetworkPanel.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopChatWrapTest, "CursedLands.Coop.ChatWrapsToTheView",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopChatWrapTest::RunTest(const FString& Parameters)
{
	const TSharedRef<SEICoopOverlay> Overlay = SNew(SEICoopOverlay);
	FString Long;
	for (int32 I = 0; I < 24; ++I) Long += TEXT("hello there ");
	const auto Check = [&](const TCHAR* View, const FVector2D& Size, float Width)
	{
		Overlay->Clear();
		Overlay->FitTo(Size);
		TestTrue(FString::Printf(TEXT("%s wraps at %.1f units"), View, Overlay->RowWidth()), FMath::IsNearlyEqual(Overlay->RowWidth(), Width, 0.2f));
		Overlay->AddChat(0, TEXT("Kel"), Long);
		Overlay->AddNotice(Long);
		const int32 Rows = Overlay->Lines();
		TestTrue(FString::Printf(TEXT("%s: the chat line and the notice both wrap (%d rows)"), View, Rows), Rows >= 4);
		for (int32 I = 0; I < Rows; ++I)
		{
			const float W = SEICoopOverlay::MeasureRow(Overlay->Row(I));
			TestTrue(FString::Printf(TEXT("%s row %d fits (%.1f of %.1f; before: up to 780)"), View, I, W, Overlay->RowWidth()), W <= Overlay->RowWidth() + 0.5f);
		}
	};
	Check(TEXT("800x600"), FVector2D(800, 600), 600.0f);
	Check(TEXT("360x800"), FVector2D(360, 800), 227.0f);
	Check(TEXT("3840x2160"), FVector2D(3840, 2160), 780.0f);
	return !HasAnyErrors();
}
#endif
