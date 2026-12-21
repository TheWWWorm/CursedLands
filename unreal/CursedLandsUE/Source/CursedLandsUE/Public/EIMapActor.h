#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats.h"
#include "EIFormats_ambient.h"
#include "EIFormats_gfx.h"
#include "EIFormats_lights.h"
#include "EIFormats_sight.h"
#include "EIFormats_navheight.h"
#include "EIFormats_surface.h"
#include "Async/Future.h"
#include "MeshDescription.h"
#include "EIFormats_water.h"
#include "RHI.h"
#include "EIFormats_camerafade.h"
#include "EISaveGame.h"
#include <set>
#include "Async/Future.h"
#include "EIMapActor.generated.h"

// Stored in the same order as the files. Old saves have only ordinary AddMob calls.
enum class EEIMobLoad : uint8 { Once, Repeat, ObjectsOnly };
// CL-979: the load mode of added file I of Files, for a save, a scene and a guest's view. No list: all Once (an old save).
// False: a list of another length or an unknown mode.
inline bool EIReadMobLoad(const TArray<uint8>& Modes, int32 Files, int32 I, EEIMobLoad& Out)
{
	Out = EEIMobLoad::Once;
	if (Modes.IsEmpty()) return true;
	if (Modes.Num() != Files || !Modes.IsValidIndex(I) || Modes[I] > uint8(EEIMobLoad::ObjectsOnly)) return false;
	Out = EEIMobLoad(Modes[I]);
	return true;
}

class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UTexture2D;
struct FEIMapData;
namespace ei { class Mob; namespace scenery {struct Bounds;} }

// A .mob UNIT record for spawning a native unit actor (play mode).
namespace ei { namespace nav { class Grid; struct CellSource; struct ObjectSource; } }
namespace ei { namespace falls { class Surface; } }

// One UNIT_LOGIC descriptor (ei::MobLogic) in Unreal terms: 0 the normal
// one, 1-4 the ones used when that alarm is raised.
USTRUCT(BlueprintType)
struct FEIUnitLogic
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) int32 LogicModel = 0;
	UPROPERTY(BlueprintReadOnly) int32 Aggression = 0;
	UPROPERTY(BlueprintReadOnly) float GuardRadius = -1.0f;  // cm; < 0: ai.reg GuardRadius
	UPROPERTY(BlueprintReadOnly) float HelpRadius = -1.0f;   // metres
	UPROPERTY(BlueprintReadOnly) FVector Home = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly) TArray<FEIPatrolPoint> Patrol;
	UPROPERTY(BlueprintReadOnly) int32 AlarmCond = 0;
	UPROPERTY(BlueprintReadOnly) int32 AlarmRaise = 0;
	UPROPERTY(BlueprintReadOnly) int32 AlarmUse = 0;
	UPROPERTY(BlueprintReadOnly) bool bAlwaysActive = false;
};

USTRUCT(BlueprintType)
struct FEIUnitSpawn
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly) FString Template;
	// A network character's chosen voice prototype (AUD-5a0db2b); empty: the prototype's own voice.
	UPROPERTY(BlueprintReadOnly) FString Voice;
	UPROPERTY(BlueprintReadOnly) FString Texture;
	UPROPERTY(BlueprintReadOnly) FString Prototype;
	UPROPERTY(BlueprintReadOnly) FString Name;
	UPROPERTY(BlueprintReadOnly) int64 Nid = 0;                             // the .mob NID (script object id)
	UPROPERTY(BlueprintReadOnly) FVector Complexion = FVector::ZeroVector;  // EI order
	bool bRetired = false;  // CL-730: a retired side quest's record, keeping its saved row's place; no actor spawns
	bool bUsePrototypeFace = false;  // Campaign protagonists keep their authored face as their body changes.
	int32 Skin = -1;  // ei::gear::Unit::skin: -1 the prototype's, ei::gear::PlainSkin a story NPC's plain face (GitHub #311)
	FString LookRace;  // ei::gear::Unit::race: an Autochess rank's look race (CL-548); empty: the prototype's base race
	UPROPERTY(BlueprintReadOnly) TArray<FString> Parts;
	// UNIT_ARMORS / UNIT_WEAPONS; without them the prototype's wears and weapon.
	UPROPERTY(BlueprintReadOnly) bool bHasArmors = false;
	UPROPERTY(BlueprintReadOnly) TArray<FString> Armors;
	UPROPERTY(BlueprintReadOnly) bool bHasWeapons = false;
	UPROPERTY(BlueprintReadOnly) TArray<FString> Weapons;
	// UNIT_QUICK_ITEMS / UNIT_QUEST_ITEMS: carried, found on the body.
	UPROPERTY(BlueprintReadOnly) TArray<FString> QuickItems;
	UPROPERTY(BlueprintReadOnly) TArray<FString> QuestItems;
	// The .mob record's own stats block when it applies (Combat.mob_imports,
	// EIFormats_mobimport.h): laid over the prototype, and its HP / stamina.
	UPROPERTY(BlueprintReadOnly) TArray<int32> ImportStats;
	// CL-638: an importing record casts its own spells (UNIT_SPELLS), not the prototype's.
	UPROPERTY(BlueprintReadOnly) bool bImportSpells = false;
	UPROPERTY(BlueprintReadOnly) TArray<FString> ImportSpells;
	UPROPERTY(BlueprintReadOnly) FVector Location = FVector::ZeroVector;    // ground point, UE
	float ScriptPlacementZ = 0.0f;  // original UNIT record's relative Z, metres
	UPROPERTY(BlueprintReadOnly) float Yaw = 0.0f;                          // degrees, UE
	UPROPERTY(BlueprintReadOnly) int32 Side = -1;                           // OBJ_PLAYER; the party is 0
	UPROPERTY(BlueprintReadOnly) int32 LogicModel = 0;                      // 1 guard, 2 patrol, 3 sentry, 5 alarm guard
	UPROPERTY(BlueprintReadOnly) int32 Aggression = 0;                      // 0 standard, 1 revenge, 2 corpse watcher, 3 fear
	UPROPERTY(BlueprintReadOnly) float GuardRadius = -1.0f;                 // cm; < 0: ai.reg GuardRadius
	UPROPERTY(BlueprintReadOnly) float HelpRadius = -1.0f;                  // metres; < 0: ai.reg CallForHelpRadius
	UPROPERTY(BlueprintReadOnly) FVector Home = FVector::ZeroVector;        // guard point, else Location
	UPROPERTY(BlueprintReadOnly) TArray<FEIPatrolPoint> Patrol;             // logic model 2's route
	UPROPERTY(BlueprintReadOnly) TArray<FEIUnitLogic> Logics;               // every descriptor (the fields above: [0])
};

