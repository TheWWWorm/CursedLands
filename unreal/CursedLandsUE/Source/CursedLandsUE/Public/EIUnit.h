#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "EIGameData.h"
#include "EIFormats.h"
#include "EIFormats_progression.h"
#include "EIFormats_unit_view.h"
#include "EIFormats_gait.h"
#include "EIFormats_spells.h"
#include "EIFormats_nav.h"
#include "EIMapActor.h"
#include "EISaveGame.h"
#include "EIFlyingNumber.h"
#include "AITypes.h"
#include "Engine/DamageEvents.h"
#include "GenericTeamAgentInterface.h"
#include "Perception/AISightTargetInterface.h"
#include "EIUnit.generated.h"

class AEIMapActor;
class AEIPlayerController;
class AEIUnitAI;
struct FEIGroupMove;
struct FEISavedEffect;
class UEIFigureComponent;
class UNavigationInvokerComponent;

// One original unit as a native Unreal character: a capsule moved by
// UCharacterMovementComponent on the runtime navmesh, an AI controller
// (AEIUnitAI), and the original figure (UEIFigureComponent) playing idle /
// walk / run clips at the remake's rate for the current ground speed.
// The unit's side (the .mob OBJ_PLAYER) is its generic team.

// A blow that lands (AEIUnitAI, AEIMissile): a point damage event whose
// HitInfo.Item is the struck part, carrying what the armour left per damage
// type (Combat.last_types), which can sever the part.
struct FEIHitDamageEvent : public FPointDamageEvent
{
	static const int32 ClassID = 0x45490001;
	virtual int32 GetTypeID() const override { return ClassID; }
	virtual bool IsOfType(int32 InID) const override { return InID == ClassID || FPointDamageEvent::IsOfType(InID); }

	std::array<float, 7> Types{};
	// Combat.melee's hit flags beyond the head blow: 1 backstab, 4 electrical.
	uint8 HitFlags = 0;
};

// A spell's damage (Spells._spell_damage, UEISpellSubsystem): the whole body,
// each part's share already less its worn layers when bParts; Type is the
// damage type slot (3 fire, 4 acid, 5 lightning), or INDEX_NONE for untyped damage.
struct FEISpellDamageEvent : public FDamageEvent
{
	static const int32 ClassID = 0x45490002;
	virtual int32 GetTypeID() const override { return ClassID; }
	virtual bool IsOfType(int32 InID) const override { return InID == ClassID || FDamageEvent::IsOfType(InID); }

	std::array<float, 6> Parts{};
	bool bParts = false;
	bool bOwnerOnly = false;
	bool bNoSide = false;  // a wall's or cloud's strike, the first one too: the blow comes from no side (CL-969)
	int32 Type = INDEX_NONE;
};

// Floats summing equal 55 ms steps miss zero by this much at most (a clip's or a cooldown's length of ticks).
inline constexpr float LogicSumSlack = 1e-5f;

