#include "EIPlayerController.h"
#include "EIDirectInput.h"
#include "EIControlGuide.h"
#include "EITravelMap.h"
#include "EITouchActions.h"
#include "EnhancedInputSubsystems.h"
#include "InputMappingContext.h"
#include <utility>

#include "Components/CapsuleComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Dom/JsonObject.h"
#include "EIAudioSubsystem.h"
#include "EIDirectAim.h"
#include "EIFormats_direct.h"
#include "EIFormats_interaction.h"
#include "EIFormats_input_time.h"
#include "EIBriefings.h"
#include "EICameraPawn.h"
#include "EILoadingScreen.h"
#include "EICampaignSubsystem.h"
#include "EIFigureComponent.h"
#include "EILever.h"
#include "EIPlayGameMode.h"
#include "EIOptions.h"
#include "EIGridNav.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerInput.h"
#include "NavigationSystem.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"

AActor* AEIPlayerController::DirectViewSubject() const
{
	return HasDirectView() ? DirectUnit.Get() : nullptr;
}

AActor* AEICampaignViewController::FieldDirectBody() const
{
	// direct_control.gd _process on every seat (CL-437): on := active(); u := leader() (direct_control.gd:191-193). A
	// chosen view holds u while there is one, and usable() refuses only its control (direct_control.gd:254-269: no
	// capture, _fire off, _neutral, the walk stopped). The host's TickDirectView had given the view up, back to the
	// tactical camera, under any refusal but the journal, the camp and the objectives (a talk, a film, the loading
	// cover, the leave box, an Esc load); a guest's kept it while its leader was drawn. The seat's body for the
	// leader is its primitive (SeatDirectBody: the host's unit, a guest's drawn replica).
	const uint64 Leader = FieldDirectLeader();
	return Leader ? SeatDirectBody(Leader) : nullptr;
}

ei::direct::ControlFrame AEICampaignViewController::FieldDirectStep(ei::direct::ControlInput Input, float& Heading, float& Tilt, bool& bWaitNeutral) const
{
	Input.steerable = SeatDirectSteers() && !FieldDirectPaused();
	const auto Frame = ei::direct::interpret(Input, Heading, Tilt, bWaitNeutral);
	Heading = Frame.heading;
	Tilt = Frame.tilt;
	return Frame;
}

bool AEICampaignViewController::FieldDirectAims() const
{
	// A shown cursor (Tab's pointer, the aim wheel) points at the screen: neither the aim nor the facing follows it.
	return !FieldDirectCursor();
}

void AEICampaignViewController::FieldDirectLegs(const ei::direct::ControlFrame& Frame, bool bSprint, float DeltaSeconds)
{
	// CL-976: the walk of a direct view on every seat: steer, with one start per walk (FieldSteerStart, CL-502), or
	// stop and face the view. A stopped clock holds the facing on the authority (FaceDirectHeading, CL-554).
	if (Frame.moving)
	{
		if (SeatDirectSteer(Frame, bSprint, DeltaSeconds)) FieldSteerStart(SeatDirectHeld());
		return;
	}
	SeatStopDirectMove();
	if (!SeatDirectPointer()) SeatDirectFace();
}

bool AEIPlayerController::SeatDirectSteer(const ei::direct::ControlFrame& Frame, bool bSprint, float DeltaSeconds)
{
	AEIUnit* Leader = DirectUnit.Get();
	AEIUnitAI* AI = Leader ? Cast<AEIUnitAI>(Leader->GetController()) : nullptr;
	if (AI) return Leader->ApplyDirectSteering(*AI, this, FVector(Frame.x, Frame.y, 0.0), bSprint, DirectHeading, DeltaSeconds);
	StopDirectMove();
	return false;
}

void AEIPlayerController::SeatDirectFace()
{
	AEIUnitAI* AI = DirectUnit.IsValid() ? Cast<AEIUnitAI>(DirectUnit->GetController()) : nullptr;
	if (AI) AI->FaceDirectHeading(DirectHeading);
}

bool AEIPlayerController::SeatDirectSteers() const
{
	const AEIUnit* Leader = DirectUnit.Get();
	return Leader && Leader->DirectSteeringScale() > 0;
}

bool AEICampaignViewController::FieldDirectPaused() const
{
	// The field's pause over a direct view, one rule on every seat (CL-451, CL-452): the seat's paused clock
	// (SeatFieldPaused: the host's world, a guest's view of the host's clock), not the aim wheel's own pause
	// (SeatAimWheelPause, CL-412). As in Godot (Q-56, owner 2026-11-29: "make it work like in godot") it keeps the view,
	// its mouse look and its view changes: usable() and can_switch() never ask the pause (direct_control.gd:160-166,
	// 293-299); attack(), interact() and cast_self() do (FieldDirectControlAllowed). The host's seat had let the look
	// go under any pause since the playtest of 2026-11-10.
	return SeatFieldPaused() && !SeatAimWheelPause();
}

bool AEICampaignViewController::FieldDirectCovered() const
{
	// direct_control.gd _process's `not can` for a held view on every seat (CL-451; direct_control.gd:191-193, 254,
	// 264-269): a chosen view with its leader's body (FieldDirectBody) whose control usable(true) refuses: the pad's
	// field (FieldPadReady: the session's world, the seat's camera as the view, a screen, panel, talk, film or the
	// loading cover over it, the window's and a text field's focus; the aim wheel let through). The pause is not asked
	// (Q-56: Godot's usable() keeps the view in a pause). The host's TickDirectView had asked its usable view, the objectives and the topic picker
	// once the view had taken its leader, and its PlayerTick the pause; a guest's TickHUD asked only its own screens,
	// so outside the session's world, under the host's map or with its camera not the view it kept looking and walking.
	return FieldDirectView() && FieldDirectBody() && !FieldPadReady();
}

void AEICampaignViewController::FieldCoverDirect()
{
	// `not can` on every seat (CL-451; direct_control.gd:264-269): no capture (_capture(false)), _fire off (the
	// buffered strike dropped), the walk stopped (field()._stop_moving), _neutral and the posture's hold cancelled
	// (_advance_posture). The view keeps its leader. A guest's copy had stopped no walk.
	SeatCancelDirectInput();
	SeatStopDirectMove();
	SeatReleaseMouseLook();
	bShowMouseCursor = true;
	SeatDirectHoldNeutral();
}