// One original island built at runtime from the player's own data: terrain
// sectors, liquid surfaces, placed figures (instanced per mesh and texture)
// and the .mob lights. Nothing is cooked; see unreal/README.md.
UCLASS()
class CURSEDLANDSUE_API AEIMapActor : public AActor
{
	GENERATED_BODY()

public:
	AEIMapActor();

	// LDP-e42b6a8 (owner, Q-92): prepare a zone's terrain atlas on a worker (the new campaign's start zone while the
	// intro film plays); its LoadMap takes it. Nothing of the world exists or runs until the level opens.
	static void PrefetchStartAtlas(const UObject* Context, const FString& MapName);

	bool LoadMap(const FString& GameRoot, const FString& MapName, const FString& MobName, bool bUnits, bool bLightShadows,
		FString& OutError, const AEIMapActor* ArenaAtlasSource = nullptr);
	// Optional per-map arena construction; ordinary campaign defaults remain
	// empty. These never change files or another map instance's decoded data.
	std::function<std::unique_ptr<ei::Terrain>(const ei::ResArchive&, const std::string&)> TerrainFactory;
	std::function<ei::Mob()> SceneryFactory;
	std::function<void(ei::Mob&,const ei::Terrain&,std::vector<ei::PlacedPart>&,std::vector<std::shared_ptr<ei::FigModel>>&)> SceneryPartsFactory;
	// Explicit arena world->local coordinate adaptation. Campaign map helpers
	// keep their historical global EI contract when this is false.
	bool bArenaCoordinates = false;
	FVector2D TerrainLocalEI(float X, float Y) const;

	// Baked levels (EIImportCommandlet): only the heights, for the camera route.
	bool LoadHeights(const FString& GameRoot, const FString& MapName, FString& OutError);

	// EI ground height (metres) at EI x, y (metres).
	float HeightAtEI(float X, float Y) const;
	// CL-226: the drawn land at an EI point whose walked height is Z (metres): gfx_soft_ground lifts the land mesh
	// by the soft layer (sand and snow), units stand on the authored height. A floor above the land keeps Z.
	float DrawnGroundAtEI(float X, float Y, float Z) const;
	// GitHub #237: an EI point (metres) under a lava surface (ei::water::underLava). The original draws lava opaque
	// with depth writes, so the torch fires set in a lava bed show nothing; the port's lava is translucent.
	bool UnderLavaEI(float X, float Y, float Z) const;
	// Torch fires under lava: their sprites, haze and halo are not made (their light stays).
	int32 TorchesUnderLava = 0;
	std::optional<double> AuthoredFloorRayFraction(const FVector& Start, const FVector& End) const;
	// Continuous authored ground, separate from terrain-only and quantized AI queries.
	float StandableHeightAtEI(float X, float Y) const;
	// Campaign Grid locomotion's layered support, in Unreal centimetres.
	float GridStepGroundZ(const FVector& FromFeet, const FVector& At) const;
	uint64 AuthoredFloorRevision() const;
	std::optional<ei::navheight::FloorContact> AuthoredFloorNearEI(float X, float Y, float Z, float Tolerance) const;
	std::optional<float> AuthoredFloorHeightAtEI(float X, float Y, ei::navheight::FloorSurface Surface) const;
	// The level's map actor, null without one.
	static const AEIMapActor* Find(const UObject* Context);
#if WITH_DEV_AUTOMATION_TESTS
	static uint64 LookupTraversalCount();
#endif
	// The AI's sight through tree crowns (NavGrid.ray, ei::sight): every object
	// with "CROWN*" parts as box spans. SightRay between two Unreal points is 1
	// clear, x 0.99 a half-metre step through a crown and 0.0001 through the
	// column round a trunk. Sight and direct-control queries use IgnoreSightPass
	// to skip authored "CROWN*" and "EMPTY*" collision components.
	float SightRay(const FVector& A, const FVector& B) const;
	void IgnoreSightPass(struct FCollisionQueryParams& Params) const;
	ei::sight::Spans CrownSpans;
	TArray<TWeakObjectPtr<class UPrimitiveComponent>> SightPass;
	FVector2D SizeEI() const;

