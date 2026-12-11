#pragma once

#include "CoreMinimal.h"
#include "EIFormats_camera.h"
#include "EIFormats_controls.h"
#include "GameFramework/Pawn.h"
#include "EICameraPawn.generated.h"

class UCameraComponent;
class USpringArmComponent;
class AEIMapActor;
class AEIUnit;

// The campaign camera: the remake's Modern CameraRig style (ui/camera_rig.gd,
// option camera_style 1, the default) on a spring arm. The pawn is the look-at
// point on the terrain; the player pans, rotates, tilts and zooms it.
//  - 55 degree vertical FOV, distance 3..72 m (default 24 m, gfx_far_view).
//  - Pitch follows the zoom, 9 degrees close to 72 degrees far, plus the
//    player's tilt (+-20), and more pitch where terrain would hide the view.
//  - Pan speed 5 + 0.9 m/s per metre of distance, eased; wheel x0.85 a notch.
//  - Follows a unit until the player pans (cam_follow 1).
// One frame of CameraRig._process's input in the original style.
struct FEIOriginalCameraInput
{
	FVector2D Keys = FVector2D::ZeroVector;   // right, down: -1..1
	FVector2D Edge = FVector2D::ZeroVector;   // the screen edge scrolling
	FVector2D Drag = FVector2D::ZeroVector;   // the right drag's pixels this frame
	FVector2D Viewport = FVector2D::ZeroVector;
	float Zoom = 0.0f;                        // out positive
	bool bModifier = false;                   // Ctrl or Alt
	bool bDragging = false;
};

UCLASS()
class CURSEDLANDSUE_API AEICameraPawn : public APawn
{
	GENERATED_BODY()

public:
	AEICameraPawn();

	UPROPERTY(VisibleAnywhere, Category = "EI")
	TObjectPtr<USpringArmComponent> Arm;

	UPROPERTY(VisibleAnywhere, Category = "EI")
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(EditAnywhere, Category = "EI")
	float MinDistance = 300.0f;

	UPROPERTY(EditAnywhere, Category = "EI")
	float MaxDistance = 7200.0f;  // CameraRig._max_distance: follows gfx_far_view

	UPROPERTY(EditAnywhere, Category = "EI")
	float VerticalFOV = 55.0f;

