#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIArenaFxOwner.h"
#include "EIParticles.generated.h"

namespace ei::effectdata { struct ParticleSource; class CosmeticLua; }
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UTexture2D;
// An effect as its spawn decided it (CL-327): every spawn call fills one and AEIParticles::SpawnRecipe builds the
// effect from it, so an online autochess guest that is sent the host's recipe (EIArenaOnlineMode.cpp) makes the
// same effect through the same function. K118 / K11C start as the emitter's own defaults (ei::fx::Emitter).
struct FEIFxRecipe
{
	int32 Type = 0;
	float Size = 0.0f;
	ei::Vec3 At, Ofs, Wp, V130;
	float K118 = 1.0f, K11C = 1.0f;
	int32 Bone = 0, Life = 0;  // Life: ticks to its stop, 0 none
	bool bPersistent = false, bRooted = false;
	// GH-268 a spell's own effect (fogged where the party does not see); sized from the followed owner's body
	// (SpawnFollow bFitOwner); the shakes of its creation dropped (SpawnOnOwn).
	bool bSpell = false, bFitOwner = false, bClearShakes = false;
	int32 Prewarm = 0;  // ParticleFx.spawn's "prewarm": updates run at once
};

// The original particle effects (game/src/game/fx/particle_system.gd
// ParticleFx): ei::fx emitters on the 55 ms logic tick, drawn every frame
// between the previous and the current tick. Each texture / blend pair is one
// instanced quad component in M_EIParticle(Add): per-instance custom data
// carries the atlas cell and the colour, the CPU turns each quad to face the
// camera and sorts the alpha-blended ones back to front. The material fades
// quads where they meet opaque geometry (DepthFade), the remake's soft
// particles.
UCLASS()
class CURSEDLANDSUE_API AEIParticles : public AActor
{
	GENERATED_BODY()

public:
	AEIParticles();

