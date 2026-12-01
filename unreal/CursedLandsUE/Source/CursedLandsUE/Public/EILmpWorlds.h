#pragma once
// LmpTravel.contexts: a zone held beside the player's world (AUD-039769e). The host's visible, networked world
// is the primary; a guest party's other zone runs headless here: its own UWorld and FWorldContext with no local
// player, viewport, audio, loading cover, movie, autosave or engine travel. The owner steps it (Step); the
// engine never ticks it on its own. Guests see it through the session's events, never by rendering it.
#include "CoreMinimal.h"

class AEIPlayGameMode;
class UGameInstance;
class UWorld;

namespace EILmpWorlds
{
// Builds Zone (a map.txt id) in a new world of Game's: its map, its units and its script; nullptr and Error when
// it cannot. The player's world, trip, saves, rules and screen are left as they were.
UWorld* Create(UGameInstance& Game, const FString& Zone, FString& Error);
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
