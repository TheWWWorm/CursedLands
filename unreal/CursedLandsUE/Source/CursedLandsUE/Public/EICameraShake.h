#pragma once

#include "CoreMinimal.h"
#include "Camera/CameraModifier.h"
#include "EIFormats_gfx.h"
#include "EICameraShake.generated.h"

// The original camera shakes (camera_rig.gd shake / _shake_tick;
// ei::gfx::advanceShakes) as a camera modifier: the summed lift raises the
// view each frame. Lightning blasts, the mushroom cloud and heavy monsters'
// steps (prototype detonation) ask for them.
UCLASS()
class CURSEDLANDSUE_API UEICameraShakeModifier : public UCameraModifier
{
	GENERATED_BODY()

public:
	// shake_at: at EI xy (metres), p2 the duration in seconds, amp metres,
	// decay per 55 ms tick; ignored 20 m or more from the camera's focus.
	static bool ShakeAt(const UObject* WorldContext, float X, float Y, float P2, float Amp, float Decay);

	virtual bool ModifyCamera(float DeltaTime, FMinimalViewInfo& InOutPOV) override;

	// AUD-ad8cea1: a direct view (first person or over the shoulder, the host's unit or a guest's replica) takes no
	// shake: camera_rig.gd _process hands the view to direct_control.gd before _shake_tick, so the eye stays clear of
	// walls and the aim stays still, and pending shakes keep their age until the view is released.
	static bool ShakesView(const APawn* View);
	// The lift (metres) this frame for the seat's view, advancing the shakes only while they move it.
	float Advance(const APawn* View, float DeltaTime);
	bool AddShake(float Distance, float P2, float Amp, float Decay);
	int32 Pending() const { return int32(Shakes.size()); }

	// Smoke counters: shakes started and the largest lift (metres).
	int32 Started = 0;
	float PeakLift = 0.0f;

private:
	std::vector<ei::gfx::CameraShake> Shakes;
};
