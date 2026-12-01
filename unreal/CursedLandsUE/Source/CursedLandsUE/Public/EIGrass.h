#pragma once
#include "EIFormats_graphics_options.h"
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats_cover.h"
#include "EIFormats_fargrass.h"
#include "EIFormats_grass.h"
#include "EIFormats_surface.h"
#include "Tasks/Task.h"
#include <map>
#include <memory>
#include "EIGrass.generated.h"

class AEIMapActor;
class UHierarchicalInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UStaticMesh;

// gfx_grass (game/fx/terrain_details.gd TerrainDetails; ei::grass): grass
// tufts on green ground, streamed in 8 m chunks within 36 m of the camera's
// focus. Each chunk is a hierarchical instanced mesh of the 14-blade tuft
// (6 blades beyond 18 m) whose instances carry the tuft's colour and shape;
// M_EIGrass turns, bends and fades the blades and sways them in the world
// wind (MPC_EIWind), two-sided foliage lit and casting the sun's shadows.
// Worker jobs place the chunks (GrassChunkJob, 4 at once), nearest the focus
// and where it is heading first, and leave out tufts under the map's scenery
// boxes as the remake does (scenery_clear: a box grown by the 0.56 m leaf
// envelope crossing 0.025 m under to 0.88 m over the root). The game thread
// makes one finished chunk's mesh a frame. -EINoGrass turns it off.
// The far field (far_grass.gd; ei::fargrass): quadtree tiles of six-triangle
// patches out to the fog's end, planned by the focus every 0.2 s (fine tiles
// within 96 m, coarser beyond, at most 128), each one instanced mesh built
// within the frame budget; a tile retires once the tiles that replace it are
// in. M_EIFarGrass fades them in from 28 m, the fine-only roots out from 80 to
// 96 m and everything before the fog end; no shadows. -EINoFarGrass.
// The ground cover (biome_cover.gd; ei::cover): each near chunk also merges
// its flowers, dry tufts, fallen leaves, needles, twigs, stones, bushes and
// the bank reeds, cattails, wrack and shells into one static mesh; M_EICover
// collapses it from 28 to 36 m, thins it from 18 to 28 m and sways and
// presses the plants (vertex alpha) like the grass. -EINoCover.
UCLASS()
class CURSEDLANDSUE_API AEIGrass : public AActor
{
	GENERATED_BODY()

public:
	AEIGrass();
	void Setup(AEIMapActor* InMap, const FString& MapName);
	void SceneryChanged(const AEIMapActor* Source,const TArray<FBox2D>& Bounds);
	// terrain_details.gd water_changed: a scripted level change gives the workers a new water snapshot and retires the
	// grass placed against the old one; animated steps do so at most once a second, and once more at the end
	// (AUD-4490298).
	void WaterChanged(const AEIMapActor* Source, bool bAnimated);
	int32 WaterClears = 0;
	bool bWaterPending = false;
	double WaterNextSeconds = 0.0;
	void ApplyWaterChange();
	virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    void RefreshGraphics();
    void GraphicsFields(class FJsonObject& Out) const;
    void DeformationHistoryFields(class FJsonObject& Out) const;


