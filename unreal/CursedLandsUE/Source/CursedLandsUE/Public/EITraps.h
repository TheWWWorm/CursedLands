#pragma once

#include "CoreMinimal.h"
#include "EIFormats_traps.h"
#include <map>
#include "EIAuthoritySubsystem.h"
#include "EITraps.generated.h"

struct FEISavedTrap;

// The zone's magic traps (game/traps.gd MagicTraps, the original
// CMagicTrapObject): each .mob MAGIC_TRAP casts its spell, with no caster,
// from its place at the hostile units in its areas, every `interval` 55 ms
// ticks or once as each unit enters (ei::traps). A spell that targets no unit
// goes to the trap's fixed points instead. The remake's ObjectActivity wake
// only skips ticks of traps far from every unit (the countdown starts at 0, so
// a waking trap behaves as one that ran): every trap here runs every tick.
UCLASS()
class CURSEDLANDSUE_API UEITrapSubsystem : public UEIAuthoritySubsystem
{
	GENERATED_BODY()

public:
	static UEITrapSubsystem* Get(const UObject* WorldContext);

	// World._register_object: the map's MAGIC_TRAP records not yet known, with
	// the masks of the map diplomacy as loaded. SourceDiplomacy: a merged object's own map's diplomacy by NID (a
	// quest overlay's traps: world.gd passes the extra MOB's matrix; AUD-2446d6f).
	void AddFromMob(const ei::Mob& Mob, const ei::Terrain& Terrain, const std::map<uint32_t, std::vector<int32_t>>* SourceDiplomacy = nullptr);
	// Script ActivateTrap(trap, on).
	bool SetActive(int64 Nid, bool bOn);
	// Script SetCP / SetCPFast of a trap object: its casting origin and wake cell follow it, over the new ground
	// (0x52a4b0 reads the object's current position before the terrain height; AUD-ec17d65). The authored trigger
	// circles stay. EI metres; Z over the ground.
	bool MoveTrap(int64 Nid, const FVector& Pos, float GroundZ);
	void Save(TArray<FEISavedTrap>& Out) const;
	int32 Restore(const TArray<FEISavedTrap>& In);
	// ObjectActivity.wake_at: a light or view wakes the traps around a point
	// (Unreal; RadiusM metres). A trap never sleeps again once woken.
	void WakeAt(const FVector& At, float RadiusM);
	int32 AwakeCount() const;

	virtual void TickAuthority(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEITrapSubsystem, STATGROUP_Tickables); }

	int32 Count() const { return int32(Traps.size()); }
	const ei::traps::Trap* Find(int64 Nid) const;
	// Smoke: ticks run, casts (each unit or point), ActivateTrap calls, and the
	// first casts ("<nid> <spell> -> <target>").
	int32 Ticks = 0, Casts = 0, Activations = 0;
	int32 UnitListsBuilt = 0;  // AUD-ee34f88: the passes that gathered the world's units (none while every trap sleeps)
	TArray<FString> CastLog;
	// Smoke: each trap ("<nid> <spell> mask=<hex> areas=<n> targets=<n> interval=<n> once=<0/1>").
	TArray<FString> Describe() const;

private:
	friend class FEITrapTickLiveTargetsTest;  // CursedLands.Campaign.Traps.LiveTargetsAndPresence
	friend class FEITrapFrameStepsTest;  // CursedLands.Campaign.Traps.EachStepOfAFrame
	friend struct FEITrapRestoreWorld;  // EITrapRestoreTests.cpp: the seen list and the arming after a load
	friend class FEITrapSeenRestoreTest;
	friend class FEITrapLaterAfterLoadTest;
	friend class FEITrapHiddenTargetTest;
	friend class FEITrapsAsleepTest;  // AUD-ee34f88
	struct FTrap
	{
		ei::traps::Trap T;
		float GroundZ = 0.0f;  // EI ground height under the trap
		bool bAwake = false;   // ObjectActivity._traps; a zone not of type "game" has no active set
	};
	std::vector<FTrap> Traps;
	float Clock = 0.0f;
	void Fire(FTrap& F, const std::vector<int64_t>& Ids);
	// Automation only: stands in for Fire (a cast whose effect the test decides).
	TFunction<void(FTrap&, const std::vector<int64_t>&)> TestFire;
	void WakePass();
	bool ActivityApplies() const;
	bool bRestored = false;
};
