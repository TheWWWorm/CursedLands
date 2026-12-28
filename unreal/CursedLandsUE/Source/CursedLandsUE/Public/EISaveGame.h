#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "EIGameData.h"
#include "EIFieldLog.h"
#include "EISaveGame.generated.h"

// One unit of the zone snapshot (CampaignState zone "units" / hero record):
// position, health, side, the body parts (body_state: cur / max and state),
// what the body carries, and for party heroes the experience and equipment.
// A side quest's recorded objectives (vm.gd qobjs, saved with the zone):
// each objective's builtin, its arguments and whether it was met, the
// registration closed, the quest finished and the objective under way.
// CL-730: a side quest overlay whose unit records a saved zone's rows hold (ei::savedlayout::QuestOverlay).
USTRUCT()
struct FEISavedQuestOverlay
{
	GENERATED_BODY()
	UPROPERTY() FString Id;
	UPROPERTY() int32 AfterMobs = 0;   // saved AddMob files whose unit records come first
	UPROPERTY() bool bMovedIds = true; // CL-729's fresh ids apply to its units
};

USTRUCT()
struct FEISavedGlance
{
	GENERATED_BODY()
	UPROPERTY() float Yaw = 0.0f;
	UPROPERTY() float Hold = 0.0f;
	UPROPERTY() float TurnRate = 0.0f;
	UPROPERTY() bool bRest = false;
};

USTRUCT()
struct FEISavedQuest
{
	GENERATED_BODY()

	UPROPERTY() FString Id;
	UPROPERTY() TArray<FString> Kinds;
	UPROPERTY() TArray<FString> Args;
	UPROPERTY() TArray<float> Args2;
	UPROPERTY() TArray<bool> Done;
	UPROPERTY() bool bDefined = false;
	UPROPERTY() bool bFinished = false;
	UPROPERTY() int32 Cur = 0;
};

// The running level script (ei::script::VM::SavedState, vm.gd save_state):
// a value, a frame of a thread, an instance and an area shape.
USTRUCT()
struct FEIScriptValue
{
	GENERATED_BODY()

	UPROPERTY() uint8 Kind = 0;  // ei::script::Value::Kind
	UPROPERTY() float Num = 0.0f;
	UPROPERTY() FString Str;
	UPROPERTY() int64 Obj = 0;
	UPROPERTY() TArray<int64> Group;
};

// Persistent WorldScript presentation commands (zone replay.fx), no live UObject pointers.
USTRUCT()
struct FEISavedScriptFxCommand
{
	GENERATED_BODY()
	// Current EI position (carrier offset for attached sources) on new replay.
	UPROPERTY() int32 MoveLeft = -1;
	UPROPERTY() FVector3f MoveAt = FVector3f::ZeroVector;
	UPROPERTY() FString Name;
	UPROPERTY() int32 Id = 0;
	UPROPERTY() TArray<FEIScriptValue> Args;
};

USTRUCT()
struct FEIScriptFrame
{
	GENERATED_BODY()

	UPROPERTY() int32 I = 0;
	UPROPERTY() bool bLoop = false;
	UPROPERTY() FString ForVar;
	UPROPERTY() TArray<int64> Items;
	UPROPERTY() int32 K = 0;
	UPROPERTY() uint64 At = 0;  // ei::script::VM::SavedFrame::at (AUD-f673bac); 0 in an older save
};

// vm.gd story_orders: a script's unit order under way (MoveToPoint, RotateTo, PlayAnimation,
// Attack, Follow), so SleepUntilIdle waits for it after a load as it would have before.
USTRUCT()
struct FEISavedScriptStep
{
	GENERATED_BODY()

	UPROPERTY() bool bTurn = false;
	UPROPERTY() float Yaw = 0.0f;
	UPROPERTY() float Left = -1.0f;
	UPROPERTY() FString Clip;
	// Imported Godot commands use the same queue. Zero keeps the original turn/clip format.
	UPROPERTY() uint8 ImportedCommand = 0;
	UPROPERTY() int64 Target = 0;
	UPROPERTY() FVector Point = FVector::ZeroVector;  // Unreal XY; Z resolved on dispatch
	UPROPERTY() bool bRun = false;
	UPROPERTY() FString Spell;
};

USTRUCT()
struct FEISavedScriptOrder
{
	GENERATED_BODY()

	UPROPERTY() int64 Unit = 0;     // script id
	UPROPERTY() int32 State = 0;
	UPROPERTY() bool bRun = false;
	UPROPERTY() bool bMoving = false;  // a MoveToPoint still walking: its goal is ordered again
	UPROPERTY() FVector Goal = FVector::ZeroVector;
	UPROPERTY() bool bGoalRuns = false;
	UPROPERTY() int64 Target = 0;   // script id, 0 none
	UPROPERTY() TArray<FEISavedScriptStep> Steps;
};

USTRUCT()
struct FEIScriptThread
{
	GENERATED_BODY()

	UPROPERTY() FString Name;
	UPROPERTY() FString Source;
	// Absent in older saves; meaningful only for recognized official LiA scripts.
	UPROPERTY() bool bSourceKnown = false;
	UPROPERTY() TMap<FString, FEIScriptValue> Locals;
	UPROPERTY() bool bKilled = false;
	UPROPERTY() bool bSleeping = false;
	UPROPERTY() bool bWaiting = false;
	UPROPERTY() int32 BlockIndex = -1;
	UPROPERTY() int32 SleepTicks = 0;
	UPROPERTY() int32 Owner = -1;
	UPROPERTY() double WaitLeft = 0.0;
	UPROPERTY() double PollLeft = 0.0;
	UPROPERTY() int64 WaitUnit = 0;
	UPROPERTY() TArray<FEIScriptFrame> Frames;
};

USTRUCT()
struct FEIScriptArea
{
	GENERATED_BODY()

	UPROPERTY() int32 Id = 0;
	UPROPERTY() bool bRound = false;
	UPROPERTY() float A = 0.0f;
	UPROPERTY() float B = 0.0f;
	UPROPERTY() float C = 0.0f;
	UPROPERTY() float D = 0.0f;
};

// Moved/removed script scenery. Absent flags retain old authored scenes.
USTRUCT()
struct FEISavedScriptObject
{
	GENERATED_BODY()
	UPROPERTY() int64 Nid = 0;
	UPROPERTY() bool bRemoved = false;
	// HideObject on scenery, from a Godot save (zone "objs" 1).
	UPROPERTY() bool bImportHidden = false;
	UPROPERTY() bool bHasPosition = false;
	UPROPERTY() FVector Position = FVector::ZeroVector;
};

// A lever (CampaignState levers): its state, figure pose, permission and optional motion.
USTRUCT()
struct FEISavedLever
{
	GENERATED_BODY()

	UPROPERTY() int64 Nid = 0;
	UPROPERTY() int32 State = 0;
	UPROPERTY() float T = 0.0f;
	UPROPERTY() bool bEnabled = true;
	// A legacy Godot row (no use_v marker): bEnabled is resolved against the mechanism on restore (AUD-5b3fb82).
	UPROPERTY() bool bLegacyUse = false;
	// LEVER_SCIENCE_STATS as SetScience last left them ([flags, id, value]).
	UPROPERTY() TArray<int32> Science;

	// Older native archives have no motion fields and retain their settled pose.
	static constexpr uint8 OrdinaryMotion = 1;
	static constexpr uint8 FastMotion = 2;
	UPROPERTY() uint8 MotionKind = 0;
	UPROPERTY() float MotionFrom = 0.0f;
	UPROPERTY() float MotionTarget = 0.0f;
	UPROPERTY() float MotionTicks = 0.0f;
	UPROPERTY() float MotionElapsed = 0.0f;
	UPROPERTY() float MotionPhysical = 0.0f;
	UPROPERTY() int32 MotionFastTotal = 0;
	// CL-517: the switches the host's lever sounded (AEILever::SwitchSounds), a guest's sound cue.
	UPROPERTY() int32 SwitchSounds = 0;
};