void AEICampaignViewController::FieldDirectTake(AEICameraPawn* Cam, AActor* Body, uint64 Leader)
{
	// direct_control.gd _process: `on and _hero != u` stops the old hero's walk (stop_move) and takes u with its facing
	// and _neutral; the pointer is kept. The view's first leader keeps the tactical pose (_set_active(true)). CL-336:
	// the host's switch had not waited for neutral, a guest's had dropped the pointer.
	if (!Body) return;
	if (SeatDirectHeld()) SeatDirectLetGo();
	else if (Cam && !DirectPose.bSaved)
	{
		Cam->GetPose(DirectPose.At, DirectPose.Yaw, DirectPose.Distance, DirectPose.Tilt);
		DirectPose.bSaved = true;
	}
	// PAR-0aad55f: only the heading follows the new hero; the player's pitch stays (Godot's tilt member). Before: -7.
	SeatDirectHold(Leader, Body, Body->GetActorRotation().Yaw, SeatDirectTiltNow());
	SeatDirectHoldNeutral();
	if (Cam) Cam->SetPanInput(FVector2D::ZeroVector);
}

void AEICampaignViewController::FieldDirectRelease(AEICameraPawn* Cam)
{
	// _set_active(false): the held unit back to its orders, the tactical camera as it was before, centred on the hero
	// the view held (is_instance_valid(_hero): center_on). CL-336: the host's had centred on the selected leader.
	const uint64 Held = SeatDirectHeld();
	AActor* Hero = SeatDirectHeldBody();
	if (Held) SeatDirectLetGo();
	if (Cam)
	{
		Cam->SetDirectActor(nullptr, nullptr, 1, 0.0f, 0.0f);
		if (DirectPose.bSaved)
		{
			Cam->SetPose(DirectPose.At, DirectPose.Yaw, DirectPose.Distance, DirectPose.Tilt);
			DirectPose.bSaved = false;
			if (Hero && !FieldDirectView())
			{
				Cam->Focus(Hero->GetActorLocation());
				SeatDirectFollow(Held, Hero);
			}
		}
	}
	SeatDirectHoldNeutral();
}

bool AEICampaignViewController::FieldDirectSwitchReady() const
{
	// switch_view, cycle_view and handle_input's direct_tactical ask can_switch on every seat (CL-452;
	// direct_control.gd:309-310, 329-330, 345-346): FieldControlReady (the session's world, a leader, the field taking
	// input, the aim wheel shut); a pause does not refuse it (Q-56). The host's cycle had asked its usable view, which
	// lets the aim wheel through; a guest's key, pad and option view changes asked nothing.
	return FieldControlReady();
}

AActor* AEIPlayerController::SeatDirectBody(uint64 Leader) const
{
	// FieldDirectBody's host primitive (CL-437): the selected unit with that key.
	for (const TWeakObjectPtr<AEIUnit>& W : Selected)
		if (AEIUnit* U = W.Get(); U && uint64(U->GetUniqueID()) == Leader) return U;
	return nullptr;
}

void AEIPlayerController::SeatDirectHoldNeutral()
{
	// FieldCoverDirect's host primitive (CL-451): the stick waits for neutral, the posture key's hold ends and mouse
	// look starts from a fresh delta.
	bDirectWaitNeutral = true;
	PostureHeld = -1.0f;
	bHaveLastMouse = false;
}

uint64 AEIPlayerController::SeatDirectHeld() const
{
	return DirectUnit.IsValid() ? uint64(DirectUnit->GetUniqueID()) : 0;
}

AActor* AEIPlayerController::SeatDirectHeldBody() const
{
	return DirectUnit.Get();
}

void AEIPlayerController::SeatDirectHold(uint64 Leader, AActor* Body, float Heading, float Tilt)
{
	// FieldDirectTake's host primitive (CL-336): its unit's AI under direct control.
	AEIUnit* Unit = Cast<AEIUnit>(Body);
	DirectUnit = Unit;
	if (AEIUnitAI* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr) AI->SetDirectControlled(true);
	DirectHeading = Heading;
	DirectTilt = Tilt;
}

void AEIPlayerController::SeatDirectLetGo()
{
	// The held unit's walk stopped and its AI back to its orders (CL-336).
	StopDirectMove();
	if (AEIUnit* Previous = DirectUnit.Get())
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(Previous->GetController())) AI->SetDirectControlled(false);
	DirectUnit.Reset();
}

void AEIPlayerController::SeatDirectFollow(uint64 Leader, AActor* Body)
{
	if (AEICameraPawn* Cam = CameraPawn()) Cam->Follow(Body);
}

bool AEIPlayerController::DirectUsable() const
{
	// The aimed-strike wheel's own pause keeps the view (CL-412; direct_control.gd usable() never asks the pause);
	// nor does any other pause (Q-56).
	// usable(true) (direct_control.gd:161-166): leader() over the pad's field (FieldPadReady, CL-432), which lets the
	// aim wheel through.
	// A pause keeps it, as Godot's usable() (Q-56); a strike, a use and a self-cast still refuse it
	// (FieldDirectControlAllowed).
	return FieldDirectLeader() != 0 && FieldPadReady();
}

bool AEICampaignViewController::FieldPadReady() const
{
	// pad_field.gd takes_input (pad_field.gd:105-113) on every seat (CL-432): the session's world, hud.blocks_camera and
	// the text field's focus (FieldTakesInput; the loading cover is in both seats' SeatFieldOpen). It asks no leader and
	// lets the aim wheel through (_on_action, pad_field.gd:598-604, gives the press to the wheel). The host's copy had
	// asked a leader on the campaign's field and the local overlays, without its SeatFieldOpen's screens and panels; a
	// guest's asked FieldReady (a leader, the wheel shut), and its pad orders no gate at all. The pause is not asked:
	// Godot takes the pad's A, ring picks and wheel orders in the active pause.
	return SeatFieldSession() && FieldTakesInput();
}

