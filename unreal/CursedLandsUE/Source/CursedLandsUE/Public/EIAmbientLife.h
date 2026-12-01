#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats_ambient.h"
#include "EIFormats_grass.h"
#include "EIFormats_waterfall.h"
#include <memory>
#include "EIAmbientLife.generated.h"

class AEIMapActor;
class UEIFigureComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
struct FEIAmbientParticleBuffer;
class UTexture2D;

// Optional client decoration (game/fx/ambient_life.gd; ei::ambient), on the
// terrain clock, nothing saved:
// - gfx_ambient_particles (ambient_particles.gd): up to 192 world-anchored
//   regional particles (pollen, falling leaves, Dead City motes, cave dust,
//   lava embers, desert dust, snow glitter, Gipat fireflies) in the 7 x 7
//   cells of 8 m round the focus, one mesh of six-vertex quads at their
//   anchors (UV0 corner, UV1 seed and kind, UV2 size) rebuilt when the focus
//   crosses a cell; M_EIAmbientParticles poses them as view-aligned
//   billboards and fades them by phase, distance, night, rain, snow and the
//   nearest 16 units (a 16 x 1 float texture). -EINoAmbientParticles.
// - gfx_ambient_wildlife (ambient_models.gd): two ground residents and a
//   flock of three birds as original animal figures (UEIFigureComponent,
//   decorated: no unit, collision or shadows), wandering round their homes
//   and fleeing units. -EINoAmbientWildlife.
UCLASS()
class CURSEDLANDSUE_API AEIAmbientLife : public AActor
{
	GENERATED_BODY()

public:
	AEIAmbientLife();
	void Setup(AEIMapActor* InMap, const FString& MapName);
	// ambient_life.gd refresh: a changed gfx_ambient_wildlife or gfx_ambient_particles clears the zone's ambient
	// layer and sets it up again for the rows now in effect (AUD-109d77f).
	void RefreshGraphics();
	void SceneryChanged(const AEIMapActor* Source,const TArray<FBox2D>& Bounds);
	virtual void Tick(float DeltaSeconds) override;

	// Smoke counters.
	int32 Particles = 0, Rebuilds = 0, CellsBuilt = 0, Threats = 0, Updates = 0;
	int32 Kinds[8] = {0, 0, 0, 0, 0, 0, 0, 0};
	double BuildMs = 0.0, LifeMs = 0.0;
	int32 ParticleGeometryCreates = 0, ParticleGeometryUpdates = 0;
	uint64 ParticleVerticesRequested = 0;
	float Night = 0.0f, Rain = 0.0f, Snow = 0.0f;
	FString Context, Biome;
	int32 Critters() const { return Shown.Num(); }
	int32 PeakCritters = 0;
	// The first shown animal's ground point (Unreal), ground residents first.
	bool FirstCritter(FVector& Out) const;
	const ei::ambient::Life& Wildlife() const { return Life; }
	TMap<FString, int32> SpeciesSeen;  // residents created per species
	FString FirstFigure;  // the first animal: species, scale, shown parts, EI point

private:
	friend class FEIAmbientParticleBufferTest;
	friend class FEIAmbientLiveOptionsTest;
	void InitializeParticles(UMaterialInterface* Base);
	void ApplyParticleRecords(const std::vector<ei::ambient::Record>& Records, float Scale);
	void Rebuild(const ei::Vec2& Centre);
	void UpdateThreats(const ei::Vec2& Centre);
	void SyncCritters();
	ei::ambient::Habitat HabitatAt(ei::Vec2 P, bool bScenery) const;
	ei::ambient::Ground GroundAt(ei::Vec2 P) const;
	bool Available(const std::string& Kind);
	void Clear();
	static bool ParticlesWanted(const std::string& Context, bool bMaterial);
	static bool WildlifeWanted(const std::string& Context);

	TWeakObjectPtr<AEIMapActor> Map;
	FString SetupMapName;
	std::string ContextName, BiomeName;
	uint32 Seed = 0;
	bool bParticles = false, bWildlife = false;
	std::array<bool, 64> Lava{};
	std::unique_ptr<ei::grass::Field> Land;
	std::unique_ptr<ei::falls::Surface> Surface;
	ei::ambient::Admission Admission;
	ei::ambient::Life Life;
	std::vector<ei::ambient::Threat> LifeThreats;
	TMap<FString, bool> Probed;  // kind -> the figure builds
	struct FCritter
	{
		TObjectPtr<USceneComponent> Holder;
		TObjectPtr<UEIFigureComponent> Figure;
	};
	TMap<int32, FCritter> Shown;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Material;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Component;
	TSharedPtr<FEIAmbientParticleBuffer> ParticleBuffer;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> ThreatTexture;
};