	// ParticleFx.spawn: an effect of `Type` at an EI position (metres), scaled
	// to `Size`. False for a type not ported.
	bool Spawn(int32 Type, const ei::Vec3& AtEI, float Size);
	// The same, returning the effect's id (0 for a type not ported): a map torch's fire, which its object moves and
	// stops (AEIMapActor::BindTorchFire).
	int32 SpawnAt(int32 Type, const ei::Vec3& AtEI, float Size);
	// The same on a unit: at its bone's point (or its feet for INDEX_NONE) + OfsEI
	// while the emitter holds it. K118 / K11C are the spawn's options.
	// LifeTicks > 0 stops its emission after that many ticks (a spell's end). AgeSeconds plays a late-heard effect
	// forward to now (a guest's hit feedback, CL-326); false when it is already over.
	bool SpawnOn(int32 Type, class AActor* Carrier, int32 Bone, const ei::Vec3& OfsEI, float Size, float K118, float K11C, int32 LifeTicks = 0,
		float AgeSeconds = 0.0f);
	// ParticleFx.spawn attached to a scene node (the quest bird's swarm): the
	// emitter holds the component's location until Release. Returns the
	// effect's id, 0 for a type not ported.
	// bFitOwner: the emitter is sized from the component owner's bounds as a unit carrier is (CarrierGeometry), so a
	// guest replica's heal matches the host unit's (CL-57/CL-138).
	int32 SpawnFollow(int32 Type, class USceneComponent* Follow, float Size, int32 LifeTicks = 0, bool bFitOwner = false);
	// Effect.stop + attach(null): the emission ends and the carrier is let go
	// (the 0x203c midges die, the trail fades).
	void Release(int32 Id);
	// The live particles of an effect by id (0 once it is gone).
	int32 EffectParticles(int32 Id) const;
	int32 AttachedVisibleParticles(int32 Type, const USceneComponent* Component) const;
	// ParticleFx.script_cmd's sources: CreateParticleSource spawns an effect
	// that never expires (its id, 0 for a type not ported); Set...Size scales
	// it by size / k128; Move... steps it (target - pos) / n over n = max(1,
	// ticks) logic ticks; Delete... stops its emission (the effect ends with
	// its last particle); Attach... carries it on a unit's point (ofs 0).
	// bSpell: a spell's flight, fogged as SpawnSpell's effects are (GH-268).
	const ei::effectdata::ParticleSource* DataByName(const std::string& Name) const;
	ei::effectdata::ParticleSource* DataEffect(int32 Id);
	static int32 ScriptType(const std::string& Name);
	void CastParticle(const FString& Name, int32 Handle, const FVector& Origin, const FVector& Params,
		const FVector& Velocity, AActor* Carrier, int32 Part);
	float FlightDistance = 0;
	void DropCastParticle(int32 Handle);
	void ControlCastParticle(int32 Handle, int32 Part, const FString& Key, const FVector& Value);
	int32 OwnedParticles(bool bIncludeLooks = false) const;
	int32 AttachedCasts = 0;
	TMap<FString,int32> PeakCastParticles;
	// Data effects use the same material groups and visibility pass as stock emitters.
	TMap<FString,int32> DataQuads;
	int32 HookCalls = 0, HookErrors = 0;
	int32 SpawnScript(int32 Type, const ei::Vec3& AtEI, float Size, bool bSpell = false);
	// GH-268: a spell's flight made with SpawnScript follows the fog as SpawnSpell's effects do.
	void MarkSpell(int32 Id);
	bool HasEffect(int32 Id) const;
	bool ResizeEffect(int32 Id, float Size);
	bool MoveEffect(int32 Id, const ei::Vec3& ToEI, int32 MoveTicks, const ei::Vec3* Resume = nullptr, bool bExact = false);
	// A script source's point and the ticks its MoveParticleSource has left (a save's copy, AUD-6b7d526); false for
	// none, or one that follows or is carried (its move is a carrier offset).
	bool EffectMotion(int32 Id, ei::Vec3& AtEI, int32& MoveTicks, bool bAllowOffset = false) const;
	void StopEffect(int32 Id);
	bool AttachEffect(int32 Id, class AEIUnit* Unit);
	// CL-327: the one construction of an effect from its recipe, used by every spawn above and by an online autochess
	// guest for the host's effect: on a carrier (a unit or a replica), following a component, or at its point.
	// AgeSeconds plays a late-heard effect forward to now. Its id, 0 if none.
	int32 SpawnRecipe(const FEIFxRecipe& Recipe, class AActor* Carrier, USceneComponent* Follow, float AgeSeconds = 0.0f);
	// The recipe of the effect added last (what an online host sends; tests).
	FEIFxRecipe LastRecipe;
	// Logic ticks a script move stepped an effect (smoke).
	int32 ScriptMoveSteps = 0;
	// Effects stopped because the unit carrying them died (smoke).
	int32 CarrierDeathStops = 0;
	// ParticleFx.spawn of a FireWall (0x2010): at an EI ground point, the wall's
	// half vector HalfEI (v130), k118 the spell's strength, LifeTicks its duration.
	// ArenaWinterTerrain.set_deployment_guide: the bounded fire along the deployment edge; the effect's id.
	// The usual quads cannot show it: lying on the snow they fade out in the soft-particle range, and without
	// that fade their additive blend adds next to nothing to bright snow (measured, see the record).
	int32 SpawnDeployGuide(const ei::Vec3& AtEI, float Size, const ei::Vec3& HalfEI);
	// ParticleFx.setup_zone: the stars on an exit's #remove rectangle (half sizes in metres), prewarmed; exit_colours
	// follows the exit's world variable: white stars (gold in the atlas) while it is open, red while it is closed.
	// GH-314: an exit's star state for the local seat (AEICampaignViewController::FieldExitShown).
	float ExitShown(int32 Exit) const;
	int32 SpawnZoneExit(const ei::Vec3& AtEI, float HalfX, float HalfY, int32 ExitIndex);
	int32 DeployGuideParticles(int32 Id) const;
	// AgeTicks: a loaded wall's ticks already run (GitHub #327; SpawnAged).
	bool SpawnWall(const ei::Vec3& AtEI, float Size, float K118, const ei::Vec3& HalfEI, int32 LifeTicks, int32 AgeTicks = 0);
	// ParticleFx.spawn with a spell's options (particle_system.gd spell_cast):
	// K118 its strength (0 keeps the type's), LifeTicks > 0 its "secs" or a
	// one-shot's life. AgeTicks: a loaded spell's ticks already run (GitHub #327; SpawnAged).
	bool SpawnSpell(int32 Type, const ei::Vec3& AtEI, float Size, float K118, int32 LifeTicks, int32 AgeTicks = 0);
	// A fireball's impact blast (0x2002). game.exe 0x681b70 spawns it through 0x67f220 with k118 = 1.0, so it scorches
	// the ground at strength 0.6 with the type's own k11c half size (PAR-fd9274d: k118 0 drew no scorch).
	bool SpawnFireBlast(const ei::Vec3& AtEI, float Size);
	// GitHub #327: a loaded effect at its saved age: its AgeTicks replayed now on the zone's ground, born that many
	// ticks ago, and drawn at once while paused. A load showed a fresh, empty emitter that played its opening again
	// (the original keeps an effect's playback position over a load). Its id, 0 if none or already over.
	int32 SpawnAged(const FEIFxRecipe& R, int32 AgeTicks);
	// GitHub #327: a lasting map effect (a TORCH's fire, a PARTICL record), made with LastingPrewarmTicks updates so it
	// burns from its first frame; ShowIfPaused then draws the made ones in a paused load. Before, a paused load showed
	// the map's fires put out until the game ran. Its id, 0 for a type not ported.
	int32 SpawnLasting(int32 Type, const ei::Vec3& AtEI, float Size);
	static constexpr int32 LastingPrewarmTicks = 30;  // the original remakes a loaded effect with 30 prewarm updates
	// While the world is paused no tick draws: effects made now show at once.
	void ShowIfPaused();
	// The same, AgeTicks already run (particle_system.gd spawn's "age": a replayed spell's emitter at its saved age;
	// LifeTicks is what is left of its life). Its id, 0 if none.
	int32 SpawnSpellAged(int32 Type, const ei::Vec3& AtEI, float Size, float K118, int32 LifeTicks, int32 AgeTicks);
	// An effect's ticks since it was made and its emission ticks left (0: none set or over); false when it is gone.
	bool EffectAge(int32 Id, int32& OutAge, int32& OutLeft) const;
	// Counts the effect as AgeTicks old (its Born), so a later save reads the age a replay started it at.
	bool SetEffectAge(int32 Id, int32 AgeTicks);
	// OrderMarks._show: the move path dots 0x2039 along the ghost's per-tick
	// points (EI metres; k118 the colour, ei::marks::pathK118) or a target mark
	// 0x203a / 0x203b at AtEI (Path empty). Returns the effect's id, 0 if none.
	int32 SpawnOrderMark(int32 Type, const ei::Vec3& AtEI, float K118, const std::vector<ei::Vec3>& Path);
	bool bShownSoft = true, bShownLit = true;  // gfx_soft_particles, gfx_lit_particles as last drawn
	int32 OrderMarks = 0, PrimedMarks = 0;  // order marks spawned, of them primed while paused (smoke)
	int32 ThroughMarks = 0;  // of them with option path_through (drawn through objects)
	// The live order marks' particles of one type within Radius m of (X, Y): their count and lowest and highest
	// height (EI metres) and the most transparent alpha (smoke, GitHub #129).
	int32 OrderMarkHeights(int32 Type, float X, float Y, float Radius, float& Lo, float& Hi, int32& MinAlpha) const;
	// Each live order mark particle of one type (EI metres; smoke, CL-226).
	void ForEachOrderMarkParticle(int32 Type, TFunctionRef<void(const ei::Vec3&)> Visit) const;
	// The newest live order mark of one type: its place (emitter wp, EI metres); false if none (smoke).
	bool LastOrderMarkAt(int32 Type, ei::Vec3& At) const;
	// An effect removed at once with its particles (a paused order's marks); false if gone.
	bool RemoveEffect(int32 Id);
	// The id of the effect spawned last (0 when none): what a SpawnOn... call just made.
	int32 LastEffectId() const { return Effects.Num() ? Effects.Last().Id : 0; }
	// An effect's place (e.ofs = pos: a spell missile's or fireball's flight).
	bool PlaceEffect(int32 Id, const ei::Vec3& AtEI);
	// The carrier point a type takes by default (FxTypes.create's e.bone).
	static int32 DefaultBone(int32 Type);
	// ParticleFx.spawn on a unit with no options: the type's own carrier
	// point, k118 and k11c (scaled to Size); LifeTicks > 0 its "secs".
	// Prewarm: updates run at once (ParticleFx.spawn's "prewarm").
	bool SpawnOnOwn(int32 Type, class AActor* Carrier, float Size, int32 LifeTicks, int32 Prewarm = 0);
	// Prewarm updates run (smoke).
	int32 PrewarmUpdates = 0;
	// The wisp stars (0x204d, ParticleFx._creature_fx): every living unit of the
	// willowisp figure (template "unmowi") carries one, scale 0.05 at its
	// figure centre; AddWisp gives one to any unit (smoke tests).
	bool AddWisp(class AEIUnit* Unit);
	int32 NumWisps() const { return Wisps.Num(); }
	int32 NumZoneExits() const { return ZoneExits.Num(); }  // the exits with stars (SpawnZoneExit)
	int32 LiveOrderMarks() const;  // the order marks (path dots, ring, cross) not yet faded
	int32 MarkTicks = 0;  // the order marks' own ticks (reports)
	// Feet cloud updates that had both of the carrier's feet (smoke).
	int32 FeetUpdates = 0;
	// The world's particle actor (play mode), if any.
	static AEIParticles* Find(const UObject* WorldContext);
	// The world wind (EI space, per-tick drift) given to every emitter.
	void SetWind(const ei::Vec3& Wind, float Strength);
	void ClearScriptWind();
	bool ScriptDrift(FLinearColor& Drift) const;
	// gfx_heat_haze: the bending quad over a fire (EI metres, the fire's size).
	class UStaticMeshComponent* AddHaze(const ei::Vec3& AtEI, float FireSize);
	// A haze's fire moved (AtEI) or went out (nullptr: the quad is gone, not only hidden for the frame).
	void PlaceHaze(class UStaticMeshComponent* Haze, const ei::Vec3* AtEI);
	int32 NumHazes() const { return Hazes.Num(); }
	// The campfires (0x2001): how many burn, the largest wind their smoke drifts by (Godot: none) and the last gain
	// one was drawn with (CL-123).
	int32 FireEffects(float* MaxWind = nullptr, ei::Vec3* First = nullptr) const;
	float LastFireGain = -1.0f;
    // ParticleFx.finish_emitters: stop ordinary emissions, retain existing particles,
    // and preserve bounded one-shot bursts / living wisps until the board tail ends.
    void FinishArenaOwner(const FEIArenaFxOwner& BirthOwner);
    // Removes only this immutable board birth generation, including cached draw/light state.
    void RetireArenaOwner(const FEIArenaFxOwner& BirthOwner);

