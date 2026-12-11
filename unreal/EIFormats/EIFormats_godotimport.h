#pragma once
// A Godot save (game/campaign_state.gd to_dict, a Variant dictionary written by
// store_var) as the Unreal port's save (Public/EISaveGame.h), without a world and
// without Unreal: EIFormats_godotvariant.h decodes the file, mapCampaign() below goes
// field by field and gives plain structs named after UEISaveGame's fields, and
// Private/EIGodotImport.cpp copies them into the UObjects and writes the slot.
//
// Godot keeps a zone's units by their .mob id; Unreal by their index in the zone's
// record list. So the mapping needs the installed campaign's records, asked through
// `Context`. Positions stay in EI metres here (x, y) and yaw in Unreal degrees; the
// ground height under a unit is only known in a loaded map, so a unit is written
// without one (Unit::groundPoint) and the load stands it on the ground.
//
// What cannot be mapped is listed in Result::notes in plain English, and the fields
// are listed in handoff/records/save-import-2026-11-07.md with what a player loses.
#include "EIFormats_godotvariant.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ei {
class GameData;
}

namespace ei::godotimport {
using godotvariant::Value;

struct ScriptValue {
	uint8_t kind = 0;  // ei::script::Value::Kind: 0 null, 1 number, 2 text, 3 object, 4 group
	float num = 0;
	std::string str;
	int64_t obj = 0;
	std::vector<int64_t> group;
};

// One persistent script world-effect command (Session._track("fxcmd"): zone.fx), as the port's journal keeps it.
struct FxCommand {
	std::string name;
	int32_t id = 0;
	std::vector<ScriptValue> args;
};

struct Effect {
	std::string name, resist, code;
	int ticks = 0, sense = -1, detect = -1;
	float dmgMul = 1, hpMul = 1, actionsAdd = 0, regenMul = 1, armor = 0, senseAdd = 0, detectAdd = 0, k = -1;
	bool noCast = false;
};

struct Glance {
	float yaw = 0, hold = 0, turnRate = 0;
	bool rest = false;
};

struct Suspicion {
	bool has = false, active = false, busy = false, corpse = false;
	float x = 0, y = 0, destX = 0, destY = 0, l0 = 0, delta = -2, m = 0, glanceYaw = 0, glanceLeft = 0;
	int age0 = 0, ageLast = 0;
	uint8_t orderKind = 0;
	std::vector<float> lookYaw;
	std::vector<int> lookTicks;
	std::vector<int> pendingCorpses, seenCorpses;
};

struct PetXp {
	bool present = false;
	float strength = 25, dexterity = 25, intelligence = 25;
	float healthPerk = 0, manaPerk = 0;
};

struct Unit {
	bool present = true;
	bool untouched = false;     // a record the save does not mention: keeps its map state
	bool groundPoint = true;    // Z is left to the load (the ground at x, y, plus placement)
	bool noPosition = false;    // a waiting record: it keeps the spot it is deployed at
	bool recomputePools = false;  // the load works out the pools from experience and strength
	bool scriptHidden = false;
	float x = 0, y = 0, yaw = 0, placement = 0;
	float hp = 0, mana = 0;
	bool dead = false, looted = false, running = false, controlled = false;
	int side = -1;
	int tameStage = 0, tameSide = -1, tameOriginalSide = -1;
	std::vector<int> peaceSides;
	int merc = -1, villageSide = -1;
	std::string prototype, mobName, lookTemplate, lookTexture;
	std::vector<std::string> lookParts;
	float lookComplexion[3] = {0.5f, 0.5f, 0.5f};
	bool zoneUnit = false, roster = false, pending = false, travelWaiting = false, dismissedMerc = false, petRecord = false;
	std::string travelWaitingZone, petParty, displayName;
	std::vector<int32_t> importStats;
	bool gear = false;
	int gait = 2;
	std::string phaseZone, phaseClip;
	float phaseLock = 0, phaseCooldown = 0, phaseBlowIn = -1, phaseBlowReach2 = -1;  // reach squared in metres
	uint8_t phaseKind = 0;
	int phaseBlowParty = -1, phaseBlowSpawn = -1, phaseBlowAim = -1;
	bool phaseBlowLands = false, phaseBlowBackstab = false;
	int phaseCastParty = -1, phaseCastSpawn = -1;  // phase "cast_target": a paid cast's enemy-bar target
	float phaseCastLeft = 0;  // phase "cast_left", seconds
	int attackParty = -1, attackSpawn = -1;
	std::vector<int> noticedParty, noticedSpawn;
	bool calmBusy = false, calmWalk = false;
	std::vector<Glance> calmLook;
	double calmUntilLeft = -1;
	float calmWalkX = 0, calmWalkY = 0;
	bool aggressive = true;
	int followParty = -1, followSpawn = -1;
	std::vector<float> partFractions;
	std::vector<int> partStates;
	std::vector<std::string> loot;
	int64_t lmpOwner = -1;  // an LMP hero's body: the player whose it is to loot (FEISavedUnit::LmpBodyOwner)
	bool items = false;
	std::vector<std::string> quickItems, questItems;
	std::vector<Effect> effects;
	bool pocketsRolled = false;
	std::vector<std::string> pockets;
	float experience = 0, totalExperience = 0, experienceDebt = 0;
	PetXp petXp;
	std::vector<int> skills;
	std::vector<std::string> trainedPerks;
	// training_refund.gd {"version": 2, "credit"}: the hero's one-time refund credit (AUD-4ae3f87).
	double refundCredit = 0;
	// camp_grants.gd lia_camp_choice as campgrants::encode keeps it (FEISavedUnit::CampChoice); "" none.
	std::string campChoice;
	std::vector<int> grants;
	float build[3] = {0.5f, 0.5f, 0.5f};
	std::vector<std::string> spells;
	bool hasSpells = false;
	std::vector<std::string> armors, weapons, weaponSlots;
	std::vector<float> armorWear, weaponWear;
	std::vector<int> hostility;
	int logicIdx = 0;
	bool alerted = false;
	int alarmLeft = 75;
	float poolLeft = -1;
	Suspicion suspicion;
	bool supportPost = false;
	float postFromX = 0, postFromY = 0, postToX = 0, postToY = 0;
	// vm.gd _save_script_ai: what a script told this NPC to do. mode 0 nothing said, 1 guard,
	// 3 sentry, 6 none (UMClear). um*: its motivation list; umFight 0 none, 1 aggression, 2 revenge.
	int scriptMode = 0;
	float scriptX = 0, scriptY = 0, scriptRadius = -1, scriptStay = -1;
	bool hasUm = false, umSuspicion = false, umCorpse = false;
	int umFight = 0, umFear = -1;
};

struct Party {
	std::string name;
	std::vector<Unit> members;
	int money = 0;
	std::vector<std::pair<std::string, int>> bag;
};

struct Quest {
	std::string id;
	std::vector<std::string> kinds, args;
	std::vector<float> args2;
	std::vector<bool> done;
	bool defined = false, finished = false;
	int cur = 0;
};

struct ScriptFrame {
	int i = 0, k = 0;
	bool loop = false;
	std::string forVar;
	std::vector<int64_t> items;
};

struct ScriptThread {
	std::string name, source;
	bool sourcePresent = true;  // older Godot records omit "src" (AUD-088fad8)
	std::map<std::string, ScriptValue> locals;
	bool killed = false, sleeping = false, waiting = false;
	int blockIndex = -1, sleepTicks = 0;
	double waitLeft = 0, pollLeft = 0;
	int64_t waitUnit = 0;
	std::vector<ScriptFrame> frames;
};

enum class StoryCommandKind : uint8_t { Move = 1, Turn, Clip, Follow, Attack, Cast };

struct StoryCommand {
	StoryCommandKind kind = StoryCommandKind::Move;
	int64_t actor = 0, target = 0;
	float x = 0, y = 0, yaw = 0;
	bool run = false;
	std::string name;
};

struct ScriptArea {
	int id = 0;
	bool round = false;
	float a = 0, b = 0, c = 0, d = 0;
};

struct SceneObject {
	int64_t nid = 0;
	bool removed = false, hidden = false, hasPosition = false;
	float x = 0, y = 0, z = 0;  // EI
};

struct LeverMotion {
	enum Kind { None, Ordinary, Fast } kind = None;
	float from = 0, target = 0, ticks = 0, elapsed = 0, physical = 0;
	int fastTotal = 0;
};

struct Lever {
	int64_t nid = 0;
	int state = 0;
	float t = 0;
	bool enabled = true;
	// levers.gd export_row's use_v = 1: `enabled` is the exact permission. A legacy row (false) is resolved against
	// the map's mechanism (ei::play::leverLegacyEnabled) when it is restored.
	bool exactUse = true;
	std::vector<int> science;
	LeverMotion motion;
};

struct Trap {
	int64_t nid = 0;
	bool active = true;
	int timer = 0, mask = 0;
	bool hasMask = true;  // older Godot rows have only active and timer: the map's authored mask stays (AUD-0733951)
};

struct Pool {
	float x = 0, y = 0, r = 0, alpha = 0, angle = 0;
	int life = 0, fade = 0, code = 0, turn = 0, age = 0;
};

struct Spell {
	int kind = 0, caster = -1, target = -1, counter = 0, left = -1, ticks = 0;
	std::string spell;
	float pointX = 0, pointY = 0, posX = 0, posY = 0, posZ = 0, dirX = 0, dirY = 0, seconds = 0, radius = 0;
	float spanX = 0, spanY = 0, spanZ = 0;
	bool hit = false, wall = false;
};

struct Water {
	int material = 0;
	float ticks = 0, offset = 0, step = 0;
};

// What one zone holds (the fields a zone's snapshot and the save's top level share).
struct Zone {
	std::string id, map, mob;
	std::vector<std::string> addedMobs;
	std::vector<Unit> units, detached, lmpBodies;
	std::vector<Lever> levers;
	std::vector<Trap> traps;
	std::vector<Pool> pools;
	std::vector<Spell> runningSpells;
	std::vector<Water> water;
	std::vector<float> tornadoes;    // six per running tornado: x, y, vx, vy, life, age (AEITornadoes::Save)
	std::vector<int> diplomacy;      // 1024 relations; empty: the map's
	bool alarms = false;
	bool alarmOn[5] = {};
	int alarmTime[5] = {};
	float alarmX[5] = {}, alarmY[5] = {};
	bool scriptState = false, sceneState = false, timeFixed = false, liaPatch = false;
	int liaRevision = 0;
	std::string liaScript, questSource, questRecording;
	std::map<std::string, ScriptValue> globals;
	std::vector<ScriptArea> areas;
	std::vector<ScriptThread> threads;
	std::vector<StoryCommand> storyOrders;
	std::vector<Quest> quests;
	std::vector<SceneObject> sceneObjects;
	// The script's particle sources, lights and bolts (zone.fx) and the vm's fx_auto allocator (AUD-00afbe9).
	bool fxState = false;
	int fxAuto = -1;
	std::vector<FxCommand> fx;
	double left = -1.0e30;  // ei::script::NoGameHours: no record of leaving (a negative clock is a value)
};

struct IslandPose { std::string unit; float x = 0, y = 0, facing = 0; };
struct IslandReturn { std::string allod, zone; int entrance = 0; std::vector<IslandPose> poses; };
struct Shop {
	int id = 0;
	std::vector<std::string> goods, sold;
	std::vector<int> counts;
	bool restock = true, gipat = false;
};

struct Archive {
	std::string campaignId, rulesSnapshot;
	Zone current;
	std::vector<Zone> zones;     // the other zones visited
	std::vector<IslandReturn> islandReturns;
	std::vector<std::pair<std::string, std::string>> sideQuests;
	std::vector<std::pair<std::string, float>> vars;
	int fieldSpeed = 0;
	bool clockPaused = false;
	int money = 0;
	std::vector<std::pair<std::string, int>> bag;
	std::vector<Shop> shops;
	std::vector<Unit> party;
	std::string currentParty, questParty;
	std::vector<Party> parties;
	std::vector<std::pair<std::string, std::vector<std::pair<std::string, int>>>> partyQuestItems;
	bool camera = false, cameraFree = false, cameraOriginalStyle = false;
	float cameraAt[3] = {}, cameraYawRad = 0, cameraDistanceM = 0, cameraPitchRad = 0, cameraTiltRad = 0, minimapZoom = 1;
	int godMode = 0, difficulty = -1;
	float worldHour = 6;
	double gameHours = -1;
};

// Why a save was refused. The text the player sees comes from these keys (EIText).
enum class Refusal {
	None, NotASave, WrongCampaign, FromNewerGame, NoParty, UnknownZone, ZoneRecords, UnknownPrototype, RequiredMods, Sandbox, Damaged,
};
const char* refusalKey(Refusal reason);  // the English text, also the translation key

struct Result {
	Refusal refusal = Refusal::None;
	std::string detail;            // for the record: the zone, prototype or package named
	std::vector<std::string> notes;  // what came across only partly
	Archive archive;
	bool ok() const { return refusal == Refusal::None; }
};

// The installed campaign, answering for the mapping. A fixture stands in for it in the tests.
struct MobUnit {
	int64_t nid = 0;
	std::string name;
	std::vector<std::string> quickItems;
};
struct ZoneInfo {
	std::string mob;
	std::string map;       // the zone's terrain, at the frozen variable given
	std::string allod;
	bool found = false;
};
struct Character {
	bool found = false, npc = false;
	float str = 0, dex = 0, intel = 0;  // the npcs row
	std::vector<int> skills;  // the npcs row's starting skills (Skills.LIST order), Skills.from_npc
	std::string figure;
	float complexion[3] = {0.5f, 0.5f, 0.5f};
};
class Context {
public:
	virtual ~Context() = default;
	virtual std::string campaignId() const = 0;
	virtual ZoneInfo zone(const std::string& id, float frozen) = 0;
	// A .mob's unit records with templates, in file order (AEIMapActor::UnitSpawns). False: unreadable.
	virtual bool mobUnits(const std::string& file, std::vector<MobUnit>& out) = 0;
	virtual Character character(const std::string& prototype) = 0;
	virtual float perkBonus(const std::vector<std::string>& perks, const std::string& family) const = 0;
	// TrainingRefund.prepare: the stored credit when valid (stored: the record's credit, null when it has none or
	// is not version 2), else the ranks' legacy price over their current one.
	virtual double refundCredit(const std::vector<std::string>& perks, const double* stored) {
		return stored && *stored >= 0.0 && *stored <= 1.0e9 ? *stored : 0.0;
	}
};
std::unique_ptr<Context> gameDataContext(const GameData& game, const std::string& campaignId);

// The Godot slot's file name to a slot name fit for this engine's paths: letters, digits, "_" and
// "-", at most 64; empty when the name cannot be used as it is.
std::string safeSlot(const std::string& godotSlot);

Result mapCampaign(const Value& save, Context& context);

// Where a player's Godot data can be, most likely first. `exeDir` is the running game's folder
// (a portable or self-contained Godot install lives beside it); paths use "/", in UTF-8.
struct Environment {
	std::string appData, xdgDataHome, home, exeDir;
	bool windows = true, mac = false;
};
std::vector<std::string> godotUserDirs(const Environment& env);

// A file's fingerprint for the run-again ledger.
std::string saveLedgerKey(const std::string& campaignId, const std::string& relativePath, uint64_t size, int64_t modified);
// The ledger's key of a source file: its campaign, its full path (lower case, '/' separators: independent
// Godot profiles never share it), size and modification time. Entries in the older key (above, no root)
// still count as done, so a save imported before is not imported again.
std::string sourceLedgerKey(const std::string& campaignId, const std::string& fullPath, uint64_t size, int64_t modified);
// A refusal the same bytes would meet again (not a save, another campaign's, no party, a sandbox save,
// damaged) is final and goes into the ledger; one that other game files, mods or a newer version could
// lift is retried, as is a save that could not be written.
bool refusalFinal(Refusal reason);
// Why a save could not be prepared at all ("This save file is damaged."). The bytes themselves (too large, not a
// Godot save) are final; a read that failed (the file locked, an unexpected error) or a campaign whose game files
// would not open are retried by the next pass and the Load screen's button (PAR-382dd6f: before, all were ledgered).
enum class DamageCause { TooLarge, Unreadable, Undecodable, NoGameFiles };
inline bool damageFinal(DamageCause cause) {
	return cause == DamageCause::TooLarge || cause == DamageCause::Undecodable;
}
}  // namespace ei::godotimport
