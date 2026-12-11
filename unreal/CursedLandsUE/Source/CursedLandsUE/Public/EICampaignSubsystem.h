#pragma once

#include "CoreMinimal.h"
#include "EISaveGame.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "EICampaignSubsystem.generated.h"

class UEISaveGame;
struct FEISavedZone;

// CampaignState.zones and Session.leave_zone's handoff between levels: each
// zone visited, as it was left (a UEISaveGame snapshot kept as bytes,
// CampaignState.store_zone), and the trip under way (the zone left, the
// target, its entrance and the snapshot carrying the party, purse, campaign
// variables and clock). A game-instance subsystem, so it outlives the
// OpenLevel that loads the next zone; saves carry the zones (UEISaveGame::Zones).
// PAR-8b08698: a seat's camera view as it left a battle zone (game.exe SaveView slot 7 in LeaveZone 0x57a780): the
// next battle-zone arrival restores its distance and angle (RestoreView 0x4108d0), in the style it was kept in.
struct FEIZoneView
{
	bool bSet = false, bModern = false;
	float Distance = 0.0f, Angle = 0.0f;
};

UCLASS()
class CURSEDLANDSUE_API UEICampaignSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static UEICampaignSubsystem* Get(const UObject* WorldContext);
	// A folder/language change within one campaign keeps its state; changing
	// detected story identity invalidates same-named zones and pending travel.
	bool SelectCampaign(const FString& Id);
	// Explicit accepted New Game: discard in-memory story state even for the same identity.
	// Ordinary data reopening, loading and travel continue to use SelectCampaign.
	bool BeginNewCampaign(const FString& Id);
	const FString& CampaignId() const { return ActiveCampaign; }
	// Local camera preference across map travel (classic, shoulder, eyes).
	int32 LocalViewMode = 1;
	// CameraRig._zone_view_initialized: the first village view of the run resets the angle.
	bool bZoneViewInitialized = false;
	// Session.field_speed: the field clock the player chose (0 normal, 1 fast);
	// a village or the route map masks it without changing it.
	int32 FieldSpeed = 0;

	void StoreZone(const FString& Zone, UEISaveGame* Snapshot);
	// A fresh copy of the zone as it was left; null when it was never stored.
	UEISaveGame* StoredZone(const FString& Zone);
	bool HasZone(const FString& Zone) const { return Zones.Contains(Zone.ToLower()) || GuestZones.Contains(Zone.ToLower()); }
	// A co-op guest stores no zones: the host's list of them (state.visited).
	TSet<FString> GuestZones;
	TArray<FString> ZoneNames() const { TArray<FString> Out; Zones.GetKeys(Out); Out.Append(GuestZones.Array()); return Out; }
	// SideQuests.take_lmp: a quest taken again starts from its map, not from a stored zone.
	void ForgetZone(const FString& Zone) { Zones.Remove(Zone.ToLower()); }
	void SaveZones(TArray<FEISavedZone>& Out, const FString& Except) const;
	void RestoreZones(const TArray<FEISavedZone>& In);
	int32 NumZones() const { return Zones.Num(); }
	// The stored zone's bytes as it was left (null: never stored).
	const TArray<uint8>* ZoneBytes(const FString& Zone) const { return Zones.Find(Zone.ToLower()); }
	// The zones this campaign has stored (left at least once), lower-case.
	TArray<FString> StoredZoneIds() const { TArray<FString> Ids; Zones.GetKeys(Ids); return Ids; }
	// Read-only whole-state evidence for isolation/lifecycle regressions.
	FString StateFingerprint() const;

	// Serialize the departure before publishing it. A refused world change restores
	// the source zone and previous handoff. Dispatch runs with the new handoff available.
	bool BeginTravel(const FString& From, const FString& To, int32 Entrance, UEISaveGame* Party,
		TFunction<bool()> Dispatch = {});
	// The trip under way, once (false when there is none).
	bool TakeTravel(FString& From, FString& To, int32& Entrance, UEISaveGame*& Party);

	// Smoke: trips begun this session and their legs ("<from> -> <to>:<entrance>").
	int32 Travels = 0;
	TArray<FString> TravelLog;
	int32 SmokeLegs = 0;  // -EIPlayTravel legs done (trips and reloads)
	// The travel map's last opening and pick (its smoke fields, carried across the trip).
	FString TravelMapLog;

	// CampaignState.island_returns (remake, EIIslands.cpp): by allod, where a
	// voluntary trip off that island left from (saved); a zone of that allod
	// entered clears it. PendingResume: the return trip under way; its arrival
	// takes it as ArrivalResume (the party's spots there).
	TMap<FString, FEIIslandReturn> IslandReturns;
	// CampaignState.side_quests (remake, EISideQuests.cpp): quest id -> active,
	// done or rewarded (saved; a new campaign starts without).
	TMap<FString, FString> SideQuests;
	FEIIslandReturn PendingResume, ArrivalResume;
	bool bPendingResume = false, bArrivalResume = false;
	void SaveIslands(TArray<FEIIslandReturn>& Out) const;
	void RestoreIslands(const TArray<FEIIslandReturn>& In);
	// Smoke: return trips taken and what the island trips did.
	int32 IslandTrips = 0;
	FString IslandLog;

	FEIZoneView LeftBattleView;  // PAR-8b08698: this seat's view when it last left a battle zone

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICampaignTravelTransactionTest;
	friend class FEICampaignTravelPreflightTest;
	bool bFailTravelSerialization = false;
#endif
	void ClearStoryState();
	FString ActiveCampaign = TEXT("cursed_lands");
	TMap<FString, TArray<uint8>> Zones;
	bool bTrip = false;
	FString TripFrom, TripTo;
	int32 TripEntrance = 0;
	TArray<uint8> TripParty;
};