bool AEIPlayerController::DirectAiming() const
{
	// attack()'s gate, every seat's (CL-359): DirectUsable's field and pause, which the wheel refuses here.
	return FieldDirectControlAllowed();
}

bool AEICampaignViewController::FieldDirectControlAllowed() const
{
	// direct_control.gd usable() (active, a leader, no wheel, no screen over the field) with attack()'s pointer and
	// pause. The wheel is the field's own (FieldOpenAimWheel); the click that closed it is FieldDirectStrike's.
	// usable()'s field is the pad's gate on every seat (FieldPadReady, CL-435: the session's world, hud.blocks_camera,
	// the window's focus and a text field's, direct_control.gd:161-166, 177-180). The host's seat had asked it, a
	// guest's only !HUDFieldBlocked: it struck and interacted outside the session's world, with the host's map open
	// or with its camera not the view.
	return FieldDirectView() && SeatDirectDriving() && !SeatDirectPointer() && !bAimWheelOpen && FieldPadReady()
		&& !SeatFieldPaused();
}

bool AEICampaignViewController::FieldDirectCursor() const
{
	// direct_control.gd:263-264 _capture(can and ... not field()._keyboard_aim) on every seat (CL-433): Tab's pointer
	// or the open aim wheel frees the cursor. The click that closed the wheel is spent by it (pad_field.gd:872-877) and
	// the mouse is captured again at once; a guest's copy had counted that click while held (bAimWheelClickHeld), so
	// its cursor stayed and its look stopped until the release. The held click keeps FieldDirectStrike's rule alone.
	return SeatDirectPointer() || bAimWheelOpen;
}

bool AEICampaignViewController::FieldTakeAimWheelClick()
{
	// The release of the click that closed the aim wheel on every seat (CL-454): pad_field.gd:876 spends the press, so
	// game.gd never began its click (_dragging, game.gd:829-844) and its release is no world click. The seat's world
	// click takes it (the host's OnClickEnd, a guest's HUDLeftRelease); FieldAimTick ends a click whose release never
	// came. A guest's copy had held it until its aim tick saw the button up, and the host's outlived a click pressed
	// and released in one frame, so the next click's release was eaten and its direct view's button did not strike.
	return std::exchange(bAimWheelClickHeld, false);
}

int32 AEICampaignViewController::FieldChooseView(int32 Current, int32 Chosen, bool bKey)
{
	// switch_view and cycle_view on every seat (CL-464; direct_control.gd:302-340): the pad's chosen view or the key's
	// cycle asks can_switch (FieldDirectSwitchReady, CL-452) and _set_view_mode saves the view as control_mode, so a
	// chosen view leaves Auto. active()'s wants (Auto following the input in use, the option's view:
	// direct_control.gd:138-148, FieldViewFor) ask nothing and save nothing. The host's TickDirectView had saved for a
	// chosen view or outside Auto (the option's own view once more), a guest's TickGuestDirect on every request. The
	// key cycles from the seat's view, as both seats' copies did (cycle_view reads control_mode).
	if ((Chosen < 1 && !bKey) || !FieldDirectSwitchReady()) return 0;
	const int32 View = Chosen >= 1 ? Chosen : Current == 3 ? 1 : Current + 1;
	EIOptions::Keep("control_mode", View);
	return View;
}

bool AEICampaignViewController::FieldClickRefused() const
{
	// game.gd _unhandled_input's left button on every seat (CL-465; game.gd:809-834): direct.handle_input takes it while
	// the direct view's control is usable() without the pointer (direct_control.gd:363-369; FieldDirectControlAllowed,
	// with attack()'s pause, so a covered view's shown cursor clicks as a tactical one), the aim wheel spends the press
	// that closes it (pad_field.gd:872-877: shown, or that click held) and hud.blocks_input refuses it (SeatClicksCovered).
	// The host's OnClickStart had asked DirectAiming and FieldInputBlocked, not the held closing click; a guest's
	// HUDLeftClick its leader driven without the pointer (HUDMouseLooks: under the cover its shown cursor clicked
	// nothing), HUDClicksBlocked and HUDClickTaken.
	return FieldDirectControlAllowed() || FieldAimWheelUp() || bAimWheelClickHeld || SeatClicksCovered();
}

bool AEICampaignViewController::FieldDirectStrikeAllowed() const
{
	return FieldDirectControlAllowed() && !SeatDirectLeaderBlocked() && !SeatDirectWaitNeutral();
}

bool AEICampaignViewController::FieldDirectStrikeDue(AActor& Leader, bool bHeld, bool bPressed)
{
	const bool bTargeting = SeatChoiceArmed();
	const bool bAllowed = FieldDirectControlAllowed() && !SeatDirectLeaderBlocked();
	// _process's direct_cancel: a buffered strike goes when control is refused; a picked spell or belt item waiting
	// for its target replaces it.
	if (!bAllowed || bTargeting)
	{
		SeatCancelDirectInput();
		++FieldDirectCancels;
	}
	// attack(): nothing before the stick came back to neutral (_neutral).
	if (!FieldDirectStrikeAllowed()) return false;
	// arm_targeting: a picked spell or belt item takes a fresh press, holding casts nothing (the pad's trigger
	// keeps its own rule, ReadDirectTrigger).
	return DirectAttackDue(Leader, bTargeting, bHeld && !bTargeting, bPressed);
}

bool AEICampaignViewController::FieldDirectStrike(AActor& Leader, const EIDirectInput::FBindings& Keys)
{
	// The attack key and the button; not the click that closed the aimed-strike wheel (bAimWheelClickHeld), nor a
	// press the wheel or an aim taken back spent this frame.
	const bool bMouse = !bAimWheelClickHeld && !FieldPressTaken();
	const bool bHeld = EIDirectInput::AttackHeld(*this, Keys, bMouse);
	const bool bPressed = EIDirectInput::Read(*this, Keys, TEXT("direct_attack"), EIDirectInput::EKeyState::Pressed)
		|| (bMouse && WasInputKeyJustPressed(EKeys::LeftMouseButton));
	return FieldDirectStrikeDue(Leader, bHeld, bPressed);
}

