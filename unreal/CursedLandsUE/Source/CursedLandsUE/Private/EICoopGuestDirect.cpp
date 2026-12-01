#include "EICoopPlayerController.h"
#include "EICameraPawn.h"
#include "EIFigureComponent.h"
#include "EIFormats_coop.h"
#include "EIFormats_direct.h"
#include "EIFormats_coop_hud.h"
#include "EICoopHudState.h"
#include "EIOptions.h"
#include "EIDirectInput.h"
#include "EIFormats_camera.h"
#include "EIGamepadSubsystem.h"
#include "EIUnitView.h"
#include "EIDirectAim.h"
#include "EIPlayerController.h"
#include "Engine/World.h"
#include "GameFramework/PlayerInput.h"

bool AEICoopPlayerController::HUDPointer(float& X, float& Y) const
{
    return FieldPointerAt(X, Y);
}

bool AEICoopPlayerController::GuestDirectHeld(const TCHAR* Action) const
{
    return EIDirectInput::Read(*this, GuestDirect.Keys, Action, EIDirectInput::EKeyState::Held);
}

bool AEICoopPlayerController::GuestDirectPressed(const TCHAR* Action) const
{
    return EIDirectInput::Read(*this, GuestDirect.Keys, Action, EIDirectInput::EKeyState::Pressed);
}

void AEICoopPlayerController::CancelGuestDirectInput()
{
    if(!GuestDirect.Entity || !GuestDirect.bStrikeSent)return;
    ei::coop::Command Cancel;Cancel.action=ei::coop::Action::DirectCancelAttack;Cancel.actor=uint64(GuestDirect.Entity);
    if(DispatchHUDRequest(Cancel))GuestDirect.bStrikeSent=false;
}

void AEICoopPlayerController::SeatCancelFieldGesture()
{
    if (CoopHUD) CoopHUD->FieldGesture.cancel();
}

void AEICoopPlayerController::EndGuestDirect()
{
    // _set_active(false) on every seat (FieldDirectRelease, CL-336).
    FieldDirectRelease(HUDCamera);
    bShowMouseCursor = true;
    EIDirectInput::SetMouseLook(*this, false, GuestDirect.MouseCaptured);
}

void AEICoopPlayerController::SeatDirectHold(uint64 Leader, AActor* Body, float Heading, float Tilt)
{
    // FieldDirectTake's guest primitive (CL-336): the leader this seat steers; its "direct_control" request follows.
    GuestDirect.Entity = int64(Leader);
    GuestDirect.Heading = Heading;
    GuestDirect.Tilt = Tilt;
}

void AEICoopPlayerController::SeatDirectLetGo()
{
    // "direct_control" without a leader: the host gives the unit back to its orders (CL-336: the seat's let-go; the
    // pointer stays, as Godot's hero switch keeps it).
    if (GuestDirect.Entity)
    {
        ei::coop::Command Release;
        Release.action = ei::coop::Action::DirectRelease;
        Release.actor = uint64(GuestDirect.Entity);
        GuestDirectSent[2] += DispatchHUDRequest(Release) ? 1 : 0;
    }
    GuestDirect.PostureHeld = -1;
    GuestDirect.Entity = 0;
    DirectRepeat.cancel();
    GuestDirect.bStrikeSent=false;
    FieldDirectWatch.Reset();
    GuestDirect.SentSteer = FVector2D::ZeroVector;
    GuestDirect.NextMoveSend = 0;
    GuestDirect.LastViewTime = -1;
}

AActor* AEICoopPlayerController::SeatDirectBody(uint64 Leader) const
{
    // FieldDirectBody's guest primitive (CL-437): the leader's replica once it is drawn, its figure in, living and
    // shown (transport: the camera rides the replica's figure; the host's rows say living and shown).
    AActor* Subject = HUDSubject(int64(Leader));
    EIUnitView::Presentation Shown;
    return EIUnitView::ReadPresentation(Subject, Shown) && Shown.Figure && Shown.Alive && Shown.Visible ? Subject : nullptr;
}

void AEICoopPlayerController::SeatStopDirectMove()
{
    // FieldCoverDirect's guest primitive (CL-451; transport): a walk this seat steers ends with the direct-move stop
    // the authority obeys at once, sent once (the host's StopDirectMove is its own unit's).
    if (!GuestDirect.Entity || GuestDirect.SentSteer.IsNearlyZero()) return;
    ei::coop::Command Stop;
    Stop.action = ei::coop::Action::DirectMove;
    Stop.actor = uint64(GuestDirect.Entity);
    Stop.aim = -1;
    if (!DispatchHUDRequest(Stop)) return;
    GuestDirect.SentSteer = FVector2D::ZeroVector;
    GuestDirect.SentSprint = false;
    ++GuestDirectSent[0];
}

