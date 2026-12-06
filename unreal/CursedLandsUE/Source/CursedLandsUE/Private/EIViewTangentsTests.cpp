#if WITH_DEV_AUTOMATION_TESTS
// AUD-ff2106b: the snow turned its clip-space flake offsets into world offsets with the horizontal FOV over the
// viewport's aspect. Unreal's default camera keeps its vertical FOV (the one of the camera's own aspect), so on a
// portrait 360 x 800 screen the flakes were 3.95 times their size and on a 3440 x 1440 one 0.744 times; 2560 x 1440
// matched. The rain actor (and the ambient threat view) now read the tangents of the renderer's own projection.
#include "EIViewTangents.h"
#include "SceneView.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIViewTangentsTest, "CursedLands.Rendering.Weather.SnowFlakesKeepTheirSize",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIViewTangentsTest::RunTest(const FString& Parameters)
{
	FMinimalViewInfo View;
	View.FOV = 90.0f;  // horizontal, at the camera's own 16:9
	View.AspectRatio = 16.0f / 9.0f;
	View.Location = FVector::ZeroVector;
	View.Rotation = FRotator::ZeroRotator;
	const double TanY0 = 1.0 / (16.0 / 9.0);  // the kept vertical half-angle tangent
	for (const FIntPoint Size : {FIntPoint(360, 800), FIntPoint(2560, 1440), FIntPoint(3440, 1440)})
	{
		double TanX = 0.0, TanY = 0.0;
		EIViewTangents::For(View, AspectRatio_MaintainYFOV, Size, TanX, TanY);
		const double Aspect = double(Size.X) / double(Size.Y);
		const double OldX = 1.0, OldY = 1.0 / Aspect;  // the earlier rule: tan(FOV / 2), over the viewport's aspect
		AddInfo(FString::Printf(TEXT("%d x %d: tangents %.4f %.4f (before %.4f %.4f: flakes %.3f times their size)"),
			Size.X, Size.Y, TanX, TanY, OldX, OldY, OldY / TanY));
		TestTrue(*FString::Printf(TEXT("%d x %d: the vertical tangent the camera keeps"), Size.X, Size.Y), FMath::IsNearlyEqual(TanY, TanY0, 1e-4));
		TestTrue(*FString::Printf(TEXT("%d x %d: the horizontal one from the screen"), Size.X, Size.Y), FMath::IsNearlyEqual(TanX, TanY0 * Aspect, 1e-4));

		// A flake corner offset by 0.1 of the screen's half-width and half-height at 10 m lands there on screen.
		FSceneViewProjectionData Projection;
		const FIntRect Rect(0, 0, Size.X, Size.Y);
		Projection.SetViewRectangle(Rect);
		Projection.ViewOrigin = View.Location;
		Projection.ViewRotationMatrix = FInverseRotationMatrix(View.Rotation) * FMatrix(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
		FMinimalViewInfo Info = View;
		FMinimalViewInfo::CalculateProjectionMatrixGivenViewRectangle(Info, AspectRatio_MaintainYFOV, Rect, Projection);
		const FVector Corner = FVector(1000.0, 0.0, 0.0) + FVector(0.0, 1.0, 0.0) * (TanX * 1000.0 * 0.1) + FVector(0.0, 0.0, 1.0) * (TanY * 1000.0 * 0.1);
		const FVector4 Clip = Projection.ComputeViewProjectionMatrix().TransformFVector4(FVector4(Corner, 1.0));
		TestTrue(*FString::Printf(TEXT("%d x %d: the flake's width on screen"), Size.X, Size.Y), FMath::IsNearlyEqual(Clip.X / Clip.W, 0.1, 1e-4));
		TestTrue(*FString::Printf(TEXT("%d x %d: and height"), Size.X, Size.Y), FMath::IsNearlyEqual(Clip.Y / Clip.W, 0.1, 1e-4));
	}
	// With "keep X" the horizontal FOV holds, as before.
	double TanX = 0.0, TanY = 0.0;
	EIViewTangents::For(View, AspectRatio_MaintainXFOV, FIntPoint(360, 800), TanX, TanY);
	TestTrue(TEXT("keep X: tan(FOV / 2) across"), FMath::IsNearlyEqual(TanX, 1.0, 1e-4) && FMath::IsNearlyEqual(TanY, 800.0 / 360.0, 1e-4));
	return !HasAnyErrors();
}
#endif
