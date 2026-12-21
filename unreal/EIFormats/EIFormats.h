// Engine-independent readers for the original Evil Islands data formats.
//
// C++17 port of the remake's GDScript decoders (game/src/ei/res_archive.gd,
// mmp_texture.gd, terrain.gd, mob_reader.gd and figure.gd). Everything here is
// expressed in original EI space (right-handed, Z up, metres); the engine
// adapter converts to its own convention. No engine types are used, so the
// same code is shared by the Unreal prototype and the standalone tests.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace ei {

using Bytes = std::vector<uint8_t>;

struct Vec2 { float x = 0, y = 0; };
struct Vec3 { float x = 0, y = 0, z = 0; };
struct Quat { float w = 1, x = 0, y = 0, z = 0; };  // EI storage order (w, x, y, z)
struct Color { float r = 1, g = 1, b = 1, a = 1; };

uint16_t u16(const Bytes& d, size_t p);
uint32_t u32(const Bytes& d, size_t p);
float f32(const Bytes& d, size_t p);
std::string lower(std::string s);

// ---------------------------------------------------------------- RES ------
// .res/.mpr/.mod/multi-part .bon container. Entry names are lower case with
// forward slashes. File-backed archives read ranges on demand (thread-safe).
class ResArchive {
public:
	static constexpr uint32_t MAGIC = 0x019CE23C;
	static constexpr size_t ENTRY_SIZE = 22;

	static std::unique_ptr<ResArchive> open(const std::string& path);
	static std::unique_ptr<ResArchive> fromBytes(Bytes bytes);
	static bool isArchive(const Bytes& b) { return b.size() >= 16 && u32(b, 0) == MAGIC; }

	bool has(const std::string& name) const {
		if (entries_.count(lower(name)) != 0 || (overrides && overrides->count(lower(name)) != 0)) return true;
		for (const auto& l : layers)
			if (l && l->has(name)) return true;
		return false;
	}
	Bytes read(const std::string& name) const;
	// Mounted contents before a session substitutes its map (the campaign ground names still use these).
	Bytes readMounted(const std::string& name) const;
	// The archive's own bytes, under any mounted override (identity checks, EIResArchive.read_original).
	Bytes readOriginal(const std::string& name) const;
	std::vector<std::string> namesWithSuffix(const std::string& suffix) const;
	// ModStore: an installed package's files by lower-case entry name, set by the owner of this instance.
	std::shared_ptr<const std::map<std::string, std::string>> overrides;
	// The overrides whose texture is flipped vertically (flip_vertical, CL-205): read() hands their bytes to
	// mmp::decode behind mmp::FlipMarker.
	std::shared_ptr<const std::set<std::string>> flipped;
	const std::map<std::string, std::pair<uint32_t, uint32_t>>& entries() const { return entries_; }
	// The names in the directory's own order (a Godot Dictionary of the same file iterates so).
	const std::vector<std::string>& directoryOrder() const { return order_; }
	// Configured once by an owned loader before publication. Raw offsets and
	// other archive instances remain unchanged (official LiA DB corrections).
	std::function<Bytes(const std::string&,const Bytes&)> entryFilter;
	// GameData.text falls back to textsLmp.res (the original multiplayer game's texts).
	const ResArchive* fallback = nullptr;
	// A member this archive lacks comes from the first of these holding it (has and read): GameData::figureArchive's
	// per-member view of figures.res over menus.res (AUD-37b8670).
	std::vector<std::shared_ptr<const ResArchive>> layers;

private:
	bool parse();
	Bytes range(uint64_t offset, uint64_t size) const;
	uint64_t total_ = 0;
	mutable std::ifstream file_;
	mutable std::mutex mutex_;
	bool fileBacked_ = false;
	Bytes bytes_;
	std::map<std::string, std::pair<uint32_t, uint32_t>> entries_;  // offset, size
	std::vector<std::string> order_;
};

// ---------------------------------------------------------------- MMP ------
// Decoded RGBA8 image, row 0 = V 0 (D3D/Unreal order). `mips` holds the
// complete chain when requested, level 0 first.
struct Image {
	int width = 0, height = 0;
	std::vector<std::vector<uint8_t>> mips;  // RGBA8 per level
	std::string name;  // GameData::loadImage's name, for the UI state recorder
	bool valid() const { return width > 0 && height > 0 && !mips.empty(); }
	const std::vector<uint8_t>& rgba() const { return mips.front(); }
	bool hasTransparency() const;
};

namespace mmp {
constexpr uint32_t MAGIC = 0x00504D4D;
constexpr size_t DATA_OFFSET = 76;
// Decodes DXT1/DXT3/PNT3/raw masks, or a PNG (a mod replacement under an MMP name, CL-206). Returns an
// invalid image on failure.
bool isPng(const Bytes& data);
// A mod texture marked flip_vertical (CL-205) reaches decode as these 8 bytes and its file: decode reads the
// file and turns its rows upside down. ResArchive::read adds it; nothing else writes it.
inline constexpr char FlipMarker[9] = "EIFLIPV1";
Image decode(const Bytes& data);
void decodeBC1Block(const uint8_t* block, uint8_t out[64], bool bc2Colour);
void decodeBC2Block(const uint8_t* block, uint8_t out[64]);
// Box-filtered mip chain down to 1x1 (alpha-weighted not needed for the
// original's alpha-test textures).
void generateMips(Image& image);
}  // namespace mmp

// ------------------------------------------------------------ TERRAIN ------
struct TerrainMaterial {
	uint32_t type = 0;
	Color color;
	float selfIllum = 0, wave = 0, warp = 0;
};

// Mesh arrays for one 32 m sector in EI space. 9 vertices per 2x2-quad tile,
// triangle order identical to the remake's Godot arrays (EI winding reversed).
struct MeshArrays {
	std::vector<Vec3> positions, normals;
	std::vector<Vec2> uv;          // atlas-local UV (row 0 = V 0)
	std::vector<uint16_t> atlas;   // atlas index per vertex
	std::vector<uint16_t> material;  // water: the vertex's liquid material (its wave, type)
	std::vector<Color> colors;
	std::vector<uint32_t> indices;
	bool empty() const { return positions.empty(); }
};

struct TerrainSector {
	int sx = 0, sy = 0;
	MeshArrays land, water;
};

class Terrain {
public:
	static constexpr uint32_t MP_MAGIC = 0xCE4AF672;
	static constexpr uint32_t SEC_MAGIC = 0xCF4BF774;
	static constexpr int SECTOR = 32, VERTS = 33, TILES = 16;
	static constexpr uint16_t NO_LIQUID = 0xFFFF;
	static constexpr float TILE_BORDER = 8.0f;

	// Reads maps/<name>.mpr. `withMeshes` false keeps only heights (headless).
	static std::unique_ptr<Terrain> load(const ResArchive& mpr, const std::string& name, bool withMeshes = true);
	// What load checks, without building the terrain: true when load would return a terrain (the .mp header
	// parses); `missing` (when given) counts the sectors load would count in missingSectors. For checks that throw
	// the terrain away (zone travel, the main menu's folder check; load audit LDP).
	static bool readable(const ResArchive& mpr, const std::string& name, int* missing = nullptr);
	static std::string resolvePrefix(const ResArchive& mpr, const std::string& requested);

	float heightAt(float x, float y) const;
	int gridWidth() const { return gridW_; }
	// Liquid level (EI z) of the 1 m cell, -inf without liquid (terrain.gd water).
	float waterAt(float x, float y) const;

	std::string prefix;
	float maxAltitude = 0;
	int sectorsX = 0, sectorsY = 0;
	int textureSize = 0, tileSize = 0, texturesCount = 0;
	std::vector<TerrainMaterial> materials;
	// Raw land samples for exact quantized AI queries; heightAt remains unchanged.
	std::vector<uint16_t> heightSamples;
	std::vector<float> heights;          // (sectorsX*32+1) x (sectorsY*32+1)
	std::vector<TerrainSector> sectors;  // authored order: sy major
	int missingSectors = 0;
	std::vector<float> water;            // (sectorsX*32) x (sectorsY*32) cells; empty without liquids
	std::vector<uint8_t> waterMat;       // the cell's liquid material, 255 none
	void recordWater(const std::vector<Vec3>& pos, const uint16_t* mats, int sx, int sy);
	// The .mp header's ground type per atlas tile, and per 1 m cell the land
	// tile's type and the liquid tile's (255 none): terrain.gd _record_ground.
	std::vector<int32_t> tileTypes;
	std::vector<uint8_t> ground, liquidGround;
	void recordGround(const uint16_t* tex, const uint16_t* liquidMats, int sx, int sy, bool liquid);
	// terrain.gd water_tile: the liquid tile's texture code per 2 x 2 m tile, -1 without liquid.
	std::vector<int32_t> waterTile;
	// GitHub #236: the .mp header's animated tiles (game.exe 0x6c6870): u32 at 34 records after the tile types, each
	// a u16 tile code (& 0x3fff) and its u16 frame count. The remake did not read them.
	std::vector<std::pair<int, int>> animatedTiles;
	// terrain.gd mark_ground: the liquid tile's type where its surface is above
	// the ground, else the land tile's; 8 (unnamed) off the map.
	int markGround(float x, float y) const;
	// terrain.gd ground_type: the tile type of the cell (truncated), 0 off the map.
	int groundType(float x, float y) const;

private:
	bool parseHeader(const Bytes& d);
	void readVertices(const Bytes& d, size_t off, int sx, int sy, bool land,
		std::vector<Vec3>& pos, std::vector<Vec3>& nrm);
	void tileUV(uint16_t f, int dx, int dy, Vec2& uv, uint16_t& atlas) const;
	void meshArrays(const std::vector<Vec3>& pos, const std::vector<Vec3>& nrm, const uint16_t* tex,
		const uint16_t* tileMats, const std::vector<uint16_t>* vertMats, MeshArrays& out) const;
	void liquidXY(std::vector<Vec3>& pos, const std::vector<Vec3>& landPos, const uint16_t* mats, int sx, int sy) const;
	std::vector<uint16_t> vertexMaterials(const uint16_t* mats) const;
	int gridW_ = 0;
};

// ---------------------------------------------------------------- MOB ------
// A patrol point of the unit's first logic descriptor (GUARD_PT) and its
// ACTION_PT glances (mob_reader.gd).
struct MobAction {
	Vec3 look;
	bool hasLook = false;
	int wait = 0;          // ticks (read as a short)
	float turnSpeed = 0;   // radians per logic tick; 0: the unit's own
	int flag = 0;          // bit 0: rest at the look
};
struct MobGuardPoint {
	Vec3 position;
	std::vector<MobAction> actions;
};

// One UNIT_LOGIC descriptor. A unit has one per alarm: 0 the normal one,
// 1-4 the ones it switches to when that alarm is raised (ai.gd invoke_alarm).
struct MobLogic {
	uint32_t logicModel = 0;    // 1 guard, 2 patrol, 3 sentry, 5 alarm guard
	float guardRadius = -1.0f;  // metres; < 0: ai.reg GuardRadius
	float helpRadius = -1.0f;   // UNIT_LOGIC_HELP, metres; < 0: ai.reg CallForHelpRadius
	Vec3 guardPoint;
	bool hasGuardPoint = false;
	int aggression = 0;
	bool cyclic = true;                     // UNIT_LOGIC_CYCLIC; 0: walk back in reverse
	bool alwaysActive = false;              // UNIT_LOGIC_ALWAYS_ACTIVE: never frozen (ei::activity)
	std::vector<MobGuardPoint> guardPoints;
	int alarmCond = 0;   // 0xBBBC000B: alerted by 0/2 a noticed hostile, 1 a hit, 2 also a new motivation
	int alarmRaise = 0;  // 0xBBBC0006: the alarm (1-4) raised when alerted, 0 none
	int alarmUse = 0;    // 0xBBBC0007: this descriptor is used when its alarm is raised
};

// The first UNIT_LOGIC descriptor's fields stay on the unit itself
// (mob_reader.gd merges them), the MobLogic base.
struct MobObject : MobLogic {
	std::string kind;  // OBJECT, UNIT, LEVER, TORCH, MAGIC_TRAP
	uint32_t type = 0, nid = 0;
	std::string name, templ, parentTemplate, texture, prototype;
	Vec3 position;     // EI; z relative to the ground
	Quat rotation;
	Vec3 complexion;
	std::vector<std::string> parts;
	float torchStrength = 0;
	Vec3 torchOffset;
	std::string torchSound;     // 0xBBBF0003: the torch's looped fire sound (sfx.res path)
	int player = -1;            // OBJ_PLAYER: the side (diplomacy row); the party is 0
	std::string questInfo;      // OBJ_QUEST_INFO (0xB016): the quest light's name, case kept
	bool hasLogic = false;
	std::vector<MobLogic> logics;  // every descriptor, in order (logics[0] is the base's)
	// UNIT_ARMORS / UNIT_WEAPONS (0xBBBB0009 / 0xBBBB0008): the map's item ids, lower case.
	bool hasArmors = false, hasWeapons = false;
	std::vector<std::string> armors, weapons;
	// UNIT_QUICK_ITEMS / UNIT_QUEST_ITEMS (0xBBBB0006 / 0xBBBB0005): carried, found as loot.
	std::vector<std::string> quickItems, questItems;
	// UNIT_SPELLS (0xBBBB0007): the record's spells, as written (an importing record casts these, CL-638).
	std::vector<std::string> spells;
	// UNIT_STATS / UNIT_NEED_IMPORT (0xBBBB0004 / 0xBBBB000A): the record's own
	// stats block (43 ints) and whether it applies (EIFormats_mobimport.h).
	std::vector<int32_t> stats;
	int needImport = 0;
	// LEVER (0xBBAC0002-7): the state, the number of states, cycling, the door
	// flag and LEVER_SCIENCE_STATS (the Use lock; empty when absent).
	int leverState = 0, leverStates = 2;
	bool leverCycled = false, leverDoor = false;
	std::vector<int32_t> leverScience;
	// MAGIC_TRAP (0xBBAB0002-5, LEVER_CAST_ONCE 0xBBAC0005): the spell, the
	// areas (x, y, radius), the target points, the cast interval in logic
	// ticks (the constructor's 15) and cast-once.
	std::string trapSpell;
	std::vector<Vec3> trapAreas;
	std::vector<Vec2> trapTargets;
	int trapInterval = 15;
	bool castOnce = false;
};
// A non-unit record a map takes in (AddMob, a merged side quest, an LMP binding): one with a model, or a magic trap,
// which is set up from its logic record whatever its model (0x5927c0's type-7 branch; AUD-6bb464f, PAR-605b312).
inline bool mobObjectSetUp(const MobObject& o) { return o.kind != "UNIT" && (!o.templ.empty() || o.kind == "MAGIC_TRAP"); }

struct MobLight {
	uint32_t id = 0xFFFFFFFF;
	int flag = 1;
	Vec3 position;     // EI, absolute
	Color color;
	float radius = 10.0f;
	std::string name;
};

// A SOUND record (0xCC01; mob_reader.gd, the original reader's defaults):
// a looped sound object (its first wave) or, with `random`, a randomized
// source of all its waves.
struct MobSound {
	uint32_t id = 0xFFFFFFFF;
	Vec3 position;               // EI, absolute
	int inner = 10, outer = 15;  // m
	std::string name;
	std::vector<std::string> waves;
	int minMs = 1500, maxMs = 3000;
	int random = 0, flag = 0;
};

// GitHub #270: a PARTICL record (0xDD01; the original's .mob loader 481f00 makes an object of it, 46d520): a lasting
// effect of the map, the flames of the bases' torches and statues beside their LIGHT records. DD02 id, DD03 the
// point (EI, absolute, as a light's), DD04 a link name ("none"), DD05 its name, DD06 the effect type (0x2001 the
// flame), DD07 its size.
struct MobParticle {
	uint32_t id = 0xFFFFFFFF;
	Vec3 position;
	std::string link, name;
	int type = 0;
	float size = 1.0f;
};

class Mob {
public:
	static Mob load(const Bytes& d);
	std::vector<MobObject> objects;
	std::vector<MobLight> lights;
	std::vector<MobParticle> particles;
	std::vector<MobSound> sounds;
	std::string scriptText;
	// 32x32 side relations (DIPLOMATION_FOF), row-major; 2 is hostile (world.gd is_enemy).
	std::vector<int32_t> diplomacy;
	int relation(int a, int b) const;
	// world.gd set_relation: this side's row only; the first change makes the
	// default matrix (own side friends, others neutral) explicit.
	void setRelation(int a, int b, int value);

private:
	enum class Ctx { Other, Object, Light, Logic, GuardPoint, Action, Sound, Particle, Skip };
	void walk(const Bytes& d, size_t start, size_t end, uint32_t parentId, Ctx ctx, MobObject* obj, MobLight* light);
	static uint32_t recordSize(const Bytes& d, size_t p, size_t end, uint32_t id, uint32_t parentId);
};

std::string mobDecrypt(const Bytes& d, size_t p, size_t n);

// ---------------------------------------------------------------- FIG ------
struct Fig {
	int n = 0;  // morph variants (8)
	uint32_t vblocks = 0, nblocks = 0, uvs = 0, indices = 0, comps = 0;
	uint32_t material = 0, textureGroup = 0;
	size_t vOff = 0, nOff = 0, uvOff = 0, iOff = 0, cOff = 0;
	Bytes data;
	bool valid() const { return n > 0; }
};

struct FigMesh {
	std::vector<Vec3> positions, normals;  // EI space
	std::vector<Vec2> uv;
	std::vector<uint32_t> indices;          // remake (Godot) order: EI winding reversed
};

struct FigModel {
	struct Part {
		std::string name, parent;
		bool hasFig = false;
		Fig fig;
		std::vector<float> bone;  // 24 floats (8 variants x xyz) when present
	};
	std::vector<Part> parts;  // link order: parents precede children
	bool empty() const { return parts.empty(); }
};

namespace fig {
Bytes legacyToFig8(const Bytes& d);
Fig parse(Bytes d);
float blend(const float* a, size_t base, size_t stride, const Vec3& c);
Vec3 bonePos(const std::vector<float>& b, const Vec3& c);
// A stored normal of zero length, which many crowns have on all their vertices (nafltr56, 57). The original lit such a
// vertex by the ambient alone. figure.gd keeps the zero, and Godot's normal encoding stores it as local (0, 0, -1), EI
// (0, 1, 0): on its side, so the sun hardly reaches a crown of them. ZeroNormal stands up in the sun; the raster light
// has its own rule for the cards. Real-time path tracing takes TracedZeroNormal, as the remake's tracer does, except on
// flora: a crown on its side takes a sixth of a high sun (leaf crown 23 26 17 against 49 57 42 upright, zone1 noon).
constexpr Vec3 ZeroNormal{0, 0, 1};
constexpr Vec3 TracedZeroNormal{0, 1, 0};
FigMesh build(const Fig& f, const Vec3& complexion, const Vec3& zeroNormal = ZeroNormal);
// figures.res lookup: <template>.mod package, else <template>.fig.
FigModel loadModel(const ResArchive& figures, const std::string& templ);
}  // namespace fig

// ----------------------------------------------------------- Game data -----
// The minimum of GameData used by the prototype: the archives in <root>/res
// and maps in <root>/maps, case-insensitive like the original.
class Database;

// ---------------------------------------------------------------- TEXT -----
// The edition's 8-bit texts (text.gd, remake_text.gd): Windows-1251 for the
// Russian edition, Windows-1250 for the Polish one, Windows-1252 for the
// English and German ones.
namespace text {
// Bytes in a code page as UTF-8, up to a NUL.
std::string toUtf8(const Bytes& bytes, int codePage);
// detect_code_page: the "string" entries are mostly bytes 0xC0+ (Cyrillic) or ASCII letters; a Polish edition
// marks itself with the Windows-1250 letters that a Western page puts on punctuation (ł ą ż ś ć ń).
int detectCodePage(const ResArchive& texts);
// RemakeText.detect: "ru" for 1251, "de" with 50+ umlauts in the "string" entries, else "en".
std::string detectLanguage(const ResArchive& texts, int codePage);
}  // namespace text

// ----------------------------------------------------------------- REG -----
// Nival .reg files (reg_file.gd EIRegFile), e.g. config/ai.reg: magic
// 0x45AB3EFB, u16 sections, each a table of typed keys (0 int32, 1 float,
// 2 u16-length string; bit 7 a u16-counted list of that type).
namespace reg {
struct Value {
	std::vector<double> numbers;       // ints and floats, in order
	std::vector<std::string> strings;  // the 8-bit text as read
	bool list = false;
};
using Section = std::map<std::string, Value>;
using File = std::map<std::string, Section>;
// Empty for a file without the magic; a truncated table ends the parse.
File parse(const Bytes& d);
// GameData.ai_value: the key's number (a list's `index`-th entry), else fallback.
double value(const File& f, const std::string& section, const std::string& key, double fallback, size_t index = 0);
}  // namespace reg

namespace play {
// aiinfo.res tiledesc.reg, one section per ground type id (GameData.ground_types):
// Name, Speed (/1024), CostMul, StepLook, StepSmell, StepSound (%).
// Terrain.step_sound_at: the footstep noise factor of a ground type,
// StepSound / 100 (1 without the file or the key; swamp 1.3, lava 0).
float stepSound(const reg::File& tiledesc, int groundType);
// Terrain.ground_value(g, "CostMul", 1): a ground type's path cost.
int groundCostMul(const reg::File& tiledesc, int groundType);
// nav_grid.gd _value + STEP_COST: the A* weight of entering a cell (1 = a
// road cell) of path cost `cost` (CostMul, + 30 wading) at `speed` (1024
// dry, 880 shallow, 800 wading); 0 when closed (cost < 0 or > 70).
float stepWeight(int cost, int speed);
}  // namespace play