void AEICoopPlayerController::SeatDirectHoldNeutral()
{
    // FieldCoverDirect's guest primitive (CL-451): the stick waits for neutral and the posture key's hold ends.
    GuestDirect.WaitNeutral = true;
    GuestDirect.PostureHeld = -1.0f;
}

void AEICoopPlayerController::TickGuestDirect(float DeltaSeconds)
{
    if (!HUDCamera)
    {
        return;
    }
    if (GuestDirect.Keys.IsEmpty())
    {
        for (const auto& Action : ei::options::actions())
            if (Action.group == ei::options::DirectKeysGroup)
            {
                const FString Name = UTF8_TO_TCHAR(Action.name);
                GuestDirect.Keys.Add(Name, AEIPlayerController::DirectBinding(Name));
            }
        for (const TCHAR* Action : {TEXT("camera_rotate_left"), TEXT("camera_rotate_right")})
            GuestDirect.Keys.Add(Action, AEIPlayerController::OptionKeysNow(Action));
    }
    // direct_control.gd _process's u := leader() with its body: every seat's (FieldDirectBody, CL-437). The view holds
    // it; the covering screens take only its control (TickHUD), as the host's covered view.
    AActor* Subject = FieldDirectBody();
    const int64 Entity = Subject ? int64(FieldDirectLeader()) : 0;
    EIUnitView::Presentation Presentation;
    if (Subject) EIUnitView::ReadPresentation(Subject, Presentation);
    const int32 Saved = EIOptions::Get("control_mode");
    // direct_control.gd active()'s wants: every seat's choice from its input in use (FieldViewFor, CL-448; this had read
    // the pad's drive where the host read its input record).
    int32 Want = FieldViewFor(Saved);
    // switch_view and cycle_view on every seat (FieldChooseView: can_switch, CL-452, and _set_view_mode's save, CL-464):
    // the key's and the pad's view choice. Auto's and the option's view are active()'s wants, which ask nothing and
    // save nothing (direct_control.gd:146-148), as the host's TickDirectView (bWantsView).
    const int32 ViewRequest = std::exchange(GuestDirect.Request, -1);
    if (const int32 Chosen = FieldChooseView(GuestDirect.Mode, ViewRequest, GuestDirectPressed(TEXT("direct_tactical")))) Want = Chosen;
    // A view change's side effects, every seat's (FieldDirectViewChange, CL-498).
    const int32 From = GuestDirect.Mode;
    GuestDirect.Mode = FMath::Clamp(Want, 1, 3);
    FieldDirectViewChange(From, GuestDirect.Mode);
    if (GuestDirect.Mode == 1 || !Subject)
    {
        if (GuestDirect.Entity) EndGuestDirect();
        return;
    }
    // direct_control.gd _process's `not can` for a held view on every seat (FieldDirectCovered, FieldCoverDirect,
    // CL-451): the session's world not in, the camera not the view, the host's map or the host's pause take the
    // control as the screens do (TickHUD); the view keeps its leader and takes no new one, as the host's.
    if (FieldDirectCovered())
    {
        FieldCoverDirect();
        return;
    }
    // The view takes its leader on every seat (FieldDirectTake, CL-336).
    if (GuestDirect.Entity != Entity) FieldDirectTake(HUDCamera, Subject, uint64(Entity));
    // "direct_pointer" (Tab), as the host's DirectControl: shows the cursor and pauses mouse look.
    if (GuestDirectPressed(TEXT("direct_pointer"))) FieldDirectTogglePointer();  // every seat's (CL-499)
    // The host's cursor and look rule (FieldDirectCursor, CL-433): the click that closed the wheel gives the look back.
    bShowMouseCursor = FieldDirectCursor();
    EIDirectInput::SetMouseLook(*this, !bShowMouseCursor, GuestDirect.MouseCaptured);
    const auto Input = EIDirectInput::Sample(*this, GuestDirect.Keys, GuestDirectProbeAxis,
        GuestDirect.Mode, GuestDirect.Pointer, bAimWheelOpen);
    const auto Frame = ei::direct::interpret(Input, GuestDirect.Heading, GuestDirect.Tilt, GuestDirect.WaitNeutral);
    GuestDirect.Heading = Frame.heading; GuestDirect.Tilt = Frame.tilt;
    // view_target, every seat's (FieldDirectViewTarget, CL-500); a watched replica the camera rides by its figure.
    AActor* Viewed = FieldDirectViewTarget(Subject);
    EIUnitView::Presentation Watched;
    if (Viewed != Subject && !(EIUnitView::ReadPresentation(Viewed, Watched) && Watched.Figure)) Viewed = Subject;
    HUDCamera->SetDirectActor(Viewed, Viewed == Subject ? Presentation.Figure : Watched.Figure, GuestDirect.Mode, GuestDirect.Heading, GuestDirect.Tilt);
    const FVector2D Steer(Frame.x, -Frame.y);
    const double Now = GetWorld()->GetRealTimeSeconds();
    const bool bSprint = GuestDirectHeld(TEXT("direct_sprint"));
    const auto View = EIDirectAim::ReadCameraView(*this, EIDirectAim::Muzzle(Presentation));
    const auto WithView = [&](ei::coop::Command& Command)
    {
        const FVector Metres = View.Offset / 100.;
        Command.hasView = true;
        Command.viewOffset = {float(Metres.X), float(Metres.Y), float(Metres.Z)};
        Command.viewDirection = {float(View.Direction.X), float(View.Direction.Y), float(View.Direction.Z)};
    };
    const bool Moving = !Steer.IsNearlyZero();
    const bool WasMoving = !GuestDirect.SentSteer.IsNearlyZero();
    const int32 Heading = FMath::RoundToInt(FRotator::ClampAxis(GuestDirect.Heading) * 10.f) % 3600;
    // Godot's steer() refreshes a moving input at 100 ms. Starting, stopping and changing direction are immediate.
    const bool SendMove = Moving != WasMoving || (Moving && (Now >= GuestDirect.NextMoveSend ||
        FVector2D::DistSquared(Steer, GuestDirect.SentSteer) > .03 * .03 || bSprint != GuestDirect.SentSprint));
    // step() samples look at 30 Hz. The 500 ms authority lease only needs a heartbeat while the view is still.
    const double Age = Now - GuestDirect.LastViewTime;
    const bool ViewChanged = Heading != GuestDirect.LastHeading || !View.Offset.Equals(GuestDirect.LastViewOffset, 1.) ||
        !View.Direction.Equals(GuestDirect.LastViewDirection, .001);
    // Transport: the look heartbeat keeps the authority's lease while this seat steers (not the strike's gate). The
    // screens over the field are the covered view's (FieldDirectCovered returned above: FieldPadReady asks SeatFieldOpen,
    // CL-466); the look follows the shown cursor as the host's mouse look does (SetDirectMouseLook(!bShowMouseCursor)).
    const bool bLookAllowed = !FieldDirectCursor() && !GuestDirect.WaitNeutral;
    const bool SendLook = bLookAllowed &&
        (Age >= .2 || (ViewChanged && Age >= 1. / 30.));
    if (SendMove || SendLook)
    {
        ei::coop::Command Update;
        Update.action = SendMove ? ei::coop::Action::DirectMove : ei::coop::Action::DirectLook;
        Update.actor = uint64(Entity);
        Update.aim = Heading;
        WithView(Update);
        if (SendMove)
        {
            Update.x = Steer.X;
            Update.y = Steer.Y;
            Update.run = bSprint;
        }
        if (DispatchHUDRequest(Update))
        {
            GuestDirect.LastViewTime = Now;
            GuestDirect.LastViewOffset = View.Offset;
            GuestDirect.LastViewDirection = View.Direction;
            GuestDirect.LastHeading = Heading;
            if (SendMove)
            {
                if (Moving && !WasMoving) FieldSteerStart(uint64(Entity));  // every seat's steer start (CL-502)
                ++GuestDirectSent[0];
                GuestDirect.SentSteer = Steer;
                GuestDirect.SentSprint = bSprint;
                GuestDirect.NextMoveSend = Now + .1;
            }
            else ++GuestLookSent;
        }
    }
    const bool Targeting = !GuestPendingSpell().empty();  // the host's PendingSpell: a spell or a belt item
    // attack(), _fire / _repeat and _process's direct_cancel: every seat's (FieldDirectStrike, CL-359), the clock's
    // pause and the click that closed the aimed-strike wheel included.
    if (!FieldDirectStrike(*Subject, GuestDirect.Keys)) return;
    ApplyDirectAttack(*Subject, View, Targeting, [&]()
    {
        const FVector Ahead = FRotator(0, GuestDirect.Heading, 0).Vector();
        ei::coop::Command Strike;
        Strike.action = ei::coop::Action::DirectAttack;
        Strike.actor = uint64(Entity);
        Strike.x = Ahead.X;
        Strike.y = -Ahead.Y;
        Strike.aim = HUDDirectAim();
        WithView(Strike);
        if (!DispatchHUDRequest(Strike)) return false;
        GuestDirect.bStrikeSent = true;
        ++GuestDirectSent[1];
        return true;
    }, [&](const EIDirectAim::SpellTarget& Target)
    {
        int64 EntityHit = 0;
        if (Target.Body)
            for (int64 Id : HUDSubjects())
                if (HUDSubject(Id) == Target.Body) { EntityHit = Id; break; }
        GuestAimPending(EntityHit, Target.Ground.GetPtrOrNull(), false);
    });
}
