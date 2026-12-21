#pragma once

#include "CoreMinimal.h"
#include "EIFormats.h"
#include "EIFormats_spells.h"
#include "Subsystems/WorldSubsystem.h"
#include "EISpells.generated.h"

struct FEISavedSpell;
struct FEIScriptCast;

class AEIUnit;

// Spells in play (game/spells.gd Spells.cast_after, apply, _hit,
// _missile_tick, _spell_damage): a cast's effect waits the ticks its cast
// order planned (AEIUnitAI::OrderCast), then heals its target or strikes it,
// at once (lightning, curse_magic) or by a missile flying 0.6667 m a 55 ms
// logic tick (arrow, acid_ray, rick_magic); an area spell strikes every unit
// within its radius of the point that is not a flier and passes its filter
// (the caster too): inv_lit at once, the fireball on landing
// (ei::spells::fireballTicks), the acid column on its 15th tick. The lasting
// ground spells (ei::spells::lastingTick) strike their area every fourth tick
// from the tick after the cast: the fire and lightning walls only within
// 0.5 m of their line across the cast direction, the acid fog and the
// campfire the whole radius; walls and fog end after their duration (their
// later strikes name no attacker), the campfire never. Damage reaches the unit through
// AEIUnit::TakeDamage as an FEISpellDamageEvent: the effect (x 4 / duration
// when longer than a tick) less the natural armour of its type x the
// difficulty's absorption, then for a hero each part's share less its worn
// layers. Each applied spell shows its cast visuals (EISpellFx.cpp,
// particle_system.gd spell_cast) and plays its sounds (EISpellSounds.cpp,
// spell_sounds.gd SpellSounds.spell). Buff spells are not ported yet (Unported).
namespace ei::progression { struct VisionParams; }
UCLASS()
class CURSEDLANDSUE_API UEISpellSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UEISpellSubsystem* Get(const UObject* WorldContext);

	// Spells.cast_after: the effect Seconds from now, by a living caster; a
	// unit spell also needs its living target then.
	// Cost / Item / Slot: what the cast still owes, paid at its release (PAR-5f4ba87: game.exe 0x54ee10 pays a learned
	// spell's stamina, or a wand's charge, at the cast's fire, right before CastSpell). None for a cast already paid.
	void CastAfter(AEIUnit* Caster, const FString& Spell, AEIUnit* Target, const FVector& Point, float Seconds, bool bRequireTarget = false,
		float Cost = 0.0f, const FString& Item = FString(), int32 Slot = INDEX_NONE);
	// Spells.apply (cast_unit's direct path) for the ported spells.
	void Apply(AEIUnit* Caster, const FString& Spell, AEIUnit* Target, const FVector& Point, int64 MapTarget = 0);
	// Spells.cast_unit: one unfiltered target goes straight to Apply; a spell
	// with more targets (the t runes) or a filter (the f runes) picks them from
	// the units within its range that the caster knows (ei::spells::castPick),
	// those the trace allows (require_trace) and the filter passes.
	void CastUnit(AEIUnit* Caster, const FString& Spell, AEIUnit* Target, const FVector& Point);
	// The cast's noise (game.exe 54ee10, the cast's end): 26 ticks at twice the caster's hearing detectability, unless
	// the spell's prototype is of type 1. The same routine ends a cast from a wand or potion (an item of kind 5 or 8),
	// so the belt makes it too (GitHub #255). Both seats' casts run on the authority and come through here.
	void CastNoise(AEIUnit* Caster, const FString& Spell);
	int32 CastNoises = 0;
	// Spells.cast_from (magic traps, script CastSpellPoint / CastSpellUnit): a
	// cast by nobody from From (Unreal, its z the trace's source height). As
	// CastUnit, but the pool is the units within range of From, every pick is
	// known, the trace starts at From and the filter has no hostility test; the
	// missiles, fireballs and walls start from the ground under From, their
	// visuals 1 m above it.
	// bSourceHeight: From.Z is the authored source height (a trap's terrain plus its MOB offset, as 0x4b6760 forwards
	// it); otherwise the source stands on the terrain under From (a script's cast passes no height). AUD-cd5b691.
	void CastFrom(const FString& Spell, const FVector& From, AEIUnit* Target, const FVector& Point, bool bSourceHeight = false, int64 MapTarget = 0);
	// PAR-b7f5d71: the zone loader's campfires (ei::spells::mapCampfire), one lasting "campfire" at each ground flame of
	// the mob, with no caster. Quiet: the torch already draws its fire (0x2001, the campfire's own effect) and the
	// loader plays no cast sound. The authority calls it for the zone and for a mob a script adds.
	void LightMapCampfires(const class AEIMapActor& Map, const ei::Mob& Mob);
	int32 MapCampfires = 0;
	FVector LastCastFromSource = FVector::ZeroVector;  // tests: the source the last CastFrom used
	// Smoke: casterless casts, the spells they applied and the first units they went to.
	int32 CastsFrom = 0, CastsFromApplied = 0;
	TArray<FString> CastsFromTargets, CastsFromTraces;
	// Smoke: picked casts, the units they went to, and picks refused (unknown, traced or filtered).
	int32 MultiCasts = 0, MultiApplied = 0, MultiRefused = 0, VillageRefused = 0;
	// AUD-3be1eba: the recipients' ground samples a multi-target cast took (one per pool unit, again only for a unit
	// that moved) and its walks over the world for the party's notice (at most one a cast).
	int32 RecipientGroundSamples = 0, PartyNoticeWalks = 0;
	// Spells.cast_unit's auto_heal, while an "ic" item casts (AEIUnit::ConstantSpells):
	// a heal that leaves the target's whole health at its maximum plays no
	// start sound (AutoHealsSilent), and the effects started give no end warning.
	bool bAutoHeal = false;
	// AUD-044e0d8: constant-enchantment copies given back the countdown tick of their own frame (ApplyBuff).
	int32 EquipmentPhaseTicks = 0;
	int32 AutoHealsSilent = 0;
	// Smoke: the wear spell hits caused (a hero's worn layers, the caster's weapon).
	float SpellArmourWear = 0.0f, SpellWeaponWear = 0.0f;
	// Smoke: spell hits the optional armour formula raised (natural armour
	// and protection would have stopped more), and the damage it added there.
	int32 ArmorFloorHits = 0;
	float ArmorFloorAdded = 0.0f;
	// ... and body parts whose worn layers it kept from stopping the rest.
	int32 ArmorFloorParts = 0;
	TArray<FString> MultiTargets;
	// ParticleFx.cast_fx ("castfx" at the cast's start): the school's casting
	// particles on the caster for the cast's Seconds (at least 4 ticks).
	static constexpr int32 CastStartCue = 4;
	void CastStartFx(AEIUnit* Caster, const FString& Spell, float Seconds);
	// Spells.apply's magic effects: the effect on the target with its visuals and sounds.
	void ApplyBuff(const ei::spells::Spell& P, AEIUnit* Target, float VisualPower = -1.f);
	// The charm spell (EITaming.cpp): Spells.tame on the target, repeated for a
	// player's caster until it is a pet; "Can't charm" when the last try fails.
	bool Charm(AEIUnit* Caster, const ei::spells::Spell& P, AEIUnit* Target);
	bool Tame(AEIUnit* Tamer, AEIUnit* U, float Power);
	void CharmFields(class FJsonObject& J) const;
	// _cast_unit_one: a unit caster's stench, stun, weaken, feeblemind, slow or
	// shrink notifies its target's AI as an attack does (no damage, clip or sound).
	void Provoke(AEIUnit* Caster, const ei::spells::Spell& P, AEIUnit* Target);
	int32 Provoked = 0;
	// Field of vision (EISpellVisionFog.cpp, game/vision_fog.gd): what Target
	// sees, a translucent ground overlay for its caster's player, redrawn every
	// 0.3 s; a new cast replaces the old one.
	void StartVisionFog(AEIUnit* Caster, AEIUnit* Target, float Seconds);
	// The overlay of one player (PAR-1f034e1): 0 the host's, else the guest owner it is drawn for. A player's new
	// cast replaces only that player's overlay; StartVisionFog picks the caster's player.
	void StartVisionFogFor(int64 Seat, AEIUnit* Caster, AEIUnit* Target, float Seconds);
	int32 VisionFogsOpen() const { return VisionFogs.Num(); }
	bool VisionFogOpenFor(int64 Seat) const { return VisionFogs.Contains(Seat); }
	int32 VisionFogsStarted = 0, VisionFogsEnded = 0, VisionFogCells = 0, VisionFogPeakCells = 0;
	// -EIPlayProgress (EISpellProgressSmoke.cpp): the spell, item and progression rules driven in play.
	void ProgressFields(class FJsonObject& J) const;
	struct FEIProgressSmoke;
	// Teleport, fireworks and clairvoyance (EISpellTimed.cpp): their
	// per-tick counters after the cast; false for any other spell.
	bool StartTimed(AEIUnit* Caster, const ei::spells::Spell& P, const FVector& At);
	void TimedFields(class FJsonObject& J) const;
	void CastSoundFields(class FJsonObject& J) const;
	// The renderer advances the one visual trajectory on both seats.
	void MoveScriptMissile(int32 Handle, const FVector& Position);
	// save_lasting / restore_lasting (EISpellTimed.cpp): kind 5 records with
	// the counter last run; a load runs on from the next tick and replays the
	// visuals, lights and sounds for the ticks left.
	void SaveTimed(TArray<FEISavedSpell>& Out, TFunctionRef<int32(const AEIUnit*)> Ref) const;
	void RestoreTimed(const FEISavedSpell& S, AEIUnit* Caster);
	// A running spell's replay without its state (RestoreRunning's and RestoreTimed's visuals, light and sounds), on
	// the seat's own bodies: a loaded save on the host, the host's running spells for a late guest (ONE-lasting-replay).
	void ReplayRunningFx(const FEISavedSpell& S, AActor* Caster, AActor* Target);
	void ReplayTimedFx(const FEISavedSpell& S, AActor* Caster);
	int32 RestoredTimed = 0;
	// AUD-947c6c4: the original's extra-visible group (0x682610 case 0x14 -> [player+0x20]+0x50f8): every unit
	// within a running Clairvoyance's radius of its point, whatever its side or life, for the player whose unit
	// cast it (bPlayersCaster). PlayerSee and IsUnitVisible read it before the watchers'; the AI does not.
	void ClairvoyanceSeen(TFunctionRef<bool(const AEIUnit*)> bPlayersCaster, TArray<AEIUnit*>& Out) const;
	// GitHub #288: the running Clairvoyances of those casters: the point's X, Y and the radius (UE cm) in Z. The
	// group above and the unit fog (EIUnitFog.cpp: the units inside are shown, the ring and light drawn) read it.
	void ClairvoyanceAreas(TFunctionRef<bool(const AEIUnit*)> bPlayersCaster, TArray<FVector>& Out) const;
	int32 TeleportsStarted = 0, TeleportsArrived = 0, TeleportsFailed = 0, TeleportsCancelled = 0;
	int32 FireworksStarted = 0, FireworkSuspects = 0, FireworkWaves = 0, ClairvoyancesStarted = 0, ClairvoyanceTicks = 0;
	// Smoke: LastFireworkLevels the latest Fireworks' levels on its cast and last ticks; FireworkTrace the suspicion
	// changes from the first casts, up to FireworkTraceCap characters (AUD-1312a78: both grew without end in play).
	FString LastTeleport, LastTeleportMessage, LastFireworkLevels, FireworkTrace;
	static constexpr int32 FireworkTraceCap = 4096;
	// How far a teleport point may lie from the navigation it is tested on (cm).
	static constexpr float TeleportExactCm = 10.0f;
	int32 Charms = 0, CharmsFailed = 0, TameStages = 0;
	FString LastCharm, LastCharmMessage;
	float LastTameSkills = 0.0f;
	// ParticleFx.magic_fx and SpellSounds.effect for an effect of Code on U.
	// bReplay: already running (a loaded save): no start sound or start burst,
	// the lasting emitter prewarmed 30 updates.
	void MagicFx(AEIUnit* U, const FString& Code, float Secs, float K, bool bReplay = false);
	// spells.gd effect(e) on every peer (ONE-magicfx): the "magicfx" fact's bursts, emitter and sounds on the seat's
	// shown actor (the host's unit, a guest's replica). bWarn: the end warning may sound (not an automatic cast);
	// bNamed: the carrier is a named player unit (its warning's time).
	void PresentMagicFx(AActor* Carrier, const FString& Code, float Secs, float K, bool bReplay, bool bWarn, bool bNamed);
	// The effects' presentation countdowns (end bursts, end and stench sounds, warnings), each logic tick on every seat.
	void EffectPresentationTick();
	// Spells.save_lasting (EISpellSave.cpp): the spells on their way or running,
	// units named by Ref.
	void SaveRunning(TArray<FEISavedSpell>& Out, TFunctionRef<int32(const AEIUnit*)> Ref) const;
	// Spells.restore_lasting: they run on from their next tick; their visuals
	// and loops come back as already running (no cast sound or flash).
	void RestoreRunning(const TArray<FEISavedSpell>& In, TFunctionRef<AEIUnit*(int32)> UnitOf,
		TFunctionRef<AEIUnit*(const FGuid&)> PetOf, bool bJoin = false);  // bJoin: beside the spells already running (CL-988)
	void ReserveScriptCasts(const TArray<FEISavedSpell>& Held);  // the cast numbers of rows that wait
	int32 RunningCount() const { return Pending.Num() + Missiles.Num() + Areas.Num() + Lastings.Num() + Timed.Num(); }
	// ai.gd add_danger / danger_at: the cells of the lasting walls and fog
	// (EI metres; until the duration + 2 ticks), which the AI's Fear avoids.
	void AddDanger(const ei::Vec2& At, float Radius, float Seconds, const ei::Vec3& Span, bool bWall);
	bool HasDangers() const { return !Dangers.empty() || !ArenaDangers.IsEmpty(); }
	void AddArenaDanger(AEIUnit* Caster,const ei::Vec2& At,float Radius,float Seconds,const ei::Vec3& Span,bool bWall);
	bool DangerFor(const AEIUnit* Unit,const ei::Vec2& Point) const;
	void StopArenaCasters(const TArray<AEIUnit*>& Units);
	// AUD-ad8baee: a retired board's spell lights (stationary and landed ones carry no board or caster), as Godot
	// frees its SpellFx when the board's tail ends. Returns how many went.
	int32 RemoveArenaBoardLights(int32 Player);
	int32 ArenaRunningCount(const TArray<AEIUnit*>& Units) const;
	bool DangerAtEI(const ei::Vec2& P) const;
	bool DangerAt(const FVector& P) const { return DangerAtEI({float(P.X / 100.0), float(-P.Y / 100.0)}); }
	// Smoke: dangers registered.
	int32 DangersAdded = 0, RestoredDangers = 0, DangerMarkSyncs = 0;
	FVector LastLastingPoint = FVector::ZeroVector;
	// Smoke: spells a load restored (lasting, areas, missiles, casts) and their visuals replayed.
	int32 RestoredLastings = 0, RestoredAreas = 0, RestoredMissiles = 0, RestoredCasts = 0, RunningFxReplayed = 0, CastFxReplayed = 0;
	// CampaignState.apply_body / replay_restored: U's restored effects count
	// down again and, when bShow, their visuals and sounds run on as already running.
	void RestoreBuffs(AEIUnit* U, bool bShow);
	// Spells._spell_damage on one unit; bOwnerOnly (a lasting spell's later
	// strikes) names no attacker.
	void SpellDamage(AEIUnit* Caster, const ei::spells::Spell& P, AEIUnit* Target, bool bOwnerOnly = false, int32 ScriptType = INDEX_NONE);

	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEISpellSubsystem, STATGROUP_Tickables); }

	// Smoke: spells applied, heals, damaging hits, blank hits (all absorbed),
	// missiles launched and arrived, casts of spells not ported yet, and the last
	// spell's code, damage and restored health.
	int32 Applied = 0, Heals = 0, Hits = 0, BlankHits = 0, MissilesLaunched = 0, MissileHits = 0, Unported = 0, Dropped = 0;
	// Missiles that never arrived and ended on their last update with no hit (ACC-8375b38).
	int32 MissilesExpired = 0;
	// Area spells landed, the units they struck, and the last one's delay in ticks.
	int32 AreasLanded = 0, AreaStruck = 0, LastAreaTicks = -1;
	// Lasting spells started, their strikes (and those naming no attacker), the
	// units struck, and those ended.
	int32 LastingStarted = 0, LastingStrikes = 0, LastingOwnerOnly = 0, LastingStruck = 0, LastingEnded = 0;
	int32 LastingLive() const { return Lastings.Num(); }
	// Cast visuals: particle effects and bolts made, and spells without ported visuals.
	int32 FxSpawns = 0, FxBolts = 0, FxUnported = 0;
	// Flight visuals launched and landed (missiles with their hit star, fireballs
	// with their blast), the last one's flight ticks, and casting particles made.
	int32 FxFlights = 0, FxFlightsLanded = 0, FxLastFlightTicks = -1, FxCastStarts = 0;
	// Missile flights ended without arriving (no hit star or hit light), and sound
	// loops of such missiles stopped with no end sound (ACC-8375b38).
	int32 FxFlightsExpired = 0, SoundMissilesExpired = 0;
	// Spell lights made (flights, hits, stationary), the most alive at once, and
	// the last one's colour and radius ("r,g,b@radius").
	int32 LightsFlight = 0, LightsHit = 0, LightsStationary = 0, LightsPeak = 0, LightsRestored = 0;
	FString LastLight, LastCastLight;
	// Each light gone: "<kind> <radius> 0..<age> z=<first>..<last>" (the first 16).
	TArray<FString> LightLog;
	int32 LightsLive() const { return SpellLights.Num(); }
	// Spell sounds: one-shots asked for (and found in sfx.res), loops started,
	// end sounds, the fireball sound's flight ticks, and the first paths played.
	int32 SoundStarts = 0, SoundsFound = 0, SoundLoops = 0, SoundEnds = 0, LastSoundTicks = -1;
	TArray<FString> SoundLog;
	// Magic effects put on units and ended; the last ones' names.
	int32 BuffsApplied = 0, BuffsEnded = 0;
	int32 FrozenExpiryWakes = 0;  // frozen units woken because an effect ran out (AUD-5b1480d)
	// Smoke: units whose effects a load restored, and their visuals replayed.
	int32 BuffsRestored = 0, BuffFxReplayed = 0;
	// End warnings started (magic\end1.wav at named units).
	int32 EffectWarnings = 0;
	FString LastBuff, LastBuffEnded;
	// The target as the last effect left it: its counter, actions, maximum
	// health, damage factor, fire protection and casting.
	FString LastBuffState;
	// The health the first damaging hits took (after a hero's worn layers).
	TArray<float> HpLosses;
	FString LastSpell;
	float LastDamage = -1.0f, LastHealed = -1.0f, LastPower = -1.0f;
	// The health the last damaging hit took (after the parts' worn layers).
	float LastHpLoss = -1.0f;
	int32 PendingCount() const { return Pending.Num(); }
	bool HasPendingCast(const AEIUnit* Caster) const;
	TArray<FString> ProgressStruck;  // -EIPlayProgress: who the area strikes reached
	// Spells.damage_target_allowed: the filter runes against a unit, with a caster's
	// hostility test (a dead caster keeps its filter while its body exists).
	bool FilterAllows(const AEIUnit* C, const ei::spells::Spell& P, const AEIUnit* U) const;
	static bool OutOfSpellWorld(const AEIUnit& U);
	TSharedPtr<FEIProgressSmoke> Progress;
	void ProgressSmoke(float DeltaTime);
	struct FVisionFogState
	{
		int32 ScriptHandle = 0;
		TWeakObjectPtr<AEIUnit> Target, Caster;
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<class UProceduralMeshComponent> Mesh;
		float Elapsed = 0.0f, Until = 0.0f, Next = 0.0f;
		bool bOn = false;
		int64 GuestOwner = -1;  // a guest's caster: drawn on that guest only
	};
	// One per player: game.gd opens a VisionFog only on the caster's player's screen (spells.gd "to").
	TMap<int64, FVisionFogState> VisionFogs;
	void VisionFogTick(float DeltaTime);
	void TickVisionFog(int64 Seat, float DeltaTime);
	void EndVisionFog(int64 Seat);
	// A co-op host's cast cue for its guests (CastFx part 1, CastSound part 2): every peer shows the cast
	// (spells.gd "spellfx"). A guest presents it with no caster from the host's points and runs only the
	// visual ticks (flights, lights, bolts, rings, moving sounds); never an effect (AUD-773184c).
	// Bodies: the seat's own actors for the units the authority's cast affected (Godot's spellfx "sound_units"),
	// resolved from the cue's ids by the seat (a guest's replicas).
	void PresentCue(const FString& Spell, int32 Parts, const FVector& Origin, const FVector& CastPoint, const FVector& At,
		const TArray<AActor*>& Bodies = TArray<AActor*>(), AActor* Caster = nullptr, AActor* Target = nullptr, int32 CastTicks = 0);
	void PresentationTick(float DeltaTime);
	// A guest's own Field of Vision (AUD-bba1c6f): the host computes the parameters, the guest draws them.
	static int32 DrawVisionCells(class UProceduralMeshComponent& Mesh, const ei::progression::VisionParams& V, const FVector& Eye, const class AEIMapActor& Map);
	// The Field of Vision's marker mesh on every seat (ONE-vision): an unshaded two-sided procedural mesh on its own
	// actor (Owner: the seat's controller on a guest).
	static class UProceduralMeshComponent* SpawnVisionMesh(UWorld& World, AActor* Owner, AActor*& OutActor);

	int32 CuesSent = 0, CuesPresented = 0, VisionFogsSent = 0;
	// The last cast CastFx drew on this seat: its spell, its wall direction (EI) and the bodies it knew (tests).
	FString LastFxCode;
	FVector2D LastFxDir = FVector2D::ZeroVector;
	bool bLastFxCaster = false, bLastFxTarget = false;
	// A presented heal cue: the replicas that carried it, and heal cues that found none (CL-138).
	int32 HealCarried = 0, HealUncarried = 0;
	int32 MissilesInFlight() const { return Missiles.Num(); }

