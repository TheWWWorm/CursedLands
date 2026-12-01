#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EIFormats.h"
#include "EIWindSubsystem.generated.h"

class UMaterialParameterCollection;

// The world wind (game/src/game/fx/weather_wind.gd, sampled by terrain.gd
// wind_frame) as one engine-wide state: every frame ei::wind::sample writes
// MPC_EIWind's WindState (direction in Unreal XY, amplitude, gust) and
// WindPhases, which M_EIFigureFoliage reads for the tree and bush sway, and
// the same frame drifts the smoke of the fire particles (AEIParticles: the
// original up_fire's wind x size x strength x 0.15 per tick). The original
// sets no wind direction at zone start (DefaultWindForce 0.4, no gradient),
// so the direction wanders round the remake's default diagonal; caves are
// sheltered. Rain and snow (AEIRainSnow::Precipitation) raise the storm term.
UCLASS()
class CURSEDLANDSUE_API UEIWindSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UEIWindSubsystem* Get(const UObject* WorldContext);

	// -EIWindForce=<0..1> overrides the default force (smoke tests).
	void Start(const FString& MapName, bool bSheltered);
	bool IsRunning() const { return bStarted; }

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIWindSubsystem, STATGROUP_Tickables); }
	virtual bool IsTickable() const override { return bStarted; }

	ei::wind::Frame Frame;
	double Seconds = 0.0;  // the wind clock (game time: it holds while paused)
	float Force = ei::wind::DefaultForce;
	bool bSheltered = false;
	int32 Updates = 0;
	bool bCollectionFound = false;
	float Rain = 0.0f, Snow = 0.0f;  // the last frame's precipitation (the storm term's input)

private:
	bool bStarted = false;
	uint32 Seed = 0;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollection> Collection;
};