	// Name -> milliseconds or counts, reported by the benchmark.
	TMap<FString, double> Stats;
	// CameraFade (cam_see_through): the eye and the heroes' feet (Unreal cm), a
	// frame of fading; Clear drops every fade at once. EIMapSeeThrough.inl.
	void SeeThroughUpdate(const FVector& EyeCm, const TArray<FVector>& FeetCm, float Dt);
	// PAR-8b51549: the scenery objects within Range metres of the EI point (X, Y), each as (x, y, footprint radius,
	// top) in EI metres, for the Original camera's clamp (ei::camera::eyeAboveObjects); objects over 100 skipped.
	void CameraObstacles(float X, float Y, float Range, TArray<FVector4f>& Out);
	void SeeThroughClear();
	// Smoke: a spot on the ground with a tall object between it and this eye.
	bool SeeThroughFootBehind(const FVector& EyeCm, FVector& OutFootCm, bool bLeverOnly = false);
	// Ground nav areas (area:cells/boxes) and the ground types under water (type:cells).
	FString GroundNavAreas, GroundUnderWater;
	// gfx_soft_ground (soft_ground_deform): installs the dense snow tiles a
	// track mark covers (EI metres), at most SoftMaxTiles, the oldest evicted.
	void InstallSoftTiles(float X0, float Y0, float X1, float Y1);
	// AUD-d3073e4 (soft_ground_deform _process): a tile no track has marked for TrackLife (240 s, when the shader has
	// faded its last track) goes back to the coarse land. Returns the tiles retired at Now (world seconds, the clock
	// InstallSoftTiles stamps). UpdateSoftGround runs it once a second.
	int32 RetireSoftTiles(double Now);
	// Installed tiles now / at most / evicted, patches (sectors with installed
	// tiles) now, patch builds, the patches' triangles now, game-thread mesh
	// build ms (total, largest) and the workers' split ms.
	int32 SoftInstalledNow = 0, SoftInstalledPeak = 0, SoftEvicted = 0, SoftPatches = 0, SoftBuilds = 0, SoftTriangles = 0;
	int32 SoftRetired = 0;  // tiles whose tracks had faded (RetireSoftTiles)
	int32 SoftStale = 0;  // worker patches dropped because their sector changed while they ran (AUD-77f86ba)
	double SoftBuildMs = 0.0, SoftBuildMaxMs = 0.0, SoftSplitMs = 0.0;
	int32 SoftSectorCount() const { return int32(SoftSectorList.size()); }

	// Set before LoadMap: cook collision for terrain and scenery (traces, navmesh).
	bool bCollision = false;
	// Presentation-only network maps still need terrain/scenery query traces,
	// but do not construct movement-cost navigation areas. Campaign default stays on.
	bool bBuildNavigation = true;
	// Set before LoadMap: leafy flora in M_EIFigureFoliage (UEIWindSubsystem's sway; option Wind in foliage).
	bool bWind = false;
	// Set before LoadMap: the original water's vertex waves and their specular on the map's wave clock (the map's
	// EnableWaterWaves, on by default). They belong to the original, so neither Wind in foliage nor Water and lava
	// effects turns them off (GitHub #236: the Original preset left water and lava still).
	bool bVertexWaves = false;
	bool bNoTorches = false;
	// Set before LoadMap: reference scenery for the wiki's location scene (CL-653, WikiScenePreview), built in a world
	// of its own. It moves no loading cover, keeps no map for reuse, merges no side quest and adds no water mirror or
	// ground volume: nothing outside its own world sees it.
	bool bReferenceOnly = false;
	// Objects of these templates (lower case) are not built: their records
	// stay in SkippedObjects for an animated copy (the main menu's signpost).
	TSet<FString> SkipTemplates;
	struct FSkippedObject
	{
		FString Template, Texture;
		FVector Location = FVector::ZeroVector;  // the object's origin (ground + its z)
		FQuat Rotation = FQuat::Identity;
		FVector Complexion = FVector(0.5);
		TArray<FString> Parts;
	};
	TArray<FSkippedObject> SkippedObjects;
	// The water's wave clock (EIWaterWaves at DefaultWindForce); held while paused.
	ei::waves::State Waves;
	void SetWaveWind(const ei::Vec3& Direction, float Strength);
	float DefaultWaveForce = ei::waves::State().force;
	int32 WaveUpdates = 0;
	// GitHub #236: the original's animated liquid tiles (ei::water::TileAnim), stepped on the wave clock's ticks, and
	// how often their frames went to M_EIWater's TileFrames. Empty with gfx_water (it shows each tile's average).
	ei::water::TileAnim TileAnim;
	int32 TileAnimTick = 0, TileFrameUploads = 0;
	// The nearest liquid cell whose material has waves (smoke tests); false when none.
	bool NearestWaveWater(const FVector& Near, FVector& Out) const;
	// gfx_firelight: the torch fires flicker (ei::lights::fireFlutter); gfx_lava_light:
	// up to 6 pooled lights on the exposed lava banks round the focus (smoke counts).
	int32 NumTorchLights() const { return Torches.Num(); }
	// AUD-99f648e: a TORCH record's flame point where its object stands now (the scenery's current place plus the
	// record's torch offset); false once the object was removed. The light, the halo, the fire and the haze follow
	// the object through ApplySceneryChanges, the one path of a script's move or removal, a save's replay and a
	// guest's copy of the host's scene.
	bool TorchFlameAt(const ei::MobObject& O, ei::Vec3& Out) const;
	void BindTorchFire(const ei::MobObject& O, class AEIParticles* Particles, int32 Fire, class UStaticMeshComponent* Haze);
	// A torch's light and fire now (tests): false for no such torch; bLit false once it went out.
	bool TorchStateForTest(int64 Nid, FVector& Light, bool& bLit, ei::Vec3& Fire, bool& bBurning) const;
	// gfx_torch_glow: the torches' night halos (M_EIHalo) and the last strength.
	int32 TorchHalos = 0;
	float HaloNight = 0.0f;
	UMaterialInstanceDynamic* GetTerrainMaterial() const { return TerrainMaterial; }
	UMaterialInstanceDynamic* GetWaterMaterial() const { return WaterMaterial; }
	// gfx_water_reflections: the water on M_EIWaterSSR (Natural, Mirror) or M_EIWater (Off, Ray
	// traced), its parameters carried over; the mirror (water_reflection.gd) beside it.
	void SetWaterScreenSpaceReflections(bool bOn);
	// CL-489: the water's Specular lifted while the planar mirror is shown (ei::watermirror::mirrorSpecular).
	void SetWaterMirrorStrength(bool bOn);
	bool bWaterMirrorStrength = false;
	bool WaterScreenSpaceReflections() const { return bWaterSSR; }
	TWeakObjectPtr<class AEIWaterMirror> WaterMirror;
	int32 WaterMaterialSwaps = 0;
	int32 LavaLightsShown = 0, LavaScans = 0, LavaCells = 0;
	// GitHub #237: lava lights made flat over their range (FlattenLavaLight), not inverse-square.
	int32 LavaFlatLights = 0;
	void FlattenLavaLight(class UPointLightComponent* L);
	int32 NumLavaLightComponents() const { return LavaLights.Num() + LavaFadeLights.Num(); }
	int32 ProfiledMaterials = 0;  // gfx_materials: figure materials off the dull default
	int32 UpscaledTextures = 0, LeafMasks = 0;  // gfx_hd_textures, gfx_foliage_light
	int32 LeafMasksBuilt = 0;  // gfx_foliage_light's masks made at the load (none without the option)
	int32 DonorPigments = 0;  // gfx_foliage_light: recolours read from their donor's pigment
	int32 CausticTiles = 0;  // gfx_caustics: admitted bed tiles
	int32 RunningVertices = 0;  // gfx_water_current: grid vertices with a running current
	int32 LavaVertices = 0, SwampVertices = 0, SurfVertices = 0;  // water vertices drawn as lava / swamp / surf
	int32 WaterContacts = 0, PeakWaterContacts = 0;  // gfx_water_interaction
	ei::water::waves::Field WaveField;  // gfx_water_waves
	int32 WaveUploads = 0;
	int32 ContactParts = 0;  // gfx_ground_contact: placed scenery parts with a contact band
	bool bGroundContact = false;  // the ground runtime virtual texture is drawn
	// gfx_ambient_particles: every merged scenery part's mesh box and the
	// swaying broadleaf trees (Habitats boxes / trees), and the rain cover's
	// highest solid scenery triangle per 1 m cell (the floors overhead).
	ei::ambient::Scenery AmbientScenery;
	float CoverAt(float X, float Y) const;
	float CausticSun = 0.0f;