class GameData {
public:
	bool open(const std::string& root, std::string* error = nullptr);
	std::string root;
	// Shared so that a map load can borrow an open copy's archives (share) instead of opening its own.
	std::shared_ptr<ResArchive> textures, figures, redress, menus, database, texts;
	// res/textslmp.res, the original multiplayer game's texts: text() falls back to it in every mode, as Godot's
	// archive_text (AUD-3b90e99: hundreds of unit titles exist only there). Null when the install has none.
	std::shared_ptr<ResArchive> textsLmp;
	int codePage = 1251;
	std::string language = "en";
	bool officialAstral = false;
	// GH-308: the loose files mounted mods replace or add ("maps/zone1.mob", "config/lightsgipat.ini": the mod's
	// file). findFile and readFile answer with them first, so the maps, their scripts, side quests and lighting read
	// the mod's copy wherever they are opened. Null without such mods.
	std::shared_ptr<const std::map<std::string, std::string>> looseOverrides;
	// Sets looseOverrides and reads config/ai.reg again when a mod replaces it or no longer does (ai is parsed when
	// the game data opens, before any mod is mounted).
	// processTuning: the process's own game (not a wiki or expansion copy) also installs a re-read ai.reg's play tuning
	// (PAR-764bf87: a mod's config/ai.reg reached game.ai and the wiki but not play::tuning()).
	void setLooseOverrides(std::shared_ptr<const std::map<std::string, std::string>> overrides, bool processTuning = false);
	// RemakeText.t for the remake's own texts the rules build (the "Spell: " and
	// "Rune: " item title prefixes): the front end's translation of the English
	// key; unset, the English key itself.
	std::function<std::string(const std::string&)> remakeText;
	std::string remake(const std::string& english) const { return remakeText ? remakeText(english) : english; }
	// GameData.text: the texts.res entry (case-insensitive key) as UTF-8, CR removed; "" when missing.
	std::string text(const std::string& key) const;
	using TextFilter = std::function<std::string(const std::string&, const std::string&)>;
	// Synchronous read-only text/DB view for wiki reference calculations.
	// The owner/archive must outlive the view and must not reopen during it.
	// No textures, figures, ownership, model cache or live text state is borrowed.
	std::unique_ptr<GameData> textView(TextFilter filter = {}) const;
	// This copy borrows an open one: the same root, archives, database, tuning tables, code page, language and text
	// view, without reading any file and without installing the process tuning (open does). The model cache and
	// remakeText stay this copy's own. `from` must stay open while this copy is used (load audit LDP: every map
	// load opened the whole game again).
	void share(const GameData& from);
	// The database from database.res as it reads now (GH-308: a mod's overrides laid over it), with the campaign's
	// Astral filter and databaselmp.res's quest items, as open builds it. A new table object: copies that borrowed the
	// old one keep it.
	void loadDatabase();
	// GH-308: the mounted mods' entries of databaselmp.res (entry name -> file), laid over it when loadDatabase takes
	// the multiplayer quests' items; null without such a mod.
	std::shared_ptr<const std::map<std::string, std::string>> multiplayerDatabaseOverrides;
	const ResArchive* textArchive() const { return texts ? texts.get() : borrowedTexts_; }
	const ResArchive* textLmpArchive() const { return textsLmp ? textsLmp.get() : borrowedTextsLmp_; }

	// GameUnit.unit_title: "unit <prototype_with_underscores>", else "pers <prototype>", first line.
	std::string unitTitle(const std::string& prototype) const;
	// units.udb / items.idb rows, loaded with the archives.
	std::shared_ptr<Database> db;
	// config/ai.reg: the original RPG / AI tuning constants (empty when absent).
	reg::File ai;
	float aiValue(const std::string& section, const std::string& key, float fallback, size_t index = 0) const {
		return float(reg::value(ai, section, key, fallback, index));
	}
	// res/aiinfo.res tiledesc.reg: the ground types (empty when absent).
	reg::File tiledesc;
	Bytes readFile(const std::string& rel) const;
	std::string findFile(const std::string& rel) const;  // a mounted loose override first (looseOverrides)
	// Sorted, case-insensitive stems in the folder, including mounted additions and replacements.
	std::vector<std::string> fileStems(const std::string& folder, const std::string& extension) const;
	Image loadImage(const std::string& name, bool* fromOverride = nullptr) const;  // <name>.mmp from textures (or menus)
	FigModel model(const std::string& templ) const;
	// The archive holding a figure template's .mod / .fig / .bon / .anm: figures.res, else menus.res (the main menu's
	// signpost "unmoco2", the Esc menu's "unmoco1"). Each file is looked up on its own, figures.res first, as
	// Godot's read_figure: a template whose files are split between the two gets a view over both (AUD-37b8670: a
	// menu-only FIG was ignored, and a MOD in figures with its ANM in menus had no clips).
	const ResArchive& figureArchive(const std::string& templ) const;

private:
	struct FigureViews;
	std::shared_ptr<FigureViews> figureViews_;
	const ResArchive* borrowedTexts_ = nullptr;
	const ResArchive* borrowedTextsLmp_ = nullptr;
	TextFilter textFilter_;
	mutable std::mutex modelMutex_;
	mutable std::unordered_map<std::string, std::shared_ptr<FigModel>> models_;
};

// ---------------------------------------------------------------- ANM ------
// figures.res/<template>.anm is a RES archive of clips; each clip is a RES
// archive of per-part tracks (anim.gd). Keys play at 1000/55 per second.
struct AnimTrack {
	std::vector<Quat> rot;  // EI (w, x, y, z), normalized; empty = identity
	std::vector<Vec3> pos;  // used for the root part only
	uint32_t morphFrames = 0, morphVerts = 0;  // vertex morphs (anim::loadMorphs gives their offsets)
};

struct AnimClip {
	std::string name;
	bool loop = false;  // clip names starting with 'c' loop
	float length = 0;   // seconds
	std::map<std::string, AnimTrack> tracks;
	bool empty() const { return tracks.empty(); }
};

namespace anim {
constexpr float FPS = 1000.0f / 55.0f;
inline float cycleTimeForGaitChange(float time, float previousLength, float nextLength) {
	if (previousLength <= 0.0f || nextLength <= 0.0f) return 0.0f;
	const float wrapped = std::fmod(time, previousLength);
	const float phase = (wrapped < 0.0f ? wrapped + previousLength : wrapped) / previousLength;
	return phase * nextLength;
}
// GitHub #289: the move clip's gait. A unit whose run is faster than its walk shows the run above the midpoint of the
// two speeds, so a walker easing through a turn shows its walk. One whose run is no faster (a troll: 3.2 m/s both) sat
// on that midpoint and flipped between its walk and run clips at every wobble of its speed, 14 times in a 20 m walk;
// each flip kept the phase into a cycle with other step frames and could play a step again (sound, shake, print).
// Its gait is the order's, as Godot's direct_pose.gd ("run" if unit.running).
inline bool moveClipRuns(float speed, float walkSpeed, float runSpeed, bool running) {
	return runSpeed > walkSpeed * 1.01f ? speed > (walkSpeed + runSpeed) * 0.5f : running;
}
AnimTrack parseTrack(const Bytes& d);
AnimClip parseClip(const std::string& name, const Bytes& d);
std::vector<std::string> clipNames(const ResArchive& figures, const std::string& templ);
AnimClip loadClip(const ResArchive& figures, const std::string& templ, const std::string& clip);
// "<template>.anm" out of the figures (null without one): every clip of the template. The forms above and loadMorphs
// read the whole .anm again each time; a caller that keeps it reads its clips with the forms below.
std::unique_ptr<ResArchive> anmArchive(const ResArchive& figures, const std::string& templ);
std::vector<std::string> clipNamesIn(const ResArchive* anm);
AnimClip loadClipIn(const ResArchive* anm, const std::string& clip);
// The idle cycle without the ADB code match: cidle, cidle01, then any cidle*.
std::string idleClip(const std::vector<std::string>& names);
// EIAnim.morphs: the vertex morph keys of "<template>.anm" (wing membranes of bats, dragons and succubi, banshee
// robes, beholder bodies...). A track holds them after its rotation and translation keys: a frame count, a vertex
// count, then per frame an (x, y, z) offset per vertex (EI space). Per part (lower case), every clip's frames in
// order, with each clip's first frame and count.
struct MorphPart {
	std::map<std::string, std::pair<int, int>> clips;  // clip (lower case) -> first frame, frame count
	std::vector<std::vector<Vec3>> frames;
};
using Morphs = std::map<std::string, MorphPart>;
// A track's morph frames (empty without them).
std::vector<std::vector<Vec3>> trackMorphs(const Bytes& track);
Morphs loadMorphs(const ResArchive& figures, const std::string& templ);
Morphs loadMorphsIn(const ResArchive* anm);
// EIUnitModel._apply_morphs: the playing clip's frames k = int(f) and k + 1 by the fraction (the last frame held),
// f the clip time in keys; false when the clip has none for the part (the rest shape).
bool morphWeights(const MorphPart& part, const std::string& clip, float keyFrame, int& a, int& b, float& t);
// EIFigure.build_anim_morph_mesh: each mesh vertex (fig::build's order) moves by the offset of its fig vertex.
std::vector<uint16_t> figVertexIndex(const Fig& f);
void morphPositions(const std::vector<Vec3>& rest, const std::vector<uint16_t>& vertex, const std::vector<Vec3>& a,
	const std::vector<Vec3>& b, float t, std::vector<Vec3>& out);
Quat mul(const Quat& a, const Quat& b);  // Hamilton product: rotate(a*b, v) = rotate(a, rotate(b, v))
Quat slerp(Quat a, Quat b, float t);
Quat sampleRot(const AnimTrack& t, float frame);
Vec3 samplePos(const AnimTrack& t, float frame);
// Object-space pose of every part (anim_part.gd): W_root = K_root,
// W = K * W_parent, P_root = T_root * heightK (else its bone offset),
// P = P_parent + rotate(W_parent, bone). Vertices: P + rotate(W, v).
void pose(const FigModel& model, const std::vector<int>& parent, const std::vector<Vec3>& bone, const AnimClip* clip,
	float time, float heightK, std::vector<Vec3>& pos, std::vector<Quat>& rot);
// A cross-fade from `from` (at fromTime, weight w) to `clip` (weight 1 - w), as the remake's player blends the parts'
// keys (unit_model.gd, anim_part.gd): each part's key slerps (a root's translation lerps) and the blended keys then
// compose as pose() does, so an attached part keeps its bone length through the fade (AUD-2776ce1). w = 0 is pose().
void poseBlend(const FigModel& model, const std::vector<int>& parent, const std::vector<Vec3>& bone, const AnimClip* clip,
	float time, const AnimClip* from, float fromTime, float w, float heightK, std::vector<Vec3>& pos, std::vector<Quat>& rot);
// <template>.adb height factor (unit_model.gd height_scale); h = complexion z.
float heightScale(const Bytes& adb, float h);

// <template>.adb clip records (unit_model.gd load_adb): 88 bytes from 0x2C.
struct AdbClip {
	std::string name;
	uint32_t code = 0;
	int32_t weight = 0;
	float speed = 0;  // metres per clip cycle at height factor 1
	int32_t frames = -1;    // the record's clip length in frames (0x20)
	int32_t hitFrame = -1;  // the strike's impact frame (0x40); < 0 unknown
	std::array<int32_t, 4> steps{};  // walk / run step records (0x30): frame + 1, 1 ends
	int32_t soundFrame = 0;          // the voice's frame (0x44); 0 none
	std::array<int32_t, 4> sounds{}; // sound numbers (0x48); the list ends at 0
	uint32_t action() const { return (code >> 18) & 15u; }  // 4 walk, 5 run, 2 flags
	// 5341a0 / 537cb0 (unit_model.gd _update_weapon_visibility): a clip whose weapon mask is zero hides the held
	// weapon's meshes while it plays (AUD-8287463).
	bool armed() const { return (code & 0x7fffu) != 0; }
};
std::vector<AdbClip> parseAdb(const Bytes& adb);
// GameUnit._hit_ticks: max(1, trunc(hit frame / the race's anim_speeds[0]))
// logic ticks (55 ms) after the strike starts; -1 when the frame is unknown.
int hitTicks(int32_t hitFrame, float animSpeed);
// Playback rate of a walk/run cycle at `mps` (unit_model.gd move_rate).
float moveRate(float mps, float heightK, float adbSpeed);
// A script clip (PlayAnimation) that has played keeps its final pose instead of the idle one, for as long as it is
// the clip shown: until an order or another clip replaces it (GitHub #165, #230). game.exe: PlayAnimation (0x555700)
// posts animation command 7 (one-shot) or 8 (cycle); 0x54a900 takes it (0x54b230 leaves 9, "none") and queues the
// clip; when the queue ends (0x5499f0, mode 3 -> 6), 0x54b390 posts the idle command 0 only for order kinds 1, 2 and
// 7, so a unit on Stop (kind 0) gets no new animation and stays in the clip's last pose. The port applies it to
// village units no player controls (the remake's scope); the original has no such gate.
bool holdStoryPose(bool village, bool playerControlled, bool storyClipShown);

// ADB clip codes (unit_model.gd): weapon mask bits 0-14, state 15-17, action
// 18-21, modifier 22-29, stage 30-31.
constexpr uint32_t AC_ATTACK = 0x80000, AC_RUN = 0x100000, AC_WALK = 0x140000, AC_IDLE = 0x180000;
constexpr uint32_t AC_DEATH = 0x1c0000, AC_SUFFER = 0x200000, MOD_1 = 0x400000, STAGE_CYCLE = 0x80000000u;
// code_for: the query for a logical action ("idle", "walk", "run", "attack",
// "hit", "death") at a pose state and weapon bit; 0 for an unknown action.
uint32_t adbCode(const std::string& action, uint32_t state = 0, uint32_t weaponBit = 0, uint32_t poseMod = 0);
// pick(code, fallback, any_mod): the matching clip, weighted by one roll 0-99
// (clips below it dropped, then a uniform pick). `has` says whether the .anm
// has the clip; `rng` supplies the original's animation random numbers.
std::string adbPick(const std::vector<AdbClip>& adb, uint32_t code, bool fallback, bool anyMod,
	const std::function<bool(const std::string&)>& has, const std::function<uint32_t()>& rng);
// unit_model.gd act: a cycle (idle, walk, run, crawl) takes its exact
// modifier, so a sound unit never draws a limping walk; a one-shot takes any.
// A modifier with no clip of its own (no limp for this posture) is dropped.
// unit_model.gd dialogue_clip for a non-human: the first AC_SPECIAL clip of this modifier the figure has (1 speaking, 2 listening).
std::string adbSpecial(const std::vector<AdbClip>& adb, uint32_t modifier, const std::function<bool(const std::string&)>& has);
// unit.gd _init: in a brief zone a dragon (unmod*) idles on that listening pose. Its cidle hangs the body metres up in the air.
bool usesVillageIdle(const std::string& zoneType, const std::string& templateName);
std::string adbPickAction(const std::vector<AdbClip>& adb, uint32_t code,
	const std::function<bool(const std::string&)>& has, const std::function<uint32_t()>& rng);
// 0x550a80 for a hit on a human (race 0x32): the AC_SUFFER query by the posture SyncMoveModes (0x54a620) takes
// from the unit's gait (crawl, kneel, walk, run, rest) and whether the hit lands while it moves (0x547890's
// fourth argument). `state` is the stance's ADB state (ei::play::stanceState); the attack bit is dropped.
// Standing still: modifier 24 (uhit02, kneeling uhit18, resting uhit21). Moving: modifier 16 (walking uhit14,
// kneeling uhit20); running: the attack state with modifier 8 (uhit13). A crawling human gets no hit row (0).
// The query is picked with its modifier kept (0x5301b0, adbPick with anyMod false): no such clip, no clip.
uint32_t humanHitCode(uint32_t state, bool moving, bool running, uint32_t weaponBit);
// The side a blow came from (0x5518f0), as the death rows' modifier past 24. None: no attacker, or a wall's or
// cloud's burn (the damage record's +0x30).
enum class BlowSide : uint32_t { None = 0, Behind = 1, Front = 2, Right = 3, Left = 4 };
// `front` and `right`: the way to the attacker along the struck unit's facing and to its right.
BlowSide blowSide(float front, float right);
// CL-969: the death clip 0x553ac0 asks 0x550a80 for, at the stance's ADB state. A standing human falls by the side of
// the blow, in the neutral state; a kneeling, lying or resting one by its posture alone (modifier 24); a creature,
// in the attack state, by front or behind only. Picked with its modifier kept (adbPick with anyMod false).
uint32_t deathCode(uint32_t state, bool human, BlowSide side, uint32_t weaponBit);
// 0x550a80's second query (& 0xfe3fffff) when the first has no clip: the side dropped.
uint32_t sidelessDeath(uint32_t code);
// Stance changes (unit_model.gd cross): the clip that carries the figure from
// one ADB state to another, weaponBit | from | AC_CROSS | to's index x MOD_1
// (neutral 1, attack 2, warry 3, lie 4, rest 5); 0 for any other target.
constexpr uint32_t ST_NEUTRAL = 0, ST_REST = 0x8000, ST_ATTACK = 0x10000, ST_WARRY = 0x20000, ST_LIE = 0x30000;
constexpr uint32_t AC_CROSS = 0x240000;
uint32_t crossCode(uint32_t fromState, uint32_t toState, uint32_t weaponBit);
// unit.gd _posture_of: lying 0, kneeling 1, resting 4, else standing 2
// (neutral and attack are one posture).
int postureOf(uint32_t state);
// unit_model.gd _has_neutral: an idle clip in the neutral (relaxed) state.
bool hasNeutral(const std::vector<AdbClip>& adb);
// unit.gd _update_pose, standing: ST_REST while resting and not alert,
// ST_NEUTRAL when not alert and the figure has relaxed clips, else ST_ATTACK
// (monsters have no relaxed clips).
uint32_t standingState(bool alert, bool resting, bool neutral);
// _update_pose: a changed state plays its cross clip while the unit stands
// idle; while it moves only a posture change does (a combat-flag change,
// neutral <-> attack, neither stops nor crosses).
bool crosses(uint32_t fromState, uint32_t toState, bool moving);
}  // namespace anim

// Rest rig of one unit figure: parents, bone offsets and the drawn parts
// (the remake's body-part rule and template weapon meshes).
namespace gear { struct Plan; }
struct UnitRig {
	std::vector<int> parent;
	std::vector<Vec3> bone;
	std::vector<int> drawn;      // indices into model.parts: the link each mesh follows
	std::vector<int> drawnFig;   // the part whose FIG is drawn there (armour variants differ)
	std::vector<uint8_t> drawnAtlas;  // 0 body atlas, 1 helm / weapon atlas
	std::vector<uint8_t> drawnWeapon;  // 1: a held weapon's mesh (gear plan weaponParts), hidden by unarmed clips
	float heightK = 1;
};
UnitRig buildUnitRig(const GameData& data, const FigModel& model, const std::string& templ, const Vec3& complexion,
	const std::vector<std::string>& mobParts = {});
// The gear plan's meshes; the hair is re-parented under the head.
UnitRig buildUnitRig(const GameData& data, const FigModel& model, const std::string& templ, const Vec3& complexion,
	const gear::Plan& plan);

// One animated unit: its model, rest offsets and idle clip.
struct PlacedUnit {
	std::string templ;
	const FigModel* model = nullptr;
	Vec3 origin;     // EI: ground + .mob z
	Quat rotation;   // yaw of the .mob rotation only, as GameUnit uses
	Vec3 complexion;
	float heightK = 1;
	std::vector<int> parent;  // index into model->parts, -1 for roots
	std::vector<Vec3> bone;   // bonePos per part
	AnimClip idle;
};

// Placement of one map object part in EI space, ready for an engine adapter.
struct PlacedPart {
	std::string templ, part, texture;
	bool isUnit = false;
	int unit = -1, link = -1;  // index into the units list and model->parts
	uint32_t material = 0;
	const Fig* fig = nullptr;
	Vec3 complexion;
	Vec3 position;   // object origin + accumulated bone offsets, EI
	Quat rotation;   // object rotation (parts carry no rest rotation)
	Vec3 partOffset; // accumulated bone offsets in object space, EI
	Vec3 objectPosition;
	int object = -1;  // index into Mob::objects
};

// Rotates an EI-space vector by an EI quaternion.
Vec3 rotate(const Quat& q, const Vec3& v);

// Expands placed .mob records into figure parts, as EIMapScene/EIFigure do.
// Units without a template and the FakeBox blocker are skipped. Units use
// the remake's body-part rule (unit_model.gd _is_body_part and the template
// weapon cases) and, with `units`, get an idle clip for animation. Without
// `placeUnits` the UNIT records are left out before any model is decoded (a
// map whose units are spawned elsewhere draws none of them).
std::vector<PlacedPart> placeObjects(const GameData& data, const Terrain& terrain, const Mob& mob,
	std::vector<std::shared_ptr<FigModel>>& keepAlive, int* missingModels = nullptr, std::vector<PlacedUnit>* units = nullptr,
	bool placeUnits = true);

// A lever's figure (figure.gd instantiate with morph): every shown part in
// object space at the complexion's x = 0 and x = 1. The blend is linear along
// that axis, so the figure at t is the lerp of the two (vertices, normals and
// part offsets alike); y and z stay the object's.
struct LeverPart {
	std::string part;
	uint32_t material = 0;
	FigMesh at0, at1;  // positions include the part's offset
};
std::vector<LeverPart> leverFigure(const FigModel& model, const std::vector<std::string>& shownParts, const Vec3& complexion);
FigMesh leverMeshAt(const LeverPart& p, float t);

// unit_model.gd _is_body_part for a unit without a .mob part list.
bool unitBodyPart(const std::string& name, bool hasFig);

// ---------------------------------------------------------------- DB -------
// database.res tables (database.gd): each file is a tree of (id, length)
// fields; a schema string maps field ids to types and the names list to
// columns. Types: S string, I int, U/T/X uint, F float, B bool, f float
// array, i int array, b/H raw bytes, s string list, 1/2/3 composite records
// (FII, SUFF, FFFF), space = unused id.
struct DbValue {
	enum class Kind { None, String, Number, Floats, Ints, Bytes, Strings, Record } kind = Kind::None;
	std::string s;
	double n = 0;
	std::vector<float> floats;
	std::vector<int32_t> ints;
	Bytes bytes;
	std::vector<std::string> strings;
	std::vector<DbValue> record;
	bool has() const { return kind != Kind::None; }
};
using DbRow = std::map<std::string, DbValue>;

struct DbTableSpec {
	const char* table;
	const char* spec;
	const char* columns;  // comma-separated, one per non-space spec character
};

