#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats_lightning.h"
#include "EILightning.generated.h"

class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
class UTexture2D;

// The original lightning bolts (game/fx/lightning.gd FxLightning, the original
// CEffectLightning; ei::lightning). Each bolt keeps its seven sub-bolts' noise
// keys, advanced every 55 ms world tick; every frame their polylines (the
// gfx.res lightning.dat noise tables) are rebuilt as camera-facing additive
// ribbons at the original's fixed pixel width in M_EILightning, the lightning
// (or demonlightning) strip texture, 1.35 x for the bloom. The end glows of
// spell bolts (param >= 0) are not drawn yet.
UCLASS()
class CURSEDLANDSUE_API AEILightning : public AActor
{
	GENERATED_BODY()

public:
	AEILightning();

	// The world's bolt actor, spawned on first use.
	static AEILightning* Get(UWorld* World);
	// CreateLightning: a bolt from A to B (EI space) with the original param
	// (-7 the weather's); Secs < 0 lasts until Remove. Returns its id. bSpell: a spell's bolt, fogged.
	int32 Add(const ei::Vec3& A, const ei::Vec3& B, double Param, float Secs = -1.0f, bool bDemon = false, bool bSpell = false);
	void Remove(int32 Id);
	// The same world handle resolves to a seat-local lightning id.
	void SetCastBolt(int32 Handle, int32 Id);
	int32 OwnedBoltCount() const { return CastBolts.Num(); }
	// AUD-784610d: lightning.gd update_tick: a spell bolt's ends follow their units each tick, the caster's cast point
	// and the target's bone 0 (one rule for a unit and a guest's replica, EIUnitView). A gone actor leaves its end.
	void Follow(int32 Id, const AActor* From, const AActor* To);
	bool Has(int32 Id) const { return Bolts.Contains(Id); }
	const ei::lightning::Lightning* Find(int32 Id) const { return Bolts.Find(Id); }
	void TickBolts();  // one 0.055 s step
	// CL-220: a spell's bolt is not drawn while its midpoint (the original CEffectLightning object's position,
	// 0x67a670) is beyond every party eye, as a spell's particles are not (AEIParticles::FogHides). Weather and
	// script bolts always show.
	bool FogHides(int32 Id) const;
	int32 FogHidden = 0;  // bolt frames left out in the fog

	virtual void Tick(float DeltaSeconds) override;

	static constexpr float TickSeconds = 0.055f;
	bool bTables = false;
	// The noise tables as loaded from gfx.res lightning.dat (a mod's overlay included; GH-308).
	const ei::lightning::NoiseTables& LoadedTables() const { return Tables; }
	int32 Created = 0, FramesDrawn = 0, MaxRibbons = 0, MaxGlows = 0;
	// AUD-d65f1e4: the mesh is cleared once when the last bolt goes, not every idle frame (a clear of the procedural
	// mesh updates its bounds and render state even when it is already empty).
	int32 MeshClears = 0;
	bool bMeshEmpty = true;

	// AUD-c43a73a (lightning.gd ribbon, the original 00502ac0): a ribbon's two edges per point, in Unreal space. The
	// centreline is projected first, offset across its screen tangent by width x 15 x RHW pixels
	// (ei::lightning::projectedStrip) and lifted back at each point's own view depth, so the strip keeps its pixel
	// width across the frame (an offset along a world-space side widened it off-axis, 41% at 45 degrees). Edge 2i
	// is on the -cross(next - prev, eye - point) side. A ribbon with a point at or behind the eye keeps that
	// world-space side (near-plane clipping is a separate difference). TanX, TanY: the view's half-angle tangents, or
	// for an orthographic view (bOrtho, the Arena's camera) its half extents in cm, which project and lift without the
	// depth (CL-550: taken as tangents they made the strip a white sheet ~100 m wide). The pixel width still follows
	// the view depth, as lightning.gd's camera project/unproject does for an orthographic camera.
	static void RibbonEdges(const FVector& Eye, const FRotator& Rotation, double TanX, double TanY, const FVector2D& Viewport,
		const TArray<FVector>& Points, double Width, TArray<FVector>& OutEdges, bool bOrtho = false);

private:
	void Draw(float Frac);

	ei::lightning::NoiseTables Tables{};
	TMap<int32, ei::lightning::Lightning> Bolts;
	TSet<int32> SpellBolts;
	TMap<int32, int32> CastBolts;
	struct FFollow { TWeakObjectPtr<const AActor> From, To; };
	TMap<int32, FFollow> Follows;
	int32 NextId = 1;
	int32 WorldTick = 0;
	float Accumulator = 0.0f;
	FRandomStream Stream;  // the visual stream (the remake's ParticleFx._rng seed)

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Mesh;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;  // lightning, demonlightning, smtglight, demonlight
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> Textures;
};
