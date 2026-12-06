#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats_mist.h"
#include "EIFormats_grass.h"
#include "EIFormats_waterfall.h"
#include <map>
#include <memory>
#include "EIWaterMist.generated.h"

class AEIMapActor;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMesh;
class UStaticMeshComponent;
class UTexture2D;

// gfx_weather_mist (game/fx/weather_mist.gd; ei::mist): thin local mist over
// verified water and swamp round the camera. Each admitted 12 m cell is a
// box of the engine cube in M_EIWaterMist, a Volume-domain material that
// adds its density (the remake's FOG shader: the cell's 6 x 6 source mask,
// a 4 m layer over the surface, wind-drifted wisps, the hour's and the
// wetness's weights, capped below an optical depth of 1) to the engine's
// volumetric fog, as the remake's FogVolumes do Godot's. At most 6 cells
// within 24 m, one new cell built a frame, 16 cached. -EINoWaterMist turns it off.
UCLASS()
class CURSEDLANDSUE_API AEIWaterMist : public AActor
{
	GENERATED_BODY()

public:
	AEIWaterMist();
	void Setup(AEIMapActor* InMap, const FString& MapName);
	virtual void Tick(float DeltaSeconds) override;
	// A water level changed (script SetWaterLevel): the sources follow the
	// levels (weather_mist.gd rebuilds on a new water_offsets signature).
	void Refresh();

	// Smoke counters.
	int32 Volumes() const { return Live.Num(); }
	int32 CellsBuilt = 0, SourceCells = 0, SourceTexels = 0, Updates = 0, Refreshes = 0;
	double BuildMs = 0.0;
	float Rain = 0.0f, Wetness = 0.0f, WaterWeight = 0.0f, SwampWeight = 0.0f;
	FString Region;
	FVector2D FirstSource = FVector2D(-1.0, -1.0);  // EI metres: the first source cell's centre

private:
	friend class FEIWaterMistMaskCacheTest;
	struct FVolume
	{
		TObjectPtr<UStaticMeshComponent> Component;
		TObjectPtr<UMaterialInstanceDynamic> Material;
		double Birth = 0.0;
	};
	void Admit(const ei::Vec2& Centre);
	void Install(const FIntPoint& Key, const ei::mist::Mask& Mask);
	void ClearVolumes();

	TWeakObjectPtr<AEIMapActor> Map;
	std::string RegionName;
	std::array<bool, 64> Lava{};
	std::unique_ptr<ei::grass::Field> Land;
	std::unique_ptr<ei::falls::Surface> Surface;
	std::map<std::pair<int, int>, ei::mist::Mask> Cache;
	// The map's authored floors the cached masks were built under (AEIMapActor::AuthoredFloorRevision): a floor added,
	// moved or removed by a script measures the cells again.
	uint64 CacheFloorRevision = 0;
	TMap<FIntPoint, FVolume> Live;
	ei::mist::Climate Climate;
	double Clock = -1.0, Hours = -1.0;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Base;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> Cube;
	UPROPERTY(Transient)
	TMap<FIntPoint, TObjectPtr<UTexture2D>> Masks;
};
