#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats.h"
#include "EIFormats_sandstorm.h"
#include "EISandStorm.generated.h"

class UMaterialInstanceDynamic;
class UStaticMeshComponent;

// CL-547: sand storms over Suslanger's outdoor game zones (ei::weather::sand), the remake's own desert weather beside
// the original's rain and snow. The authority draws the 64-tick chance; a guest shows the host's state and fade
// (FEICoopGuestView Sand / SandFade) through the same ShowStorm the host's own change goes through, so both seats
// fade one storm the same way. The storm's strength drives a field of blowing sand streaks round the camera's view
// of the ground (one static grid in M_EISandStreaks, placed by its vertex shader) and the sand haze that
// UEIDaylightSubsystem lays on the fog. gfx_weather_sand (Effects) hides both on a seat; the storm still runs.
// -EISandStorm=1 (smoke) starts one at once and holds it; -EISandStorm=0 holds it calm.
UCLASS()
class CURSEDLANDSUE_API AEISandStorm : public AActor
{
	GENERATED_BODY()

public:
	AEISandStorm();

	// bDesert: ei::weather::sand::desertZone of this zone; bAuthority: the host's chance runs here.
	void Setup(bool bInDesert, bool bInAuthority);
	// Held at state 0 or 1 with no fade (smoke).
	void Force(int32 State);
	// Weather.on_event for the storm on every seat: the host's own change and a guest's copy of it, once per change.
	void ShowStorm(int32 State, float FadeTicks);
	static AEISandStorm* Find(const UObject* WorldContext);

	virtual void Tick(float DeltaSeconds) override;

	// The storm's strength (0..1) at the last frame, and what this seat shows of it (0 with gfx_weather_sand off).
	float Strength() const { return LastStrength; }
	float ShownStrength() const { return LastShown; }
	int32 State() const { return Host.state; }
	float ChangeFade = 0.0f;  // the fade (ticks) of the last change, for the guests
	bool bDesert = false;
	bool bAuthority = true;
	bool bHeld = false;
	int32 Ticks = 0, Changes = 0;
	int32 StreaksDrawn = 0;  // the last frame's

	static constexpr float TickSeconds = 0.055f;

private:
	friend class FEISandStormTest;
	void Build();
	void Draw();
	ei::weather::sand::Host Host;
	ei::weather::Shown View;
	float Accumulator = 0.0f;
	float LastStrength = 0.0f, LastShown = 0.0f;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Grid;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Material;
};