// A zone visited before (CampaignState.zones): its snapshot, a UEISaveGame
// serialized with UGameplayStatics::SaveGameToMemory.
USTRUCT()
struct FEISavedZone
{
	GENERATED_BODY()
	UPROPERTY() FString Id;
	UPROPERTY() TArray<uint8> Bytes;
};

// CampaignState.island_returns (remake): where a voluntary trip off an island
// left from (its zone, entrance, and each party unit's spot by name and
// facing, EI metres); a return trip there stands the party on them again.
USTRUCT()
struct FEIIslandPose
{
	GENERATED_BODY()
	UPROPERTY() FString Unit;
	UPROPERTY() FVector2D Pos = FVector2D::ZeroVector;
	UPROPERTY() float Facing = 0.0f;
	// AUD-1e4d065: the member's stable identity (session.gd keeps actor references): a mercenary's number, a pet's
	// id. A name only (older records, the hero) falls back to the I-th spot of that name.
	UPROPERTY() int32 Merc = -1;
	UPROPERTY() FGuid Pet;
};

USTRUCT()
struct FEIIslandReturn
{
	GENERATED_BODY()
	UPROPERTY() FString Allod;
	UPROPERTY() FString Zone;
	UPROPERTY() int32 Entrance = 0;
	UPROPERTY() TArray<FEIIslandPose> Poses;
};

// A magic trap (traps.gd save_state): ActivateTrap's flag, the countdown and
// the map loader's enemy mask.
USTRUCT()
struct FEISavedTrap
{
	GENERATED_BODY()

	UPROPERTY() int64 Nid = 0;
	UPROPERTY() bool bActive = true;
	UPROPERTY() int32 Timer = 0;
	UPROPERTY() int32 Mask = 0;
	// False for an imported older Godot row without a mask: Restore keeps the map's authored mask (AUD-0733951).
	UPROPERTY() bool bHasMask = true;
	// An on-entry trap's units already cast at, by script id: the original saves the list with the trap (0x52b070,
	// read by 0x52adc0 / 0x52ae80; AUD-c224519). Empty in an older save: the occupants count as new.
	UPROPERTY() TArray<int64> Seen;
};

// A trader's record (Shops.blank, CampaignState "shops"): its goods in the
// order they were added with their counts, the restock flag, the prototypes
// sold to it ("<table> <name>") and whether the Gipath runes were added.
USTRUCT()
struct FEIShopRecord
{
	GENERATED_BODY()

	UPROPERTY() TArray<FString> Goods;
	UPROPERTY() TArray<int32> Counts;
	UPROPERTY() TArray<FString> Sold;
	UPROPERTY() bool bRestock = true;
	UPROPERTY() bool bGipatInfusions = false;
};

// A death pool (CorpsePools pool recipe, ei::marks::PoolRecord): it outlives
// the body and comes back at its age. Position in EI metres.
USTRUCT()
struct FEISavedPool
{
	GENERATED_BODY()

	UPROPERTY() float X = 0.0f;
	UPROPERTY() float Y = 0.0f;
	UPROPERTY() float R = 0.0f;
	UPROPERTY() int32 Life = 0;
	UPROPERTY() int32 Fade = 0;
	UPROPERTY() float Alpha = 0.0f;
	UPROPERTY() int32 Code = 0;
	UPROPERTY() int32 Turn = 0;
	UPROPERTY() float Angle = 0.0f;
	UPROPERTY() int32 Age = 0;
};

// A unit's suspected point (CorpsePools "suspicion" row, ei::play::SavedSuspicion):
// EI metres, the ages of its start and last change in logic ticks, the glances left.
USTRUCT()
struct FEISavedSuspicion
{
	GENERATED_BODY()

	UPROPERTY() bool bHas = false;
	UPROPERTY() bool bActive = false;
	UPROPERTY() bool bBusy = false;
	UPROPERTY() FVector2D Pos = FVector2D::ZeroVector;
	UPROPERTY() FVector2D Dest = FVector2D::ZeroVector;
	UPROPERTY() float L0 = 0.0f;
	UPROPERTY() float Delta = -2.0f;
	UPROPERTY() float M = 0.0f;
	UPROPERTY() int32 Age0 = 0;
	UPROPERTY() int32 AgeLast = 0;
	UPROPERTY() TArray<float> LookYaw;
	UPROPERTY() TArray<int32> LookTicks;
	// row.investigation_order: 0 an old save (it walks), 1 none, 2 the walk, 3 the glance with what is left of it.
	UPROPERTY() uint8 OrderKind = 0;
	UPROPERTY() float GlanceYaw = 0.0f;
	UPROPERTY() float GlanceLeft = 0.0f;
	// CorpseWatcher (corpse_pools.gd _save_investigation): the point is a
	// queued body's investigation; the bodies still queued and those already
	// seen, by spawn index (saved with or without a suspected point).
	UPROPERTY() bool bCorpse = false;
	UPROPERTY() TArray<int32> PendingCorpses;
	UPROPERTY() TArray<int32> SeenCorpses;
};

// A magic effect (CampaignState.body_state "magic", the original's 0x14-byte
// effect entries): ei::spells::Buff with its logic ticks left, and the
// magicfx visual it shows (its code and strength; K < 0: none).
USTRUCT()
struct FEISavedEffect
{
	GENERATED_BODY()

	UPROPERTY() FString Name;
	UPROPERTY() int32 Ticks = 0;
	UPROPERTY() float DmgMul = 1.0f;
	UPROPERTY() float HpMul = 1.0f;
	UPROPERTY() float ActionsAdd = 0.0f;
	UPROPERTY() float RegenMul = 1.0f;
	UPROPERTY() float Armor = 0.0f;
	UPROPERTY() FString Resist;
	UPROPERTY() bool bNoCast = false;
	UPROPERTY() int32 Sense = -1;
	UPROPERTY() float SenseAdd = 0.0f;
	UPROPERTY() int32 Detect = -1;
	UPROPERTY() float DetectAdd = 0.0f;
	UPROPERTY() FString Code;
	UPROPERTY() float K = -1.0f;
	// The copy's MapEffect value and strength and the stun flag (ACC-3b3fc42, ACC-99c04d2). Every live copy of a
	// kind is saved as its own entry under the kind's name; older saves hold one entry per kind.
	UPROPERTY() float Value = 0.0f;
	UPROPERTY() float Strength = 0.0f;
	UPROPERTY() bool bStun = false;
	// From an automatic cast: no expiry warning after loading (AUD-cdcb969).
	UPROPERTY() bool bQuiet = false;
	// The copy's own end flag (ei::spells::Buff::ending, PAR-040ab49).
	UPROPERTY() bool bEnding = false;
};

// Patrol data shared by map records and routes built at runtime.
USTRUCT(BlueprintType)
struct FEIGlance
{
	GENERATED_BODY()

	static FEIGlance FromPatrol(float Angle, float WaitTicks, float RadiansPerTick, bool bStop = false)
	{
		// EI y is UE -y. A patrol think is 55 ms.
		return {-FMath::RadiansToDegrees(Angle), WaitTicks * 0.055f, FMath::RadiansToDegrees(RadiansPerTick) / 0.055f, bStop};
	}

