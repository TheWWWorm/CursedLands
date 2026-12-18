#include "EICameraPawn.h"
#include "EICampaignSubsystem.h"
#include "EICampaignViewController.h"
#include "EIGamepadSubsystem.h"
#include "EIGraphicsSettings.h"

#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EIHUD.h"
#include "EIUnitView.h"
#include "EIFormats.h"
#include "EIFormats_gfx.h"
#include "EIFormats_camera.h"
#include "EIScriptSubsystem.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/SpringArmComponent.h"
#include "Misc/App.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"

namespace
{
// Framerate-independent easing toward a target at `Rate` per second.
float Ease(float Rate, float DeltaSeconds)
{
	return 1.0f - FMath::Exp(-Rate * DeltaSeconds);
}
}

AEICameraPawn::AEICameraPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;  // the camera moves while the game is paused
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Focus"));
	Arm = CreateDefaultSubobject<USpringArmComponent>(TEXT("Arm"));
	Arm->SetupAttachment(RootComponent);
	Arm->TargetArmLength = Distance;
	Arm->bDoCollisionTest = false;  // terrain is handled by the pitch correction below
	Arm->bEnableCameraLag = false;
	// The arm places the eye in its own tick. Left out of a pause, the wheel changed the arm's angle (set here)
	// and not its length: the view tilted where it should have zoomed, and jumped when the pause ended (issue 177).
	Arm->PrimaryComponentTick.bTickEvenWhenPaused = true;
	Arm->bInheritPitch = Arm->bInheritYaw = Arm->bInheritRoll = false;
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Arm);
}

float AEICameraPawn::ZoomPitch(float D, float MaxD)
{
	return ei::play::cameraPitch(D / 100.0f, MaxD / 100.0f);
}

bool AEICameraPawn::ModernStyle()
{
	return EIOptions::Get("camera_style") == 1;
}

void AEICameraPawn::ApplyArrivalView(float HeadingDegrees, bool bFixed, const FEIZoneView* Saved)
{
	const bool bModern = ModernStyle();
	if (!bStyleKnown)
	{
		bStyleKnown = true;
		SwitchStyle(bModern);
		if (!bModern)
		{
			// CameraRig's start, as the first tick would make it: 30 m at 45 degrees.
			Distance = TargetDistance = ei::camera::DefaultDistance * 100.0f;
			OrigPitch = 45.0f;
		}
	}
	if (bFixed && !bModern) SetStyleView(ei::camera::FixedArrivalDistance * 100.0f, ei::camera::FixedArrivalPitch, false);
	else if (Saved && Saved->bSet && Saved->bModern == bModern) SetStyleView(Saved->Distance, Saved->Angle, bModern);
	StopMotion();
	Yaw = TargetYaw = ei::camera::arrivalYaw(HeadingDegrees);
	++ArrivalViews;
}

void AEICameraPawn::EndPlay(const EEndPlayReason::Type Reason)
{
	// PAR-8b08698: LeaveZone (0x57a780) keeps the view of a battle zone it leaves (SaveView 7) for the next arrival.
	if (bInBattleZone && bStyleKnown)
	{
		if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this))
		{
			FEIZoneView& V = Campaign->LeftBattleView;
			V.bSet = true;
			V.bModern = ModernStyle();
			V.Distance = TargetDistance;
			V.Angle = V.bModern ? Tilt : OrigPitch;
		}
	}
	Super::EndPlay(Reason);
}

void AEICameraPawn::SwitchStyle(bool bModern)
{
	// _switch_style: the new style starts from the view shown.
	Original = FEIOriginalCameraInput();
	OrigPanV = FVector2D::ZeroVector;
	OrigYawV = OrigPitchV = OrigZoomV = OrigYawT = OrigPitchT = 0.0f;
	PanVelocity = FVector2D::ZeroVector;
	TurnVelocity = 0.0f;
	TurnInput = 0.0f;  // the Original tick reads it too (AUD-db074d3): a Modern key turn held at the switch stops
	if (bModern)
	{
		Distance = TargetDistance = FMath::Clamp(Distance, MinDistance, MaxDistance);
		TargetYaw = Yaw;
		ExtraPitch = 0.0f;
		bFocusHeightSet = false;
		bGroundRefSet = false;
		VerticalFOV = ei::camera::ModernFov;
	}
	else
	{
		OrigPitch = FMath::Clamp(ZoomPitch(Distance, MaxDistance) + Tilt + ExtraPitch, ei::camera::MinPitch, ei::camera::MaxPitch);
		// The hard limits; the tick springs it into the soft range (CL-257).
		const auto& L = ei::camera::distanceLimits(LookLimit.r > 0.0f);
		Distance = TargetDistance = FMath::Clamp(Distance, L.minLimit * 100.0f, L.maxLimit * 100.0f);
		TargetYaw = Yaw;
		VerticalFOV = ei::camera::OriginalFov;
		if (Map && bSeeThroughActive)
		{
			Map->SeeThroughClear();
			bSeeThroughActive = false;
		}
	}
	bWasModern = bModern;
}

