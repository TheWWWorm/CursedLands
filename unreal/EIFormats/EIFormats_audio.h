#pragma once
// Sound data of the installation (ei/ei_audio.gd EIAudio) and the unit
// acknowledgement voices (ei/acks.gd EIAcks, database.res "acks.db").
#include "EIFormats.h"

#include <cmath>
#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace ei {
namespace audio {
// Decoded 16-bit PCM, interleaved when stereo.
struct Pcm {
	int channels = 1;
	int rate = 22050;
	std::vector<int16_t> samples;
	bool valid() const { return !samples.empty(); }
	float seconds() const { return rate > 0 && channels > 0 ? float(samples.size()) / float(channels * rate) : 0.0f; }
};

// EIAudio.decode_wav: a RIFF WAVE of sfx.res, PCM 8 / 16 bit (format 1) or
// Microsoft IMA ADPCM (format 17); anything else is empty.
Pcm decodeWav(const Bytes& d);
// EIAudio._ima_decode: blocks of `align` bytes, each with a 4-byte header per
// channel (predictor, step index) then the nibbles (stereo: 4 bytes per
// channel in turn).
std::vector<int16_t> imaDecode(const uint8_t* src, size_t size, int align, int channels);
// EIAudio.sfx_dir: the sfx.res WAVs directly under a folder ("steps\grass"),
// counted (the step files are <folder>\1.wav .. <count>.wav).
int dirCount(const ResArchive& sfx, const std::string& dir);
// A sample's playback as the port's sound generator renders it (EIPcmWave): `count` floats from `cursor`, a loop
// wrapping to the start, a one-shot padding with silence once past its end; finished once a one-shot has played all of
// it. A sample that never finishes kept its mixer voice for good (records/android-rp5).
inline int renderPcm(const int16_t* s,size_t n,bool loop,int64_t& cursor,float* out,int count) {
 for(int i=0;i<count;++i){
  if(cursor>=int64_t(n) && loop && n>0)cursor=0;
  out[i]=cursor<int64_t(n)?float(s[cursor++])*(1.0f/32768.0f):0.0f;
 }
 return count;
}
inline bool pcmFinished(size_t n,bool loop,int64_t cursor) {return (!loop || n==0) && cursor>=int64_t(n);}
}  // namespace audio

// unit_sounds.gd UnitSounds: voices and footsteps from the animation clips.
// Each .adb record names a sound frame and up to four sound numbers; its
// action bits choose the folder. Every unit sound is 3D, full volume within
// MIN_D and silent beyond MAX_D (2D distance, linear between).
namespace unitsound {
enum Act : int { SPECIAL = 1, ATTACK = 2, WALK = 4, RUN = 5, IDLE = 6, DEATH = 7, HIT = 8 };
constexpr float MIN_D = 8.0f, MAX_D = 40.0f;
// The records that make sound (_clips).
bool sounding(int act);
// Walk / run: a step sounds at the first step record (frame + 1; a 1 ends
// the list) with prev < frame <= cur.
bool stepSounds(const std::array<int32_t, 4>& steps, float prev, float cur);
// AUD-a9542e1: a crossed step is heard unless the unit is under Silence (game.exe 0x534b60 asks 0x50f630(0x10) for
// the effect before it picks the sample; unit_sounds.gd _frame skips it). The clip runs on, so the end of the
// effect brings back the next step and none of the skipped ones.
bool stepHeard(const std::array<int32_t, 4>& steps, float prev, float cur, bool silenced);
// _voice: the sound frame f (0 none) sounds when prev <= f < cur.
bool voiceFrame(int32_t frame, float prev, float cur);
// CL-150: a unit's idle or attack voice waits while its last one of that kind still sounds (game seconds). The
// Horror's 25-frame idle loop (1.4 s) sounds a 2.1 s laugh on its frame 1 at 100%: the original laughs, pauses and
// laughs again (owner, Q-20), as its 15 shared channels never give a priority-0 idle voice a busy one (0x6b7cd0),
// where the port started one over the other every loop.
inline bool voiceWaits(double now, double until) { return now < until; }
// The sound numbers before the first 0.
int soundCount(const std::array<int32_t, 4>& sounds);
// _voice's file for sound number n: idle / attack / death / hit under the
// voice folder; the skill sounds of a special clip by its modifier
// ((code >> 22) & 0xff); a character's bow or crossbow shot "weapons\<n>".
// Empty when the clip has none. The idle / attack chances are rolled apart.
std::string voicePath(int act, uint32_t code, const std::string& dir, int n, bool bowCharacter);
// _step_path: race steps_path[ground] with <random 1..count>.wav; a unit
// off the terrain (a bridge) steps on stone (2); a crawling one sounds
// "steps\human\crawl\1..6" except in water (6) and swamp (14). `count`
// gives a folder's WAV count; `r` is a non-negative random number.
// unit_sounds.gd _step_path: a unit steps on stone where the ground (world.ground_at, an authored floor) stands
// more than 1 cm off the terrain (AUD-0d7f95e: the figure's height against 15 cm, so a low floor kept the land's sound).
inline bool stepsOffTerrain(float ground, float terrain) { return std::fabs(ground - terrain) > 0.01f; }
std::string stepPath(const std::vector<std::string>& paths, int ground, bool offTerrain, bool crawling,
	const std::function<int(const std::string&)>& count, int r);
// SoundMixer.volume_pan: the 3D volume 0..100 at a 2D distance.
int volume(float dist, float minD = MIN_D, float maxD = MAX_D);
}  // namespace unitsound