	UPROPERTY(BlueprintReadOnly) float Yaw = 0.0f;       // degrees, UE
	UPROPERTY(BlueprintReadOnly) float Hold = 0.0f;      // seconds
	UPROPERTY(BlueprintReadOnly) float TurnRate = 0.0f;  // degrees per second; 0: the unit's own
	UPROPERTY(BlueprintReadOnly) bool bRest = false;
};

// One point of a patrol route (ei::play::patrolRoute), on the ground.
USTRUCT(BlueprintType)
struct FEIPatrolPoint
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly) TArray<FEIGlance> Glances;
};

USTRUCT()
struct FEISavedNpcBehavior
{
	GENERATED_BODY()

	// Optional overrides. Old saves keep the map's authored behavior.
	UPROPERTY() bool bCalm = false;
	UPROPERTY() int32 Model = 0;
	UPROPERTY() FVector Home = FVector::ZeroVector;
	UPROPERTY() float Radius = -1.0f;
	UPROPERTY() float Stay = -1.0f;
	UPROPERTY() bool bKeepAuthoredRoute = false;
	UPROPERTY() TArray<FEIPatrolPoint> PatrolRoute;
	UPROPERTY() int64 FollowTarget = 0;  // script identity after all actors are restored
	UPROPERTY() bool bFollowParty = false;
	UPROPERTY() bool bNoMotivation = false;
	UPROPERTY() bool bMotivations = false;
	UPROPERTY() bool bFight = false;
	UPROPERTY() bool bSuspicion = false;
	UPROPERTY() bool bCorpse = false;
	UPROPERTY() int32 Fear = -1;
	UPROPERTY() bool bRevenge = false;
	UPROPERTY() bool bPlayer = false;
};

// Godot's optional xp_stats holds its own inputs to the XP calculation.
// They stay independent of the creature's prototype and authored MOB stats.
USTRUCT()
struct FEISavedPetXp
{
	GENERATED_BODY()

	UPROPERTY() bool bPresent = false;
	UPROPERTY() float Strength = 25.0f;
	UPROPERTY() float Dexterity = 25.0f;
	UPROPERTY() float Intelligence = 25.0f;
	UPROPERTY() float HealthPerk = 0.0f;
	UPROPERTY() float ManaPerk = 0.0f;
};

// Free aim can choose its target at contact while retaining the weapon
// that supplied the attack clip and damage.
USTRUCT()
struct FEISavedDirectWeapon
{
	GENERATED_BODY()

	UPROPERTY() bool bPresent = false;
	UPROPERTY() bool bRanged = false;
	UPROPERTY() FGuid Instance;
	UPROPERTY() float DamageMin = 0.0f;
	UPROPERTY() float DamageMax = 0.0f;
	UPROPERTY() TArray<float> DamageTypes;
	UPROPERTY() float Reach = 0.0f;
	UPROPERTY() float Range = 0.0f;
	UPROPERTY() int32 AttackRating = 0;
	UPROPERTY() float HitRandom = 0.0f;
	UPROPERTY() float BackstabPerk = 0.0f;

	bool IsValid() const;
};

// CL-971: what the authority's unit is worth now, scripted changes included, for the camp and inventory of every seat
// (EICharacterView::ShowSheet). A character document for a guest carries it; a save does not (bSet stays false).
USTRUCT()
struct FEICharacterSheet
{
	GENERATED_BODY()

	UPROPERTY() bool bSet = false;
	UPROPERTY() float Str = 0.0f;
	UPROPERTY() float Dex = 0.0f;
	UPROPERTY() float Intel = 0.0f;
	UPROPERTY() float Actions = 0.0f;
	UPROPERTY() float Load = 0.0f;
	UPROPERTY() float MaxLoad = 0.0f;
	UPROPERTY() float MaxHP = 0.0f;
	UPROPERTY() float MaxMana = 0.0f;
	UPROPERTY() float ToHit = 0.0f;
	UPROPERTY() float Parry = 0.0f;
	UPROPERTY() float DamageMin = 0.0f;
	UPROPERTY() float DamageMax = 0.0f;
	UPROPERTY() TArray<float> DamageTypes;
	UPROPERTY() TArray<float> Knowledge;
	UPROPERTY() TArray<FEIWornLayers> Worn;
	UPROPERTY() TArray<float> SchoolSkills;  // a script's elemental, sense and astral
};

USTRUCT()
struct FEISavedUnit
{
	GENERATED_BODY()