	void SetMap(AEIMapActor* InMap) { Map = InMap; }
	// Option camera_style: 1 the modern camera, 0 the 2000 game's orbit camera.
	static bool ModernStyle();
	void ApplyTacticalInput(APlayerController& PC, FVector2D PanAxis, float TurnAxis,
        const TArray<FKey>& ZoomInKeys, const TArray<FKey>& ZoomOutKeys, bool bSelecting,
        FVector2D& LastMouse, bool& bHaveLastMouse);
	void SetOriginalInput(const FEIOriginalCameraInput& In) { Original = In; }
	// CameraRig.edge != ZERO: the pointer at a screen edge scrolls the original-style camera this frame.
	bool EdgeScrolling() const { return !Original.Edge.IsNearlyZero(); }
	float OriginalPitch() const { return OrigPitch; }
	// CameraRig.set_opening_view's angle (a village's first camera key, option
	// village_start_view): yaw and pitch from its back vector, the distance to its ground.
	void SetViewAngle(const FVector& Eye, const FVector& Back);
	// True while the local figure is seen from its own eyes (FirstPersonBody).
	static int32 HideEyeParts(const AActor* ViewTarget, TSet<FPrimitiveComponentId>& Hidden);
	bool IsEyeView() const { return EyeFigure.IsValid(); }
	// Held pan input (screen right, screen up), each -1..1.
	void SetPanInput(const FVector2D& Axis);
	void Zoom(float Notches);
	// Rotation keys: -1..1 held.
	void SetTurnInput(float Axis) { TurnInput = Axis; }
	float TurnInputNow() const { return TurnInput; }
	// Ctrl / Alt with the up and down keys: -1..1, positive tilts as a downward drag.
	void SetTiltInput(float Axis) { TiltInput = Axis; }
	// The zoom keys held (CameraRig._process_modern): > 0 in, over real seconds.
	void ZoomHeld(float Held, float Seconds);
	// Shift + middle drag: the look-at point moved at once; following ends.
	void PanBy(const FVector& Delta);
	// Session.village_move_limit: the look-at point stays in the circle (r 0: none).
	void SetLookLimit(const ei::controls::Circle& Circle) { LookLimit = Circle; }
	// Mouse drag in pixels: yaw and tilt applied directly.
	void Drag(const FVector2D& Pixels);
	// CameraRig.touch_gesture: two finger points before and after (screen pixels; a one-finger pan passes the same
	// point twice). The ground under their middle stays under it; the fingers' spread zooms and their turn turns the view.
	void TouchGesture(const APlayerController* PC, const FVector2D (&Before)[2], const FVector2D (&After)[2]);
	// What the gesture does (touch_gesture after its rays): the focus moved by Moved (Unreal cm) and kept on the map
	// and in a village's circle, in both styles (clamp_look_at(p, true)); the distance times Ratio (0: no pinch) in the
	// style's own range, the Original's soft minimum to its hard maximum; the yaw turned by Degrees (AUD-08f8a3d).
	void TouchApply(const FVector2D& Moved, float Ratio, float Degrees);
	void Focus(const FVector& Ground);
	bool ApplyZoneStartView(const FString& ZoneId, AActor* Leader);
	// CameraRig.follow: option cam_follow off centres without following.
	void Follow(AActor* Target);
	// Jumps to a distance (cm), clamped to the zoom range.
	void SetDistance(float Cm) { Distance = TargetDistance = FMath::Clamp(Cm, MinDistance, MaxDistance); }
	bool IsFollowing() const { return Followed != nullptr; }
	AActor* FollowedActor() const { return Followed; }
	// cam_follow off: a Follow centres once instead (Godot center_on).
	bool IsCentring() const { return bCentring; }
	FVector CentringGoal() const { return CentreGoal; }
	// Jumps to a view yaw (degrees, Unreal).
	void SetYaw(float Degrees) { Yaw = TargetYaw = Degrees; }
	// CameraRig.turn_north (the minimap's N, key N): the view jumps to look
	// north, along EI +y (the remake's yaw 0; Unreal yaw -90), and stops turning.
	void TurnNorth()
	{
		Yaw = TargetYaw = -90.0f;
		// Either style's turn stops (AUD-d9e950d: the Original's kept turning after the jump).
		TurnVelocity = 0.0f;
		OrigYawV = OrigYawT = 0.0f;
	}
	// camera_rig.gd _stop_velocities: pan, turn, pitch and zoom motion of both styles end (a shortcut's recall).
	void StopMotion()
	{
		PanVelocity = FVector2D::ZeroVector;
		TurnVelocity = 0.0f;
		OrigPanV = FVector2D::ZeroVector;
		OrigYawV = OrigPitchV = OrigZoomV = OrigYawT = OrigPitchT = 0.0f;
		Original.Drag = FVector2D::ZeroVector;
	}
	bool HasMotion() const
	{
		return !PanVelocity.IsNearlyZero() || TurnVelocity != 0.0f || !OrigPanV.IsNearlyZero() || OrigYawV != 0.0f
			|| OrigPitchV != 0.0f || OrigZoomV != 0.0f;
	}
	float ViewYaw() const { return Yaw; }
	// CameraRig.pose / set_pose (saves): the look-at point, the yaw and
	// distance it is heading for, the tilt; set_pose stops every motion.
	void GetPose(FVector& OutAt, float& OutYaw, float& OutDistance, float& OutTilt) const
	{
		OutAt = GetActorLocation();
		OutYaw = TargetYaw;
		OutDistance = TargetDistance;
		OutTilt = ModernStyle() ? Tilt : OrigPitch;
	}
	// CameraRig.view_slot's recall: the distance and tilt at once, the rest kept.
	void SetView(float InDistance, float InTilt)
	{
		Distance = TargetDistance = FMath::Clamp(InDistance, MinDistance, MaxDistance);
		Tilt = FMath::Clamp(InTilt, -20.0f, 20.0f);
		if (InTilt >= 20.0f) OrigPitch = FMath::Clamp(InTilt, ei::camera::MinPitch, ei::camera::MaxPitch);
	}
	// A style's own slot (ei::viewslots): the modern tilt or the original pitch, the other kept; every motion stops
	// (camera_rig.gd view_slot). The Original style's distance keeps its own hard limits (the field's 70 m, a
	// village's 30 m), not the Modern ceiling (AUD-d9e950d: a stored 80 m view came back at 45 or 72 m).
	void SetStyleView(float InDistance, float InAngle, bool bModern)
	{
		const ei::camera::DistanceLimits& L = ei::camera::distanceLimits(LookLimit.r > 0.0f);
		Distance = TargetDistance = bModern ? FMath::Clamp(InDistance, MinDistance, MaxDistance)
			: FMath::Clamp(InDistance, L.minLimit * 100.0f, L.maxLimit * 100.0f);
		StopMotion();
		if (bModern) Tilt = FMath::Clamp(InAngle, -20.0f, 20.0f);
		else OrigPitch = FMath::Clamp(InAngle, ei::camera::MinPitch, ei::camera::MaxPitch);
	}
	// The save's one angle is a modern tilt (-20..20) or an original pitch (30..60, older and test saves down to
	// just over 20): above the tilt's limit it is the pitch, so a modern view saved at its +20 limit stays a tilt
	// (AUD-d8be977: 20 read as a pitch).
	static bool SavedAngleIsPitch(float Angle) { return Angle > 20.0f; }
	// A saved pose was put back: the first tick keeps it (no style start), and converts it only when the saved
	// record's style differs from the current one (AUD-c315013).
	void MarkPoseRestored(float SavedTilt)
	{
		bStyleKnown = true;
		bWasModern = !SavedAngleIsPitch(SavedTilt);
	}
	// CameraRig.set_pose on a load: the saved view back, kept by the first tick, and the run's view now set, so the
	// next village entry keeps it unless village_start_view is on (PAR-1c36fa8: before, the flag stayed unset).
	void RestoreSavedPose(const FVector& At, float InYaw, float InDistance, float InTilt);
	// The first tick started the view's style (the original style's start puts the camera at 30 m and 45 degrees).
	bool StyleStarted() const { return bStyleKnown; }
	void SetPose(const FVector& At, float InYaw, float InDistance, float InTilt)
	{
		SetActorLocation(At);
		Yaw = TargetYaw = InYaw;
		Distance = TargetDistance = FMath::Clamp(InDistance, MinDistance, MaxDistance);
		// An original-style record has no modern tilt: the neutral one, as camera_rig.gd set_pose without "tilt"
		// (AUD-d8be977: its 60 degree pitch became the +20 limit).
		const bool bPitch = SavedAngleIsPitch(InTilt);
		Tilt = bPitch ? 0.0f : FMath::Clamp(InTilt, -20.0f, 20.0f);
		if (bPitch) OrigPitch = FMath::Clamp(InTilt, ei::camera::MinPitch, ei::camera::MaxPitch);
		PanVelocity = FVector2D::ZeroVector;
		TurnVelocity = 0.0f;
		bFocusHeightSet = false;
	}