class Database {
public:
	// The units.udb, items.idb, perks.pdb, quests.qdb and levers.ldb tables the prototype uses (database.gd SCHEMA).
	static Database load(const ResArchive& archive);
	// Only items.idb of the archive (materials ... loot_items): what GameData::open takes from databaselmp.res,
	// its quest_items, without parsing the archive's other files.
	static Database loadItems(const ResArchive& archive);
	// One file against its sections; missing trailing sections are skipped.
	void parseFile(const Bytes& d, const std::vector<DbTableSpec>& sections);
	const std::vector<DbRow>& table(const std::string& name) const;
	// First row whose name matches, case-insensitively; nullptr when none.
	const DbRow* find(const std::string& table, const std::string& name) const;
	// Append absent case-insensitive names without changing existing values,
	// order or indices. The arena calls this on its owned database copy.
	size_t appendMissing(const std::string& table, const std::vector<DbRow>& rows);
	// ModStore.patch_database: one number in a named record. False when no such number exists.
	bool patchNumber(const std::string& table, const std::string& record, const std::string& field, double value);
	// CoopDb (coop_db.gd): the table names, a row by position or name to change, and a named row removed (indices rebuilt).
	std::vector<std::string> tableNames() const;
	DbRow* rowAt(const std::string& table, size_t i);
	DbRow* findMutable(const std::string& table, const std::string& name);
	bool removeNamed(const std::string& table, const std::string& name);

	static float number(const DbRow& row, const std::string& col, float fallback = 0.0f);
	static std::string text(const DbRow& row, const std::string& col);
	static std::vector<float> floats(const DbRow& row, const std::string& col);

private:
	std::map<std::string, std::vector<DbRow>> tables_;
	std::map<std::string, std::unordered_map<std::string, size_t>> index_;
};