	// Optional tagged script identity; absent in legacy version1 saves.
	// Spawn descriptor links ONLY the existing map-record slot, never replaces it.
	UPROPERTY() bool bHasScriptIdentity = false;
	UPROPERTY() int64 ScriptIdentity = 0;
	UPROPERTY() int32 ScriptIdentitySpawnIndex = -1;
	// False when the unit left the world (a looted body: zone "looted" / "removed").
	UPROPERTY() bool bPresent = true;
	// A record written by the Godot save import (EIGodotImport.cpp): the map's own unit it left
	// alone, a Location holding only x and y (the ground under it, plus ImportPlacement in metres,
	// is known at the load), a waiting record with no spot, and the pools left to work out.
	UPROPERTY() bool bImportUntouched = false;
	UPROPERTY() bool bImportGround = false;
	UPROPERTY() bool bImportNoPosition = false;
	UPROPERTY() bool bImportPools = false;
	UPROPERTY() float ImportPlacement = 0.0f;
	// HideObject on this unit (zone "units" row 4).
	UPROPERTY() bool bScriptHidden = false;
	// BlockUnit (GameUnit.blocked): the original's unit writer streams the flag word that holds it.
	// A Scenario line's hold is not kept; it ends with the line.
	UPROPERTY() bool bScriptBlocked = false;
	// A Godot save's script-set behaviour (vm.gd _save_script_ai), put back once at its load:
	// 0 nothing said, 1 guard, 3 sentry, 6 none; bImportUm its motivation list (fight 0 none, 1 aggression, 2 revenge).
	UPROPERTY() uint8 ImportMode = 0;
	UPROPERTY() FVector2D ImportPoint = FVector2D::ZeroVector;
	UPROPERTY() float ImportRadius = -1.0f;
	UPROPERTY() float ImportStay = -1.0f;
	UPROPERTY() bool bImportUm = false;
	UPROPERTY() uint8 ImportUmFight = 0;
	UPROPERTY() bool bImportUmSuspicion = false;
	UPROPERTY() bool bImportUmCorpse = false;
	UPROPERTY() int32 ImportUmFear = -1;
	UPROPERTY() FEISavedNpcBehavior ScriptNpc;
	// Actor XYZ is the capsule pose. New snapshots also carry the native script offset.
	UPROPERTY() bool bHasScriptPlacementZ = false;
	UPROPERTY() float ScriptPlacementZ = 0.0f;
	UPROPERTY() FVector Location = FVector::ZeroVector;  // actor location, UE
	UPROPERTY() float Yaw = 0.0f;
	UPROPERTY() float HP = 0.0f;
	UPROPERTY() float Mana = 0.0f;
	// The seconds run towards the next recovery pulse (the original's stats block streams its counter at +4 with the
	// unit, 0x528800 / 0x5287a0; AUD-b4bcf38). -1 in an older save: the clock starts afresh.
	UPROPERTY() float RegenClock = -1.0f;
	UPROPERTY() bool bDead = false;
	UPROPERTY() bool bLooted = false;
	// Session._lmp_respawn: the player whose body this is, -1 for any other unit.
	UPROPERTY() int64 LmpBodyOwner = -1;
	UPROPERTY() bool bRunning = false;
	UPROPERTY() int32 Side = -1;
	UPROPERTY() bool bControlled = false;  // AddUnitUnderControl (the zone's "controls")
	UPROPERTY() FGuid ScriptControlId;
	// Taming (AEIUnit::TameStage ...; CampaignState.body_state "tame_stage", "peace").
	UPROPERTY() int32 TameStage = 0;
	// Explicit ownership in new native/imported snapshots. The stage alone
	// could exceed two after an NPC cast in older versions of the port.
	UPROPERTY() bool bHasPetState = false;
	UPROPERTY() bool bPet = false;
	// The same pet can have different map and script identities in each deployment.
	UPROPERTY() FGuid PetId;
	bool IsPet() const;
	UPROPERTY() int32 TameSide = -1;
	UPROPERTY() int32 TameOriginalSide = -1;
	UPROPERTY() TArray<int32> PeaceSides;
	UPROPERTY() int32 Merc = -1;           // hired mercenary N (apartyn<N>)
	UPROPERTY() int32 VillageSide = -1;
	// A party entry's look (session._spawn_merc merc_record): a hired
	// mercenary is deployed from it in another zone, or from a save made
	// where it is no map unit (bZoneUnit false).
	UPROPERTY() FString Prototype;
	UPROPERTY() FString MobName;
	UPROPERTY() FString LookTemplate;
	UPROPERTY() FString Voice;  // FEIUnitSpawn::Voice (AUD-5a0db2b)
	UPROPERTY() FString LookTexture;
	UPROPERTY() TArray<FString> LookParts;
	UPROPERTY() FVector LookComplexion = FVector(0.5);
	UPROPERTY() bool bZoneUnit = false;
	// AddUnitToParty: a roster member deployed from a record, and a record
	// not deployed yet (it joins at the next zone entry, as the remake's roster).
	UPROPERTY() bool bRoster = false;
	UPROPERTY() bool bPending = false;
	// Remake option merc_travel: a companion's record kept at its farewell,
	// deployed at the next zone entry outside TravelWaitingZone.
	UPROPERTY() bool bTravelWaiting = false;
	UPROPERTY() FString TravelWaitingZone;
	// A dismissed companion's character (CampaignState.dismissed_mercs): kept
	// for a rehire in another zone, never deployed.
	UPROPERTY() bool bDismissedMerc = false;
	// A pet travelling with the party (CampaignState.pets): deployed after the
	// mercenaries; its record's own stats block (Combat.mob_import) goes along.
	UPROPERTY() bool bPetRecord = false;
	// The named party the pet belongs to (pet "party"; empty: the main one,
	// as an older unlabelled pet): only that party's deployment takes it.
	UPROPERTY() FString PetParty;
	UPROPERTY() TArray<int32> ImportStats;
	// CL-638: that record's own spells. Without the flag (an older save) the prototype's stay.
	UPROPERTY() bool bImportSpells = false;
	UPROPERTY() TArray<FString> ImportSpells;
	// Pet equipment uses the MOB spawn kit. An empty override differs from
	// an absent override, which lets the prototype supply the equipment.
	UPROPERTY() bool bHasPetArmors = false;
	UPROPERTY() bool bHasPetWeapons = false;
	// The shown name (CopyStats copies it; empty: the prototype's).
	UPROPERTY() FString DisplayName;
    // Absent in older saves: retain their shown name as an explicit literal.
    UPROPERTY() bool bHasNameSource = false;
    UPROPERTY() uint8 NameSourceKind = 2;
    UPROPERTY() FString NameSourceValue;
	// A waiting record's Armors / Weapons are its own (CopyItems), not the prototype's.
	UPROPERTY() bool bGear = false;
	UPROPERTY() int32 Gait = 2;  // gait(): 0 crawl, 1 kneel, 2 walk, 3 run
	// CampaignState.body_state "phase": the clip, the strike delay and the blow under way, in this zone.
	UPROPERTY() FString PhaseZone;
	UPROPERTY() float PhaseLock = 0.0f;
	UPROPERTY() float PhaseCooldown = 0.0f;
	UPROPERTY() FString PhaseClip;
	UPROPERTY() int32 PhaseCrossFrom = -1;  // displayed stance before a queued cross
	UPROPERTY() uint8 PhaseKind = 0;  // bit 0 combat, 1 cast, 2 action clip, 3 cross, 4 an unnoticed (sense) cast
	// GH-251: where the locked clip was and its rate, so a load resumes the swing or cast instead of restarting it
	// from its first frame and cutting it off when the shorter remaining lock ends. -1: an older record (restart).
	UPROPERTY() float PhaseClipTime = -1.0f;
	UPROPERTY() float PhaseClipRate = 1.0f;
	// GitHub #320: the standing state (relaxed or combat stance) and the standing idle clip where it was, so a load
	// neither crosses into the combat stance a second time (a longer gap before the next blow) nor rolls a new idle
	// in place of the one shown. -1 / empty: an older record (the relaxed state, a new idle).
	UPROPERTY() int32 StandState = -1;
	UPROPERTY() FString StandClip;
	UPROPERTY() float StandClipTime = -1.0f;
	UPROPERTY() float StandClipRate = 1.0f;
	// A cast's hold on its hit frame (_cast_anim's hold): where it stands in the clip and the seconds still held;
	// -1: none, or an older save (AUD-b8886c6).
	UPROPERTY() float PhaseCastHoldAt = -1.0f;
	UPROPERTY() float PhaseCastHoldLeft = 0.0f;
	// A flier's cast clip still waiting to start (AUD-fcbf18c): the clip and the seconds left; PhaseClip is the clip
	// that goes on meanwhile. -1: none.
	UPROPERTY() FString PhaseCastPreClip;
	UPROPERTY() float PhaseCastPreLeft = -1.0f;
	UPROPERTY() float PhaseBlowIn = -1.0f;
	UPROPERTY() int32 PhaseBlowParty = -1;
	UPROPERTY() int32 PhaseBlowSpawn = -1;
	UPROPERTY() float PhaseBlowReach2 = -1.0f;
	UPROPERTY() bool bPhaseBlowLands = false;
	UPROPERTY() bool bPhaseBlowBackstab = false;
	UPROPERTY() int32 PhaseBlowAim = -1;
	UPROPERTY() float PhaseBlowRawDamage = 0.0f;  // zero when an older save has no damage record
	UPROPERTY() TArray<float> PhaseBlowDamageTypes;
	UPROPERTY() float PhaseBlowBackstabFactor = 1.0f;
	UPROPERTY() bool bPhaseBlowRanged = false;
	UPROPERTY() bool bPhaseBlowAllLocations = false;
	// Free-aim contact or release scheduled by a swing that has already started.
	UPROPERTY() float PhaseDirectIn = -1.0f;
	UPROPERTY() FVector PhaseDirectDirection = FVector::ZeroVector;
	UPROPERTY() int32 PhaseDirectAim = -1;
	UPROPERTY() bool bPhaseDirectView = false;
	UPROPERTY() FVector PhaseDirectViewOffset = FVector::ZeroVector;
	UPROPERTY() FVector PhaseDirectViewDirection = FVector::ZeroVector;
	UPROPERTY() FEISavedDirectWeapon PhaseDirectWeapon;
	// A pending lever use in PhaseZone: approach, turn, or impact countdown.
	UPROPERTY() int64 PhaseLeverNid = -1;
	UPROPERTY() int32 PhaseLeverUse = -1;
	UPROPERTY() float PhaseLeverImpactIn = -1.0f;
	UPROPERTY() bool bPhaseLeverRun = false;
	UPROPERTY() float PhaseLeverClipTime = -1.0f;
	UPROPERTY() float PhaseLeverClipRate = 1.0f;
	// GH-251: a player unit's unfinished move order (the original saves the player mode's order with the unit's
	// AI); only NPC walks, script orders and follows were kept, so a load left the hero where it stood.
	UPROPERTY() bool bPhaseMove = false;
	UPROPERTY() FVector PhaseMoveGoal = FVector::ZeroVector;
	UPROPERTY() bool bPhaseMoveRun = false;
	// GH-251: the attack target (AttackParty / AttackSpawn / AttackPet) is kept for player units too, with whether
	// it was the player's order, its aim and its run.
	UPROPERTY() bool bPhaseAttackOrder = false;
	UPROPERTY() int32 PhaseAttackAim = -1;
	UPROPERTY() bool bPhaseAttackRun = false;
	// CampaignState.ai_state: an AI's attack, its calm look round and the walk to it.
	UPROPERTY() int32 AttackParty = -1;
	UPROPERTY() int32 AttackSpawn = -1;
	// CorpsePools "noticed": whom it knows of, a party index or a spawn index (-1 in the other list).
	UPROPERTY() TArray<int32> NoticedParty;
	UPROPERTY() TArray<int32> NoticedSpawn;
	UPROPERTY() TArray<FGuid> NoticedPet;  // a noticed tamed pet's key, beside its (-1, -1) locator (PAR-105bfef)
	// PAR-fafc114: the calls for help and noises it has heard that are still on their way (AIMemory's heard calls):
	// the point in metres, the logic ticks left, and the threat as a party row / spawn index / pet key (-1: none).
	UPROPERTY() TArray<FVector2D> HeardAt;
	UPROPERTY() TArray<int32> HeardTicks;
	UPROPERTY() TArray<int32> HeardThreatParty;
	UPROPERTY() TArray<int32> HeardThreatSpawn;
	UPROPERTY() TArray<FGuid> HeardThreatPet;
	UPROPERTY() FGuid AttackPet;
	UPROPERTY() FGuid PhaseBlowPet;
	// CL-1114: a menu session's guest hero has no party row, spawn index or pet key. Beside each of these locators its
	// key, as in the shot and spell rows (UEICoopSessionSubsystem::SpellKeyOf). Empty: none, or an older save.
	UPROPERTY() FString AttackGuest;
	UPROPERTY() FString PhaseBlowGuest;
	UPROPERTY() FString PhaseCastBarGuest;
	UPROPERTY() TArray<FString> NoticedGuest;
	UPROPERTY() TArray<FString> HeardThreatGuest;
	// body_state phase "cast_target" / "cast_left": a paid cast's enemy-bar target and the seconds its relationship
	// has left (AUD-bcf6aea). Zero left: none, or an older save.
	UPROPERTY() int32 PhaseCastBarParty = -1;
	UPROPERTY() int32 PhaseCastBarSpawn = -1;
	UPROPERTY() FGuid PhaseCastBarPet;
	UPROPERTY() float PhaseCastBarLeft = 0.0f;
	UPROPERTY() bool bCalmBusy = false;
	UPROPERTY() TArray<FEISavedGlance> CalmLook;
	UPROPERTY() double CalmUntilLeft = -1.0;  // seconds, on the double clock: a float moves a tie by a tick
	UPROPERTY() bool bCalmWalk = false;
	UPROPERTY() FVector CalmWalkTo = FVector::ZeroVector;
	// A same-zone NPC retreat with an outstanding move request.
	UPROPERTY() bool bFearWalk = false;
	UPROPERTY() FVector FearWalkTo = FVector::ZeroVector;
	UPROPERTY() bool bFearWalkRun = false;
	UPROPERTY() float FearWalkRadius = 10.0f;
	UPROPERTY() float FearWalkSpread = 3.0f;
	UPROPERTY() bool bFearWalkDanger = false;
	UPROPERTY() FVector2D FearWalkDanger = FVector2D::ZeroVector;
	UPROPERTY() bool bAggressive = true;  // GameUnit.aggressive (flags bit 13 clear)
	// The F order's leader: a party index, else a .mob spawn index (-1 none).
	UPROPERTY() int32 FollowParty = -1;
	UPROPERTY() int32 FollowSpawn = -1;
	// AUD-f22774c: the leader's row among the saved party records (waiting roster rows are written before the
	// mercenaries, so the live index pointed at another member after their deployment). -1: an older record.
	UPROPERTY() int32 FollowRow = -1;
	// Follow's village circle in EI metres: X, Y, radius. Zero radius is unrestricted.
	UPROPERTY() FVector FollowVillageCircle = FVector::ZeroVector;
	// A save made in a village: the field Follow carried through it, as the leader's saved row (-1 none). The
	// departure writes this, not the village's live order (UEISaveGame::bFieldFollowKept; Port audit AUD-bcd3e7f).
	UPROPERTY() int32 FieldFollowRow = -1;
	UPROPERTY() TArray<float> PartFractions;
	UPROPERTY() TArray<int32> PartStates;
	UPROPERTY() TArray<FString> Loot;
	// The belt (quick items with their wands' charge) and the carried quest
	// items (hero "quick"; older saves: none, bItems false keeps the spawn's).
	UPROPERTY() bool bItems = false;
	UPROPERTY() TArray<FString> QuickItems;
	UPROPERTY() TArray<FString> QuestItems;
	// The magic effects still running.
	UPROPERTY() TArray<FEISavedEffect> Effects;
	UPROPERTY() bool bPocketsRolled = false;
	UPROPERTY() TArray<FString> Pockets;
	// Party heroes.
	UPROPERTY() float Experience = 0.0f;
	UPROPERTY() float TotalExperience = 0.0f;
	UPROPERTY() float ExperienceDebt = 0.0f;
	UPROPERTY() FEICharacterSheet Sheet;
	UPROPERTY() TMap<FString, float> LuaPartyVars;
	UPROPERTY() TArray<uint8> ExtraSkills;
	UPROPERTY() TArray<uint8> CreatureSkills;
	UPROPERTY() bool bLuaServerUnit = false;
	UPROPERTY() bool bLuaWeapons = false;
	UPROPERTY() FString LuaWeaponOverride;
	UPROPERTY() bool bLuaArmor = false;
	UPROPERTY() TArray<float> LuaProtection;
	UPROPERTY() FEISavedPetXp PetXp;
	// The hero's training (empty in older saves: the npcs row's).
	UPROPERTY() TArray<int32> Skills;
	// The skills a new co-op class hero started with (GH-310's starting preset), the baseline "Reset skills" returns to;
	// empty: the npcs row's (CL-592).
	UPROPERTY() TArray<int32> StartingSkills;
	UPROPERTY() TArray<FString> StartingPerks;
	UPROPERTY() TArray<FString> TrainedPerks;
	// training_refund.gd "credit": the one-time reset credit a Godot hero brought (AUD-4ae3f87); 0 for the port's own.
	UPROPERTY() double TrainingRefundCredit = 0.0;
	// Script attribute grants (str, dex, int; empty in older saves) and the build they changed.
	UPROPERTY() TArray<int32> Grants;
	// camp_grants.gd "lia_camp_choice": the clerk's receipt (ei::campgrants::encode; empty none).
	UPROPERTY() FString CampChoice;
	UPROPERTY() FVector Build = FVector(0.5);
	// The hero's spells (older saves: the prototype's).
	UPROPERTY() TArray<FString> Spells;
	UPROPERTY() bool bSpells = false;
	UPROPERTY() float MaxHP = 0.0f;
	// A travelling character drops its Lua effects. Keep their contribution
	// separate from stock multipliers, while MaxHP still sizes saved wounds.
	UPROPERTY() float MaxHPBeforeScript = 0.0f;
	UPROPERTY() float MaxManaBeforeScript = -1.f;  // zero is a valid unmodified limit
	UPROPERTY() float MaxMana = 0.0f;
	UPROPERTY() TArray<FString> Armors;
	UPROPERTY() TArray<FString> Weapons;
	// The constant-spell items' countdowns (AEIUnit::ConstantCountdowns, logic ticks by "<item>#<copy>"): the original
	// unit save writes each periodic item with its countdown (row writer 0x556662, reader 0x5560c7), so a load does
	// not cast again at once (Port audit AUD-7e96751). Empty in older saves: the items are due.
	UPROPERTY() TMap<FString, int32> ConstantCountdowns;
	UPROPERTY() TArray<FString> WeaponSlots;  // the weapon bar's cell order (Session.weapon_slots)
	UPROPERTY() TArray<FGuid> WeaponInstances;  // same order as Weapons, independent of charge text
	UPROPERTY() TArray<FGuid> WeaponCellInstances;  // fixed display order; optional in old saves and guest views
	UPROPERTY() TArray<float> ArmorWear;
	UPROPERTY() TArray<float> WeaponWear;
	// The hostility mask (sides hated whatever the diplomacy); claims are not saved.
	UPROPERTY() TArray<int32> Hostility;
	// The logic descriptor in use (an alarm switched it), alerted, the alarm countdown.
	UPROPERTY() int32 LogicIdx = 0;
	UPROPERTY() bool bAlerted = false;
	UPROPERTY() int32 AlarmLeft = 75;
	// A body whose death clip had not ended: the seconds until its pool (-1 none).
	UPROPERTY() float PoolLeft = -1.0f;
	UPROPERTY() FEISavedSuspicion Suspicion;
	// Optional AI support segment, in EI metres. Old saves have no post yet.
	UPROPERTY() bool bSupportPost = false;
	// A patroller's last route point reached (PatrolMode::Load 5d1930 restores its route state; Godot the cursor):
	// -1 none, an older save (port audit AUD-b9c9cec).
	UPROPERTY() int32 PatrolPoint = -1;
	UPROPERTY() FVector2D SupportPostFrom = FVector2D::ZeroVector;
	UPROPERTY() FVector2D SupportPostTo = FVector2D::ZeroVector;
};