bool AEIPlayerController::SeatDirectLeaderBlocked() const
{
	const AEIUnit* U = DirectUnit.Get();
	return U && U->bScriptBlocked;
}

void AEIPlayerController::StopDirectMove()
{
	if (AEIUnit* U = DirectUnit.Get()) U->StopDirectSteering();
}

void AEIPlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
	CancelDirectInput();
	RemoveAimWheel();
	if (TouchActions.IsValid())
	{
		if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
		{
			Viewport->RemoveViewportWidgetContent(TouchActions.ToSharedRef());
		}
		TouchActions.Reset();
	}
	ReleaseInputDeviceObserver();
	if (AEIUnit* U = DirectUnit.Get())
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController())) AI->SetDirectControlled(false);
	SetDirectMouseLook(false);
	ReleaseGameCursor();
	StopDirectMove();
	Super::EndPlay(Reason);
}

EMouseLockMode EIDirectInput::LookLockMode(bool bLooking, int32 ConfineMouse)
{
	return bLooking || ConfineMouse != 0 ? EMouseLockMode::LockAlways : EMouseLockMode::DoNotLock;
}

void AEICampaignViewController::HandleDirectObjectivesKey(const EIDirectInput::FBindings& Bindings)
{
	if (EIDirectInput::Read(*this, Bindings, TEXT("direct_quests"), EIDirectInput::EKeyState::Pressed)) SeatOpenQuests();
}

void EIDirectInput::SetMouseLook(APlayerController& PC, bool bOn, bool& bCaptured)
{
	// Test runs inject the viewport inputs without taking the desktop mouse.
	// Interactive mouse look uses relative counts. Tab or a modal widget releases capture.
	const bool bWant = bOn && !FApp::IsUnattended() && FSlateApplication::IsInitialized() && FSlateApplication::Get().IsActive();
	if (bCaptured == bWant) return;
	ULocalPlayer* Local = PC.GetLocalPlayer();
	UGameViewportClient* Viewport = PC.GetWorld() ? PC.GetWorld()->GetGameViewport() : nullptr;
	if (Local && Viewport)
	{
		const TSharedPtr<SViewport> Widget = Viewport->GetGameViewportWidget();
		FReply& Reply = Local->GetSlateOperations();
		// GitHub #238: mouse look keeps the hidden pointer inside the game window, as the remake's
		// Input.MOUSE_MODE_CAPTURED (game/direct_control.gd); unlocked, it drifted onto another monitor.
		// LockAlways keeps the lock over mouse-up. The released pointer obeys confine_mouse.
		Viewport->SetMouseLockMode(LookLockMode(bWant, EIOptions::Get("confine_mouse")));
		if (bWant && Widget.IsValid())
		{
			Reply.UseHighPrecisionMouseMovement(Widget.ToSharedRef()).SetUserFocus(Widget.ToSharedRef()).LockMouseToWidget(Widget.ToSharedRef());
			Viewport->SetMouseCaptureMode(EMouseCaptureMode::CapturePermanently_IncludingInitialMouseDown);
		}
		else
		{
			Reply.ReleaseMouseCapture().ReleaseMouseLock();
			Viewport->SetMouseCaptureMode(EMouseCaptureMode::CaptureDuringMouseDown);
		}
	}
	bCaptured = bWant;
}

void AEIPlayerController::SetDirectMouseLook(bool bOn)
{
	EIDirectInput::SetMouseLook(*this, bOn, bDirectCaptured);
}

bool AEIPlayerController::DirectHeld(const TCHAR* Action) const
{
    return EIDirectInput::Read(*this, DirectKeys, Action, EIDirectInput::EKeyState::Held);
}

FString AEIPlayerController::DirectKeyLabel(const TCHAR* Action) const
{
	// key_label: the first key of the direct page's action, "—" without one.
	const TArray<FKey>* Keys = DirectKeys.Find(Action);
	return Keys && Keys->Num() > 0 ? (*Keys)[0].GetDisplayName(false).ToString() : FString(TEXT("—"));
}

bool AEIPlayerController::DirectJustPressed(const TCHAR* Action) const
{
    return EIDirectInput::Read(*this, DirectKeys, Action, EIDirectInput::EKeyState::Pressed);
}

void AEIPlayerController::SyncDirectContext(bool bOn)
{
	// DirectControl.handle_input: while a direct view has the keys, its bindings
	// hide the tactical actions on the same keys; a released pointer gives them back.
	if (bOn == bDirectContextOn || !DirectContext) return;
	const ULocalPlayer* Local = GetLocalPlayer();
	UEnhancedInputLocalPlayerSubsystem* Sub = Local ? Local->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
	if (!Sub) return;
	if (bOn) Sub->AddMappingContext(DirectContext, 100);
	else Sub->RemoveMappingContext(DirectContext);
	bDirectContextOn = bOn;
}

void AEIPlayerController::StripFollow()
{
	FieldStripClick(EIFieldTargetMode::Follow);  // the strip's click on every seat, with its check (CL-447)
}

void AEIPlayerController::StripScience()
{
	FieldStripClick(EIFieldTargetMode::Science);  // the strip's click on every seat, with its check (CL-447)
}

void AEIPlayerController::ApplyControlMode()
{
	// The Options screen's control_mode, at once, with every seat's device rule (FieldViewFor, CL-448).
	const int32 Want = FieldViewFor(EIOptions::Get("control_mode"));
	if (Want != DirectMode) PadViewRequest = Want;
}

void AEIPlayerController::DirectPosture(float DeltaTime, AEIUnit* Leader)
{
    const int32 Gait = EIDirectInput::Posture(*this, DirectKeys, PostureHeld, Leader->Gait());
    if(Gait>=0)SetSelectionGait(Gait);
}

