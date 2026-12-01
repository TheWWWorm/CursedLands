// Tactical stick movement is resolved by the host against its normal navigation grid.
#include "EICoopSessionPlayerController.h"
#include "EICameraPawn.h"
#include "EIGamepadSubsystem.h"
#include "EIFormats_coop.h"

void AEICoopSessionPlayerController::ReleasePadWalk(int64 Previous)
{
    ei::coop::Command Release;
    Release.action = ei::coop::Action::PadRelease;
    Release.actor = Previous;
    DispatchHUDRequest(Release);
}

void AEICoopSessionPlayerController::GamepadStopSteering()
{
    PadWalk.stop([this](int64 Previous) { ReleasePadWalk(Previous); });
    if (bGuestPadSteering) GuestDirectProbeAxis = FVector2D::ZeroVector;
    bGuestPadSteering = false;
}

void AEICoopSessionPlayerController::GamepadFieldStep(const UEIGamepadSubsystem& Pad, bool bSteer, float Dt)
{
    bSteer = FieldPadSteers(bSteer);  // every seat's gate (CL-497)
    const auto Move = bSteer && !Pad.AimingSpell() ? Pad.State.movement() : ei::pad::Vec{};
    const bool bMoving = FMath::Abs(Move.x) > 0.01 || FMath::Abs(Move.y) > 0.01;
    const auto* Leader = bMoving && HUDCamera && !GuestDirect.Entity ? GuestPadLeader() : nullptr;
    const int64 Actor = Leader ? int64(Leader->identity.entity) : 0;
    const FVector Direction = Actor ? GuestPadStickGround(Move.x, Move.y) : FVector::ZeroVector;
    PadWalk.step(Actor, {Direction.X, Direction.Y}, FPlatformTime::Seconds(), [&] {
        ei::coop::Command Walk;
        Walk.action = ei::coop::Action::PadWalk;
        Walk.actor = Actor;
        Walk.x = Direction.X;
        Walk.y = -Direction.Y;
        if (!DispatchHUDRequest(Walk)) return false;
        ++GuestPadMoves;
        return true;
    }, [&] {
        const FVector At(Leader->feet[0], Leader->feet[1], Leader->feet[2]);
        FieldSteerStart(uint64(Actor), &At);  // every seat's walk start (CL-502, ONE-padwalk)
    }, [this](int64 Previous) { ReleasePadWalk(Previous); });
	if (GuestDirect.Entity)
	{
		// A direct view: the stick steers as the direct keys do, the right stick turns and tilts.
		// The held axis is the pad's only while it steers (the session probe drives it otherwise).
		const FVector2D Axis = Pad.DirectStickStep(Move, GuestDirectMode() == 3, bSteer ? Dt : 0.f, GuestDirect.Heading, GuestDirect.Tilt);
		if (bMoving || bGuestPadSteering) GuestDirectProbeAxis = Axis;
		bGuestPadSteering = bMoving;
		return;
	}
	if (bGuestPadSteering)
	{
		GuestDirectProbeAxis = FVector2D::ZeroVector;
		bGuestPadSteering = false;
	}
	// The soft target and the right stick's camera: FieldPadTacticalStep, the host's too (CL-381).
}