void AEICameraPawn::TickOriginal(float Dt)
{
	using namespace ei::camera;
	const float Ticks = Dt / ei::camera::Tick;
	const float Kp = float(EIOptions::Get("power_kbd")) / 50.0f;
	// GH-235: the Camera speed row (50: the original's rates).
	const float PanK = originalRate(EIOptions::Get("cam_pan_speed")), TurnK = originalRate(EIOptions::Get("cam_rotate_speed"));
	const float DistM = Distance / 100.0f;
	// Targets per second: the pan in metres (x the zoom factor), yaw in radians, pitch in radians x 50, the zoom in
	// metres, each times its CD 1.06 speed (ScrollSpeed .. ZoomSpeed, CL-255); the edge scroll takes none.
	FVector2D PanT = FVector2D::ZeroVector;
	float YawT = 0.0f, PitchT = 0.0f;
	if (!Original.Keys.IsNearlyZero())
	{
		if (!Original.bModifier)
		{
			PanT = Original.Keys * Kp * ScrollSpeed * PanK / ei::camera::Tick;
		}
		else
		{
			YawT = -float(Original.Keys.X) * Kp * RotateSpeed * TurnK / ei::camera::Tick;
			PitchT = float(Original.Keys.Y) * Kp * 50.0f * PitchSpeed * TurnK / ei::camera::Tick;
		}
	}
	PanT += Original.Edge * PanK / ei::camera::Tick;
	// camera_rig.gd _process: the gamepad's right stick (pad_turn, Reverse X applied) turns as the turn keys do.
	// Before, only the Modern tick read it, so the Original style zoomed with the stick but never turned (AUD-db074d3).
	if (TurnInput != 0.0f)
	{
		YawT -= TurnInput * (EIOptions::Get("camera_reverse_x") ? -1.0f : 1.0f) * Kp * RotateSpeed * TurnK / ei::camera::Tick;
	}
	const float ZoomT = Original.Zoom * Kp * ZoomSpeed / ei::camera::Tick;
	if (Original.bDragging)
	{
		const MouseTargets Drag = mouseTargets(float(Original.Drag.X), float(Original.Drag.Y), float(Original.Viewport.X), float(Original.Viewport.Y), Original.bModifier,
			float(EIOptions::Get("power_mouse")) / 50.0f, float(EIOptions::Get("power_mouse_y")) / 50.0f,
			EIOptions::Get("camera_reverse_x") != 0, EIOptions::Get("camera_reverse_y") != 0, OrigPitchV != 0.0f || OrigPitchT != 0.0f);
		PanT = FVector2D(Drag.panX, Drag.panY) * ScrollSpeed;
		YawT = Drag.yaw * RotateSpeed * TurnK;
		PitchT = Drag.pitch * PitchSpeed * TurnK;
	}
	OrigYawT = YawT;
	OrigPitchT = PitchT;
	OrigPanV = FVector2D(easeV(float(OrigPanV.X), float(PanT.X), PanRate, Ticks, false), easeV(float(OrigPanV.Y), float(PanT.Y), PanRate, Ticks, false));
	OrigYawV = easeV(OrigYawV, YawT, TurnRate, Ticks, true);
	OrigPitchV = easeV(OrigPitchV, PitchT, TurnRate, Ticks, true);
	OrigZoomV = easeV(OrigZoomV, ZoomT, TurnRate, Ticks, false);
	Original.Drag = FVector2D::ZeroVector;

	FVector At = GetActorLocation();
	// A village's own distance limits (CL-257); its circle marks one.
	const DistanceLimits& Limits = distanceLimits(LookLimit.r > 0.0f);
	if (!OrigPanV.IsNearlyZero())
	{
		Followed = nullptr;  // a pan velocity ends following
		const FRotator YawRot(0.0f, Yaw, 0.0f);
		const FVector Forward = YawRot.RotateVector(FVector::ForwardVector), Right = YawRot.RotateVector(FVector::RightVector);
		const float F = panFactor(DistM, Limits) * Dt * 100.0f;
		At += Right * OrigPanV.X * F - Forward * OrigPanV.Y * F;
	}
	else if (Followed)
	{
		// _track_step: the look-at point closes 0.2 of the way a frame.
		const FVector T = Followed->GetActorLocation();
		At.X += (T.X - At.X) * 0.2;
		At.Y += (T.Y - At.Y) * 0.2;
	}
	// The rig's yaw grows the other way than Unreal's.
	Yaw -= FMath::RadiansToDegrees(OrigYawV * Dt);
	TargetYaw = Yaw;
	// In a village the limits are 40 to 60 degrees (CD 1.06, CL-256); its circle marks one.
	const float PitchLow = LookLimit.r > 0.0f ? VillageMinPitch : MinPitch, PitchHigh = LookLimit.r > 0.0f ? VillageMaxPitch : MaxPitch;
	OrigPitch = FMath::Clamp(OrigPitch - FMath::RadiansToDegrees(OrigPitchV * Dt), PitchLow, PitchHigh);
	Distance = TargetDistance = limitDistance(DistM + OrigZoomV * Dt, Ticks, Limits) * 100.0f;
	if (Map)
	{
		const FVector2D Size = Map->SizeEI() * 100.0f;
		At.X = FMath::Clamp(At.X, 0.0, double(Size.X - 100.0f));
		At.Y = FMath::Clamp(At.Y, -double(Size.Y - 100.0f), 0.0);
	}
	if (LookLimit.r > 0.0f && !OrigPanV.IsNearlyZero())
	{
		float LookX = float(At.X) / 100.0f, LookY = -float(At.Y) / 100.0f;
		ei::controls::clampToCircle(LookLimit, LookX, LookY);
		At.X = LookX * 100.0;
		At.Y = -LookY * 100.0;
	}
	// The original's update (FUN_0040fb30): the focus height closes a tenth of the way each 55 ms tick toward the
	// tracked unit's own height (a unit on a raised bridge) or, tracking none, the terrain under the look-at point; no
	// terrain correction of the pitch. Before, it sat exactly on the terrain under a followed unit too (AUD-473ff41).
	// A jump (Focus, a restored pose) starts on its height.
	// PAR-b6e8306, 0x40fb30: the followed unit's ground position, as the free camera's terrain height and the modern
	// camera's Ref below; an AEIUnit's actor location is its capsule centre, 0.9 m higher.
	const float HeightGoal = Followed ? float(Followed->GetActorLocation().Z - Followed->GetSimpleCollisionHalfHeight()) : Ground(At.X, At.Y);
	At.Z = bFocusHeightSet ? FocusHeight + (HeightGoal - FocusHeight) * (1.0f - FMath::Pow(0.9f, Ticks)) : HeightGoal;
	FocusHeight = At.Z;
	bFocusHeightSet = true;
	SetActorLocation(At);
	FinishView(OrigPitch);
	ClampOriginalEye();
}