private:
	// Script hooks run on the simulation authority. Seats receive the usual unit state and damage events.
	TArray<TSharedPtr<FEIScriptCast>> ScriptCasts;
	friend struct FEIScriptCast;
	TMap<TWeakObjectPtr<AEIUnit>,bool> ScriptHurtBeforeWrite;
	int32 NextScriptCast = 1;
	void StartScriptCast(const ei::spells::Spell& P, AEIUnit* Caster, AEIUnit* Target, const FVector& Point, int64 MapTarget = 0);
	void TickScriptCasts();
	void SaveScriptCasts(TArray<FEISavedSpell>& Out, TFunctionRef<int32(const AEIUnit*)> Ref) const;
	void RestoreScriptCasts(const TArray<FEISavedSpell>& In, TFunctionRef<AEIUnit*(int32)> UnitOf,
		TFunctionRef<AEIUnit*(const FGuid&)> PetOf, bool bJoin);
	friend class FEIEquipmentPhaseBuffTest;  // CursedLands.Campaign.Spells.EquipmentPhaseKeepsFullCounter (AUD-044e0d8)
	friend class FEISpellAreaCostsTest;
	friend class FEIFlierIgnoresSpellAreaTest;
	friend class FEIFireballBlastNoiseTest;  // CursedLands.Campaign.Spells.FireballBlastNoise (PAR-2103cfa)
	friend class FEIMagicFxRecastTest;  // CursedLands.Campaign.Spells.MagicFxRecastReplaces (AUD-8a3af50)
	friend class FEIQuietEffectSaveTest;  // CursedLands.Campaign.Save.AutomaticEffectStaysQuiet (AUD-cdcb969)
	friend class FEICoopWorldRolesTest;
	friend class FEIArenaAIPolicyTest;
	friend class FEICatchUpPartyTest;
	friend class FEIFogClairvoyanceTest;  // CursedLands.Campaign.Fog.ClairvoyanceShows (GitHub #288)
	friend class FEIAcidColumnSaveTest;  // AUD-ec4145e
	friend class FEIInvokeLightningSaveTest;  // AUD-4584e85
	friend class FEICastFxSaveTest;  // CursedLands.Campaign.Save.CastEffectSurvivesLoad (GitHub #320 item 4)
	friend class FEICoopGuestSpellsSurviveLoadTest;  // CursedLands.Coop.Session.GuestSpellsSurviveLoad (CL-988)
	friend class FEIArenaBoardLightsTest;  // CursedLands.Arena.RetiredBoardLightsGo (AUD-ad8baee)
	friend class FEIOwnerlessAreaFilterTest;  // CursedLands.Campaign.Spells.OwnerlessAreaIgnoresRaces (AUD-6b2b134)
	friend class FEISpellFreshOnsetTest;  // CursedLands.Campaign.Spells.FreshLastingOnset (AUD-c2e0bfb)
	friend class FEISpellCadenceTest;  // CursedLands.Campaign.Spells.LongFrameCadence (AUD-72a7f8c)
	friend class FEISpellDangerExpiryTest;  // CursedLands.Campaign.Spells.DangerRowsExpire (AUD-c3e3332)
	friend class FEISpellPetSourceTest;  // CursedLands.Campaign.Spells.PetSourceSurvivesLoad (AUD-b7c43a8)
	friend class FEIFireballFlightReloadTest;  // CursedLands.Campaign.Spells.FireballFlightReload (AUD-c3395c1)
	friend class FEIMissileExpiryTest;  // CursedLands.Campaign.Spells.MissileExpiresUnarrived (ACC-8375b38)
	friend class FEIFrozenBuffExpiryWakeTest;  // CursedLands.Campaign.Spells.FrozenBuffExpiryWakes (AUD-5b1480d)
	friend class FEIScriptClairvoyanceTest;  // CursedLands.Campaign.Script.ClairvoyanceSeenByScripts (AUD-947c6c4)
	friend class FEIFireworkEndStopsBurstTest;  // CursedLands.Campaign.Spells.FireworkEndStopsBurst (AUD-e166ff6)
	friend class FEIConstantAndCastCopiesTest;  // CursedLands.Campaign.Spells.ConstantCopyAndCastBothStay (PAR-040ab49)
	struct FPending
	{
		TWeakObjectPtr<AEIUnit> Caster, Target;
		bool bNeedsTarget = false;
		FString Spell;
		FVector Point = FVector::ZeroVector;
		float Left = 0.0f;
		float Cost = 0.0f;  // the stamina it still owes (PAR-5f4ba87)
		FString Item;       // the belt item it still uses (a wand's charge, an aimed potion)
		int32 Slot = INDEX_NONE;
	};
	struct FMissile
	{
		TWeakObjectPtr<AEIUnit> Caster, Target;
		FString Spell;
		FVector Pos = FVector::ZeroVector, Point = FVector::ZeroVector;
		int32 Ticks = 0;
		uint64 ImpactOrder = 0;
	};
	struct FArea
	{
		TWeakObjectPtr<AEIUnit> Caster;
		FString Spell;
		FVector Point = FVector::ZeroVector;
		int32 Ticks = 0;
		uint64 ImpactOrder = 0;
	};
	uint64 NextImpactOrder = 1;
	TArray<FPending> Pending;
	TArray<FMissile> Missiles;
	TArray<FArea> Areas;
	struct FLasting
	{
		TWeakObjectPtr<AEIUnit> Caster;
		FString Spell;
		FVector Point = FVector::ZeroVector;
		FVector2D Dir = FVector2D::ZeroVector;  // a wall's cast direction (Unreal XY)
		ei::spells::Lasting State;
		bool bFresh = false;  // released in this update: its first counter step waits for the next logic tick (AUD-c2e0bfb)
	};
	TArray<FLasting> Lastings;
	bool bLastingStrike = false;  // a wall's or cloud's strike is being dealt: its blows come from no side (CL-969)
	std::vector<ei::play::Danger> Dangers;
	// The cells the live dangers have marked on the nav grid as spell areas (ACC-92a542a), the grid they are on,
	// the danger count and the earliest expiry they were computed for (SyncDangerMarks).
	std::vector<int> DangerMarks;
	const void* DangerMarkGrid = nullptr;
	size_t DangerMarkCount = 0;
	double DangerMarkExpiry = 0.0;
	void SyncDangerMarks();
	struct FArenaDanger { TWeakObjectPtr<AEIUnit> Caster; ei::play::Danger Value; };
	TArray<FArenaDanger> ArenaDangers;
	// The lasting spells' visuals (ParticleFx spell_cast) and loop for Ticks.
	// AgeTicks: a loaded spell's ticks already run; its emitter starts there (GitHub #327).
	void LastingFx(const ei::spells::Spell& P, const FVector& At, const ei::Vec3& Dir, int32 Ticks, int32 AgeTicks = 0);
	void LastingSound(const ei::spells::Spell& P, const FVector& Point, int32 Ticks);
	// inv_lit's second bolt (spell_cast _pending_bolts), EI space.
	struct FBoltLater
	{
		int32 Ticks = 0;
		ei::Vec3 A, B;
		double Param = 0.0;
	};
	TArray<FBoltLater> BoltsLater;
	// ParticleFx.missiles / _pending_fireballs (EI space).
	struct FFlight
	{
		int32 Id = 0;
		bool bFireball = false;
		FString Code;
		TWeakObjectPtr<AActor> Target;  // a unit or a guest's replica
		ei::Vec3 Pos, To;
		float Speed = 0.0f, Clearance = 1.0f, S = 1.0f, Size = 1.0f;
		int32 Ticks = 0, Impact = 0;
		int32 LightKey = 0;  // its travelling light
	};
	TArray<FFlight> Flights;
	// A spell's own lasting emitter, apart from its simulation (the original makes it so): an Acid Column's 60-tick
	// column outlives its 15-tick damage row (AUD-ec4145e), and Invoke Lightning's blast and second flash come after
	// its damage (AUD-4584e85). Every seat keeps the emitters it shows; a save writes each as a presentation row (kind
	// 6, Ticks its age) and a replay starts it at that age (particle_system.gd's replay "age").
	struct FShownSpellFx
	{
		int32 FxId = 0;
		FString Spell;
		FVector Point = FVector::ZeroVector;
	};
	TArray<FShownSpellFx> ShownSpellFx;
	// GitHub #320 item 4: the cast-start emitter on its caster (0x2027..0x202e). A save writes it as kind 7 (Ticks its
	// age, Left its life left) and a load starts it again on the caster at that age; before, a load mid-cast lost it.
	struct FShownCastFx
	{
		int32 FxId = 0;
		TWeakObjectPtr<AEIUnit> Caster;
		FString Spell;
	};
	TArray<FShownCastFx> ShownCastFx;
	void KeepShownFx(int32 FxId, const FString& Spell, const FVector& Point);
	void FlightTick();
	// The spell lights (particle_system.gd add_light for the flights and hits,
	// spell_fx.gd SpellFx for the stationary ones), EI space: each tick its age
	// grows; from age MoveFrom it moves by Step (StepsLeft times, -1 always);
	// it goes at age Life (-1: when its flight lands, by Key).
	struct FSpellLight
	{
		int32 Key = 0;
		TWeakObjectPtr<class UPointLightComponent> L;
		ei::Vec3 Pos, Step;
		int32 Age = 0, MoveFrom = 1, StepsLeft = -1, Life = -1;
		const TCHAR* Kind = TEXT("flight");
		float Radius = 0.0f, Z0 = 0.0f;
		int32 Event = 0;  // the key it was made with, its name in an online autochess fight's events
	};
	TArray<FSpellLight> SpellLights;
	int32 NextLightKey = 1;
	FSpellLight* FindSpellLight(int32 Key);
	void LightTick();
