#include "EIEquipmentView.h"
#include "EIGamepadRing.h"
#include "EICoopHudState.h"
#include "EIUnitView.h"
// PadField's soft target, target ring and wheel pages for a co-op guest (pad_field.gd: _candidates, _update_target,
// cycle_target, act, open_ring, _ring_entries, _ring_pick, _page_entries, _system_entries, _camera_entries,
// _gait_entries, hints, marker), as the host's (EIGamepadTarget.cpp, EIGamepadController.cpp) on the guest's own
// units, read from the host's records and ordered through its session. UEIGamepadSubsystem draws the wheel.
#include "EICoopSessionPlayerController.h"
#include "EILoadingScreen.h"
#include "EIControlGuide.h"
#include "EIAudioSubsystem.h"
#include "EICameraPawn.h"
#include "EICamp.h"
#include "EICoopFrontend.h"
#include "EINetworkPanel.h"
#include "EICoopGuest.h"
#include "EIFormats_cursor.h"
#include "EIFormats_gamepad.h"
#include "EIFormats_spells.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIGamepadSubsystem.h"
#include "EIFormats_netmenu.h"
#include "EIHUD.h"
#include "EILever.h"
#include "EIOptions.h"
#include "EIText.h"
#include "EIUnit.h"
#include "EngineUtils.h"

const ei::unitview::Record* AEICoopSessionPlayerController::GuestPadLeader()
{
	// The seats' one leader (FieldDirectLeader, CL-431; the host's DirectLeader resolves the same key to its unit): the
	// first living own selected unit the authority shows this player, as its record. Never a body.
	const uint64 Leader = FieldDirectLeader();
	return Leader ? HUDView(int64(Leader)) : nullptr;
}

void AEICoopSessionPlayerController::SeatUnitDetails(const FEISeatUnitRef& Ref, FEISeatUnit& Out) const
{
	AEICoopPlayerController::SeatUnitDetails(Ref, Out);
	// The authority publishes whom this player may talk to.
	Out.bTalks = GuestState.Talkable.Contains(int64(Ref.Key));
}

bool AEICoopSessionPlayerController::SeatHostileTo(uint64 Against, uint64 Unit) const
{
	// world.is_enemy(member, u): the authority's FieldEnemyOf for that unit of this player's (CL-423).
	return GuestState.PartyHostileTo(int64(Against), int64(Unit));
}


FEIQuickFacts AEICoopSessionPlayerController::SeatQuickFacts() const
{
	return {GuestState.Permissions, GuestState.bLmp, GuestState.bSplit};  // UEICoopSessionSubsystem::QuickFacts, published
}
int32 AEICoopSessionPlayerController::SeatLabelSight(uint64 Unit) const
{
	return GuestState.LabelSightCm.FindRef(int64(Unit));
}
