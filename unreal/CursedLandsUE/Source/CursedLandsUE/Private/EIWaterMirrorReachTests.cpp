#if WITH_DEV_AUTOMATION_TESTS
// CL-486: Unreal's planar reflection fades out 20 m from its component along x and y, times the component's scale
// (FPlanarReflectionSceneProxy::UpdateTransform: the axis length x its 2000 cm MeshExtent; PlanarReflectionShared.ush
// ComputePlanarReflections: saturate((reach - |distance along the axis|) / fade)). The mirror followed the eye at scale
// 1, so the sea farther than 20 m from the camera on either axis lost the reflection in a straight-edged square.
// AEIWaterMirror::Place now scales it to reach every point of the map (and its fog band) from any eye on the map.
#include "Components/PlanarReflectionComponent.h"
#include "EIWaterMirror.h"
#include "Misc/AutomationTest.h"

namespace
{
// ComputePlanarReflections' x and y fades at a world point (cm), as the scene proxy sets them up from the component.
float AxisFade(const UPlanarReflectionComponent* Planar, const FVector& Point)
{
	constexpr double MeshExtent = 2000.0;  // FPlanarReflectionSceneProxy::UpdateTransform
	const FMatrix M = Planar->GetComponentTransform().ToMatrixWithScale();
	const FVector Origin = M.TransformPosition(FVector::ZeroVector);
	const double Rate = 1.0 / FMath::Max(Planar->DistanceFromPlaneFadeoutEnd - Planar->DistanceFromPlaneFadeoutStart, UE_DELTA);
	double Fade = 1.0;
	for (const FVector Local : {FVector(1, 0, 0), FVector(0, 1, 0)})
	{
		const FVector Axis = M.TransformVector(Local);
		const double Reach = Axis.Size() * MeshExtent;
		Fade *= FMath::Clamp((Reach - FMath::Abs((Point - Origin) | Axis.GetSafeNormal())) * Rate, 0.0, 1.0);
	}
	return float(Fade);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterMirrorReachTest, "CursedLands.Campaign.Water.MirrorReachesWholeMap",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWaterMirrorReachTest::RunTest(const FString& Parameters)
{
	const FVector2D Map(192.0, 192.0);  // zone1, where the report's sea edge was
	const float PlaneM = 0.5f;
	UPlanarReflectionComponent* Planar = NewObject<UPlanarReflectionComponent>(GetTransientPackage());
	Planar->DistanceFromPlaneFadeoutStart = 30.0f;
	Planar->DistanceFromPlaneFadeoutEnd = 60.0f;
	// EI (x east, y north, m) to Unreal (cm, y south).
	const auto At = [PlaneM](double X, double Y) { return FVector(X * 100.0, -Y * 100.0, double(PlaneM) * 100.0); };
	// The eye over the four corners and the middle (12 m up), the sea out to the rim fog's end 16 m past the map.
	for (const FVector2D Eye : {FVector2D(20, 20), FVector2D(20, 172), FVector2D(172, 20), FVector2D(172, 172), FVector2D(96, 96)})
	{
		AEIWaterMirror::Place(Planar, At(Eye.X, Eye.Y) + FVector(0, 0, 1200), PlaneM, Map);
		TestEqual(TEXT("the mirror lies on the plane under the eye"), Planar->GetComponentLocation(), At(Eye.X, Eye.Y));
		for (const FVector2D Water : {FVector2D(-16, -16), FVector2D(-16, 208), FVector2D(208, -16), FVector2D(208, 208), FVector2D(96, -16), FVector2D(0, 96)})
			TestEqual(FString::Printf(TEXT("eye %.0f,%.0f: the mirror reaches the water at %.0f,%.0f"), Eye.X, Eye.Y, Water.X, Water.Y),
				AxisFade(Planar, At(Water.X, Water.Y)), 1.0f);
		// The plane-distance fade keeps its own rate: z is not scaled.
		TestEqual(TEXT("the plane's z scale stays 1"), Planar->GetComponentScale().Z, 1.0);
	}
	// Before: the engine's own 20 m around the eye; the sea 40 m out was left without the mirror.
	Planar->SetWorldScale3D(FVector::OneVector);
	Planar->SetWorldLocation(At(20, 20));
	TestEqual(TEXT("at scale 1 the reflection stops 20 m from the eye"), AxisFade(Planar, At(60, 20)), 0.0f);
	return !HasAnyErrors();
}
#endif