// Campaign rules the Unreal play mode reuses (EI metres, radians).
namespace play {
// Game.block_refuses: a unit flagged by BlockUnit or a playing "say_block"
// line refuses the player's orders (move, attack, loot, use, steal, cast,
// direct moves and attacks) but follows; in a village it may still interact.
bool blockRefuses(const std::string& order, bool village);
// config/ai.reg values the play rules read (GameData.ai_value); the defaults
// are the shipped file's. GameData::open loads them (tuningFrom / setTuning).
struct Tuning {
	float backstabAdd = 3.0f;                                     // [RPG] BackstabAdd
	float damageLevel2 = 0.0f, damageLevel2Value = 0.33f;         // [RPG] DamageLevel2 / Value
	float damageLevel1 = 0.5f, damageLevel1Value = 0.5f;          // [RPG] DamageLevel1 / Value
	float damageLevelRunLimit = 0.5f;                             // [RPG] DamageLevelRunLimit
	float itemDurabilityCritical = 0.3f;                          // [RPG] Item Durability Critical
	float rotateSpeedMult = 100.0f;                               // [RPG] RotateSpeedMult
	float skillVal1 = 50.0f, skillVal2 = 5.0f;                    // [RPG] Skill Val 1 / 2 (Skills.curve)
	float perkPowerBase = 2.0f;                                   // [RPG] Perk Power Base (Perks prices)
	float considerModifier = 200.0f, considerLogBase = 1.61f;     // [RPG] Consider Modifier / Log Base (unitLevel)
	std::array<float, 5> hpVal{25.0f, 30.0f, 50.0f, 1.1f, 1.61f};  // [RPG] HP Val 1..5
	std::array<float, 5> mpVal{25.0f, 30.0f, 50.0f, 1.1f, 1.61f};  // [RPG] MP Val 1..5
	float callForHelpRadius = 7.0f, callForHelpRadiusDefault = 7.0f;  // [Logic]
	float rangedAttackDist = 7.0f, rangedRunDist = 4.0f;          // [Logic]
	float followMinDist = 2.0f, followMaxDist = 4.0f;             // [Logic] FollowMinDist / MaxDist
	float playerCallForHelp = 16.0f;                              // [Logic] PlayerCallForHelp
	float swarmRadius = 10.0f;                                    // [Logic] SwarmRadius
	// [DifficultyLevels] per Difficulty Level (0 Normal, 1 Novice).
	std::vector<float> difficultyAttack{1.0f, 0.66f}, difficultyDefence{1.0f, 0.66f}, difficultyAbsorption{1.0f, 0.33f};
};
Tuning tuningFrom(const reg::File& aiReg);
const Tuning& tuning();
void setTuning(const Tuning& t);
// Combat.difficulty: the [DifficultyLevels] multiplier at a Difficulty Level
// (0 Normal: 1). Attack and Defence scale every unit that is not named (a
// script name id in [10^9, 2 x 10^9) or a hero), truncated to ints by the
// caller; Absorption scales the natural armour of units outside the party.
enum class DifficultyKey { Attack, Defence, Absorption };
float difficulty(int level, DifficultyKey key, bool named, bool partyUnit);
// unit.gd _follow_tick, a standing target: Stop within FollowMinDist (d,
// metres); Walk to it once it is more than FollowMaxDist from the
// follower's goal (its own position when it has none); else Hold.
enum class FollowStep { Hold, Stop, Walk };
FollowStep followStep(float distToTarget, float goalToTarget);
// ai.gd _player_target: an idle party unit also takes on the targets of the
// party units fighting within [Logic] PlayerCallForHelp (metres on the
// ground plane, inclusive, as world.units_near).
bool answersPartyCall(float groundDist);
// ai.gd swarm_tick / _player_target in state 2 (the Ctrl / aimed-key ground
// click, packet 0x3a): a noticed enemy is a candidate on the way while it is
// within [Logic] SwarmRadius of the walk's point (metres, strict), whether or
// not it is in its Aggression motivation; elsewhere only while it is.
bool swarmCandidate(float distToPoint, bool inAggression);
// ai.gd _follower_far: a party unit following the swarm's walker (the F
// order) is too far once it is more than FollowMaxDist x k + 1 away (3D);
// k 2 at the order and while walking, 1.4 while waiting.
bool followerFar(float dist, float k);
inline bool namedUnit(int64_t scriptId, bool hero) { return hero || (scriptId >= 1000000000 && scriptId < 2000000000); }
// UnitStats::Recompute 0x524560: a keyed unit's (0x4613a0: a text-key id, a hero's or a named map unit's) rate base is
// dexterity x 0.2 + 10, any other unit's 15 (PAR-7eafe02: named map units struck at 15).
inline float rateBase(bool keyed, float dexterity) { return keyed ? dexterity * 0.2f + 10.0f : 15.0f; }
// CL-650 / PAR-320ca30, owner Q-178 (B): Recompute 0x524560 sizes a keyed unit's maximum health and stamina from its
// experience after every landed hit (combat.cpp:480-493) and every regeneration tick that changed a pool
// (combat_update.cpp:98-101). A named map unit with an npcs row (Merc1, Merc2, the Hadagan mercs, Nalo) follows it.
// Deliberate difference: a named unit without a row (experience 0) keeps its prototype's health, where game.exe
// drops it to 1 at the first hit (the bz18h Elder saved with 1 / 1).
inline bool keyedPools(bool named, bool npcRow) { return named && npcRow; }
// attack_value / defence_value: int(int(rating) x the multiplier).
inline int scaledRating(float rating, float k) { return int(float(int(rating)) * k); }
// GetAttackParams uses the weapon skill only on the keyed, equipped path.
// Add both temporary modifiers before truncating, then apply difficulty.
struct RatingEffects {
	float attack = 0, defence = 0, melee = 0, archery = 0;
	int rating(float base, bool defending, bool keyed, int held, float difficulty) const {
		const bool bow = held == 5 || held == 6;
		if (defending && bow) return 0;
		const bool hand = (held >= 0 && held < 5) || held == 8;
		const float skill = !keyed ? 0.f : bow ? archery : hand ? melee : 0.f;
		return scaledRating((base + skill) + (defending ? defence : attack), difficulty);
	}
};
// unit.gd _movement_byte: value * scale stored as float32, x87 FISTP rounding
// (ties to even), capped at 255.
int movementByte(float value, float scale);
// unit.gd run_refusal: 2 when the load is over the maximum, 1 when a leg is
// below DamageLevelRunLimit, else 0 (stamina is a separate gate).
// unit.gd _retry_group_move: a group move that finds no path waits and
// retries every 0.2 s while a group member within 6 m (ground plane) still
// has the move, for at most 2 s from the first failure (`until` < 0: none
// yet); then the order fails with "no path". `at` is the next retry time.
bool groupMoveRetry(double now, double& until, double& at, bool memberNear);
inline int runRefusal(bool overloaded, bool legsBlock) { return overloaded ? 2 : legsBlock ? 1 : 0; }
// unit.gd cannot_reach_high: a living flier (movement class 0) whose
// prototype altitude is at least 1.5 m is out of reach of anything but a
// held bow or crossbow (weapon types 5 and 6); the attack is refused (0xc).
bool cannotReachHigh(int targetMoveClass, float targetAltitude, int heldWeaponType);
// unit.gd speed(): metres a second for a race gait speed and tuning_move
// (no wounds, ordinary flat ground).
float moveSpeed(float raceSpeed, float tuningMove);
// unit.gd _turn_to: radians a second, the move base of the race's run speed
// (sneak / crawl in a stance) x [RPG] RotateSpeedMult per 55 ms tick.
float turnRate(float raceSpeed, float tuningMove);
// CUnitClientSpecific::PlaceOnPath (0x535850): the heading turns at turnRate (at once for every race), but the drawn
// figure eases toward it each frame, w = exp(-0.3 x dt in 55 ms ticks), current x w + target x (1 - w), along the
// shorter way round (GitHub #151): 90 % of a turn in about 0.42 s. Degrees in, degrees out (the target's turn).
float figureYawStep(float currentDeg, float targetDeg, float dtSeconds);
// The armour types worn over the others (the "heavy" / upper armour): helm, plate and leggings. The database spells
// the last "leggings", the remake's slot names "leggins"; both count (GitHub #138: the blueprint filters and the
// item and blueprint kind texts compared only "leggins", so leggings counted as light).
bool upperArmorType(const std::string& type);
// session.gd group_offset: slot 0 is the clicked point; ring k holds 6k slots at 1.6k m. No ground order takes it
// any more: a move's and a swarm's members take formationOffset (PAR-db92669).
Vec2 groupOffset(int index);
// PAR-db92669 (Q-180), game.exe 0x66fd30 FormationOffsets: with two or more movers, each unit's offset from the click
// is the unit vector from the movers' mean position to it (1 m); a lone mover, or one on the mean, gets none.
// CommandWalk 0x5d39e0 / GoTo 0x5d3ae0 then take the shifted point only when 0x5d37e0 finds a path from the click
// to it within twice its distance (formationLimit), else the click itself.
Vec2 formationOffset(Vec2 unit, Vec2 centre, int movers);
inline double formationLimit(Vec2 offset) { return 2.0 * std::sqrt(double(offset.x) * offset.x + double(offset.y) * offset.y); }
// session.gd _deploy_parties: a 3-wide grid, 1.5 m apart, from the deploy centre.
// Each slot then moves to the nearest walkable cell (NavGrid.nearest_walkable);
// the port searches the navmesh within this many metres once it is built.
constexpr float DeploySettleRadius = 6.0f;
// Session._enter_zone: the zone autosave is deferred from the zone load to its
// first frame, before any VM tick, so loading it starts the zone's WorldScript
// as a new arrival does; not when the zone came from a save, and not with the
// Autosave option off (on by default). The slot shows no notice.
constexpr int AutosaveFrame = 1;
inline bool autosaveDue(int frame, bool fromSave, bool optionOn) { return optionOn && !fromSave && frame == AutosaveFrame; }
// A move goal off the navmesh (a group slot on a rock or a slope): the
// original's cell search ends at its actual final point; the port walks to
// the navigable point nearest the goal within this many metres.
constexpr float MoveGoalSearch = 2.0f;
Vec2 deploySlot(Vec2 centre, int slot);
// ACC-53f4846: World::CreateUnits / PlaceInLine (rebuild world_units.cpp:88-108): the i-th party unit stands i x 1.2 m
// from the entrance centre along the deploy rotation's angle + pi (behind it), then on the nearest free cell.
inline Vec2 deployLine(Vec2 centre, int slot, float angleRadians) {
	const float a = angleRadians + 3.1415927f, step = float(slot) * 1.2f;
	return {centre.x + step * std::cos(a), centre.y + step * std::sin(a)}; }
// camera_rig.gd Modern style: zoom fraction, pitch (degrees down) and look-at lift (m).
float cameraZoomT(float distance, float maxDistance);
float cameraPitch(float distance, float maxDistance);
float cameraLift(float distance, float maxDistance);

// A unit prototype's combat and movement values (unit.gd _init_stats and
// speed(), units.udb monster_prototypes + race_models).
// A race_models body part record [type, sever mask, size, lethality]
// (type "skull" 0, "torso" 1, "arm" 2, "leg" 3, else -1).
struct PartSpec {
	int type = -1;
	uint32_t sever = 0;  // bit t: damage type t can sever the part
	float size = 0, lethal = 0;
};

struct UnitStats {
	bool found = false;
	std::string prototype, race, figure;  // figure: race mask (template), lower case
	bool character = false;               // race type_id 0x32 (humans: redress skins)
	int skin = 0, hair = 0;
	Vec3 complexion;                      // remake order (y, x, z of the record)
	float hp = 10, mana = 0;
	float toHit = 5, parry = 5;
	float hitFraction = 0, parryFraction = 0;  // hero totals before the final truncation
	float damageMin = 1, damageMax = 1;   // damage_max is a range above damage_min
	float hitRandom = 40;
	float actions = 15;                   // monsters: stats.actions default
	float tuningActions = 50;
	float walk = 0, run = 0;              // m/s
	float sight = 15;                     // senses[0]
	float nightSight = 100;               // senses[1] (GameUnit.sense(1): % of the sight kept in the dark)
	float lifeSense = 0;                  // senses[2]: sees the living through walls within sense x detect
	float lifeDetect = 1;                 // detection[2]: how far a life sense finds the unit
	float sightDetect = 1;                // detection[0]: how far sight finds the unit (invisibility lowers it)
	float peripheral = 0;                 // peripheral_skills: the forward range (m) seen regardless of detectability
	float hearing = 0;                    // senses[3] (GameUnit.sense(3), 0 without one)
	float hearingDetect = 1;              // detection[3]: how loud the unit's sounds are
	bool hasSpells = false;               // the prototype's spells list is not empty
	std::vector<std::string> spells;      // that list (the AI's spell options)
	float animSpeed = 1;                  // race anim_speeds[0] (1 for every race)
	float castAnimSpeed = 1;              // _cast_anim_speed: anim_speeds[1], else [0]
	float healthRegen = 0, manaRegen = 0; // race health_regen / mana_regen: max fraction per 15 ticks
	int raceType = 0;                     // race type_id (0x32 characters, 0x33 spiders...)
	int bloodType = 1;                    // race blood_type (ParticleFx BLOOD_TYPES: 0 none)
	int footprintType = -1;               // race footprint_type (footprints.mmp cell; < 0 none)
	int legSegment = 0;                   // race leg_segment: the foot is ll<n> / rl<n>
	float detonation = 0;                 // prototype detonation: each step shakes the camera by it
	bool firstStepRight = false;          // race first_step_right
	// UnitSounds: the voice folder (the prototype's unknown2, else the race's
	// sfx_path), the race's steps_path per ground type and its idle / attack
	// voice chances (%).
	std::string voiceDir;
	std::vector<std::string> stepsPath;
	int idleSoundP = 0, attackSoundP = 0;
	// GameSound.impact_path: the held weapon's weapons type_id (-1 none), the
	// prototype's real_weapon_type_id low byte (other units' blows) and the
	// race's skin_type (the struck material without armour).
	int heldWeaponType = -1;
	int realWeaponType = 7;
	std::string skinType = "Leather";
	int locomotion = 1;                   // 2: fliers
	float headHeight = 1;                 // race head_height
	float visionArc = 180;                // degrees
	float reach = 1.3f, range = 0;        // m
	// Shoots from its reach (missiles): attack range over 3 m (archers and
	// spitters), or a held bow / crossbow.
	bool ranged = false;
	// PAR-f6bed84, game.exe DeliverAttack 0x54f450: only a held bow or crossbow item (type 5 / 6) launches a missile
	// that carries the blow; any other ranged attack (a sling, a spit) lands it at the clip's hit frame.
	int weaponTypeId = -1;                // 8: an item weapon (heldWeapon)
	std::string secondWeapon;
	float radius = 0.45f;                 // figure radius for characters
	std::array<float, 7> armour{};        // natural armour per damage type
	std::array<float, 7> damageTypes{};   // attack type factors
	std::vector<std::string> wears;
	std::string weapon;
	// Heroes (heroStats): the wielded weapon's actions drive the strike delay.
	bool armed = false;
	float weaponActions = 0;
	// AttackParams.speed (the hit roll's speed term, 555bd0 params +8): the prototype's weapon_weight, or for a
	// named unit holding a weapon item that item's weight (prototype x material, rebuild combat.cpp GetAttackParams).
	float protoWeaponWeight = 1;  // every base-game prototype has 1
	float heldWeaponWeight = 0;
	float str = 0, dex = 0, intel = 0;
	// Heroes: the armour layers worn on each part group (partGroup order:
	// head, torso, arms, legs), outer first (Combat.worn_layers).
	std::array<std::vector<std::array<float, 7>>, 4> worn;
	int melee = 0, archery = 0;           // heroes: skills2 slots 0 and 1
	// Heroes: 0x527eb0 for the five rows the original's magic hint lists (subtypes 0, 1, 2, 3, 5: fire,
	// lightning, acid, sense, astral): the school's skill (skills2 slots 3..5) + that subtype's perk + Int - 25.
	std::array<float, 5> knowledge{};
	// Heroes: the npcs row's perks (lower case) and the percentages that scale
	// the pools after an experience gain (XpRules._pool).
	std::vector<std::string> perks;
	float healthPerk = 0, manaPerk = 0, backstabPerk = 0;
	// Heroes: the equipment's weight and the most it can carry (Str x 12 x
	// (1 + lift %)); the vitality / spirit perks' regeneration %.
	float load = 0, maxLoad = 0, regenHpPercent = 0, regenManaPercent = 0;
	// Use/Steal (Session.steal_value): the prototype's steal_skills; a
	// character with an npcs row uses its Dex and Use/Steal skill (skills[0]).
	float stealSkills = 0;
	float tameSkills = 0;  // the prototype's "tame skills" (taming's threshold)
	bool npcRow = false;
	float npcDex = 25;
	// CL-650: the npcs row's strength and intelligence (0x5136d0 takes them for a map unit too), and its experience
	// as BuildNpcStats books it (experience x 1.04^(Int - 25)); 0 without a row.
	float npcStr = 25, npcIntel = 20;
	int science = 0;
	// The prototype's "experience": the reward for killing it (XpRules.on_kill, default 1).
	float killExperience = 1;
	// The prototype's base_level (Game.unit_level, default 1) and altitude
	// (a flier's height above the ground, metres; GameUnit.cannot_reach_high).
	int baseLevel = 1;
	float altitude = 0;
	// The unit panel's preview scale (UnitPanel / Paperdoll._exe_frame, default 1).
	float infoScale = 1;
	// Heroes: the npcs row's experience (CampaignState.ensure_hero exp_total).
	float totalExperience = 0;
	// Loot (Items.roll_loot): the prototype's carried item specs, and its
	// loot / rare_loot records [chance %, category mask, min, max].
	std::vector<std::string> items;
	std::array<float, 4> loot{}, rareLoot{};
	// Body parts (head, torso, left / right arm, left / right leg) and what the
	// legs' wound factor scales: the race's run / walk speeds and tuning_move.
	std::array<PartSpec, 6> parts{};
	float raceRun = 0.4f, raceWalk = 0.16f, tuningMove = 1;
	// The race's sneak (kneeling) and crawl speeds, when its speeds list has four.
	bool stanceSpeeds = false;
	float raceSneak = 0, raceCrawl = 0;
};
// imported: a .mob record's own stats block that applies (mobImports), laid
// over the prototype and race rows first (Combat.mob_import).
UnitStats unitStats(const Database& db, const std::string& prototype, const std::vector<int32_t>* imported = nullptr);
// Skills.base_pool: HP (Str) or MP (Dex) at total experience; ai.reg RPG values 25, 30, 50, 1.1, 1.61.
// mana: the stamina pool from Dex ("MP Val"), else HP from Str ("HP Val").
float basePool(float totalExp, float attribute, bool mana = false);
// A campaign hero (CampaignState.ensure_hero + Combat.hero_stats, no perks or
// worn armour): attributes, experience and skills from the npcs row of the
// prototype's name, the prototype's first weapon from items.idb.
// Armors / Weapons: the hero's equipment (the prototype's wears and weapon when null).
// CampaignState's hero record, its training (Skills / Perks): the six
// skills of Skills.LIST (0..100) and the known perks (lower case).
// heroTraining reads them from the npcs row (Skills.from_npc: skills2 slots
// 0, 1, 3, 4, 5 and skills[0] for Use/Steal; its perks).
constexpr int SkillCount = 6;
constexpr const char* SkillList[SkillCount] = {"melee", "archery", "science", "elemental", "sense", "astral"};
// A unit's trained skill: only a full list of the six (the unit's HasTraining) has one; any other list, 0. One rule for
// every seat's strip (PAR-ccc3c34: a guest read the third entry of any list, the host only of a trained one).
inline int trainedSkill(const int* skills, size_t count, int index) {
	return count == size_t(SkillCount) && index >= 0 && index < SkillCount ? skills[index] : 0;
}
struct Training {
	std::array<int, SkillCount> skills{};
	std::vector<std::string> perks;
	// The level script's GiveStrength / GiveDexterity / GiveIntelligence on
	// top of the npcs row's attributes (the remake's hero record holds the sums).
	int str = 0, dex = 0, intel = 0;
	// training_refund.gd "credit" (AUD-4ae3f87): a Godot hero's overpayment under the remake's older acquisition-order
	// perk prices, paid once by the next reset (full or to the starting skills) and gone after it.
	double refundCredit = 0;
};
Training heroTraining(const Database& db, const std::string& prototype);
// Training: the hero's own skills and perks instead of the npcs row's.
UnitStats heroStats(const Database& db, const std::string& prototype, const std::vector<std::string>* armors = nullptr,
	const std::vector<std::string>* weapons = nullptr, const Training* training = nullptr);
// GameUnit._refresh_weapon_range: a monster with an item weapon (weapon_type_id
// 8) attacks with its first held weapon, the map's UNIT_WEAPONS or else the
// prototype's weapon and second weapon: its range, and from a bow or crossbow
// reach max(1, range) and missiles; any other weapon reach max(1.3, range + 1.3).
void heldWeapon(const Database& db, UnitStats& stats, const std::vector<std::string>* mapWeapons = nullptr);
inline bool shotCarriesBlow(int heldWeaponType) { return heldWeaponType == 5 || heldWeaponType == 6; }
// CampaignState.merc_kit / map_unit_record: map files keep editor equipment even where the prototype has changed.
// A unit wears its prototype's kit; a record whose "need import" stats apply (mobImports) wears its own lists instead
// (477b00 releases the prototype's kit first, PAR-9b0c6af): its armours, a later one replacing an earlier one of the
// same slot, and its weapons, up to four. found: there is such a prototype.
// CL-638: an importing record's spells replace the prototype's too (477b00 -> 531820 after the release); ownSpells
// says the kit's spells apply, spells holds them in lower case.
struct MapUnitKit {
	bool found = false;
	std::vector<std::string> armors, weapons;
	bool ownSpells = false;
	std::vector<std::string> spells;
};
MapUnitKit mapUnitKit(const Database& db, const std::string& prototype, const std::vector<std::string>& armors,
	const std::vector<std::string>& weapons, bool imports, const std::vector<std::string>& spells = {});
// Projectile: a weapon's arrow homes on the target's centre + 1 m. game.exe 67aa70 (effect type 0x5b) steps
// 1.3333334 m of planar distance per logic tick, z scaled with x and y, and arrives when the planar distance is
// under one step (AUD-e7f0860; the remake flew 28 m/s along the 3D distance).
constexpr float ArrowStep = 1.3333334f;
struct MissileStep {
	Vec3 at;
	bool arrived = false;
};
MissileStep missileStep(const Vec3& from, const Vec3& goal, float dt);

// XpRules (single player, the original's party split; no perks): a party
// member's experience record. `exp` is the unspent experience, `total` the
// lifetime total that sizes the HP / MP pools, `debt` the experience owed
// after a death (stored positive; paid off before anything is added).
struct Experience {
	float exp = 0, total = 0, debt = 0;
};
// XpRules._party_split: each of `members` living party units' share (float32).
float partyShare(float amount, int members);
// The same split under the remake's "sp_full_xp" option: 0 the original
// equal shares, 1 the whole amount for every member, 2 the whole amount for
// the main hero (the player's first roster hero, Zak) and the equal share for
// the others.
float partyShareFor(float amount, int members, int option, bool mainHero);
// XpRules.gain: share x 1.04^(Int - 25) pays off the debt first; the rest goes
// to exp and total. Returns the experience added to the total; `gained`
// receives the whole gain (the floating "EXP" number).
float gainExperience(Experience& e, float share, float intel, float* gained = nullptr);
// CUnitServer::Level 0x556760 (PAR-7d9c4ba): a hero's level from its total experience,
// round-half-even(ln(total / Consider Modifier) / ln(Consider Log Base)) on the x87 (271 -> 1,
// 1000 -> 3, 10000 -> 8, 100000 -> 13). A total of 0 (or less) gives the FPU's integer
// indefinite, INT_MIN, as the original's; levelGap compares levels as game.exe's 32-bit
// subtraction does, so that level is never "too strong" to fight and every target is far below it.
int unitLevel(float totalExperience);
inline int levelGap(int targetLevel, int ownLevel) { return int(uint32_t(targetLevel) - uint32_t(ownLevel)); }
// XpRules._pool: the HP (Str) or MP (Dex) pool at a total, 0 for total <= 0
// (the refresh after a gain keeps HP at least 1).
float experiencePool(float total, float attribute, float perkPercent = 0, bool mana = false);
// Perks.best: the highest perks.pdb "modifier" among the known perks of a
// family (the code without its rank digits: "sword2" -> "sword"), else 0.
float perkBest(const Database& db, const std::vector<std::string>& perks, const std::string& family);
// Perks.WEAPON_PERK: the weapon type's perk family ("" for none).
std::string weaponPerk(const std::string& weaponType);
// Combat.named_weapon_ratings: a named unit (a script-name id, not a hero)
// holding a weapon item ("<base>.<material>" in the weapons table) attacks
// and defends with ftol(weapon attack / defence + T), T = the type's skill
// (melee for type_id 0-4, archery for 5 / 6) + Dex + the Dex perks - 25 +
// the weapon family perk. The skills, Dex and perks come from the npcs row
// of the prototype's name, else the prototype: Dex = mana / 3, both skills
// round(general_skills). False for a weapon not in the weapons table.
bool namedWeaponRatings(const Database& db, const std::string& prototype, const std::string& weapon, int& attack, int& defence);
bool namedWeaponRatings(const Database& db, const std::string& prototype, const std::string& weapon, float& attack, float& defence, int& held);
// 54f630's named branch: the held item's damage, not the prototype's (AUD-f0e3349). 6a2da0 rolls the item's
// minimum + random x its spread, the weapons row's min_damage x m and max_damage x m (m the material's damage,
// as Items.damage); 6a0730 copies its seven damage factors ("damage"). False for a weapon not in the table.
bool heldItemDamage(const Database& db, const std::string& weapon, float& lo, float& hi, float (&types)[7]);
// Combat.strike_roll: a hero striking in melee from within 60 degrees of the
// back of a target not in combat stance backstabs: the blow always lands and
// deals ai.reg RPG BackstabAdd (tuning(); 3 in the shipped file) + the bs
// perk / 100 times the damage. `facing`: the target's unit facing; positions EI xy.
// The positions are the units' feet in 3D: 530a60 normalises the full attacker-to-target vector, so a height
// difference narrows the rear cone (AUD-8091e63); the facing is the target's level forward.
bool backstabs(bool heroMelee, bool targetAlert, Vec2 facing, Vec3 targetPos, Vec3 attackerPos);
inline float backstabFactor(float perkModifier) { return tuning().backstabAdd + perkModifier / 100.0f; }

// Items.from_spec: "<item>" or "<item> [<n>]" -> (id, n); "spell container [c]"
// -> "spell:c"; "prototype.<x>" -> "keystone:<x>", "modifier.<x>" -> "rune:<x>";
// another bracket is an enchantment, "<item>|<spell>". Lower case.
struct Stack {
	std::string id;
	int count = 1;
};
Stack parseStack(const std::string& spec);
// Items.canonical_equipment: the database's raw '<base>.<material>[<spell> {<runes>}]' (a unique item in a
// prototype's weapon or wears, a map kit) as the remake's '<base>.<material>|<spell>{<runes>}', its wear kept;
// only when the item, its material and its spell all exist, else the id unchanged (GH-313).
std::string canonicalEquipment(const Database& db, const std::string& id);
// Items.roll_loot: the prototype's items (each stack's count), the map
// record's quick and quest items, then the gold as one "money [n]" when n > 0
// (CHoover::CollectLoot 0x461cb0, PAR-14dbdfa): each of loot and rare_loot
// [chance, _, min, max] gives round-half-even(min), or the truncated float in
// [min, max) when max > min, kept when the percent roll is within the chance;
// the two are summed and clamped at 0.
int lootGold(const std::array<float, 4>& roll, const std::function<float()>& random01);
std::vector<std::string> rollLoot(const UnitStats& stats, const std::vector<std::string>& quickItems,
	const std::vector<std::string>& questItems, const std::function<float()>& random01);
// Items.kind: "weapon", "armor", "quick", "quest", "material", "loot", "spell",
// "keystone", "rune" or "" (the table the id's base, before its ".material", is in).
std::string itemKind(const Database& db, const std::string& id);
// Spells.parse's prototype: the spell_prototypes row whose code is the
// spell's code (before "{", trimmed, lower case); null for none.
const DbRow* spellPrototype(const Database& db, const std::string& spell);
// Items.look's picture index of a spell piece: a spell container
// ("spell:<spell>") or a keystone ("keystone:<spell>") its prototype's
// texture_type, a rune ("rune:<code>") its spell_modifiers index; -1 for
// none or another item.
int spellPieceTexture(const Database& db, const std::string& id);
// CampaignState.ensure_hero: the hero's spells, its monster prototype's
// "spells" (lower case), shown on the camp's skills screen.
std::vector<std::string> heroSpells(const Database& db, const std::string& prototype);
// Session._quest_item_key: the item's table row name (trimmed, lowercased),
// else the id itself; the key HaveItem / EraseQuestItem compare.
std::string questItemKey(const Database& db, const std::string& id);
// vm.gd _quest_item_name for a number: the quest_items row with that
// script_id, its name lowercased; else the number as text.
std::string questItemByScriptId(const Database& db, int scriptId);
// vm.gd _quest_complete: the quests.qdb record's experience (0 when unknown).
float questExperience(const Database& db, const std::string& quest);
// game.exe 0x4b6760 case 0x9f: QuestComplete awards and flags the traders only when 0x4c9c90 finds the quest's record
// (AUD-f7f149f: an unknown id restocked every trader).
bool questKnown(const Database& db, const std::string& quest);
// SideQuests.all: a quest map's (maps/<q>.mq) "<q>/map.txt" names the zone map
// it plays on in the line after "#res" (its first word, lower case); "" none.
std::string sideQuestMap(const std::string& mapTxt);
// Items.title (no enchantment suffix): the texts entry "<prefix> <base> <material>",
// "<prefix> <base>" (weapon, armor, qitem, questitem, litem), "material <m>" for
// materials, a fixed item's text by its material type, else the capitalized
// base with its "matshort" material. First line.
std::string itemTitle(const GameData& data, const std::string& id);
// Items.type_text: "string item_weapon" / item_armor_upper (helm, plate,
// leggins) / item_armor_lower / item_potion / item_wand / item_material /
// item_loot / item_quest / item_modifier / item_prototype / item_spell.
std::string itemTypeText(const GameData& data, const std::string& id);
// Items.log_text: "string format_item1" with the type line and the name
// ("format_item2" with the count), else the name.
std::string itemLogText(const GameData& data, const std::string& id, int count = 1);
// ScriptVM._interact_reach for a corpse: use radius (figure radius + 0.05 m)
// + 0.3 x the corpse's use radius (float32); the walk stops 0.1 m inside, at least 0.3 m.
float lootReach(float unitRadius, float corpseRadius);
// Session.steal_value: a hero, or a character (a keyed unit, id in [1e9, 2e9), with an npcs row), Dex - 25 + its
// Use/Steal skill; any other unit round(steal_skills). PAR-3344b50: the split is by the unit's key, not by the
// prototype's npcs row (session.gd tests the uid range first; ei-rebuild AttributeWithItems IsTextKey).
float stealValue(const UnitStats& s, bool hero, bool keyed = true);
// Session.steal: the theft works when the thief's value is above the target's.
inline bool stealWorks(float thiefValue, float targetValue) { return thiefValue > targetValue; }
// ACC-2457ef6: game.exe's party state sender 0x66e3f0 counts a hostile unit aiming at a party unit only from that
// unit's nearby list: the units within its sight or hearing reach (metres; the list's refresh, ei-rebuild
// AIViewer::Refresh). Within that reach its aggression puts the party in danger.
inline bool dangerReach(float distance, float sight, float hearing) { return distance <= (sight > hearing ? sight : hearing); }
// ScriptVM._interact_reach "steal": both body radii + 0.6 m (float32).
float stealReach(float thiefRadius, float targetRadius);
// What one theft takes from the target's pockets (its rolled loot), as game.exe's steal (0x54f000 ->
// Unit 0x531400, else WorldServer::Loot 0x5942d0): one item per theft. First its first carried item (the
// quest bag, in order); with none, one of its filled belt slots, drawn with pick(count) -> [0, count); with
// neither, everything at once, and the unit counts as looted (a later theft and its corpse give nothing).
struct Theft {
	std::vector<std::string> taken;
	bool emptied = false;  // took the rest: the unit is now looted
};
Theft stealFrom(std::vector<std::string>& pockets, const std::vector<std::string>& questItems,
	const std::vector<std::string>& quickItems, bool looted, const std::function<int(int)>& pick);

// GameUnit body parts (unit.gd _init_parts ... heal): six parts sized
// max HP x size / torso size; the unit's health is max - sum of each part's
// lost fraction (1 when below 0) x lethality x max. A part loses its own
// damage; below 0 it is disabled (state 2), below -5 x its max or hit by a
// damage type at least its max that its sever mask names it is severed
// (state 1). Whole-body damage and healing are shared by lethality.
struct BodyPart {
	int type = -1;
	uint32_t sever = 0;
	float size = 0, lethal = 0, cur = 0, max = 0;
	int state = 0;  // 0 none, 1 severed, 2 disabled, 3 intact
};
struct Body {
	std::array<BodyPart, 6> parts{};
	float maxHp = 0;
	bool empty = true;  // no torso: plain health
};
Body makeBody(const std::array<PartSpec, 6>& specs, float maxHp);
float bodyHp(const Body& b);
// _hurt_part; returns true when the part was severed now.
bool hurtPart(Body& b, int part, float damage, const std::array<float, 7>* types = nullptr);
// A single-type hit carries its type into each part's post-armor damage.
// A negative type keeps the scalar damage path.
void bodyDamage(Body& b, float amount, int damageType = -1);
// body_damage with its layers callable: each living part's own amount (the
// whole hit less that part's worn layers), shared out as bodyDamage does.
void bodyDamageParts(Body& b, const std::array<float, 6>& amounts, int damageType = -1);
void healBody(Body& b, float amount);
void setBodyMaxHp(Body& b, float maxHp);
// Remake option "revive" (game/revive.gd Revive): a living party member
// tends a fallen one for ReviveSeconds; it rises with ReviveHp. The work
// stops when the body moved more than ReviveMoved m; its progress shows in
// ReviveSteps steps.
constexpr float ReviveSeconds = 5.0f, ReviveHp = 1.0f, ReviveMoved = 0.75f;
constexpr int ReviveSteps = 20;
// GameUnit.rise: every part not missing (state > 0, severed ones too) is
// whole again (3), all at one fraction so that the body holds `total`
// health (at most maxHp).
void riseBody(Body& b, float total);
// Revive.progress: the held clip's elapsed share in ReviveSteps steps.
int reviveStep(float elapsed, float hold);
// The progress a co-op peer is sent (GameUnit's quantized action step): 0 none, else 1 + the step (AUD-4109dcd).
inline unsigned char reviveWire(float progress) {
    if (!(progress >= 0.0f)) return 0;
    const float p = progress > 1.0f ? 1.0f : progress;
    return (unsigned char)(int(p * ReviveSteps + 0.5f) + 1);
}
inline float reviveFromWire(unsigned char wire) { return wire == 0 || wire > ReviveSteps + 1 ? -1.0f : float(wire - 1) / float(ReviveSteps); }
// hit_part: the HIT_TABLE slot's part, else an intact neighbour, else any intact part.
// The draws are made as needed (unit.gd hit_part, 0x525b20): none for an empty body, one for the slot, a second only
// for the pick among the intact parts (AUD-30c4cb3). `draw(0)` is the slot's, `draw(1)` the pick's.
using PartDraw = std::function<uint32_t(int which)>;
int bodyHitPart(const Body& b, const PartDraw& draw);
int bodyHitPart(const Body& b, uint32_t random, uint32_t random2 = 0);
// wound_factor: the worst damaged part of a type, ai.reg RPG DamageLevel2 0 ->
// 0.33, DamageLevel1 0.5 -> 0.5, else 1. Legs scale tuning_move, arms actions.
float woundFactor(const Body& b, int type);
// run_refusal 1: a leg below DamageLevelRunLimit (0.5) of its max.
bool legsBlockRunning(const Body& b);
// _update_pose: a figure with relaxed clips limps on a wounded leg, the move
// cycles' modifier 2 at the legs' DamageLevel2Value (0.33), 1 at any other
// factor below 1, else 0 (times MOD_1 in the query).
int limpModifier(float legFactor, bool neutral);
// ai.gd _sentry / _guard: the look round carries the rest flag when the
// table random % 11 == 0; _calm_go then rests a unit not in combat stance
// whose figure is not a human ("unhu...") for one glance of n x the hold
// (the Rest order 0xb, animation state ST_REST until the next order).
bool restRoll(uint32_t random);
bool restsOnGlance(bool restFlag, bool alert, const std::string& figureTemplate);
// GameUnit._regenerate: every 15 logic ticks (0.825 s) a unit heals max HP x
// health_regen (x the effects' regen_mul) and, while idle (or always, with the
// remake's stamina_regen option and then at the health amount when busy),
// recovers max MP x mana_regen.
constexpr float LogicTick = 0.055f;
// The scene hour per logic tick: the original's clock rate, 1 / 900 hour (CampaignState.HOUR_SECONDS 900 x 55 ms).
constexpr double TickHours = 1.0 / 900.0;
// AUD-6fb6bf7: the scene hour advanced by hours in double precision, as the original computes it from ticks x rate +
// offset and Godot keeps it in a 64-bit float. precise is the running value; shown, the float the game reads, set
// elsewhere (a script's RunWorldTime, a load, a host's clock) restarts it. Adding to the float each tick drifted by
// up to a tick's increment (20.00857 h for the original's 20.00778 h after RunWorldTime(19) and 907 ticks).
inline float advanceSceneHour(double& precise, float shown, double hours) {
	if (float(precise) != shown) precise = shown;
	precise = std::fmod(precise + hours, 24.0);
	if (precise < 0) precise += 24.0;
	return float(precise);
}
// The logic steps one long frame runs at most (after a hitch, or a fast-speed frame): the units' logic and the
// world simulations that keep pace with it (tornadoes, weather) share it, so a hitch leaves none of them behind
// the others (AUD-c5c8d84, AUD-4eb1162).
constexpr int CatchUpTicks = 10;
// AUD-f89ab3a (owner, Q-67: split slow frames into whole world steps, like Godot, with a cap): world.gd _advance.
// A frame of d seconds of world time (the speed already applied) with acc seconds already gathered toward the
// next 55 ms tick is played as whole world steps when it holds two or more ticks: each step but the last
// completes one tick, the last carries the frame's final tick and the remainder. The frame takes at most
// ceil(5 x rate) ticks (world.gd's budget); the rest of a longer frame is dropped, so the game slows instead of
// falling behind. One entry: the frame as it is.
inline std::vector<float> worldSteps(float acc, float d, float rate) {
    if (!(d > 0.0f)) return {std::max(0.0f, std::isfinite(d) ? d : 0.0f)};
    const int budget = std::max(int(std::ceil(5.0f * std::clamp(std::isfinite(rate) ? rate : 1.0f, 0.0f, 8.0f) - 1e-4f)), 1);
    // A step slightly past the tick so float rounding never leaves it one short (the cut frame keeps it too).
    constexpr float Over = 1e-4f;
    d = std::min(d, LogicTick * float(budget) + Over);
    acc = std::clamp(std::isfinite(acc) ? acc : 0.0f, 0.0f, LogicTick);
    const int ticks = int(std::floor((acc + d) / LogicTick + 1e-4f));
    if (ticks <= 1) return {d};
    std::vector<float> out;
    float used = 0.0f;
    for (int i = 0; i + 1 < ticks; ++i) {
        const float step = (i == 0 ? LogicTick - acc : LogicTick) + (i == 0 ? Over : 0.0f);
        out.push_back(step);
        used += step;
    }
    out.push_back(std::max(0.0f, d - used));
    return out;
}
constexpr float RegenSeconds = LogicTick * 15.0f;
struct Regen {
	float health = 0, stamina = 0;
};
Regen regenStep(float maxHp, float maxMana, float healthRegen, float manaRegen, bool idle, bool continuous = false,
	float regenMul = 1, float regenHpPercent = 0, float regenManaPercent = 0);
// GameUnit._tick: a running hero loses max MP / 150 per logic tick.
float runStaminaDrain(float maxMana, float dt);
// 547890's running tick on the stamina pool: an empty pool at entry only ends the run (no acknowledgement);
// otherwise the drain is subtracted and only a negative result is "out of stamina" (ack 0x1d), the pool set
// to 0 and the run ended. A positive or exactly zero remainder runs on (AUD-01a3052).
struct RunStaminaStep { float mana = 0; bool exhausted = false, walk = false; };
// The drain is max x 0.006666667 a tick at x87 precision (a double constant), the result stored as a float.
RunStaminaStep runStaminaStep(float mana, float maxMana, float dt);
// cannot_run's stamina gate: a hero with a stamina pool and none left.
inline bool staminaBlocksRun(bool hero, float maxMana, float mana) { return hero && maxMana > 0 && mana <= 0; }
// severed_mask: bit i for each severed part i.
int severedMask(const Body& b);
// CampaignState.body_state "parts": per part [cur / max (1 with no max), state].
struct SavedPart {
	float fraction = 1;
	int state = 0;
};
std::array<SavedPart, 6> bodyState(const Body& b);
// WorldServer::StoreParty -> StoreRecord -> UnitStats::RestoreSlots (rebuild world/world_quests.cpp:275-302,
// units/unit_vitals.cpp:265-274): a party member that leaves a zone alive has every present part whole again
// (state 3 at full), so it arrives at full health with severed limbs back. Absent parts (state 0) stay absent.
inline std::array<SavedPart, 6> restoredSlots(const std::array<SavedPart, 6>& saved) {
	std::array<SavedPart, 6> out = saved;
	for (SavedPart& p : out)
		if (p.state > 0) p = {1.0f, 3};
	return out;
}
// apply_body: parts with state 0 (absent) are skipped; the others take the saved
// state and cur = fraction x their (current) max. False when nothing applied.
bool applyBodyState(Body& b, const std::array<SavedPart, 6>& saved);
// GameUnit._show_severed (remake option gfx_severed_limbs, on by default): the
// chain of a severed part's node (hd, lh1, rh1, ll1, rl1; the torso has none)
// is hidden, with every part below it. Per model part, true when hidden;
// `parent` is the rig's (the hair hangs under the head).
std::vector<bool> severedParts(const FigModel& model, const std::vector<int>& parent, int mask);
// SeveredLimb.throw: the copy leaves outward (unit vector `out`, ground plane)
// at PUSH 2.0-3.4 m/s and up at LIFT 1.2-2.1 m/s, spinning 5-9 rad/s; r* in [0, 1).
struct LimbThrow {
	Vec3 velocity;   // m/s, EI axes (z up)
	float spin = 0;  // rad/s
};
LimbThrow limbThrow(const Vec2& out, float r1, float r2, float r3);
// It rests 30 s on the ground, then sinks 0.35 m over 2 s.
constexpr float LimbRestSeconds = 30.0f, LimbSinkSeconds = 2.0f, LimbSinkDepth = 0.35f;
// is_dying_hp: 0.5 health or less is death.
inline bool dyingHp(float hp) { return hp <= 0.5f; }

// FlyingHP: a floating number `age` seconds after it was added. It lives 3 s;
// experience starts 0.5 s late. It drifts (120 t, -100 t) native pixels from
// its anchor and fades with alpha 1 - t, t = age / 3.
struct FlyingNumber {
	bool visible = false;
	float t = 0, dx = 0, dy = 0, alpha = 0;
};
FlyingNumber flyingNumber(float age, bool experience);
// The number a hit shows: trunc((before - after) x max HP) of the health
// fractions, so a blow that takes no health shows 0.
int hitNumber(float hpBefore, float hpAfter, float maxHp);
// GitHub #254: health as the player sees it. The original keeps health as a float but its unit view holds it as a
// rounded short (fistp, to nearest, halves to even; the info panel 0x647000 prints max(0, short +0x17e) / +0x180)
// and a unit is dead when that rounds below 1 (0x5156a0, dyingHp). The panels truncated instead, so a unit with
// 0.6 health showed 0 while alive.
int shownHp(float hp);
// The hit number over the shown health, as the unit view's numbers: the parts of a kill add up to the health shown
// before it (31 -> 8.7 -> 2.6 -> 0.3 shows 22 + 6 + 3, not 22 + 6 + 2).
int shownHitNumber(float hpBefore, float hpAfter, float maxHp);

// Combat.gd: the attack roll and its probability, the strike delay, and
// natural-armour absorption (Original armour formula, no worn layers).
int hitSpreadSteps(float spread);
float hitRoll(int rating, float spread, int residue, Vec2 adjustment, float penalty = 0);
// AI hostility (552e00 / 552d00, ai.gd _hate, _hostility_tick): each unit has
// a hostility mask of sides it is hostile to whatever the diplomacy. A blow,
// a miss, a failed theft (attacked) or a changed mask marks the unit; a
// marked unit claims its own sides and trades with each diplomacy friend
// (relation 0) within its help radius: each receives the other's sides it has
// not claimed, which wait 30 logic ticks and then join its mask (marking it
// again, so the hostility travels through the group). Each owner's party shares one
// mask. Claims are not saved.
constexpr float CallForHelpRadius = 7.0f;  // ai.reg Logic CallForHelpRadius (and its Default)
constexpr int HostilityClaimTicks = 0x1e;
struct HostilityUnit {
	int side = -1;
	Vec2 pos;
	bool dead = false;
	int64_t partyOwner = -1;
	float helpRadius = CallForHelpRadius;
	std::vector<int> mask, claims;
};
struct Hostility {
	struct Claim {
		int unit, ticks;
		std::vector<int> sides;
	};
	std::vector<int> marked;
	std::vector<Claim> pending;
	// _hate: true when a mask changed.
	bool hate(std::vector<HostilityUnit>& units, int unit, int side, bool attacked = false);
	// One logic tick: due claims join their masks, then the marked units trade.
	void tick(std::vector<HostilityUnit>& units, const std::function<int(int, int)>& relation);
	// propagate_hostility (553da9): damage passes a marked unit's hostility on
	// at once, not on the next tick. False when the unit was not marked.
	bool propagate(std::vector<HostilityUnit>& units, int unit, const std::function<int(int, int)>& relation);
	// seen_murder: before the victim falls, each living diplomacy friend of it
	// that perceives the victim or the killer (sees(observer, watched))
	// notices the killer and, unless the killer's side is its friend, hates
	// that side (not as an attack). Returns the witnesses, in order.
	std::vector<int> seenMurder(std::vector<HostilityUnit>& units, int dead, int killer,
		const std::function<int(int, int)>& relation, const std::function<bool(int, int)>& sees);
	static bool hates(const HostilityUnit& u, int side) { return std::find(u.mask.begin(), u.mask.end(), side) != u.mask.end(); }

private:
	// _propagate_hostility: claim the unit's own sides, trade with its friends in reach.
	void trade(std::vector<HostilityUnit>& units, int unit, const std::function<int(int, int)>& relation);
};
// The motivations a unit has (ai.gd _read_mots): logic models 0 and 4 none;
// aggression 0 Standard and 1 Revenge fight and suspect, 2 and 3 only watch
// corpses (and fear); heroes all of them.
struct Motivations {
	bool fight = false, suspicion = false, corpse = false;
	int fear = -1;  // Fear(0) / Fear(1); -1 without the motivation
	bool revenge = false;  // fights only what attacks it (ai.gd "revenge"), no engaging on notice
	bool player = false;   // the Player motivation alone (logic model 4, UMPlayer): ai.gd _player
};
Motivations motivations(int logicModel, int aggression, bool hero = false);
// Suspicion (the original "Suspection" motivation; ai.gd suspect,
// _susp_level, _investigate, _susp_go). The perception keeps one suspected
// point with a level that changes by delta every logic tick (no clamp); a
// new point replaces it only with a higher level. The motivation keeps its
// own level M (a new move copies the perception's, else M = min(M, P)); it
// takes over above 150 and ends below -50. While going to or looking at the
// point it loses 5 a tick within 5 m of it; idle with a failed walk, 50.
constexpr float SuspicionEnter = 150.0f, SuspicionEnd = -50.0f;
constexpr float HitSuspicion = 1000.0f;    // hit by a non-friend: at the attacker, -2
constexpr float HelpSuspicion = 900.0f;    // a call for help or a heard noise: -3
constexpr float CorpseSuspicion = 800.0f;  // a dead friend seen: -3
struct SuspicionGlance {
	float yaw = 0;  // radians, EI axes
	int ticks = 10;
};
struct Suspicion {
	bool has = false, active = false, busy = false;
	Vec2 pos, dest;
	float l0 = 0, delta = -2, m = 0;
	int t0 = 0, last = 0;
	std::vector<SuspicionGlance> look;
	bool corpse = false;  // a queued body's investigation (the "corpse" key); a new point clears it
};
inline float suspicionLevel(const Suspicion& s, int tick) { return s.l0 + s.delta * float(tick - s.t0); }
// AggressionMode::Leave (rebuild ai/unit_ai_modes.cpp:326-329): an NPC whose enemy is dead or gone forgets the
// noticed point (ForgetNoticed), so Suspection evaluates below the calm level and the unit goes calm instead of
// walking to the old hit or call point (ACC-288ae84). An enemy still alive (the unit left for another motive)
// keeps it.
inline bool forgetsNoticedAfterFight(bool npcBrain, bool enemyGoneOrDead) { return npcBrain && enemyGoneOrDead; }
// suspect: false when the kept point's level is as high or higher.
bool suspect(Suspicion& s, Vec2 at, float level, float delta, int tick);
// _investigate_corpses (CorpseWatcher): the next queued body may be taken
// while no suspicion is above 800 and no body's investigation is under way.
bool corpseQueueOpen(const Suspicion& s, int tick);
// unit.gd _do_attack: an NPC fighting a unit of another side that is no enemy
// of it (a revenge target, such as a script Attack's) drops the attack once
// it can no longer notice that unit (its sight x 1.05) and suspects the
// unit's spot (HitSuspicion, -2 a tick). A hostile target stays known.
bool dropsLostTarget(bool npc, int side, int targetSide, bool enemy, bool notices);
// The queued body at `at`: suspect(800, -3); when the kept point is then the
// body's, it becomes that body's investigation, entered again (not active)
// and true (the body leaves the queue); false keeps it queued.
bool takeCorpse(Suspicion& s, Vec2 at, int tick);
// _susp_go: a new move to dest; M = the level now, (rand & 3) + 1 glances of 10-40 ticks.
void suspicionGo(Suspicion& s, Vec2 dest, int tick, const std::function<uint32_t()>& random);
// CorpsePools suspicion record (the "suspicion" row of a unit): t0 and last
// as their age at the save (world time - t), rebased on the loading world's
// tick; the glances still to come, the walk under way and the point's level.
struct SavedSuspicion {
	bool active = false, busy = false;
	Vec2 pos, dest;
	float l0 = 0, delta = -2, m = 0;
	int age0 = 0, ageLast = 0;
	std::vector<SuspicionGlance> look;
	bool corpse = false;
};
// False for no suspicion (nothing to save).
bool saveSuspicion(const Suspicion& s, int tick, SavedSuspicion& out);
// restore_watcher: false (the unit keeps none) unless the levels and the
// point are finite; true sets t0 = tick - age0 and last = tick - ageLast.
bool restoreSuspicion(Suspicion& s, const SavedSuspicion& r, int tick);
enum class SuspicionStep { None, Enter, Active, End };
// One AI tick of the level arithmetic: Enter when M first exceeds 150, End
// (the suspicion cleared) below -50; distToPoint in metres (3D in the
// remake), failedIdle: idle at the point with the last walk failed.
SuspicionStep suspicionStep(Suspicion& s, int tick, float distToPoint, bool failedIdle);
// Fear (ai.gd _fear_priority, _fear_tick, _kiter). Its priority: 15000 for
// a ranged kiter (no spells, movement class < 6, legs fit to run) with the
// nearest noticed hostile within RangedAttackDist (RangedRunDist while it
// fights): at once while it flees, else when a spot 5 m straight away +-3 m
// can be walked to; 3000 with a hostile noticed; a suspicion above 50 while
// Fear is current or within r of its point: the level / 6; else -1000. r (the
// flee radius, 10 m) grows to 1.5 x the distance to an attacker of this tick
// and eases back: r = (30 r + 10) / 31; j (the flee spread, 3 m) eases back:
// j = (2 j + 3) / 3; 350 while the unit stands in a cell of a lasting area
// spell, keeping that point, or while the kept point still is one.
constexpr int FearKite = 15000, FearNoticed = 3000, FearDanger = 350;
struct FearState {
	float r = 10.0f, j = 3.0f;
	bool hasSpot = false;
	Vec2 spot;
	bool hasDanger = false;
	Vec2 danger;
};
// The cells of a lasting area spell (ai.gd add_danger / danger_at: the nav
// layer type 3 the original writes for firewall, litnwall and acid_fog): a
// circle of radius x 2 + 1 half-metre cells round the point, for a wall the
// 3D length of its half span instead, clipped by the signed plane
// delta . (-span.y, span.x) / (2 |span.xy|) < 1. Until: world seconds.
struct Danger {
	Vec2 at;
	float radius = 0.0f;
	Vec3 span;
	bool wall = false;
	double until = 0.0;
};
// The x87 FISTP of the query's half-metre cell (round half to even).
int dangerFistp(float x);
bool dangerCell(const Danger& d, int cx, int cy);
// danger_at: p in a live danger's cells (within the zone's cellsX x cellsY nav grid).
bool dangerAt(const std::vector<Danger>& dangers, Vec2 p, double now, int cellsX, int cellsY);
// The half-metre cells (x, y) one danger covers, by dangerCell, within the cellsX x cellsY grid: the cells the
// nav grid marks as a spell area while it lasts (ACC-92a542a).
std::vector<std::array<int, 2>> dangerCells(const Danger& d, int cellsX, int cellsY);
struct FearInput {
	bool kiter = false, fighting = false, fleeing = false;
	bool threat = false;
	Vec2 pos, threatPos;
	float attackerDist = -1.0f;  // metres to the attacker of this tick (3D, 5d2960), < 0 none
	// The unit's own height (m). 5d2960's suspicion radius test adds its square: the kept point is planar
	// (dx^2 + dy^2 + z^2 < r^2; AUD-34ba622).
	float z = 0.0f;
	bool fearOn = false;
	bool suspicion = false;
	float suspicionLevel = 0.0f;
	Vec2 suspicionPos;
	// danger_at, when lasting spells are about (empty: none).
	std::function<bool(Vec2)> danger;
	bool walking = false;  // a live ordinary walk also skips the kiting spot search
	// PAR-e75bf61: a flier (size class 0 at 0.5 m or more, ai.gd _flying). 5d2960 takes a new shelter in a lasting
	// spell area only for a unit of another size class or a lower height; a remembered shelter in danger still counts.
	bool flier = false;
};
// The lasting-spell danger that makes Fear take priority 350 (5d2960): standing in it (not for a flier), or the
// remembered shelter point being in it (any unit). Updates s.danger / s.hasDanger as fearPriority does.
bool fearDanger(FearState& s, const FearInput& in);
// _kiter.
inline bool kites(bool ranged, int moveClass, bool hasSpells, bool legsBlockRun, float legWound) {
	return ranged && moveClass < 6 && !hasSpells && !legsBlockRun && legWound > 0.6f;
}
// randRange(lo, hi): a uniform float; reach(spot, end): a walkable path to
// the spot within 3 d + 10, ending at `end` within 1 m of it.
int fearPriority(FearState& s, const FearInput& in, const std::function<float(float, float)>& randRange,
	const std::function<bool(Vec2, Vec2&)>& reach);
// think(): Fear takes over at 15000, at 3000 or above 150 with no foe to
// fight, over the Suspection motivation only at 350 above its level.
// 5d2390: a Revenge unit's rechoice keeps the attacker it answers while that one lives, and never asks
// the general chooser (5d0030) for another target; Aggression (and a Revenge unit with no living target)
// considers every noticed enemy (AUD-26df1bc).
inline bool rechoiceConsiders(bool revenge, bool targetAlive, bool isTarget) { return !revenge || !targetAlive || isTarget; }
// AUD-e39456e: the AI tick 5d53b0 gives the current motivation its priority + 100 and lets another take over only
// when strictly greater. A current Fear (fearCurrent) therefore holds above 50 against the calm 150 and against an
// active Suspection up to M - 100; danger (350) takes over from an active, current Suspection only when 350 > M + 100.
// suspicionM is the active Suspection's level, below -1e29 when none is active.
inline bool fearTakesOver(int fp, bool noFoes, bool suspicionMotive, float suspicionM, bool fearCurrent = false) {
	if (fp >= FearKite || (fp >= FearNoticed && noFoes)) return true;
	const int current = fearCurrent ? 100 : 0;
	if (!noFoes || fp + current <= 150) return false;
	if (!suspicionMotive) return true;
	if (fearCurrent) return !(suspicionM > float(fp + current));
	return fp == 350 && float(fp) > suspicionM + (suspicionM > -1e29f ? 100.0f : 0.0f);
}
// _fear_tick: the point fled (the nearest noticed hostile, else the unit's
// own spot in a danger cell or the kept danger point, else the suspicion's point, which is cleared unless Fear(1) and above 500). Within
// r of it and not already fleeing: walk to the kiting spot or 5 m straight
// away +- min(j, 2.5 r), and j doubles. Else the caller looks round, biased
// towards the point.
struct FearMove {
	bool walk = false, hasPoint = false, clearSuspicion = false;
	Vec2 dest, point;
};
FearMove fearStep(FearState& s, const FearInput& in, int flag, const std::function<float(float, float)>& randRange);
// Alarms (ai.gd invoke_alarm, _alarm_check, _alert, _alarm_tick): five world
// alarms 0-4. A unit is alerted, by its descriptor's alarm condition, by a
// noticed hostile (0 / 2), a hit (1) or a newly chosen motivation (2); an
// alerted unit whose descriptor raises an alarm counts 75 logic ticks down
// and then raises it at its position, once (until a descriptor switch). A
// raised alarm (not forced: only when off) switches every living AI unit to
// its descriptor n when that one is marked for use, or n is 0: not alerted,
// the countdown back to 75.
constexpr int AlarmCountdown = 75, AlarmSlots = 5;
struct Alarm {
	bool on = false;
	int time = 0;
	Vec2 pos;
};
struct AlarmUnit {
	bool dead = false, party = false, alerted = false;
	int left = AlarmCountdown, logicIdx = 0;
	std::vector<int> cond, raise, use;  // per descriptor
	int currentRaise() const { return logicIdx >= 0 && logicIdx < int(raise.size()) ? raise[size_t(logicIdx)] : 0; }
	int currentCond() const { return logicIdx >= 0 && logicIdx < int(cond.size()) ? cond[size_t(logicIdx)] : 0; }
};
struct AlarmWorld {
	std::array<Alarm, AlarmSlots> alarms{};
	std::vector<int> waiting;
	// _alert: the unit is alerted (once); a raising descriptor starts its countdown.
	void alert(std::vector<AlarmUnit>& u, int unit);
	// invoke_alarm: the units switched to descriptor i.
	std::vector<int> invoke(std::vector<AlarmUnit>& u, int i, Vec2 at, bool force, int tick);
	// _alarm_tick: one logic tick of the countdowns; the units switched by a raised alarm.
	std::vector<int> tick(std::vector<AlarmUnit>& u, const std::vector<Vec2>& pos, int tick);
};
// Delayed sounds (AI): a call for help or a heard noise reaches the unit
// after its ticks, as a suspicion of 900 (-3) at the spot; a call naming a
// known enemy also shows it.
constexpr int SoundTicks = 26;
constexpr float NoiseRange = 50.0f;
constexpr int StepNoiseTicks = 16;  // the corpse scan, and the step noise of a slow or acting unit: every 16th tick
// UnitServer::RunTick + UpdateMoveFactors (rebuild combat/combat_update.cpp:105-107, combat/combat.cpp:563-572):
// the step noise comes when (world tick & speedClass) == 0. speedClass is 15 while the unit acts; else, by its
// mode speed (ModeSpeedOf, our moveBase): above 1.2 every tick (0), above 0.6 every 2nd (1), above 0.3 every 4th (3),
// above 0.15 every 8th (7), else every 16th (15) (ACC-2457ef6). Godot read the mask as a constant 15.
inline int stepNoiseMask(bool acting, float modeSpeed) {
	if (acting) return 15;
	return modeSpeed > 1.2f ? 0 : modeSpeed > 0.6f ? 1 : modeSpeed > 0.3f ? 3 : modeSpeed > 0.15f ? 7 : 15;
}
struct Listener {
	int side = -1;
	Vec3 pos;  // metres
	bool dead = false, party = false;
	float hearing = 0;  // hear_factor x senses[3]
	float suspicion = -1e30f;  // the kept suspicion's level now
};
struct DelayedSound {
	int unit = -1;
	Vec2 at;
	int ticks = SoundTicks;
	int threat = -1;
};
// call_for_help: each living non-party diplomacy friend of the caller within
// its help radius (metres) gets a sound at `at`; its sounds of 26 ticks or
// more are dropped first.
void callForHelp(std::vector<DelayedSound>& q, const std::vector<Listener>& u, int caller, Vec2 at, int threat, float radius,
	const std::function<int(int, int)>& relation);
// noise_event: each living non-party unit within 50 m hostile to the source
// (isEnemy(listener, source)) whose suspicion is below 900 hears it when its
// hearing x loudness exceeds the 3D distance. Returns the hearers.
int noiseEvent(std::vector<DelayedSound>& q, const std::vector<Listener>& u, int source, float loud,
	const std::function<bool(int, int)>& isEnemy, int ticks = SoundTicks);
// The same noise made at a point other than the source's own (game.exe 0x5c98c0's point argument): heard by the
// source's enemies measured from `at`, who come to look at `at` (PAR-2103cfa: a fireball's blast).
int noiseEventAt(std::vector<DelayedSound>& q, const std::vector<Listener>& u, int source, Vec3 at, float loud,
	const std::function<bool(int, int)>& isEnemy, int ticks = SoundTicks);
// Fireball.lua: the blast's noise, loudness 5 after 4 ticks, at the landing point (decompile 681b70).
constexpr float BlastLoudness = 5.0f;
constexpr int BlastNoiseTicks = 4;
// One logic tick: the sounds now due, in order; the rest wait on.
std::vector<DelayedSound> soundTick(std::vector<DelayedSound>& q);
// help_radius: the unit's own (UNIT_LOGIC_HELP) unless it is the default.
// ai.gd _help_radius: the logic's help radius (CallForHelpRadius when none);
// one equal to CallForHelpRadiusDefault takes CallForHelpRadius.
inline float helpRadius(float logicHelp) {
	const Tuning& t = tuning();
	const float r = logicHelp < 0.0f ? t.callForHelpRadius : logicHelp;
	return r == t.callForHelpRadiusDefault ? t.callForHelpRadius : r;
}
// Combat.aim_penalty: an aimed strike lowers the roll by 25 at the head (0),
// 0 at the body (1), 10 at a limb (2-5); unaimed (-1) 0.
float aimPenalty(int aim);
// Combat.melee: an aim 0-5 is the struck part as it stands (no neighbour
// search); otherwise the hit table. -1 when the aimed part takes nothing
// (state < 2: severed or absent).
int aimedPart(const Body& b, int aim, const PartDraw& draw);  // a valid aim draws nothing
int aimedPart(const Body& b, int aim, uint32_t random, uint32_t random2 = 0);
// 0x54f970: a strike's part is fixed when it is set up, an aimed one as aimed, else rolled (0x525b20 falls back to an
// intact neighbour). An arrow carries it in its record (0x54f450); aimedPart at arrival refuses it if gone (0x525070).
int strikePart(const Body& b, int aim, const PartDraw& draw);
int strikePart(const Body& b, int aim, uint32_t random, uint32_t random2 = 0);
// 549ec0: once the aimed part is no longer intact, the order's later blows are unaimed.
inline int aimAfterBlow(const Body& b, int aim) { return aim >= 0 && aim < 6 && !b.empty && b.parts[size_t(aim)].state != 3 ? -1 : aim; }
float hitChance(int attack, int defence, float spread, Vec2 adjustment = {});
// The same query as an exact ratio (Combat.hit_chance's float64), as a roll's residues count it.
double hitProbability(int attack, int defence, float spread, Vec2 adjustment = {});
int strikeDelayTicks(float base, float actions, bool armed);
// UnitServer::RefreshVitals: a pending strike's remaining ticks x old rate / new rate, rounded half to even.
inline float rescaledStrikeTicks(float ticksLeft, float oldRate, float newRate) {
	return newRate != 0.0f ? std::nearbyint(float(ticksLeft * oldRate) / newRate) : ticksLeft; }
// 54ca40 (PlanAction, tried by ExecuteOrder 54d960 on every tick before ApproachTarget 54d140): the delay
// in ticks after which a melee strike started now lands on its target. Metres, radians, ticks. A target
// out of reach or not in front (cos 60 degrees) and moving is predicted at delay + hit ticks (vtable 0xd0)
// and admitted within the reach, or once a sample recedes within (reach + 0.5)^2; a target in reach and in
// front is struck from where it stands, with the escape limit (reach + 0.5 + 0.5 x (loops / 2 + hit) x
// speed)^2. Loops = round(pi / turn) + 3 delays; the delays too short to turn to the point are skipped,
// and a failed clearance ends the search (GitHub #252).
struct StrikeQuery {
	Vec2 at;              // the attacker
	float heading = 0;    // its facing, radians in the same frame as the positions
	float turnPerTick = 0;
	float reach = 0;
	int hitTicks = 1;     // the clip's impact tick (at least 1)
	Vec2 target;
	bool targetUnit = true, targetMoving = false;
	float targetSpeedPerTick = 0;
	std::function<Vec2(int ticks)> future;            // the target at now + ticks (moving targets)
	std::function<bool(Vec2 point, int ticks)> clear;  // FUN_0054c2f0: the strike line at that point
};
struct StrikePlan {
	bool ok = false;
	int delay = 0;      // ticks before the strike starts
	Vec2 point;         // where the target is at the impact
	float limit2 = 0;   // the blow's escape limit, squared metres (549d40)
};
StrikePlan planStrike(const StrikeQuery& q);

// nav_grid.gd _cell_value for water: depth in height steps (alt = 511 /
// max_altitude per metre) against the movement class height (1.6 m for
// standing humans). 0 dry, 1 shallow (speed 880/1024), 2 wading (800, cost
// + 30), 3 closed.
enum WaterCell { Dry = 0, Shallow = 1, Wading = 2, Closed = 3 };
int waterCell(float depth, float classHeight, float alt);
// Rectangles [x0, x1) x [y0, y1) covering the cells of a w x h grid where
// `on` holds: row runs, merged with identical runs of the following rows.
struct CellRect { int x0, y0, x1, y1; };
std::vector<CellRect> mergeCells(int w, int h, const std::function<bool(int, int)>& on);
float absorb(float damage, const std::array<float, 7>& types, const std::array<float, 7>& armour);
// Combat.armor_minimum's share: the "armor_formula" option 1 (20 % minimum
// damage) keeps 0.2 of each incoming damage type past natural and worn
// armour; 0 (the original) lets armour absorb all of it.
inline float armorMinimumFraction(int formula) { return formula == 1 ? 0.2f : 0.0f; }
// Combat.absorb with worn layers: per type the natural armour, then each layer
// outer first, never below `minimumFraction` of the incoming type (the
// optional armour rule's 0.2; the original 0).
float absorb(float damage, const std::array<float, 7>& types, const std::array<float, 7>& armour,
	const std::vector<std::array<float, 7>>& worn, float minimumFraction = 0, std::array<float, 7>* perType = nullptr);
// Items.armor_layer: absorption set 0 or 1 (absorption2) x the material's resist.
std::array<float, 7> armorLayer(const Database& db, const std::string& id, int set = 0);
// GiveUnitArmor's explicit override uses the first layer for gloves and leg gear.
using ScriptArmorSlots = std::array<std::array<std::array<float, 7>, 2>, 7>;
std::array<float, 7> scriptProtection(float base, const ScriptArmorSlots& slots);
// Combat.worn_layers / PART_LAYERS for a part group 0..3 (head, torso, arms, legs).
std::vector<std::array<float, 7>> wornLayers(const Database& db, const std::vector<std::string>& armors, int group);
// Combat.worn_layers with the pieces: per layer (outer first) the indices into
// `armors` and their summed absorption; broken pieces (by `wear`, the
// durability each has lost) take no part.
struct WornLayer {
	std::vector<int> items;
	std::array<float, 7> sum{};
};
std::vector<WornLayer> wornLayerItems(const Database& db, const std::vector<std::string>& armors, int group,
	const std::vector<float>* wear = nullptr);
// Items.max_durability: the prototype's durability x its material's (float32).
float itemMaxDurability(const Database& db, const std::string& id);
// Items.weight: the prototype's weight x its material's (1 without a record).
float itemWeight(const Database& db, const std::string& id);
// A unit's load (game.exe 0x5307b0): its weapons, armour and belt items, each item's weight once (a belt stack weighs
// as one item: its count, item +0x48, is not read), and each of its spells (at most 8) as its spell container, the
// "spell container" quick item (ACC-a21dc30).
float equipmentWeight(const Database& db, const std::vector<std::string>& items, int spells = 0);
// CampView._item_info for the bag's goods: weapons, armour, quick items
// (potions and wands), loot, quest items and materials. name: Items.title;
// rows: "Type", then by kind "Material %s x %d" (matshort, components),
// "Weight", "Energy" and "Complexity %d/%d", "Durability %d/%d" (lost: the
// item's wear), a weapon's damage "%d-%d <type>", actions, attack change and
// range (bows) or defence change, armour's general "Armor %.1f" and the
// types below it as "Vulnerability"; a material's class and resists. gap
// before the description (a potion 0), desc (Items.flavor) and its line
// budget (4; loot 7; potions 8). Labels are texts.res "string infoitem_<n>".
// partial: a part needing the spell tables (an enchantment's complexity and
// title, a potion's effect, spells, keystones, runes and blueprints) is left out.
struct ItemText {
	std::string name;
	std::vector<std::string> rows;
	float gap = 15;
	std::string desc;
	int lines = 4;
	std::vector<std::string> tail;
	// A spell's "Runes: <short title>, ... ." line (at most three lines, last).
	std::string wrap;
};
ItemText itemText(const GameData& data, const std::string& id, float lost = 0);
// Items.flavor: the texts entry's lines after the first, joined ("material
// <m>" first for materials, then "<prefix> <base> <material>", "<prefix>
// <base>", a fixed item's text by its material type).
std::string itemFlavor(const GameData& data, const std::string& id);
// run_refusal: 2 carrying more than the maximum load, 1 a leg too weak, else 0.
inline int runRefusal(float load, float maxLoad, bool legsBlock) { return load > maxLoad ? 2 : legsBlock ? 1 : 0; }
// Items.is_broken: round(max - lost) < 1 for an item with durability.
bool itemBroken(const Database& db, const std::string& id, float lost);
// Combat.absorb's wear (last_wear): each worn piece loses what got through it
// (after its layer, until the budget is spent); the attacker's weapon what the
// natural armour and the layers absorbed.
struct Wear {
	std::map<int, float> armors;  // index into the defender's armors -> durability lost
	float weapon = 0;
};
float absorbWear(float damage, const std::array<float, 7>& types, const std::array<float, 7>& armour,
	const std::vector<WornLayer>& worn, float minimumFraction, std::array<float, 7>* perType, Wear* wear);
// A melee blow's damage after armour (absorbWear with the armour floor), then the backstab multiplier (combat.gd and
// game.exe 525070 apply armour first). `plain`: the same without the floor (its telemetry); `wornStopped`: what the
// worn layers took beyond the natural armour at the same floor, before the multiplier (AUD-37f3d8f: measured after
// it against an unmultiplied, floorless baseline, a backstab credited worn armour with negative damage).
struct HitAbsorb {
	float damage = 0, armoured = 0, plain = 0, wornStopped = 0;  // armoured: before the multiplier
	std::array<float, 7> perType{};
	Wear wear;
};
HitAbsorb absorbHit(float damage, const std::array<float, 7>& types, const std::array<float, 7>& armour,
	const std::vector<WornLayer>& worn, float minimumFraction, float multiplier);
// ai.reg RPG "Item Durability Critical" (tuning().itemDurabilityCritical,
// 0.3 shipped): the owner is warned below that share of the maximum.
// GameUnit.hit_part for an intact body: HIT_TABLE[random % 20] (0 head ... 5 right leg).
int hitPart(uint32_t random);
// GameUnit.part_group: head 0, torso 1, arms 2, legs 3.
int partGroup(int part);

// ai.gd _patrol_points: each guard point moved to the centre of its 0.5 m
// cell, its actions as glances (direction to the look point, 0 when equal);
// a non-cyclic route is followed by the same points in reverse.
struct Glance {
	float angle = 0;      // radians, EI (atan2 of y, x)
	int ticks = 0;        // hold, logic ticks
	bool rest = false;
	float turnSpeed = 0;  // radians per tick; 0: the unit's own
};
struct PatrolPoint {
	Vec2 at;
	std::vector<Glance> glances;
};
std::vector<PatrolPoint> patrolRoute(const MobLogic& logic);

// Movement classes (nav_grid.gd CLASS_HEIGHT, unit.gd _class_of / _measure_figure).
// Class 0 flies over water; 1-7 close water from their class height.
float classHeight(int cls);
// The water clearance waterCell uses for a class: class 1 is closed by any depth.
float classWaterHeight(int cls);
// The water band of a depth: how many of the walking classes 1, 2, 3, 5, 4, 6, 7
// (ordered by water clearance) it closes; 0 dry, 7 closes every walker.
int waterBand(float depth, float alt);
// The highest band a class may cross (fliers, class 0: all 7).
int passableBands(int cls);
// width <= 0.85: height < 0.6 -> 1, < 1.2 -> 2, < 1.9 -> 3, else 4;
// width <= 1.5: height <= 1.7 -> 5, else 6; wider 7.
int moveClass(float width, float height);
// A FIG header's box at a complexion (figure_geometry.gd from_figure).
struct FigBox {
	Vec3 centre, min, max;
	bool valid = false;
};
FigBox figBox(const Fig& fig, const Vec3& complexion);
// The standing movement class: fliers 0; else from the chest part's box width
// and the drawn parts' combined half height x 2 x head_height (characters at
// most 1.89 m), spiders twice as wide.
int standingClass(const FigModel& model, const UnitRig& rig, const Vec3& complexion, const UnitStats& stats,
	const std::string& templ);
// GameUnit._measure_figure _classes: the crawling, kneeling and standing
// classes, of the height x 0.2, x 0.6 and x 1 (fliers 0, 0, 0; no geometry 1, 2, 3).
std::array<int, 3> postureClasses(const FigModel& model, const UnitRig& rig, const Vec3& complexion, const UnitStats& stats,
	const std::string& templ);
// GameUnit._measure_figure: the figure radius in metres, (0.5 for a character,
// else the drawn parts' combined box's larger horizontal half-extent) x 0.9;
// 0.45 / 0.5 without geometry. The parts stand where the idle clip's first
// frame puts them (pose: origins only, the boxes unrotated), at their rest
// origins without a clip.
// outHalfZ: _measure_figure's figure_half_z, the combined box's half height.
float figureRadius(const FigModel& model, const UnitRig& rig, const Vec3& complexion, bool character, float* outHalfZ,
	const AnimClip* idle = nullptr);
// Combat._hit_adjustments (the original's unaimed roll, 553df0 / 555bd0): the 3D
// distance x 2 over the target's use radius x 20, subtracted from the roll,
// and the attacker's speed over the target's x 20, added (hitRoll's adjustment).
// The speeds are AttackParams.speed (hitSpeed), not the attack rate (ACC-edd7267).
Vec2 hitAdjustment(float distance, float useRadius, float attackSpeed, float defenceSpeed);
// AttackParams.speed: a named unit holding a weapon item uses that item's weight, any other unit its
// prototype's weapon_weight.
inline float hitSpeed(bool named, bool armed, float heldWeaponWeight, float protoWeaponWeight) {
	return named && armed ? heldWeaponWeight : protoWeaponWeight; }

// Stances (GameUnit STANCE_*: the original movement modes run / walk / sneak on
// knees / crawl).
enum Stance { StanceStand = 0, StanceKneel = 1, StanceCrawl = 2 };
// gait(): 0 crawl, 1 kneel, 2 walk, 3 run; and back (set_gait / restore_gait).
int gaitOf(int stance, bool run);
int stanceOfGait(int gait);
// _move_base's race speed: a stance uses the race's sneak / crawl speed when
// it has one, else run (when running and able) or walk.
float stanceRaceSpeed(const UnitStats& s, int stance, bool running);
// vis_factor: crawling 0.5, kneeling 0.75, standing 1; x 1.5 while casting.
float visFactor(int stance, bool casting);
// can_notice_with's peripheral vision: a unit in front (within 90 degrees of
// the facing) closer than the observer's peripheral_skills range is seen
// whatever its sight detectability (the terrain ray still applies).
bool peripheralSees(float distance, float peripheral, float angleRad);
// noise(): 0 unless walking, running or crawling; crawl 0.4, kneel 0.2, walk 1,
// run 2; times the ground's StepSound.
float moveNoise(const std::string& action, int stance, float stepSound = 1);
// eye_z: the eye at half height x 1.8, x 0.2 dead or crawling, x 0.7 kneeling (float32 steps).
float eyeOffset(float halfZ, int stance, bool dead);
// hear_factor: a standing runner hears half as far.
float hearFactor(bool running, int stance);
// _update_pose's ADB state: crawl ST_LIE, kneel ST_WARRY, else the given standing state.
uint32_t stanceState(int stance, uint32_t standing);

// Levers (levers.gd LeverSystem; the original CLeverObject): a state among
// `states`, shown by the figure's morph t = state / (states - 1).
struct Lever {
	int state = 0, states = 2;
	bool cycled = false, enabled = true;
	std::vector<int32_t> science{1, 0, 0};  // LEVER_SCIENCE_STATS
};
// set_state: state < 0 is the next one (wrapping only when cycled, else
// stopping at the last); otherwise clamped to 0..states-1. Returns the state.
int leverSetState(Lever& l, int requested);
float leverTarget(const Lever& l);
// The switch time in 55 ms ticks: < 0 takes the lever's levers.ldb switch_time (10 without a row).
float leverSwitchTicks(float requested, float tableTicks);
// A lever template's levers.ldb row: switch_time (55 ms ticks, 10 without a
// row) and switch_sound, the sfx.res path every animated switch sounds at the
// object (LeverSystem._sound / GameSound.at: 3D, 8 / 40 m; none without a row).
struct LeverRow {
	float switchTicks = 10.0f;
	std::string switchSound;
	// PAR-c087c61: the use spots, fields 1-3 (place: up to two {along, across} pairs in the lever's frame; unknown:
	// the spot count; scale: the spots' distance factor at the far end of the phase).
	std::vector<float> spots;
	int spotCount = 0;
	float farScale = 0.0f;
};
LeverRow leverRow(const Database* db, const std::string& templ);
// PAR-c087c61, game.exe CLeverObject's use spots (ei-rebuild Lever::UseSpots): each record spot, its direction turned
// by the lever's rotation (its x and y axes), at ((1 - phase) + phase * farScale) * length + the user's radius from
// the lever. `phase` is the lever's third complection value. No spots: the lever is used from any side in reach.
std::vector<Vec3> leverUseSpots(const LeverRow& row, const Vec3& at, const Quat& rotation, float phase, float userRadius);
// A use spot is reached, and a path to it counts, within 0.2 m on the ground (FindUseSpot, PlanAction).
constexpr float UseSpotReach = 0.2f;
// The port's grid closes some authored spots that game.exe's leaves open (7 of 543 stock levers have every spot
// closed: stst28, stwa9, stga6 in bz15h and LiA bz22k, cz4j, gz22k, gz36j). Such a lever keeps the reach rule rather
// than refusing every use; a lever with an open spot uses it.
inline bool useSpotsFallBack(int spots, int openSpots) { return spots > 0 && openSpots == 0; }
// apply's motion: end = now + ticks + 1, t = target - (target - from) (end - now) / ticks;
// the first whole tick shows `from`, tick ticks + 1 the target.
float leverMorphT(float from, float target, float ticks, float elapsedTicks);
// usable: enabled, and a lock whose first number is not 0.
bool leverUsable(const Lever& l);
// levers.gd restore_row for a legacy Godot row (no use_v marker, which did not record whether use or a script
// reached the end): a single-state mechanism, or a noncycling one at its last state, is used up and comes in
// disabled; the Catacombs recall switch keeps its flag. `enabled` is the row's flag (AUD-5b3fb82).
bool leverLegacyEnabled(const Lever& l, bool enabled, bool recallSwitch);
// The use approach (vm.gd _use_lever, NavGrid.find_object_path): the
// original lifts the object's own footprint and walks into its use reach.
// The port's object collision cuts a hole in the navmesh instead, so the walk
// goes to the navigable point nearest the object within reach + 3 m (metres,
// the search half-extent) and counts as arrived there; a walk that ended
// without reaching its point counts within reach + 0.2 m.
constexpr float UseApproachSlack = 3.0f;
inline float useApproachSearch(float reach) { return reach + UseApproachSlack; }
inline bool useApproachArrived(float dist, float reach, bool walkSucceeded) { return dist <= reach + (walkSucceeded ? UseApproachSlack : 0.2f); }
// A matching quest key can operate a door even when a plain Use skill check is disabled.
bool leverKeyFits(const std::vector<int32_t>& science, const std::vector<int>& questScriptIds);
// science_ok: the keys [1, 0, round(use)] and [8, script id, round(use)] per
// quest item; u = L0 & K0 opens when (u & 8 and K1 == L1) or (u & 7 and
// (L2 == 0 or L2 <= K2)), signed (the remake's fix of the unsigned compare).
bool leverScienceOk(const std::vector<int32_t>& science, float useValue, const std::vector<int>& questScriptIds);
// Script builtin 0xac SetScience(lever, id, value, f1, f2, f4, f8): the lever's
// LEVER_SCIENCE_STATS [flags, id, value], flags 1|2|4|8 for the non-zero f
// arguments (vm.gd: id and value truncated); [0, 0, 0] = scripts only.
std::vector<int32_t> scriptScience(double id, double value, const double flags[4]);

// ---- the quest journal (journal_panel.gd, vm.gd _on_var_changed, game_hud.gd _quest_note)
// A texts.res "quest <id>" document: the first line is the title, then the
// description; each "#subobj <n>" line starts objective n (its first line
// the title, the rest its text). Lines are trimmed and joined by spaces.
struct QuestObjective {
	std::string title, text;
};
struct QuestDoc {
	std::string title, text;
	std::map<int, QuestObjective> objectives;
};
QuestDoc parseQuestDoc(const std::string& doc);
// A campaign variable q.<zone>.<quest> (the quest: 1 open, 2 done, 3 failed)
// or q.<zone>.<quest>.<n> (objective n); anything else is not a journal key.
struct QuestVar {
	bool valid = false;
	std::string zone, quest;
	int objective = -1;  // -1 for the quest itself
};
QuestVar questVar(const std::string& key);
// JournalPanel.quest_entries: a quest is listed when one of its three-part
// variables is above 0 (sorted by id); four-part variables give the objectives'
// states. AUD-0e223df: the original's one quest window (CObjectivesWindow
// ShowZone 0x64cbd0, DrawQuestList 0x64d970) keeps a failed quest (3) apart
// from a completed one (2) with its own marker, so the journal lists it as
// failed, not under Completed.
struct JournalEntries {
	std::vector<std::string> active, done, failed;
	std::map<std::string, std::map<int, float>> objectives;
};
JournalEntries journalEntries(const std::map<std::string, float>& vars);
// ShowQuest 0x64dc20: an objective shows only while its state is not 0; 2 adds
// obj_completed, 3 obj_failed (the journal: a tick or a cross).
enum class ObjectiveMark { Hidden, Open, Completed, Failed };
ObjectiveMark objectiveMark(float state);
// GameHUD._quest_note: the text window label's texts.res key for a change,
// "string combat_<get|complete|failed>_<quest|subobj>" (2 complete, 3
// failed, anything else get); empty when the change shows no line (an
// objective of a quest whose own variable is 0).
// multiplayer: the field handler's network branch skips the parent-quest check
// (AUD-3389430): on the original's multiplayer maps (LMP) a sub-objective note shows even before its quest is given.
// A co-op campaign runs the solo campaign's scripts and keeps the solo rule (CL-542).
std::string questNoteLabel(const QuestVar& v, float value, float questValue, bool multiplayer = false);
// The line's colour: objectives 0xffb331, quests 0xeee331 (RGB).
uint32_t questNoteColor(const QuestVar& v);
// The journal's scrolling text (journal_panel.gd's RichTextLabel): the first
// line shown stays within 0 .. total - visible, so the last page is full; a
// wheel notch moves JournalWheelLines, Page Up / Down a page less one line.
constexpr int JournalWheelLines = 3;
int journalScroll(int first, int total, int visible);
// The scroll bar at the right: the thumb's top and height in a track of
// trackH (the visible share, at least minThumb); height 0 when all fits.
struct ScrollThumb {
	float top = 0, height = 0;
};
ScrollThumb scrollThumb(int first, int total, int visible, float trackH, float minThumb);
// A press on the track (journal_panel.gd's RichTextLabel scroll bar; Port audit AUD-226d081: the painted bar did
// nothing): above the thumb a page up, below it a page down (a page less one line, as Page Up / Down), on the thumb
// no change (a drag starts). y is from the track's top.
int scrollTrackPress(float y, int first, int total, int visible, float trackH, float minThumb);
// A dragged thumb whose top is at thumbTop (from the track's top): the first line it shows.
int scrollFirstAt(float thumbTop, int total, int visible, float trackH, float minThumb);
// GameHUD._quest_note / _play_quest_sound: a shown change's sound priority
// (3 a completed quest, 1 a failed one, else the value) and its sound; the
// highest priority of a frame plays once: 1 buttons\\quest.wav,
// 2 buttons\\subcomplete.wav, 3 buttons\\complete.wav.
int questSoundPriority(const QuestVar& v, float value);
std::string questSound(int priority);
// QuestLights (game/fx/quest_lights.gd): objects with OBJ_QUEST_INFO carry a
// purple (96, 40, 112) light of radius 10 m, 2 m over them, while
// "q.<this zone>.<info>" is 1 (a unit carrier's figure is also lit white).
constexpr uint32_t QuestLightRgb = 0x602870;
constexpr float QuestLightRadius = 10.0f, QuestLightHeight = 2.0f;
// GitHub #283: flag 0x40 sends the quest light through the additive pass, which adds its colour after the texture
// (gfx.gd ei_draw_colour: srgb(albedo) * d + s), about (92, 38, 108) sRGB under it on any surface. An Unreal light is
// multiplied by the albedo: at the sun's intensity (FlatLightGain) it added 0.1 sRGB round the gz1g lever, unseen;
// at 256 x the sun the gate there gains (82, 27, 108).
constexpr float QuestLightGain = 256.0f;
// quest_changed: the key's part after the second dot (case kept; a change
// in another zone with the same suffix matches too); empty for none.
std::string questLightInfo(const std::string& key);
// _switch: 0 leaves the light alone, 1 makes it, anything else removes it.
enum class QuestLight { Keep, Show, Remove };
QuestLight questLightFor(float value);
}  // namespace play

