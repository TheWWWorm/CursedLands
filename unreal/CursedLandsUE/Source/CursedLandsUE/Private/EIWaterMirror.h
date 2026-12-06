#pragma once
// game/fx/water_reflection.gd: Mirror water reflects one plane, the nearest visible liquid
// level around the camera (ei::watermirror::selectPlane), through the engine's planar
// reflection (r.AllowGlobalClipPlane clips what lies under it). Natural keeps the water
// material's translucency screen-space reflections; Off neither. Spawned by the map with
// its water; it follows gfx_water_reflections each frame and rescans every 0.125 s.
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIWaterMirror.generated.h"

class AEIMapActor;
class APlayerController;
class FViewport;
class UPlanarReflectionComponent;

UCLASS(NotPlaceable, Transient)
class AEIWaterMirror : public AActor
{
	GENERATED_BODY()
public:
	AEIWaterMirror();
	virtual void Tick(float DeltaSeconds) override;
	TWeakObjectPtr<AEIMapActor> Map;
	UPROPERTY() TObjectPtr<UPlanarReflectionComponent> Planar;
	// What it shows now (smoke reports): 0 Off, 1 Natural, 2 Mirror, 3 Ray traced; the plane (EI m, -inf none).
	int32 Style = 0;
	float Plane = -INFINITY;
	bool bMirrorShown = false;
	int32 Scans = 0;
	// The view and projection the local player renders through Viewport (its size and aspect-axis rule), as
	// water_reflection.gd reads the live camera's frustum. AUD-497a430: the scan rebuilt the projection from the
	// camera record's fixed 16:9 aspect, so at 21:9 it missed a visible pool and at 4:3 took one off screen.
	static bool RenderedViewProjection(APlayerController* PC, FViewport* Viewport, FMatrix& OutViewProj, FMatrix* OutProj = nullptr);
	// Puts the planar reflection on the plane (EI m) under the eye (cm) and scales it so that its reach
	// (ei::watermirror::reach) covers a map of MapSizeM metres. CL-486: at scale 1 the engine's reflection stopped
	// 20 m from the eye along x and y, a straight-edged square on the sea.
	static void Place(UPlanarReflectionComponent* Planar, const FVector& EyeCm, float PlaneM, const FVector2D& MapSizeM);
	// AUD-4315231 (water_reflection.gd's level invalidation): a script moved a liquid; the next frame scans again
	// instead of keeping the old plane until the poll is due. AEIMapActor::FlushWaterRebuild calls it.
	void LevelsChanged() { Poll = 0.0f; bRescan = true; }
	// AUD-a510004 (water_reflection.gd's cache key): polls that found the same view over the same water and kept
	// the plane instead of scanning again.
	int32 KeptScans = 0;
private:
	float Poll = 0.0f;
	bool bRescan = true;  // the water or the style changed: the next poll scans whatever the view
	FMatrix LastViewProj = FMatrix::Identity;
};