	// PAR-8b08698: a zone arrival (game.exe Redeploy 0x590700 -> the player's camera placement): the heading the
	// entrance's #view gives (ei::camera::arrivalYaw), after the distance and angle the seat kept when it last left a
	// battle zone (Saved, in its style; RestoreView 0x4108d0), or gz20g's fixed 23 m at 30 degrees (bFixed). The
	// view's style counts as started, so the first tick keeps it.
	void ApplyArrivalView(float HeadingDegrees, bool bFixed, const struct FEIZoneView* Saved);
	// The zone kind the seat stands in (a battle zone keeps its view as the world ends, LeaveZone's SaveView 7).
	bool bInBattleZone = false;
	int32 ArrivalViews = 0;

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
	void SetDirectTarget(AEIUnit* Unit, int32 Mode, float Heading, float Pitch);
	// A co-op guest's direct view: its replica (an actor standing on its feet) and that actor's figure.
	void SetDirectActor(AActor* Actor, class UEIFigureComponent* Figure, int32 Mode, float Heading, float Pitch);
	bool HasDirectSubject() const { return (DirectTarget.IsValid() || DirectActor.IsValid()) && DirectMode >= 2; }
	// CL-415: a direct view's subject (the host's unit or a guest's replica; null outside a direct view) and the view's
	// aim. direct_control.gd keeps the rig on the subject, so the listener hears from it and faces the view.
	const AActor* DirectSubject() const;
	FRotator DirectAim() const { return FRotator(DirectPitch, DirectYaw, 0.0f); }
	// DirectControl: the wheel moves the shoulder camera 0.3 m a notch, 1.5 to 6 m.
	void DirectZoom(float Notches) { ShoulderDistance = FMath::Clamp(ShoulderDistance - 30.0f * Notches, 150.0f, 600.0f); }
	float DirectShoulderDistance() const { return ShoulderDistance; }