// What a unit wears and holds (unit_model.gd gear_plan, Items.equipment_layer).
namespace gear {
// The map record's look; empty lists fall back to the prototype's wears and weapon.
struct Unit {
	std::vector<std::string> parts;  // .mob body parts
	bool hasArmors = false, hasWeapons = false;
	std::vector<std::string> armors, weapons;
	std::string texture;             // OBJPRIMTXTR (creatures)
	int skin = -1, hair = -1;        // -1: the prototype's; PlainSkin: the race's plain face (GitHub #311)
	bool peaceful = false;           // no helm or weapon
	// unit_model.gd create: an Autochess rank's look race (ArenaAppearance look_race), whose mask and skins dress the
	// figure; empty: the prototype's base_race (CL-548: a two-star lava elemental wore the ice prototype's skin).
	std::string race;
};
// GitHub #311: a story NPC whose character a player plays wears a face without its own features: the redress skin
// 07 for a man (unhuma), 15 for a woman (unhufe), as the issue proposes; its body and head both take it.
constexpr int PlainSkin = -2;
inline int plainSkin(const std::string& mask) { return mask == "unhufe" ? 15 : 7; }
// The skin a unit wears: its own index, the race's plain one, else the prototype's.
inline int skinIndex(int unitSkin, const std::string& mask, int prototypeSkin) {
	return unitSkin == PlainSkin ? plainSkin(mask) : unitSkin >= 0 ? unitSkin : prototypeSkin;
}
struct Plan {
	std::string mask;                // the race's redress mask (its template)
	std::map<std::string, std::string> meshFor;  // link part -> fig part drawn there
	std::vector<std::string> layers;             // body atlas, skin first
	std::string hairPart;            // drawn under "hd"; "" for none
	int hair = 0, faceSkin = 0;      // the hair index worn and the prototype's skin (DetailedHead.face_names)
	bool commander = false;          // the prototype's _arena_commander (an Arena LiA commander; DetailedHead.face_names)
	std::string helmLayer, weaponLayer;          // the secondary atlas, in this order
	// gfx_materials (unit_model.gd surfaces): per body layer its surface
	// response (highlight, roughness, metalness; skin first), and the helm's
	// and weapon's (surface_materials.gd equipment of the item's material).
	std::vector<std::array<float, 3>> surfaces;
	std::array<float, 3> helmSurface{0.04f, 0.96f, 0.0f}, weaponSurface{0.04f, 0.96f, 0.0f};
	std::set<std::string> helmParts, weaponParts;  // link parts using the secondary atlas
	std::string weaponType;          // "sword", "bow"...: the held, else the natural weapon
	// UnitWounds: race type 0x32 (redress wound layers, own arm and leg codes)
	// and the worn armour names (wounds::armourCover).
	bool character = false;
	std::vector<std::string> armors;
};
// "<base>.<material>" with any "|spell" or "@slot" suffix removed: {base, material}.
std::pair<std::string, std::string> itemId(const std::string& id);
// The redress layer of a weapon or armour row in a material, e.g. "pl_03.br.1";
// a material without an authored layer under the mask takes the first
// material of the same type that has one. "" for an unknown type.
std::string equipmentLayer(const Database& db, const ResArchive* redress, bool weapon, const DbRow& row,
	const DbRow* material, const std::string& mask);
// Without a database only the body (and natural weapons) are drawn.
Plan plan(const Database* db, const ResArchive* redress, const FigModel& model, const std::string& templ,
	const std::string& prototype, const Unit& unit);
// The layers blended in order (straight alpha "over") at the largest layer's
// size, each layer read as <mask><layer>.mmp from redress, else <layer>.mmp
// from textures; missing layers are skipped. Invalid when none is present.
// unit_model.gd WEAPON_BIT: the ADB clip code's weapon mask (sword 1 ... crossbow 64).
uint32_t weaponBit(const std::string& weaponType);
std::vector<Image> loadLayers(const GameData& data, const std::string& mask, const std::vector<std::string>& layers);
Image compose(const GameData& data, const std::string& mask, const std::vector<std::string>& layers);
// surface_materials.gd equipment: a materials row's type -> (highlight,
// roughness, metalness): metal (0.95, 0.40, 0.85), leather (0.24, 0.76, 0),
// hide (0.22, 0.73, 0), bone (0.27, 0.72, 0), stone (0.19, 0.84, 0), crystal
// (0.58, 0.32, 0), cloth (0.05, 0.96, 0), fur (0.03, 0.98, 0), else Dull
// (0.04, 0.96, 0), also without a material.
std::array<float, 3> equipmentSurface(const DbRow* material);
constexpr std::array<float, 3> SkinSurface{0.08f, 0.92f, 0.0f};
// unit_model.gd _compose_surface_image: the surface atlas (RGB = highlight,
// roughness, metalness) at the largest present layer's size, filled with
// the skin response, each present layer's alpha blended over it in its own
// response (SurfaceResponse.blend_layer), with mips. Invalid when none is present.
Image composeSurface(const GameData& data, const std::string& mask, const std::vector<std::string>& layers,
	const std::vector<std::array<float, 3>>& profiles);
Image composeSurfaceImages(const std::vector<Image>& images, const std::vector<std::array<float, 3>>& profiles);
Image composeImages(std::vector<Image> images, bool mipmaps = true);
}  // namespace gear

