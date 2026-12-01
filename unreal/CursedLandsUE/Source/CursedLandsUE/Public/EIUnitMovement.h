#pragma once

#include "CoreMinimal.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EIUnitMovement.generated.h"

// Native movement with opt-in diagnostics for real floor-query costs.
UCLASS()
class CURSEDLANDSUE_API UEIUnitMovement : public UCharacterMovementComponent
{
	GENERATED_BODY()
public:
	UEIUnitMovement();
	virtual void TickComponent(float DeltaSeconds, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void ComputeFloorDist(const FVector& CapsuleLocation, float LineDistance, float SweepDistance,
		FFindFloorResult& OutFloorResult, float SweepRadius, const FHitResult* DownwardSweepResult = nullptr) const override;
	// world.gd ground_at: map scenery is a floor only where the authored BASE floors are (AEIMapActor::StandsOnFloor).
	virtual bool IsWalkable(const FHitResult& Hit) const override;
	mutable uint64 RefusedFloors = 0;
	static void AppendStats(UWorld* World, class FJsonObject& Json);
	mutable uint64 FloorQueries = 0;
	uint64 MovementTicks = 0;
	bool bCountQueries = false;
private:
	float PreviousRadius = -1.0f, PreviousHalfHeight = -1.0f;
};
