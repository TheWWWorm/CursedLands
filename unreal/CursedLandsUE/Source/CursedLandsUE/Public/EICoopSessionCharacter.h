#pragma once
#include "CoreMinimal.h"
class AEIPlayGameMode;
class AEIUnit;
class UEIGameDataSubsystem;
struct FEISavedUnit;
namespace EICoopSessionCharacter {
// The mounted class order and culture for both the menu and the new-character factory.
using FClasses = TArray<TPair<FString,FString>>;
FClasses Classes(UEIGameDataSubsystem* Data);
// NEW original-campaign guest only. Error is a machine refusal code; the
// caller owns presentation, authenticated owner identity and commit/publication.
// bRole: a guest's role in a temporary party, any prototype of the story's (CoopGuestRoles.seed_role).
// bCampaignKit: a fresh campaign hero (CoopProgress.fresh_state), the new game's prototype kit (AUD-743698a).
bool BuildNew(UEIGameDataSubsystem& Data,const FString& Prototype,const FString& PlayerName,
    FEISavedUnit& OutRecord,FString& Error,bool bCampaignHero=false,bool bRole=false,bool bCampaignKit=false);
AEIUnit* DeployNew(AEIPlayGameMode& Mode,int64 HumanOwner,const FString& Prototype,
    const FString& PlayerName,FEISavedUnit& OutRecord,FString& Error);
// What a deployed hero carries on: its state, plus the look it was built with.
void Snapshot(const AEIUnit& Unit,FEISavedUnit& Out);
void ProjectFullRespawn(const AEIUnit& Unit, float DebtAdded, FEISavedUnit& Saved);
// A hero that already exists: it continues in a new zone or returns to its player.
// Near: where to stand instead of beside the host's hero (a held LMP zone's entrance, AUD-039769e).
// SavedSpot (CL-556): a host save's record of this zone; its hero stands where the save had it when that ground takes it
// (CampaignState.restore_party_positions), else beside the host's hero as before.
AEIUnit* DeployRecord(AEIPlayGameMode& Mode,int64 HumanOwner,const FEISavedUnit& Record,FEISavedUnit& OutRecord,FString& Error,
    const FVector* Near=nullptr,const FEISavedUnit* SavedSpot=nullptr);
// A freshly deployed body takes a saved hero's pools, body parts, death, gait and mode (DeployRecord applies only
// the character), keeping the rebuilt maxima; OutRecord is the result. A host checkpoint and a returning role use it.
// bScripted: a script's effect on the hero resumes too, with what it put on the maxima (CL-988).
void RestoreBody(AEIUnit& Unit,const FEISavedUnit& From,FEISavedUnit& OutRecord,bool bScripted=false);
// PAR-f187efa: a hero carried through a trip (a whole-session move, an LMP departure) arrives by the host party's one
// rule, AEIPlayGameMode::ArrivalPartyRecord: whole and without effects if alive, its mana kept, fallen if it travelled
// fallen. DeployRecord with the record's pools and death applied (RestoreBody).
AEIUnit* DeployArrival(AEIPlayGameMode& Mode,int64 HumanOwner,const FEISavedUnit& Carried,FEISavedUnit& OutRecord,FString& Error,
    const FVector* Near=nullptr,const FEISavedUnit* SavedSpot=nullptr);
}