public:
	// Smoke comparisons: shows or hides every spell light.
	void ShowSpellLights(bool bShow);
	// A point light of the spell's colour and `Radius` m at `At`; its key, 0 for none. An online autochess guest replays
	// the host's through the same calls (CL-980).
	int32 AddSpellLight(const ei::spells::SpellLight& C, float Radius, const ei::Vec3& At, const ei::Vec3& Step, int32 MoveFrom, int32 Steps, int32 Life);
	void RemoveSpellLight(int32 Key);
	void PlaceSpellLight(int32 Key, const ei::Vec3& At);
	void SteerSpellLight(int32 Key, const ei::Vec3& Step);
	bool bSpellLightsShown = true;
private:
	// _hit_light: the flight's light gone, a light of 1.5 x the radius at its
	// landing point climbing 1.5 x the rise a tick for 37 / 38 ticks.
	void HitLight(const FFlight& F);
	// SpellFx.spawn_event: the spell's stationary light at the event's point (the
	// target's point 0 for lightning), already `Age` ticks old (a restored wall).
	void StationaryLight(const ei::spells::Spell& P, class AActor* Target, const FVector& At, int32 Age = 0);
	// SpellSounds._movers (Unreal space): a missile's homing loop or the
	// fireball's level flight; and the timed stops and end sounds (_after).
	int32 LoopOpeners = 0, LoopClips = 0, MovingSounds = 0;
	struct FSoundMover
	{
		int32 CastHandle = 0;
		TWeakObjectPtr<class UAudioComponent> Loop;
		bool bScriptMissile = false;
		float TravelCm = 0;
		bool bLine = false;
		FVector Pos = FVector::ZeroVector, Point = FVector::ZeroVector, Step = FVector::ZeroVector;
		TWeakObjectPtr<AActor> Target;  // a unit or a guest's replica
		int32 Ticks = 0;
		FString End;
	};
	struct FSoundLater
	{
		float Left = 0.0f;
		TWeakObjectPtr<class UAudioComponent> Stop;
		FString Path;
		FVector At = FVector::ZeroVector;
	};
	TArray<FSoundMover> SoundMovers;
	TArray<FSoundLater> SoundsLater;
	struct FTimedSpell
	{
		FString Code, Spell;  // the spell's code and its whole id (runes)
		TWeakObjectPtr<AEIUnit> Caster;
		FVector At = FVector::ZeroVector;
		// Teleport: the caster's head at the cast, where its first ring stands (UE cm; zero when unknown). A reload
		// replays that ring there even after the caster has moved (AUD-8cfb0ba).
		FVector Origin = FVector::ZeroVector;
		float Radius = 0.0f;
		int32 Counter = 0, Duration = 1;
		bool bFresh = false;  // released in this update: the cast step ran, the first decrement waits a tick (AUD-c2e0bfb)
	};
	TArray<FTimedSpell> Timed;
	bool StepTimed(FTimedSpell& T);
	void TimedTick();
	void ReleasePending(float Seconds);  // the casts due within Seconds, in their queue order