UCLASS()
class CURSEDLANDSUE_API AEIUnit : public ACharacter, public IGenericTeamAgentInterface, public IAISightTargetInterface
{
	GENERATED_BODY()

public:
	AEIUnit(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	virtual void SetActorHiddenInGame(bool bNewHidden) override;

	// The bottom of the collision capsule: where the unit stands.
	FVector FeetLocation() const { return GetActorLocation() - FVector(0.0, 0.0, GetSimpleCollisionHalfHeight()); }
	// unit.gd pos: where the grid has the unit. In a real frame the actor is drawn up to a tick behind it, so game
	// logic reads this, as it reads pos in Godot. Anything that moved the actor since the last draw wins, a vertical-only
	// SetCP too (Port audit AUD-6fe0b99: the XY test alone kept the old height); the grid writes the drawn Z exactly.
	FVector LogicLocation() const
	{
		const FVector Actor = GetActorLocation();
		return bLogicSpotSet && FVector::DistSquared2D(Actor, LogicDrawnAt) <= 1.0 && FMath::Abs(Actor.Z - LogicDrawnAt.Z) <= 1.0
			? LogicSpotAt : Actor;
	}
	void SetLogicSpot(const FVector& At) { LogicSpotAt = At; bLogicSpotSet = true; }
	void NoteLogicDrawn(const FVector& At) { LogicDrawnAt = At; }
	// unit.gd peaceful_gear: in a briefing village a player's own hero (not a hire, not an animal) is drawn without
	// its helmet and weapon (village605da0); the inventory and the combat kit are unchanged. RefreshPeacefulGear
	// rebuilds the figure when the answer changes (refresh_figure), as the party's flags are set after its spawn.
	bool PeacefulGear() const;
	void RefreshPeacefulGear();
	// world.gd runs one world step at a time, each with its trap phase; here a unit's AI may take several grid steps in
	// its actor tick before the trap pass runs (Port audit AUD-d1fdee3). The grid notes the logic position after each
	// step (its tick number), and a later pass reads where the unit stood after a given step. A step after the last
	// noted one, or anything that moved the unit since, reads the current logic position.
	void NoteStep(int64 Tick)
	{
		const int32 Slot = int32(Tick % StepTrailSize);
		StepTrailAt[Slot] = LogicLocation();
		StepTrailTick[Slot] = Tick;
		LastStepTick = FMath::Max(LastStepTick, Tick);
	}
	int64 LastNotedStep() const { return LastStepTick; }
	FVector LogicAtStep(int64 Tick) const
	{
		if (LastStepTick < 0 || Tick >= LastStepTick) return LogicLocation();
		int32 Best = -1;
		for (int32 I = 0; I < StepTrailSize; ++I)
		{
			if (StepTrailTick[I] >= 0 && StepTrailTick[I] <= Tick && (Best < 0 || StepTrailTick[I] > StepTrailTick[Best])) Best = I;
		}
		return Best >= 0 ? StepTrailAt[Best] : LogicLocation();
	}
	// unit.gd eye_z: over the feet (cm in world height). A seer's eye stands; a seen unit's follows its posture.
	double EyeZ(bool bPosture) const;
	// unit.gd _draw_step's _update_pose: an alert after this unit's tick finds it idle at the draw and crosses there.
	void CrossAtDraw();
	// CampaignState.replay_restored: the clip under way again, with what it has left.
	void RestoreActionPhase(float Lock, const FString& Clip, uint8 Kind, int32 CrossFrom, float ClipTime = -1.0f, float ClipRate = 1.0f);
	FVector LogicSpotAt = FVector::ZeroVector, LogicDrawnAt = FVector::ZeroVector;
	bool bLogicSpotSet = false;
	static constexpr int32 StepTrailSize = 8;
	FVector StepTrailAt[StepTrailSize];
	int64 StepTrailTick[StepTrailSize] = {-1, -1, -1, -1, -1, -1, -1, -1};
	int64 LastStepTick = -1;
	// The exact check: a deployed unit's frames before tick 0 leave no clip and no held standing state.
	void ForgetClipForCheck();
	uint64 LastTickFrame = 0;

	// Template and texture as in the .mob UNIT record; complexion in EI order.
	bool SetupFigure(const FString& Template, const FString& Texture, const FVector& Complexion, const TArray<FString>& MobParts);
	// The prototype's redress look, armour, hair and weapon (UEIFigureComponent::SetupGear).
	bool SetupGear(const FEIUnitSpawn& Spawn);

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	TObjectPtr<UEIFigureComponent> Figure;

	// Builds the navmesh around the unit (navigation is generated only
	// around invokers; the map is built at runtime).
	UPROPERTY(VisibleAnywhere, Category = "EI")
	TObjectPtr<UNavigationInvokerComponent> NavInvoker;

	// The player's party (selectable, takes move orders).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EI")
	bool bPlayerUnit = false;

	// Script AddUnitUnderControl: a zone NPC the player now commands (vm.gd
	// "script_control"); it keeps its script id and stays with the zone.
	bool bScriptControlled = false;
	// A temporary escort belongs to its zone. The save pairs this id
	// with a guest checkpoint, independently of the current seat.
	FGuid ScriptControlId;
	// Taming (EITaming.cpp, Spells.tame): the stage reached (0..3), the tamer's
	// side, the side before stage 2, the sides it keeps peace with (stage 1:
	// it is not hostile to them, whatever the diplomacy), and a pet (stage 3:
	// the tamer's player commands it; not a party hero). Saved with the unit.
	int32 TameStage = 0, TameSide = -1, TameOriginalSide = -1;
	TArray<int32> PeaceSides;
	bool bPet = false;
	FGuid PetId;
	// Spawned with its .mob record's own stats (Combat.mob_import).
	bool bMobImported = false;
	// A party member left in a zone where it is no map unit (session.gd
	// detached_party_npc: a companion dismissed there, a roster unit removed
	// there): saved with that zone and back there on a load or a revisit.
	bool bDetachedNpc = false;
	void BecomePet(const AEIUnit* Tamer = nullptr);  // spells.gd tame: the tamer's player commands it
	void UndoTaming();
	// Hired mercenary N (script apartyn<N>: the map's "merc<N>"), -1 otherwise,
	// and its side before the hire (session._set_merc_control village_faction).
	int32 MercNumber = -1;
	int32 VillageSide = -1;
	// A party member deployed from a script AddUnitToParty record (not the
	// protagonist, not a mercenary), e.g. zone4hadagans' DrPlen.
	bool bRosterUnit = false;
	// _set_merc_control(hired): the NPC becomes a party hero with its npcs
	// row's training (npc_character) and Combat.hero_stats (pools at their
	// fractions). LeaveAsHero: back to an NPC keeping that character.
	void JoinAsHero();
	// npc_character / CampaignState.script_character(unit, true): an NPC without a character gets its npcs
	// row's training and total experience, as hiring gives it (CL-182: LiA's clerk trains Kel before he is
	// hired). True when the unit has a character afterwards.
	bool EnsureNpcCharacter();
	void LeaveAsHero();
	// CampaignState.npc_character / merc_kit: a hired NPC's own armour and weapons start as the kit it stands in
	// (its map record's, else its prototype's). An NPC has none of its own, and a party member's figure, statistics
	// and equipment screen read its own: hired, it undressed and its equipment was empty (issue 198).
	void TakeSpawnKit();
	// Hired in this level already (AEIPlayGameMode::HireUnit): its own gear and training are what it has now.
	bool bHiredHere = false;

	// Human male race speeds at tuning_move 1 (ei::play::moveSpeed, pinned by
	// tools/tests/fixtures/original_movement_speed.json): walk 1.454 m/s,
	// run 4.362 m/s. Other races' speeds are in units.udb, which is not ported.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EI")
	float WalkSpeed = 0.0f;  // cm/s

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EI")
	float RunSpeed = 0.0f;   // cm/s

	// ei::play::turnRate in degrees a second: the movement component's
	// rotation rate and every order that turns the unit in place.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EI")
	float TurnRate = 0.0f;

	// The current gait: units walk unless an order or an alert makes them run.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EI")
	bool bRunning = false;
	// Direct control's steering this frame (unit.gd direct_move's direction): the ground-plane direction, length
	// up to 1, zero when not steered. UEIGridNav takes the step on the grid (ei::direct::gridStep).
	FVector2D DirectSteer = FVector2D::ZeroVector;
	// session.gd direct_move "until": a remote player's steer lasts 500 ms unless renewed (< 0: held locally).
	double DirectSteerUntil = -1.0;
	bool IsDirectSteering() const { return DirectSavedOrientation.IsSet(); }
	// Returns true on the first input of a steering gesture.
	bool ApplyDirectSteering(AEIUnitAI& AI, const AEIPlayerController* Navigator, const FVector& Direction,
		bool bRun, TOptional<float> Heading, float DeltaTime);
	void StopDirectSteering();
	// The run gait (the original unit's requested gait 3, unit.gd gait_run):
	// set by the HUD dial / Z key or script Run, kept across orders. Every
	// order runs a standing unit with it or with the order's double-click
	// flag (CUnitServer::SyncMoveModes, tools/tests/original_move_gait.py).
	// A stance other than standing or a refused run drops it.
	bool bGaitRun = false;
	bool OrderRuns(bool bRun) const { return ei::play::orderRuns(true, bPlayerUnit, bGaitRun, bRun, false); }

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	int32 Side = -1;

	// The stance (ei::play::Stance: 0 standing, 1 kneeling / sneaking, 2 crawling).
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	int32 Stance = 0;
	// change_posture: refused (false) when the posture's movement class cannot
	// stand where the unit is (_posture_open); a stance drops the run gait.
	// bCheck false: restore_gait, set directly.
	bool SetStance(int32 NewStance, bool bCheck = true, bool bAnimate = true);
	// set_gait (the Z / X / C / V keys): 3 run, 2 walk, 1 sneak, 0 crawl.
	bool SetGait(int32 Gait);
	void RestoreGait(const FEISavedUnit& Saved, bool bVillageEntry);
	int32 Gait() const { return ei::play::gaitOf(Stance, bGaitRun); }
	// GameUnit.aggressive: a party unit's Aggressive (true, the default) or
	// Defensive mode, toggled by R (keyboard.ini "swarm"). A defensive unit
	// engages nothing by itself: no idle or follow engaging, no answer to a
	// hit (ack 0x20 "attacked in defence"), no next target after a kill.
	bool bAggressive = true;
	int32 DefenceAcks = 0;
	// The class for the stance (the nav query filter and the water bands).
	int32 MoveClass() const;
	// The walk or run speed the gait asks for, now rather than at the next tick.
	void UpdateLocomotionSpeed(bool bDirect);
	// The footstep noise factor of the ground under the unit (ei::play::stepSound).
	float StepSound() const;
	// The sight notice distance factor (vis_factor) and the move noise.
	// The cast's x1.5 only for a spell that draws notice (ei::spells::castNoticed; GitHub #319).
	float VisFactor() const { return ei::play::visFactor(Stance, ShownCasting() && bCastNoticed); }
	bool ShownCasting() const;
	double CastNameUntil = -1.0;
	float Noise() const;
	int32 StanceChanges = 0, StanceRefusals = 0;
	int32 StanceCrosses = 0;  // stance change ("cross") clips played
	int32 CrossesReplaced = 0;  // crosses a later stance order replaced before they showed a frame (GitHub #256)
	bool HasPendingCross() const { return PendingCrossFrom != INDEX_NONE; }
	int32 CrossesDropped = 0;  // unshown crosses an attack order of the same moment dropped (GitHub #257)
	// A stance cross begun at this world time has shown no frame: drop it (the stance is kept).
	bool DropUnshownCross();
	FString LastCross;
	int32 StandingCrosses = 0;  // neutral <-> attack standing crosses
	FString LastStandingCross;
	bool IsRelaxed() const { return StandState == ei::anim::ST_NEUTRAL; }
	// The ADB pose state the figure shows (_update_pose: crawl ST_LIE, kneel ST_WARRY, else the standing state).
	uint32 PoseState() const { return ei::play::stanceState(Stance, StandState); }
	bool NeedsCastPosture() const { return bHasNeutral && Stance == ei::play::StanceCrawl; }
	int32 LimpModifier() const { return Limp; }
	const FString& StandingWalkClip() const { return WalkClip; }
	// AUD-36eb748: a humanoid's (race 0x32) walk or run from rest plays the ADB's start stage first, then the cycle
	// (unit_model.gd act_with_start). The last start shown and the cycle that followed it (smoke).
	int32 MoveStartsShown = 0;
	FString LastMoveStart, LastMoveStartCycle;
	// AUD-d59c337 (unit.gd strike_miss): this swing's blow was rolled a miss at its start; the attack clip's sound frame
	// sounds it (UEIAudioSubsystem::UnitFrame), not the blow's resolution.
	bool bStrikeMiss = false;
	int32 MissesAtSoundFrame = 0;
	const FString& StandingIdleClip() const { return IdleClip; }
	const FString& EyeIdleClip() const { return Stance != ei::play::StanceStand && !StanceIdle.IsEmpty() ? StanceIdle : IdleClip; }
	// Sight checks within the observer's full radius that the stance kept out of it.
	static int32 HiddenByStance;
	// Sight checks the detectability (invisibility) kept out, and those that
	// peripheral vision caught regardless.
	static int32 HiddenByDetect;
	static int32 PeripheralSights;
	// Sight checks through crown spans (NavGrid.ray < 1), those the ray kept
	// out, and the thinnest ray seen.
	static int32 CrownRays;
	static int32 CrownHidden;
	static float MinCrownRay;
	// Sight checks life sense passed (through walls, any direction).
	static int32 LifeSights;
	// Units that entered the rest state (ST_REST), its last idle and cross clips.
	static int32 RestEntries;
	static FString LastRestClip;
	static FString LastRestCross;
	static int32 SightChecks;

	// IAISightTargetInterface: an observer notices the unit within its sight
	// radius x vis_factor (AI._sight_dist), then needs a clear line.
	virtual UAISense_Sight::EVisibilityResult CanBeSeenFrom(const FCanBeSeenFromContext& Context, FVector& OutSeenLocation,
		int32& OutNumberOfLoSChecksPerformed, int32& OutNumberOfAsyncLosCheckRequested, float& OutSightStrength,
		int32* UserData = nullptr, const FOnPendingVisibilityQueryProcessedDelegate* Delegate = nullptr) override;

	FString DisplayName;
    // Explicit name provenance for client-localized presentation. Direct legacy
    // writes are conservatively literal; never compare to a translated title.
    void SetNameSource(const FString& Shown, const ei::unitview::Name& Source);
    ei::unitview::Name ReadNameSource() const;
private:
    FString NameAnchor;
    ei::unitview::Name NameSource{ei::unitview::NameKind::Literal, {}};
public:
	FString Prototype;
	// unit_sounds.gd _voice_source: the prototype this unit speaks with (its chosen voice, else its own).
	FString VoicePrototype() const;
	// The map record's carried items (UNIT_QUICK_ITEMS / UNIT_QUEST_ITEMS).
	TArray<FString> QuickItems, QuestItems;
	// Session.find_item: the belt item (the same string, else the same item
	// whatever its wear and charge); -1 for none.
	int32 FindQuick(const FString& Item, int32 Slot = INDEX_NONE) const;  // Slot: AUD-b4c1ab1
	// Session "use" at once: the belt item's spell (a potion's own, a wand's
	// enchantment) applied to Target now (Spells.cast_unit); a wand pays its
	// charge (none left: nothing happens), anything else leaves the belt.
	// At: a point the item's spell is cast at (an aimed point item), else the target's place.
	bool UseQuick(const FString& Item, AEIUnit* Target, int32 Slot = INDEX_NONE, const FVector* At = nullptr);
	// Session.consume_quick: a targeted belt use starting its cast.
	bool ConsumeQuick(const FString& Item, int32 Slot = INDEX_NONE);
	// A zone entry: the belt items full again (ei::shops::fillBelt; port audit AUD-39f73d0).
	void FillBelt();
	// Session._recharge_items: each world tick a spent wand, enchanted weapon
	// or armour piece regains 0.1 % of its Energy.
	void RechargeQuick();
	// Combat.weapon_spell: a hero's weapon in hand enchanted with an "it" spell
	// casts it at Target from its charge after each blow or shot, hit or miss.
	void WeaponSpell(AEIUnit* Target);
	FGuid RememberHeldWeapon();
	void WeaponSpellFromShot(AEIUnit* Target, const FGuid& Instance);
	// Combat.armor_spells: a hero's worn "it" enchantments cast at the wearer
	// from their charge: every one but Healing as a blow lands (bStruck),
	// Healing after one it lives through.
	void ArmorSpells(bool bStruck);
	int32 WeaponSpellCasts = 0, ArmorSpellCasts = 0;
	// The victim's player is invulnerable (that player's script GodMode, the sandbox_invulnerable profile):
	// native 553f40 tests it (554139) before the struck routines, so such a hit takes no health, fires no struck or
	// healing armour, wears none of the defender's armour and not the attacker's weapon (AUD-017aa7f). Every hit
	// path (melee, shots, spells, traps) on every seat goes through TakeDamage, WearArmor and ArmorSpells.
	bool Invulnerable() const;
	// Session._ic_spells: each world tick a living hero's worn "ic"
	// enchantments and its weapon in hand's cast at it on their own from their
	// charge, each then waiting its countdown (ei::shops::constantSpells;
	// Healing only while hurt); as automatic casts, a heal that fills the
	// health is silent and their effects give no end warning.
	void ConstantSpells();
	int32 ConstantSpellCasts = 0;
	std::map<std::string, int> ConstantCountdowns;
	int32 QuickUses = 0;
	FString LastQuickSpell;
	float ChargeClock = 0.0f;

	// What the body carries once dead (Items.roll_loot at death) and whether a
	// party unit has taken it (WasLooted).
	TArray<FString> Loot;
	bool bLooted = false;
	// The pockets a theft takes from: rolled at the first theft, and at death
	// the corpse carries what is left (World.on_death).
	const TArray<FString>& Pockets();
	void SetPockets(const TArray<FString>& In) { PocketItems = In; bPocketsRolled = true; }
	bool HasPockets() const { return bPocketsRolled; }
	// Session.lootable: any dead unit that is not a party hero, robbed or not.
	// Session.lootable: every body but a hero's; a pet or a unit a script controls leaves its loot (AUD-53514b3).
	bool IsLootable() const { return bDead && !IsPartyHero(); }
	// LMP: the player this body belongs to (Session.lootable), -1 for any other unit.
	int64 LmpBodyOwner = -1;

	// units.udb values of the unit's prototype (speeds, HP, attack, defence...).
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	FEIUnitStats Stats;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	float HP = 10.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	float Mana = 0.0f;

	// Experience (ei::play::Experience): unspent, lifetime total, death debt.
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	float Experience = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	float TotalExperience = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "EI")
	float ExperienceDebt = 0.0f;

