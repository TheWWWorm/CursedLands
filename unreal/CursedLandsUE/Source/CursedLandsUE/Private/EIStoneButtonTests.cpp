#if WITH_DEV_AUTOMATION_TESTS
// AUD-eaa4dce: the stone button clicked on a right-button release inside it while the left press was still held, and
// after being disabled between press and release. SButton clicks only on an enabled left release.
#include "EIStoneButton.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStoneButtonReleaseTest, "CursedLands.Menu.StoneButtonClicksOnItsOwnRelease",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIStoneButtonReleaseTest::RunTest(const FString& Parameters)
{
	int32 Clicks = 0;
	const TSharedRef<SEIStoneButton> Button = SNew(SEIStoneButton)
		.Text(FString(TEXT("Apply"))).Pixels(FVector2D(120.0, 40.0)).Scale(1.0f)
		.OnClicked(FSimpleDelegate::CreateLambda([&Clicks] { ++Clicks; }));
	const FGeometry G = FGeometry::MakeRoot(FVector2f(120.0f, 40.0f), FSlateLayoutTransform());
	const FVector2D Inside(60.0, 20.0), Outside(500.0, 500.0);
	const auto Pointer = [](const FVector2D& At, const FKey& Effecting, bool bHeld)
	{
		TSet<FKey> Held;
		if (bHeld) Held.Add(Effecting);
		return FPointerEvent(0, At, At, Held, Effecting, 0.0f, FModifierKeysState());
	};
	const auto Down = [&](const FKey& K, const FVector2D& At) { return Button->OnMouseButtonDown(G, Pointer(At, K, true)); };
	const auto Up = [&](const FKey& K, const FVector2D& At) { return Button->OnMouseButtonUp(G, Pointer(At, K, false)); };

	// A plain left click.
	Down(EKeys::LeftMouseButton, Inside);
	Up(EKeys::LeftMouseButton, Inside);
	TestEqual(TEXT("a left press and release inside clicks once"), Clicks, 1);

	// Left held, right released inside: no click (before: the release of ANY button clicked).
	Down(EKeys::LeftMouseButton, Inside);
	Up(EKeys::RightMouseButton, Inside);
	TestEqual(TEXT("a right release does not click the held button (before: 2)"), Clicks, 1);
	Up(EKeys::LeftMouseButton, Inside);
	TestEqual(TEXT("the left release still completes the press"), Clicks, 2);

	// Disabled between press and release: no click (before: 3).
	Down(EKeys::LeftMouseButton, Inside);
	Button->SetEnabled(false);
	Up(EKeys::LeftMouseButton, Inside);
	TestEqual(TEXT("a button disabled during the press does not click"), Clicks, 2);
	TestFalse(TEXT("a disabled button takes no new press"), Down(EKeys::LeftMouseButton, Inside).IsEventHandled());
	Button->SetEnabled(true);

	// Released outside, a right press, and a release with no press: all quiet.
	Down(EKeys::LeftMouseButton, Inside);
	Up(EKeys::LeftMouseButton, Outside);
	TestFalse(TEXT("a right press is not taken"), Down(EKeys::RightMouseButton, Inside).IsEventHandled());
	Up(EKeys::LeftMouseButton, Inside);
	TestEqual(TEXT("no click for a release outside or without a press"), Clicks, 2);
	return !HasAnyErrors();
}
#endif
