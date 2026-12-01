#if WITH_DEV_AUTOMATION_TESTS
// AUD-497a430: the mirror's plane scan rebuilt its projection from the camera record, whose aspect is a fixed 16:9,
// while the local player renders through the viewport's own size. The scan now takes the rendered projection
// (AEIWaterMirror::RenderedViewProjection), so a 21:9 or 4:3 window selects against what is on screen.
#include "DummyViewport.h"
#include "EIWaterMirror.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"

namespace
{
// A window of the given size, no client.
struct FSizedViewport : FDummyViewport
{
	explicit FSizedViewport(FIntPoint Size) {SetInitialSize(Size);}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterMirrorAspectTest, "CursedLands.Campaign.Water.MirrorScanUsesViewportAspect",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWaterMirrorAspectTest::RunTest(const FString& Parameters)
{
	APlayerController* PC = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* World = Context.World(); World && World->IsGameWorld() && World->GetFirstPlayerController()
				&& World->GetFirstPlayerController()->GetLocalPlayer() && World->GetFirstPlayerController()->PlayerCameraManager)
			{
				PC = World->GetFirstPlayerController();
				break;
			}
	if (!TestNotNull(TEXT("a local player with a camera"), PC)) return false;
	const FMinimalViewInfo View = PC->PlayerCameraManager->GetCameraCacheView();
	if (!TestTrue(TEXT("a perspective view"), View.ProjectionMode == ECameraProjectionMode::Perspective)) return false;
	FMatrix ViewM, Recorded, RecordedViewProj;
	UGameplayStatics::GetViewProjectionMatrix(View, ViewM, Recorded, RecordedViewProj);
	const auto Aspect = [](const FMatrix& Proj) {return Proj.M[1][1] / Proj.M[0][0];};
	for (const FIntPoint Size : {FIntPoint(2520, 1080), FIntPoint(1600, 1200), FIntPoint(1920, 1080)})
	{
		FSizedViewport Viewport(Size);
		FMatrix ViewProj, Proj;
		const FString Name = FString::Printf(TEXT("%dx%d"), Size.X, Size.Y);
		if (!TestTrue(Name + TEXT(": the rendered projection"), AEIWaterMirror::RenderedViewProjection(PC, &Viewport, ViewProj, &Proj))) continue;
		TestTrue(Name + TEXT(": the scan's aspect is the viewport's (before: the camera record's)"),
			FMath::IsNearlyEqual(Aspect(Proj), double(Size.X) / Size.Y, 1.e-3));
	}
	TestTrue(TEXT("the camera record's own aspect is not a 21:9 window's"), !FMath::IsNearlyEqual(Aspect(Recorded), 2520.0 / 1080.0, 1.e-3));
	return !HasAnyErrors();
}
#endif