bool AEIPlayerController::TickDirectView(float DeltaTime)
{
	AEICameraPawn* Cam = CameraPawn();
	if (!Cam) return false;
	if (EIOptions::Get("control_mode") == 0 && PadViewRequest < 0)
	{
		// DirectControl.wants: Auto follows the input device in use (FieldViewFor, every seat's, CL-448).
		const int32 Want = FieldViewFor(0);
		if (Want != DirectMode) PadViewRequest = Want;
	}
	UpdateDirectFeedback(DeltaTime);
	DirectSmokeInput();
	DirectMeleeSmoke();
	DirectEscapeSmoke();
	DirectMusicSmoke();
	StanceAttackSmoke();
    DirectRangedSmoke();
	DirectMotionSmoke();
	const int32 PadView=std::exchange(PadViewRequest,-1);
	const bool bPadViewChosenNow=std::exchange(bPadViewChosen,false) && PadView>=1;
	const bool bTacticalKey = DirectJustPressed(TEXT("direct_tactical"));
	const bool bCycle = bTacticalKey || PadView>=1;
	// Auto's and the option's view (the Auto read above, ApplyControlMode) are active()'s wants, which ask nothing and
	// save nothing (direct_control.gd:146-148), as a guest's TickGuestDirect; the key and the pad's chosen view are
	// switch_view's and cycle_view's (FieldChooseView, CL-464).
	const bool bWantsView = PadView>=1 && !bPadViewChosenNow;
	if (DirectMode == 1 && !bCycle && !DirectUnit.IsValid()) { CancelDirectInput(); return false; }
	// direct_control.gd _process's u := leader() with its body: every seat's (FieldDirectBody, CL-437).
	AEIUnit* Leader = Cast<AEIUnit>(FieldDirectBody());
	// switch_view / cycle_view, every seat's (FieldChooseView: can_switch, CL-452, and _set_view_mode's save, CL-464);
	// the wants go through unsaved. Before the cover, as on a guest: a view set in Options over a held one had been lost.
	const int32 Chosen = bCycle ? FieldChooseView(DirectMode, bPadViewChosenNow ? PadView : -1, bTacticalKey) : 0;
	if (Chosen || bWantsView)
	{
		const int32 From = DirectMode;
		DirectMode = Chosen ? Chosen : PadView;
		if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this)) Campaign->LocalViewMode = DirectMode;
		FieldDirectViewChange(From, DirectMode);  // every seat's (CL-498)
	}
	// The topic picker needs the mouse but does not take over the camera; neither does anything else usable() refuses
	// (a screen or panel over the field, the objectives, a talk, a film, the loading cover, an Esc load): direct_control.gd
	// keeps the view while it has its leader (on and u) and gives up only the control (CL-437), one rule on every seat
	// (FieldDirectCovered, FieldCoverDirect, CL-451), before the view has taken its leader too (not can: _neutral).
	const bool bUsable = Leader && DirectUsable();
	const bool bCovered = FieldDirectCovered();
	if (bCovered)
	{
		FieldCoverDirect();
		SyncDirectContext(false);  // the host's Enhanced Input mapping gives the screen its tactical keys (a guest polls)
		return true;
	}
	SyncDirectContext(DirectMode != 1 && bUsable && !bDirectPointer);
	if (DirectMode == 1 || !bUsable)
	{
		CancelDirectInput();
		SetDirectMouseLook(false);
		PostureHeld = -1.0f;
		// _set_active(false) on every seat (FieldDirectRelease, CL-336): the pose back, centred on the hero it held.
		if (DirectUnit.IsValid()) FieldDirectRelease(Cam);
		bShowMouseCursor = true;
		return DirectMode != 1;
	}
	if (DirectUnit.Get() != Leader)
	{
		// The view takes its leader on every seat (FieldDirectTake, CL-336).
		CancelDirectInput();
		FieldDirectTake(Cam, Leader, uint64(Leader->GetUniqueID()));
		Cam->SetTurnInput(0.0f);
	}
	FieldDirectPointerTick();
	// DirectControl.usable(true): the aimed-strike wheel frees the pointer; the legs keep walking (every seat's
	// FieldDirectCursor, CL-433).
	bShowMouseCursor = FieldDirectCursor();
	SetDirectMouseLook(!bShowMouseCursor);
	// The aim follows the view on every seat (FieldDirectAims); FieldDirectStrike drops a buffered strike (CL-359).
	AEIUnitAI* DirectAI = FieldDirectAims() ? Cast<AEIUnitAI>(Leader->GetController()) : nullptr;
	if (DirectAI)
	{
        const auto View = EIDirectAim::ReadCameraView(*this, EIDirectAim::Muzzle(Leader));
        DirectAI->UpdateDirectAim(View.Offset, View.Direction);
	}
    const auto Frame = FieldDirectStep(EIDirectInput::Sample(*this, DirectKeys, PadMoveInput, DirectMode, bDirectPointer, bAimWheelOpen),
        DirectHeading, DirectTilt, bDirectWaitNeutral);
	// handle_input's keys under `usable() and not pointer` on every seat (FieldDirectControlAllowed, CL-453;
	// direct_control.gd:363): the interact key, the quests and the posture; the open aim wheel takes them (CL-436).
	const bool bDirectKeys = FieldDirectControlAllowed();
	if (!bDirectKeys) PostureHeld = -1;
	if (bDirectKeys)
	{
		// The interact key: a selected friendly spell on oneself (cast_self), else the interaction, as on every seat
		// (FieldDirectInteractKey, CL-358).
		if (DirectJustPressed(TEXT("direct_interact"))) FieldDirectInteractKey();
		HandleDirectObjectivesKey(DirectKeys);
		DirectPosture(DeltaTime, Leader);
	}
	// DirectControl._fire and _repeat, attack() and _process's direct_cancel: every seat's (FieldDirectStrike, CL-359).
	if (FieldDirectStrike(*Leader, DirectKeys)) DirectAction(false);
	// view_target: a portrait double-clicked with the pointer up is watched until the pointer goes (focus_portrait).
	// view_target, every seat's (FieldDirectViewTarget, CL-500).
	AEIUnit* Viewed = Cast<AEIUnit>(FieldDirectViewTarget(Leader));
	if (!Viewed) Viewed = Leader;
	Cam->SetDirectTarget(Viewed, DirectMode, DirectHeading, DirectTilt);
	FieldDirectLegs(Frame, DirectHeld(TEXT("direct_sprint")), DeltaTime);
	return true;
}