// ambient_sound.gd AmbientSound: the ground ambience. The 3 x 3 terrain
// sectors (32 m) around the listener each vote for the ground type that
// dominates them (tile counts x the type's weight); the three loudest types
// play their "circle" loop (2D, panned toward their sectors) and, by chance
// each world tick, a random one-shot near one of their sectors.
namespace ambient {
struct Type {
	const char* name;  // folder under ambient\\<set>; empty: none
	float weight;
	int panLimit;      // the pan's bound (0..100)
	int chance;        // % per world tick of a one-shot
};
extern const Type TYPES[16];
constexpr float SECTOR = 32.0f;
constexpr float RANGE2 = 2304.0f;  // (48 m)^2: a sector's volume falls to 0 there
constexpr float ONESHOT_MIN = 32.0f, ONESHOT_MAX = 48.0f, ONESHOT_SPREAD = 16.0f;
// The set: "Dungeon" in a cave, else the allod's ("Ingos", "Suslanger"), else "Gipat".
std::string setName(const std::string& allod, bool dungeon);
// The time-of-day folder: day 6..18, morning (2, 6), evening (18, 22), else night.
std::string daytime(float hour);
// A sector's ground-type tile counts (16) from the 1 m ground grid and its
// liquid layer (each tile is 2 x 2 cells, a liquid tile adds its own vote
// over the land beneath); empty off the map.
std::vector<float> sectorCounts(const Terrain& t, int sx, int sy);
struct Cell {
	int type = -1;    // the sector's winning type, -1 off the map
	float vol = 0;    // 0..100 by its centre's 2D distance
	Vec3 rel;         // its centre relative to the listener (EI)
};
struct Voice {
	int type = 0;
	int vol = 0;      // 0..100
	Vec3 dir;         // the summed direction (EI xy) for the pan
};
// One AmbientSound.tick vote: the nine cells and the top three types
// (volume = sqrt of the summed squared cell volumes, at most 100).
// `counts(sx, sy)` gives a sector's counts; `groundAt(x, y)` the EI z.
struct Vote {
	std::vector<Cell> cells;
	std::vector<Voice> top;
};
Vote vote(float lx, float ly, float lz, const std::function<std::vector<float>(int, int)>& counts,
	const std::function<float(float, float)>& groundAt);
// SoundMixer.screen_pan: the original's pan (-100..100, right of the view
// negative) of a direction against the view and right axes (EI xy, unit).
float screenPan(float dx, float dy, float viewX, float viewY, float rightX, float rightY);
// SoundMixer._cam_fade: the loops fade with the listener's height 30..70 m.
float camFade(float listenerZ);
// The loop's path: ambient\\<set>\\<type>\\circle.wav.
std::string loopPath(const std::string& set, int type);
// A one-shot: ambient\\<set>\\<type>\\<daytime>\\<n>.wav.
std::string oneShotPath(const std::string& set, int type, const std::string& time, int n);
// SoundMixer._random_tick: whether a random source plays now, `elapsedMs`
// after its last sound, the listener `dist` m away (inner / outer radii);
// `roll` a non-negative random number. Outside the inner radius both
// intervals grow by (outer - inner) / (outer - dist); beyond outer never.
bool randomSourceDue(float dist, float inner, float outer, float minMs, float maxMs, float elapsedMs, int roll);
}  // namespace ambient

