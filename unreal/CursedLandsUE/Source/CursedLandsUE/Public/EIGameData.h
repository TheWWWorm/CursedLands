#pragma once

#include "CoreMinimal.h"

#include <array>
#include <string>
#include <unordered_set>
#include <vector>
#include "EIFormats_talk.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "EIGameData.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UTexture2D;
struct FEIGameDataCache;

namespace ei
{
class GameData;
class Database;
struct Fig;
struct FigModel;
struct AnimClip;
namespace anim { struct AdbClip; }
namespace play { struct Training; }
struct Vec3;
}

// The armour worn on one part group: 7 absorption values per layer, outer first.
USTRUCT(BlueprintType)
struct FEIWornLayers
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) TArray<float> Layers;
};

// A race body part record (ei::play::PartSpec): type 0 skull, 1 torso, 2 arm, 3 leg.
USTRUCT(BlueprintType)
struct FEIPartSpec
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) int32 Type = -1;
	UPROPERTY(BlueprintReadOnly) int32 Sever = 0;
	UPROPERTY(BlueprintReadOnly) float Size = 0.0f;
	UPROPERTY(BlueprintReadOnly) float Lethal = 0.0f;
};

// A unit prototype's values from units.udb (ei::play::UnitStats), in Unreal units.
USTRUCT(BlueprintType)
struct FEIUnitStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) bool bFound = false;
	UPROPERTY(BlueprintReadOnly) FString Race;
	UPROPERTY(BlueprintReadOnly) FString Figure;          // the race's template
	UPROPERTY(BlueprintReadOnly) bool bCharacter = false;
	UPROPERTY(BlueprintReadOnly) int32 RaceType = 0;      // the race's type_id (0x32 characters, 0x33 spiders ...)
	UPROPERTY(BlueprintReadOnly) int32 BloodType = 1;     // race blood_type (0: none)
	UPROPERTY(BlueprintReadOnly) int32 FootprintType = -1;  // race footprint_type (footprints.mmp cell; < 0 none)
	UPROPERTY(BlueprintReadOnly) int32 LegSegment = 0;      // race leg_segment: the feet are ll<n> / rl<n>
	UPROPERTY(BlueprintReadOnly) float Detonation = 0.0f;   // prototype detonation: each step shakes the camera by it
	// UnitSounds: the voice folder (the prototype's, else the race's sfx_path),
	// the race's step folders per ground type and its idle / attack voice chances (%).
	UPROPERTY(BlueprintReadOnly) FString VoiceDir;
	UPROPERTY(BlueprintReadOnly) TArray<FString> StepsPath;
	UPROPERTY(BlueprintReadOnly) int32 IdleSoundP = 0;
	UPROPERTY(BlueprintReadOnly) int32 AttackSoundP = 0;
	// GameSound.impact_path: the held weapon's type_id (-1 none), the
	// prototype's real_weapon_type_id byte and the race's skin_type.
	UPROPERTY(BlueprintReadOnly) int32 HeldWeaponType = -1;
	UPROPERTY(BlueprintReadOnly) int32 WeaponTypeId = 8;  // the prototype's weapon_type_id
	UPROPERTY(BlueprintReadOnly) int32 RealWeaponType = 7;
	UPROPERTY(BlueprintReadOnly) FString SkinType;
	UPROPERTY(BlueprintReadOnly) bool bFirstStepRight = false;
	UPROPERTY(BlueprintReadOnly) FVector Complexion = FVector(0.5f, 0.5f, 0.5f);  // .mob (EI) order
	UPROPERTY(BlueprintReadOnly) float MaxHP = 10.0f;
	UPROPERTY(BlueprintReadOnly) float MaxMana = 0.0f;
	// The attributes that size the pools after an experience gain (XpRules):
	// a hero's npcs row; other units Str HP / 3, Dex mana / 3, Int 25.
	UPROPERTY(BlueprintReadOnly) float Str = 0.0f;
	UPROPERTY(BlueprintReadOnly) float Dex = 0.0f;
	UPROPERTY(BlueprintReadOnly) float Intel = 25.0f;
	UPROPERTY(BlueprintReadOnly) bool bNpcRow = false;  // the prototype has an npcs row (CL-650)
	// The prototype's kill reward and a hero's starting total experience.
	UPROPERTY(BlueprintReadOnly) float KillExperience = 1.0f;
	UPROPERTY(BlueprintReadOnly) int32 BaseLevel = 1;
	UPROPERTY(BlueprintReadOnly) float HeadHeight = 1.0f;  // race head_height: a flier's eye (unit.gd eye_z)
	UPROPERTY(BlueprintReadOnly) float Altitude = 0.0f;  // metres
	UPROPERTY(BlueprintReadOnly) float InfoScale = 1.0f;  // the unit panel's preview scale
	UPROPERTY(BlueprintReadOnly) float TotalExperience = 0.0f;
	UPROPERTY(BlueprintReadOnly) float ToHit = 5.0f;
	UPROPERTY(BlueprintReadOnly) float Parry = 5.0f;
	float HitFraction = 0.f, ParryFraction = 0.f;
	UPROPERTY(BlueprintReadOnly) float DamageMin = 1.0f;
	UPROPERTY(BlueprintReadOnly) float DamageMax = 1.0f;
	UPROPERTY(BlueprintReadOnly) float HitRandom = 40.0f;
	UPROPERTY(BlueprintReadOnly) float Actions = 15.0f;
	UPROPERTY(BlueprintReadOnly) float TuningActions = 50.0f;
	UPROPERTY(BlueprintReadOnly) bool bArmed = false;            // heroes: a wielded weapon
	UPROPERTY(BlueprintReadOnly) float WeaponActions = 0.0f;
	// AttackParams.speed for the hit roll (ei::play::hitSpeed, ACC-edd7267).
	UPROPERTY(BlueprintReadOnly) float ProtoWeaponWeight = 1.0f;  // base-game prototypes all have 1
	UPROPERTY(BlueprintReadOnly) float HeldWeaponWeight = 0.0f;
	UPROPERTY(BlueprintReadOnly) FString Weapon;
	UPROPERTY(BlueprintReadOnly) TArray<FString> Wears;  // the armour worn (heroes: their equipment)
	UPROPERTY(BlueprintReadOnly) float WalkSpeed = 145.4f;   // cm/s
	UPROPERTY(BlueprintReadOnly) float RunSpeed = 436.2f;    // cm/s
	UPROPERTY(BlueprintReadOnly) float Sight = 1500.0f;      // cm
	// UnitFog: senses[1] (night sight %), senses[2] (life sense, m), detection[2].
	UPROPERTY(BlueprintReadOnly) float NightSight = 100.0f;
	UPROPERTY(BlueprintReadOnly) float LifeSense = 0.0f;
	UPROPERTY(BlueprintReadOnly) float LifeDetect = 1.0f;
	UPROPERTY(BlueprintReadOnly) float Hearing = 0.0f;       // senses[3]
	UPROPERTY(BlueprintReadOnly) float HearingDetect = 1.0f; // detection[3]: how loud its sounds are
	UPROPERTY(BlueprintReadOnly) float SightDetect = 1.0f;   // detection[0]: the factor on the sight it is noticed within
	UPROPERTY(BlueprintReadOnly) float Peripheral = 0.0f;    // peripheral_skills (cm): seen in front within it regardless
	UPROPERTY(BlueprintReadOnly) bool bHasSpells = false;    // the prototype lists spells (no kiting)
	UPROPERTY(BlueprintReadOnly) TArray<FString> ProtoSpells; // that list (the AI's spell options)
	UPROPERTY(BlueprintReadOnly) float AnimSpeed = 1.0f;     // race anim_speeds[0]
	UPROPERTY(BlueprintReadOnly) float CastAnimSpeed = 1.0f; // race anim_speeds[1], else [0]
	UPROPERTY(BlueprintReadOnly) int32 Locomotion = 1;  // race locomotion: 2 fliers (their cast clip starts late)
	UPROPERTY(BlueprintReadOnly) float VisionArc = 180.0f;   // degrees
	UPROPERTY(BlueprintReadOnly) float Range = 0.0f;         // cm, the weapon / natural range
	// Ranged units shoot missiles from their reach (ei::play::UnitStats::ranged).
	UPROPERTY(BlueprintReadOnly) bool bRanged = false;
	UPROPERTY(BlueprintReadOnly) float Reach = 130.0f;       // cm; melee units use melee_reach instead
	UPROPERTY(BlueprintReadOnly) TArray<float> Armour;       // 7 damage types
	UPROPERTY(BlueprintReadOnly) TArray<float> DamageTypes;  // 7 damage types
	UPROPERTY(BlueprintReadOnly) TArray<float> Knowledge;    // heroes: fire, lightning, acid, sense, astral (0x527eb0)
	// Heroes: worn armour per part group (head, torso, arms, legs); empty for monsters.
	UPROPERTY(BlueprintReadOnly) TArray<FEIWornLayers> Worn;
	// Body parts (head, torso, left / right arm, left / right leg) and the
	// values a leg wound scales: the race's run / walk speeds, tuning_move.
	UPROPERTY(BlueprintReadOnly) TArray<FEIPartSpec> Parts;
	UPROPERTY(BlueprintReadOnly) float RaceRun = 0.4f;
	UPROPERTY(BlueprintReadOnly) float RaceWalk = 0.16f;
	UPROPERTY(BlueprintReadOnly) float TuningMove = 1.0f;
	// The race's sneak (kneeling) and crawl speeds when it has them.
	UPROPERTY(BlueprintReadOnly) bool bStanceSpeeds = false;
	// Session.steal_value (ei::play::stealValue).
	UPROPERTY(BlueprintReadOnly) float StealValue = 0.0f;
	// PAR-3344b50: the value of a map unit without a script key, which is no character even with an npcs row.
	UPROPERTY(BlueprintReadOnly) float UnkeyedStealValue = 0.0f;
	UPROPERTY(BlueprintReadOnly) float TameSkills = 0.0f;  // the prototype's (or the .mob record's) tame skill
	// The race's health_regen / mana_regen (ei::play::regenStep).
	UPROPERTY(BlueprintReadOnly) float HealthRegen = 0.0f;
	// Heroes: the known perks and the health / mana perk percentages (Perks.best).
	UPROPERTY(BlueprintReadOnly) TArray<FString> Perks;
	UPROPERTY(BlueprintReadOnly) float HealthPerk = 0.0f;
	UPROPERTY(BlueprintReadOnly) float ManaPerk = 0.0f;
	UPROPERTY(BlueprintReadOnly) float BackstabPerk = 0.0f;
	// Heroes: the equipment's weight, the maximum load, vitality / spirit %.
	UPROPERTY(BlueprintReadOnly) float Load = 0.0f;
	UPROPERTY(BlueprintReadOnly) float MaxLoad = 0.0f;
	UPROPERTY(BlueprintReadOnly) float RegenHpPercent = 0.0f;
	UPROPERTY(BlueprintReadOnly) float RegenManaPercent = 0.0f;
	UPROPERTY(BlueprintReadOnly) float ManaRegen = 0.0f;
	UPROPERTY(BlueprintReadOnly) float RaceSneak = 0.0f;
	UPROPERTY(BlueprintReadOnly) float RaceCrawl = 0.0f;
};