void AEICameraPawn::ClampOriginalEye()
{
	// PAR-8b51549: ApplyView (0x40f8b0) keeps the eye over the terrain and the objects near it (0x40e4c0,
	// ei::camera::eyeAboveObjects); when that lifted it, the eye stays where it was across and looks back down at the
	// focus (atan2(dz, horizontal)). Before, the eye went into hills and buildings behind it.
	EyeLifts = 0;
	if (!Map) return;
	const float Down = FMath::DegreesToRadians(OrigPitch);
	const FVector Back = -FRotator(0.0f, Yaw, 0.0f).Vector();
	const FVector Focus = GetActorLocation();
	const float Across = Distance * FMath::Cos(Down);
	const FVector Eye = Focus + Back * Across + FVector(0.0, 0.0, Distance * FMath::Sin(Down));
	const float EX = float(Eye.X) / 100.0f, EY = -float(Eye.Y) / 100.0f;
	float TerrainMax = -FLT_MAX;
	for (int32 I = -1; I <= 1; ++I)
		for (int32 J = -1; J <= 1; ++J) TerrainMax = FMath::Max(TerrainMax, Map->HeightAtEI(EX + float(I), EY + float(J)));
	TArray<FVector4f> Near;
	Map->CameraObstacles(EX, EY, ei::camera::EyeObjectRange, Near);
	std::vector<ei::camera::EyeObstacle> Objects;
	Objects.reserve(Near.Num());
	for (const FVector4f& O : Near) Objects.push_back({O.X, O.Y, O.Z, O.W});
	// CameraMinHeight 0, kept at least the near plane's reach so its lower edge stays out of the ground.
	const float HalfFov = FMath::DegreesToRadians(Camera->FieldOfView * 0.5f);
	const float Clearance = GNearClippingPlane / 100.0f * FMath::Sqrt(1.0f + 2.0f * FMath::Square(FMath::Tan(HalfFov)));
	const float EyeZ = float(Eye.Z) / 100.0f;
	const float Lifted = ei::camera::eyeAboveObjects(EX, EY, EyeZ, TerrainMax, Objects, Clearance);
	if (Lifted <= EyeZ) return;
	const float Rise = Lifted * 100.0f - float(Focus.Z);
	Arm->SetWorldRotation(FRotator(-FMath::RadiansToDegrees(FMath::Atan2(Rise, Across)), Yaw, 0.0f));
	Arm->TargetArmLength = FMath::Sqrt(Across * Across + Rise * Rise);
	EyeLifts = 1;
	EyeLift = Lifted - EyeZ;
}

void AEICameraPawn::SetViewAngle(const FVector& Eye, const FVector& Back)
{
	// set_opening_view: an orbit about the view's ground ray.
	float D = ei::camera::DefaultDistance * 100.0f;
	if (Back.Z > 0.01)
	{
		for (int32 I = 0; I < 4; ++I)
		{
			const FVector Aim = Eye - Back * D;
			D = FMath::Clamp(float((Eye.Z - Ground(Aim.X, Aim.Y)) / Back.Z), ei::camera::MinLimit * 100.0f, ei::camera::MaxDistance * 100.0f);
		}
	}
	const FVector Forward = -Back;
	Yaw = TargetYaw = FMath::RadiansToDegrees(FMath::Atan2(Forward.Y, Forward.X));
	const float Below = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(float(Back.Z), -1.0f, 1.0f)));
	OrigPitch = FMath::Clamp(Below, ei::camera::MinPitch, ei::camera::MaxPitch);
	Distance = TargetDistance = FMath::Clamp(D, MinDistance, MaxDistance);
	Tilt = FMath::Clamp(Below - ZoomPitch(Distance, MaxDistance), -20.0f, 20.0f);
	PanVelocity = FVector2D::ZeroVector;
	TurnVelocity = 0.0f;
	bFocusHeightSet = false;
	bGroundRefSet = false;
}

// CL-642: whether the desktop pointer stands inside the game's own window (camera_rig.gd _pointer_inside). UE keeps reporting the last position of a pointer that left the window, which scrolled the
// camera off the map while the player worked in another window or on another monitor.
static bool PointerInsideWindow(const APlayerController& PC)
{
	if (!FSlateApplication::IsInitialized()) return false;
	const UGameViewportClient* Client = PC.GetWorld() ? PC.GetWorld()->GetGameViewport() : nullptr;
	const TSharedPtr<SWindow> Window = Client ? Client->GetWindow() : nullptr;
	if (!Window.IsValid()) return true;  // no desktop window of its own (an embedded or offscreen view): as before
	const FVector2D Cursor = FSlateApplication::Get().GetCursorPos();
	return Window->GetRectInScreen().ContainsPoint(FVector2f(Cursor));
}