	virtual void Tick(float DeltaSeconds) override;

	int32 NumEffects() const { return Effects.Num(); }
	// An effect's position (Unreal centimetres).
	FVector EffectLocation(int32 Index) const;

	static constexpr float TickSeconds = 0.055f;
	// Emitters farther than this from the camera are simulated but not drawn.
	static constexpr float DrawDistanceM = 120.0f;

	int32 Ticks = 0;
	int32 Spawned = 0;
	int32 LiveParticles = 0;  // after the last tick
	int32 DrawnParticles = 0;  // the last frame's instances
	int32 DrawnEffects = 0;
	// GH-268: effects the unit fog kept from the last draw.
	int32 FogHidden = 0;
	// gfx_firelight SpellLighting: the pooled magic lights shown this frame.
	int32 SpellLights = 0, PeakSpellLights = 0;

private:
	friend struct FEISpellOriginProbe;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEIArenaParticleFinishTest;
    friend class FEIFogSpellFxTest;
    friend class FEIOneFxRecipeTest;
    friend class FEIGuestCarrierGeometryTest;  // CursedLands.Coop.Replica.CarriedFxFitTheBody (CL-554)
    friend class FEIEffectAtlasKeptTest;  // CursedLands.Campaign.Particles.EffectAtlasOutlivesTheLevel (LDP-6b0cdf7)
    friend class FEIFireBurnTest;  // CursedLands.Campaign.Particles.FireBurnsGrass (PAR-fd9274d: the blast's scorch)
#endif
	struct FEffect
	{
        FEIArenaFxOwner ArenaOwner;
        // Godot CreateParticleSource overrides a one-shot's normal bounded lifetime.
        bool bPersistentScript = false;
		// GH-268: a spell's own effect (a blast, a wall, a flight): with no unit to follow it is drawn only where the
		// party sees (UEIUnitFogSubsystem::PointSeen).
		bool bSpell = false;
		// DeploymentFire: upright tongues on M_EIDeployFlame, no scorch.
		bool bRooted = false;
		std::shared_ptr<ei::effectdata::ParticleSource> DataSource;
		ei::fx::Emitter Emitter;
		ei::Vec3 At;
		int32 Group = 0;
		TWeakObjectPtr<class AActor> Carrier;  // a unit or a guest's replica
		TWeakObjectPtr<class USceneComponent> Follow;
		int32 CastHandle = 0;
		bool bCastOwned = false;
		TWeakObjectPtr<AActor> Aim;
		FVector AimPoint = FVector::ZeroVector;
		float FlightStep = 0;
		int32 Id = 0;  // stable across removals (the spell light key)
		int32 StopTick = 0, Born = 0;
		ei::Vec3 MoveStep;  // MoveParticleSource: per tick, MoveTicks more times
		int32 MoveTicks = 0;
	};
	std::shared_ptr<ei::effectdata::CosmeticLua> CosmeticVm;
	uint64 CosmeticRevision = 0;
	bool StartData(FEffect& F, int32 Type, float Size);
	bool TickData(FEffect& F, const ei::Vec3& Point);
	FEffect* EffectById(int32 Id);
	// ParticleFx.carrier_size / carrier_height from the unit's bounds and the
	// point of its bone; false without one.
	static bool CarrierGeometry(class AActor* Unit, int32 Bone, ei::fx::Emitter& E, FVector& OutPoint);
	// The body's size data for an emitter carried at Point: one rule for a unit and a guest's replica.
	static void BodyGeometry(const AActor& Body, const FVector& Point, ei::fx::Emitter& E);
	struct FGroup
	{
		FString Texture;
		bool bAdditive = false;
		bool bThrough = false;  // M_EIParticleThrough (option path_through)
		bool bRooted = false;
		UInstancedStaticMeshComponent* Mesh = nullptr;
	};
	int32 GroupFor(const ei::fx::Emitter& E, bool bRooted = false);
	// GH-268: hidden by the unit fog: its unit (carrier or followed body) fogged out, or a spell's free effect where
	// the party does not see. Drawing and the spell lights read it.
	bool FogHides(const FEffect& F) const;
	// Made: the recipe the effect was built from (SpawnRecipe), for what its spawn decided after Add.
	bool Add(FEffect&& F, int32 Type, float Size, const FEIFxRecipe* Made = nullptr);
	// A spawn's prewarm ticks with this world's ground (GitHub #320), drawn at once while paused unless bShow is
	// false (a caller that makes several shows them once).
	void Prewarm(FEffect& Made, int32 Steps, bool bShow = true);
	void Draw(float T);
	void UpdateSpellLights(float T, const FVector& Eye);

