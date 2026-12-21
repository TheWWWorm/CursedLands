#pragma once

#include "CoreMinimal.h"

class AEIMapActor;
class APlayerController;
class UWorld;

// Session._rpc_zone_ahead / _take_ahead_world: the host names the zone it is about to build, and a guest builds the
// same map at once instead of after the host's whole load and baseline (load audit LDP, co-op guest load). The host
// decides the names; a guest only builds them and keeps that map if the baseline header names the same map and mob.
// Anything else (a late notice, another map, a failed travel) falls back to the guest's ordinary load.
namespace EICoopZoneAhead
{
struct FNames
{
	FString Zone, Map, Mob;
	bool Valid() const { return !Zone.IsEmpty() && !Map.IsEmpty() && !Mob.IsEmpty(); }
};

// Host: the names of the world change being started, while the scope lives (the dispatch is synchronous).
struct FAnnounce
{
	explicit FAnnounce(const FNames& Names);
	~FAnnounce();
	FAnnounce(const FAnnounce&) = delete;
	FAnnounce& operator=(const FAnnounce&) = delete;
private:
	TOptional<FNames> Previous;
};
const FNames* Announced();

// Read the destination hint while the outgoing world can still present a frame.
void BeforeTravel(APlayerController& PC, const FString& PendingURL, bool bSeamless);

// Guest: the host's notice, received in the world being left. The first client world of the same package loaded
// after it builds the map.
void Expect(UWorld& Leaving, const FNames& Names);
void Cancel();
// The map built ahead for these names in this world, or nullptr (a map built for other names is destroyed).
// bOutEnvironment: this world already has the campaign environment (sun, sky) from the early build, in OutRenderMode;
// it is spawned once per world, also when the early map is discarded or failed.
AEIMapActor* Take(UWorld& World, const FString& Map, const FString& Mob, FString& OutRenderMode, bool& bOutEnvironment);

struct FCounts
{
	int32 Expected = 0, Built = 0, Adopted = 0, Discarded = 0, Failed = 0;
	int32 Covered = 0;  // builds begun with the guest's loading cover up (CL-141)
	double LastBuildMs = 0.0;
};
const FCounts& Counts();
}