	// Multiplayer Lua party variables travel with the party leader across maps and saves.
	TMap<FString, float> LuaPartyVars;

	// training_refund.gd "credit" (AUD-4ae3f87): a Godot hero's one-time reset credit (ei::play::Training::refundCredit).
	double TrainingRefundCredit = 0.0;

	// XpRules.gain: adds a share (x 1.04^(Int - 25), debt first), refreshes
	// the HP and MP pools at the same fractions and floats the gain. Returns
	// the experience added to the total.
	float GainExperience(float Share);
	void AwardShare(float Share, float Total, int32 Count, const char* Source);
	void RefreshExperiencePools();
	// CL-650: a named map unit with an npcs row is sized from its experience after a landed hit or a regeneration
	// tick (ei::play::keyedPools). Each body part keeps its fraction (setBodyMaxHp), as an experience award does:
	// game.exe's Recompute clamps the slots' current health instead, which the port's part lethality would read as
	// every unhurt part wounded (the unit dying of its first hit), so that part is not copied.
	bool bKeyedPools = false;
	// PAR-021a3b8: game.exe's GiveStartingEquipment 0x5141f0 equips every human (race type 0x32) map unit's
	// prototype armour, and DamageSlot 0x525070 lets those layers absorb only for a keyed unit (0x4613a0). A named
	// human map unit's kit (its .mob armour, else the prototype's) therefore absorbs before it is hired.
	bool bKeyedArmour = false;
	// The armour pieces a blow meets: the unit's own, else a keyed human's kit (worn pieces are not tracked on it).
	const TArray<FString>& WornArmors() const
	{
		if (!Armors.IsEmpty() || !bKeyedArmour) return Armors;
		return SpawnRecord.bHasArmors ? SpawnRecord.Armors : Stats.Wears;
	}
	int32 KeyedResizes = 0;
	void ResizeKeyedPools();
	int32 ExperienceGains = 0;