// EI-Rebuild keeps the deployed record apart from the player's field
// inventory. Lua can edit the record without changing the deployed items.
USTRUCT()
struct FEILuaPartyLoot
{
	GENERATED_BODY()

	UPROPERTY() bool bValid = false;
	UPROPERTY() FString Name;
	UPROPERTY() int32 Money = 0;
	UPROPERTY() TMap<FString, int32> Bag;
	// In single player only zone quest items return as loose loot.
	UPROPERTY() TMap<FString, int32> Held;
};

// A party not in play (campaign_state.gd parties / party_bags): its members
// as records and its bag. The current party's members are the units in play.
// A named party's quest items (CampaignState.party_quest_items: item -> count).
USTRUCT()
struct FEIQuestBag
{
	GENERATED_BODY()

	UPROPERTY() TMap<FString, int32> Items;
};

USTRUCT()
struct FEISavedParty
{
	GENERATED_BODY()

	UPROPERTY() FString Name;
	UPROPERTY() TArray<FEISavedUnit> Members;
	UPROPERTY() int32 Money = 0;
	UPROPERTY() TMap<FString, int32> Bag;
	// Not saved: the members are the units still in play (swapped away and
	// not redeployed); making it current again keeps those units.
	bool bLive = false;
};

// A spell still on its way or running (Spells.save_lasting): Kind 0 a lasting
// ground spell (walls, fog, campfire: its counter, left and hit flag), 1 an
// area spell landing later (the fireball, the acid column: Ticks), 2 a
// missile in flight (Pos, Ticks), 3 a released cast due in Seconds, 4 a
// danger area the AI keeps away from (Radius, Span, bWall, Seconds left). Units by
// AEIPlayGameMode::SpellRef (a .mob spawn index, -2 - a party index, -1 none).
USTRUCT()
struct FEISavedSpell
{
	GENERATED_BODY()