	// Smoke counters.
	int32 Chunks() const { return Live.Num(); }
	int32 Tufts = 0, ChunksBuilt = 0, NearChunks = 0, UnderScenery = 0, LipTufts = 0;  // LipTufts: CL-487, placed without a shadow
	double BuildMs = 0.0;
	int32 FarTiles() const { return int32(Far.size()); }
	int32 FarPatches = 0, FarBuilt = 0, FarRetired = 0, FarPlans = 0, FarBias = 0, FarWanted = 0, FarCoarse = 0;
	double FarBuildMs = 0.0, FarMaxTileMs = 0.0;
	int32 CoverChunks = 0, CoverRecords = 0, CoverVertices = 0, CoverShores = 0, CoverTrees = 0, CoverFamilies = 0;
	int32 CoverRegional = 0, CoverSites = 0, CoverPools = 0;  // regional records placed; undead sites; cave pool tiles
	int32 CoverSea = 0, CoverSeaTiles = 0, CoverSeaChunks = 0;  // sea bed records placed; mean-water tiles; their 8 m chunks
	int32 CoverContacts = 0;  // stone contact discs built (biome_cover_contact.gd)
	int32 CoverLifted = 0;  // cover roots raised onto the soft layer
	int32 CoverFarChunks = 0;  // cover chunks built with their distant copy (LOD 1)
	int32 Mounds = 0, MoundSnowTiles = 0, MoundVertices = 0;  // biome_mounds.gd
	FVector2D MoundFirst = FVector2D(-1.0, -1.0);  // the first pile built (EI x, y)
	int32 CoverKinds[ei::cover::RegionEnd] = {};
	double CoverMs = 0.0, CoverMaxMs = 0.0;
	FString CoverBiome, CoverShoreChannels;
	int32 AtlasesLoaded = 0;  // the ground atlases loaded before any job (prepare_grass)
	double AtlasLoadMs = 0.0;

	// Near streaming over the benchmark's measured frames (ResetStreamStats at its first one). Gap chunks: wanted
	// chunks whose square comes within 28 m of the focus, where far grass is hidden, and that have no grass yet.
	struct FStreamStats
	{
		int32 Frames = 0, GapFrames = 0, MaxGap = 0, Chunks = 0, MaxFrameChunks = 0, MaxBacklog = 0, Launched = 0, Dropped = 0, MaxJobs = 0;
		int64 GapChunks = 0, DiskChunks = 0, Backlog = 0, LatencyFrames = 0;
		int32 MaxLatencyFrames = 0;
		double PlaceMs = 0, SceneryMs = 0, InstallMs = 0, CoverMs = 0, MoundMs = 0, MaxChunkMs = 0, FrameMs = 0, MaxFrameMs = 0;
	};
	FStreamStats Stream;
	static void ResetStreamStats(const UWorld* World);
	static void AppendBenchStats(const UWorld* World, class FJsonObject& Out);

private:
    friend struct FEIGrassTemporalVelocityFixture;
    friend class FEIGrassRenderHistory;
    void SetupTemporalHistory();
    FLinearColor GrassHistoryFocus=FLinearColor::Transparent;
    FLinearColor GrassHistoryPressureFocus=FLinearColor::Transparent;
    TSharedPtr<class FEIGrassRenderHistory,ESPMode::ThreadSafe> GrassRenderHistory;
    UPROPERTY(Transient)
    TArray<TObjectPtr<class UTexture2D>> GrassHistoryTextures;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEIGrassMaterialGcLifetimeTest;
    friend class FEIGrassPTNormalLifecycleTest;
#endif
    void RetireGraphics();
    void RefreshMaterialLighting();
    void ApplyMaterialLightingMode(int32 Mode);
    float AppliedGroundNormal = -1.0f;
    float GroundNormalLaunchValue = 0.3f;
    bool bGroundNormalLaunchRead = false;
    bool bGroundNormalLaunchOverride = false;
    FString SourceMapName;
    bool bGraphicsConfigured=false;
    uint32 GraphicsRevision=0;
    ei::graphics_options::VegetationState GraphicsState;
	struct FChunk
	{
		TObjectPtr<UHierarchicalInstancedStaticMeshComponent> Mesh;
		// CL-487: the chunk's tufts at a cliff lip (ei::grass::onLip), the same blades without a sun shadow.
		TObjectPtr<UHierarchicalInstancedStaticMeshComponent> Lip;
		TObjectPtr<class UStaticMeshComponent> Cover;
		TObjectPtr<class UStaticMeshComponent> Contacts;
		TObjectPtr<class UStaticMeshComponent> Mounds;
		bool bNear = false;
		int32 Count = 0, CoverCount = 0;
	};
	class UStaticMeshComponent* BuildCover(const FIntPoint& Key, int32& OutRecords, class UStaticMeshComponent*& OutContacts);
	class UStaticMeshComponent* BuildMounds(const FIntPoint& Key);
	void SyncMoundMaterial();
	ei::transitions::LandGrid MoundGrid;
	std::vector<uint8_t> MoundKinds;
	std::map<std::pair<int, int>, int32> SectorIndex;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> MoundMaterial;
	ei::cover::Shores Shores;
	ei::cover::Regions CoverRegions;  // caves and the Dead City (biome_cover_regions.gd)
	ei::cover::Sea CoverSeaWater;     // the sea's mean-water geometry (biome_cover_water.gd)

public:
	ei::cover::BankCounts CoverBanks;

private:
	// biome_cover_tiles.gd: the verified atlases' slot masks, loaded on first use.
	int FamilyAt(int Atlas, int Slot);
	std::map<int, std::vector<uint8_t>> Families;
	bool bFamilies = false;
	std::string BiomeName;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> CoverMaterial;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ContactMaterial;
	// One near chunk placed by a worker (GrassChunkJob); the game thread reads its result once the task completes.
	struct FGrassJob;
	TArray<TSharedPtr<FGrassJob, ESPMode::ThreadSafe>> Jobs;
	void LaunchJob(const FIntPoint& Key);
	UHierarchicalInstancedStaticMeshComponent* Install(const FGrassJob& Job, bool bNear, bool bTrace, bool bLip = false);
	void WaitJobs();
	// The ground atlases, all loaded in Setup: the jobs read them, nothing adds to them while any runs.
	TSharedPtr<const std::map<int, ei::Image>, ESPMode::ThreadSafe> SharedAtlases;
	// The focus's motion (EI m/s), for building ahead of it.
	FVector2D FocusVelocity = FVector2D::ZeroVector, LastFocus = FVector2D::ZeroVector;
	double LastFocusTime = -1.0;
	// The build plan, kept while the focus and its lead stay put: a still view plans nothing.
	std::vector<std::pair<int, int>> PlanOrder;
	FVector2D PlanFocus = FVector2D(-1.0e9, -1.0e9), PlanLead = FVector2D::ZeroVector;
	// gfx_vegetation_interaction: the units' grass pressure (ei::grass::Pressure)
	// every 0.05 s of game time, uploaded to the material's Pressure texture.
	void UpdatePressure(float FX, float FY);
	ei::grass::Pressure Pressure;
	double LastPressureTime = -1.0, PendingPressure = 0.0;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> PressureTexture;

public:
	int32 PressureUpdates() const { return Pressure.updates; }
	int32 PressureContacts() const { return Pressure.lastContacts; }
	int32 PressureCells() const { return int32(Pressure.cells()); }

private:
	std::array<float, 4> ColourAt(int Atlas, ei::Vec2 UV);