	// Every .mob UNIT record, filled by LoadMap whether or not units are drawn here.
	UPROPERTY(BlueprintReadOnly, Category = "EI")
	TArray<FEIUnitSpawn> UnitSpawns;

	// The .mob diplomacy table (world.gd relation): 0 friend, 1 neutral, 2 hostile.
	int32 Relation(int32 SideA, int32 SideB) const;
	static int32 ReadRelation(const AEIMapActor* Map, int32 SideA, int32 SideB);
	// world.gd set_relation: one row's entry (script SetDiplomacy).
	void SetRelation(int32 SideA, int32 SideB, int32 Value);
	// A point light at an absolute EI position (metres), radius in metres: the
	// .mob lights, torch fires and the level script's CreatePointLight.
	// bOriginal: the original light model's response (the map's LIGHT records,
	// script point lights): full light at the centre, falling off as 1 - d^2 / r^2.
	// Otherwise an inverse-squared light of full light x radius candelas.
	class UPointLightComponent* AddPointLight(const FVector& AtEI, const FLinearColor& Color, float RadiusM, bool bShadows = false, bool bOriginal = false);
	// A pooled lava light of any map: local_lighting.gd reserves two shadow places for them.
	static bool IsLavaLight(const class UPointLightComponent* Light);
	// The .mob LEVER objects (switches, gates, doors, chests), by NID.
	class AEILever* FindLever(int64 Nid) const;
	bool ScriptObjectBounds(int64 Nid, ei::Vec3& Local, ei::Vec3& Centre) const;
	// side_quests.gd prepare_levers (AUD-94c3446): the multiplayer map's levers marked for the merged side quest
	// (OBJ_QUEST_INFO) that this zone has, with the state the quest starts them in (nid, state).
	const TArray<TPair<int64, int32>>& QuestLeverStarts() const { return QuestLevers; }
	// CL-732 (Q-184 A): the levers a side quest that no longer plays here had marked, with the campaign map's own
	// state (nid, state). The quest's use left them off and disabled; the campaign's story uses them again
	// (z19q3's TCP-A / TCP-B for q72h's portal).
	const TArray<TPair<int64, int32>>& RetiredQuestLeverStarts() const { return RetiredQuestLevers; }
	const TMap<int64, TObjectPtr<class AEILever>>& AllLevers() const { return Levers; }
	// The .mob's objects and decoded level script (for UEIScriptSubsystem).
	const ei::Mob* MobData() const;
	// The active side quest merged into this zone (-EISideQuest=<id>) and its
	// .mob script; null (Id empty) without one.
	const std::string* SideQuestScript(std::string& Id) const;
	FString SideQuest() const;
	const ei::Terrain* TerrainData() const;
	// GetZValue's quantized half-metre AI cell height, authored BASE floors included.
	// Height queries do not change movement terrain sampling; scene updates keep render/collision/query owners together.
	double QuantizedHeightAtEI(float X, float Y) const;
	// world.gd ground_at: a creature stands on the terrain or an authored BASE floor. A floor
	// contact on this map's scenery (a fir's branches, a camp fire's logs) more than 0.5 m
	// above that height is refused; true without a height grid or on the arena board.
	bool StandsOnFloor(const FVector& Impact) const;
	// Original Catacombs control XY from scripts/old saves translates once; custom coordinates stay intact.
	ei::Vec3 MovedObjectPosition(int64 Nid,const ei::Vec3& Position) const;
	bool SetQueryObjectPosition(int64 Nid, const ei::Vec3& Position);
	bool RemoveQueryObject(int64 Nid);
	void SetQueryObjectMorph(int64 Nid, float Morph);
	// NavGrid.build_start from this map's terrain and objects (UEIGridNav).
	bool NavGridSources(ei::nav::CellSource& Cells, std::vector<ei::nav::ObjectSource>& Objects) const;
	std::vector<ei::navheight::ObjectChange> QuerySceneChanges() const;
	bool RestoreQuerySceneChanges(const std::vector<ei::navheight::ObjectChange>& Changes);
#if WITH_DEV_AUTOMATION_TESTS
	int32 RejectSceneryBuildCountdownForTest=0;
	// A scenery object's current map-relative position (false: no such object).
	bool SceneryPositionForTest(int64 Nid, ei::Vec3& Out) const;
	const ei::GameData* OwnedGameDataForTest() const;
	void InitializeQueryFixture(std::unique_ptr<ei::Terrain> Terrain, const ei::Mob& Mob,
		const std::map<std::string,std::shared_ptr<const ei::FigModel>>& Models);
#endif
	// vm.gd _add_mob / world.gd add_mob_objects (script AddMob): another
	// .mob loaded into the running zone once (AddedMobs, compared ignoring
	// case). Its UNIT records are appended to UnitSpawns from the returned
	// index (the game mode spawns them); its other objects with a template
	// and a NID the zone lacks join it: levers, magic traps, scenery parts
	// and torch lights. Out: the loaded .mob (its script) with only its units
	// and the objects that joined. INDEX_NONE when it was added before or
	// cannot be read.
	int32 AddMob(const FString& File, ei::Mob& Out, EEIMobLoad LoadMode = {});
	// A .mob's UNIT record as a spawn (a companion hired from another map's record).
	FEIUnitSpawn MapUnitSpawn(const ei::MobObject& O) const { return UnitSpawnFor(O); }
	TArray<FString> AddedMobs;
	TArray<uint8> AddedMobModes;
	int32 ReceivedMobCount = 0;  // co-op scenery transport cursor for this map
	// The added .mobs' quest carriers (CL-175): each unit's runtime NID (renumbered when the zone had it) and
	// its questInfo, which the zone's own mob (MobData) never lists.
	std::vector<std::pair<int64_t, std::string>> AddedQuestUnits;
	// Each added .mob's (file lower case, script) for a restarted script.
	std::vector<std::pair<std::string, std::string>> AddedScripts;
	int32 AddedSceneryParts = 0, RenumberedUnits = 0;
	int32 AddedMobReads = 0;  // AUD-c23426e: files AddMob read (a repeated name is refused before its read)
	int32 ZoneUnitSpawns = 0;  // the zone's own records (before any AddMob)
	// CL-324: how many restored AddMob files have their units before the side quest's (set before LoadMap from the
	// restored save; saved with the zone). Above 0 the quest's unit records wait for PlaceQuestUnits.
	int32 QuestUnitsAfterMobs = 0;
	// CL-730: the side quest overlays the spawns hold, in order (saved with the zone; the active one's AfterMobs is
	// QuestUnitsAfterMobs).
	TArray<FEISavedQuestOverlay> QuestOverlays;
	// The side quest's waiting unit records join the spawns here (once; nothing when none wait).
	// AfterMobs: the overlays placed after that many restored AddMob files (-1: every one still waiting).
	void PlaceQuestUnits(int32 AfterMobs = -1);
	int64 LastRuntimeId = 1500000000;  // world.gd _next_uid