void AEICameraPawn::ApplyTacticalInput(APlayerController& PC, FVector2D PanAxis, float TurnAxis,
        const TArray<FKey>& ZoomInKeys, const TArray<FKey>& ZoomOutKeys, bool bSelecting,
        FVector2D& LastMouse, bool& bHaveLastMouse)
{
	float MX = 0, MY = 0;
	int32 VX, VY;
	PC.GetViewportSize(VX, VY);
	const bool bMouse = PC.GetMousePosition(MX, MY);
	const FVector2D Mouse(MX, MY);
	const bool bPadOwnsEdges = UEIGamepadSubsystem::NoEdgeScroll(&PC);
	const bool bEdgeHeard = ei::camera::edgeScrollHeard(PointerInsideWindow(PC), FApp::HasFocus());
	const bool bModifier = PC.IsInputKeyDown(EKeys::LeftControl) || PC.IsInputKeyDown(EKeys::RightControl) || PC.IsInputKeyDown(EKeys::LeftAlt) || PC.IsInputKeyDown(EKeys::RightAlt);
	if (!ModernStyle())
	{
		// CameraRig._process, the original style: keys, edges and the right drag.
		FEIOriginalCameraInput In;
		In.Keys = FVector2D(PanAxis.X, -PanAxis.Y);
		In.bModifier = bModifier;
		for (const FKey& K : ZoomInKeys) In.Zoom -= PC.IsInputKeyDown(K) ? 1.0f : 0.0f;
		for (const FKey& K : ZoomOutKeys) In.Zoom += PC.IsInputKeyDown(K) ? 1.0f : 0.0f;
		const AEIHUD* ZoomHud = Cast<AEIHUD>(PC.GetHUD());
		if (ZoomHud && ZoomHud->IsJournalOpen()) In.Zoom = 0.0f;
		In.bDragging = PC.IsInputKeyDown(EKeys::RightMouseButton);
		In.Viewport = FVector2D(VX, VY);
		if (bMouse && In.bDragging && bHaveLastMouse) In.Drag = Mouse - LastMouse;
		const float Edge = float(EIOptions::Get("scroll_border"));
		// camera_rig.gd _edge_scroll: none under touch input. A phone's last touch leaves the pointer where it was
		// (often a corner), which scrolled the camera off the map.
		if (bMouse && bEdgeHeard && VX > 0 && !In.bDragging && !bSelecting && Edge >= 1.0f && !bPadOwnsEdges && !FPlatformMisc::SupportsTouchInput() && !(PC.IsInputKeyDown(EKeys::LeftMouseButton) && EIOptions::Get("rubber_select") > 0))
		{
			In.Edge.X = MX < Edge ? -1.0 : MX >= VX - Edge ? 1.0 : 0.0;
			In.Edge.Y = MY < Edge ? -1.0 : MY >= VY - Edge ? 1.0 : 0.0;
		}
		SetOriginalInput(In);
		LastMouse = Mouse;
		bHaveLastMouse = bMouse;
		return;
	}
	// CameraRig._process_modern: Ctrl or Alt makes the pan keys turn and tilt.
	FVector2D Pan = PanAxis;
	float KeyTurn = TurnAxis, KeyTilt = 0.0f;
	if (bModifier)
	{
		KeyTurn += float(Pan.X);
		KeyTilt = -float(Pan.Y);
		Pan = FVector2D::ZeroVector;
	}
	SetTurnInput(FMath::Clamp(KeyTurn, -1.0f, 1.0f));
	SetTiltInput(KeyTilt);
	const bool bRotating = PC.IsInputKeyDown(EKeys::MiddleMouseButton) || PC.IsInputKeyDown(EKeys::RightMouseButton);
	// Options: the keys' scroll power (25 retains the historic pan rate), the
	// screen-edge width scroll_border pixels (0: off; CameraRig._edge_scroll),
	// the mouse powers (power_mouse, power_mouse_y / 50) and camera_reverse_x / y.
	Pan *= float(EIOptions::Get("power_kbd")) / 25.0f;
	const float Edge = float(EIOptions::Get("scroll_border"));
	// Screen-edge scrolling; off while rotating or holding the left button.
	// A like-for-like run must not depend on where the desktop's real pointer happens to be.
	static const bool bStillRun = FParse::Param(FCommandLine::Get(), TEXT("EIPlayStill"));
	if (bMouse && bEdgeHeard && VX > 0 && !bSelecting && !bRotating && Edge >= 1.0f && !bStillRun && !bPadOwnsEdges && !FPlatformMisc::SupportsTouchInput())
	{
		if (MX < Edge) Pan.X -= 1;
		if (MX > VX - 1 - Edge) Pan.X += 1;
		if (MY < Edge) Pan.Y += 1;
		if (MY > VY - 1 - Edge) Pan.Y -= 1;
	}
	SetPanInput(Pan);
	// camera_zoom_in / _out held (CameraRig's zoom keys, PgUp / PgDn), on real
	// time; not while the journal turns its pages with them.
	float ZoomAxis = 0.0f;
	ZoomAxis += ZoomInKeys.ContainsByPredicate([&PC](const FKey& K) { return PC.IsInputKeyDown(K); }) ? 1.0f : 0.0f;
	ZoomAxis -= ZoomOutKeys.ContainsByPredicate([&PC](const FKey& K) { return PC.IsInputKeyDown(K); }) ? 1.0f : 0.0f;
	const AEIHUD* ZoomHud = Cast<AEIHUD>(PC.GetHUD());
	if (ZoomAxis != 0.0f && !(ZoomHud && ZoomHud->IsJournalOpen()))
	{
		ZoomHeld(ZoomAxis, float(FApp::GetDeltaTime()));
	}
	if (bMouse && bRotating && bHaveLastMouse)
	{
		const FVector2D D = Mouse - LastMouse;
		const bool bMiddle = PC.IsInputKeyDown(EKeys::MiddleMouseButton);
		FVector From, FromDir, To, ToDir;
		if (bMiddle && (PC.IsInputKeyDown(EKeys::LeftShift) || PC.IsInputKeyDown(EKeys::RightShift)))
		{
			// _input_modern: Shift + middle drag; the grabbed point stays under the pointer.
			const double PlaneZ = GetActorLocation().Z;
			if (PC.DeprojectScreenPositionToWorld(LastMouse.X, LastMouse.Y, From, FromDir) && PC.DeprojectScreenPositionToWorld(Mouse.X, Mouse.Y, To, ToDir)
				&& FromDir.Z < -1e-3 && ToDir.Z < -1e-3)
			{
				const FVector Before = From + FromDir * ((PlaneZ - From.Z) / FromDir.Z);
				const FVector After = To + ToDir * ((PlaneZ - To.Z) / ToDir.Z);
				PanBy(Before - After);
			}
		}
		else
		{
			const double Rotate = ei::controls::speedFactor(EIOptions::Get("cam_rotate_speed"));
			Drag(FVector2D(D.X * (EIOptions::Get("camera_reverse_x") ? -1.0 : 1.0) * EIOptions::Get("power_mouse") / 50.0 * Rotate,
				D.Y * (EIOptions::Get("camera_reverse_y") ? -1.0 : 1.0) * EIOptions::Get("power_mouse_y") / 50.0 * Rotate));
		}
	}
	LastMouse = Mouse;
	bHaveLastMouse = bMouse;
}

void AEICameraPawn::SetPanInput(const FVector2D& Axis)
{
	PanInput = Axis.GetClampedToMaxSize(1.0f);
	if (!PanInput.IsNearlyZero())
	{
		Followed = nullptr;  // any manual pan detaches
		bCentring = false;
	}
}

void AEICameraPawn::Follow(AActor* Target)
{
	bCentring = false;
	if (Target && ModernStyle() && EIOptions::Get("cam_follow") != 1)
	{
		Followed = nullptr;
		bCentring = true;
		CentreGoal = Target->GetActorLocation();
		return;
	}
	Followed = Target;
}

void AEICameraPawn::ZoomHeld(float Held, float Seconds)
{
	const float Dt = ei::controls::cameraStep(Seconds);
	TargetDistance = FMath::Clamp(ei::controls::heldZoom(TargetDistance, Held, Dt, ei::controls::speedFactor(EIOptions::Get("cam_zoom_speed"))), MinDistance, MaxDistance);
}

void AEICameraPawn::PanBy(const FVector& Delta)
{
	Followed = nullptr;
	bCentring = false;
	PanVelocity = FVector2D::ZeroVector;
	const FVector At = GetActorLocation();
	SetActorLocation(FVector(At.X + Delta.X, At.Y + Delta.Y, At.Z));
}

void AEICameraPawn::Zoom(float Notches)
{
	if (!ModernStyle())
	{
		Distance = TargetDistance = ei::camera::wheelDistance(Distance / 100.0f, Notches, float(EIOptions::Get("power_mouse")) / 50.0f,
			ei::camera::distanceLimits(LookLimit.r > 0.0f)) * 100.0f;
		return;
	}
	TargetDistance = FMath::Clamp(TargetDistance * FMath::Pow(0.85f, Notches), MinDistance, MaxDistance);
}

void AEICameraPawn::Drag(const FVector2D& Pixels)
{
	// yaw -= dx * 0.006 rad, tilt += dy * 0.004 rad (Godot yaw turns the other way).
	TargetYaw += FMath::RadiansToDegrees(Pixels.X * 0.006f);
	Yaw = TargetYaw;
	Tilt = FMath::Clamp(Tilt + FMath::RadiansToDegrees(Pixels.Y * 0.004f), -20.0f, 20.0f);
}