FVector2D AEIPlayerController::VillageSteering(AEIUnit& Unit, const FVector& Direction, float DeltaTime) const
{
	const FVector Feet = Unit.GetNavAgentLocation();
	const float Step = FMath::Max(12.0f, Unit.GetCharacterMovement()->GetMaxSpeed() * FMath::Clamp(DeltaTime, 0.0f, 0.1f));
	// _do_direct_move: never out of a village's circle, only along it; the way to an open
	// exit stays free. A step that leaves it tries each axis alone, as at a wall.
	FVector Heading = Direction;
	if (OutsideVillageStep(Feet, Feet + Direction * Step))
	{
		const FVector X(Direction.X, 0.0, 0.0), Y(0.0, Direction.Y, 0.0);
		const FVector First = FMath::Abs(Direction.X) >= FMath::Abs(Direction.Y) ? X : Y, Second = FMath::Abs(Direction.X) >= FMath::Abs(Direction.Y) ? Y : X;
		Heading = !OutsideVillageStep(Feet, Feet + First * Step) ? First : !OutsideVillageStep(Feet, Feet + Second * Step) ? Second : FVector::ZeroVector;
	}
    return FVector2D(Heading.X, Heading.Y);
}

void AEIPlayerController::CancelDirectInput()
{
    if(auto* U=DirectUnit.Get())if(auto* AI=Cast<AEIUnitAI>(U->GetController()))AI->CancelDirectInput();
}
bool AEIPlayerController::DirectInputPending() const
{
    const auto* U=DirectUnit.Get();const auto* AI=U?Cast<AEIUnitAI>(U->GetController()):nullptr;
    return AI && AI->DirectInputPending();
}
void AEIPlayerController::DirectAttackInput(AEIUnitAI* AI, AEIUnit* U, const FVector& Direction, int32 Aim)
{
    AI->SubmitDirectAttack(Direction,Aim,true);
}

void AEICampaignViewController::ApplyDirectAttack(AActor& Subject, const EIDirectAim::CameraView& View,
    bool bTargeting, TFunctionRef<bool()> Strike, TFunctionRef<void(const EIDirectAim::SpellTarget&)> CastAt)
{
    const bool bVillage = SeatVillage();
    if (bVillage || bTargeting) SeatCancelDirectInput();
    if (!bVillage)
    {
        if (bTargeting) CastAt(EIDirectAim::PickSpellTarget(Subject, View.Eye, View.Direction));
        else if (!Strike()) return;
    }
    DirectRepeat.fired(GetWorld()->GetRealTimeSeconds());
}

void AEIPlayerController::DirectAction(bool bInteract)
{
	// direct_control.gd interact(): every seat's (FieldDirectInteract, CL-358).
	if (bInteract)
	{
		FieldDirectInteract();
		return;
	}
	AEIUnit* U = DirectUnit.Get();
	AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
	if (!AI || !DirectAiming() || SeatDirectLeaderBlocked()) { CancelDirectInput(); return; }
	const auto View = EIDirectAim::ReadCameraView(*this, EIDirectAim::Muzzle(U));
	ApplyDirectAttack(*U, View, !PendingSpell.IsEmpty(), [&]()
	{
		AI->UpdateDirectAim(View.Offset, View.Direction);
		DirectAttackInput(AI, U, View.Direction, HeldAim());
		return true;
	}, [&](const EIDirectAim::SpellTarget& Target)
	{
		AEIUnit* T = Cast<AEIUnit>(Target.Body);
		if (!CastOn(T, Target.Ground.GetPtrOrNull(), true, true)) return;
		CastOn(T, Target.Ground.GetPtrOrNull(), false, true);
		PendingSpell.Reset();
		PendingBelt.Reset();
	});
}

bool AEIPlayerController::SeatInteractExit(int32 Exit, const FVector& At)
{
	AEIUnit* U = DirectUnit.Get();
	AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
	if (!AI) return false;
	// Authority: the exit rule a guest's move meets on the host too (EICoopCommandFacade ExitPlan). If already inside,
	// only arm the exit: a centre-point path here can replan against the zone boundary while the player waits.
	const auto Plan = ei::controls::exitInteraction(Exit, OpenExitAt(At), OpenExitAt(U->FeetLocation()));
	if (Plan == ei::controls::ExitInteraction::Refuse) return false;
	if (Plan == ei::controls::ExitInteraction::Approach) AI->OrderMove(At, false);
	NoteMoveOrder(At, true, true);
	return true;
}

