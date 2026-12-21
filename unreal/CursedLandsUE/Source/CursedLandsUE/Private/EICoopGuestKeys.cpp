// The field keys a co-op guest lacked beside the host's AEIPlayerController (Game._key_action, keyboard.ini): the
// camera's track, views 1-4 and turn keys, the party's select1-3 and select_all, the follow order, and the direct
// views' interact, posture and quests keys. Each acts on the guest's own units and camera; orders go through the
// host's session (ei::coop::Action::Follow).
#include "EICoopSessionPlayerController.h"
#include <algorithm>
#include "EIAudioSubsystem.h"
#include "EICameraPawn.h"
#include "EIBriefings.h"
#include "EILoadingScreen.h"
#include "EIMovieSubsystem.h"
#include "EIDeathNotice.h"
#include "EITravelMap.h"
#include "EIZoneObjectives.h"
#include "EICoopGuest.h"
#include "EIFormats_camera.h"
#include "EIFormats_input_time.h"
#include "Engine/World.h"
#include "EIFormats_controls.h"
#include "EIHUD.h"
#include "EILever.h"
#include "EIUnitView.h"
#include "EIDirectAim.h"
#include "EIDirectInput.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_interaction.h"
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "EngineUtils.h"
#include "EIPlayerController.h"
#include "EICoopReplica.h"
#include "EIFigureComponent.h"
#include "EIFormats_coopguest.h"
#include "Components/InputComponent.h"


const ei::unitview::Record* AEICoopPlayerController::GuestOwnView(int64 Entity)
{
	const auto* View = HUDView(Entity);
	return FieldMember(uint64(Entity), View).Unit ? View : nullptr;
}

bool AEICoopSessionPlayerController::GuestHeroAlive()
{
	return FieldLivingHero() != 0;
}
void AEICoopSessionPlayerController::SeatRoster(FEISeatRoster& Out) const
{
	Super::SeatRoster(Out);
	Out.Order.push_back(SeatHeroKey());
	if (const auto* Party = GuestParty())
		for (const int64 Id : Party->FollowerEntities) Out.Order.push_back(uint64(Id));
}

TArray<int64> AEICoopSessionPlayerController::GuestOwnUnits()
{
	TArray<uint64> Mine;
	SeatOwnLivingUnits(Mine);
	TArray<int64> Out;
	for (const uint64 Id : Mine) Out.Add(int64(Id));
	return Out;
}

// This seat's primitives of the shared field controls (EIFieldSeat.cpp); the flows themselves live there.
FEISeatCharacter AEICoopSessionPlayerController::SeatCharacter(uint64 Unit) const
{
	const auto* Party = GuestParty();
	if (!Party) return {};
	return {nullptr, Party->PartyRecord(int64(Unit)), Party->LeverSkills.Find(int64(Unit)), bGuestInventoryReady};
}

// The spell slots (FieldUseSpell) are every co-op controller's (AEICoopPlayerController, CL-461); the village is this seat's.

bool AEICoopSessionPlayerController::SeatVillage() const { return GuestState.bVillage; }

ei::controls::Circle AEICoopSessionPlayerController::VillageLimit() const
{
	const auto& Circle = GuestState.VillageCircle;
	return {Circle.X, Circle.Y, Circle.Z};
}