void AEICameraPawn::TouchGesture(const APlayerController* PC, const FVector2D (&Before)[2], const FVector2D (&After)[2])
{
	if (!PC)
	{
		return;
	}
	const FVector At = GetActorLocation();
	auto Ground = [&](const FVector2D& Screen, FVector& Out)
	{
		FVector Origin, Dir;
		if (!PC->DeprojectScreenPositionToWorld(Screen.X, Screen.Y, Origin, Dir) || FMath::IsNearlyZero(Dir.Z))
		{
			return false;
		}
		const double T = (At.Z - Origin.Z) / Dir.Z;
		if (T <= 0.0)
		{
			return false;
		}
		Out = Origin + Dir * T;
		return true;
	};
	Followed = nullptr;  // the touch takes the view
	bCentring = false;
	PanVelocity = FVector2D::ZeroVector;
	TurnVelocity = 0.0f;
	FVector OldGround, NewGround;
	FVector2D Moved = FVector2D::ZeroVector;
	if (Ground((Before[0] + Before[1]) * 0.5, OldGround) && Ground((After[0] + After[1]) * 0.5, NewGround))
	{
		Moved = FVector2D(OldGround.X - NewGround.X, OldGround.Y - NewGround.Y);
	}
	const FVector2D OldV = Before[1] - Before[0], NewV = After[1] - After[0];
	float Ratio = 0.0f, Degrees = 0.0f;
	if (OldV.Size() > 16.0 && NewV.Size() > 16.0)
	{
		Ratio = float(OldV.Size() / NewV.Size());
		// Godot: yaw -= angle_to; the port's yaw turns the other way (Drag).
		Degrees = float(FMath::RadiansToDegrees(FMath::Atan2(OldV.X * NewV.Y - OldV.Y * NewV.X, OldV.X * NewV.X + OldV.Y * NewV.Y)));
	}
	TouchApply(Moved, Ratio, Degrees);
}

void AEICameraPawn::TouchApply(const FVector2D& Moved, float Ratio, float Degrees)
{
	FVector At = GetActorLocation();
	if (!Moved.IsZero())
	{
		At.X += Moved.X;
		At.Y += Moved.Y;
		// clamp_look_at(p, true): the map, then a village's circle, in either style. Before, the Original tick kept
		// the circle only while its keys or mouse panned, so a finger could leave it.
		if (Map)
		{
			const FVector2D Size = Map->SizeEI() * 100.0f;
			At.X = FMath::Clamp(At.X, 0.0, double(Size.X - 100.0f));
			At.Y = FMath::Clamp(At.Y, -double(Size.Y - 100.0f), 0.0);
		}
		if (LookLimit.r > 0.0f)
		{
			float LookX = float(At.X) / 100.0f, LookY = -float(At.Y) / 100.0f;
			ei::controls::clampToCircle(LookLimit, LookX, LookY);
			At.X = LookX * 100.0;
			At.Y = -LookY * 100.0;
		}
		SetActorLocation(At);
	}
	if (Ratio > 0.0f)
	{
		// The Modern camera's range, or the Original's (the field's or a village's; before: the Modern 45 m ceiling).
		const ei::camera::DistanceLimits& L = ei::camera::distanceLimits(LookLimit.r > 0.0f);
		const bool bModern = ModernStyle();
		Distance = TargetDistance = FMath::Clamp(Distance * Ratio, bModern ? MinDistance : L.min * 100.0f, bModern ? MaxDistance : L.maxLimit * 100.0f);
		TargetYaw += Degrees;
		Yaw = TargetYaw;
	}
}

void AEICameraPawn::Focus(const FVector& At)
{
	SetActorLocation(FVector(At.X, At.Y, GetActorLocation().Z));
	// A jump ends the pan it interrupts: its eased velocity carried the view past the point (AUD-5f9f6be).
	PanVelocity = FVector2D::ZeroVector;
	OrigPanV = FVector2D::ZeroVector;
	bFocusHeightSet = false;
	bGroundRefSet = false;
}

void AEICameraPawn::SetDirectTarget(AEIUnit* Unit, int32 Mode, float Heading, float Pitch)
{
	if (DirectTarget.Get() != Unit || DirectMode != Mode)
	{
		DirectEyeOffset.Reset();
		ShoulderFraction = 1.0f;
	}
	DirectTarget = Unit;
	DirectActor.Reset();
	DirectFigure.Reset();
	DirectMode = Mode;
	DirectYaw = Heading;
	DirectPitch = Pitch;
}

const AActor* AEICameraPawn::DirectSubject() const
{
	if (!HasDirectSubject()) return nullptr;
	return DirectTarget.IsValid() ? static_cast<const AActor*>(DirectTarget.Get()) : DirectActor.Get();
}

void AEICameraPawn::SetDirectActor(AActor* Actor, UEIFigureComponent* Figure, int32 Mode, float Heading, float Pitch)
{
	if (DirectActor.Get() != Actor || DirectMode != Mode)
	{
		DirectEyeOffset.Reset();
		ShoulderFraction = 1.0f;
	}
	DirectTarget.Reset();
	DirectActor = Actor;
	DirectFigure = Actor ? Figure : nullptr;
	DirectMode = Mode;
	DirectYaw = Heading;
	DirectPitch = Pitch;
}

