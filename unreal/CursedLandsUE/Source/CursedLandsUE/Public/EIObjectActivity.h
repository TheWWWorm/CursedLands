#pragma once

#include "CoreMinimal.h"
#include "EIAuthoritySubsystem.h"
#include "EIObjectActivity.generated.h"

class AEIUnit;

// object_activity.gd: the original's active set in a campaign zone. Units outside
// it are frozen: no movement, decisions, chatter, step noise or regeneration.
// -EINoActivity keeps every unit updating.
UCLASS()
class CURSEDLANDSUE_API UEIObjectActivity : public UEIAuthoritySubsystem
{
	GENERATED_BODY()

public:
	static UEIObjectActivity* Get(const UObject* WorldContext);
	// An attacked unit (553f40), a unit spawned during play, a story actor.
	void WakeUnit(AEIUnit* Unit);
	// The exact state checks' t = 0: ObjectActivity.wake opens a tick in Godot and this subsystem's pass closes one.
	void WakePassNow();
	// A party unit's wake radius (58dff0): its buffed sight and life sense (port audit AUD-459a381).
	static float WakeRadiusOf(const AEIUnit& U);
	// 58d3d0 around a point: fireworks, clairvoyance.
	void WakeAt(const FVector& At, float RadiusMetres);
	bool IsFrozen(const AEIUnit* Unit) const;
	// Session._simulate_absence: the zone's first wake happens before its first tick.
	// False where no active set applies (ObjectActivity.applies).
	// Whether this authority mode keeps an active set at all (the zone type and daylight are checked by Arm).
	static bool ModeKeepsActiveSet(const class AGameModeBase* Mode);
	bool ArmForAbsence();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override { return true; }
	virtual void TickAuthority(float DeltaTime) override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIObjectActivity, STATGROUP_Tickables); }

	int32 ActiveUnits() const { return Counters.Num(); }
	int32 FrozenUnits() const { return Frozen; }
	int32 Freezes = 0;
	int32 Wakes = 0;

private:
	void Arm();
	void WakePass();
	void ExpirePass();
	void TickStart(UWorld* InWorld, ELevelTick TickType, float DeltaSeconds);
	FDelegateHandle TickStartHandle;
	int32 ExpiresDue = 0;
	void SetFrozen(AEIUnit* Unit, bool bFreeze);
	static bool Stays(const AEIUnit* Unit);
	TMap<TWeakObjectPtr<AEIUnit>, int32> Counters;
	float Accumulated = 0.0f;
	float Armed = 0.0f;
	int32 Frozen = 0;
	int8 Enabled = -1;
};