	UPROPERTY() int32 Kind = 0;
	// Kinds 8..10: a Lua cast and the missiles and active effects it owns.
	UPROPERTY() int32 LuaCast = 0;
	// Kind 8 only. Scenery uses a map id, separate from a unit spawn or party index.
	UPROPERTY() int64 LuaMapTarget = 0;
	UPROPERTY() TArray<uint8> LuaCheckpoint;
	UPROPERTY() FString Spell;
	UPROPERTY() int32 Caster = -1;
	UPROPERTY() int32 Target = -1;
	UPROPERTY() FVector Point = FVector::ZeroVector;
	UPROPERTY() FVector Pos = FVector::ZeroVector;
	UPROPERTY() FVector2D Dir = FVector2D::ZeroVector;
	UPROPERTY() int32 Counter = 0;
	UPROPERTY() int32 Left = -1;
	UPROPERTY() bool bHit = false;
	UPROPERTY() int32 Ticks = 0;
	UPROPERTY() float Seconds = 0.0f;
	UPROPERTY() float Radius = 0.0f;
	UPROPERTY() FVector Span = FVector::ZeroVector;  // EI metres
	UPROPERTY() bool bWall = false;
	// A fireball area (kind 1): its flame's launch clearance, with Pos where the flame is (UE cm); -1 and a zero Pos
	// when there was no flame in flight, or in an older save (AUD-c3395c1).
	UPROPERTY() float FlightClearance = -1.0f;
	// Pending casts and missiles can outlive a pet's map actor.
	UPROPERTY() FGuid CasterPet;
	UPROPERTY() FGuid TargetPet;
	UPROPERTY() bool bNeedsTarget = false;
	// ActorRefs.of for a party actor (Caster/Target <= -2): "merc:<number>" or "hero:<name>", so a revisit with another
	// party or another order finds the same actor, or none (AUD-aba1ed7). Empty in older saves: the index alone.
	UPROPERTY() FString CasterParty;
	UPROPERTY() FString TargetParty;
	// A pending cast (kind 3): what it still owes at its release (PAR-5f4ba87). Older saves and imports: nothing.
	UPROPERTY() float CastCost = 0.0f;
	UPROPERTY() FString MissileSound;  // scripted flight, kind 9
	UPROPERTY() FString CastItem;
	UPROPERTY() int32 CastItemSlot = -1;
};

UENUM()
enum class EISavedMissileActorKind : uint8
{
	None,
	Unit,
	Party,
	Detached,
	Guest
};

// The exact body record in this snapshot, independent of the live roster order. A menu session's guest hero has none of
// its own here: Guest, named as in its spell rows (CL-990). An older build knows no such kind and drops the shot.
USTRUCT()
struct FEISavedMissileActorRef
{
	GENERATED_BODY()

	UPROPERTY() EISavedMissileActorKind Kind = EISavedMissileActorKind::None;
	UPROPERTY() int32 Index = INDEX_NONE;
	UPROPERTY() FString Guest;  // UEICoopSessionSubsystem::SpellKeyOf
};

USTRUCT()
struct FEISavedPhysicalShot
{
	GENERATED_BODY()