void AEICameraPawn::CalcCamera(float DeltaTime, FMinimalViewInfo& View)
{
	Super::CalcCamera(DeltaTime, View);
	if (const auto* Script = UEIScriptSubsystem::Get(this))
	{
		ei::Vec3 Position;
		ei::Quat Rotation;
		if (Script->MissionCamera(Position, Rotation))
		{
			// Same EI axes as the menu camera. Keep the tactical rig untouched.
			SetEyeFigure(nullptr);
			const ei::Vec3 F = ei::rotate(Rotation, {0, 0, 1}), U = ei::rotate(Rotation, {0, -1, 0});
			View.Location = FVector(Position.x, -Position.y, Position.z) * 100.0;
			View.Rotation = FRotationMatrix::MakeFromXZ(FVector(F.x, -F.y, F.z), FVector(U.x, -U.y, U.z)).Rotator();
			return;
		}
	}
	AActor* Subject = DirectTarget.IsValid() ? static_cast<AActor*>(DirectTarget.Get()) : DirectActor.Get();
	EIUnitView::Presentation Unit;
	if (DirectMode < 2 || !EIUnitView::ReadPresentation(Subject, Unit))
	{
		SetEyeFigure(nullptr);
		return;
	}
	UEIFigureComponent* SubjectFigure = Unit.Figure;

	// DirectControl._first_person_view: direct_first_person_actions off shows an
	// action animation from the shoulder.
	const bool bEyes = SubjectFigure && ei::camera::eyeViewDuringAction(DirectMode, EIOptions::Get("direct_first_person_actions") != 0,
		Unit.InActionClip());
	SetEyeFigure(bEyes ? SubjectFigure : nullptr);
	const float HalfHeight = Unit.HalfHeight;
	const FVector Centre = Unit.Centre();
	const FRotator Aim(DirectPitch, DirectYaw, 0.0f);
	FVector Pivot = Centre + FVector::UpVector * (HalfHeight * 0.6f);
	FVector Wanted;
	if (bEyes)
	{
		FVector Local;
		FString EyeClip = Unit.EyeIdleClip();
		if (EyeClip.IsEmpty()) EyeClip = SubjectFigure->FindClip({TEXT("cidle"), TEXT("cidle01")});
		const FVector Offset = SubjectFigure->RestEye(EyeClip, Local)
			? Unit.FigurePointFromCentre(Local)
			: FVector::UpVector * (HalfHeight * 0.88f);
		const float Dt = FMath::Clamp(DeltaTime, 0.0f, 0.1f);
		const FVector Previous = DirectEyeOffset.Get(Offset);
		DirectEyeOffset = Previous + ((Offset - Previous) * Ease(18.0f, Dt)).GetClampedToMaxSize(250.0f * Dt);
		const FRotator H(0.0f, DirectYaw, 0.0f);
		Wanted = Centre + H.RotateVector(DirectEyeOffset.GetValue()) + H.Vector() * 28.0f;
		Pivot.Z = Wanted.Z;
	}
	else
	{
		Wanted = Pivot - Aim.Vector() * ShoulderDistance + FRotationMatrix(Aim).GetUnitAxis(EAxis::Y) * 55.0f;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(EIDirectCamera), false, Subject);
	if (bEyes)
	{
		// DirectControl.clear_first_person_eye: the sweep starts in clear space. At a cell corner the body's
		// centre can be open while the near plane touches a wall: nearby interior points first, then rising
		// 10 cm at a time, 12 times, at 0, 15 and 30 cm in 8 directions.
		const float Margin = 10.0f;
		FVector Anchor(Centre.X, Centre.Y, FMath::Max(Centre.Z - HalfHeight + Margin + 1.0f, float(Wanted.Z)));
		const auto Clear = [&](const FVector& At) { return !GetWorld()->OverlapAnyTestByChannel(At, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(Margin), Params); };
		if (!Clear(Anchor))
		{
			bool bFound = false;
			for (int32 Rise = 0; Rise < 12 && !bFound; ++Rise)
				for (const float Radius : {0.0f, 15.0f, 30.0f})
				{
					for (int32 D = 0; D < 8 && !bFound; ++D)
					{
						const float A = D * 2.0f * PI / 8.0f;
						const FVector Candidate = Anchor + FVector(FMath::Cos(A) * Radius, FMath::Sin(A) * Radius, Rise * 10.0f);
						if (Clear(Candidate)) { Anchor = Candidate; bFound = true; }
					}
					if (bFound) break;
				}
		}
		Pivot = Anchor;
	}
	FHitResult Hit;
	const bool bHit = GetWorld()->SweepSingleByChannel(Hit, Pivot, Wanted, FQuat::Identity, ECC_Camera,
		FCollisionShape::MakeSphere(bEyes ? 10.0f : 18.0f), Params);
	const float Fraction = bHit ? FMath::Max(0.0f, Hit.Time - 0.01f) : 1.0f;
	ShoulderFraction = bEyes || Fraction <= ShoulderFraction ? Fraction : FMath::Lerp(ShoulderFraction, Fraction, Ease(10.0f, DeltaTime));
	View.Location = FMath::Lerp(Pivot, Wanted, ShoulderFraction);
	View.Location.Z = FMath::Max(View.Location.Z, double(Ground(View.Location.X, View.Location.Y) + 10.0f));
	View.Rotation = Aim;
	View.PerspectiveNearClipPlane = bEyes ? 3.0f : 8.0f;
	FVector2D Size = FVector2D::ZeroVector;
	if (const UGameViewportClient* Viewport = GetWorld()->GetGameViewport()) Viewport->GetViewportSize(Size);
	const double Aspect = Size.X > 0.0 && Size.Y > 0.0 ? Size.X / Size.Y : 16.0 / 9.0;
	View.AspectRatio = float(Aspect);
	const double HalfVertical = FMath::DegreesToRadians((50.0 + 5.0 * EIOptions::Get(bEyes ? "direct_fov_first" : "direct_fov_third")) * .5);
	View.FOV = View.DesiredFOV = float(FMath::RadiansToDegrees(2.0 * FMath::Atan(FMath::Tan(HalfVertical) * Aspect)));
	View.PostProcessSettings.bOverride_DepthOfFieldFocalDistance = true;
	View.PostProcessSettings.DepthOfFieldFocalDistance = 0.0f;
	if (bEyes)
	{
		// DirectControl.apply_camera: the bottom frustum plane the sealed collar stays under.
		const FRotationMatrix Axes(Aim);
		const double Half = FMath::DegreesToRadians((50.0 + 5.0 * EIOptions::Get("direct_fov_first")) * 0.5);
		SubjectFigure->AlignEyeBody(View.Location, Axes.GetUnitAxis(EAxis::Y), Axes.GetUnitAxis(EAxis::X) * FMath::Sin(Half) + Axes.GetUnitAxis(EAxis::Z) * FMath::Cos(Half));
	}
}

float AEICameraPawn::Ground(float X, float Y) const
{
	return Map ? Map->HeightAtEI(X / 100.0f, -Y / 100.0f) * 100.0f : 0.0f;
}

float AEICameraPawn::CameraGround(float X, float Y) const
{
	// camera_rig.gd _camera_ground: the terrain or the water over it. Godot also takes the highest base floor; a
	// bridge deck over a hero standing under it would then block every eye line and send the view top-down, so
	// floors stay out (GH-234: a camera under a bridge stays under it).
	if (!Map) return 0.0f;
	return FMath::Max(Map->HeightAtEI(X / 100.0f, -Y / 100.0f), Map->WaterLevelAtEI(X / 100.0f, -Y / 100.0f)) * 100.0f;
}

float AEICameraPawn::LookAtHeight(const FVector& At) const
{
	// Centre 0.4 plus 4 x 0.15 at +-3 m, never below the centre.
	const float C = Ground(At.X, At.Y);
	const float W = 0.4f * C + 0.15f * (Ground(At.X + 300, At.Y) + Ground(At.X - 300, At.Y) + Ground(At.X, At.Y + 300) + Ground(At.X, At.Y - 300));
	return FMath::Max(C, W);
}

