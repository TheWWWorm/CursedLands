// A co-op guest's acknowledgements (game.gd "ack" and Game's selection acks): its own hero and companions answer on
// its machine. The host sends what its units say for this player (UEICoopSessionSubsystem::RouteGuestAck, the
// original's net message 0xb to the unit's player); the guest's own selections say "Selected" here.
#include "EICoopSessionPlayerController.h"
#include "EIAudioSubsystem.h"
#include "EICoopReplica.h"
#include "EICoopState.h"
#include "EIPortraits.h"
#include "EIFormats.h"
#include "EIFormats_audio.h"
#include "Engine/World.h"

void AEICoopSessionPlayerController::ApplyGuestAck(const FEICoopGuestEvent& Event)
{
	// A Bored line (CL-131) carries its context mask as a second number.
	const bool bContext = Event.Numbers.Num() == 2 && Event.Number == ei::acks::BORED && Event.Numbers[1] >= 0;
	if (!HasGameplayBaseline() || Event.Entity != PendingGameplay.Epoch || Event.Entities.Num() != 1 || (Event.Numbers.Num() != 1 && !bContext)
		|| Event.Number < 0 || Event.Number > 0xff || Event.Numbers[0] < 0 || Event.Numbers[0] > 0xff)
	{
		++GuestAcksRefused;
		return;
	}
	if (!GuestSayAck(Event.Entities[0], Event.Number, Event.Numbers[0], bContext ? int64(Event.Numbers[1]) : -1)) ++GuestAcksRefused;
}

void AEICoopSessionPlayerController::ApplyGuestSmile(const FEICoopGuestEvent& Event)
{
	// SmileFaces.show on this seat (PAR-b83b28f): the host decided who smiles; the shared FieldSeatSmile shows it.
	if (Event.Entity != PendingGameplay.Epoch || Event.Entities.Num() > 1) return;
	if (Event.Entities.Num() == 1) FieldSeatSmile(HUDSubject(Event.Entities[0]));
	else FieldSeatSmileParty(Event.Number);
}

void AEICoopSessionPlayerController::HUDSaySelected(int64 Entity)
{
	// Game: a unit this player selects says "Selected" (ack 0), client side.
	if (GetNetMode() != NM_Client || !HasGameplayBaseline()) return;
	GuestSayAck(Entity, ei::acks::SELECTED, -1);
}

bool AEICoopSessionPlayerController::GuestSayAck(int64 Entity, int32 Code, int32 Said, int64 Context)
{
	// Ownership, life, stance and voice come from the unit's own view, as the host's Ack reads its unit (CL-36);
	// the visible actor is the queue identity shared with ordinary local presentation.
	const auto* View = HUDView(Entity);
	// CL-519: no refusal for an empty prototype (the host's SayLine still plays its item sounds and nods the face).
	if (!View || !View->alive || View->health <= 0.0f || !GuestOwnsView(*View)) return false;
	const FString Prototype = UTF8_TO_TCHAR(ei::unitview::voicePrototype(View->appearance).c_str());  // AUD-5a0db2b
	// UEIAudioSubsystem::Say's line (ei::acks::ackSaid, CL-373); a guest's own units are player units.
	const bool bStanding = View->stance == uint8(ei::play::StanceStand);
	if (Said < 0) Said = ei::acks::ackSaid(Code, 0, true, bStanding);
	// Every seat's face and line (UEIAudioSubsystem::AckShown, CL-519).
	UEIAudioSubsystem::AckShown(this, Replicas.FindRef(Entity).Get(), Prototype, Code, Said, Context);
	++GuestAcks;
	return true;
}