// ------------------------------------------------------------ DAYLIGHT -----
// The original day cycle (game/sky.gd, lights.gd, gfx.gd update_original /
// fog_start, campaign_map.gd): hourly colours from config/Lights[Cave]<Allod>.ini,
// the sun's path by the hour, and the fog's start distance.
namespace daylight {
struct Rgb {
	float r = 1, g = 1, b = 1;  // 0..1, the file's sRGB values / 255
};
// Sections ("sunlight", "ambient", "sky") of 24 hourly keys; a missing key is white.
struct Lights {
	std::map<std::string, std::array<Rgb, 24>> sections;
	// The colour at `hour` (wrapped to 0..24), interpolated between the hourly keys; white without the section.
	Rgb sample(const std::string& section, float hour) const;
};
Lights parseLights(const std::string& ini);
// config/lights[cave]<allod>.ini (lower case, as the files ship).
std::string lightsFile(const std::string& allod, bool cave);
// A zone exit (campaign_map.gd _parse: "#exit n" then "<to zone> <entrance>";
// "#deploy" / "#remove" x0 y0 x1 y1, the area the last of the two in file
// order; the label after #exit is ignored, records append in order).
struct ZoneExit {
	std::string to;  // lower case; "none" for a one-way entrance
	int toExit = 0;
	bool hasArea = false;
	float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // the area (EI units), x0 <= x1, y0 <= y1
	bool hasDeploy = false;
	float deploy[2] = {0, 0};  // the #deploy area's centre (where a party arriving here stands)
	// campaign_map.gd: the #remove rectangle and the #deploy rectangle (x0, y0, x1, y1).
	bool hasRemove = false, hasDeployRect = false;
	float removeRect[4] = {0, 0, 0, 0}, deployRect[4] = {0, 0, 0, 0};
	// PAR-38a191b: an optional fifth word on the #remove / #deploy line turns that rectangle about its centre
	// (degrees in the file, radians here). gz4g "To Tunnel" `113 196 116 200 45`; ei-rebuild map_database.cpp
	// ExitLine and ZoneExit::Contains.
	float removeAngle = 0, deployRectAngle = 0;
	float passtime = 0;  // "#passtime": the route's hours through this exit
	float viewDegrees = 0;  // camera direction, also the body fallback when #deployangle is absent
	bool hasDeployAngle = false;
	float deployAngle = 0;  // authored body quaternion angle, before the model-forward offset
};
// A zone's map.txt record ("#zone id allod type", "#res mpr mob", "#sky normal|cave",
// "#weather" + a line with none|rain|snow|tornado, "#maps" + the size in sectors
// and a line with the minimap and objectives pictures, the exits). As
// campaign_map.gd _parse: the type defaults to "game" in a record, the weather
// stays as written (empty: rain).
struct Zone {
	std::string id, allod, mpr, mob, sky = "normal", type, weather;  // mob: "#res"'s second word, else the mpr
	std::string minimap, objtex;  // textures.res names as written
	int sectorsX = 0, sectorsY = 0;
	std::vector<ZoneExit> exits;
	bool cage = false;  // "#cage": a conversation's partner walks in front of the hero (Briefings._face)
	// "#restrict x y r": a village's view and free-walking circle (EI metres, r <= 0 none).
	bool hasRestrict = false;
	float restrict[3] = {0, 0, 0};
	bool found = false;
	std::string figure;  // "#figure": its piece (game) or button (brief) on the travel map
	std::string camera;  // "#camera": a village's camera track (camera/<name>.cam)
	Vec3 position{};     // "#position": its place on the travel map (island space)
	bool hasPosition = false;
};
// CampaignMap: every zone record in file order, the quests' travel-map
// positions ("#quest <id>" first line) and the allods' figures ("#allod":
// arrow, pointball, quest marker, island "down", armor).
struct Campaign {
	std::vector<Zone> zones;
	std::vector<std::pair<std::string, Vec3>> quests;
	std::map<std::string, std::vector<std::string>> allods;
	// "#quest <id>" second line: its area on the objectives screen's zone picture (zone x, y pairs).
	std::map<std::string, std::vector<Vec2>> questAreas;
	const Zone* zone(const std::string& id) const;
};
Campaign parseCampaign(const std::string& mapTxt);
// CampaignMap.routes: the original's depth-first walk from `start` over the
// exits; reaching `dest` records the exit's entrance with the passtime summed
// along the path (-1 next to start; the last exit's passtime not added),
// the smallest per entrance, in the order first reached. A zone is walked
// through when off the path and: game with z.<id> = 2, edge with z.<id> != 1,
// brief with z.<id> != 0. varOf reads a GS var.
std::vector<std::pair<int, float>> routes(const Campaign& c, const std::string& start, const std::string& dest,
	const std::function<float(const std::string&)>& varOf);
// Session._route_options / _edge_options: every entrance a route from the edge
// reaches (a village: its first exit only), hours >= 0; the fallback walk over
// open zones.
struct TravelOption {
	std::string zone;
	int entrance = 0;
	float hours = 0;
};
std::vector<TravelOption> routeOptions(const Campaign& c, const std::string& start, const std::function<float(const std::string&)>& varOf,
	const std::function<bool(const std::string&)>& exists);
std::vector<TravelOption> edgeOptions(const Campaign& c, const std::string& edge, std::set<std::string>& seen,
	const std::function<bool(const std::string&)>& open);
// _travel_zone_states: an edge's adjacent game zones (entering it reveals them).
std::vector<std::string> adjacentGameZones(const Campaign& c, const std::string& edge);
// The record whose #res .mpr is `map` (case-insensitive); an unknown map is
// Gipat (EILights.allod_of: the id's last letter k Ingos, h Suslanger, else Gipat).
Zone zoneOfMap(const std::string& mapTxt, const std::string& map);
// The objects a development -EIMap without -EIMob plays: the map's own .mob when there is one,
// else its zone record's "#res" mob (basegipat has no basegipat.mob; bz1g plays it with basecam,
// as Godot's bench enters zone bz1g), else the map name. hasMob says whether maps/<name>.mob exists.
std::string mobOfMap(const std::string& mapTxt, const std::string& map, const std::function<bool(const std::string&)>& hasMob);
// CampaignMap.zone: the record with this id (case-insensitive); found false
// when there is none.
Zone zoneById(const std::string& mapTxt, const std::string& id);
// story_compat.gd _portal_cellar_link for both passages: LiA's Portal cellar and the Portal, each exit leading to
// the other through the authored entrance over the authored rectangle. Custom gates fail it.
bool portalCellarLinks(const Zone& cellar, const Zone& portal);
// Session.leave_zone's cases for a script's LeaveToZone target: a named zone
// with a map is entered directly; an "edge" opens the travel map; the
// pseudo-zone "endofgame" ends the game; anything else is unknown.
enum class Travel { Direct, WorldMap, Ending, Unknown };
Travel travelKind(const Zone& target, const std::string& id);
// Session._zone_variant: zone 6 (gz6g) loads the zone6_2.mpr terrain (its
// .mob stays zone6) once its GS var z.gz6g.frozen is 1; other zones' maps as written.
std::string zoneMap(const Zone& z, float gz6gFrozen);
// Session._deploy_parties: the centre of entrance `entrance`'s (1-based)
// deploy area, else the map's centre.
Vec2 deployCentre(const Zone& z, int entrance, float mapWidth, float mapHeight);
// Session._simulate_absence: an entrance without a deploy area catches up nothing.
bool hasDeploy(const Zone& z, int entrance);
// Session._deploy_parties: EI heading, not an engine yaw. Explicit body angle
// takes precedence over #view; authored models face EI -Y (a -90 degree offset).
float deployFacingDegrees(const Zone& z, int entrance, Vec2 start, float mapWidth, float mapHeight);
// WorldServer::Redeploy's rotation angle (radians): the exit's #deployangle, else facing away from the map's
// centre, atan2(start - centre) - pi / 2 (rebuild world_party.cpp:142-146).
float deployLineRadians(const Zone& z, int entrance, Vec2 start, float mapWidth, float mapHeight);
// RedeployParty's n-th member (EI metres from the first hero's spot): the first on the spot, the others 1.5 m apart in
// rows of three around it, never two on one point. PAR-add4717: the second took the centre cell (0, 0) again
// (Godot session.gd:3073 shares that); the original lays them out so (ei-rebuild world_units.cpp:88-108 PlaceInLine).
inline Vec2 redeploySlotOffset(int slot) {
	if (slot <= 0) return {0.0f, 0.0f};
	const int cell = slot == 1 ? 0 : slot;  // (slot % 3 - 1, slot / 3), the centre cell left to the first
	return {float(cell % 3 - 1) * 1.5f, float(cell / 3) * 1.5f};
}
std::string allodOf(const std::string& zoneId);
// EISky.light_dir_ei: the light's travel direction (EI space): azimuth
// hour x pi / 12, elevation 60 - |hour - 12| x 3.75 degrees from 4 to 20 h,
// else rising from 30 to 75 degrees at midnight (moonlight). Caves keep
// (0.5, 0.5, -0.7071).
Vec3 sunDirection(float hour, bool cave);
// Gfx.fog_start: 90 m by day (6-18 h and in caves), 50 m at night (22-2 h), linear between.
float fogStart(float hour, bool cave);
// Gfx.sun_day: 0 in the bluish moonlight, 1 in full white sun.
float sunDay(const Rgb& sunlight);

// The original sky dome (sky.gd: figures.res nask0sky.fig, an older figure
// version the remake reads as its ring profile): a surface of revolution of
// 7 rings around the eye, its origin 16 m below it; u runs 0.996 -> 0.004 over
// every 60 degrees of azimuth (Sky00 / Sky01 repeats 6 times around).
namespace sky {
constexpr int Rings = 7;
extern const float RingRadius[Rings], RingHeight[Rings], RingV[Rings], RingFog[Rings], RingNormalZ[Rings];
constexpr float EyeHeight = 16.0f;
// The figure turns by 0.000333 rad per 55 ms tick (outside caves).
constexpr float SpinPerSecond = 0.00033333333f / 0.055f;
struct DomeVertex {
	Vec3 pos;     // metres from the eye (EI space, z up)
	Vec2 uv;
	Vec3 normal;  // the figure's stored normal, pointing inward (lights the specular)
	float fog = 0;  // the vertex fog factor: 0 shows the clear [sky] colour, 1 the dome
};
struct Dome {
	std::vector<DomeVertex> vertices;
	std::vector<uint32_t> indices;  // triangles
};
// The rings at `segments` steps per 60 degree sector (a sector's two edge
// columns are separate vertices, u 0.996 and 0.004); a skirt from ring 0
// down to 3 eye heights below the eye in the clear colour; and the remake's
// gfx_sky cap from ring 6 to the zenith, fading into the clear colour,
// where the figure itself is open.
Dome dome(int segments);
// A vertex's specular weight: max(0, n . l)^2 x 150 / 255 against the light's
// travel direction l (the vertex colour's rgb is [sunlight] times this).
float specular(const Vec3& normal, const Vec3& lightTravel);
}  // namespace sky
}  // namespace daylight

