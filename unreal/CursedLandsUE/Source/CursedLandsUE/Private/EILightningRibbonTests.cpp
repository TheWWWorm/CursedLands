#if WITH_DEV_AUTOMATION_TESTS
// AUD-c43a73a: the lightning ribbons were widened along a world-space side (the cross product with the ray to the
// eye), which off-axis also changes the projected depth: a vertical bolt 20 m ahead and 20 m to the side of a 90-degree
// view drew 41% wider than the same bolt at the centre. lightning.gd ribbon (the original 00502ac0) projects the
// centreline, offsets it across its screen tangent by width x 15 x RHW pixels and lifts both edges back at the point's
// own depth. AEILightning::RibbonEdges does that; this measures the edges in pixels.
#include "EILightning.h"
#include "EIFormats_lightning.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILightningRibbonTest, "CursedLands.Rendering.Weather.LightningKeepsItsPixelWidth",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILightningRibbonTest::RunTest(const FString& Parameters)
{
	const FVector Eye(0.0);
	const FRotator Rotation(0.0);  // looking down +X, right +Y, up +Z
	const FVector2D Viewport(1280.0, 720.0);
	const double TanX = 1.0, TanY = 720.0 / 1280.0;  // a 90-degree horizontal view
	const auto Pixel = [&](const FVector& P) {
		return FVector2D(640.0 * (1.0 + P.Y / (P.X * TanX)), 360.0 * (1.0 - P.Z / (P.X * TanY)));
	};
	const double Width = 1.0;
	// The original's half-width at 20 m, in pixels.
	const double Want = ei::lightning::halfWidthPixels(Width, 20.0) * 2.0;

	// A vertical bolt at the given offset, 20 m deep: its strip's width at the middle point, in pixels.
	const auto Measure = [&](const TArray<FVector>& Points, int32 At, double& Depth0, double& Depth1) {
		TArray<FVector> Edges;
		AEILightning::RibbonEdges(Eye, Rotation, TanX, TanY, Viewport, Points, Width, Edges);
		if (Edges.Num() != Points.Num() * 2) return -1.0;
		Depth0 = Edges[At * 2].X;
		Depth1 = Edges[At * 2 + 1].X;
		return FVector2D::Distance(Pixel(Edges[At * 2]), Pixel(Edges[At * 2 + 1]));
	};
	double D0 = 0.0, D1 = 0.0;
	const double Centre = Measure({FVector(2000.0, 0.0, -300.0), FVector(2000.0, 0.0, 0.0), FVector(2000.0, 0.0, 300.0)}, 1, D0, D1);
	TestTrue(TEXT("the centre bolt's edges stay at its depth"), FMath::IsNearlyEqual(D0, 2000.0, 0.01) && FMath::IsNearlyEqual(D1, 2000.0, 0.01));
	const double Side = Measure({FVector(2000.0, 2000.0, -300.0), FVector(2000.0, 2000.0, 0.0), FVector(2000.0, 2000.0, 300.0)}, 1, D0, D1);
	AddInfo(FString::Printf(TEXT("centre %.3f px, 45 degrees aside %.3f px, the original %.3f px"), Centre, Side, Want));
	TestTrue(TEXT("the centre bolt is the original's width"), FMath::IsNearlyEqual(Centre, Want, Want * 0.01));
	TestTrue(TEXT("the bolt aside is as wide (before: 41% wider)"), FMath::IsNearlyEqual(Side, Want, Want * 0.01));
	TestTrue(TEXT("and its edges stay at its depth"), FMath::IsNearlyEqual(D0, 2000.0, 0.01) && FMath::IsNearlyEqual(D1, 2000.0, 0.01));

	// A diagonal bolt near the frame's corner, 15 m to 25 m deep: each point's width across its screen tangent is the
	// original's at that point's depth.
	const TArray<FVector> Diagonal{FVector(1500.0, 1300.0, 600.0), FVector(2000.0, 1700.0, 900.0), FVector(2500.0, 2300.0, 1100.0)};
	TArray<FVector> Edges;
	AEILightning::RibbonEdges(Eye, Rotation, TanX, TanY, Viewport, Diagonal, Width, Edges);
	if (!TestEqual(TEXT("two edges a point"), Edges.Num(), 6)) return false;
	for (int32 I = 0; I < 3; ++I)
	{
		const FVector2D Tangent = (Pixel(Diagonal[FMath::Min(I + 1, 2)]) - Pixel(Diagonal[FMath::Max(I - 1, 0)])).GetSafeNormal();
		const FVector2D Across = Pixel(Edges[I * 2 + 1]) - Pixel(Edges[I * 2]);
		const double Expect = ei::lightning::halfWidthPixels(Width, Diagonal[I].X / 100.0) * 2.0;
		AddInfo(FString::Printf(TEXT("diagonal point %d: %.3f px, the original %.3f px"), I, Across.Size(), Expect));
		TestTrue(FString::Printf(TEXT("diagonal point %d keeps the original width"), I), FMath::IsNearlyEqual(Across.Size(), Expect, Expect * 0.01));
		TestTrue(FString::Printf(TEXT("diagonal point %d is offset across its screen tangent"), I),
			FMath::Abs(FVector2D::DotProduct(Across.GetSafeNormal(), Tangent)) < 1e-3);
		TestTrue(FString::Printf(TEXT("diagonal point %d keeps its depth"), I),
			FMath::IsNearlyEqual(Edges[I * 2].X, Diagonal[I].X, 0.01) && FMath::IsNearlyEqual(Edges[I * 2 + 1].X, Diagonal[I].X, 0.01));
	}

	// A bolt through the eye's plane keeps the world-space side: two finite edges a point.
	Edges.Reset();
	AEILightning::RibbonEdges(Eye, Rotation, TanX, TanY, Viewport, {FVector(-500.0, 100.0, 0.0), FVector(500.0, 100.0, 0.0)}, Width, Edges);
	TestTrue(TEXT("a bolt behind the eye still has its edges"), Edges.Num() == 4 && !Edges[0].ContainsNaN() && !Edges[3].ContainsNaN());

	// CL-550: the Arena's camera is orthographic, and EIViewTangents then gives its half extents in cm (1 / P[0][0]),
	// not tangents. Taken as tangents, a storm item's bolt 20 m deep was lifted 2000 times too wide: a white sheet over
	// the board with a straight edge. In an orthographic view a pixel is OrthoHalfW / HalfW cm at every depth; the
	// strip keeps the width lightning.gd's camera project/unproject gives it (the view depth's RHW).
	const double OrthoHalfW = 1500.0, OrthoHalfH = OrthoHalfW * 720.0 / 1280.0;
	const auto OrthoPixel = [&](const FVector& P) {
		return FVector2D(640.0 * (1.0 + P.Y / OrthoHalfW), 360.0 * (1.0 - P.Z / OrthoHalfH));
	};
	const TArray<FVector> Storm{FVector(2000.0, 600.0, -300.0), FVector(2000.0, 650.0, 0.0), FVector(2000.0, 600.0, 300.0)};
	Edges.Reset();
	AEILightning::RibbonEdges(Eye, Rotation, OrthoHalfW, OrthoHalfH, Viewport, Storm, Width, Edges, true);
	if (!TestEqual(TEXT("two edges a point in an orthographic view"), Edges.Num(), 6)) return false;
	for (int32 I = 0; I < 3; ++I)
	{
		const FVector2D Tangent = (OrthoPixel(Storm[FMath::Min(I + 1, 2)]) - OrthoPixel(Storm[FMath::Max(I - 1, 0)])).GetSafeNormal();
		const FVector2D Across = OrthoPixel(Edges[I * 2 + 1]) - OrthoPixel(Edges[I * 2]);
		const FVector2D Centre2 = (OrthoPixel(Edges[I * 2]) + OrthoPixel(Edges[I * 2 + 1])) * 0.5;
		AddInfo(FString::Printf(TEXT("orthographic point %d: %.3f px (%.1f cm), the original %.3f px"), I, Across.Size(),
			FVector::Distance(Edges[I * 2], Edges[I * 2 + 1]), Want));
		TestTrue(FString::Printf(TEXT("orthographic point %d keeps the original width (before: 2000 times wider)"), I),
			FMath::IsNearlyEqual(Across.Size(), Want, Want * 0.01));
		TestTrue(FString::Printf(TEXT("orthographic point %d stays on the bolt"), I), FVector2D::Distance(Centre2, OrthoPixel(Storm[I])) < 0.01);
		TestTrue(FString::Printf(TEXT("orthographic point %d is offset across its screen tangent"), I),
			FMath::Abs(FVector2D::DotProduct(Across.GetSafeNormal(), Tangent)) < 1e-3);
		TestTrue(FString::Printf(TEXT("orthographic point %d keeps its depth"), I),
			FMath::IsNearlyEqual(Edges[I * 2].X, 2000.0, 0.01) && FMath::IsNearlyEqual(Edges[I * 2 + 1].X, 2000.0, 0.01));
	}
	// A bolt at the orthographic eye's plane keeps the width of a pixel strip at 1 m (~70 px), not ~160 m as with the
	// half extent taken for a tangent.
	Edges.Reset();
	AEILightning::RibbonEdges(Eye, Rotation, OrthoHalfW, OrthoHalfH, Viewport, {FVector(0.0, 100.0, 0.0), FVector(500.0, 100.0, 300.0)}, Width, Edges, true);
	AddInfo(FString::Printf(TEXT("orthographic bolt at the eye: %.1f cm"), Edges.Num() == 4 ? FVector::Distance(Edges[0], Edges[1]) : -1.0));
	TestTrue(TEXT("an orthographic bolt at the eye has narrow edges"), Edges.Num() == 4 && FVector::Distance(Edges[0], Edges[1]) < OrthoHalfW / 640.0 * 100.0);
	return !HasAnyErrors();
}
#endif