public:
	// CL-652: the caster's cast was cut (AEIUnit::AbortCast); its spells still waiting for their fire are dropped
	// unpaid. Returns how many.
	int32 DropPending(const AEIUnit* Caster);
private:
	void TeleportArrive(AEIUnit* C, const FVector& Dest, int32 StunTicks);
	void TimedFx(AActor* Caster, const ei::spells::Spell& P, const ei::Vec3& Gp, float S);
	void TimedSound(const ei::spells::Spell& P, const FVector& At);
	// Clairvoyance's closing ring (spawned Ticks logic ticks later).
	struct FRingLater
	{
		int32 Ticks = 0;
		ei::Vec3 At;
		float Size = 0.0f;
	};
	TArray<FRingLater> RingsLater;
	void RingLaterTick();
	// SpellSounds._fireworks: a random wave after each finished one.
	struct FFireworkSound
	{
		FVector At = FVector::ZeroVector;
		float Left = 0.0f, WaveLeft = 0.0f;
		// The burst playing: the end cue stops it first (game.exe 0x68316d removes the attached sound object; Godot
		// stops its player), AUD-e166ff6.
		TWeakObjectPtr<class UAudioComponent> Burst;
	};
	TArray<FFireworkSound> FireworkSounds;
	int32 FireworkBurstsStopped = 0;
	void FireworkSoundTick(float DeltaTime);
	void CastSound(AActor* Caster, const ei::spells::Spell& P, AActor* Target, const FVector& At);
	void PlaySpellSound(const FString& Path, const FVector& Where, float MinM, float MaxM,
		TWeakObjectPtr<class UAudioComponent>* OutPlaying = nullptr);
	void SoundMoverTick();
	void PresentCastSound(const FString& Clip, int32 Part, const FVector& Origin, const FVector& Params,
		const FVector& Velocity, int32 Handle);
	void SoundLaterTick(float DeltaTime);
	// The units with effects counting down (EISpellBuffs.cpp).
	TArray<TWeakObjectPtr<AEIUnit>> BuffedUnits;
	// _magic_burst's pending end bursts.
	struct FBurstEnd
	{
		TWeakObjectPtr<AActor> Unit;
		FString Code;
		int32 Type = 0;
		float K = 0.0f, Left = 0.0f;
	};
	TArray<FBurstEnd> BurstEnds;
	// particle_system.gd magic_fx: u.fx_magic, the lasting emitter of each code on each unit; a recast deletes the
	// previous one before spawning (Port audit AUD-8a3af50: the old emitter ran on beside the new one).
	struct FMagicEmitter
	{
		TWeakObjectPtr<AActor> Unit;
		FString Code;
		int32 Id = 0;
	};
	TArray<FMagicEmitter> MagicEmitters;
	// SpellSounds._effects: the end sound's countdown, a loop, the stench's.
	struct FEffectSound
	{
		TWeakObjectPtr<AActor> Unit;
		FString Code, Dir;
		int32 Left = 0, StenchIn = 0;
		bool bWarn = true, bNamed = false;
		TWeakObjectPtr<class UAudioComponent> Loop;
	};
	TArray<FEffectSound> EffectSounds;
	// SpellSounds._warns: the end warning playing at a unit, its ticks left.
	TMap<TWeakObjectPtr<AActor>, int32> Warns;
	float EffectClock = 0.0f;  // a guest's logic ticks for EffectPresentationTick
	void BuffTick();
	// Spells._area_hit: the units within the radius of At (with a direction,
	// only within 0.5 m of the wall line); returns how many it struck.
	int32 AreaHit(AEIUnit* Caster, const ei::spells::Spell& P, const FVector& At, const FVector2D& Dir = FVector2D::ZeroVector, bool bOwnerOnly = false);
	// An area spell lands (at once or after its flight): AreaHit, then a fireball's blast noise.
	int32 LandArea(AEIUnit* Caster, const ei::spells::Spell& P, const FVector& At);
