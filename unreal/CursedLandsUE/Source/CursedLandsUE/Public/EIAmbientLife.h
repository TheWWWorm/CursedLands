#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats_ambient.h"
#include "EIFormats_fish.h"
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
	// ambient_life.gd: the centre is game.rig, which stands on the direct view's subject (PAR-4f2e997); the tactical
	// view's camera pawn otherwise. The one view centre, AEIHUD::MinimapCentre, for a camera pawn; else the actor.
	static FVector ViewCentre(const AActor* Rig);
	AEIAmbientLife();
	void Setup(AEIMapActor* InMap, const FString& MapName);
	// ambient_life.gd refresh: a changed gfx_ambient_wildlife or gfx_ambient_particles clears the zone's ambient
	// layer and sets it up again for the rows now in effect (AUD-109d77f).
	void RefreshGraphics();
	void SceneryChanged(const AEIMapActor* Source,const TArray<FBox2D>& Bounds);
	// AUD-c55f68f (ambient_habitats.gd's water-offset signature): the map's water levels moved (a script drained or
	// raised a liquid, a save restored it): the water the residents and particles stand by is read again at the new
	// levels and every admitted cell is measured again. AEIMapActor::FlushWaterRebuild calls it, as the mist's.
	void RefreshWater();
	int32 WaterRefreshes = 0;
	// AUD-7847dfa (ambient_ground.gd elevation): where a resident's figure stands (Unreal): on the drawn land, which
	// gfx_soft_ground lifts by the loose snow or sand; its walking and slope checks keep the authored ground.
	FVector CritterPoint(const ei::ambient::Resident& R) const;
	// The habitat at an EI point as the residents and particles see it, without the scenery (tests).
	ei::ambient::Habitat HabitatForTest(ei::Vec2 P) const { return HabitatAt(P, false); }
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
	// AUD-99a7031: the animal figures built (the species' probes included), and the probes a species' first resident
	// took over instead of building its own.
	int32 FigureBuilds = 0, ProbesAdopted = 0;
	FString FirstFigure;  // the first animal: species, scale, shown parts, EI point
	// CL-546: the fish schools in the water near the camera (ei::fish::Shoal), drawn as one mesh.
	const ei::fish::Shoal& Fish() const { return Shoal; }
	int32 FishShown = 0, FishMeshCreates = 0, PeakSchools = 0;
	double FishMs = 0.0;
	FString FishBounds() const;  // the drawn mesh's world box and whether it is visible

private:
	friend class FEIAmbientParticleBufferTest;
	friend class FEIAmbientLiveOptionsTest;
	friend class FEIAmbientThreatsTest;  // AUD-49cc5c0
	friend class FEIAmbientThreatUploadTest;  // AUD-989c4fa
	friend class FEIAmbientFishTest;  // CL-546
	friend class FEIAmbientFigureProbeTest;  // AUD-99a7031
	void InitializeParticles(UMaterialInterface* Base);
	void ApplyParticleRecords(const std::vector<ei::ambient::Record>& Records, float Scale);
	void Rebuild(const ei::Vec2& Centre);
	void UpdateThreats(const ei::Vec2& Centre);
	// The threats from the units near this seat's view (null: no camera, every unit counts).
	// TanX, TanY: the view's half-angle tangents as the renderer projects it (EIViewTangents).
	void UpdateThreatsIn(const ei::Vec2& Centre, const struct FMinimalViewInfo* View, double TanX, double TanY);
	void SyncCritters();
	ei::ambient::Habitat HabitatAt(ei::Vec2 P, bool bScenery) const;
	ei::ambient::Ground GroundAt(ei::Vec2 P) const;
	// The liquid's top over a ground point (none for lava or dry ground), and its depth there.
	ei::ambient::Liquid LiquidAt(ei::Vec2 P) const;
	float WaterDepthAt(ei::Vec2 P) const;
	void StepFish(const ei::Vec2& Centre, float DeltaSeconds, double Seconds);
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
	// A species' built probe, hidden, until its first resident takes it over (AmbientLife._model_for keeps it too).
	TMap<FString, TObjectPtr<UEIFigureComponent>> Spares;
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
	// AUD-989c4fa: the rows in ThreatTexture now (empty: none uploaded yet) and the uploads made; unchanged rows
	// are not sent again.
	TArray<float> ShownThreats;
	int32 ThreatUploads = 0;
	ei::fish::Shoal Shoal;
	std::vector<ei::fish::Mesh> FishBodies;  // one per ei::fish::kinds()
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> FishComponent;
	int32 FishVertices = -1;
};
