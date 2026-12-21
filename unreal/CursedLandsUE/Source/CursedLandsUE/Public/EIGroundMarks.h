#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats.h"
#include "EIFormats_surface.h"
#include "RHI.h"
#include "Math/RandomStream.h"
#include "EIGroundMarks.generated.h"

namespace EIUnitView { struct Presentation; }
class AEIMapActor;
class AEIUnit;
class UEIFigureComponent;
class UDecalComponent;
class UMaterialInstanceDynamic;
class UTexture2D;

// The original's ground marks (game/src/game/fx/ground_marks.gd GroundMarks):
// the blood marks, a hit's splatter (types 1-4) and the pool under a body once
// its death clip ends, and the footprints a walking unit leaves where its
// clip crosses an ADB step frame: the stepping foot's sole, bloody for a few
// steps after a pool. Each mark is an ei::marks::Mark on the 55 ms tick
// (growing, turning, fading by its prints.db row), drawn as an engine deferred
// decal in M_EIDecal: the bloodprints.mmp / footprints.mmp cell, turned,
// projected straight down onto the terrain (the only receiver, as the remake's
// decal layer). The remake's caps keep the newest 96 blood marks and 256 prints.
UCLASS()
class CURSEDLANDSUE_API AEIGroundMarks : public AActor
{
	GENERATED_BODY()

public:
	AEIGroundMarks();

	void Setup(AEIMapActor* InMap, bool bInReplicaPools = false);
	static AEIGroundMarks* Find(const UObject* WorldContext);
	static AEIGroundMarks* FindAt(const UObject* WorldContext,float X,float Y);

	// hit: a splatter at the struck part (0 head .. 5 legs), cell rand(2).
	void Hit(AEIUnit* Unit, int32 Part, float LostFraction);
	void HitPart(const UEIFigureComponent* Figure, int32 Type, int32 Part, float LostFraction, float CapsuleRadiusM);
	// pool: a pool of the body part's size growing to 3 x, cell 2 + rand(2).
	void Pool(AEIUnit* Unit);
	// add_scorch: a FireBlast / LightningBlast / FireWall scorch of half-extents
	// (a, b) at EI (x, y), the fire_prints row of the ground under it.
	void AddScorch(float X, float Y, float A, float B, float Angle, float Strength);
	// The death pools for a save (aged recipes) and back from one (restore_pool);
	// returns the pools restored (invalid records are skipped).
	void SavePools(TArray<struct FEISavedPool>& Out) const;
	int32 RestorePools(const TArray<struct FEISavedPool>& In);
	int64 PoolLedgerRevision() const { return PoolRevision; }
	void CapturePoolLedger(TArray<ei::marks::PoolLedgerRow>& Out) const;
	bool ApplyPoolLedger(TConstArrayView<ei::marks::PoolLedgerRow> Rows);

	virtual void Tick(float DeltaSeconds) override;

	static constexpr float TickSeconds = 0.055f;
	static constexpr int32 MaxBlood = int32(ei::marks::MaxPoolLedger);
	static constexpr int32 MaxFoot = 256;
	int32 Splatters = 0, Pools = 0, Expired = 0, Scorches = 0, StepShakes = 0;
	// A clip-flags record (action 2) played from Prev to Cur: the step shake at its hit frame, never on a village
	// map (ground_marks.gd _step_frames: the original skips it in world mode 3, the village screen; AUD-1f75a79).
	void ClipFlagsShake(const EIUnitView::Presentation& Unit, int32 HitFrame, float Prev, float Cur);
	// Steps crossed, prints planted (bloody ones), feet that missed the ground.
	int32 Steps = 0, Footprints = 0, BloodyFootprints = 0, Airborne = 0;
	// GitHub #240: clip switches the scan saw, those whose clip started past frame 0 (a gait change keeps the
	// phase), steps laid on the scan right after a switch, and those at a frame before the clip started (never played).
	int32 ClipSwitches = 0, PhaseKeptSwitches = 0, SwitchSteps = 0, UnplayedSteps = 0;
	int32 DecalPlacements = 0;  // decals moved or resized and their render state dirtied (AUD-4453371)
	// AUD-bd5c8f9: the world's shown units sorted by Arena board once per frame (Frame), for every board's marks; each
	// board then visits only its own. Before, each of up to nine boards' marks walked every unit of the shared world.
	static void ForEachOnBoard(UWorld& World, uint64 Frame, const class AEIMapActor* Board,
		TFunctionRef<const class AEIMapActor*(const EIUnitView::Presentation&)> BoardOf,
		TFunctionRef<void(const EIUnitView::Presentation&)> Visit);
	static int32 BoardSortReads;  // units read to sort them by board (tests)
	int32 Unseen = 0;  // pose frames of units off screen (no prints)
	// gfx_contact_shadows (contact_shadows.gd): the blobs under the units.
	int32 ContactShadows = 0;
    void RefreshGraphics();
    int32 ContactShadowCount(bool VisibleOnly) const;
    int32 VisibleSurfaceMarkCount() const;
	int32 Live() const { return Blood.Num() + ReplicaPools.Num(); }
	int32 LiveFootprints() const { return Foot.Num(); }
	// Every shown mark goes: blood, pools, prints and scorches. An Arena board calls it when its round's actors retire,
	// as Godot replaces the combat world that owns the decals (arena_pve_match.gd, ground_marks.gd; AUD-2ff252d).
	void ClearMarks();
	// Smoke: steps per template / clip, and the newest print (EI metres).
	TMap<FString, int32> StepClips;
	FVector LastFootprint = FVector::ZeroVector;
	// Smoke: the sum of (print's toe . unit's facing) over the prints laid, and how many.
	float FootTopDot = 0.0f;
	// The prints' half-lengths (m), smallest and largest (GitHub #166).
	float FootLengthMin = 1e9f, FootLengthMax = 0.0f;
	TMap<FString, TSet<int32>> FootLog;  // per foot part: the prints' half-lengths in mm
	int32 FootTopSamples = 0;
	TMap<FString, FVector2f> FootTopByWalker;  // CL-670: per walker's foot, the sum of that dot and its prints
	// GitHub #242: the same, read from the placed decal's transform: its cell top (V = 0, at the decal's local -Y in
	// DeferredDecal.usf) and its cell right (U = 1, local +Z) against the walker's facing and its right, in Unreal.
	float FootToeRenderDot = 0.0f, FootRightRenderDot = 0.0f;