	// A party hero's training (CampaignState hero record: Skills / Perks): the
	// six skills of ei::play::SkillList and the known perks, read from the npcs
	// row by InitTraining.
	TArray<int32> Skills;
	TArray<FString> TrainedPerks;
	// GiveSkill has three more slots than the camp. A creature's six
	// readable levels stay separate so granting one never recruits it.
	TArray<uint8> ExtraSkills, CreatureSkills;
	// CL-592: a new co-op class hero's starting preset skills (FEISavedUnit::StartingSkills); empty: the npcs row's.
	TArray<int32> StartingSkills;
	TArray<FString> StartingPerks;
	// The hero's spells (CampaignState hero "spells": its monster prototype's,
	// at most eight), shown on the camp's skills screen.
	TArray<FString> Spells;
	void InitTraining();
	bool HasTraining() const { return Skills.Num() == 6; }
	// The level script's GiveStrength / GiveDexterity / GiveIntelligence on
	// top of the npcs row (ei::play::Training str / dex / intel).
	int32 GrantStr = 0, GrantDex = 0, GrantInt = 0;
	// The LiA clerk's receipt (EICampGrants): the branch, role and effects already given.
	FString CampChoice;
	// Script GiveSkill(unit, skill, n) and GiveStrength / GiveDexterity /
	// GiveIntelligence(unit, n) (ei::training::scriptTrain / scriptAttribute):
	// on a party hero, then Combat.hero_stats (the pools at their fractions)
	// and the figure for a changed build. False for another unit or name.
	bool ScriptGrant(const FString& Builtin, const FString& Skill, int32 N);
	int32 ScriptGrants = 0;
	// Session "train" / "perk": raises a skill or learns a perk rank with the
	// unspent experience, then Combat.hero_stats (the attributes, attack and
	// pools at their fractions). False when it cannot.
	bool Train(bool bPerk, const FString& Target);
	int32 Trainings = 0;
	// Session "untrain" / "unperk" (TrainingRefund.unlearn_rank): lowers a
	// skill by a level or forgets a known rank no other rank requires and
	// refunds its value. "refund_training" / "reset_training"
	// (TrainingRefund.refund): every skill and ability to the npcs row's
	// starting allocation, or (full) to nothing, with their value refunded.
	// Both then apply Combat.hero_stats; false when they cannot run.
	bool Untrain(bool bPerk, const FString& Target);
	bool RefundTraining(bool bFull);
	// The npcs row's starting allocation (false without a row).
	bool StartingTraining(ei::play::Training& Out) const;

	// A party hero's equipment (CampaignState hero record: armors, weapons) and
	// the durability each piece has lost (Items "@<lost>").
	TArray<FString> Armors, Weapons;
	TArray<float> ArmorWear, WeaponWear;
	// The weapon bar's stable cells (Session.weapon_slots): Weapons keeps the
	// active weapon first for combat, the cells keep their own order.
	TArray<FString> WeaponSlots;
	// WeaponInstances parallels the active-first combat list. WeaponCellInstances keeps display order.
	TArray<FGuid> WeaponInstances, WeaponCellInstances;
	void EnsureWeaponCellInstances();
	void RestoreWeaponCellInstances(const FEISavedUnit& In);
	void AppendEquippedWeapon(const FString& Item, float Wear);
	void RemoveEquippedWeapon(int32 Index, bool bSelectCellNeighbour);
	TArray<FString> WeaponCells() const;
	int32 WeaponActiveCell() const;
	bool SelectWeaponInstance(FGuid Instance);
	// select_weapon (the weapon bar): a carried weapon becomes the active one;
	// false when the unit is blocked, dead, or the weapon is not carried or
	// already active.
	bool SelectWeapon(const FString& Item);
	int32 WeaponSelections = 0;
	// Session "equip" of a weapon: appended to the cells and the carried list
	// (the active one stays first); a fifth weapon is refused.
	bool EquipWeapon(const FString& Item);
	void GiveScriptWeapon(const FString& Item, bool bOverride);
	bool bLuaServerUnit = false;
	bool bLuaWeapons = false;
	FString LuaWeaponOverride;
	void GiveScriptArmor(const FString& Item, bool bOverride);
	bool bLuaArmor = false;
	TArray<float> LuaProtection;
	// _refresh_hero: the stats and the worn layers from Armors / Weapons (the
	// camp's dressing screen changes them). bSameGear: the pieces are the same ones (a repair changed only their
	// wear), so a figure that already shows them is kept (AUD-6cf7b87).
	void RefreshEquipment(bool bSameGear = false);
	// GameUnit.figure_complexion: the spawn build with the strength / weakness
	// and enlarge / shrink effects (ei::spells::buffComplexion).
	FVector FigureComplexion() const;
	// refresh_figure: the figure built again for its gear and build, going on
	// with its clip; the feet stay where they are while the capsule follows
	// the new height. bOwnGear: the unit's own armour and weapons (else the
	// spawn record's).
	void RebuildFigure(bool bOwnGear);
	// The armour and weapon lists the figure was last built with (null: the prototype's own look), so a
	// paperdoll of the unit dresses it the same way: an empty own list would undress an NPC.
	const TArray<FString>* ShownArmors() const { return bFigureOwnGear || (bPlayerUnit && !bPet) ? &Armors : SpawnRecord.bHasArmors ? &SpawnRecord.Armors : nullptr; }
	const TArray<FString>* ShownWeapons() const { return bFigureOwnGear || (bPlayerUnit && !bPet) ? &Weapons : SpawnRecord.bHasWeapons ? &SpawnRecord.Weapons : nullptr; }
	bool bFigureOwnGear = false;
	// The build the figure shows; figure rebuilds for a changed build.
	FVector ShownComplexion = FVector(-1.0);
	// GitHub #151: the drawn figure's yaw (world, degrees), easing toward the heading (ei::play::figureYawStep);
	// unset until the first frame, which snaps, as does a jump (a placement) or a directly controlled unit.
	float FigureYaw = 0.0f;
	bool bFigureYawSet = false;
	FVector FigureYawFrom = FVector::ZeroVector;
	void EaseFigureYaw(float DeltaSeconds, bool bSnap);
	int32 FigureRebuilds = 0;
	// Combat.equipment_weight: the load is the weight of the weapons, armour
	// and belt stacks (a belt change moves only the load).
	void RefreshLoad();
	// The spells the unit holds as spell items (its slots, 0x5307b0): a party unit's own, else its prototype's.
	int32 HeldSpellCount() const { return bPlayerUnit || !Spells.IsEmpty() ? Spells.Num() : Stats.ProtoSpells.Num(); }
	// Combat.wear_item: below 0.3 of the maximum the owner is warned; a broken
	// piece leaves the equipment for the bag ("string combat_crippled") and the
	// stats and figure are rebuilt without it (Session._on_item_worn).
	void WearArmor(const ei::play::Wear& Wear);
	void WearWeapon(float Amount);
	int32 ItemsBroken = 0, ItemsCritical = 0;
	float WearTaken = 0.0f;
	// The spawn record (template, texture, complexion, parts) for rebuilding the figure.
	FEIUnitSpawn SpawnRecord;
	// The index of the .mob record in AEIMapActor::UnitSpawns (-1: party).
	int32 SpawnIndex = -1;
	// The level script's object id (the .mob NID; party units above 2^32) and
	// the .mob name scripts look units up by (GetObjectByName).
	int64 ScriptId = 0;
	float ScriptPlacementZ = 0.0f;  // authored relative Z in metres, without capsule clearance
	FString MobName;
	// HideObject: not drawn, no collision and not seen by anyone.
	bool bScriptHidden = false;
	// UnitFog: out of the party's sight; drawn, picked and printed only when false.
	bool bFogged = false;
	// The fog's own result while a conversation shows the whole cast on this screen: peers keep it hidden (AUD-1db614d).
	bool bTalkRevealed = false;
	void SetFogged(bool bFog, bool bInTalkRevealed = false);
	// Out of the players' sight for the minimap and the guests: the fog's verdict, a talk reveal, or a zone whose fog
	// has not yet had its first pass (CL-171).
	bool FoggedForPeers() const;
	// The drawing follows the fog over ei::fog::FadeIn / FadeOut game seconds (GitHub #172): the share drawn, 1 whole.
	float FogShown = 1.0f;
	// Hidden by the fog: fogged and faded all the way out.
	bool FogDrawnOut() const { return bFogged && FogShown <= 0.0f; }
	// A dialogue shot hides this cast member (unit.gd's dialogue reason, apart from the script's and the
	// fog's; AUD-334cafd). Every write of the drawn visibility composes the three, so a script show during the shot
	// does not bring the masked actor back.
	bool bShotHidden = false;
	void SetShotHidden(bool bHide);
	// The fade's end at once (fully drawn, or hidden while fogged), for a unit whose Tick does not run.
	void SnapFogFade();
	void SetScriptHidden(bool bHide);
	// KillUnit: dies with no killer (unit.gd die(null)).
	void Kill(ei::anim::BlowSide From = ei::anim::BlowSide::None);
	// CL-970: every seat's death, in a fall already decided: the authority's Die picks it, an online autochess guest
	// takes the host's from its row.
	void DieInClip(const FString& Clip, AEIUnit* Killer = nullptr);
	void ShowStealth(float DeltaSeconds);  // the screen door of magic and the fog, a frame's step
	// CL-970: every seat's cut-off parts: what Body has lost leaves the figure, thrown when newly cut; `Before` is the
	// mask it had lost already. Returns the newly cut ones.
	int32 ShowCutParts(int32 Before);
	// CL-970, CL-972: transport of the authority's body onto a unit that does not simulate (an online autochess guest's
	// fighter): its parts as sent, shown by the two functions the authority's own unit uses. Returns the newly cut parts.
	int32 TakeDecidedBody(const TArray<float>& Health, const TArray<int32>& States);
	// The magic effects as a record holds them, and their return with all they do to the body (the maximum health, the
	// build, the stun hold): a save's, a co-op guest hero's and an online autochess guest's fighter's (CL-973, CL-983).
	void SaveEffects(TArray<FEISavedEffect>& Out) const;
	void TakeEffects(const TArray<FEISavedEffect>& In);
	// CL-974: a fallen body whole again at one share of its parts, `Health` in all; its health. A living unit's rise
	// (Rise, Respawn) and the respawn written into a departure's records.
	static float RiseBody(ei::play::Body& Risen, float MaxHealth, float Health);
	// The campaign driver's combat assistance: dies by Killer's hand, as a last blow (unit.gd die(killer)).
	void KillBy(AEIUnit* Killer);
	// PlayAnimation: the figure's clip of that name, else the ADB action.
	float PlayScriptClip(const FString& Name);
	// ei::anim::holdStoryPose: a village script's clip keeps its final pose after it ends instead of the idle one,
	// until another clip or an order (GitHub #165, #230; game.exe's command 7 / 8 with no idle command on Stop).
	FString StoryClip;
	FString LastScriptClip;  // the last PlayAnimation clip (smoke, GitHub #230)
	bool HoldStoryPose() const;
	int32 StoryPoseHolds = 0;  // frames the idle pose was kept back (smoke)
	int32 StoryIdleFrames = 0;  // frames in the idle clip after a script clip played (smoke)
	// GitHub #232: idle cycles that wrapped and picked again, and how many of those picks changed the clip.
	int32 IdleRepicks = 0, IdleChanges = 0;
	TSet<FString> IdleClipsShown;  // the standing idles played (smoke)
	float IdleCycleFrame = -1.0f;
	int32 StandClipsResumed = 0;  // GitHub #320: loads that resumed the saved idle at its frame
	bool bStoryClipSeen = false;
	// BlockUnit (GameUnit.blocked), read back by IsUnitBlocked.
	bool bScriptBlocked = false;
	// The unit's slot in UEIHostilitySubsystem (-1: not registered).
	int32 HostilityId = -1;