	// ei::play::WaterCell of the ground under an Unreal location for a standing
	// human (class height 1.6 m): 0 dry, 1 shallow, 2 wading, 3 closed.
	int32 WaterCellAt(const FVector& Location, float ClassHeight = StandingClassHeight) const;
	// AUD-dab6481: the water under a unit's feet. On an authored floor (a bridge deck) it is dry, as the grid's BASE
	// floor clears its cell's depth (nav_grid.gd, Grid::applyFloor); elsewhere WaterCellAt.
	int32 FeetWaterCellAt(const FVector& Feet, float ClassHeight = StandingClassHeight) const;
	// The water band of a point (UEINavArea_Deep<N>): how many of the classes
	// 1, 2, 3, 5, 4, 6, 7 (by height) its water closes, 0 when none.
	int32 WaterBandAt(const FVector& Location) const;
	static constexpr float StandingClassHeight = 1.6f;

	// Script SetWaterLevel (world.gd set_water_level -> terrain.gd
	// set_water_offset): liquid material Mat stands Offset metres from its
	// authored level. Its water parts move, its cells' levels follow (wading,
	// contacts, the land's TerrainCells); once it stops moving the water and
	// ground navigation are rebuilt.
	void SetWaterOffset(int32 Mat, float Offset, bool bMoving);
	// A level that stopped moving rebuilds the navigation and the waterfalls
	// once for all materials settled together (SetWaterOffset marks it).
	void FlushWaterRebuild();
	bool bWaterRebuildPending = false;
	// terrain.gd set_water_offset: the river current (_refresh_water_current,
	// rebuilt from the final levels) and the caustic bed (the level[] uniform)
	// follow every level change, once per tick (FlushWaterRebuild).
	void RefreshWaterFx();
	void RefreshPathTracedFoliage(bool bPathTraced);
	bool bWaterFxDirty = false;
	int32 FlowBuilds = 0, CausticBedUploads = 0;
	float FlowBuildMs = 0.0f;
	// The bed's caustic amount and depth at an EI point (terrain_bed over the
	// uploaded texels) and the current at the nearest grid vertex.
	FVector2D CausticBedAt(float X, float Y, float Z) const;
	FVector2D FlowAt(float X, float Y) const;
	float WaterOffset(int32 Mat) const { const float* O = WaterOffsets.Find(Mat); return O ? *O : 0.0f; }
	// The liquid level of the 1 m cell under an EI point (-INF without water).
	float WaterLevelAtEI(float X, float Y) const;
	int32 WaterOffsetCalls = 0, WaterNavRebuilds = 0, WaterPartsMoved = 0;

