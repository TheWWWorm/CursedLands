#pragma once

// Spells (game/spells.gd Spells): a spell is "<code>{mod;mod;...}", a
// spells.sdb prototype plus runes that scale its numbers; the knowledge a
// hero needs to learn one (Skills.knowledge, Spells.usable_by).

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "EIFormats.h"

namespace ei {
namespace spells {

// Spells.TARGET_POINT: a prototype's target 116 aims at a point.
constexpr int TargetPoint = 116;

// Spells.parse: the prototype's numbers (its defaults when a column or the
// prototype is missing) changed by each known rune: a rune whose code starts
// with a / e / r / m / d / t adds its value times the prototype's area /
// effect / range / mana / duration (whole) / targets (whole); f and i runes
// set filter and flag bits; every rune adds its own mana, complexity and
// price. The radius is sqrt(area / pi); the mana never drops below the
// prototype's.
struct Spell {
	std::string id, code, subtype, name;
	const DbRow* proto = nullptr;
	double mana = 10, range = 10, area = 0, effect = 5, duration = 10, complex = 0, price = 0, radius = 0;
	// The prototype's speed (spells.sdb field 7, no rune changes it): the fireball flies at it, 5 when not above 0
	// (rebuild script/script_spell_host.cpp:1487-1493; ACC-44540a3). The fireball's is 10 against its range 15.
	double speed = 5;
	int targets = 1;
	bool point = false;
	uint32_t flags = 0, filter = 0;
	std::vector<std::string> mods;  // the rune codes as written
};
Spell parse(const Database& db, const std::string& spell);
// Spells.mod_row: the spell_modifiers row of a rune code (any case).
const DbRow* modRow(const Database& db, const std::string& code);
// Items.canonical_rune: native loot names a rune "rune.<code>" (items.idb subtype 4, Rune; the Gipat wife carries
// "rune.e1"), and the suffix is a rune code, not a material. A recognized code becomes the rune piece "rune:<code>";
// anything else is returned unchanged rather than guessed (AUD-e8c6166).
std::string canonicalRune(const Database& db, const std::string& id);
// Spells.mods_of: the rune codes between the braces, lower case and trimmed.
std::vector<std::string> modsOf(const std::string& spell);
// Spells.mod_title: the "modifier <code>" text's first line, else the rune
// row's name, else the code.
std::string modTitle(const GameData& data, const std::string& code);
// Spells.mod_short_title: that text's last line when it has three or more,
// else the code in upper case.
std::string modShortTitle(const GameData& data, const std::string& code);
// Spells.title: the "spell <code>" text's first line, else the prototype's
// name; with runes " (<rune title>[ xN], ...)" in the order first written.
std::string title(const GameData& data, const std::string& spell);
// CampView._effect_row's "Constant": the prototype's mods list (spells.sdb
// "mods") takes no effect runes, its fourth entry 0.
bool constantEffect(const Spell& p);
// Skills.SCHOOL: a spell subtype's skill (fire / lightning / acid elemental,
// illusion / divination sense, enchantments / healing / domination astral);
// another subtype is its own.
std::string school(const std::string& subtype);
// 0x527eb0's perk subtype: divination reads the illusion perk, healing and domination the enchantments perk.
std::string perkSubtype(const std::string& subtype);
// 0x527eb0: the school's skill level, the best perk of perkSubtype(subtype) and Int - 25 (Int with its perk bonus).
double knowledge(const Database& db, const play::Training& t, float intel, const std::string& subtype, const std::array<float, 3>& bonuses = {});
// The school skill a spell check compares: the original's callers (0x54b950, 0x554d00, 0x554f50, 0x6188a0,
// 0x6100a0) take (int)ROUND((float)knowledge), fistp's round half to even (ACC-8375b38).
int schoolSkill(double knowledge);
// Spells.usable_by: a known prototype, knowledge of its subtype at least its
// complexity and the maximum stamina at least its mana.
bool usableBy(const Database& db, const play::Training& t, float intel, float maxStamina, const std::string& spell, const std::array<float, 3>& bonuses = {});
// A cast that draws notice: every prototype but school 1 (type_id 1, the senses). game.exe tests the prototype's
// +0x10 for both: 54ee10 skips the cast's noise and 0x5536b0 the caster's visibility x1.5 while casting
// (GitHub #319). No prototype: noticed.
bool castNoticed(const Spell& p);
// Spells.unmet: what the spell still needs, "<school>: <have> of <need> needed."
// and the same for stamina (an empty skill); none when the hero can take it.
struct Unmet {
	std::string skill;  // the school's skill code; empty for stamina
	int have = 0, need = 0;
};
std::vector<Unmet> unmet(const Database& db, const play::Training& t, float intel, float maxStamina, const std::string& spell, const std::array<float, 3>& bonuses = {});

// --- The spell constructor (camp mode 3).
constexpr int MaxMods = 8;
// SpellSlots.rune_icons / Items.look("rune:<code>"): the spell_modifiers index
// of each rune installed in the spell (the first MaxMods, duplicates and
// order kept), -1 for an unknown code.
std::vector<int> runeIndices(const Database& db, const std::string& spell);
// Spells.with_mod: the spell's code with its runes and `code` after them.
std::string withMod(const Database& db, const std::string& spell, const std::string& code);
// Spells.constr_rune_fits: fewer than 8 runes so far; a rune of type 0..4
// (range, targets, area, effect, duration) only where the keystone's
// prototype allows that type (its "mods" flags), other runes always.
bool constrRuneFits(const Database& db, const std::string& key, int runes, const std::string& code);
// Spells.constr_sums: the keystone's whole complexity and stamina plus each
// rune's ("rune:<code>" or a bare code).
struct Sums {
	double complex = 0, mana = 0;
};
Sums constrSums(const Database& db, const std::string& key, const std::vector<std::string>& runes);
// The constructor's party limits (0x60ffe0 over the roster): the best round(knowledge) of the spell's school and the
// best stamina in mana units, each hero's trunc(maximum stamina / (25 / Int)) (523cd0's factor, the one the cast cost
// uses), from 0 (PAR-ca6c316: the whole maximum stamina was compared, ignoring Int).
struct Limits {
	int know = 0, stamina = 0;
};
struct PartyHero {
	double know = 0;
	float maxStamina = 0, intel = 0;
};
Limits partyLimits(const std::vector<PartyHero>& heroes);
// Who of a player's party counts toward its constructor limits, on every seat (CL-350): its heroes and
// companions, not a pet and not a unit its script steers (the port's IsPartyHero; Godot's party_units also
// counts a steered one: owner question Q-58).
inline bool constrMember(bool pet, bool scriptControlled) { return !pet && !scriptControlled; }
// The constructor's check (0x612250): the party knows at least the built spell's complexity and its stamina limit is
// at least the built spell's whole mana (the 'm' runes' scaling included, 68bf20).
bool constrBuildable(const Database& db, const Limits& party, const std::string& spell);

// --- Casting (unit.gd _do_cast / _cast_plan, Spells.apply / _spell_damage).
// GameUnit._spell_cost: a party unit pays the spell's mana x 25 / Int (no
// Int: it never can); other units cast for nothing.
float castCost(double mana, float intel, bool party);
// GameUnit._cast_plan: C = round(the prototype's actions x 15 / the caster's
// actions); the cast clip's L = trunc(frames / k) and H = trunc(hit frame / k),
// k the race's cast animation speed (0 counts as 1). Without a hit frame the
// effect comes at half the clip (max(1, round(clipSeconds x 0.5 / 0.055))
// ticks). L < C: the effect at H + C - L, the clip held C - L ticks on its hit
// frame; else at H (at least 1 tick).
struct CastPlan {
	int fire = 1, hold = 0;
};
CastPlan castPlan(double protoActions, float casterActions, int frames, int hitFrame, float animSpeed, float clipSeconds);
// Spells.DAMAGE_SCHOOLS / DAMAGE_TYPE_INDEX: a damage spell's type slot by its
// code (3 fire, 4 acid, 5 lightning; rick_magic fire and curse_magic lightning
// whatever their school), -1 for any other spell.
int damageType(const std::string& code);
// Spells._damage_spell: how a damage spell reaches its target.
enum class Delivery { Effect, Instant, Missile, Area, Lasting };
Delivery delivery(const std::string& code);
// Spells.offensive: the prototype's row in OFFENSIVE (0-8, 17, 19, 25, 30, 32,
// 34, 36, 38) or rick_magic / curse_magic (the remake's fix).
bool offensive(const Database& db, const std::string& spell);
// Spells._spell_damage before the worn layers: power = effect, and the armour
// factor af = 1, both x 4 / duration when the duration is over 1; damage =
// max(minimum x power, power - (armour + protection) x af x absorption).
struct SpellHit {
	float power = 0, af = 1, damage = 0;
};
SpellHit spellHit(double effect, double duration, float armour, float protection, float absorption, float minimumFraction = 0);
// SpellEffect::SplitHit's callers (rebuild assets/spells/Fireball.lua, Strike.lua, LastingArea.lua, Campfire.lua):
// only the fireball, the light strike, the acid column, the fire and light walls, the poison cloud and the
// campfire share their damage by the duration (4 / duration, `split = cast.duration`). Lightning, the missiles
// and the other damage spells strike whole whatever their duration (ACC-a658b46).
bool splitsByDuration(const std::string& code);
// The duration spellHit splits by: the spell's for those that split, else 1 (no split).
inline double splitDuration(const std::string& code, double duration) { return splitsByDuration(code) ? duration : 1.0; }
// _spell_damage's walk over one part's worn layers (outer first): each takes
// its type `type` absorption x af while the damage is above `minimum`, never
// below it.
float spellLayers(float amount, const std::vector<std::array<float, 7>>& layers, int type, float af, float minimum = 0);
// The same walk wearing the layers (its `wear` pass): each layer reached
// costs its items the damage left after it x the part's share
// (part max / (living lethal x max health)); `absorbed` gains what the layers
// took x that share (for the caster's weapon). `wear` gets one entry a layer.
float spellLayersWear(float amount, const std::vector<std::array<float, 7>>& layers, int type, float af, float share,
	std::vector<float>& wear, float& absorbed, float minimum = 0);
// A homing missile (arrow, rick_magic, acid_ray): 0.6667 m a logic tick towards
// the target (0x67aa70); it hits once within that distance. The original's cast
// (0x67f830) gives it a counter of 150; each update (0x681b70) first tests the
// arrival, else counts down and, once the counter was already below zero, ends
// the missile (state 3, 0x67e690 only releases its objects): on its 152nd update
// a missile that has not arrived is gone with no hit, splash, end sound or hit
// light (ACC-8375b38; the port hit at its 400th tick).
constexpr float MissileStep = 0.6667f;
constexpr int MissileUpdates = 152;
// The missile's update `update` (1 = the first) ends it unless it arrived then.
inline bool missileExpired(int update) { return update >= MissileUpdates; }
// Spells.cast_unit: one unfiltered target goes straight to it.
inline bool directCast(const Spell& p) {
	// A scripted cast chooses its own recipients unless per_target opts into the ordinary target loop.
	if (p.proto && !Database::text(*p.proto, "script").empty() && !Database::number(*p.proto, "per_target", 0))
		return true;
	return p.targets <= 1 && (p.filter & 0xffffu) == 0;
}
// Else: a point spell (flags 0x20000000) without the "ic" rune (0x20000)
// first goes to its own target or point, one target fewer; then picks come
// from the units within the range (_cast_pick): the target itself while it is
// a candidate, else the living one nearest the point in 3D (on the ground
// under it; NaN distances pick), -1 for none. A pick counts when the caster
// knows it, the trace allows it and it passes the filter.
struct CastCandidate {
	float x = 0.0f, y = 0.0f, groundZ = 0.0f;
	bool dead = false, target = false;
};
inline bool castFirstAtPoint(const Spell& p) { return (p.flags & 0x20000000u) && !(p.flags & 0x20000u); }
// `passedDead` gains the dead candidates the walk went past, which the original
// list drops from its nodes (a caller that keeps them never picks them).
int castPick(const std::vector<CastCandidate>& pool, float px, float py, float pz, std::vector<int>* passedDead = nullptr);
// Spells.fireball_ticks: the fireball lands round-half-even(d / range x 15)
// logic ticks after the cast (float32 throughout; a range of 0 or less counts
// as 5 m), at least 1.
int fireballTicks(float distance, float range);
// The acid column strikes on its 15th tick.
constexpr int AcidColumnTicks = 15;
// Spells.passes_filter: a filter mask's low word; bit 1 spares the units
// hostile to the caster (either way), bit 2 the others (both need a caster),
// bits 4 / 8 / 0x10 / 0x20 the figures of humans (unhuma, unhufe), goblins
// (unmogo), orcs (unorma, unorfe) and lizards (unmoli).
bool passesFilter(uint32_t mask, bool haveCaster, bool hostile, const std::string& figure);
// Spells._flyer: a unit an area spell passes over, of move class 0 at an
// altitude of 0.5 m or more.
inline bool areaFlyer(int moveClass, float altitude) { return moveClass == 0 && altitude >= 0.5f; }
// Spells._start_lasting / _lasting_tick: a lasting ground spell's state, its
// first tick one logic tick after the cast. Walls and fog (left -1) count
// `counter` down from the duration and end below 0; the campfire (left -2)
// counts up and never ends by itself. `hit`: they struck once, so later
// strikes name no attacker (walls and fog only).
struct Lasting {
	int counter = 0, left = -1;
	bool hit = false;
};
Lasting lastingStart(const std::string& code, int duration);
// PAR-b7f5d71 (decompile 0x5927c0, the zone's object loader): a flame standing on the ground, its object's height above
// the ground plus the flame's offset under 0.7 m, is a lasting "campfire" cast at the flame with no caster, which burns
// whoever stands in it. A torch on a wall or a post is only drawn.
inline bool mapCampfire(float objectHeight, float flameOffsetHeight) { return std::abs(objectHeight + flameOffsetHeight) < 0.7f; }
// One tick: false when the spell has ended (nothing more happens). On true,
// `strike` says whether the area is struck this tick (counter & 3 == 0) and
// `ownerOnly` whether that strike names no attacker.
bool lastingTick(Lasting& l, bool& strike, bool& ownerOnly);
// The ticks lastingTick still runs (a loaded save's visuals and sounds run
// that long); -1 for one that never ends (the campfire).
int lastingTicksLeft(const Lasting& l);
// Spells._wall_direction: the unit vector from the source to the point,
// east when they coincide (or there is no source).
std::array<float, 2> wallDirection(float dx, float dy);
// _area_hit with a direction: a wall strikes only within 0.5 m of its line
// (across the direction) - |offset . dir| <= 0.5.
inline bool inWallStrip(float ox, float oy, float dirX, float dirY) { return std::fabs(ox * dirX + oy * dirY) <= 0.5f; }
// ParticleFx.strength: the effect over the prototype's, clamped to 1..8, to
// the power 0.33 less 0.2 (float32); 1 without a prototype effect.
float strength(const Spell& p);
// The flight visuals (ParticleFx._fireball / _fireball_step / fireball_size /
// _missile_tick). `ground` gives the ground height at an EI point.
using GroundFn = std::function<float(float, float)>;
// fireball_size: the larger of the strength and the area's: (radius^2 x pi /
// the prototype's area) clamped to 1..8, ^0.33 - 0.2 (float32); no prototype
// area counts as 8 with a radius, 1 without.
float fireballSize(double radius, double protoArea, float effectSize);
// _fireball's speed a tick: |d x (range x 0.0666667 / |d|)| (float32), the
// range 5 m when it is 0 or less; 0 when the points meet.
float fireballSpeed(float dx, float dy, float range);
// The launch clearance: the start's height over the ground, 0.05..1 m.
inline float launchClearance(float z, float groundZ) { return std::min(std::max(z - groundZ, 0.05f), 1.0f); }
// _fireball_step: speed / max(distance, speed) of the way to `to` (2D
// distance, the height in proportion), then at least min(to's height over its
// ground, clearance) over the ground.
Vec3 fireballStep(const Vec3& pos, const Vec3& to, float speed, float clearance, const GroundFn& ground);
// Update `update` of a missile at `pos` homing on `dest`: `arrived` within 0.6667 m (2D)
// of it (returns dest), else `expired` on missileExpired(update) (returns pos), else
// 0.6667 m towards it (3D) and at least `clearance` over the ground.
Vec3 missileFlight(const Vec3& pos, const Vec3& dest, int update, float clearance, const GroundFn& ground, bool& arrived, bool& expired);

// --- Spell lights (particle_system.gd _spell_light / _hit_light, spell_fx.gd SpellFx).
// The prototype's red / green / blue (0..1) and light_radius (1 when the
// column is missing); none (radius 0) for a black colour. `rise`: the
// light_radius / max(fadeout, 1) a stationary or hit light climbs a tick.
struct SpellLight {
	float r = 0, g = 0, b = 0, radius = 0, rise = 0;
	bool on() const { return radius > 0.0f; }
};
SpellLight spellLight(const Spell& p);
// SpellFx.profile: the stationary light of the codes that have one, by tick:
// it lives `life` ticks and from tick max(move, 1) climbs `speed` a tick (move
// < 0: never); `radius` (|light_radius|, the walls and fog add the spell's
// radius, clairvoyance only its radius); placed `dz` over the ground, at the
// target's point 0 (`centre`: lightning, curse_magic) or ground + 0.3
// (`raw`: acid_column, healing). lightning / curse_magic 90 / 9, inv_lit 10 /
// 1 at +2, acid_column / healing 33 / 1, the walls and fog duration + 83 /
// duration + 3 at +1, fireworks duration + 82 / + 2 at +1, clairvoyence
// duration + 2 (never moving) at +1, teleport max(duration, 1) + 33 at -0.2;
// other codes have none (life 0).
struct LightProfile {
	int life = 0, move = -1;
	float speed = 0, radius = 0, dz = 0;
	bool centre = false, raw = false;
	bool valid() const { return life > 0; }
};
LightProfile lightProfile(const Spell& p);
// SpellFx.advance: the height at `age` ticks from `start` (float32 steps).
float lightHeight(const LightProfile& lp, float start, int age);
// _hit_light: the light a missile or fireball leaves where it lands, at 1.5 x
// the radius and climbing 1.5 x `rise` a tick: 37 ticks for the fire arrow and
// the acid ray, 38 for the fireball, none (0) for others (rick_magic).
int hitLightTicks(const std::string& code);
// SpellSounds.spell: a spell's sounds under "magic\<dir>\" (sfx.res), all
// priority 1000 and 10 / 50 m unless noted. `start` plays start.wav at the
// caster (else at the point), `targets` at each unit it lands on (healing);
// the loop circle.wav follows a missile to its hit (end.wav there), flies
// with the fireball (end.wav at the point after fireballSoundTicks) or stays
// at a wall / the fog for the duration (then end.wav when `end`).
struct SpellSoundPlan {
	enum class Loop { None, Missile, Line, Lasting };
	std::string dir;  // empty: no sound
	bool start = false, startAtPoint = false, targets = false, end = false;
	Loop loop = Loop::None;
	float minM = 10.0f, maxM = 50.0f;
};
SpellSoundPlan spellSoundPlan(const std::string& code);
// The fireball's sound: it flies max(1, round(d / range x 15) - 2) ticks at
// range x 0.0667 m a tick (the range at least 1 m) and its loop plays only
// when d is at least 1.25 such steps.
int fireballSoundTicks(float distance, float range);
bool fireballSoundLoops(float distance, float range);
// Spells.apply's magic effects (Spells._buff, GameUnit.buffs): what an effect
// does while its counter of logic ticks (the spell's duration) runs.
struct Buff {
	int ticks = 0;
	float dmgMul = 1.0f, hpMul = 1.0f, actionsAdd = 0.0f, regenMul = 1.0f, armor = 0.0f;
	std::string resist;   // "fire", "lightning", "acid" or "all"; empty: none
	bool noCast = false;
	bool stun = false;    // Stunned (0x19) and the teleport's arrival stun (0x1C): the unit is frozen
	int sense = -1;       // 0 sight, 1 night sight, 2 life sense
	float senseAdd = 0.0f;
	int detect = -1;      // 0 sight, 2 life, 3 hearing, 4 smell
	float detectAdd = 0.0f;
	float value = 0.0f;     // MapEffect::value, the spell's effect power: the kind's stats come from the strongest
	float strength = 0.0f;  // MapEffect::strength, the spell's radius (the renewal rule compares it)
	// MapEffect::ending (SpellEffect::silentEnd): an item's constant "ic" copy, 1 there (combat_update.cpp:481). The
	// renewal rule replaces only a copy with the same flag (PAR-040ab49).
	bool ending = false;
	// The kind's other live copies (each with no copies of its own). The Buff itself is the strongest copy, whose
	// fields every reader uses; each copy counts down and ends on its own (addBuff, tickBuffs).
	std::vector<Buff> held;
};
using Buffs = std::map<std::string, Buff>;
// After matching the kind and object, both scripted effects and stock buffs use this test.
bool renews(int oldTicks, float oldValue, float oldStrength, bool oldEnding,
            int ticks, float value, float strength, bool ending);
// MapObject::AddEffect + RemoveOutdatedEffects (rebuild objects/map_object.cpp:38-56, :110-123): every cast adds
// its own copy of the effect. When the new copy lasts more than one tick, an older copy of the same kind is
// dropped only if it lasts no longer, its value is not above the new one's, its strength is within 0.001 and its
// end flag is the same (a cast never replaces an item's constant copy, nor that copy a cast; PAR-040ab49).
// The kind then acts with its strongest copy (ActiveEffectStats::Of: the largest value; the newest among equals),
// so a weaker or shorter recast no longer discards a stronger effect.
void addBuff(Buffs& b, const std::string& name, const Buff& copy);
// A saved copy brought back (no renewal rule): joins the kind's copies.
void restoreBuffCopy(Buffs& b, const std::string& name, const Buff& copy);
// Every copy of the kind, the strongest first.
std::vector<Buff> buffCopies(const Buff& kind);
// The effect a spell code puts on each target at `power` for `ticks`
// (strength / weak: damage x (1 + 0.003 p)^+-1 and health x (1 + 0.005 p)^+-1;
// speed / slow: actions +-p; regeneration: health regeneration x p;
// prot_*: p armour of the element, antimagic of all three; feeblemind: no
// casting unless the unit's attacks are spells (weapon type 16);
// invisibility (named "invisible"), lichdom, silence, stench: sight / life /
// hearing detectability - p / 100, - p, - p, smell + p; eagle_sight,
// infravision, detect_life: sight, night sight, life sense + p; stun: frozen
// (buffStunned); enlarge, shrink: the figure's size). False for a spell that puts none.
bool buffOf(const std::string& code, float power, int ticks, bool spellAttacker, std::string& name, Buff& out);
// GameUnit's readers over all effects: the damage / health factors and the
// regeneration factor multiply, the actions add, any no-cast refuses.
float buffDamageMul(const Buffs& b);
float buffHpMul(const Buffs& b);
float buffActionsAdd(const Buffs& b);
float buffRegenMul(const Buffs& b);
bool buffNoCast(const Buffs& b);
// MapObject::AddEffect / EffectRemoved -> Unit::SetStunned (rebuild objects/map_object.cpp:115-131, units/unit.cpp:171):
// while any stun effect lasts the unit is Frozen, so it takes no orders and changes no animation
// (combat/combat_update.cpp:128, :176).
bool buffStunned(const Buffs& b);
// The Silence effect (0x204c, MapEffect type 0x10): the unit's own steps make no sound (AUD-a9542e1).
bool buffSilenced(const Buffs& b);
// GameUnit.sense_bonus: the strongest bonus on sense i (0 without one).
float buffSense(const Buffs& b, int i);
// GameUnit.detect's shift on detectability i: the lowest negative plus the
// highest positive.
float buffDetect(const Buffs& b, int i);
// unit_model.gd set_invisible: the figure's screen door while the unit has the
// "invisible" effect, 0.5 (every other pixel), else 0.
float figureStealth(const Buffs& b);
// The unit shader's screen door (M_EIFigureStealth): the pixel at (x, y) is
// dropped when its 4 x 4 Bayer threshold (b + 0.5) / 16 lies under `stealth`.
bool stealthDrops(int x, int y, float stealth);
// _spell_damage's protection: the strongest effect resisting `school` or all.
float buffProtection(const Buffs& b, const std::string& school);
// UnitStats::Recompute's protect() (rebuild units/unit_vitals.cpp:352-370): the effects' protection added to a
// damage type's natural protection, which UnitStats::ApplyHit subtracts from every hit of that type, melee,
// natural attacks and arrows as well as spells (units/unit_hits.cpp:158-161). Types 3 fire, 4 acid, 5 lightning
// take the strongest matching or antimagic effect; the physical types have no effect here.
float buffTypeProtection(const Buffs& b, int damageType);
// GameUnit._tick_effects / MapEffect::Tick: every copy's counter -1 (signed 32 bits); copies at 0 or below end,
// and the strongest remaining copy takes over. Returns the kinds left with no copy; `changed` is set when any
// kind's acting copy changed or ended.
std::vector<std::string> tickBuffs(Buffs& b, bool* changed = nullptr);
// unit.gd sleep_tick_effects: whether tickBuffs would end any copy now (the Rebirth fix wakes a frozen unit first).
bool buffEndsThisTick(const Buffs& b);
// The magicfx event: the effects shown on a unit (ParticleFx.MAGIC_TYPES and
// lichdom, strength, weak, invisibility, stun, enlarge, shrink) and their
// particle type (0 for none; lichdom 0x2018 and strength / weak 0x201b burst
// at the start and again, negated, at the end).
bool magicEffectShown(const std::string& code);
int magicFxType(const std::string& code);
// SpellSounds.EFFECT_DIRS: the effect's "magic\<dir>\start.wav" / end.wav
// folder (empty for none).
std::string effectSoundDir(const std::string& code);
// SpellSounds' end warning: "magic\end1.wav" (8 / 20 m) at a named unit while
// one of its effects has under 30 ticks left and no warning of it is playing.
bool effectWarns(int ticksLeft, bool named);
// GameUnit.buff_complexion: the figure's build (fat, muscle, height) with the
// effects present (powers and duplicates do not count): strength / weakness
// muscle +- 0.4 (and the height of a non-character), enlarge / shrink all
// three by +- 0.4 (strength's 0.4 added then); never below 0, no top clamp.
float buffGirth(const Buffs& b);
float buffSize(const Buffs& b);
Vec3 effectComplexion(Vec3 base, bool character, float girth, float size);
Vec3 buffComplexion(Vec3 base, bool character, const Buffs& b);

}  // namespace spells
}  // namespace ei
