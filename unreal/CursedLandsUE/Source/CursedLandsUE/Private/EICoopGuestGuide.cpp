#include "EICoopSessionPlayerController.h"
#include "EIControlGuide.h"
#include "EIUnitView.h"
#include "EIDirectAim.h"
#include "EICoopReplica.h"
#include "EICameraPawn.h"
#include "EILever.h"
#include "EIText.h"
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "Engine/World.h"

bool AEICoopSessionPlayerController::SeatPendingFriendly() const
{
    const auto Pending=GuestPendingSpell();
    auto* Data=UEIGameDataSubsystem::Get(this);
    return !Pending.empty() && Data && Data->IsOpen() && !ei::spells::offensive(*Data->Game().db,Pending);
}

bool AEICoopSessionPlayerController::SeatSelfCastOk() const
{
    return const_cast<AEICoopSessionPlayerController*>(this)->GuestAimPending(GuestDirect.Entity,nullptr,true);
}

bool AEICoopSessionPlayerController::SeatGuideFollowMarker()
{
    // This seat's follow is its selection's record, and its direct view follows its leader.
    return GuestDirect.Entity!=0 || HUDSelection().followed()!=0;
}

bool AEICoopSessionPlayerController::SeatPendingAimOk(AActor* Body, const FVector* Ground)
{
    const auto* Replica=Cast<AEICoopReplica>(Body);
    return GuestAimPending(Replica?Replica->Entity:0,Ground,true);
}

bool AEICoopSessionPlayerController::SeatDirectHostile(AActor* Body)
{
    // The host's FieldEnemyOf for the controlled unit, from the authority's view (CL-423), not the hero's list.
    const auto* Replica=Cast<AEICoopReplica>(Body);
    return Replica && GuestState.PartyHostileTo(GuestDirect.Entity,Replica->Entity);
}

AActor* AEICoopSessionPlayerController::SeatDirectMelee(const EIUnitView::Presentation& Source, const FVector& Direction)
{
    // Authority: the host's AI picks the strike's target; this seat previews it from the bodies it shows.
    return EIDirectAim::ShownMelee(GetWorld(),Source,Direction);
}

bool AEICoopSessionPlayerController::SeatDirectLeaderHeld()
{
    // GameSound.blocked as the authority decides: the leader's view refuses the attack order (the host's Obeys,
    // EIUnitView's enabledActions). The seat's own SeatDirectLeaderBlocked stays false: its orders meet Obeys there.
    const auto* View=GuestDirect.Entity?HUDView(GuestDirect.Entity):nullptr;
    return View && View->alive && !(View->enabledActions&ei::unitview::bit(ei::unitview::Action::Attack));
}