namespace acks {
// Event codes (EIAcks) the port sends.
enum Code : int {
	SELECTED = 0, MOVE = 1, ATTACK = 2, CAST = 3, LOOT = 4, USE_OBJECT = 5, STEAL = 6, FOLLOW = 7,
	CHANGE_POSITION = 9, BIG_ATTACK = 0xa, NO_WAY_TO_ATTACK = 0xb, TOO_HIGH = 0xc, CANT_CHANGE_POSITION = 0xd,
	NO_PATH = 0xe, CANT_CAST = 0xf, CANT_TELEPORT = 0x10, SCIENCE_FAILED = 0x11, NO_TARGET = 0x12, SPELL_TOO_COMPLEX = 0x13, OVERLOAD = 0x14, INJURED = 0x15,
	DECIDE_TO_ATTACK = 0x1c, OUT_OF_STAMINA = 0x1d, STEAL_EMPTY = 0x22,
	ARM_CRIPPLED = 0x1e, LEG_CRIPPLED = 0x1f, ATTACKED_IN_DEFENCE = 0x20, WAIT_FOLLOW = 0x21,
	ARMOR_BROKEN = 0x23, WEAPON_BROKEN = 0x24, SHOP_YES = 0x27, SHOP_NO = 0x28, BORED = 0x29,
	ARMOR_CRITICAL = 0x25, WEAPON_CRITICAL = 0x26, SCENARIO = 0x2a, SCENARIO_BLOCK = 0x2b,
	// Section 2: the NPC reactions (ai.gd _react, chatter).
	NPC_AGGRESSION = 0x2e, NPC_SUSPICION = 0x2f, NPC_KILL = 0x30, NPC_REST = 0x31, NPC_IN_AGGRESSION = 0x32,
};
// AUD-e71294b: game_sound.gd _ack_play: the attack order's and the decision to attack's lines share the unit's
// attack voice channel with its animation's attack sound (the original's one attack handle, 534b60): skipped while
// that sound plays, and an attack sound waits while the line does.
inline bool usesAttackChannel(int code) { return code == ATTACK || code == DECIDE_TO_ATTACK; }
// ai.gd chatter: once per 55 ms AI tick a calm NPC says its rest line (0x31)
// and a fighting one its aggression line (0x32) when rand % 1001 == 1.
inline bool chatterRoll(int random) { return random % 1001 == 1; }
// PAR-dcfa2e9, game.exe 0x5aea80 (the AI voice step, every unit tick) and 0x5aea60 (raise): one NPC speaks for its
// nearby allies. The level is a priority, low to high: 1 rest (0x31), 2 in-aggression (0x32), 3 / 4 back from
// Suspicion / Aggression (silent), 5 Suspicion (0x2f), 6 Aggression (0x2e), 7 / 8 the alarm (silent), 9 kill (0x30).
// A said remark stays active 20 steps; each of them raises the level of every allied unit in the speaker's nearby
// list to it, and a unit speaks only when its pending remark is above its level. Server-side only.
struct Remarks { int level = 0, pending = 0, active = 0, timer = 0; };
inline int remarkLevel(int ack) {
	switch (ack) {
	case NPC_REST: return 1;
	case NPC_IN_AGGRESSION: return 2;
	case NPC_SUSPICION: return 5;
	case NPC_AGGRESSION: return 6;
	case NPC_KILL: return 9;
	default: return 0;
	}
}
inline int remarkAck(int level) {
	switch (level) {
	case 1: return NPC_REST;
	case 2: return NPC_IN_AGGRESSION;
	case 5: return NPC_SUSPICION;
	case 6: return NPC_AGGRESSION;
	case 9: return NPC_KILL;
	default: return 0;  // the silent levels
	}
}
inline void raiseRemark(Remarks& r, int level) { if (level > r.pending) r.pending = level; }
// The step: the remark it says (its ack code, 0 for none or a silent level). After it, while r.active is set, the
// caller raises each nearby ally's level to max(theirs, r.active).
inline int stepRemarks(Remarks& r) {
	int said = 0;
	if (r.pending != 0) {
		if (r.level < r.pending) {
			r.active = r.pending;
			r.timer = 20;
			said = remarkAck(r.pending);
		}
		r.pending = 0;
	}
	r.level = 0;
	if (r.active != 0 && --r.timer < 1) r.active = 0;
	return said;
}
// ACC-9bf084d: which line a roll may say. In game.exe the roll lives only in the Execute of the Guard, Patrol and
// Sentry motivations (0x5d0be0, 0x5d1700, 0x5d1b70: the rest line) and of Aggression (0x5d2580: the aggression
// line). Follow (0x5d1e10), Suspicion, Fear, Player, Tamed and a unit with no motivation never chatter. By the
// port's calm logic model: 1 and 5 guard, 2 patrol, 3 sentry; 0 and 4 none, 6 follow. 0: no line.
inline int chatterAck(int logicModel, bool fighting) {
	if (fighting) return NPC_IN_AGGRESSION;
	return logicModel == 1 || logicModel == 2 || logicModel == 3 || logicModel == 5 ? NPC_REST : 0;
}
// unit.gd set_gait / change_posture: a gait key says "change position" (9)
// when the posture fits the unit's own cell (hereOk, _posture_open(st, false);
// also when it is unchanged), unless it asks to run and the run is refused
// (play::runRefusal); a change that only a neighbour cell admits (postureOk
// without hereOk) is silent (AUD-8440791); a posture that does not fit says
// "can't change position" (0xd).
int gaitAck(bool hereOk, bool postureOk, int gait, int runRefusal);
// unit.gd _walk_action: a party unit walking with a refused run says
// "overloaded" (0x14, refusal 2) or "injured" (0x15, refusal 1); -1 for 0.
int runRefusalAck(int runRefusal);
// Game.submit: an attack order makes each selected unit whose target is more
// than 5 levels above it say "BigAttack" (0xa). Game.unit_level: a hero's
// campaign level (1), else the prototype's base_level.
// CBattleScreen::AttackUnit 0x637150: the target more than 5 levels above, by the 32-bit difference (ei::play::levelGap).
inline bool bigAttack(int targetLevel, int ownLevel) { return int(uint32_t(targetLevel) - uint32_t(ownLevel)) > 5; }

struct Line {
	std::string wav;   // sfx.res path ("zak\\...wav")
	int chance = 100;  // percent
	std::string text;  // the subtitle, UTF-8
	std::string id;
	uint32_t mask = 0;
};

// section -> lower-case unit name -> field -> lines.
struct Table {
	std::map<int, std::map<std::string, std::map<int, std::vector<Line>>>> sets;
	bool empty() const { return sets.empty(); }
};

// EIAcks.CODE_FIELD: the (section, field) of a code; {0, 0} without lines.
std::pair<int, int> codeField(int code);
// EIAcks._load: the EIDatabase tree of acks.db (the first record of a name wins).
Table parse(const Bytes& db, int codePage = 1251);
// EIAcks.lines: the lines of the first of `names` that has the code's field.
const std::vector<Line>* lines(const Table& t, const std::vector<std::string>& names, int code);
// EIAcks.pick: among the lines whose chance is at least `roll` (rand % 100),
// the `choice`-th (mod their count); nullptr when none qualifies.
const Line* pick(const std::vector<Line>& ls, int roll, int choice);
// GameSound.ack: a named unit crawling or kneeling answers quietly, its
// positive answers (0..5, 7..0xa) with the 0x27 lines, its refusals
// (0xb..0x13, 0x1d) with the 0x28 lines.
int quietCode(int code, bool named, bool standing);
// The line a unit's ack says (UEIAudioSubsystem::Say and a guest's GuestSayAck alike, CL-373): the quiet code for
// a named unit (ei::play::namedUnit: a player unit, or a scripted id in the named range) and its stance.
inline int ackSaid(int code, long long scriptId, bool playerUnit, bool standing) {
	return quietCode(code, ei::play::namedUnit(scriptId, playerUnit), standing);
}

// EIAcks.pick_masked (Bored, 0x29): among the lines whose mask holds every
// bit of the context (mask & ctx == ctx) and whose chance is at least `roll`,
// the `choice`-th; nullptr when none.
const Line* pickMasked(const std::vector<Line>& ls, uint32_t ctx, int roll, int choice);
// EIAcks.scenario_line (script "say <id> <unit>"): the record's Scenario line
// (section 1, field 41) whose id is exactly `id` (case-sensitive).
const Line* scenarioLine(const Table& t, const std::vector<std::string>& names, const std::string& id);
// GameSound.ack's item sounds: a broken armour / weapon (0x23 / 0x24) sounds
// "weapons\\crash.wav", a critical one (0x25 / 0x26, no voice lines)
// "weapons\\timecrash.wav", at the unit (3D, 8 / 20 m); empty otherwise.
std::string itemSound(int code);
constexpr float ITEM_SOUND_MIN = 8.0f, ITEM_SOUND_MAX = 20.0f;
// The queue's urgent codes: queued behind a line still pending, the others
// dropped (GameSound.ACK_URGENT; 0x2a scenario lines, not 0x2b).
bool urgent(int code);
// GameSound.ACK_REPLACES: a new code stops and removes the unit's lines of
// these codes, playing or pending ("can't change position" the "change
// position" line, "no path" the move, the failed Use/Steal its order).
bool replaces(int code, int older);
// GameSound.bored_context (game.exe 0x56d9f0): the gait (crawl 8, kneel 4, walk 2, run 1), the
// allod (gipat 0x10, ingos 0x20, suslanger 0x40), the hour (6 <= h < 22
// 0x80, else 0x100), outdoors 0x200 / dungeon 0x400, and the shown weather:
// rain 0x800, snow 0x1000, else 0x2000. GitHub #233: the weather is the world's RainSnow (world 0x7af5a8 + 0x6f4)
// shown state (+0xb4, read at world + 0x7a8); the remake took it as never written and always gave 0x2000.
uint32_t boredContext(int gait, const std::string& allod, float hour, bool dungeon, int weather = 0);
// GameSound._bored_tick for one hero, every world tick: the counter resets on
// a gait or weapon-in-hand change; past 500, one tick in 1001 (roll % 1001
// == 0) says the Bored line when the player's combat flag is 0 (counter
// 400) or else sets 0; acting (not idle) sets 0. True when the line is said.
struct Bored {
	int counter = 0;
	int gait = -1;
	std::string held;
};
bool boredStep(Bored& b, int gait, const std::string& held, bool idle, int roll, int combatFlag);
// The ack dispatcher (game.exe 0x6d83f0) says a Bored line (0x29) only while the unit's current clip is a
// run, walk or idle: (code & 0x3c0000) is 0x100000, 0x140000 or 0x180000. GitHub #249: a hero in a village
// stands in its special idle (AC_SPECIAL), so the bases have no Bored lines.
bool boredClipAllowed(uint32_t clipCode);
}  // namespace acks

// GameSound.impact_path: a weapon blow's impact sound,
// "weapons\\<kind>\\<material>\\1.wav", empty for a silent weapon type.
namespace impact {
// The kind of the attacker's weapon type: slash, pierce, crash, hands1/4/6/7.
std::string kind(int weaponType);
// The weapon type: a character's held weapon, else its prototype's
// weapon_type_id (default 8); other units their real_weapon_type_id byte.
int attackerType(bool character, int heldType, int protoType, int realType);
// The struck material: the race's skin, or for a character the material type
// of the first armour worn in the struck part's slots (HIT_SLOTS, checked in
// the order 2, 0, 1); Crystal / Bone / Stone sound "stone", Metal "Metal",
// anything else "leather". `worn`: armour type_id -> its material's type.
std::string material(const std::string& skin, bool character, const std::map<int, std::string>& worn, int part);
// The worn map of a character's armour ids ("<base>.<material>[@wear]").
std::map<int, std::string> wornMaterials(const Database& db, const std::vector<std::string>& armors);
std::string path(int weaponType, const std::string& material);
}  // namespace impact
}  // namespace ei
