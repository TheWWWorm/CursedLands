#include "EICoopZoneAhead.h"

#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIWorldPresentation.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/UObjectGlobals.h"
#include "EICoopBroadcast.h"
#include "EICoopSessionIdentity.h"
#include "GameFramework/PlayerController.h"

DEFINE_LOG_CATEGORY_STATIC(LogEICoopZoneAhead, Log, All);

namespace EICoopZoneAhead
{
namespace
{
TOptional<FNames>& AnnouncedNames()
{
	static TOptional<FNames> Names;
	return Names;
}

struct FGuestAhead
{
	// The notice, until a destination world takes it.
	TOptional<FNames> Pending;
	TWeakObjectPtr<UWorld> Leaving;
	FString Package;
	double ExpiresAt = 0.0;
	// The map built in the destination.
	TWeakObjectPtr<AEIMapActor> Map;
	TWeakObjectPtr<UWorld> World;
	FNames Built;
	// The world the early build spawned the environment in, and its render mode.
	TWeakObjectPtr<UWorld> EnvironmentWorld;
	FString EnvironmentMode;
	FDelegateHandle Hook;
	FCounts Counts;
};

FGuestAhead& Guest()
{
	static FGuestAhead State;
	return State;
}

void DropBuilt()
{
	FGuestAhead& S = Guest();
	if (AEIMapActor* Map = S.Map.Get()) Map->Destroy();
	S.Map.Reset();
	S.World.Reset();
	S.Built = FNames();
}

void WorldLoaded(UWorld* World)
{
	FGuestAhead& S = Guest();
	if (!S.Pending.IsSet() || !World || !World->IsGameWorld() || World->GetNetMode() != NM_Client) return;
	if (World == S.Leaving.Get() || World->GetOutermost()->GetName() != S.Package) return;
	const FNames Names = S.Pending.GetValue();
	S.Pending.Reset();
	S.Leaving.Reset();
	// A notice older than the host's own world-start deadline belongs to a travel that never arrived.
	if (FPlatformTime::Seconds() > S.ExpiresAt) return;
	DropBuilt();
	// CL-141: the build takes most of a second on the game thread; the guest's cover goes up first, or the lobby's Start
	// froze the guest's last picture for that long before any loading screen.
	if (EICoopBroadcast::ClientLoadCover(*World, Names.Zone)) ++S.Counts.Covered;
	const double Start = FPlatformTime::Seconds();
	FString RenderMode = EIWorldPresentation::SpawnCampaignEnvironment(*World);
	S.EnvironmentWorld = World;
	S.EnvironmentMode = RenderMode;
	AEIMapActor* Map = EIWorldPresentation::SpawnCampaignMap(*World, false);
	FString Error;
	// The same load and checks as the guest's baseline install (InstallGameplayActors).
	const bool bLoaded = Map && Map->LoadMap(UEIGameDataSubsystem::DefaultRoot(), Names.Map, Names.Mob, false, false, Error)
		&& EIWorldPresentation::CampaignMapReady(*Map, Error);
	if (!bLoaded)
	{
		if (Map) Map->Destroy();
		++S.Counts.Failed;
		UE_LOG(LogEICoopZoneAhead, Warning, TEXT("zone ahead %s (%s/%s) not built: %s"), *Names.Zone, *Names.Map, *Names.Mob, *Error);
		return;
	}
	S.Map = Map;
	S.World = World;
	S.Built = Names;
	S.Counts.LastBuildMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	++S.Counts.Built;
	UE_LOG(LogEICoopZoneAhead, Log, TEXT("zone ahead %s (%s/%s) built in %.0f ms"), *Names.Zone, *Names.Map, *Names.Mob,
		S.Counts.LastBuildMs);
}
}

void BeforeTravel(APlayerController& PC, const FString& PendingURL, bool bSeamless)
{
	// A save load may lack an ahead notice, and the baseline arrives after
	// teardown. The world lease carries the zone hint for both paths.
	if (!bSeamless || PC.GetNetMode() != NM_Client || !PC.IsLocalController() || !EICoopSessionIdentity::MenuSession()) return;
	const FURL Destination(nullptr, *PendingURL, TRAVEL_Absolute);
	if (Destination.HasOption(TEXT("EICoopWorldLease=")))
		EICoopBroadcast::ClientLoadCover(PC, Destination.GetOption(TEXT("EILoadZone="), TEXT("")));
}

FAnnounce::FAnnounce(const FNames& Names)
{
	Previous = AnnouncedNames();
	if (Names.Valid()) AnnouncedNames() = Names; else AnnouncedNames().Reset();
}

FAnnounce::~FAnnounce()
{
	AnnouncedNames() = Previous;
}

const FNames* Announced()
{
	const TOptional<FNames>& Names = AnnouncedNames();
	return Names.IsSet() ? &Names.GetValue() : nullptr;
}

void Expect(UWorld& Leaving, const FNames& Names)
{
	FGuestAhead& S = Guest();
	// -EINoZoneAhead: development only, the guest's earlier order (load after the baseline) for comparisons.
	static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("EINoZoneAhead"));
	if (bOff || !Names.Valid()) { Cancel(); return; }
	S.Pending = Names;
	S.Leaving = &Leaving;
	S.Package = Leaving.GetOutermost()->GetName();
	S.ExpiresAt = FPlatformTime::Seconds() + 120.0;
	++S.Counts.Expected;
	if (!S.Hook.IsValid()) S.Hook = FCoreUObjectDelegates::PostLoadMapWithWorld.AddStatic(&WorldLoaded);
}

void Cancel()
{
	FGuestAhead& S = Guest();
	S.Pending.Reset();
	S.Leaving.Reset();
}

AEIMapActor* Take(UWorld& World, const FString& Map, const FString& Mob, FString& OutRenderMode, bool& bOutEnvironment)
{
	FGuestAhead& S = Guest();
	bOutEnvironment = S.EnvironmentWorld.Get() == &World;
	if (bOutEnvironment) OutRenderMode = S.EnvironmentMode;
	S.EnvironmentWorld.Reset();
	AEIMapActor* Built = S.Map.Get();
	if (!Built) { S.Map.Reset(); return nullptr; }
	if (S.World.Get() != &World || Built->GetWorld() != &World || S.Built.Map != Map || S.Built.Mob != Mob)
	{
		++S.Counts.Discarded;
		UE_LOG(LogEICoopZoneAhead, Log, TEXT("zone ahead %s/%s discarded for %s/%s"), *S.Built.Map, *S.Built.Mob, *Map, *Mob);
		DropBuilt();
		return nullptr;
	}
	S.Map.Reset();
	S.World.Reset();
	S.Built = FNames();
	++S.Counts.Adopted;
	UE_LOG(LogEICoopZoneAhead, Log, TEXT("zone ahead %s/%s adopted"), *Map, *Mob);
	return Built;
}

const FCounts& Counts()
{
	return Guest().Counts;
}
}