	// gfx_soft_ground (soft_ground_deform.gd; ei::surface): steps on loose or
	// packed snow stamp the remake's depression and bank into a track texture
	// (16 texels per metre, the remake's 512 per 32 m sector) over a 64 m
	// window that follows the hero; M_EITerrain darkens and relieves it.
	static constexpr int32 TrackTexels = 1024;
	static constexpr int32 TrackPerMetre = 16;
	int32 SnowStamps = 0, SnowCells = 0, SnowTrails = 0;
	bool HasSnowTrack() const { return TrackTexture != nullptr; }  // the trails texture (gfx_soft_ground, GitHub #167)

private:
	friend class AEIArenaGameMode;  // its reset probe splashes blood on both boards (AUD-2ff252d)
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEIGroundMarksTerrainCoordinatesTest;
	friend class FEIDecalPlacementTest;  // CursedLands.Campaign.GroundMarks.StillMarksNotReplaced (AUD-4453371)
	friend class FEIFloorMarkTest;  // CursedLands.Campaign.GroundMarks.MarksOnRaisedFloors (CL-529)
	friend class FEIBloodPoolOptionOffTest;  // CursedLands.Campaign.GroundMarks.PoolKeptWhileBloodOff (AUD-a7b5c32)
	friend class FEIGroundMarksOwnRandomTest;
	friend class FEIGroundMarksWalkerSweepTest;
	friend class FEISoftTrackWindowTest;  // AUD-d3073e4
	friend class FEISnowTrackPanTest;  // AUD-5a24868
	friend class FEIGroundMarksSharedPresentationTest;
	friend class FEIHiddenFootprintTest;  // PAR-719e62a
	friend class FEIOneFootprintEyesTest;  // CL-660
#endif
	// Port audit AUD-f699228: the marks' own draws (jitter, atlas picks, turns, a print's next foot). FMath::Rand32
	// advances the CRT state that campaign hit parts and damage use, so the blood option or the feet in view changed
	// later combat rolls; Godot's ground_marks.gd keeps its own generator too.
	uint32 MarkRandom();
	FRandomStream MarkStream;
	bool bMarkStreamSeeded = false;
	int32 SnowGroundAt(float X, float Y) const;
	int32 MarkGroundAt(float X, float Y) const;
	void StampSnow(const ei::marks::Sole& Sole, int32 Walking);
	// add_travel / paint_trail: the band swept between a walker's soles.
	void StampTrail(const ei::surface::TrailSegment& Seg, float Compression);
	bool SnowAllowed(float X, float Y, float Height) const;
	TMap<int32, ei::surface::Walker> Walkers;
	void RecentreTrack(const FVector& Hero);
	void UploadTrack(int32 X0, int32 Y0, int32 X1, int32 Y1);
	// AUD-5a24868: the window's texels are kept in world sectors too (soft_ground_field.gd: 32 m, 512 texels,
	// at most 8 layers; soft_ground_deform.gd _make_room retires the least recently stepped one), so a pan
	// away and back finds its tracks again; the window was only shifted, and dropped what left it.
	static constexpr int32 TrackSectorTexels = 512;
	static constexpr int32 MaxTrackSectors = 8;
	struct FTrackSector
	{
		TArray<FFloat16Color> Texels;
		float Last = 0.0f;
	};
	TMap<FIntPoint, FTrackSector> TrackSectors;
	void StoreTrack(int32 X0, int32 Y0, int32 X1, int32 Y1);
	bool bTrackWindowMarked = false;  // the window holds texels from a sector (a blank one needs no upload)
	int32 TrackSectorsRetired = 0, TrackFullUploads = 0;
	TArray<FFloat16Color> Track;
	FIntPoint TrackOrigin = FIntPoint(MIN_int32, MIN_int32);  // EI metres of texel 0
	float TrackClock = 0.0f;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> TrackTexture;
	struct FMark
	{
		ei::marks::Mark Mark;
		UDecalComponent* Decal = nullptr;
		UMaterialInstanceDynamic* Material = nullptr;
		float Shown = -1.0f;
		bool bPool = false;
		int64 PoolId = 0;
		ei::marks::PoolRecord Recipe;  // a death pool's, at age 0
		// PAR-719e62a: a print of a walker the party did not see, kept hidden until a party unit comes within
		// RevealScale x its vision range.
		bool bHiddenPrint = false;
		float RevealScale = 1.0f;
		// AUD-4453371: where the decal was last put (x, y, ground, angle, a, b); unchanged, it is not placed again.
		float Placed[6] = {NAN, NAN, NAN, NAN, NAN, NAN};
	};
	// A unit's step state (StepState): the clip and frame last seen, its feet's blood.
	struct FStep
	{
		FString Clip;
		float Frame = 0.0f;
		bool bDirectStride = false;
		bool bJustSwitched = false;
		ei::marks::Feet Feet;
        TWeakObjectPtr<UDecalComponent> ContactBlob;
		// ground_marks.gd StepState: the terminal foot parts and each one's last planted contact.
		FString FootTemplate;
		TMap<FString, ei::Vec2> LastPlant;  // last print centre per foot, independent of snow deformation
		TArray<FString> FootParts;
		TArray<FVector2f> FootAt;
		TArray<bool> FootGrounded;
		uint32 UnitId = 0;  // the walker keys' unit (AUD-8785dda: the sweep finds the unit gone)
	};
	// Only pool ownership differs; feet and terrain presentation run on every peer.
	bool bReplicaPools = false;
	bool AddBlood(float X, float Y, float R0, float R1, int32 Code, bool bSplash);
	bool AddPool(const ei::marks::PoolRecord& Recipe);
	bool MakePool(FMark& Mark, const ei::marks::PoolRecord& Recipe);
	static ei::marks::PoolRecord AgedPool(const FMark& Mark);
	// The options apply to the shown marks (ground_marks.gd _apply_options): Show blood to every blood mark and pool,
	// footprints to the prints. Every seat, each frame.
	void RefreshMarkVisibility();
	void KeepBlood(FMark& Mark);
	bool MakeDecal(FMark& M, UTexture2D* Texture, const FLinearColor& Cell);
	void Place(FMark& M);
	void ScanSteps();
	void Step(const EIUnitView::Presentation& Unit, int32 Index, FStep& S);
	bool PlantStep(const EIUnitView::Presentation& Unit, const FString& Part, bool bLeft, FStep& S);
	bool SoleContact(const EIUnitView::Presentation& Unit, const FString& Part, ei::marks::Sole& OutSole, bool& bGrounded);
	void DeformFeet(const EIUnitView::Presentation& Unit, FStep& S);
	void ClearDeformContacts(AActor* Unit, FStep& S);
	// Drops the step states of units that are gone, with their snow walker entries (port audit AUD-8785dda).
	void SweepStepStates();
	// The print; returns the pool's blood the feet took, -1 when none.
	int32 AddFootprint(const ei::marks::Sole& Sole, int32 Code, int32 Bloody, bool bMakeHidden = false, float RevealScale = 1.0f);
	// PAR-719e62a: the seat's eyes (EI metres x, y, and the vision range): the living party bodies by the fog's sight,
	// on every seat (CL-660: a guest's replicas carry the host's sight reach on their record).
	struct FEye { float X = 0.0f, Y = 0.0f, Range = 0.0f; };
	void SeatEyes(TArray<FEye>& Out) const;
	// Shows the hidden prints within an eye's reach (MarkFootprintsInSight).
	void RevealPrints(const TArray<FEye>& Eyes);
	bool bPlantHidden = false;  // the step being planted is an unseen walker's
	float PlantScale = 1.0f;
	int32 HiddenPrintsMade = 0, HiddenPrintsRevealed = 0;  // tests
	UTexture2D* FootTexture(int32 Bloody);
    UDecalComponent* AddContactShadow(const EIUnitView::Presentation& Unit);

	TWeakObjectPtr<AEIMapActor> Map;
	TArray<FMark> Blood, Foot, Fire;
	// Guest splatters have their own FIFO. The host alone evicts mirrored pools.
	TArray<FMark> ReplicaPools;
	int64 LastPoolId = 0, PoolRevision = 0;
	TMap<TWeakObjectPtr<AActor>, FStep> StepStates;
	std::vector<ei::marks::PrintRow> BloodRows, FootRows, FireRows;
	UPROPERTY() TObjectPtr<UTexture2D> FireTexture;
	void StepShake(const EIUnitView::Presentation& Unit);
	float Accumulator = 0.0f;
	int32 SweepTicks = 0;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> BloodTexture;
	// footprints, footprints1..4 (bloody): loaded on the first print of each.
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UTexture2D>> FootTextures;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> BlobTexture;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BlobMaterial;
};