// ------------------------------------------------------------------ FX -----
// The original particle emitters (game/fx/fx_emitter.gd FxEmitter, fx_types.gd
// FxTypes; the original CParticle), one update per 55 ms logic tick; drawing
// interpolates each particle from its previous to its current state. Ported
// types: 0x2001 campfire (torches), 0x2003 fire, 0x2004 smoke, 0x2010 fire wall, the hit blood
// and the spell emitters 0x2006 healing, 0x2009 fireworks, 0x200b casting,
// 0x2014 link, 0x2015..0x2017 / 0x201a spheres, 0x2018 clay ring, 0x2019
// teleport, 0x2027..0x202a and 0x202b..0x202e school casting; 0x2000
// fireball, 0x2002 fire blast, 0x2007 / 0x2008 poison fog, 0x200a tornado,
// 0x200c nuke, 0x200e mushroom / 0x2052 transform, 0x2011 / 0x204e arrows,
// 0x2012 acid ray, 0x2013 blue gas, 0x201b..0x2026 modifiers, 0x2030
// lightning blast, 0x2038 zone exit, 0x203d portal star, 0x203e portal,
// 0x2041 / 0x2042 hit stars, 0x2043 sparks, 0x2044..0x2046 / 0x204c vision
// stars, 0x2048 regeneration, 0x2049 feeble mind, 0x204a / 0x204b feet
// clouds, 0x204d wisp stars, 0x2051 start transform, 0x203c the quest
// messenger's midge swarm and the order marks 0x2039 (move path dots) and
// 0x203a / 0x203b (the target's green ring / red cross). The remake has no 0x2005, 0x203f,
// 0x2040, 0x2047, 0x204f or 0x2050 (FxTypes.create: null).
namespace fx {
constexpr uint32_t White = 0xffffffffu;
// A camera-facing square of half-extent size / cos(pi / 7) (the 2000
// renderer's screen-aligned quads, particle.gdshader SIZE_K).
constexpr float SizeK = 1.1099162f;
// The original's 100-byte record by field: vel is [8..10] (blood: the
// damping and size factors in x, y), ext [0xb..0xd], aux [0xe..0x10] (fire:
// z is the rise per tick; blood: the velocity), tag [0x15] (flag / index).
struct Particle {
	Vec3 pos, prevPos, vel, ext, aux;
	float size = 0, prevSize = 0;
	int frame = 0, prevFrame = 0, frameTimer = 0, life = 0, tag = 0;
	uint32_t color = White, prevColor = White;
	bool dead = false;  // removed at the next update
};
// A control point (0x38 bytes): v [0..2], v3 [3..5], v6 [6..8], v9 [9..0xb],
// the counters [0xc] and [0xd].
struct Control {
	Vec3 v, v3, v6, v9;
	int c = 0, d = 0;
};
// Skip: the zone exit 0x2038; the remake leaves it un-updated while it has
// been unseen for more than 0x38 drawn frames (caller-side, FxEmitter.e8).
constexpr uint32_t Emit = 1, NeedsCarrier = 2, Keep = 4, FromBone = 0x10, Skip = 0x20;
// A camera shake an update asked for (FxEmitter.shakes; CameraRig.shake_at
// at (x, y), p2, amp, decay): the mushroom 0x200e's first control tick.
struct Shake {
	float x = 0, y = 0, p2 = 0, amp = 0, decay = 0;
};
struct Emitter {
	int type = 0;
	uint32_t flags = 1;  // Emit, NeedsCarrier (spawns only with a carrier), Keep (alive without particles), FromBone, Skip
	Vec3 ofs, wp, dl;    // position (EI metres), this tick's motion
	Vec3 sd, upv;        // unit vectors across dl (side, up; zero when it moved <= 1 mm): the missile trails
	float moved = 0;
	int cc = 100, d0 = 0, d8 = 500, dc = 16, e4 = 10000, ec = -1;  // tornado 0x200a: e4 is the ARGB colour
	float d4 = 1000;
	Vec3 vmin, vmax;
	float s = 1, a110 = 0, m114 = 0, k118 = 1, k11c = 1, k128 = 1;
	float k120 = 0, k124 = 0;  // zone exit 0x2038: the rectangle's turn (cos, sin; ParticleFx.setup_zone: 1, 0)
	int bone = 0;              // the carrier's point (ParticleFx BONES: 1 head, 7 body...)
	bool hasCarrier = false;
	int c12c = 0;              // counter (healing, casting: the next stream head)
	Vec3 v130;                 // link 0x2014: source -> target; zone exit 0x2038: x 1 = closed (red stars)
	// Caller inputs while there is a carrier (ParticleFx.carrier_size: the
	// centre's height above the carrier point and the radius; carrier_height):
	// healing, casting, spheres, the school casting, the blue gas and the
	// modifiers read them on spawn, the regeneration 0x2048 every tick.
	// The defaults are the remake's for a carrier without figure geometry.
	float carrierCentre = 0, carrierRadius = 0.1f, carrierHeight = 1;
	// The wisp stars 0x204d (sp_wisp, a GameUnit carrier): its gait (3 runs:
	// four short-lived stars a tick) and death (the stars stop), set before
	// each update; -1 for a carrier that is not a unit.
	int carrierGait = -1;
	bool carrierDead = false;
	// The camera's forward, EI space, unit (ParticleFx.view_dir; (0, 0, 1)
	// without a camera): the modifiers 0x201f..0x2022 spread across it on spawn.
	Vec3 viewDir{0, 0, 1};
	// Feet clouds 0x204a / 0x204b while held: the carrier's left and right
	// foot (bones "ll3", "rl3"), EI metres, set before each update; without
	// them (hasFeet false) or without a carrier both clouds sit at wp.
	Vec3 feet[2];
	bool hasFeet = false;
	std::vector<Shake> shakes;  // asked for by update; the caller starts and clears them
	std::function<float(float, float)> ground;  // FxEmitter.ground: EI z at x, y (clay ring, fog, tornado, lightning blast, zone exit; none: 0)
	// The water's surface at x, y (FxTypes.under_water; none: no water): the
	// path dots and target marks under it are hidden (the original's depth test),
	// with the remake option path_through (through) kept at ThroughAlpha.
	std::function<float(float, float)> water;
	bool through = false;
	// The path dots 0x2039: the ghost's per-tick points (the emitter's "path"
	// meta, OrderMarks._ghost_ticks), up to index k11c; k118 the colour (0 grey,
	// 1 green, 2 orange).
	std::vector<Vec3> path;
	bool pathHasSurfaceHeights = false;  // Z is the walkable support, including raised floors (a target mark's wp.z too)
	std::vector<Control> cp;
	bool additive = false;
	std::string texture;  // textures.res atlas, 4x4 frames
	Vec3 wind;            // the remake's world wind: none (0)
	float windS = 0;
	std::vector<Particle> parts;
	uint32_t rng = 1;
	uint32_t rnd();       // the emitter's own random stream (xorshift32)
	float u01() { return float(rnd()) * 2.3283064e-10f; }
	float rr(float a, float b) { return a + (b - a) * u01(); }
};
// FxTypes.create: false for a type not ported (see above). The caller then
// sets the inputs (v130, k118..k124, the carrier sizes, viewDir, feet,
// ground) like ParticleFx.spawn's opt; the tornado's colour rgb (e4, white
// here) is the zone's sun.
bool create(Emitter& e, int type, uint32_t seed);
// FxEmitter.scale (ParticleFx.spawn: size / k128).
void scale(Emitter& e, float k);
// One tick (update_pre, then update_sim_script): the emitter is at
// *carrierPoint + ofs while it has a carrier, else at ofs; then the control
// points, the particles and the spawns. False when the emitter is finished.
bool update(Emitter& e, const Vec3* carrierPoint);
// The same at `at` with no carrier (ofs = at).
inline bool update(Emitter& e, const Vec3& at) { e.ofs = at; return update(e, nullptr); }
// FxEmitter.attach: with false, released where it is (ofs = wp).
void attach(Emitter& e, bool carrier);
void stop(Emitter& e);
// FxTypes.NAMES: a script particle source name (any case) to its type; 0 for
// an unknown name (CreateParticleSource then does nothing).
int typeByName(const std::string& name);
// ParticleFx.ONE_SHOT: the bursts that end by themselves; any other effect
// a unit carries is deleted (stopped) once the unit is dead.
bool oneShot(int type);
// MoveParticleSource (target, ticks): n = max(1, ticks) steps of
// (to - from) / n, one each logic tick.
Vec3 moveStep(const Vec3& from, const Vec3& to, int ticks, int& n);
// The 4x4 atlas cell of a frame (frame 0 at the bottom left of the decoded
// image) as (u0, v_top, u1, v_bottom) in image UV (v 0 at the top), 1/512 inset.
std::array<float, 4> atlasRect(int frame);
// A particle drawn at t (0 previous .. 1 current): centre, half-extent, ARGB
// colour lerp; the atlas frame is the previous one (ParticleFx._fill).
struct Sprite {
	Vec3 centre;
	float halfExtent = 0;
	float r = 1, g = 1, b = 1, a = 1;
	int frame = 0;
};
Sprite sprite(const Particle& p, float t);
// gfx_soft_particles (particle.gdshader): the fade in front of opaque
// geometry runs over max(min(SOFT_DISTANCE 0.6, the half-extent), 0.02) m so
// small sprites on the ground stay visible; the path_through types (move
// path dots, target marks 0x2039..0x203b) have none. 0: no fade.
constexpr float SoftDistance = 0.6f;
// ParticleFx.THROUGH_ALPHA: option path_through's dots and marks where something covers them.
constexpr float ThroughAlpha = 0.6f;
// ParticleFx.THROUGH_TYPES.
inline bool throughType(int type) { return type == 0x2039 || type == 0x203a || type == 0x203b; }
// FxTypes.through_alpha: the alpha a dot or mark under the water keeps (0 without the option).
inline int throughAlpha(int a, bool through) { return through ? int(std::lround(float(a) * ThroughAlpha)) : 0; }
float softRange(int type, float halfExtent, bool enabled = true);
}  // namespace fx

