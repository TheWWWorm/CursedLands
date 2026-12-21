// Only acknowledgements from the authority cross this boundary. A guest's selections are local.
#include "EICoopSessionPlayerController.h"
#include "EIAudioSubsystem.h"

void AEICoopSessionPlayerController::ApplyGuestAck(const FEICoopGuestEvent& Event)
{
	bool bAccepted = false;
	if (HasGameplayBaseline() && Event.Entity == PendingGameplay.Epoch && Event.Entities.Num() == 1)
	{
		const int64 Id = Event.Entities[0];
		if (Event.Kind == EEICoopGuestEvent::Remark)
		{
			// The authority already determined which parties noticed this NPC.
			bAccepted = Event.Numbers.IsEmpty() && UEIAudioSubsystem::HearRemark(HUDSubject(Id), Event.Number);
		}
		else
		{
			// A Bored line (CL-131) carries its context mask as a second number.
			const bool bContext = Event.Numbers.Num() == 2 && Event.Number == ei::acks::BORED && Event.Numbers[1] >= 0;
			bAccepted = (Event.Numbers.Num() == 1 || bContext) && Event.Number >= 0 && Event.Number <= 0xff
				&& Event.Numbers[0] >= 0 && Event.Numbers[0] <= 0xff
				&& GuestSayAck(Id, Event.Number, Event.Numbers[0], bContext ? int64(Event.Numbers[1]) : -1);
		}
	}
	if (!bAccepted) ++GuestAcksRefused;
}

void AEICoopSessionPlayerController::ApplyGuestSmile(const FEICoopGuestEvent& Event)
{
	// SmileFaces.show on this seat (PAR-b83b28f): the host decided who smiles; the shared FieldSeatSmile shows it.
	if (Event.Entity != PendingGameplay.Epoch || Event.Entities.Num() > 1) return;
	if (Event.Entities.Num() == 1) FieldSeatSmile(HUDSubject(Event.Entities[0]));
	else FieldSeatSmileParty(Event.Number);
}

bool AEICoopSessionPlayerController::GuestSayAck(int64 Entity, int32 Code, int32 Said, int64 Context)
{
	// Resolve the current owner and epoch before handing the authoritative line to the same body as a selection.
	if (UEIAudioSubsystem::Ack(SeatOwnBody(uint64(Entity)), Code, Said, Context) != EEIAckDelivery::Local) return false;
	++ReceivedAcks;
	return true;
}
