#include "EIUnitMovement.h"

#include "Dom/JsonObject.h"
#include "Components/CapsuleComponent.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"

UEIUnitMovement::UEIUnitMovement()
{
	// Reuse stationary contacts with static ground. UE invalidates the cached
	// floor for movement, teleports and dynamic/removed/non-blocking bases.
	// Keep the stock path as a development counterfactual for measurements.
	bAlwaysCheckFloor = FParse::Param(FCommandLine::Get(), TEXT("EINoFloorCache"));
	bCountQueries = FParse::Param(FCommandLine::Get(), TEXT("EIProfileMovement"))
		|| FCString::Strifind(FCommandLine::Get(), TEXT("EIMovementProbe=")) != nullptr;
}

void UEIUnitMovement::TickComponent(float DeltaSeconds, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	if (bCountQueries) ++MovementTicks;
	if (!bAlwaysCheckFloor && CharacterOwner)
	{
		float Radius, HalfHeight;
		CharacterOwner->GetCapsuleComponent()->GetScaledCapsuleSize(Radius, HalfHeight);
		// Gear/training can resize the capsule directly. Unlike Crouch(), that
		// API does not invalidate CharacterMovement's stationary floor result.
		if (Radius != PreviousRadius || HalfHeight != PreviousHalfHeight)
		{
			bForceNextFloorCheck = true;
			PreviousRadius = Radius;
			PreviousHalfHeight = HalfHeight;
		}
	}
	Super::TickComponent(DeltaSeconds, TickType, ThisTickFunction);
}

void UEIUnitMovement::ComputeFloorDist(const FVector& CapsuleLocation, float LineDistance, float SweepDistance,
	FFindFloorResult& OutFloorResult, float SweepRadius, const FHitResult* DownwardSweepResult) const
{
	if (bCountQueries) ++FloorQueries;
	Super::ComputeFloorDist(CapsuleLocation, LineDistance, SweepDistance, OutFloorResult, SweepRadius, DownwardSweepResult);
}

bool UEIUnitMovement::IsWalkable(const FHitResult& Hit) const
{
	if (!Super::IsWalkable(Hit)) return false;
	const AEIMapActor* Map = Cast<AEIMapActor>(Hit.GetActor());
	if (!Map || Map->StandsOnFloor(Hit.ImpactPoint)) return true;
	++RefusedFloors;
	return false;
}

void UEIUnitMovement::AppendStats(UWorld* World, FJsonObject& Json)
{
	uint64 Queries = 0, Ticks = 0;
	int32 Units = 0, AlwaysCheck = 0;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		const UEIUnitMovement* Move = Cast<UEIUnitMovement>(It->GetCharacterMovement());
		if (!Move || !Move->bCountQueries) continue;
		++Units;
		AlwaysCheck += Move->bAlwaysCheckFloor;
		Queries += Move->FloorQueries;
		Ticks += Move->MovementTicks;
	}
	if (Units == 0) return;
	Json.SetNumberField(TEXT("movement_profile_units"), Units);
	Json.SetNumberField(TEXT("movement_always_check_floor"), AlwaysCheck);
	Json.SetNumberField(TEXT("movement_floor_queries"), double(Queries));
	Json.SetNumberField(TEXT("movement_ticks"), double(Ticks));
}
