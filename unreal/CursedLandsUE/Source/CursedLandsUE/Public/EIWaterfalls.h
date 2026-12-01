#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIWaterfalls.generated.h"

class AEIMapActor;
class UMaterialInstanceDynamic;
class UStaticMesh;

// gfx_waterfalls (game/fx/waterfalls.gd, waterfall_field.gd; ei::falls):
// the falls classified from the authored liquid vertices each get a foam
// shell over their own water triangles (M_EIWaterfall: the water's vertex
// waves, lifted 4.5 cm, flowing foam down the free-fall time) and a bounded
// set of spray billboards at the lip, the impact and the mist (M_EIWaterSpray:
// the remake's fixed 2 / 4 / 8 s cycles on the 16 s fall clock). Both draw
// within 110 m and cast no shadow. -EINoWaterfalls turns them off.
UCLASS()
class CURSEDLANDSUE_API AEIWaterfalls : public AActor
{
	GENERATED_BODY()

public:
	AEIWaterfalls();
	void Setup(AEIMapActor* InMap);
	// terrain.gd set_water_offset -> _waterfalls.request_refresh: after a
	// water level change the falls are classified and built again.
	void Refresh();
	int32 Refreshes = 0;
	virtual void Tick(float DeltaSeconds) override;

	// Smoke counters.
	int32 Falls = 0, Candidates = 0, Conflicts = 0, ShellVertices = 0, Sprites = 0;
	int32 Roles[3] = {0, 0, 0};  // lip, impact, mist sprites
	int32 ClockUpdates = 0;
	double BuildMs = 0.0;
	FVector2D FirstLip = FVector2D::ZeroVector;  // EI metres, the first classified fall's lip (also with -EINoWaterfalls)
	FVector2D FirstDirection = FVector2D::ZeroVector;
	float FirstDrop = 0.0f, FirstWidth = 0.0f;

private:
	void AddMesh(UStaticMesh* Mesh);
	TArray<TWeakObjectPtr<UStaticMeshComponent>> Parts;
	TWeakObjectPtr<AEIMapActor> Map;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ShellMaterial;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> SprayMaterial;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> Meshes;
};