// ---------------------------------------------------------------- WIND -----
// The remake's optional vegetation wind (game/fx/weather_wind.gd, adapted from
// the owned renderer's weather_wind.h): slow weather spells, direction wander
// and a saturating storm drive on the terrain clock. It never changes the
// original weather simulation or water. Precipitation fades stay caller-owned.
namespace wind {
constexpr float Travel = 0.6375f;
constexpr float DefaultForce = 0.4f;  // the original DefaultWindForce (terrain.gd WaveState default)
uint32_t mapSeed(const std::string& name);       // FNV-1a 32 over the UTF-8 bytes
float lattice(uint32_t seed, int64_t cell);
float noise(uint32_t seed, float x);
// One wind frame. dirX/dirY: the unit direction in the remake's world XZ plane
// (Godot x, z), which equals Unreal's X, Y; EI = (x, -z).
struct Frame { float dirX = 1, dirY = 0, amplitude = 0, gust = 0; float phases[4] = {0, 0, 0, 0}; };
// weather_wind.gd sample. gradX/gradY are already in the remake XZ plane (terrain.gd passes Vector2(gradient.x, -gradient.y)).
Frame sample(double seconds, uint32_t seed, float gradX, float gradY, float force, float rain = 0, float snow = 0, bool sheltered = false);
// The SWAY shader's ei_vegetation_sway at remake-XZ point (px, pz).
float sway(float px, float pz, float seed, const Frame& f);
// figure.gd sways(): 4 barycentric albedo samples per triangle; a sample is
// cut out when its texel alpha < 0.5 (byte < 128). Accumulates over the
// rendered parts; an invalid albedo adds nothing (figure.gd sways without one).
struct SwayCount { int total = 0, cut = 0; };
void countCutOut(SwayCount& c, const Image& albedo, const std::vector<Vec2>& uv, const std::vector<uint32_t>& indices);
// >= 4 % cut-out samples. figure.gd's alternative leaf-mask test (>= 10 % of
// the SurfaceResponse foliage mask) is not ported: the leafy figures already
// reach >= 6.7 % cut-out samples and the rigid ones at most 2.3 %.
inline bool sways(const SwayCount& c) { return c.total == 0 || c.cut >= c.total * 0.04; }
}  // namespace wind

// The original's ground marks (game/fx/ground_marks.gd GroundMarks; so far
// the blood marks: hit splatters and death pools). A mark is a rectangle
// (centre, half-extents a / b, angle) on the ground with one atlas cell of
// its texture and the alpha base x min(1, life / fade); prints.db gives
// base alpha, life and fade per ground type.
namespace marks {
struct PrintRow {
	float alpha = 0;
	int life = 0, fade = 0;
	bool valid() const { return alpha > 0 && life > 0 && fade > 0; }
};
// prints.db "blood_prints" / "foot_prints" / "fire_prints": the "normal" row per ground type.
std::vector<PrintRow> printRows(const Database& db, const std::string& table);
struct Mark {
	bool foot = false;
	float x = 0, y = 0, a = 0, b = 0;  // EI centre, half-extents
	float grow = 0;                    // blood: size step per tick
	int growLeft = 0;
	float angle = 0, spin = 0;         // radians, per tick
	int life = 0, fade = 1;
	float alpha0 = 1;
	int blood = -1;                    // blood type - 1
	bool splash = false;               // hit splatter (not picked up by feet)
	int code = 0;                      // (blood type - 1) << 16 | atlas cell
	int turn = 0;                      // the cell turned turn x 90 degrees
};
// add_blood: growing from r0 to r1 over min(life / 2, 45) ticks and turning
// 30 degrees over its life; angleRand / turnRand are the two draws.
Mark blood(const PrintRow& row, float x, float y, float r0, float r1, int code, bool splash, uint32_t angleRand, uint32_t turnRand);
// _update: one 55 ms tick; returns the life left (the mark goes at 0).
int update(Mark& m);
// A death pool's recipe (GroundMarks.pool_record): what a save keeps of it,
// with the ticks it has aged. restorePool rebuilds the mark at that age
// (restore_pool), growing from r to 3 r; a fresh pool is age 0.
struct PoolRecord {
	float x = 0, y = 0, r = 0;
	int life = 0, fade = 0;
	float alpha = 0;
	int code = 0, turn = 0;
	float angle = 0;
	int age = 0;
};
PoolRecord poolRecord(const PrintRow& row, float x, float y, float r, int code, uint32_t angleRand, uint32_t turnRand);
// valid_pool: finite, 0 < r < 100, 0 <= age < life, 0 < alpha <= 1, a pool cell.
bool validPool(const PoolRecord& p);
Mark restorePool(const PoolRecord& p);
// The active ground-mark ledger has the same cap as the authority blood FIFO.
inline constexpr size_t MaxPoolLedger = 96;
struct PoolLedgerRow {
	int64_t id = 0;
	PoolRecord pool;
};
bool validPoolSite(const PoolRecord& pool, double width, double height);
bool validPoolLedger(int64_t epoch, int64_t baseline, int64_t revision,
                     int64_t activeEpoch, int64_t activeBaseline, int64_t receivedRevision,
                     const PoolLedgerRow* rows, size_t count);
// The shown opacity: (1 - fade progress) x alpha0, then the remake's
// display-space correction 1 - (1 - a)^2.2 (decals blend in linear light).
float opacity(const Mark& m);
// bloodprints.mmp cell (u0, v0, size) of a blood code: 4 x 4 cells of 0.25,
// a 2 x 2 block per blood type (cells 0 / 1 splatters, 2 / 3 pools).
std::array<float, 3> bloodCell(int code);
// hit: the splatter's half-extent r0 from the part's extents and its centre
// jitter of up to +-min(unit size, 1) m (draws a, b: rand % k each, k = round(R x 100)).
float hitRadius(float extX, float extY);
float hitJitter(float unitSize, uint32_t draw);

// Footprints. _passed: frame f was crossed going from prev to cur (a wrap
// counts the frames after prev and up to cur).
bool passed(float prev, float cur, float f);
// _step_frames: the first step record (frame + 1; 1 ends the list) crossed
// between the clip frames prev and cur, -1 when none.
int stepCrossed(const std::array<int32_t, 4>& steps, float prev, float cur, bool reverse = false);
// _step: the step index's leg (even = left unless first_step_right).
bool stepLeft(int index, bool firstStepRight);
// _sole_geometry: the sole of a foot from its world points (EI) and the
// foot's facing (EI xy): the lowest 3.5 cm of points in the foot's frame.
struct Sole {
	bool valid = false;
	float x = 0, y = 0;          // centre
	float w = 0, h = 0;          // half-extents across / along, clamped
	float angle = 0;             // the mark's angle: facing angle + pi / 2 (the cell's top along the facing)
	float height = 0;            // the lowest point
};
Sole sole(const std::vector<Vec3>& points, float forwardX, float forwardY);
// The foot mesh determines the contact patch. A footprint takes the walker's facing in EI xy.
void facePrint(Sole& s, float fx, float fy);
// The print of a contact (GitHub #166): the original's CWorldClient::AddFootprint call (534b60) takes the foot
// part's half-extents from its link header (part +0x1a8 across, +0x1ac along, set by SetFigureScale 517700), not
// the pose. Here: the part's rest vertices' half-extents (x across, y along) x the figure's scale, clamped as a
// sole, centred on the posed foot's whole extent along the contact's facing. A raised heel or a slope left only
// the toe within 3.5 cm and squeezed the print down to the 0.045 m clamp.
Sole print(const Sole& contact, const std::vector<Vec3>& posed, const std::vector<Vec3>& rest, float scaleAcross, float scaleAlong);
// add_footprint: the pool (not a splatter) within (w + h) / 2 of the print,
// whose blood the feet take; -1 when none.
int poolUnder(const std::vector<const Mark*>& blood, float x, float y, float w, float h);
// The print: code = left << 16 | footprint type. Its cell of footprints.mmp
// (or footprints<blood + 1> when bloody): (u0, v0, 0.0625, 0.125), the right
// leg's print in the cell's left half.
Mark footprint(const PrintRow& row, float x, float y, float w, float h, float angle, int code, int bloody);
std::array<float, 4> footCell(int code);
// add_scorch (FireBlast 0x2002 a = b = k11c, LightningBlast 0x2030 a = b =
// size, FireWall 0x2010): a footprint-style mark (no growth or turning) of
// the "fire_prints" row's life and fade, alpha0 = strength = min(k118 x 0.6,
// 1); none for a row without life or fade or strength <= 0. Its fireprints.mmp
// cell is one of 2 x 2 (r = rand % 4: u0 = (r & 1) / 2, v0 = (r >> 1) / 2, 0.5),
// turned r x 90 degrees (Mark::turn).
constexpr int MaxFire = 64;
bool scorch(const PrintRow& row, float x, float y, float a, float b, float angle, float strength, int r, Mark& out);
std::array<float, 4> scorchCell(int r);
// FireWall's scorch (_ground_marks 0x2010): half-extents a = |v130| + h and
// b = h (h = size / 2 + 0.3), turned along v130 (atan2(v.y, v.x)).
struct ScorchShape {
	float a = 0, b = 0, angle = 0;
};
ScorchShape wallScorch(Vec3 v130, float size);
// The feet's blood after a step: bloody / steps left (_plant_step); a pool
// found sets them (left = rand(4) + 4), else they dry one step at a time.
struct Feet {
	int bloody = -1, left = 0;
};
void afterStep(Feet& feet, int found, uint32_t draw);
}  // namespace marks

// The original water vertex waves (ei/water_waves.gd EIWaterWaves: the
// native 6c57a0 phase grid, 6c7d30 wind, 6cb1a0 tick phase, 6c3e40 sine
// table). With wind force w the amplitude is 0.3 w x the material's wave,
// the phase steps -(pi / 21) w a 55 ms tick, a 33 x 33 grid of 40 random
// bumps (CRT rand, seed 1) offsets each 1 m cell; the vertex rises by
// s A / 4 and sways 3 A in x and y, and for s >= 0 its specular byte colour
// is s w wave 50 rgb. The default wind is vertical: no travelling phase.
namespace waves {
constexpr float Tick = 0.055f;
constexpr float Tau = 6.2831854820251465f;
struct State {
	int ticks = 1;
	double acc = 0;
	float phase = Tau;
	float force = 0, amplitude = 0, delta = 0;
	float gradX = 0, gradY = 0;  // EI
	explicit State(float strength = 0.4f) { setWind({0, 0, 1}, strength); }
	void setWind(const Vec3& direction, float strength);
	void advance(double dt);
	double timeTicks() const { return double(ticks - 1) + acc / Tick; }
};
// The 33 x 33 phase grid (row major; cells 0..31 are used).
std::vector<float> phaseGrid(uint32_t seed = 1);
// The 512-entry sine table at the nearest-even index of angle x 256 / pi.
float sine(float angle);
// One vertex in EI space: `cell` the (x, y) of floor(base + 0.5) mod 32, kind
// the material type (4 moves only negative-depth records, diagonally).
Vec3 vertex(const State& s, const Vec3& base, int cellX, int cellY, int kind, float wave, float phase, bool negativeDepth = false);
// The wave's phase sine at a vertex (its height term, and the specular's sign).
float vertexSine(const State& s, const Vec3& base, float wave, float phase);
// The specular byte colour channel (0..255) for a sine >= 0 and a 0..1 colour.
int specular(float sine, float force, float wave, float colour);
}  // namespace waves

// The original zone weather (game/weather.gd Weather) and its precipitation
// drops (game/fx/rain_snow.gd FxRainSnow, the vertex shader on the CPU). Times
// are world ticks (55 ms); positions EI space. Sound is left to the caller.
namespace weather {
// rain_snow.gd RAIN_TAB / SNOW_TAB: the per-cell hash tables.
extern const std::array<int32_t, 32> RainTab, SnowTab;
// Weather._init: "none" 0, "snow" 2, "tornado" 3, anything else 1 (rain); case-insensitive.
int zoneType(const std::string& weather);
// Host side (host_tick): state 0 / 1 rain / 2 snow and the last strike tick.
struct Host {
	int state = 0;
	int lastStrike = -1000;
};
// changed: the state changed and goes to the clients with `fade` (20 rain, 40 snow);
// strike: strike a lightning now (draw it with strike()).
struct HostStep {
	bool changed = false;
	float fade = 0;
	bool strike = false;
};
// host_tick: runs when (tick & 0x3f) == 3 in a "game" zone; `countdown` is the
// static shared across zones (starts 0). rand: Godot randi() (uint32).
HostStep hostTick(Host& host, int& countdown, int type, int tick, bool gameZone, const std::function<uint32_t()>& rand);
// Godot randf() from a randi() draw: float(r) x 2^-32 in float.
float randf(uint32_t r);
// _strike / _strike_at: x, y the bottom (ground - 5), tx, ty, tz the top
// 40 m up within +-2 m; thunderOnly one time in four ("nature\thunder\<sound>.wav"),
// otherwise light + "nature\lightning\<sound>.wav" + two bolts.
struct Strike {
	bool thunderOnly = false;
	float x = 0, y = 0, z = 0, tx = 0, ty = 0, tz = 0;
	int sound = 1;
};
Strike strike(const std::function<uint32_t()>& rand, const std::function<float(float, float)>& groundAt);
// The strike's sound (CreateFX at the top, 3D, full within 60 m, silent at 150 m).
std::string strikeSound(const Strike& s);
constexpr float StrikeSoundMin = 60.0f, StrikeSoundMax = 150.0f;
// Client side (on_event / tick): shown, target, start tick, fade ticks.
struct Shown {
	int shown = 0, target = 0;
	float start = 0, fade = 0;
};
void onEvent(Shown& s, int w, float fade, float now);
void tick(Shown& s, float now);
// RainSnow's rain loop (GitHub #227; game.exe 0x4e3fc0 set, 0x4e40b0 tick): nature\rain\circle.wav, 2D, looped.
// Setting rain starts it; any other non-zero setting stops it at once; setting none leaves it fading out. It
// follows the change's fade, (1 - cos(f pi)) / 2 in or (1 + cos(f pi)) / 2 out, is full once rain stands and
// stops once nothing is shown.
constexpr const char* RainLoopSound = "nature\\rain\\circle.wav";
struct RainLoop {
	bool on = false;
};
// With every onEvent(Shown): true when the loop (re)starts.
bool onRainEvent(RainLoop& l, int w);
// After tick(Shown): the loop's volume 0..1; clears `on` when it stops.
float rainVolume(RainLoop& l, const Shown& s, float now);
// FxRainSnow._process: 0..64 drops per 64 (0 when nothing is shown), faded by (1 - cos(f pi)) / 2.
int density(const Shown& s, float now);
// weather_wind.gd precipitation: mode 1 rain / 2 snow, 0 unless shown; the
// target's (1 - cos(f pi)) / 2 fade in, 1 minus it while fading out (also
// to the other precipitation); 1 / 0 by the target without a fade. The wind's
// and the clouds' storm term.
float precipitation(const Shown& s, float now, int mode);
// The 81 cell offsets in the grid's order: 40, -40, 39, -39 ... 1, -1, 0
// (rows by the y offset, each row by the x offset).
std::array<int, 81> gridOffsets();
// One drop of cell (ox, oy), mode 1 rain / 2 snow: the centre before the
// triangle expansion (rain: after the height wrap and the vertical jitter;
// snow: after the sway). `on` is the density test (and snow's height range);
// the frustum and the 4 m near tests are the renderer's. frame = column u & 3.
struct Drop {
	bool on = false;
	float x = 0, y = 0, z = 0;
	int frame = 0;
};
Drop drop(int mode, int ox, int oy, const Vec3& camEI, const Vec3& windEI, float tNow, int density);
// A rain drop's triangle: the two 6.6 cm base corners (order by the signed
// cell offset, 4e4240) and the tip 1 m up against the wind.
std::array<Vec3, 3> rainCorners(const Drop& d, int ox, int oy, const Vec3& windEI);
// curve_coefficients: the five snow sway curves (CRT rand stream), row r =
// the shader's curve(r, ...), segment i: c0..c3 at [i x 4 .. i x 4 + 3]; segment 127 is zero.
using Curve = std::array<float, 512>;
std::array<Curve, 5> snowCurves(int seed = 1);
// The shader's curve(): segment int(a) (0..123, else 0), ((c3 f + c2) f + c1) f + c0.
float curve(const Curve& row, float a);
// game/tornado.gd Tornadoes (CEffectTornado, class 0x65), host side, one call a
// world tick: in a "#weather tornado" game zone every 64th tick ((tick & 0x3f) == 3)
// a random point (0..512 m) on ground type 1 or 3 without water may start one with
// a step of -70..70 m per axis (longer than 30 m) whose line has no height step of
// 1 m or more, at 0.096..0.144 m a tick for round(distance / speed) ticks. Each moves
// by its step a tick; while life > 20 and life % 8 == 0 it hits (5 m) where it is.
namespace tornado {
constexpr int RunMask = 0x3f, RunAt = 3;
constexpr float HitRadius = 5.0f, HitToHit = 100.0f, HitDamage = 5.0f;
constexpr int HitPart = 1;            // torso
constexpr int HitType = 6;            // damage type factor 1, the rest 0
constexpr int StopEmitting = 0x6f;    // ParticleFx.tornado: emission stops at life < 111
struct One {
	int id = 0;
	Vec2 p, v;  // EI metres, metres a tick
	int life = 0, age = 0;
};
struct State {
	bool on = false;
	int tick = 0, nextId = 1;
	std::vector<One> list;  // in creation order
};
struct Probe {
	std::function<int(Vec2)> ground;            // the AI map cell's ground type (-1 off the map)
	std::function<bool(Vec2)> wet;              // water in the cell
	std::function<double(Vec2, Vec2)> maxStep;  // Grid::maxStep
};
struct Step {
	std::vector<int> added;    // ids started this tick
	std::vector<Vec2> hits;    // where a hit lands this tick
	std::vector<int> removed;  // ids whose life ran out
};
// Tornadoes._add (a restored or started one): its id.
int add(State& s, Vec2 p, Vec2 v, int life, int age = 0);
Step tick(State& s, bool gameZone, const Probe& probe, const std::function<uint32_t()>& rand);
// A co-op guest's copy (session.gd's tornado replay): the host's rows, seven numbers a tornado
// (id x y vx vy life age), give the set and where each is now; between rows it moves on by its step.
constexpr int ReplicaRow = 7, MaxReplica = 16;
bool validReplica(const std::vector<float>& rows);
struct ReplicaStep {
	std::vector<int> added, removed;  // ids to show and to hide
};
// The rows' set in their order: a known id takes the host's place, a new one is added, a missing one goes.
ReplicaStep applyReplica(State& s, const std::vector<float>& rows);
// One 55 ms tick of a replica: each moves its step and ages; only the host's rows end one.
void advanceReplica(State& s);
}  // namespace tornado
}  // namespace weather

}  // namespace ei