	// CampaignState zone snapshot / hero record (body_state, apply_body):
	// the parts' fractions are restored onto the current maxima; a dead unit
	// lies in the last key of its death clip, with no new loot or experience.
	void SaveState(FEISavedUnit& Out) const;
	void RestoreState(const FEISavedUnit& In);

	// Floating numbers of the last seconds (the HUD draws and prunes them).
	TArray<FEIFlyingNumber> FlyingNumbers;
	int32 FlyingNumbersAdded = 0;
	void AddFlyingNumber(int32 Number, uint8 Flags);

	void ApplyStats(const FEIUnitStats& InStats);

	// The six body parts (ei::play::Body); HP follows them. Empty for races
	// without a torso record (plain health).
	ei::play::Body Body;
	int32 PartsSevered = 0, LimbsThrown = 0;
	// The legs' and arms' wound factors (ei::play::woundFactor): legs scale
	// the speeds, arms the actions behind the strike delay; a leg below half
	// stops running.
	// Wounded legs slow only a walker: game.exe's stat refresh (0x524560) takes 0x524060 for movement kind 1 and 1.0
	// for any other, so the legged fliers (Ancient Curse, Shadow, Succub) keep their speed (ACC-a21dc30).
	float LegFactor() const { return Body.empty || Stats.Locomotion != 1 ? 1.0f : ei::play::woundFactor(Body, 3); }
	float ArmFactor() const { return Body.empty ? 1.0f : ei::play::woundFactor(Body, 2); }
	// ei::play::runRefusal: 2 overloaded, 1 a leg too wounded, else 0.
	int32 RunRefusal() const
	{
		return ei::play::runRefusal(Stats.MaxLoad > 0.0f && Stats.Load > Stats.MaxLoad, !Body.empty && ei::play::legsBlockRunning(Body));
	}
	// CUnit::Level 0x532d40: a party unit's level grows with its total experience (CUnitServer::Level 0x556760,
	// ei::play::unitLevel; PAR-7d9c4ba: it was always 1), any other unit's is its prototype's base_level. (The original
	// also routes script-keyed map NPCs through the experience rule: their totals are PAR-320ca30's.)
	int32 Level() const { return bPlayerUnit ? int32(ei::play::unitLevel(TotalExperience)) : Stats.BaseLevel; }
	// Smoke: gait / posture and refused-run acknowledgements.
	int32 GaitAcks = 0, PostureAcksRefused = 0, RunRefusedAcks = 0;
	bool CanRun() const
	{
		return CanRunIgnoringTerrain() && !bTerrainWalk;
	}
	bool CanRunIgnoringTerrain() const
	{
		// run_refusal (load, legs) and the stamina gate of cannot_run.
		const bool bOverloaded = Stats.MaxLoad > 0.0f && Stats.Load > Stats.MaxLoad;
		return !bOverloaded && (Body.empty || !ei::play::legsBlockRunning(Body)) && (FreeRun() || !ei::play::staminaBlocksRun(IsPartyHero(), Stats.MaxMana, Mana));
	}
	// UpdateSneak's terrain rule, once a logic tick: a unit wanting to run walks while it stands on costly
	// ground (swamp, deep water: pass cost 12000 or more), after a 5-tick grace (ACC-7fcc3b4).
	void TerrainGaitTick();
	ei::nav::TerrainGait TerrainGait;
	bool bTerrainWalk = false;
	int32 TerrainWalkTicks = 0;  // logic ticks the terrain made a wanted run walk (diagnostics, tests)
	// Script GodMode: the player's units run without the stamina gate.
	bool GodRun() const;
	bool CanHelpUp(const AEIUnit* Fallen) const;
	bool IsPartyHero() const { return bPlayerUnit && !bPet && !bScriptControlled; }
	// XpRules._party_split: a party unit living, or dead and revivable.
	bool SharesExperience() const;
	// MobScaling: a monster's health and damage while several players are connected.
	void SetCoopScale(float HealthMul, float DamageMul);
	float CoopHealthMul = 1.0f, CoopDamageMul = 1.0f;
	// GameUnit.free_running: GodRun, or with the remake option free_run a
	// party unit while the party is out of combat (no stamina gate, no drain).
	bool FreeRun() const;
	// Smoke: stamina a free run did not spend (its drain), regeneration steps of stamina_regen.
	float FreeRunSaved = 0.0f;
	int32 ContinuousRegenSteps = 0;
	// Smoke: health and stamina regenerated, stamina spent running, run stops for stamina.
	float RegenHealth = 0.0f, RegenStamina = 0.0f, StaminaSpent = 0.0f;
	int32 RegenSteps = 0, OutOfStamina = 0;
	bool IsAlive() const { return !bDead; }
	// Magic effects (GameUnit.buffs; EIUnitBuffs.cpp): name -> what it does and
	// its counter of logic ticks.
	ei::spells::Buffs Buffs;
	// UnitVitals applies Speed after the leg factor, before byte packing.
	float ScriptSpeed = 0.f;
	float ScriptScience = 0.f, ScriptTaming = 0.f;
	float ScienceValue() const { return Stats.StealValue + ScriptScience; }
	float TamingValue() const { return Stats.TameSkills + ScriptTaming; }
	std::array<float, 3> ScriptSchoolSkills{};  // elemental, sense and astral, never permanent training
	float ScriptGirth = 0.f, ScriptSize = 0.f;
	float MovementFactor() const { return FMath::Max(0.f, Stats.TuningMove * LegFactor() + ScriptSpeed); }
	float ScriptHaste = 0.f; // recomputed from active spell hooks, after the arm wound factor
	TSharedPtr<struct FEIScriptStatOps> ScriptStatOps;
	float ScriptHpRegen = 0.f, ScriptManaRegen = 0.f, ScriptRegenMul = 1.f;
	void RefreshScriptStats(bool bEquipmentRebuilt = false);
#if !UE_BUILD_SHIPPING
	void CopyScriptStatsForProbe(const AEIUnit& Source);
#endif
	float MaxHPWithoutScript() const;
	float MaxManaWithoutScript() const;
	TOptional<float> ScriptBaseHP, ScriptBaseMana;
	float ScriptHealth = 0.f, ScriptMana = 0.f;
	float HealthLimit(float Base) const;
	void SetManaLimit(float Base);
	// The magicfx visual each effect shows (by effect name): its code and
	// strength, kept for a save (CampaignState.body_state's visual strength).
	TMap<FString, TPair<FString, float>> BuffShown;
	// AUD-cdcb969: the shown effects an automatic (equipment) cast made, which play no expiry warning; saved with them.
	TSet<FString> BuffQuiet;
	// NamedWeaponRatings' cache: the weapon, whether it rates, its ratings.
	mutable FString NamedWeaponKey;
	mutable bool bNamedWeaponKnown = false, bNamedWeapon = false;
	ei::play::RatingEffects ScriptRatings;
	mutable float NamedAttack = 0.f, NamedDefence = 0.f;
	mutable int32 NamedHeldType = -1;
	// The held weapon's damage for the same named unit (ei::play::heldItemDamage); bNamedDamage: it has one.
	mutable bool bNamedDamage = false;
	mutable float NamedDamageMin = 0, NamedDamageMax = 0;
	mutable float NamedDamageTypes[7] = {};
	void AddBuff(const std::string& Name, const ei::spells::Buff& B);
	// One logic tick: the counters, then the stats of the effects left; the
	// names of those that ended.
	TArray<FString> TickBuffs();
	// The effects' factor on the maximum health now applied (refresh_max_hp).
	float BuffHpApplied = 1.0f;
	void RefreshBuffs();
	// GameUnit.actions / sense / detect / damage_mul / cannot_cast with the effects.
	float Actions() const;
	// Combined stock and script modifiers in sense order, before unit conversion.
	float ScriptSenses[4]{};
	float SenseModifier(int32 Channel) const;
	float HearingRange() const;
	float SightCm() const;
	float NightSight() const;
	float LifeSense() const;
	float LifeDetect() const;
	float HearingDetect() const;
	// GameUnit.sight_factor: the darkness (softened by the night sight) and the
	// weather on the sight.
	float SightFactor() const;
	// Combat.attack_value / defence_value at a difficulty level: a named unit
	// (a script-name id, not a party unit) holding a weapon item rates from it
	// (ei::play::namedWeaponRatings, cached per weapon); any other unit's
	// ratings x the difficulty (unnamed units). A bow or crossbow in hand (else
	// the prototype's weapon type 5 / 6) defends nothing.
	int32 AttackRating(int32 Level) const;
	int32 DefenceRating(int32 Level) const;
	bool NamedWeaponRatings(int32& OutAttack, int32& OutDefence) const;
	// 54f630: a named unit holding a weapon item strikes with the item's damage and damage factors
	// (AUD-f0e3349), else false and the prototype's stand. One rule for every seat's authority.
	bool NamedWeaponDamage(float& OutMin, float& OutMax, TArray<float>& OutTypes) const;
	// The damage range and types a blow samples (outside the Arena a named unit's held item, AUD-f0e3349, else the
	// stats); true for the held item. The blow and the unit panel both read it (PAR-274086e).
	bool BlowDamageRange(float& OutMin, float& OutMax, TArray<float>& OutTypes) const;
	// GetAttackParams (ei-rebuild combat.cpp:308-353, ScaleDamageByEffects unit_vitals.cpp:309-311): the range the
	// Attributes page shows, scaled by the damage effects (Strength, Weakness) as each blow is, at least 1.
	void ShownDamageRange(float& OutMin, float& OutMax, TArray<float>& OutTypes) const;
	// GameUnit.detect(0) with invisibility; is_invisible: none left.
	float ScriptSightDetect = 0.f, ScriptLifeDetect = 0.f, ScriptHearingDetect = 0.f;
	float ScriptSmellDetect = 0.f, ScriptSmell = 0.f;
	float SightDetect() const;
	float Smell(bool bConspicuity) const;
	bool IsInvisible() const { return SightDetect() <= 0.0f; }
	float ScriptBlowBonus = 0.f;
	TOptional<float> ScriptDamageScale, ScriptHealthScale;
	float BuffDamageMul() const { return ScriptDamageScale.IsSet() ? ScriptDamageScale.GetValue() : ei::spells::buffDamageMul(Buffs); }
	float ScaleBlowDamage(float Raw) const { return FMath::Max(1.f, (Raw + ScriptBlowBonus) * BuffDamageMul()); }
	bool bScriptStunned = false, bScriptNoCast = false;
	bool CannotCast() const { return ScriptStatOps ? bScriptNoCast : ei::spells::buffNoCast(Buffs); }
	// Unit::SetStunned's Frozen: a stun effect (the Stun spell, the teleport's arrival) holds the unit.
	bool IsStunned() const { return ScriptStatOps ? bScriptStunned : ei::spells::buffStunned(Buffs); }
	float ScriptProtection[7]{};
	float EffectProtection(int32 Type) const
	{
		return ei::spells::buffTypeProtection(Buffs, Type) + (Type >= 0 && Type < 7 ? ScriptProtection[Type] : 0.f);
	}
	// UnitVitals::protection[type].current: the natural armour of a damage type plus the effects' protection
	// (ACC-4694014). Every hit subtracts it; the difficulty factor is the caller's.
	float Protection(int32 Type) const
	{
		return (Stats.Armour.IsValidIndex(Type) ? Stats.Armour[Type] : 0.0f) + EffectProtection(Type);
	}
	// An attack, hit or death clip is playing (PlayAction).
	bool InAction() const { return ActionLeft > 0.0f; }
	bool BlocksOrderedMovement() const;
	// The exact state checks: the lock left and whether a strike or a cast holds it.
	float ActionSeconds() const { return ActionLeft; }
	bool InCombatAction() const { return bDirectCombatAction; }
	// GameUnit.action "anim:<clip>": a story or use clip, not a strike, cast or hit.
	bool InActionClip() const { return ActionLeft > 0.0f && bActionClip; }
	bool bActionClip = false;
	bool bCastClip = false;  // the action playing is a cast (vis_factor)
	bool bCastNoticed = true;  // and its spell draws notice (not school 1): the x1.5 visibility (GitHub #319)
	bool bCrossClip = false;  // the action playing is a stance cross (the lock of _update_pose, no action of its own)
	// _do_attack's _update_pose: a strike about to start crosses first, in this frame's unit tick.
	bool StandingCrossDue(float Speed) const;
	friend class FEIRegenClockSaveTest;  // CursedLands.Campaign.Save.RegenClockSurvivesLoad (AUD-b4bcf38)
	friend class FEISwingFacesTargetTest;  // CL-410
	friend class FEIReviveKneelTest;  // AUD-343a34e
	friend class FEIEnemyBarAimTest;  // AUD-faa86bb: a corpse in front of the aimed bar
	friend class FEIDeadHeroRechargeTest;  // CursedLands.Campaign.Combat.DeadHeroRecharge (AUD-39f892e)
	friend class FEIShortHitReactionTest;  // CursedLands.Campaign.Combat.ShortHitReactionFits (AUD-874d99e)
	void RestartRegenClock() { RegenClock = 0.0f; }  // the exact state checks: their t = 0
	void HoldRegenClock(float Seconds) { RegenClock = -Seconds; }  // the UI state shots: no step during the shot
	// Outside the active set (UEIObjectActivity): nothing ticks until woken.
	bool bActivityFrozen = false;
	// A party unit during Session._simulate_absence: not placed yet (EIAbsence.cpp).
	bool bAbsent = false;
	void StandWhileFrozen();
	// PlayAction in two steps, for a strike that must know its clip's hit frame first.
	// A death's clip follows the side of the last blow (CL-969).
	FString PickActionClip(const FString& Action, ei::anim::BlowSide From = ei::anim::BlowSide::None) const;
	// The side of this unit an attacker stands on (0x5518f0); None without one.
	ei::anim::BlowSide BlowSideOf(const AEIUnit* Attacker) const;
	float PlayPickedAction(const FString& Clip, const FString& Action);
	// UEIGridNav moves this unit (CharacterMovement stands idle, except under direct control).
	bool bGridMotored = false;
	// GameUnit._move_base: the speed byte x the factor byte of tuning_move x the legs.
	double GridMoveBase(bool bForTurn) const;
	int32 ElectricalHits = 0;
	// The clip's lock is at least / at most this long (unit.gd max(len, 0.6), min(hit, 0.6)).
	void HoldActionAtLeast(float Seconds) { ActionLeft = FMath::Max(ActionLeft, Seconds); }
	void HoldActionAtMost(float Seconds) { ActionLeft = FMath::Min(ActionLeft, Seconds); }
	// Direct steering can run beneath attack/cast clips. Other committed
	// actions retain their movement lock (unit.gd _step_direct_steering).
	float DirectSteeringScale() const;
	// GameUnit.heal: health back (a body shares it by lethality); returns what it restored.
	float Heal(float Amount);
	// Spells.known_usable: one of a party hero's first eight spells that its
	// training can use (ei::spells::usableBy).
	bool CanUseSpell(const FString& Spell) const;
	// Spells.unmet: "<school>: <have> of <need> needed." and the same for stamina,
	// joined by spaces; empty when nothing is missing.
	FString SpellLack(const FString& Spell) const;
	std::vector<ei::unitview::SpellNeed> SpellNeeds(const FString& Spell) const;
	// The same text from needs a seat holds (the host's unit or a guest's view of it), in the reader's language.
	static FString SpellNeedsText(const UObject* Context, const std::vector<ei::unitview::SpellNeed>& Needs);
	// GameCombat.record_hit: a hit without an attacker (the tornado's): it lands when
	// ToHit reaches the unit's defence, through the natural and worn armour of the
	// part's group, with wear. Returns the damage dealt (0 when it missed).
	float LogicHit(const std::array<float, 7>& Types, float ToHit, float Damage, int32 Part);
	// PAR-78ab684: the mission script's InflictDamage record (game.exe 4b6760 case 0x44): an electrical hit (type 5,
	// weight 1) with attack roll 100 on hit location 1, so lightning protection, worn layers and armour wear apply
	// to it as to any typed hit. Returns the damage dealt.
	float ScriptDamage(float Amount)
	{
		std::array<float, 7> Electrical{};
		Electrical[5] = 1.0f;
		return LogicHit(Electrical, 100.0f, Amount, 1);
	}
	// _cast_clip: plays the cast clip, else the attack clip; its length, and the
	// ADB record's frames and hit frame (-1 both without a hit frame).
	// bNoticed: the spell draws notice (ei::spells::castNoticed), so the caster is seen x1.5 while it casts.
	float PlayCast(int32& OutFrames, int32& OutHitFrame, bool bNoticed = true);
	// CL-652, game.exe RunTick 0x552300: a move order given while a cast clip runs ends it at once (EndOrder(1),
	// state Stopped); the cast's end 0x54ee10 never runs, so its pending spell is dropped unpaid. True if one ran.
	bool AbortCast();
	// _cast_anim: the clip stands on its hit frame (at half the clip without
	// one) for HoldTicks, and the unit's actions wait max(the clip (at least
	// 0.6 s) + the hold, FireSeconds).
	void HoldCast(int32 HoldTicks, float FireSeconds, float ClipSeconds, int32 HitFrame);
	// A saved cast's hit-frame hold back, after RestoreActionPhase put its clip back (AUD-b8886c6).
	void RestoreCastHold(float At, float Left);
	// A flier (race locomotion 2) with a hold keeps the clip it was playing and starts the cast clip HoldTicks late,
	// playing it through (the original's queue [no clip, C - L ticks][clip, L ticks]; AUD-fcbf18c). A saved wait back:
	void RestoreCastDelay(const FString& Clip, float Left);
	bool CastDelaying() const { return CastPreLeft >= 0.0f; }
	float CastDelaySeconds() const { return FMath::Max(CastPreLeft, 0.0f); }
	int32 CastDelays = 0, CastDelaysDone = 0;
	int32 CastsAborted = 0;  // CL-652: casts a move order cut (AbortCast)
	bool CastHolding() const { return CastHoldAt >= 0.0f; }
	float CastHoldSeconds() const { return CastHoldLeft; }
	int32 CastHolds = 0, CastHoldsDone = 0;