	// Plays each unit's idle cycle (rigid parts, as the remake); -EIFreeze
	// keeps the rest pose, like the remake benchmark's --bench-frozen.
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	FString LoadTerrainMeshes(const FString& MapName, const AEIMapActor* ArenaAtlasSource);
	void AddTerrainHull(UStaticMesh* Hull);
	// Terrain: the zone's #res .mpr (the quest's #res names it); MobName: its object map (LMP's quest key).
	void MergeSideQuest(const FString& Terrain, const FString& MobName);
	// The overlays' unit NIDs placed after that many saved AddMob files (CL-324, CL-730).
	std::vector<std::pair<int32, uint32_t>> WaitingQuestUnits;
	std::set<uint32_t> RetiredQuestUnits;  // CL-730: units of a merged overlay whose quest no longer plays
	TArray<TPair<int64, int32>> QuestLevers;
	TArray<TPair<int64, int32>> RetiredQuestLevers;
	// A .mob UNIT record as a spawn (its logics, patrol, gear, place).
	FEIUnitSpawn UnitSpawnFor(const ei::MobObject& O) const;
	// The TORCH record's flickering fire light and halo.
	void AddTorchLight(const ei::MobObject& O);
	void PlaceAddedScenery(const ei::Mob& Extra);
	int32 RegisterSceneryPart(const ei::PlacedPart& Part,UMaterialInstanceDynamic* Material,bool bSways,float Stiffness,const ei::scenery::Bounds& Bounds,bool bCacheOnly=false);
	int32 RegisterSceneryPart(const ei::PlacedPart& Part,const ei::MobObject& Record,UMaterialInstanceDynamic* Material,bool bSways,float Stiffness,const ei::scenery::Bounds& Bounds,int64 Key,bool bCacheOnly=false);
	bool ApplySceneryChanges(const std::vector<ei::navheight::ObjectChange>& Changes);
	void RefreshSceneryCaches(int64 Nid);
	void UploadSceneryCover();
	void NotifySceneryChanged(const TArray<FBox2D>& Bounds);
	struct FSeeThroughObject
	{
		int64 Nid = 0;
		int32 Id = -1;
		ei::camerafade::Box Box;
	};
	TArray<FSeeThroughObject> SeeThroughObjects;
	TMap<int64, float> SeeThroughCurrent, SeeThroughWant;
	TSet<int64> SeeThroughOn;
	TMap<int32, int32> SeeThroughChunks;
	TArray<uint8> SeeThroughTexels;
	int32 SeeThroughNextId = 0;
	bool bPlacingAddedMob = false;
	// A fade's key: an object's NID, or for a lever -1 - NID (it has no merged part).
	static int64 SeeThroughLeverKey(int64 Nid) { return -1 - Nid; }
	AEILever* SeeThroughLever(int64 Key) const { return Key < 0 && Key != MIN_int64 ? FindLever(-1 - Key) : nullptr; }
	float SeeThroughScan = 0.0f;
	bool bSeeThroughBuilt = false, bSeeThroughTexelsDirty = false;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> SeeThroughTexture;
	UPROPERTY(Transient) TMap<TObjectPtr<UMaterialInstanceDynamic>, TObjectPtr<UMaterialInstanceDynamic>> SeeThroughMaterials;
	UPROPERTY(Transient) TMap<TObjectPtr<UMaterialInstanceDynamic>, TObjectPtr<UMaterialInstanceDynamic>> SeeThroughPlain;
	UMaterialInstanceDynamic* SeeThroughMaterial(UMaterialInstanceDynamic* Plain);
	void SeeThroughBuild();
	bool SeeThroughHides(int64 Nid, const ei::Vec3& Eye, const ei::Vec3& Target);
	void SeeThroughApply(int64 Nid, float Alpha);
	void SeeThroughUpload();
	UPROPERTY(Transient) TObjectPtr<UTexture2D> SceneryCoverTexture;
	void AddQueryObjects(const ei::Mob& Mob, const std::vector<ei::PlacedPart>& Parts);
	struct FUnitInstance
	{
		int32 Group, Instance, Unit, Link;
	};
	void AnimateUnits(float Time);
	void BuildWaterNavigation();
	void BuildGroundNavigation();
	// The two navigation box sets again, after a water level change.
	void RebuildNavigation();
	TArray<TWeakObjectPtr<class UBoxComponent>> NavBoxes;
	// SetWaterLevel: each liquid material's water parts (one per sector), the
	// authored cell levels, the cells by material, the offsets in force.
	TMap<int32, TArray<TWeakObjectPtr<UStaticMeshComponent>>> WaterParts;
	std::vector<float> WaterBase;
	std::map<int, std::vector<int>> WaterCellsOf;
	TMap<int32, float> WaterOffsets;
	void UnitPoses(float Time, TArray<TArray<FTransform>>& Out);
	TArray<FUnitInstance> UnitInstances;
	friend class FEIRayShadowsRetiredLavaTest;
	void UpdateLights(float DeltaSeconds);
	void ApplyPathTracedFoliage(const class UEIDaylightSubsystem* Day, bool bRefreshGain);
	bool bPathTracedFoliage = false;
	bool bPathTracedFoliageFill = false;
	float PathTracedFoliageFill = 0.0f;
	// gfx_water_interaction: the wading units' contacts (ei::water::Contact) to M_EIWater.
	void UpdateContacts(float DeltaSeconds);
	TMap<TWeakObjectPtr<AActor>, ei::water::Contact> Contacts;
	// The waders admitted this frame (water_interaction.gd inputs): only they stamp the wave field (AUD-b8271d9).
	TSet<TWeakObjectPtr<AActor>> ContactInputs;
	// gfx_soft_ground: a land sector with snow tiles, its lifted mesh arrays,
	// its coarse component and the patch of its installed tiles split 16 x 16
	// (the patch mesh kept alive by Meshes).
	struct FSoftSector
	{
		ei::MeshArrays Lifted;
		std::vector<int32_t> Tiles;
		int32 Sx = 0, Sy = 0;
		TWeakObjectPtr<UStaticMeshComponent> Coarse, Patch;
		UStaticMesh* PatchMesh = nullptr;
		std::vector<int32_t> Shown;  // the tiles the patch covers (sunk in the coarse mesh)
		bool bDirty = false;
		// AUD-77f86ba (soft_ground_deform revision): bumped whenever the sector's tiles or its neighbours' change, so
		// a worker's patch from an older set is dropped instead of shown.
		uint32 Revision = 0;
	};
	std::vector<FSoftSector> SoftSectorList;
	TMap<int32, int32> SoftSectorAt;  // sy * sectorsX + sx -> SoftSectorList index
	TMap<int32, double> SoftInstalled;  // tile id -> its last mark (seconds)
	struct FSoftSplit
	{
		FMeshDescription Desc;
		bool bFilled = false;
		int32 Triangles = 0;
		double Ms = 0.0;
	};
	TFuture<TSharedPtr<FSoftSplit>> SoftPending;
	int32 SoftPendingIndex = -1;
	uint32 SoftPendingRevision = 0;  // the sector's revision the pending worker was started from
	std::vector<int32_t> SoftPendingTiles;
	double SoftNextBuild = 0.0;
	double SoftNextRetire = 0.0;  // world seconds
	// The tile's sector and its neighbours' rebuild (their masks share the tile's edges).
	void DirtySoftAround(int32 Tile);
	std::unique_ptr<ei::surface::SoftLayer> SoftLayerData;
	bool bSoftDrawn = false;  // the land mesh carries the soft layer's lift (gfx_soft_ground)
	int32 SoftAtlasCount = 1, SoftTileW = 0, SoftTileH = 0;
	// SoftInstalled per tile (G8, 255 installed): M_EITerrain sinks the coarse
	// triangles of the patched tiles under their patch.
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> SoftTileTexture;
	TArray<uint8> SoftTileTexels;
	void UpdateSoftGround();
	void ShowSoftPatch(FSoftSector& S, UStaticMesh* Mesh, std::vector<int32_t> Tiles);
	std::array<bool, ei::water::Materials> LavaFlags{};
	// AUD-6bb614f: the drawn liquid surface the wake contacts are admitted against (water_surface.gd sample).
	TSharedPtr<ei::falls::Surface> ContactSurface;
	const ei::Terrain* ContactSurfaceTerrain = nullptr;
	std::vector<float> ContactPhaseGrid;
	TArray<FLinearColor> ContactTexels;
	FUpdateTextureRegion2D ContactRegion{0, 0, 0, 0, uint32(ei::water::MaxUnits), 3};
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> ContactTexture;
	// GitHub #236: each liquid tile's frame and atlas place (ei::water::tileAnimTexels), R8G8.
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> TileFrameTexture;
	void UploadTileFrames();
	// gfx_water_waves: the propagating wave field round the contacts
	// (ei::water::waves) as the 128 x 128 float WaveField texture.
	std::vector<float> FlowValues;  // the river current per grid vertex (buildCurrent)
	ei::water::CurrentGrid FlowGrid;
	ei::water::CausticBed CausticBedBase, CausticBedShown;  // authored / with the levels
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> FlowTexture;
	// ei::gfx::landSunVisibility under sampled lighting: per grid vertex (visibility, land height).
	void UpdateLandSun();
	void UpdateWaterSun(bool bSampledWater, bool bShowField, const FLinearColor& Size);
	bool bWaterSampled = false;
	bool bWaterSunShown = false;
	friend class FEIWaterUnchangedLevelTest;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> LandSunTexture;
	TArray<TWeakObjectPtr<UStaticMeshComponent>> LandParts;
	TSharedPtr<std::vector<float>> LandSunHeights;
	TFuture<TSharedPtr<std::vector<float>>> LandSunJob;
	int32 LandSunTurn = -1;
	float LandSunHighest = 0.0f;
	bool bLandCastsSun = true;
	bool bLandSunShown = false;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> CausticBedTexture;
	void UploadFlow();
	bool bWaterWaves = false;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> WaveTexture;
	void UpdateWaveField(const FVector& Eye);
	struct FMapLight
	{
		TWeakObjectPtr<class UPointLightComponent> Light;
		float Intensity = 0.0f;
		std::array<float, 3> Colour{};
		float RadiusM = 0.0f;
		float HeightM = 0.0f;
	};
	TArray<FMapLight> MapLights;
	bool bLandRasterChannel = false;
	// The map records in the land's four places, with their share of light (ei::gfx::stepPassPlaces).
	TMap<int32, float> PassMapLights;
	std::array<ei::gfx::PassPlace, 4> PassPlaces;
	bool bPassPlacesReady = false;
	bool bVillageLightMaterial = false;
	bool bLandLightTableActive = false;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> VillageLightTexture;
	TArray<FLinearColor> VillageLightTexels;
	bool BindLandLightTable(const std::vector<ei::gfx::PassLight>& Pass, TConstArrayView<FLinearColor> Colours);
	void UpdateLandLights(const class UEIDaylightSubsystem* Day, float DeltaSeconds);
	struct FTorch
	{
		TWeakObjectPtr<class UPointLightComponent> Light;
		FVector OriginalPosition = FVector::ZeroVector;
		float Range = 0.0f;
		float Intensity = 0.0f, Phase = 0.0f;
		TWeakObjectPtr<UMaterialInstanceDynamic> Halo;
		bool bEnhanced = false;
		int64 Nid = MIN_int64;  // the TORCH object it burns on (AUD-99f648e)
		ei::Vec3 Offset{};      // the record's torch offset from the object
	};
	TArray<FTorch> Torches;
	// A torch's fire and heat haze (AEIParticles), by its object.
	struct FTorchFire
	{
		TWeakObjectPtr<class AEIParticles> Particles;
		int32 Fire = 0;
		TWeakObjectPtr<class UStaticMeshComponent> Haze;
		float Size = 0.0f;
		ei::Vec3 Offset{};
		ei::Vec3 At{};  // where the fire burns now
	};
	TMap<int64, FTorchFire> TorchFires;
	// The torch on object Nid to where the object is now, or out once it was removed.
	void PlaceTorch(int64 Nid);
	UMaterialInstanceDynamic* AddHalo(class UPointLightComponent* Light, float RadiusM);
	ei::lights::LavaField Lava;
	std::vector<ei::lights::LavaSlot> LavaPool;
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UPointLightComponent>> LavaLights;
	// Lit banks a slot has left, burning down where they were (ei::lights::syncLavaFading).
	TArray<TObjectPtr<class UPointLightComponent>> LavaFadeLights;
	std::vector<ei::lights::LavaSlot> LavaFading;
	float LavaScanIn = 0.0f;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> UnitGroups;
	float AnimTime = 0.0f;
	double AnimMs = 0.0;
	int32 AnimFrames = 0;

private:
	std::vector<float> CoverHeights;  // ei::surface::Uncovered where open
	int32 CoverWidth = 0;
	UMaterialInterface* Base(const TCHAR* Path) const;
	UMaterialInstanceDynamic* FigureMaterial(const FString& Texture);
	// Loads, upscales (gfx_hd_textures) and mips the figure atlases in parallel
	// ahead of FigureMaterial, which then only uploads them.
	void PrepareFigureImages(const TArray<FString>& Names);
	struct FPreparedImage
	{
		ei::Image Image;
		bool bMasked = false, bUpscaled = false;
		ei::Image Detail;
		bool bAuthoredDetail = false;
	};
	TMap<FString, FPreparedImage> PreparedImages;
	int32 SharedTextureUses = 0;  // object textures another arena courtyard already made
	// The texture's swaying variant (M_EIFigureFoliage), sharing its texture.
	UMaterialInstanceDynamic* FoliageMaterial(const FString& Texture);
public:
	// The figure and flora materials are made for the lighting planned at the load. A lighting mode chosen in play:
	// their traced response, and flora's still or swaying base (EIGraphicsSettings::RefreshWorld).
	void RefreshLighting();
	// gfx_torch_glow (not under -EINoTorchGlow): fire halos and strong scattering in the mist.
	static bool TorchGlow();
	// The torch lights' largest volumetric scattering, for the play report; 0 without torches.
	float TorchScatterMax() const;
	// The first torch fire's light, for the play report (CL-123).
	const class UPointLightComponent* FirstTorchLight() const { return Torches.Num() ? Torches[0].Light.Get() : nullptr; }
	int32 TorchCount() const { return Torches.Num(); }
private:
	TMap<FString, TObjectPtr<UMaterialInstanceDynamic>> FoliageMaterials;

