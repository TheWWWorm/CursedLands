#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraTypes.h"
#include "Engine/EngineTypes.h"

class APlayerController;

// The half-angle tangents of a seat's view as the renderer projects it: ULocalPlayer's aspect-ratio axis constraint
// (the default keeps the vertical FOV of the camera's own aspect) applied to the viewport. The horizontal FOV over the
// viewport's aspect is right only for the "keep X" constraint (AUD-ff2106b: snowflakes 3.95 times their size on a
// portrait screen, 0.744 on an ultrawide one).
namespace EIViewTangents
{
// For a view rectangle of Size under the constraint.
CURSEDLANDSUE_API void For(const FMinimalViewInfo& View, EAspectRatioAxisConstraint Axis, FIntPoint Size, double& TanX, double& TanY);
// For the player's own viewport; without a local player or viewport, the FOV over the view's aspect.
CURSEDLANDSUE_API void ForPlayer(const APlayerController* PC, const FMinimalViewInfo& View, double& TanX, double& TanY);
// unit.near_screen (a VisibleOnScreenNotifier3D over the body, a metre beyond its height): a body of RadiusCm and
// HalfHeightCm round CentreCm meets the view of those tangents (ei::ambient::inView). The ambient threats
// (AUD-49cc5c0) and the wading contacts (AUD-54bf0fd) count only such units, as Godot's do.
CURSEDLANDSUE_API bool NearView(const FMinimalViewInfo& View, double TanX, double TanY, const FVector& CentreCm, double RadiusCm, double HalfHeightCm);
}