void AEIPlayerController::DirectSmokeInput()
{
	static const bool bSmoke = FParse::Param(FCommandLine::Get(), TEXT("EIPlayDirect"));
	if (!bSmoke || Selected.IsEmpty() || !Selected[0].IsValid() || !DirectUsable()) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (DirectSmokeAt < 0.0) DirectSmokeAt = Now;
	const double Age = Now - DirectSmokeAt;
	const float Times[] = {1, 1.25f, 1.9f, 2.15f, 2.6f, 4.6f, 5.0f, 5.3f, 5.7f, 6.0f, 6.5f, 6.8f};
	const FKey Keys[] = {EKeys::F6,EKeys::F6,EKeys::F6,EKeys::F6,EKeys::W,EKeys::W,EKeys::Tab,EKeys::Tab,EKeys::Tab,EKeys::Tab,EKeys::F6,EKeys::F6};
	if (DirectSmokeStep >= UE_ARRAY_COUNT(Times) || Age < Times[DirectSmokeStep]) return;
	if (DirectSmokeStep == 4 && (Selected[0]->InAction() || Selected[0]->bScriptBlocked))
	{
		// The zone1 start plays the hero's wake clip (uspecial25, about 7.4 s; Session._start_pose, ei::script::wakesUp),
		// during which he cannot walk (CL-608): the walk waits for it, the later steps keeping their spacing.
		DirectSmokeAt += GetWorld()->GetDeltaSeconds();
		return;
	}
	if (DirectSmokeStep == 4)
	{
		// The walk was laid out along UE yaw -90, open ground from the zone1 deploy spot. Since ACC-53f4846 the party
		// faces away from the map centre, where the stone blocks stop the walk after 1.1 m (2 m along -90; CL-608), so
		// the view is turned to the fixture's heading first (as EIDirectRangedSmoke does).
		constexpr double FixtureYaw = -90.0;
		if (FMath::Abs(FMath::FindDeltaAngleDegrees(DirectHeading, FixtureYaw)) > 0.5) { DirectHeading = FixtureYaw; return; }
		DirectSmokeOrigin = Selected[0]->GetActorLocation();
		DirectSmokeHeading = DirectHeading;
		InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseX, IE_Axis, 40.0f, 1));
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayDirectDown")))
			InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseY, IE_Axis, -440.0f, 1));
	}
	if (DirectSmokeStep == 5)
	{
		DirectWalkDistance = FVector::Dist2D(DirectSmokeOrigin, Selected[0]->GetActorLocation());
		DirectLookSigned = FMath::FindDeltaAngleDegrees(DirectSmokeHeading, DirectHeading);
		DirectLookDegrees = FMath::Abs(DirectLookSigned);
	}
	if (DirectSmokeStep == 2 && PlayerCameraManager) DirectThirdFov = PlayerCameraManager->GetFOVAngle();
	if (DirectSmokeStep == 5 && PlayerCameraManager) DirectFirstFov = PlayerCameraManager->GetFOVAngle();
	if (DirectSmokeStep == 2 || DirectSmokeStep == 5 || DirectSmokeStep == 8)
	{
		FString Log;
		const TCHAR* Suffix = DirectSmokeStep == 2 ? TEXT("-shoulder.png") : DirectSmokeStep == 5 ? TEXT("-eyes.png") : TEXT("-pointer.png");
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), Log))
			FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(Log, false) + Suffix, true, false);
	}
	const bool bDown = (DirectSmokeStep % 2) == 0;
	InputKey(FInputKeyEventArgs::CreateSimulated(Keys[DirectSmokeStep++], bDown ? IE_Pressed : IE_Released, bDown ? 1.0f : 0.0f));
}

void AEIPlayerController::DirectFields(FJsonObject& J) const
{
    DirectRangedFields(J);
	DirectEscapeFields(J);
	DirectMusicFields(J);
	StanceAttackFields(J);
	DirectMotionFields(J);
	const auto* BufferUnit=DirectUnit.Get();
    const auto* BufferAI=BufferUnit?Cast<AEIUnitAI>(BufferUnit->GetController()):nullptr;
    J.SetNumberField(TEXT("direct_buffer_posts"), BufferAI?BufferAI->DirectBufferPosts:0);
	if (BufferUnit && DirectMeleeVictim.IsValid())
		J.SetNumberField(TEXT("direct_melee_target_distance_cm"), FVector::Dist2D(BufferUnit->FeetLocation(), DirectMeleeVictim->FeetLocation()));
	J.SetNumberField(TEXT("direct_buffer_fired"), BufferAI?BufferAI->DirectBufferFired:0);
	J.SetBoolField(TEXT("direct_buffer_pending"), DirectInputPending());
	J.SetNumberField(TEXT("direct_melee_steps"), DirectMeleeStep);
	J.SetNumberField(TEXT("direct_melee_drift_cm"), DirectMeleeDrift);
	J.SetNumberField(TEXT("direct_click_swings"), DirectClickSwings);
	J.SetNumberField(TEXT("direct_hold_swings"), DirectHoldSwings);
	if (AEIUnit* U = DirectUnit.Get())
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
		{
			J.SetNumberField(TEXT("direct_melee_swings"), AI->DirectSwings);
			J.SetNumberField(TEXT("direct_melee_contacts"), AI->DirectContacts);
		}
	J.SetNumberField(TEXT("direct_view"), DirectMode);
	J.SetNumberField(TEXT("direct_smoke_steps"), DirectSmokeStep);
	J.SetNumberField(TEXT("direct_walk_cm"), DirectWalkDistance);
	J.SetNumberField(TEXT("direct_look_degrees"), DirectLookDegrees);
	J.SetNumberField(TEXT("direct_look_signed"), DirectLookSigned);
	J.SetNumberField(TEXT("direct_first_hfov"), DirectFirstFov);
	J.SetNumberField(TEXT("direct_third_hfov"), DirectThirdFov);
	J.SetBoolField(TEXT("direct_pointer_seen"), bDirectPointerSeen);
	J.SetNumberField(TEXT("direct_eye_parts"), DirectEyeParts);
}