	// Modern pitch for a distance, without terrain correction (degrees, positive down).
	static float ZoomPitch(float Distance, float MaxDistance);
public:
	float GetCameraDistance() const { return TargetDistance; }
	// GH-234: the walkable height a modern camera follows: the terrain, or an authored floor (a bridge deck)
	// within 1.5 m of RefZ, so a camera under the deck stays under it. LookAtHeight's samples over it. The terrain
	// counts as its visible water's surface where water covers it (camera_rig.gd _camera_ground; AUD-96bacfd).
	float WalkGround(float X, float Y, float RefZ) const;
private:

private:
	TWeakObjectPtr<AEIUnit> DirectTarget;
	TWeakObjectPtr<AActor> DirectActor;
	TWeakObjectPtr<class UEIFigureComponent> DirectFigure;
	int32 DirectMode = 1;
	float DirectYaw = 0.0f, DirectPitch = -7.0f, ShoulderDistance = 360.0f;
	TOptional<FVector> DirectEyeOffset;
	float ShoulderFraction = 1.0f;
	float Ground(float X, float Y) const;
	// camera_rig.gd _camera_ground without its base floors: terrain and water (the eye-line clearance, CL-176).
	float CameraGround(float X, float Y) const;
	void SeeThroughTick(float Dt);
	void SwitchStyle(bool bModern);
	void TickOriginal(float Dt);
	void FinishView(float Depression);
	// PAR-8b51549: the Original style's eye over terrain and objects (0x40e4c0 / 0x40f8b0).
	void ClampOriginalEye();
public:
	// The last Original-style update lifted the eye (1) and by how many metres.
	int32 EyeLifts = 0;
	float EyeLift = 0.0f;
private:
	void SetEyeFigure(class UEIFigureComponent* Figure);
	FEIOriginalCameraInput Original;
	bool bWasModern = true, bStyleKnown = false;
	float OrigPitch = 45.0f;  // degrees below the horizon
	FVector2D OrigPanV = FVector2D::ZeroVector;
	float OrigYawV = 0.0f, OrigPitchV = 0.0f, OrigZoomV = 0.0f, OrigYawT = 0.0f, OrigPitchT = 0.0f;
	friend class FEICameraRecallTest;  // CursedLands.Campaign.Camera.ShortcutRecallStopsAndKeepsLimits (AUD-d9e950d)
	friend class FEICameraOriginalEyeTest;  // CursedLands.Campaign.Camera.OriginalEyeOverHill (PAR-8b51549)
	friend class FEICameraSeeThroughSeatTest;  // CursedLands.Campaign.Camera.SeeThroughFollowsTheSeat (PAR-32bd440)
	TWeakObjectPtr<class UEIFigureComponent> EyeFigure;
	bool bSeeThroughActive = false;
	float LookAtHeight(const FVector& At) const;
	float LookAtHeight(const FVector& At, float RefZ) const;

	UPROPERTY(Transient)
	TObjectPtr<AEIMapActor> Map;

	UPROPERTY(Transient)
	TObjectPtr<AActor> Followed;
	// The followed actor this view ticks after, so it reads where that actor stands this frame.
	TWeakObjectPtr<AActor> TicksAfter;

	FVector2D PanInput = FVector2D::ZeroVector;
	FVector2D PanVelocity = FVector2D::ZeroVector;  // cm/s, world
	float TurnInput = 0.0f;
	float TurnVelocity = 0.0f;                      // degrees/s
	float TiltInput = 0.0f;
	ei::controls::Circle LookLimit;
	bool bCentring = false;
	FVector CentreGoal = FVector::ZeroVector;
	float Distance = 2400.0f, TargetDistance = 2400.0f;
	float Yaw = -60.0f, TargetYaw = -60.0f;         // the remake's initial yaw (-30 degrees from EI +Y)
	float Tilt = 0.0f;
	float ExtraPitch = 0.0f;
public:
	float DofFactor = 0.0f;  // the depth of field's pitch factor (smoke logs)
private:
	float FocusHeight = 0.0f;
	bool bFocusHeightSet = false;
	float GroundRef = 0.0f;  // the last frame's walkable height at the focus (cm), WalkGround's reference
	bool bGroundRefSet = false;
};