// The player's original game data and the Unreal objects derived from it,
// shared by every map and unit for the lifetime of the game instance: the
// archives, figure models, part meshes per complexion, figure materials per
// texture, animation clips and ADB clip records per template.
UCLASS()
class CURSEDLANDSUE_API UEIGameDataSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UEIGameDataSubsystem* Get(const UObject* WorldContext);
	// The open game's database (null while none is open).
	static const ei::Database* Db(const UObject* WorldContext);
	// CampaignState.is_quest_item: the item is a quest item (CL-513: the one test on every seat; the co-op guest host,
	// the guest client, the campaign bag and the game mode had their own copies). False with no game data open.
	static bool IsQuestItem(const UObject* WorldContext, const FString& Id);
	static bool IsQuestItem(const ei::Database* Db, const std::string& Id);

	// Command-line override, then the player's chosen folder, then the Godot import.
	static FString DefaultRoot();
	static FString GodotRoot(const FString& Campaign);
	static bool RememberRoot(const FString& Root);
	// DataSwitch.switch_to's verification: the folder opens as a whole game and, when Expected is named, is that
	// campaign (map.txt's profile). Nothing is opened for the session (Port audit AUD-9e42c0c).
	static bool ProbeRoot(const FString& Root, const FString& Expected, FString& OutError);
	bool EnsureOpen(const FString& Root, FString& OutError);
	bool EnsureOpen(const FString& Root, FString& OutError, bool bReload);
	bool IsOpen() const;
	// Counts the opened game data: it changes whenever another folder (or a reload) replaces the archives, so a
	// cache built from them elsewhere knows it belongs to the previous installation (Port audit AUD-f293775).
	uint64 DataGeneration() const { return Generation; }
	// reload_textures (CL-204): the decoded textures and the materials, meshes and composites built from them; the
	// archives, models and database stay. The next level decodes every texture again from the (mod) files.
	void ClearTextureCaches();
	// Detected from map.txt, never a folder/language heuristic. Arena leases
	// keep the campaign identity/root of the original open game unchanged.
	FString CampaignId() const;
	FString CampaignRoot() const;
	ei::GameData& Game();
	// A map load may borrow Game() (ei::GameData::share) instead of opening its own copy: the game is open at that
	// root, and LMP has not swapped in its database and texts (UEILmpSubsystem::SwapData), which a map never read.
	bool CanShareMapData(const FString& Root) const;
	// Arena-only, world-owned DB view. Original rows/archive ownership stay
	// unchanged; a stale retiring world cannot release a newer activation.
	uint64 ActivateArena(const UObject* Owner, const FString& AstralRoot, FString& Error);
	void ReleaseArena(const UObject* Owner, uint64 Token);
	const ei::Database* ArenaBaseDatabase() const;
	const ei::Database* ArenaExpansionDatabase() const;
	// Logical names retain arena-lia/ in caches; only archive asset reads strip it.
	// CL-536: wiki/ names read the campaign the wiki browses (EIWikiCampaign::Source), cached by its folder.
	static constexpr const TCHAR* ArenaAssetPrefix = TEXT("arena-lia/");
	static constexpr const TCHAR* WikiAssetPrefix = TEXT("wiki/");
	ei::GameData& AssetGame(const FString& Name);
	// An arena-lia/ name while no Lost in Astral copy is open.
	bool AssetMissing(const FString& Name) const;
	static FString AssetName(const FString& Name);
	static FString AssetPrefix(const FString& Name);
	FString AssetKey(const FString& Name) const;

	const ei::FigModel* Model(const FString& Template);
	UStaticMesh* PartMesh(const ei::Fig& Fig, const ei::Vec3& Complexion, UMaterialInterface* Material);
	// Empty texture: neutral grey; a named texture that is missing: magenta.
	UMaterialInstanceDynamic* FigureMaterial(const FString& Texture, bool bPortraitFace = false);
	// A unit's redress atlas (ei::gear::compose): the layers blended in order
	// under the race's mask, one material per mask and layer list.
	// gfx_materials: with Surfaces (one response per layer) also the layers'
	// surface atlas (ei::gear::composeSurface) as Surface, SurfaceOn 1.
	UMaterialInstanceDynamic* LayeredMaterial(const FString& Mask, const TArray<FString>& Layers,
		const std::vector<std::array<float, 3>>* Surfaces = nullptr);
	UMaterialInterface* WithBackfaceCulling(UMaterialInterface* Material);
	// The cached unit materials' traced response after a lighting mode chosen in play (they are made for the planned one).
	void RefreshLighting();
	int32 SurfacedMaterials = 0;  // unit materials with a surface atlas
	// UnitWounds: the composed wound layer (ei::wounds::composeLayer) for a
	// mask, six part levels and unit kind, linear with its own mips; shared by
	// every figure showing it. Nullptr when unwounded or no layer is present.
	UTexture2D* WoundTexture(const FString& Mask, const uint8* Levels, bool bCharacter);
	int32 WoundTextures = 0;  // composed wound layers (smoke)
	// DialogueMouth._composite: a figure atlas made here (FigureMaterial / LayeredMaterial's Tex) with the mouth
	// strip of <Spec.name>.mmp (Mask's archives: redress, then textures) shut or open over the spec's rectangle
	// (a detailed head's face painting: its 128-space place). Shared; nullptr when either image is missing.
	UTexture2D* MouthTexture(UTexture2D* Base, const FString& Mask, const ei::talk::MouthSpec& Spec, bool bDetailedHead, bool bOpen);
	int32 MouthTextures = 0;  // composed mouth atlases (smoke)
	// Nullptr when the template has no such clip.
	const ei::AnimClip* Clip(const FString& Template, const FString& Name);
	// EIAnim.morphs: the template's vertex morphs per part (wing membranes...), nullptr without any.
	const ei::anim::Morphs* Morphs(const FString& Template);
	const TArray<FString>& ClipNames(const FString& Template);
	const TArray<ei::anim::AdbClip>* AdbClips(const FString& Template);
	// The pickers' tables for a template, kept in the cache (load audit LDP); a null Adb when it has no ADB.
	struct FClipTables
	{
		const std::vector<ei::anim::AdbClip>* Adb = nullptr;
		const std::unordered_set<std::string>* Names = nullptr;
	};
	FClipTables ClipTables(const FString& Template);
	float AdbSpeed(const FString& Template, const FString& Clip);
	// The clip's ADB record (its action and step frames), null when none.
	const ei::anim::AdbClip* AdbRecord(const FString& Template, const FString& Clip);
	// The clip record's impact frame, -1 when the ADB has none.
	int32 AdbHitFrame(const FString& Template, const FString& Clip);
	// The ADB's clip for a logical action ("idle", "walk", "run", "attack",
	// "hit", "death") at a pose state (0x10000: combat), as unit_model.gd act
	// picks it (ei::anim::adbPickAction: cycles take their exact modifier,
	// PoseMod the move cycles' limp x MOD_1); empty when the template has none.
	FString PickClip(const FString& Template, const FString& Action, int32 State = 0, int32 WeaponBit = 0, int32 PoseMod = 0);
	// unit_model.gd pick(code) for a raw ADB query (fallback, exact modifier):
	// the stance change ("cross") clips. Empty when none matches.
	FString PickClipCode(const FString& Template, uint32 Code);
	// unit_model.gd dialogue_clip for a non-human: 1 speaking, 2 listening; empty when the figure has none.
	FString SpecialClip(const FString& Template, uint32 Modifier);
	// unit_model.gd neutral: the template has relaxed-state idle clips.
	bool HasNeutral(const FString& Template);
	// MapWeapons: the .mob UNIT_WEAPONS that replace an item-weapon monster's own.
	// HeroArmors / HeroWeapons: a hero's current equipment (else the prototype's);
	// Training: its trained skills and perks (else the npcs row's).
	FEIUnitStats UnitStats(const FString& Prototype, bool bHero = false, const TArray<FString>* MapWeapons = nullptr,
		const TArray<FString>* HeroArmors = nullptr, const TArray<FString>* HeroWeapons = nullptr, const ei::play::Training* Training = nullptr,
		const TArray<int32>* ImportStats = nullptr);
	// Items.roll_loot for a prototype and the map record's quick / quest items.
	TArray<FString> RollLoot(const FString& Prototype, const TArray<FString>& QuickItems, const TArray<FString>& QuestItems);
	// Items.canonical_rune: "rune.<code>" from native loot as the rune piece "rune:<code>" (unchanged when the code is
	// unknown or the data is closed). CanonicalBag repairs a whole bag in place, merging counts, for older saves.
	FString CanonicalItem(const FString& Id);
	static void CanonicalBag(const UObject* WorldContext, TMap<FString, int32>& Bag);
	// Items.log_text: the item's type line and name from texts.res.
	FString ItemLogText(const FString& Id, int32 Count = 1);
	// A texts.res entry's first line, trimmed ("" when missing).
	FString TextLine(const FString& Key);
	int32 TextLineReads = 0;  // lines read from the archive (load audit LDP-23d4b0b: a repeat asks the kept table)
	const FString* VillagePersona(int64 ScriptId);
	// A tip's whole text (GameData.text, stripped): its title line and the
	// lines under it (TextLine keeps the first only).
	FString TipText(const FString& Key);
	// The prototype's name in the edition's language (texts.res "unit ..." / "pers ...").
	FString UnitTitle(const FString& Prototype);

	static UMaterialInterface* LoadBase(const TCHAR* Path);

private:
	TSharedPtr<FEIGameDataCache> Cache;
	uint64 Generation = 0;
	friend class FEILmpDataFollowsTheFolderTest;  // CursedLands.Lmp.DataFollowsTheFolder
	friend class FEIDataReloadDropsMouthsTest;  // CursedLands.Data.ReloadDropsMouths

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> Meshes;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> Textures;

	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UMaterialInstanceDynamic>> FigureMaterials;

	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UMaterialInstanceDynamic>> LayeredMaterials;

	// "mask|kind|levels" -> wound layer (null: none present). Cleared past 256.
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UTexture2D>> Wounds;

	// How each figure atlas was made, for its mouth composites.
	struct FTextureSource
	{
		FString Mask, Texture;
		TArray<FString> Layers;
		bool bLayered = false, bAnisotropic = false;
	};
	TMap<uint32, FTextureSource> TextureSources;  // by the texture's unique id
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UTexture2D>> Mouths;
};