	TArray<FEffect> Effects;
	// ParticleFx.for_order_marks ("OrderFx": real_time, PROCESS_MODE_ALWAYS): the order marks are interface. They
	// run on the real clock, in a pause and at any game speed, where every other effect follows the world's.
	void TickOrderMarks();
	float MarkAccumulator = 0.0f;
	double MarkClock = 0.0;
	TArray<TPair<int32, int32>> ZoneExits;
	TArray<FGroup> Groups;
	float Accumulator = 0.0f;
	uint32 Seed = 0x55aa1234u;
	ei::Vec3 WorldWind;
	float WindStrength = 0.0f;
	bool bScriptWind = false;

	int32 NextId = 1;
	TMap<TWeakObjectPtr<class AEIUnit>, int32> Wisps;
	void ScanWisps();
	std::function<float(float, float)> Ground;
	// FxTypes.under_water for the order marks: the liquid's level (none: -INF).
	std::function<float(float, float)> Water;
	// Ground and Water on the world's map (made once).
	void BindGround();
	// One pooled point light per (carrier or effect, type) key.
	TMap<TPair<int32, int32>, class UPointLightComponent*> SpellSlots;
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UPointLightComponent>> SpellPool;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> Meshes;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> Textures;
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UStaticMeshComponent>> Hazes;
    TMap<TObjectKey<class UStaticMeshComponent>,FEIArenaFxOwner> HazeOwners;
};
