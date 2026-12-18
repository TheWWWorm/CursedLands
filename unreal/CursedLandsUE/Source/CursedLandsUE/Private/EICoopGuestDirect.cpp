#include "EICoopPlayerController.h"
#include "EICoopReplica.h"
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
#include "EIUnit.h"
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

bool AEICoopPlayerController::SeatDirectSteers() const
{
    // The host's answer for this leader, with its pose (CL-976: a guest had sent moves the host does not take).
    const AActor* Subject = HUDSubject(GuestDirect.Entity);
    if (const auto* Unit = Cast<AEIUnit>(Subject)) return Unit->DirectSteeringScale() > 0;
    const auto* Replica = Cast<AEICoopReplica>(Subject);
    return !Replica || Replica->bSteers;
}

bool AEICoopPlayerController::SendGuestDirect(ei::coop::Command& Command, float Heading, bool bView)
{
    EIUnitView::Presentation Source;
    if (!EIUnitView::ReadPresentation(HUDSubject(GuestDirect.Entity), Source)) return false;
    const auto View = EIDirectAim::ReadCameraView(*this, EIDirectAim::Muzzle(Source));
    const double Now = GetWorld()->GetRealTimeSeconds();
    Command.actor = uint64(GuestDirect.Entity);
    Command.aim = FMath::RoundToInt(FRotator::ClampAxis(Heading) * 10.f) % 3600;
    if (Command.action == ei::coop::Action::DirectLook)
    {
        // step() samples look at 30 Hz. The 500 ms authority lease only needs a heartbeat while the view is still.
        const double Age = Now - GuestDirect.LastViewTime;
        const bool ViewChanged = Command.aim != GuestDirect.LastHeading || !View.Offset.Equals(GuestDirect.LastViewOffset, 1.)
            || !View.Direction.Equals(GuestDirect.LastViewDirection, .001);
        if (Age < .2 && !(ViewChanged && Age >= 1. / 30.)) return false;
    }
    if (bView)
    {
        const FVector Metres = View.Offset / 100.;
        Command.hasView = true;
        Command.viewOffset = {float(Metres.X), float(Metres.Y), float(Metres.Z)};
        Command.viewDirection = {float(View.Direction.X), float(View.Direction.Y), float(View.Direction.Z)};
    }
    if (!DispatchHUDRequest(Command)) return false;
    if (bView)
    {
        GuestDirect.LastViewTime = Now;
        GuestDirect.LastViewOffset = View.Offset;
        GuestDirect.LastViewDirection = View.Direction;
        GuestDirect.LastHeading = Command.aim;
    }
    return true;
}

bool AEICoopPlayerController::SeatDirectSteer(const ei::direct::ControlFrame& Frame, bool bSprint, float)
{
    // FieldDirectLegs' guest primitive (transport). Godot's steer() refreshes a moving input at 100 ms; starting and
    // changing direction are immediate. Between two of them the look goes on.
    const FVector2D Steer(Frame.x, -Frame.y);
    const bool bStarts = GuestDirect.SentSteer.IsNearlyZero();
    const double Now = GetWorld()->GetRealTimeSeconds();
    if (!bStarts && Now < GuestDirect.NextMoveSend && bSprint == GuestDirect.SentSprint
        && FVector2D::DistSquared(Steer, GuestDirect.SentSteer) <= .03 * .03)
    {
        SeatDirectFace();
        return false;
    }
    ei::coop::Command Move;
    Move.action = ei::coop::Action::DirectMove;
    Move.x = Steer.X;
    Move.y = Steer.Y;
    Move.run = bSprint;
    if (!SendGuestDirect(Move, GuestDirect.Heading, FieldDirectAims())) return false;
    ++GuestDirectSent[0];
    GuestDirect.SentSteer = Steer;
    GuestDirect.SentSprint = bSprint;
    GuestDirect.NextMoveSend = Now + .1;
    return bStarts;
}

void AEICoopPlayerController::SeatDirectFace()
{
    // FieldDirectLegs' guest primitive (transport): the heading and the view's aim in one request, the authority's lease.
    if (!FieldDirectAims()) return;
    ei::coop::Command Look;
    Look.action = ei::coop::Action::DirectLook;
    if (SendGuestDirect(Look, GuestDirect.Heading, true)) ++GuestLookSent;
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
        FieldBuildDirectBindings(GuestDirect.Keys);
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
    FieldDirectPointerTick();
    // The host's cursor and look rule (FieldDirectCursor, CL-433): the click that closed the wheel gives the look back.
    bShowMouseCursor = FieldDirectCursor();
    EIDirectInput::SetMouseLook(*this, !bShowMouseCursor, GuestDirect.MouseCaptured);
    const auto Frame = FieldDirectStep(EIDirectInput::Sample(*this, GuestDirect.Keys, GuestDirectProbeAxis,
        GuestDirect.Mode, GuestDirect.Pointer, bAimWheelOpen), GuestDirect.Heading, GuestDirect.Tilt, GuestDirect.WaitNeutral);
    // view_target, every seat's (FieldDirectViewTarget, CL-500); a watched replica the camera rides by its figure.
    AActor* Viewed = FieldDirectViewTarget(Subject);
    EIUnitView::Presentation Watched;
    if (Viewed != Subject && !(EIUnitView::ReadPresentation(Viewed, Watched) && Watched.Figure)) Viewed = Subject;
    HUDCamera->SetDirectActor(Viewed, Viewed == Subject ? Presentation.Figure : Watched.Figure, GuestDirect.Mode, GuestDirect.Heading, GuestDirect.Tilt);
    FieldDirectLegs(Frame, GuestDirectHeld(TEXT("direct_sprint")), DeltaSeconds);
    const auto View = EIDirectAim::ReadCameraView(*this, EIDirectAim::Muzzle(Presentation));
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
        const FVector Metres = View.Offset / 100.;
        Strike.hasView = true;
        Strike.viewOffset = {float(Metres.X), float(Metres.Y), float(Metres.Z)};
        Strike.viewDirection = {float(View.Direction.X), float(View.Direction.Y), float(View.Direction.Z)};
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