	TSharedPtr<FEIMapData> Data;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> WaterMaterial;
	bool bWaterSSR = false;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> TerrainMaterial;
	// gfx_ground_contact: the terrain draws into RVT_EIGround as well; the
	// figure materials sample it at their foot, with the per-metre ground
	// heights (GroundHeights, R) and liquid cells (TerrainCells).
	void BindGround(UMaterialInstanceDynamic* M) const;
	UPROPERTY(Transient)
	TObjectPtr<class URuntimeVirtualTexture> GroundRVT;
	UPROPERTY(Transient) TObjectPtr<class ARuntimeVirtualTextureVolume> GroundVolume;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> GroundHeights;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> GroundCells;
	FLinearColor GroundSize = FLinearColor::Transparent;
	int32 ShownWaveTick = -1;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> Meshes;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> Textures;

	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UMaterialInstanceDynamic>> FigureMaterials;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> OtherMaterials;

	UPROPERTY(Transient)
	TMap<int64, TObjectPtr<class AEILever>> Levers;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICampaignSavedLeverMotionTest;
	friend class FEILegacyLeverUseTest;  // CursedLands.Campaign.Lever.LegacyGodotUseExhausted (AUD-5b3fb82)
	friend class FEIMapMechanismLifetimeTest;  // CursedLands.Campaign.Lever.MechanismsLeaveWithTheirMap (AUD-d6dbc1f)
	friend class FEISceneryFadeKeptTest;  // CursedLands.Campaign.Scenery.NoOpMoveKeepsFades (AUD-b1f63f4)
	friend class FEICoopGuestFollowersTest;
	friend class FEIWaterContactsInViewTest;  // AUD-54bf0fd
	friend class FEIWaterContactsShownTest;  // CL-542, AUD-b8271d9
	friend class FEIWaterContactsDrawnTest;  // AUD-6bb614f
	friend class FEIWaterFloodAndLongFrameTest;  // CursedLands.Rendering.Water.FloodAndLongFrame (AUD-1e4212b, AUD-2f86e83)
	friend class FEISoftTilesRetireTest;  // AUD-d3073e4
	friend class FEISoftPatchStaleTest;  // AUD-77f86ba
#endif
	void SpawnLevers();
};