float AEICameraPawn::WalkGround(float X, float Y, float RefZ) const
{
	// The focus over a flooded low area stays on the water line, not on its bottom (camera_rig.gd _camera_ground).
	const float T = Map ? FMath::Max(Ground(X, Y), Map->WaterLevelAtEI(X / 100.0f, -Y / 100.0f) * 100.0f) : Ground(X, Y);
	const auto Floor = Map ? Map->AuthoredFloorNearEI(X / 100.0f, -Y / 100.0f, RefZ / 100.0f, 1.5f) : std::nullopt;
	return Floor ? FMath::Max(T, Floor->height * 100.0f) : T;
}

float AEICameraPawn::LookAtHeight(const FVector& At, float RefZ) const
{
	const float C = WalkGround(At.X, At.Y, RefZ);
	const float W = 0.4f * C + 0.15f * (WalkGround(At.X + 300, At.Y, RefZ) + WalkGround(At.X - 300, At.Y, RefZ)
		+ WalkGround(At.X, At.Y + 300, RefZ) + WalkGround(At.X, At.Y - 300, RefZ));
	return FMath::Max(C, W);
}

void AEICameraPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	// A co-op guest's figures move in their own ticks; without this order the view
	// read some frames' positions before the move and others after (CL-18).
	if (TicksAfter.Get() != Followed.Get())
	{
		if (AActor* Old = TicksAfter.Get()) RemoveTickPrerequisiteActor(Old);
		if (Followed) AddTickPrerequisiteActor(Followed);
		TicksAfter = Followed.Get();
	}
	// _process_modern: real time, the same speed paused or accelerated.
	DeltaSeconds = ei::controls::cameraStep(float(FApp::GetDeltaTime()));
	// CameraRig._max_distance: the view's limit with option gfx_far_view (each frame's clamp).
	MaxDistance = ei::camera::modernMaxDistance(EIOptions::Get("gfx_far_view") == 1) * 100.0f;
	if (ModernStyle())
	{
		TargetDistance = FMath::Min(TargetDistance, MaxDistance);
	}
	// A conversation's or a movie's camera shows the whole figure again.
	if (const APlayerController* ViewPC = GetWorld()->GetFirstPlayerController(); ViewPC && ViewPC->GetViewTarget() != this) SetEyeFigure(nullptr);
	const bool bModernNow = ModernStyle();
	if (!bStyleKnown || bModernNow != bWasModern)
	{
		const bool bFirst = !bStyleKnown;
		bStyleKnown = true;
		SwitchStyle(bModernNow);
		if (bFirst && !bModernNow)
		{
			// CameraRig's start: 30 m at 45 degrees in the original style.
			Distance = TargetDistance = ei::camera::DefaultDistance * 100.0f;
			OrigPitch = 45.0f;
		}
	}
	if (!bModernNow)
	{
		TickOriginal(DeltaSeconds);
		return;
	}
	const float RotateSpeed = ei::controls::speedFactor(EIOptions::Get("cam_rotate_speed"));
	const float DistM = Distance / 100.0f;

	// Pan: screen directions on the ground plane, eased 18/s held, 32/s released.
	const FRotator YawRot(0.0f, Yaw, 0.0f);
	const FVector Forward = YawRot.RotateVector(FVector::ForwardVector), Right = YawRot.RotateVector(FVector::RightVector);
	const FVector Want3 = (Forward * PanInput.Y + Right * PanInput.X) * (5.0f + DistM * 0.9f) * 100.0f * ei::controls::speedFactor(EIOptions::Get("cam_pan_speed"));
	const FVector2D Want(Want3.X, Want3.Y);
	PanVelocity += (Want - PanVelocity) * Ease(PanInput.IsNearlyZero() ? 32.0f : 18.0f, DeltaSeconds);
	FVector At = GetActorLocation() + FVector(PanVelocity * DeltaSeconds, 0.0);
	// CameraRig._follow checks cam_follow on every update: turning it off stops an attached follow (AUD-9b60909).
	if (Followed && EIOptions::Get("cam_follow") == 1)
	{
		const FVector T = Followed->GetActorLocation();
		At.X = FMath::Lerp(At.X, T.X, Ease(10.0f, DeltaSeconds));
		At.Y = FMath::Lerp(At.Y, T.Y, Ease(10.0f, DeltaSeconds));
	}
	else if (bCentring)
	{
		At.X = FMath::Lerp(At.X, CentreGoal.X, Ease(10.0f, DeltaSeconds));
		At.Y = FMath::Lerp(At.Y, CentreGoal.Y, Ease(10.0f, DeltaSeconds));
		bCentring = FVector::DistSquared2D(At, CentreGoal) > 25.0;
	}
	if (Map)
	{
		// clamp_look_at: [0, mapsize - 1] on each EI axis.
		const FVector2D Size = Map->SizeEI() * 100.0f;
		At.X = FMath::Clamp(At.X, 0.0, double(Size.X - 100.0f));
		At.Y = FMath::Clamp(At.Y, -double(Size.Y - 100.0f), 0.0);
	}
	// clamp_look_at: then a village's ".restrict" circle, sliding round it.
	float LookX = float(At.X) / 100.0f, LookY = -float(At.Y) / 100.0f;
	if (LookLimit.r > 0.0f)
	{
		ei::controls::clampToCircle(LookLimit, LookX, LookY);
		At.X = LookX * 100.0;
		At.Y = -LookY * 100.0;
		// The momentum into the edge goes with it.
	}

	// Rotation keys: 2 rad/s, eased 18/32; the shown yaw follows at 24/s.
	const float ReverseX = EIOptions::Get("camera_reverse_x") ? -1.0f : 1.0f;
	TurnVelocity += (TurnInput * FMath::RadiansToDegrees(2.0f) * RotateSpeed * ReverseX - TurnVelocity) * Ease(FMath::IsNearlyZero(TurnInput) ? 32.0f : 18.0f, DeltaSeconds);
	TargetYaw += TurnVelocity * DeltaSeconds;
	if (!FMath::IsNearlyZero(TiltInput))
	{
		// Ctrl / Alt with the up and down keys: 0.8 rad/s.
		const float ReverseY = EIOptions::Get("camera_reverse_y") ? -1.0f : 1.0f;
		Tilt = FMath::Clamp(Tilt + TiltInput * DeltaSeconds * FMath::RadiansToDegrees(0.8f) * RotateSpeed * ReverseY, -20.0f, 20.0f);
	}
	Yaw = FMath::Lerp(Yaw, TargetYaw, Ease(24.0f, DeltaSeconds));
	// Distance eases at 9/s in log space.
	Distance = FMath::Exp(FMath::Lerp(FMath::Loge(Distance), FMath::Loge(TargetDistance), Ease(9.0f, DeltaSeconds)));

	const float Lift = ei::play::cameraLift(Distance / 100.0f, MaxDistance / 100.0f) * 100.0f;
	// The level to follow: the followed unit's feet, else the last frame's (a fresh focus: the top floor).
	const float Ref = Followed ? float(Followed->GetActorLocation().Z - Followed->GetSimpleCollisionHalfHeight())
		: bGroundRefSet ? GroundRef : Map ? Map->StandableHeightAtEI(At.X / 100.0f, -At.Y / 100.0f) * 100.0f : Ground(At.X, At.Y);
	GroundRef = WalkGround(At.X, At.Y, Ref);
	bGroundRefSet = true;
	const float Height = LookAtHeight(At, Ref) + Lift;
	FocusHeight = bFocusHeightSet ? FMath::Lerp(FocusHeight, Height, Ease(5.0f, DeltaSeconds)) : Height;
	bFocusHeightSet = true;
	At.Z = FocusHeight;
	SetActorLocation(At);

	// Extra pitch keeps the eye line 1.2 m over the camera ground (terrain, water): camera_rig.gd's
	// 3-degree steps refined by bisection (CL-176: the coarse steps on bare terrain swung the view toward top-down
	// as Q turned it past a slope).
	const float BasePitch = FMath::Clamp(ZoomPitch(Distance, MaxDistance) + Tilt, 5.0f, 84.0f);
	const FVector Toward = -FRotator(0.0f, Yaw, 0.0f).Vector();
	const auto GroundAlong = [this, &At, &Toward](float R)
	{
		const float X = float(At.X + Toward.X * R * 100.0f), Y = float(At.Y + Toward.Y * R * 100.0f);
		return CameraGround(X, Y) / 100.0f;
	};
	const float Needed = ei::camera::neededTerrainPitch(BasePitch, Distance / 100.0f, At.Z / 100.0f, GroundAlong);
	// Up quickly (0.12 s), down slowly (0.5 s).
	ExtraPitch = FMath::Lerp(ExtraPitch, Needed, Ease(Needed > ExtraPitch ? 1.0f / 0.12f : 1.0f / 0.5f, DeltaSeconds));
	const float Depression = FMath::Min(BasePitch + ExtraPitch, 86.0f);
	FinishView(Depression);
	SeeThroughTick(DeltaSeconds);
}

