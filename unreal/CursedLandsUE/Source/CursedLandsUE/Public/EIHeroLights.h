#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIHeroLights.generated.h"

class AEIUnit;
class UMaterialParameterCollection;
class UPointLightComponent;

// The hero light (game.gd _update_hero_lights): every living, shown party
// unit carries a (216, 216, 116) light of radius 5 m (the CD 1.06 registry's, GitHub #280), 2 m over its feet,
// day and night (Auto in the classic view when path tracing is off). The original
// combines it with the day's light by the max, so the noon sun hides it:
// here its intensity is scaled by the share above the sun and ambient
// colours (ei::gfx::mapLightOver), with the original falloff (non-inverse-
// squared, exponent 1) at ei::gfx::FlatLightGain x the sun's intensity.
// -EINoHeroLight turns it off. On a co-op guest (bReplica) the lights follow the host's records: every living,
// shown player-controlled unit's replica (Godot: party_units() with a controller, on every peer).
UCLASS()
class CURSEDLANDSUE_API AEIHeroLights : public AActor
{
	GENERATED_BODY()

public:
	AEIHeroLights();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	static AEIHeroLights* Find(const UObject* WorldContext);

	int32 Shown() const { return Lights.Num(); }
	// Where the lights stand now (AEIMapActor's pass lights for the land).
	// Each shown hero light's position; Keys (when given) each light's own id, stable while it lives.
	void Positions(TArray<FVector>& Out, TArray<uint32>* Keys = nullptr) const;
	int32 Made = 0, Removed = 0;
	float Share = 0.0f;  // the last frame's brightest channel of ei::gfx::mapLightOver
	float Intensity = 0.0f;
	bool bReplica = false;

private:
	TMap<TWeakObjectPtr<AActor>, TObjectPtr<UPointLightComponent>> Lights;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UPointLightComponent>> Owned;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollection> ClassicLightCollection;
	int32 ClassicPositionCount = 0;
	bool bOff = false;

public:
	// The light's byte colour over 255 and radius (m), also the land's pass light (AEIMapActor): the CD 1.06
	// installer's Options values (ei::gfx::HeroLight*, GitHub #280). -EIHeroLight=R,G,B,Radius overrides them for
	// look comparisons (GH-241).
	float HeroR = 216 / 255.0f, HeroG = 216 / 255.0f, HeroB = 116 / 255.0f, HeroRadius = 5.0f;
	// The first live light's reach (m), for the game report; -1 without one.
	float FirstReach() const;
};
