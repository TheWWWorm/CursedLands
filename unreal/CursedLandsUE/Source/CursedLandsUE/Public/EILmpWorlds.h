#pragma once
// LmpTravel.contexts: a zone held beside the player's world (AUD-039769e). The host's visible, networked world
// is the primary; a guest party's other zone runs headless here: its own UWorld and FWorldContext with no local
// player, viewport, audio, loading cover, movie, autosave or engine travel. The owner steps it (Step); the
// engine never ticks it on its own. Guests see it through the session's events, never by rendering it.
#include "CoreMinimal.h"

class AEIPlayGameMode;
class UEISaveGame;
class UGameInstance;
class UWorld;

namespace EILmpWorlds
{
// Builds Zone (a map.txt id) in a new world of Game's: its map, its units and its script; nullptr and Error when
// it cannot. The player's world, trip, saves, rules and screen are left as they were.
UWorld* Create(UGameInstance& Game, const FString& Zone, FString& Error);
// GitHub #314 stage 2: Zone rebuilt from its stored state (UEICampaignSubsystem::StoredZone), as a revisit restores
// it: the saved layout, residents, scenery, script threads and quests, on the session's campaign variables and clock.
// bFrozen holds its story still (UEIScriptSubsystem::SetStoryFrozen). nullptr and Error when the restore fails.
UWorld* CreateStored(UGameInstance& Game, const FString& Zone, UEISaveGame& Stored, bool bFrozen, FString& Error);
// Stores a held world's zone in the campaign (UEICampaignSubsystem::StoreZone), as leaving it does: a later visit
// or the party's own trip finds it as it was left (Godot lmp_travel.gd _drop_world keeps the zone's state).
bool Persist(UWorld& World);
// One logic step of a held world (the engine does not tick it).
void Step(UWorld& World, float DeltaSeconds);
// Ends play, destroys the world and its context. World is cleared.
void Release(UWorld*& World);
// A held world (not the player's): it must not take the player's screen or the engine's travel.
bool IsSubWorld(const UWorld* World);
AEIPlayGameMode* ModeOf(UWorld* World);
// Session._deploy_parties: the centre of a held zone's entrance's #deploy area, on its ground.
bool DeploySpot(AEIPlayGameMode& Mode, int32 Entrance, FVector& Out);
}
