#if WITH_DEV_AUTOMATION_TESTS
// AUD-996feb8: the aimed-strike wheel computed its centre, radius and scale once at Open, so after the window shrank it
// drew and read the pointer with the old size's geometry (a wheel opened at the bottom right of 3840 x 2160 sat
// wholly off a 1280 x 720 window). PadWheel._geom derives them from the current size each draw and each hover; so does
// SEIAimWheel::Refit, with the anchor the wheel opened at.
#include "EIAimWheel.h"
#include "EIFormats_gamepad.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAimWheelResizeTest, "CursedLands.Campaign.AimWheel.FollowsResize",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIAimWheelResizeTest::RunTest(const FString& Parameters)
{
	TSharedRef<SEIAimWheel> Wheel = SNew(SEIAimWheel);
	Wheel->Open(3840, 2160, true, 3800.0f, 2100.0f, nullptr);
	const ei::pad::AimWheelGeom Big = Wheel->Geom();
	TestTrue(FString::Printf(TEXT("opened at the 4K corner (%.0f, %.0f)"), Big.x, Big.y), Big.x > 3000.0 && Big.y > 1400.0);
	Wheel->Refit(1280, 720);
	const ei::pad::AimWheelGeom Now = Wheel->Geom(), Want = ei::pad::aimWheelGeom(1280, 720, true, 3800, 2100);
	TestTrue(FString::Printf(TEXT("the shrunk window's centre (%.1f, %.1f; want %.1f, %.1f; before: the 4K one)"), Now.x, Now.y, Want.x, Want.y),
		FMath::IsNearlyEqual(Now.x, Want.x, 0.01) && FMath::IsNearlyEqual(Now.y, Want.y, 0.01));
	TestTrue(TEXT("and its radius"), FMath::IsNearlyEqual(Now.radius, Want.radius, 0.01) && Now.radius < Big.radius);
	TestTrue(FString::Printf(TEXT("the disc inside the window (%.0f + %.0f <= 1280)"), Now.x, Now.radius), Now.x + Now.radius <= 1280.0);
	// Hover reads the new geometry: just above the new centre, past the inner ring, is the Head sector (0).
	Wheel->Hover(float(Now.x), float(Now.y - Now.radius));
	TestEqual(TEXT("the pointer over the new Head sector picks it"), Wheel->Selected, 0);
	Wheel->Hover(float(Now.x), float(Now.y));
	TestEqual(TEXT("the new centre is the centre"), Wheel->Selected, -1);
	// A centred wheel stays centred.
	Wheel->Open(3840, 2160, false, 0.0f, 0.0f, nullptr);
	Wheel->Refit(1280, 720);
	TestTrue(TEXT("a centred wheel: the new window's middle"), FMath::IsNearlyEqual(Wheel->Geom().x, 640.0, 0.01));
	Wheel->Refit(0, 0);
	TestTrue(TEXT("no size: the geometry kept"), FMath::IsNearlyEqual(Wheel->Geom().x, 640.0, 0.01));
	return !HasAnyErrors();
}
#endif
