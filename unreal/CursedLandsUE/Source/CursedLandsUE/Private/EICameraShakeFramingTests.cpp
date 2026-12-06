#if WITH_DEV_AUTOMATION_TESTS
// AUD-60c3453: the shake lifted the eye along world Z and kept the rotation, so in the Modern style a 2 m lift at an
// 8 m orbit took the look-at point some 8.5 degrees off the centre of the view. camera_rig.gd rebuilds the Modern
// basis from the lifted eye to the look-at point; the Original style keeps its pose (the original adds the lift last).
#include "EICameraShake.h"
#include "Camera/CameraTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraShakeFramingTest, "CursedLands.Campaign.Camera.ModernShakeKeepsTheLookAt",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEICameraShakeFramingTest::RunTest(const FString& Parameters)
{
	// An 8 m orbit, 45 degrees down onto the point.
	const FVector LookAt(1000, -2000, 50);
	const FRotator Down(-45.0f, 30.0f, 0.0f);
	FMinimalViewInfo Start;
	Start.Rotation = Down;
	Start.Location = LookAt - Down.Vector() * 800.0f;
	const auto OffCentre = [&](const FMinimalViewInfo& V)
	{
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(V.Rotation.Vector(), (LookAt - V.Location).GetSafeNormal()), -1.0, 1.0)));
	};
	FMinimalViewInfo Modern = Start;
	UEICameraShakeModifier::ApplyLift(Modern, 200.0f, &LookAt);
	TestTrue(TEXT("Modern: the eye is lifted 2 m"), FMath::IsNearlyEqual(Modern.Location.Z, Start.Location.Z + 200.0, 0.01));
	TestTrue(FString::Printf(TEXT("Modern: the look-at point stays centred (%.2f degrees off; before about 8.5)"), OffCentre(Modern)), OffCentre(Modern) < 0.05);
	TestTrue(TEXT("Modern: the view pitches down further"), Modern.Rotation.Pitch < Down.Pitch - 5.0f);
	FMinimalViewInfo Original = Start;
	UEICameraShakeModifier::ApplyLift(Original, 200.0f, nullptr);
	TestTrue(TEXT("Original: the eye is lifted 2 m"), FMath::IsNearlyEqual(Original.Location.Z, Start.Location.Z + 200.0, 0.01));
	TestTrue(TEXT("Original: the rotation is its pose's"), Original.Rotation.Equals(Down, 0.001f));
	TestTrue(FString::Printf(TEXT("Original: the lift moves the framing as the original does (%.1f degrees)"), OffCentre(Original)), OffCentre(Original) > 5.0);
	FMinimalViewInfo Still = Start;
	UEICameraShakeModifier::ApplyLift(Still, 0.0f, &LookAt);
	TestTrue(TEXT("no lift: the view unchanged"), Still.Location.Equals(Start.Location) && Still.Rotation.Equals(Down, 0.001f));
	return !HasAnyErrors();
}
#endif