void AEIPlayerController::DirectMeleeSmoke()
{
	if ((!FParse::Param(FCommandLine::Get(), TEXT("EIPlayDirectMelee")) && !FParse::Param(FCommandLine::Get(), TEXT("EIPlayDirectBuffer"))
			&& !FParse::Param(FCommandLine::Get(), TEXT("EIPlayDirectClick")))
		|| Selected.IsEmpty() || !Selected[0].IsValid() || !DirectUsable()) return;
	AEIUnit* U = Selected[0].Get();
	if (U->bScriptBlocked) return;  // the field's opening script must release control first
	const double Now = GetWorld()->GetTimeSeconds();
	if (DirectSmokeAt < 0.0)
	{
		DirectSmokeAt = Now;
		DirectMode = 3;
		EIOptions::Keep("control_mode", 3);  // CL-203: kept as the chosen view, as F6 does; under Auto (control_mode 0, the default) a keyboard key put the view back to tactical
		DirectMeleeOrigin = U->GetActorLocation();
		// Keep a real imported creature, with its normal body and combat stats.
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			if (*It == U) continue;
			if (!DirectMeleeVictim.IsValid() && It->IsAlive() && !It->bPlayerUnit && It->GetSimpleCollisionHalfHeight() > 70.f) DirectMeleeVictim = *It;
			if (AEIUnitAI* AI = Cast<AEIUnitAI>(It->GetController()))
			{
				AI->ScriptStop();
				AI->SetActorTickEnabled(false);
			}
			It->GetCharacterMovement()->StopMovementImmediately();
			It->SetActorHiddenInGame(true);
			It->bScriptHidden = true;
		}
	}
	AEIUnit* T = DirectMeleeVictim.Get();
	if (!T || !DirectUnit.IsValid()) return;
	if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayDirectBuffer"))) { DirectBufferSmoke(U, T, Now); return; }
	if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayDirectClick"))) { DirectClickSmoke(U, Now); return; }
	const float Times[] = {.5f, 1.f, 3.f, 4.f, 6.f, 7.f, 9.f};
	if (DirectMeleeStep >= UE_ARRAY_COUNT(Times) || Now - DirectSmokeAt < Times[DirectMeleeStep]) return;
	// Imported ADB clips have their own recovery lengths. Do not change the
	// next case's geometry until the previous committed strike has completed.
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()); AI && AI->DirectInputBusy()) return;
	if (DirectMeleeStep == 0 || DirectMeleeStep == 2 || DirectMeleeStep == 4)
	{
		const FVector Forward = FRotator(0, DirectHeading, 0).Vector();
		const float Distance = DirectMeleeStep == 0 ? 650.f : DirectMeleeStep == 2 ? -110.f : 110.f;
		T->SetActorLocation(U->FeetLocation() + Forward * Distance + FVector(0, 0, T->GetSimpleCollisionHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
		T->SetActorHiddenInGame(false);
		T->bScriptHidden = false;
		FVector Eye;
		FRotator Look;
		GetPlayerViewPoint(Eye, Look);
		DirectTilt = DirectMeleeStep == 0 ? (T->GetActorLocation() - Eye).Rotation().Pitch : -7.f;
		DirectMeleeDrift = FMath::Max(DirectMeleeDrift, float(FVector::Dist2D(DirectMeleeOrigin, U->GetActorLocation())));
	}
	else if (DirectMeleeStep == 1 || DirectMeleeStep == 3 || DirectMeleeStep == 5)
	{
		// The same entry point as a player's primary click.
		DirectAction(false);
	}
	else DirectMeleeDrift = FMath::Max(DirectMeleeDrift, float(FVector::Dist2D(DirectMeleeOrigin, U->GetActorLocation())));
	++DirectMeleeStep;
}

// GitHub #176: a click (0.15 s, several frames) swings once; a 1.6 s hold keeps swinging. Each count waits for the
// unit to finish and the buffer to empty, so a buffered second swing is counted.
void AEIPlayerController::DirectClickSmoke(AEIUnit* U, double Now)
{
	AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
	if (!AI || Now - DirectSmokeAt < .5 || DirectMeleeStep >= 6) return;
	auto Button = [this](bool bDown)
	{
		InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton, bDown ? IE_Pressed : IE_Released, bDown ? 1.f : 0.f));
	};
	const bool bIdle = !AI->DirectInputBusy() && !DirectInputPending();
	if (DirectMeleeStep == 0 || DirectMeleeStep == 3)
	{
		if (!bIdle) return;
		DirectClickBase = AI->DirectSwings;
		DirectClickAt = Now;
		Button(true);
	}
	else if (DirectMeleeStep == 1 || DirectMeleeStep == 4)
	{
		if (Now - DirectClickAt < (DirectMeleeStep == 1 ? .15 : 1.6)) return;
		Button(false);
	}
	else
	{
		if (!bIdle || Now - DirectClickAt < 2.0) return;
		(DirectMeleeStep == 2 ? DirectClickSwings : DirectHoldSwings) = AI->DirectSwings - DirectClickBase;
	}
	++DirectMeleeStep;
}

void AEIPlayerController::DirectBufferSmoke(AEIUnit* U, AEIUnit* T, double Now)
{
	static const bool bTurnAfterTap = FParse::Param(FCommandLine::Get(), TEXT("EIPlayTurnAfterTap"));
	AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
	if (!AI || Now - DirectSmokeAt < .5 || DirectMeleeStep >= 11) return;
	if (DirectMeleeStep == 0)
	{
		// An initial empty swing, followed by two short taps with different aims.
		// Hold the real target stationary in both CharacterMovement and the map's logic grid.
		T->GetCharacterMovement()->DisableMovement();
		T->SetActorTickEnabled(false);
		const FVector Right = FRotator(0, DirectHeading + 90, 0).Vector();
		T->SetActorLocation(U->FeetLocation() + Right * 110 + FVector(0, 0, T->GetSimpleCollisionHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
		T->SetLogicSpot(T->GetActorLocation());
		T->NoteLogicDrawn(T->GetActorLocation());
		if (auto* Grid = UEIGridNav::Get(T)) Grid->SyncPlacedUnit(T);
		T->bActivityFrozen = true;
		T->SetActorHiddenInGame(false); T->bScriptHidden = false;
		// CL-10: one tap, then wait for its swing (a press on every frame until then posted the buffer each frame).
		static bool bTapped = false;
		if (!bTapped && !AI->DirectInputBusy()) { bTapped = true; DirectAction(false); }
		if (AI->DirectSwings != 1) return;
	}
	else if (DirectMeleeStep == 1) DirectHeading += 180;
	else if (DirectMeleeStep == 2) DirectAction(false);
	else if (DirectMeleeStep == 3) DirectHeading -= 90;
	else if (DirectMeleeStep == 4)
	{
		DirectAction(false);
		if (bTurnAfterTap) DirectHeading += 90;
	}
	else if (DirectMeleeStep == 5)
	{
		if (AI->DirectInputBusy() || DirectInputPending()) return;
		if (!bTurnAfterTap) DirectHeading += 90;
	}
	else if (DirectMeleeStep == 6 || DirectMeleeStep == 7) DirectAction(false);
	else if (DirectMeleeStep == 8)
		InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Tab, IE_Pressed, 1.f));
	else if (DirectMeleeStep == 9)
		InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Tab, IE_Released, 0.f));
	else
	{
		if (AI->DirectInputBusy() || DirectInputPending()) return;
		DirectMeleeDrift = FVector::Dist2D(DirectMeleeOrigin, U->GetActorLocation());
	}
	++DirectMeleeStep;
}
