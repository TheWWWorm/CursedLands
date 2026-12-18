#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include <array>
#include "EIFormats.h"
#include "EIFormats_direct.h"
#include "EIMissile.generated.h"

class AEIUnit;
class UStaticMeshComponent;
class UWorld;
struct FEISavedMissileActorRef;
struct FEISavedPhysicalShot;

// An arrow, bolt or spit (game/projectile.gd): a 0.9 m shaft launched at the
// strike's hit frame that flies straight at the target's centre + 1 m at
// 28 m/s (ei::play::missileStep, re-aimed every tick) and lands the blow
// decided at the launch when it arrives. A target that dies or leaves first
// takes nothing; a shooter that is gone still hits.
UCLASS()
class CURSEDLANDSUE_API AEIMissile : public AActor
{
	GENERATED_BODY()

public:
	AEIMissile();

	static void SaveRunning(UWorld* World, TArray<FEISavedPhysicalShot>& Out,
		TFunctionRef<FEISavedMissileActorRef(const AEIUnit*)> RefOf);
	static void RestoreRunning(UWorld* World, const TArray<FEISavedPhysicalShot>& In,
		TFunctionRef<AEIUnit*(const FEISavedMissileActorRef&)> UnitOf);
	// A restored shot by or at a co-op guest's hero hangs where it was saved, unseen and without ageing, until that
	// body is deployed (CL-990). HeroOf: the key's hero, or null and whether it is on its way. An absent player's shot
	// at a unit hits without its shooter, as any whose shooter is gone; a free-aim one, and one at that hero, wait on.
	// Replaced: a new hero has that key's name, and what still waits for the old one is not the new one's.
	static void ResumeWaiting(UWorld* World, TFunctionRef<AEIUnit*(const FString&, bool&)> HeroOf, TFunctionRef<bool(const FString&)> Replaced);
	bool IsWaiting() const { return !SourceKey.IsEmpty() || !TargetKey.IsEmpty(); }

	// bHit false: a miss, which still alerts the target on arrival.
	// A shot at a unit: the hit was rolled at the strike, the damage at the launch;
	// the struck part, the armour and the wear are the target's on arrival.
	void Launch(AEIUnit* Shooter, AEIUnit* Target, bool bHit, const ei::direct::Shot& Record);

    void LaunchDirect(AEIUnit* Shooter, const FVector& Direction, const ei::direct::Shot& Record, float RangeCm,
        TOptional<FGuid> CommittedWeapon = {});
    virtual void Tick(float DeltaSeconds) override;
	void BeginReplicaVisual(bool bDirectShot);
	bool IsReplicaVisual() const { return bReplicaVisual; }
	bool IsDirectShot() const { return bDirect; }
	bool VisibleToCoop() const;

	UPROPERTY(VisibleAnywhere, Category = "EI")
	TObjectPtr<UStaticMeshComponent> Shaft;

	// Missiles launched and arrived in this process (smoke counts).
	static int32 Launched;
	static int32 Arrived;
    const ei::direct::Shot* DirectSnapshot() const { return bDirect ? &DirectRecord : nullptr; }
    FVector DirectFlightDirection() const { return DirectDirection; }
    static int32 DirectLaunched;
    static int32 DirectArrived;
    static int32 DirectBlocked;
    static int32 DirectExpired;

private:
	bool bReplicaVisual = false;
    bool bDirect = false;
    FVector DirectDirection = FVector::ForwardVector;
    float Remaining = 0;
    ei::direct::Shot DirectRecord;
    FGuid LaunchWeaponInstance;
    void TickDirect(float DeltaSeconds);
    void PrepareVisual();
	FVector Goal() const;
	void Aim(const FVector& At);

	TWeakObjectPtr<AEIUnit> Source, Target;
	FString SourceKey, TargetKey;  // the guests' heroes this shot waits for
	bool bHit = false;
	float Damage = 0.0f;
	int32 Part = 1;
	std::array<float, 7> Types{};
	ei::play::Wear Wear;
};