	UPROPERTY() FEISavedMissileActorRef Source;
	UPROPERTY() FEISavedMissileActorRef Target;
	UPROPERTY() FVector Position = FVector::ZeroVector;
	UPROPERTY() FVector Direction = FVector::ZeroVector;  // free aim only
	UPROPERTY() float Remaining = 0.0f;  // centimetres, free aim only
	UPROPERTY() float RawDamage = 0.0f;
	UPROPERTY() TArray<float> DamageTypes;
	UPROPERTY() int32 Aim = -1;
	UPROPERTY() bool bDirect = false;
	UPROPERTY() bool bHit = false;  // ordered shot's committed roll
	UPROPERTY() bool bAllLocations = false;
	UPROPERTY() FGuid LaunchWeaponInstance;  // free-aim contact enchantment
	// Older free-aim arrows sampled the shooter's accuracy at contact.
	UPROPERTY() bool bHasLaunchAccuracy = false;
	UPROPERTY() int32 LaunchAttackRating = 0;
	UPROPERTY() float LaunchHitRandom = 0.0f;
};

// CoopProgress.before_save: a co-op guest's entry in the host's save, so loading it (now or in a new
// host process) goes on with the same players at the save's moment: its hero, purse, story copy and
// the credits its package carries (variables, zones reached, zone states, quest items).
USTRUCT()
struct FEISavedCoopGuest
{
	GENERATED_BODY()
	UPROPERTY() FString Key;   // the player's name, trimmed and lower case (joiners' key)
	UPROPERTY() FString Name;
	UPROPERTY() FString Tally;
	UPROPERTY() int64 Sequence = 0;
	UPROPERTY() bool bHero = false;
	UPROPERTY() FEISavedUnit Hero;
	UPROPERTY() int32 Money = 0;
	UPROPERTY() TMap<FString, int32> Bag;
	UPROPERTY() TMap<FString, float> Vars;
	UPROPERTY() TMap<FString, float> Credits;
	UPROPERTY() TArray<FString> Visited;
	UPROPERTY() TArray<FString> CreditedZones;
	UPROPERTY() TMap<FString, int32> QuestItems;
	UPROPERTY() TArray<int32> Mercs;  // the companions and pets it hired or tamed (their player again on its return)
	UPROPERTY() TArray<FGuid> Pets;
	UPROPERTY() TArray<FGuid> ScriptControls;
	UPROPERTY() uint8 GodMode = 0;
	UPROPERTY() TMap<FString, int32> CreditedQuestItems;   // 0: used up
	UPROPERTY() TArray<FEISavedZone> ZoneStates;
	UPROPERTY() TMap<FString, FString> SideQuests;
	UPROPERTY() TMap<FString, FString> CreditedSideQuests;  // "": ended
	// coop_checkpoint.gd: the host's story and world signatures at this tally's last complete package,
	// and whether its packages replace the guest's story (a shared resume, Checkpoint.adopt).
	UPROPERTY() FString CheckpointHost;
	UPROPERTY() FString CheckpointWorld;
	UPROPERTY() bool bReplaceCheckpoint = false;
	// CL-234: a class hero on the campaign purse. The row holds the player's hero (CampaignState.heroes) and
	// the units it commands (CL-1070); money, bag and story are the campaign's.
	UPROPERTY() bool bCampaignPurse = false;
};

// The slice's campaign save (Session.save_game / state.save): the zone, the
// party's purse and bag, every .mob unit by its spawn index and the party.
// Written with UGameplayStatics::SaveGameToSlot; loading reopens the level
// and the play mode puts the snapshot back after spawning the zone.
UCLASS()
class CURSEDLANDSUE_API UEISaveGame : public USaveGame
{
	GENERATED_BODY()

public:
	virtual void Serialize(FArchive& Ar) override;
	// 2 (LDP-4ab7259): the unit rows travel in the EIUR section (EISaveGame.cpp). A build reads every version up to its own
	// (Readable) and writes its own, so an older build refuses a newer save instead of loading it without its units.
	static constexpr int32 CurrentVersion = 2;
	static bool Readable(int32 SavedVersion) { return SavedVersion >= 1 && SavedVersion <= CurrentVersion; }
	// The remake's quick save slot ("quick"); the F5 / F8 keys use it.
	static const TCHAR* QuickSlot;
	static const TCHAR* AutoSlot;  // the zone autosave ("autosave")

