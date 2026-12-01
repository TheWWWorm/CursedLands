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
	int32 Created = 0, FramesDrawn = 0, MaxRibbons = 0, MaxGlows = 0;

private:
	void Draw(float Frac);

	ei::lightning::NoiseTables Tables{};
	TMap<int32, ei::lightning::Lightning> Bolts;
	TSet<int32> SpellBolts;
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
