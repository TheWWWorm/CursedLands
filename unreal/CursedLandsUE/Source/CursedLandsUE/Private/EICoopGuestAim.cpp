// A co-op guest's aimed strikes and forced orders (Game._forced_mode, Game.held_aim, Game.touch_aim and PadField's
// keyboard aim), as the host's AEIPlayerController has them (EIAimWheel.cpp, EIPlayerControls.cpp ForcedClick):
// the six aim keys, the aimed-strike wheel on Alt (direct_aim in a direct view), Ctrl's forced attack and swarm move,
// Alt's forced move, and the touch bar's Force move, Force attack and Aim. The orders go through the host's session.
#include "EICoopSessionPlayerController.h"
#include "EIAimWheel.h"
#include "EICameraPawn.h"
#include "EICoopGuest.h"
#include "EIAudioSubsystem.h"
#include "EICamp.h"
#include "EIFormats_controls.h"
#include "EIFormats_options.h"
#include "EIGameData.h"
#include "EIDirectInput.h"
#include "EIHUD.h"
#include "EILoadingScreen.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"

namespace
{
const TCHAR* const GuestAimNames[6] = {TEXT("cs_head"), TEXT("cs_body"), TEXT("cs_lhand"), TEXT("cs_rhand"), TEXT("cs_lleg"), TEXT("cs_rleg")};
}

int32 AEICoopSessionPlayerController::GuestHeldAim() const
{
	return FieldHeldAim();
}

void AEICoopSessionPlayerController::GuestAimKeyPressed(int32 I)
{
	FieldAimKeyPressed(I);
}

// The guest's aim primitives (FieldHeldAim, FieldAimWheelTick, EIFieldSeat.cpp).
TArray<FKey> AEICoopSessionPlayerController::SeatAimKeys(int32 I) const
{
	return I >= 0 && I < 6 ? AEIPlayerController::OptionKeysNow(GuestAimNames[I]) : TArray<FKey>();
}

bool AEICoopSessionPlayerController::SeatDirectAimKeys(TArray<FKey>& Keys) const
{
	if (!GuestDirect.Entity || GuestDirect.Mode <= 1) return false;
	if (const TArray<FKey>* Bound = GuestDirect.Keys.Find(TEXT("direct_aim"))) Keys = *Bound;
	return true;
}

bool AEICoopSessionPlayerController::SeatHasPendingChoice() const
{
	return !HUDSelection().pendingSpell().empty() || !GuestBelt.IsEmpty();
}

void AEICoopSessionPlayerController::SeatCancelPendingChoice()
{
	CancelHUDTarget();
	GuestBelt.Reset();
}

bool AEICoopSessionPlayerController::SeatFieldOpen() const
{
	// FieldTakesInput's guest primitive, the wheel's and the pad's (CL-419): its camera as the view (as the host's), no
	// screen of its own over the field (HUDFieldBlocked: the loading cover, its menus and leave box, objectives, the
	// route map, the death notice) and the host's map not open. A guest has no pending travel or Esc load of its own:
	// the authority's reach it as those screens (transport). The session's world (its baseline) is FieldReady's, which
	// the pad's steer needs, and comes with the leader the wheel needs; the local overlays, the focus and the village
	// rule are the shared gates'.
	return HUDCameraPawn() && GetViewTarget() == HUDCameraPawn() && !HUDFieldBlocked() && !GuestState.bMapOpen;
}

void AEICoopSessionPlayerController::TickGuestAim()
{
	if (!EICoopGuest::IsGuest(this)) return;
	// The seats' one aim order (FieldAimTick, EIFieldSeat.cpp), as the host's PlayerTick: the wheel first and not under
	// the loading cover, then the aim keys; a press either takes back does nothing else.
	const auto* Loading = UEILoadingScreen::Get(this);
	FieldAimTick(Loading && Loading->BlocksGameplayInput());
}

// The guest's wheel primitives (FieldOpenAimWheel, EIAimWheel.cpp): its direct view's mouse look lets the pointer go.
// It has no pause hold: a network game never pauses for the wheel.
void AEICoopSessionPlayerController::SeatReleaseMouseLook()
{
	EIDirectInput::SetMouseLook(*this, false, GuestDirect.MouseCaptured);
}

void AEICoopSessionPlayerController::FinishGuestAimWheel()
{
	FieldFinishAimWheel();
}

int32 AEICoopSessionPlayerController::HUDDirectAim() const
{
	return GuestHeldAim();
}

bool AEICoopSessionPlayerController::HUDForcedCursor() const
{
	if (!EICoopGuest::IsGuest(this)) return Super::HUDForcedCursor();
	return TouchForce == 2 || GuestHeldAim() >= 0 || IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);
}

bool AEICoopSessionPlayerController::GuestForced(ei::controls::Forced Force, const ei::unitview::Record* View, const FVector* Ground, bool bRun, int32 Aim)
{
	// Game.forced_on on every seat (FieldForcedOn, CL-333): the unit as the authority shows it, or the ground.
	FEIForcedTarget On;
	if (View)
	{
		On.Unit = uint64(View->identity.entity);
		On.bAlive = View->alive;
		On.Feet = FVector(View->feet[0], View->feet[1], View->feet[2]);
	}
	return FieldForcedOn(Force, On, Ground, bRun, Aim);
}

void AEICoopSessionPlayerController::SeatForcedMove(const FVector& To, bool bRun, bool bGround)
{
	GuestForcedOrders += SubmitGroundOrder(To, bRun, ei::coop::Action::Move, bGround ? HUDExitAim(To) : -1);
}

void AEICoopSessionPlayerController::SeatForcedAttack(const FEIForcedTarget& On, bool bRun, int32 Aim)
{
	// FieldForcedOn's guest primitive (CL-333): each selected unit but the target attacks it at the part.
	const auto Selected = HUDSelection().selected();
	for (const auto Actor : Selected)
	{
		if (ei::coop::Entity(Actor) == ei::coop::Entity(On.Unit)) continue;
		ei::coop::Command Command{ei::coop::Action::Attack, Actor, On.Feet.X/100., -On.Feet.Y/100., bRun, ei::coop::Entity(On.Unit)};
		Command.aim = Aim;
		if (SubmitHUD(Command)) ++GuestForcedOrders;
	}
}

void AEICoopSessionPlayerController::SeatForcedSwarm(const FVector& To, bool bRun, int32 Aim)
{
	GuestSwarms += SubmitGroundOrder(To, bRun, ei::coop::Action::Swarm, Aim);
}

void AEICoopSessionPlayerController::FinishHUDGesture()
{
    ArmedAim=WheelAim=-1;
}