void AEICameraPawn::FinishView(float Depression)
{
	Arm->SetWorldRotation(FRotator(-Depression, Yaw, 0.0f));
	Arm->TargetArmLength = Distance;

	// gfx_depth_of_field: a far-field lens focused on the look-at point, faded in
	// as the camera levels out (50 to 25 degrees down); the engine's cinematic
	// depth of field. f/32 is effectively sharp, f/4 the remake's full strength.
	const float Lens = EIGraphicsSettings::On("gfx_depth_of_field") ? ei::gfx::dofPitchFactor(Depression) : 0.0f;
	FPostProcessSettings& P = Camera->PostProcessSettings;
	P.bOverride_DepthOfFieldFocalDistance = P.bOverride_DepthOfFieldFstop = Lens > 0.0f;
	P.DepthOfFieldFocalDistance = Distance;
	P.DepthOfFieldFstop = FMath::Lerp(32.0f, 4.0f, Lens);
	DofFactor = Lens;

	// The remake's FOV is vertical; Unreal's is horizontal.
	if (const UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
	{
		FVector2D Size = FVector2D::ZeroVector;
		Viewport->GetViewportSize(Size);
		if (Size.X > 0 && Size.Y > 0)
		{
			// CL-925. MaintainYFOV recovers the vertical angle from the lens's
			// own aspect, so it must match the one used for the horizontal FOV.
			const float Aspect = Size.X / Size.Y;
			Camera->SetAspectRatio(Aspect);
			Camera->SetFieldOfView(FMath::RadiansToDegrees(2.0f * FMath::Atan(FMath::Tan(FMath::DegreesToRadians(VerticalFOV * 0.5f)) * Aspect)));
		}
	}
}

int32 AEICameraPawn::HideEyeParts(const AActor* ViewTarget, TSet<FPrimitiveComponentId>& Hidden)
{
	const auto* Camera = Cast<AEICameraPawn>(ViewTarget);
	const auto* Figure = Camera ? Camera->EyeFigure.Get() : nullptr;
	const int32 Before = Hidden.Num();
	if (Figure) Figure->AddEyeViewHiddenParts(Hidden);
	return Hidden.Num() - Before;
}

void AEICameraPawn::SetEyeFigure(UEIFigureComponent* Figure)
{
	UEIFigureComponent* Old = EyeFigure.Get();
	if (Old == Figure)
	{
		return;
	}
	if (Old)
	{
		Old->SetEyeView(false);
	}
	EyeFigure = Figure;
	if (Figure)
	{
		Figure->SetEyeView(true);
	}
}

void AEICameraPawn::SeeThroughTick(float Dt)
{
	// CameraRig._process_modern: the objects between the camera and the party fade.
	// A conversation's camera, the direct views and the original style drop them.
	if (!Map)
	{
		return;
	}
	// camera_fade.gd _find on every peer (PAR-32bd440: only the host's had it): this seat's own living units, the
	// host's or a guest's (Game.my_units, its seat primitives).
	const AEICampaignViewController* Seat = Cast<AEICampaignViewController>(GetWorld()->GetFirstPlayerController());
	const bool bOn = Seat && Seat->GetViewTarget() == this && DirectMode < 2 && EIOptions::Get("camera_style") == 1 && EIOptions::Get("cam_see_through") == 1;
	if (!bOn)
	{
		if (bSeeThroughActive)
		{
			Map->SeeThroughClear();
			bSeeThroughActive = false;
		}
		return;
	}
	bSeeThroughActive = true;
	TArray<FVector> Feet;
	TArray<uint64> Mine;
	Seat->SeatOwnLivingUnits(Mine);
	for (const uint64 Id : Mine)
	{
		const AActor* Body = Seat->SeatOwnBody(Id);
		FVector At;
		if (Body && !Body->IsHidden() && Seat->SeatUnitFeet(Id, At)) Feet.Add(At);
	}
	Map->SeeThroughUpdate(Camera->GetComponentLocation(), Feet, Dt);
}