	// Plays the ADB's clip for "attack", "hit" or "death" (combat state) once;
	// returns its length in seconds (0 when the figure has none).
	float PlayAction(const FString& Action);

	// Damage arrives through the actor damage pipeline: AEIUnitAI sends each blow
	// that lands as an FPointDamageEvent whose HitInfo.Item is the struck part.
	virtual float TakeDamage(float Damage, const FDamageEvent& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

	void SetSide(int32 InSide);
	virtual FGenericTeamId GetGenericTeamId() const override;
	virtual ETeamAttitude::Type GetTeamAttitudeTowards(const AActor& Other) const override;
	int32 RelationToSide(int32 OtherSide) const;
	ETeamAttitude::Type AttitudeToSide(int32 OtherSide) const;

	// Shown by the player controller.
	void SetSelected(bool bSelected);
	bool IsSelected() const { return bIsSelected; }
	bool IsRedOnMinimap(const AEIUnit* Observer, const FString& Zone) const;

	// Orders the AI controller to go to a ground point (UE units).
	void MoveTo(const FVector& Goal, bool bRun, TSharedPtr<const FEIGroupMove> Group = {});

	// Body radius in cm (unit.gd figure_radius / body_radius).
	float BodyRadius() const;
	// GameUnit.use_radius (m): the figure radius + 0.05 (a hit roll's target size).
	float UseRadius() const;
	// ParticleFx unit_point / bone_size for a bone selector (BONES: 1, 2 head,
	// 3 / 4 the arms, 5 / 6 the legs, 7 the body), falling back to the body
	// (radius 0: the requested part is absent).
	bool BonePoint(int32 Bone, FVector& OutLocation, float* OutRadiusM = nullptr) const;
	// ParticleFx.cast_point: where its spells start, the rig's own part
	// (CAST_PARTS: a dragon's snout, a toad's jaw, a staff's tip ...), else
	// its point 0.
	bool CastPoint(FVector& OutLocation) const;
	// The hit's blood (ParticleFx.blood): the race's type, from the part's bone.
	void SprayBlood(int32 Part, float LostFraction);
	// A drawn part's pivot and its FIG extents (EI x, y maxima, metres).
	bool PartPoint(const TCHAR* Name, FVector& OutLocation, FVector2D* OutExtentM = nullptr) const;
	int32 BloodSprays = 0;

	virtual void Tick(float DeltaSeconds) override;

	// The new skills, perks and unspent experience, then Combat.hero_stats
	// (also a party record's CopyStats, AEIPlayGameMode::ApplyRecord).
	void ApplyTraining(const ei::play::Training& T, float Exp);
	void RefitTraining();  // the attributes, limits and pools of the training it has now

	// Remake option "revive" (GameUnit.rise, EIRevive.cpp): a dead party member
	// gets up with `Total` health: every part not missing whole again at one
	// fraction (ei::play::riseBody; severed limbs back), its effects gone,
	// movement, collision, AI and sight back, the getting-up clip (cross
	// lie -> neutral); a companion's adeadn<N> back to 0.
	void Rise(float Total);
	void Respawn();
	int32 Rises = 0;
	double RisenAt = -1.0;  // world seconds
	float RiseHp = 0.0f;  // the health it got up with
	float RiseFraction = 0.0f;  // and its parts' share then
	FString LastRiseClip;

private:
	void Die(AEIUnit* Killer, ei::anim::BlowSide From = ei::anim::BlowSide::None);
	void RiseWithHealth(TOptional<float> Total);
	// The corpse: movement, collision, AI and perception off, the death clip held.
	void EnterDeath(bool bHoldEnd, const FString& Clip);
	// GroundMarks.pool once the death clip has ended (saved while pending).
	FTimerHandle PoolTimer;
	void LayPool();
	// The speeds at the legs' current wound factor.
	void RefreshSpeeds();
	// The worn piece or held weapon `List[Index]` loses Amount; true when it broke.
	bool WearItem(TArray<FString>& List, TArray<float>& Lost, int32 Index, float Amount, bool bWeapon);
	void WeaponSpellAt(AEIUnit* Target, int32 Index);
	TArray<int32> WeaponCellIndices() const;
	bool SelectWeaponAt(int32 Index);
	void MoveWeaponToHand(int32 Index);
	void RefreshScriptWeapon();
	// XpRules.on_kill: a party member's kill gives the prototype's experience
	// to the party's living units in equal shares.
	void AwardKill(AEIUnit* Killer);
	void AwardExperience(float Amount);
	FEISavedPetXp PetXp;
	float ExperiencePool(bool bMana) const;
	float ClaimChallengeReward(AEIUnit* Killer);
	bool FinishFigure();

	// The standing clips: ADB picks in the standing state (cidle / cwalk / crun
	// by name when the template has none).
	FString IdleClip, WalkClip, RunClip;
	FString BaseIdleClip, BaseWalkClip, BaseRunClip;
	// The start clip playing before the gait cycle (empty: none), for the run or the walk; the gait has begun
	// since the unit last stood still for a moment.
	FString MoveStartClip;
	bool bMoveStartRun = false, bGaitBegun = false;
	float StillSeconds = 0.0f;
	FString MoveStartFor(bool bRun);
	// _update_pose standing: ST_NEUTRAL (relaxed) or ST_ATTACK (alert or no
	// relaxed clips); a change while idle plays the neutral <-> attack cross.
	uint32 StandState = ei::anim::ST_ATTACK;
	int32 StandWeaponBit = -1;
	// _update_pose limp: the move cycles' modifier on a wounded leg (figures
	// with relaxed clips; ei::play::limpModifier).
	int32 Limp = 0;
	bool bHasNeutral = false;
	bool bStandSnap = true;  // a new figure takes its state at once, no cross
	void RefreshStandingClips();
	// unit.gd:533 village_idle_clip, once the zone is known: a figure spawned before the day cycle starts is told then.
public:
	void RefreshVillageIdle();
	const FString& VillageIdle() const { return VillageIdleClip; }
	// unit_model.gd begin_dialogue: the speaker's special (#animation, else speaking) or a listening one while the
	// conversation lasts; the lips move while speaking with lips. A special that ends gives way to a listening one
	// (_resume_dialogue_pose); movement and actions still come first. True when the unit is animated or speaking.
	bool BeginDialogue(bool bSpeaking, int32 Special);
	void SetSpeaking(bool bOn);
	void EndDialogue();
	bool InDialogue() const { return bDialogueActive; }
	const FString& DialogueClip() const { return DialogueClipName; }
	int32 DialogueResumes = 0;
private:
	FString PickDialogueClip(bool bSpeaking, int32 Special) const;
	void ResumeDialoguePose();
	bool bDialogueActive = false;
	FString DialogueClipName;
public:
private:
	FString VillageIdleClip;
	// Returns true while the standing cross clip plays.
	bool UpdateStanding(float Speed);
	bool PlayStandingCross(uint32 Old, uint32 Want, int32 WeaponBit, float Speed);
	// The stance changed while the unit was about to walk, and it has not set off yet:
	// if it stays where it is after all, it still crosses (_set_action idle, _update_pose).
	bool bCrossDeferred = false;
	uint32 CrossDeferredFrom = 0;
	TArray<FString> PocketItems;
	bool bPocketsRolled = false;
	float RegenClock = 0.0f;
	bool bRanLastTick = false;
public:
	/** unit.gd _tick's stamina of a run: before the unit's step, so its AI tick spends it. */
	void SpendRunStamina(float DeltaSeconds);
private:
	friend class FEIDirectSteerStaminaTest;  // CursedLands.Campaign.Stamina.SteeringIntoWallNotIdle (AUD-9411666)
	friend class FEIRegenBeforeDrainTest;  // CursedLands.Campaign.Stamina.RecoveryBeforeDrain (AUD-e061c23)
	friend class FEIScriptCorpseVisibleTest;  // CursedLands.Campaign.Script.IsUnitVisibleSeenCorpse (AUD-0bd6cae)
	friend class FEITrapTickLiveTargetsTest;  // CursedLands.Campaign.Traps.LiveTargetsAndPresence (AUD-4c1936a)
	bool bRelaxDue = false;
	TOptional<bool> DirectSavedOrientation;
	// GameUnit._regenerate and the run's stamina drain.
	void Regenerate(float DeltaSeconds);
	// Whether this unit's enchanted weapons and armour cast their spells (and recharge).
	bool UsesItemSpells() const;
public:
	// The periodic vitals recovery (_regenerate's pulse). A unit driven by AEIUnitAI runs it from the controller's
	// tick before the run drain, as unit.gd _tick recovers before draining (Port audit AUD-e061c23: the pawn's later
	// tick let the drain exhaust a unit its due recovery would have kept going).
	void RegenPulse(float DeltaSeconds);
private:
	// The clips of the current stance (ADB picks in its state); standing uses the clips above.
	FString StanceIdle, StanceMove;
	void RefreshStanceClips();
	// _update_pose / unit_model.gd cross: the stance change clip from the old
	// posture's ADB state to the new one, played once before the new posture.
	// Standing is the attack state while the unit has a target (alert), else
	// the relaxed (neutral) state when the race has one. While moving, the
	// path is held for the clip (the remake cuts it and re-plans after); an
	// attacking unit changes without a clip.
	void PlayCross(int32 OldStance);
	int32 PendingCrossFrom = INDEX_NONE;
	// The world time the playing stance cross began at and the stance it leaves (GitHub #256): one begun at this
	// time has shown no frame yet (an order in a pause), and a later stance order replaces it.
	double CrossStartedAt = -1.0;
	int32 CrossLeftStance = INDEX_NONE;
	bool bCrossHeld = false;
	bool bIsSelected = false;
	bool bDead = false;
	void StartActionLock(float Seconds);
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICampaignDeferredMoveTest;
	friend class FEIRecoveryOrderTest;
	friend class FEIStandStateReloadTest;  // CursedLands.Campaign.Save.StandingPoseSurvivesLoad (GitHub #320)
	friend class FEICoopOneStripCellsTest;  // CursedLands.Coop.Architecture.OneStripCells: a fallen unit's strip (CL-463)
	friend class FEICoopOnePadPageStateTest;  // CursedLands.Coop.Architecture.OnePadPageState: a fallen companion (CL-470)
#endif
	FAIRequestID MovingHitMove;
	// A human's hit while it moves (0x547890 param_4): its moving-hit clip plays and the steer goes on (CL-223).
	bool bMovingHit = false;
	bool HitWhileMoving() const;
	float ActionLeft = 0.0f;
	float ActionSeen = 0.0f;  // the lock this unit's last tick left: one set since then first counts down next tick
	bool bDirectCombatAction = false;
	bool bDirectLastTick = false;
	void UpdateDirectFigure(bool bDirect);
	float CastHoldAt = -1.0f, CastHoldLeft = 0.0f;
	// The flier's late cast clip and its wait; the clip it was playing when the cast began (PlayCast).
	FString CastPreClip, CastBeforeClip;
	float CastPreLeft = -1.0f, CastBeforeTime = 0.0f, CastBeforeRate = 1.0f;
	TWeakObjectPtr<AEIMapActor> Map;
};

// unit.gd pos for any actor: a lever, a corpse's actor or a pawn that is no unit stands where its actor does.
inline FVector EILogicAt(const AActor* A)
{
	const AEIUnit* Unit = Cast<AEIUnit>(A);
	return Unit ? Unit->LogicLocation() : A->GetActorLocation();
}