	TWeakObjectPtr<AEIMapActor> Map;
	std::shared_ptr<ei::grass::Field> Field;  // shared with the running jobs
	// gfx_soft_ground: the soft layer the land is raised by (null with -EINoSoftGround).
	std::unique_ptr<ei::surface::SoftLayer> Soft;
	float SoftLift(ei::Vec2 P, float Z) const { return Soft ? Soft->surface(P, Z).thickness : 0.0f; }
	void SyncCoverTrack();
	uint32 Seed = 0;
	std::map<int, ei::Image> Atlases;
	std::string Prefix;
	TMap<FIntPoint, FChunk> Live;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> NearMesh;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> FarMesh;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Material;

	void UpdateFar(const FVector& FocusUE, bool bNearBusy);
	bool bFarStarted = false;  // far_grass.gd tick: waits for the near field's first geometry, then runs every frame
	struct FFarTile
	{
		TObjectPtr<UHierarchicalInstancedStaticMeshComponent> Mesh;
		int32 Count = 0;
	};
	std::map<ei::fargrass::Key, FFarTile> Far;
	std::vector<ei::fargrass::Key> FarPlan;
	FVector2D FarPlanFocus = FVector2D(-1.0e9, -1.0e9);
	double FarPlanTime = -1.0;
	bool bFar = false;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> PatchMesh;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> FarMaterial;
};