	UPROPERTY() int32 Version = CurrentVersion;
	// Written from a Godot save (EIGodotImport.cpp), not by a game of this port.
	UPROPERTY() bool bImportedGodot = false;
	// The zone's relation table as scripts left it (SetDiplomacy, zone "diplomacy": 32 x 32).
	// Empty in older saves: the map's own.
	UPROPERTY() TArray<int32> Diplomacy;
	// Old native saves were base-campaign only; their missing property takes
	// this default. Root is provenance, never an automatic archive switch.
	UPROPERTY() FString CampaignId = TEXT("cursed_lands");
	UPROPERTY() FString CampaignRoot;
	// Empty on legacy saves; only Current defaults may adopt their old rule fallback.
	UPROPERTY() FString RulesSnapshot;
	UPROPERTY() FString ModConfig;  // ModStore.snapshot: the packages this run played with
	UPROPERTY() FString Map;
	UPROPERTY() FString Mob;
	UPROPERTY() FString Zone;  // the map.txt zone id (gz4g); empty: by the map
	// The other zones visited (UEICampaignSubsystem), each as it was left.
	UPROPERTY() TArray<FEISavedZone> Zones;
	// The islands' return points (UEICampaignSubsystem::IslandReturns).
	UPROPERTY() TArray<FEIIslandReturn> IslandReturns;
	// The side quests' states (UEICampaignSubsystem::SideQuests).
	UPROPERTY() TMap<FString, FString> SideQuests;
	// A co-op host's guests (UEICoopSessionSubsystem::SaveGuestCheckpoints).
	UPROPERTY() TArray<FEISavedCoopGuest> CoopGuests;
	// A guest's own "Co-op: <host>" save: the packages taken, by the host's tally (coop.applied seq).
	UPROPERTY() TMap<FString, int64> CoopApplied;
	// coop.applied[sid].checkpoint / checkpoint_world: this save's story and world signatures right after
	// a complete package of the tally merged (its receipts while it stays unchanged).
	UPROPERTY() TMap<FString, FString> CoopCheckpoints;
	UPROPERTY() TMap<FString, FString> CoopCheckpointWorlds;
	UPROPERTY() double GameSeconds = 0.0;  // world time at the save
	// CampaignState.play_clock: the field's chosen speed (Session.field_speed, what a village or
	// the route map masks) and the active pause. Absent in older saves: normal, running.
	UPROPERTY() int32 FieldSpeed = 0;
	UPROPERTY() bool bClockPaused = false;
	// PAR-acd7acc: the zone exit the first player's move order armed (-1 none; older saves have none).
	UPROPERTY() int32 ExitArmed = -1;
	UPROPERTY() int32 Money = 0;
	UPROPERTY() TMap<FString, int32> Bag;
	// The message log's lines and the zone's trophies (the items taken in this zone since entering it, by id in the
	// order first taken, with their counts), which the original keeps in its saves (GitHub #194). A zone change
	// starts both empty. Absent in older saves: empty.
	UPROPERTY() TArray<FString> LogLines;
	UPROPERTY() TArray<FLinearColor> LogColors;
	UPROPERTY() TArray<FEIFieldSource> LogSources;
	UPROPERTY() TArray<FString> TrophyIds;
	UPROPERTY() TArray<int32> TrophyCounts;
	// The traders' records by id (older saves: none, every record restocks).
	UPROPERTY() TMap<int32, FEIShopRecord> Shops;
	UPROPERTY() TArray<FEISavedUnit> Units;  // index: AEIMapActor::UnitSpawns
	UPROPERTY() TArray<FEISavedUnit> Party;
	// Named parties: the current one's name ("" the main party) and the others.
	// bRedeploy: Party holds a party made current by SetCurrentParty and not
	// deployed yet; a load deploys its records as an arrival does.
	UPROPERTY() FString CurrentParty;
	UPROPERTY() TArray<FEISavedParty> Parties;
	// The parties' quest-item snapshots and the loaded bag's owner
	// (CampaignState.party_quest_items / quest_party; older saves: none, the
	// bag's quest items are the current party's).
	UPROPERTY() bool bQuestBags = false;
	UPROPERTY() FString QuestParty;
	UPROPERTY() TMap<FString, FEIQuestBag> PartyQuestItems;
	UPROPERTY() FEILuaPartyLoot LuaPartyLoot;
	// Q-138: PartyQuestItems holds only the quest items not in the bag. Older saves (and Godot imports) also kept
	// the bag owner's items there as a snapshot; their load drops that duplicate.
	UPROPERTY() bool bQuestStoreMoves = false;
	// CL-735: PartyQuestItems are snapshots again and HeldQuestItems is the player's store (QuestParty's items the
	// zone did not give back). A bQuestStoreMoves save without it kept that store as QuestParty's entry.
	UPROPERTY() bool bQuestHeld = false;
	UPROPERTY() FEIQuestBag HeldQuestItems;
	UPROPERTY() bool bRedeploy = false;
	// The party rows' FieldFollowRow is written (a village save); older village saves carry only the live order.
	UPROPERTY() bool bFieldFollowKept = false;
	// SetWaterLevel's entries (material -> ticks left, offset m, step m).
	UPROPERTY() TMap<int32, FVector> WaterLevels;
	// The camera at the save (the original's scenario.sav camera record, the
	// remake's CameraRig.pose: look-at point, yaw, distance, tilt, free or
	// following) and the minimap's zoom ("minimap_zoom"; older saves 1).
	UPROPERTY() bool bCamera = false;
	UPROPERTY() FVector CameraAt = FVector::ZeroVector;
	UPROPERTY() float CameraYaw = 0.0f;
	UPROPERTY() float CameraDistance = 0.0f;
	UPROPERTY() float CameraTilt = 0.0f;
	UPROPERTY() bool bCameraFree = false;
	UPROPERTY() int64 CameraFollowId = 0;  // the followed unit's script id (camera_rig.gd pose "track"); 0 none
	UPROPERTY() float MinimapZoom = 1.0f;
	// Script GodMode for the player (CampaignState.god_modes).
	UPROPERTY() int32 GodMode = 0;
	// The campaign's difficulty (the remake's mod_config rules.difficulty);
	// -1 in saves made before it was stored.
	UPROPERTY() int32 Difficulty = -1;
	// World alarms 0-4 (ai.gd alarm): raised, the logic tick, the position (UE).
	UPROPERTY() TArray<bool> AlarmOn;
	UPROPERTY() TArray<int32> AlarmTime;
	UPROPERTY() TArray<FVector> AlarmPos;
	// The level script's campaign variables (GSSetVar) and the world clock.
	// The script's running threads are not saved: a load restarts the zone script.
	UPROPERTY() TMap<FString, float> ScriptVars;
	// Completed journal quest ids (a later script write can change or erase its q.* variable).
	UPROPERTY() TArray<FString> CompletedJournalQuests;
	// CampaignState.last_quest: the last given quest, where the village objectives open (AUD-6e3ed6f). It crosses
	// zones as Godot's session state does; an older save has none and opens on the first quest, as before.
	UPROPERTY() FString LastQuest;
	// The level script's globals, areas and running instances (zone "vm"):
	// a load goes on from them; a revisit runs them through the absence
	// catch-up, then restarts the zone's WorldScript as game.exe does
	// (UEIScriptSubsystem::RestartZoneScripts, GH-330). bScriptState false:
	// an older save, or a zone never run.
	UPROPERTY() bool bScriptState = false;
	// Only a mission which has set precipitation owns weather on restore.
	// Older saves and unmodified zones keep the ordinary zone weather.
	UPROPERTY() int32 MissionWeather = -1;
	UPROPERTY() float MissionWeatherFade = 0.f;
	UPROPERTY() int32 MissionWeatherDelay = 0;
	// Source text and observed results needed to resume mission coroutines.
	UPROPERTY() TArray<uint8> MissionState;
	// Optional in older version1 saves; absence leaves legacy presentation behavior.
	// Tornadoes.save_state: x, y, vx, vy, life, age for each running tornado.
	UPROPERTY() TArray<float> Tornadoes;
	UPROPERTY() bool bScriptWorldFx = false;
	UPROPERTY() int32 ScriptFxAuto = -1;
	// The next automatic CreateFXSource id, apart from the particle sources' (AUD-f973ade). 0: an older save, whose
	// one shared counter (ScriptFxAuto) stands for both.
	UPROPERTY() int32 ScriptFxSoundAuto = 0;
	UPROPERTY() TArray<FEISavedScriptFxCommand> ScriptWorldFx;
	UPROPERTY() bool bScriptSceneState = false;
	UPROPERTY() TArray<FEISavedScriptObject> ScriptSceneObjects;
	UPROPERTY() bool bScriptLiaPatch = false;
	UPROPERTY() int32 ScriptLiaPatchRevision = 0;
	UPROPERTY() FString ScriptLiaPatchScript;
	UPROPERTY() TMap<FString, FEIScriptValue> ScriptGlobals;
	UPROPERTY() TArray<FEIScriptArea> ScriptAreas;
	UPROPERTY() TArray<FEIScriptThread> ScriptThreads;
	UPROPERTY() TArray<FEISavedScriptOrder> ScriptOrders;
	UPROPERTY() FString ScriptQuestSource;
	// The side-quest objectives and the quest being recorded (restored before
	// the restarted script's QStart, which keeps a known quest).
	UPROPERTY() TArray<FEISavedQuest> Quests;
	UPROPERTY() FString QuestRecording;
	UPROPERTY() TArray<FEISavedLever> Levers;
	UPROPERTY() TArray<FEISavedTrap> Traps;
	// Script AddMob's .mob files in order (world meta added_mobs): loaded again
	// before the zone's units spawn, so their units keep their record indices.
	UPROPERTY() TArray<uint8> AddedMobModes;
	UPROPERTY() TArray<FString> AddedMobs;
	// CL-324: how many of AddedMobs have their unit records before the merged side quest's (0: the quest's units
	// follow the zone's own, as at an arrival; ei::savedlayout::questUnitsAfterMobs).
	UPROPERTY() int32 QuestUnitsAfterMobs = 0;
	// CL-730: every side quest overlay the rows hold, in spawn order (the active one included). Empty in an older
	// save: ScriptQuestSource and QuestUnitsAfterMobs name its one overlay.
	UPROPERTY() TArray<FEISavedQuestOverlay> QuestOverlays;
	// The zone's detached party NPCs (CampaignState zone "detached"): their
	// records, spawned where they stood on a load or a revisit.
	UPROPERTY() TArray<FEISavedUnit> DetachedUnits;
	// LMP: the hero bodies lying in this zone (Session._lmp_respawn, store_zone "bodies").
	UPROPERTY() TArray<FEISavedUnit> LmpBodies;
	UPROPERTY() TArray<FEISavedPool> Pools;  // the zone's death pools (not the splatters)
	UPROPERTY() TArray<FEISavedSpell> RunningSpells;  // the zone's "lasting" record
	UPROPERTY() TArray<FEISavedPhysicalShot> PhysicalShots;  // airborne weapon shots in a full save
	UPROPERTY() float WorldHour = 6.0f;
	// The campaign clock (gtime); ei::script::NoGameHours (-1e30) in saves made before it was kept. A scripted clock
	// can be negative (port audit AUD-36bfd34).
	UPROPERTY() double GameHours = -1.0e30;
	UPROPERTY() bool bTimeFixed = false;
};