public:
	int32 BlastNoises = 0;
private:
	void ImpactTick();
	void LastingTick();
	// particle_system.gd spell_cast: the spell's visuals at its apply.
	void CastFx(AActor* Caster, const ei::spells::Spell& P, AActor* Target, const FVector& At);
	void BoltLaterTick();
	float Clock = 0.0f;
	float BuffClock = 0.0f;
	// CastFrom's source on the ground (Unreal) while it applies, for a cast with no caster.
	bool bHasSource = false;  // CastFrom's ownerless source (Source) is in force
	bool bQuietCast = false;  // LightMapCampfires: no cast effect or sound
	FVector Source = FVector::ZeroVector;
	// PresentCue: a guest's copy of the host's cast; CastFx starts it at the host's cast point.
	bool bPresentingCue = false;
	TOptional<FVector> CueCastPoint;
	TArray<TWeakObjectPtr<AActor>> CueBodies;
	void SendCue(int32 Part, AEIUnit* Caster, const ei::spells::Spell& P, const FVector& At, const TArray<AEIUnit*>& Affected = TArray<AEIUnit*>(),
		AEIUnit* Target = nullptr, int32 CastTicks = 0);
	void ShowCastStart(AActor* Caster, const ei::spells::Spell& Spell, int32 Life, int32 Age = 0);
	// spells.gd "healing" _victims: the living units in the radius (over 0.2 m), else the target. The authority's
	// decision; every seat then draws it on its own bodies through DrawHealing.
	TArray<AEIUnit*> HealVictims(const ei::spells::Spell& P, AEIUnit* Target, const FVector& At) const;
	// The heal's streams (0x2006) on each body: the emitter follows the displayed body on every seat.
	void DrawHealing(class AEIParticles* Fx, const TArray<AActor*>& Bodies, float Strength);
	bool Hit(AEIUnit* Caster, const ei::spells::Spell& P, AEIUnit* Target);
};
