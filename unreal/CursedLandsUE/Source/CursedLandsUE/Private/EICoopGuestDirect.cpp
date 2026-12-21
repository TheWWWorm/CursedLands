#include "EICoopPlayerController.h"
#include "EICoopCommandFacade.h"
#include "Engine/World.h"

void AEICoopPlayerController::SeatBindDirect(uint64 Leader, AActor* Body)
{
    GuestDirect = {};
    GuestDirect.Entity = int64(Leader);
}

bool AEICoopPlayerController::SeatSendDirect(const FEIDirectOrder& Order, float)
{
    using A = ei::coop::Action;
    if (Order.Action == A::DirectCancelAttack && !GuestDirect.bStrikeSent) return true;
    const bool bWasStill = GuestDirect.SentSteer.IsNearlyZero();
    const double Now = GetWorld()->GetRealTimeSeconds();
    const FVector2D Steer(Order.Direction.X, Order.Direction.Y);
    auto Command = Order.Encode();
    // A steady walk renews its lease at 10 Hz. A change of aim can travel earlier, without extending it.
    if (Order.Moving() && !bWasStill && Now < GuestDirect.NextMoveSend && Order.bRun == GuestDirect.SentSprint
        && FVector2D::DistSquared(Steer, GuestDirect.SentSteer) <= .03 * .03)
    {
        if (!Order.View) return true;
        Command.action = A::DirectLook;
        Command.x = Command.y = 0.;
        Command.run = false;
    }
    if (Command.action == A::DirectLook)
    {
        if (!Order.View) return false;
        const double Age = Now - GuestDirect.LastViewTime;
        const bool ViewChanged = Command.aim != GuestDirect.LastHeading || !Order.View->Offset.Equals(GuestDirect.LastViewOffset, 1.)
            || !Order.View->Direction.Equals(GuestDirect.LastViewDirection, .001);
        if (Age < .2 && !(ViewChanged && Age >= 1. / 30.)) return true;
    }
    if (!DispatchHUDRequest(Command)) return false;
    if (Order.View && Command.action != A::DirectAttack)
    {
        GuestDirect.LastViewTime = Now;
        GuestDirect.LastViewOffset = Order.View->Offset;
        GuestDirect.LastViewDirection = Order.View->Direction;
        GuestDirect.LastHeading = Command.aim;
    }
    switch (Command.action)
    {
    case A::DirectMove:
        GuestDirect.SentSteer = Steer;
        GuestDirect.SentSprint = Order.bRun;
        GuestDirect.NextMoveSend = Now + .1;
        ++GuestDirectSent[0];
        break;
    case A::DirectLook: ++GuestLookSent; break;
    case A::DirectAttack: GuestDirect.bStrikeSent = true; ++GuestDirectSent[1]; break;
    case A::DirectCancelAttack: GuestDirect.bStrikeSent = false; break;
    case A::DirectRelease: ++GuestDirectSent[2]; break;
    default: break;
    }
    return true;
}
