#if WITH_DEV_AUTOMATION_TESTS
// GH-300: on a 21:9 display the main menu's boards answered the pointer well below where they were drawn. The menu
// camera's FOV was the horizontal angle for the window's aspect, but the engine's MaintainYFOV reads it at the
// camera's own AspectRatio (16:9 by default), so the drawn vertical angle grew past the original's, which the board
// hit areas (menus.reg in 800 x 600, ei::menu::to800) assume. The view is now the original's vertical angle at every
// window shape, under either axis constraint.
#include "Camera/CameraComponent.h"
#include "EIMenuGameMode.h"
#include "EIViewTangents.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMenuWideViewTest, "CursedLands.Menu.WideWindowKeepsTheBoardsView",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMenuWideViewTest::RunTest(const FString& Parameters)
{
	UCameraComponent* View = NewObject<UCameraComponent>();
	View->bConstrainAspectRatio = false;
	const double Want = FMath::Tan(FMath::DegreesToRadians(double(AEIMenuGameMode::MenuVerticalFovDegrees())) * 0.5);
	const FIntPoint Windows[] = {{1920, 1080}, {2560, 1080}, {3440, 1440}, {5120, 1440}, {1600, 1200}, {1280, 1024}};
	for (const FIntPoint& Size : Windows)
	{
		AEIMenuGameMode::SetMenuView(*View, Size.X, Size.Y);
		FMinimalViewInfo Info;
		View->GetCameraView(0.0f, Info);
		for (const EAspectRatioAxisConstraint Axis : {AspectRatio_MaintainYFOV, AspectRatio_MaintainXFOV, AspectRatio_MajorAxisFOV})
		{
			double TanX = 0.0, TanY = 0.0;
			EIViewTangents::For(Info, Axis, Size, TanX, TanY);
			TestTrue(FString::Printf(TEXT("%dx%d axis %d: the original's vertical angle (%.4f, want %.4f)"), Size.X, Size.Y, int32(Axis), TanY, Want),
				FMath::IsNearlyEqual(TanY, Want, 1e-3));
			TestTrue(FString::Printf(TEXT("%dx%d axis %d: square pixels"), Size.X, Size.Y, int32(Axis)),
				FMath::IsNearlyEqual(TanX / TanY, double(Size.X) / double(Size.Y), 1e-3));
		}
	}
	return !HasAnyErrors();
}
#endif
