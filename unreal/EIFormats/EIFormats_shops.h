#pragma once

// Traders (game/shops.gd Shops, items.gd's deal prices): the original shop
// records, their deal coefficients and the goods a record generates when its
// screen opens with the restock flag set.

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "EIFormats.h"
#include "EIFormats_spells.h"

namespace ei {
namespace shops {

// Godot's RandomNumberGenerator (RandomPCG: pcg32 with Godot's default
// increment), so a seeded generation equals the remake's.
struct Pcg {
	uint64_t state = 0, inc = 0;
	explicit Pcg(uint64_t seed = 12047754176567800795ull) { reseed(seed); }
	// RandomNumberGenerator.seed = s (pcg32_srandom_r with the default increment).
	void reseed(uint64_t seed);
	// randi(): pcg32_random_r.
	uint32_t next();
	// RandomNumberGenerator.randf (Godot4.7 RandomPCG): two PCG draws, one
	// for the exponent and one for the float significand; zero consumes one.
	float fraction();
	// pcg32_boundedrand_r (Godot's: a power of two masks one draw).
	uint32_t bounded(uint32_t bound);
	// randi_range(from, to): equal bounds draw nothing.
	int range(int from, int to);
};

// Which record table: the campaign's, Lost in Astral's (trader 5 with the
// usual coefficients) or the original's own network game.
enum class Edition { Campaign, Astral, Network };

// Shops.RECORDS / ASTRAL_RECORDS / NET_RECORDS.
struct Record {
	bool items = false, spells = false, free = false;
};
// nullptr when the record does not exist.
const Record* record(int id, Edition e = Edition::Campaign);
bool sellsItems(int id, Edition e = Edition::Campaign);
bool sellsSpells(int id, Edition e = Edition::Campaign);

// Items.Deal and Items.COEF (Shops.coef: all 0 for a free record).
enum Deal { SpellBuy, SpellSell, SpellConstr, SpellDeconstr, Buy, Sell, Constr, Deconstr, Repair };
using Coef = std::array<double, 9>;
constexpr Coef DefaultCoef = {1.0, 0.5, 0.05, 0.05, 1.0, 0.5, 0.05, 0.05, 0.2};
Coef coef(int id, Edition e = Edition::Campaign);

// Items.price: at least 1 of _price (a spell piece's parsed price with its
// runes, a rune's row price or 100, a blueprint its prototype's, an
// enchanted item the item's plus its spell's, a material its own, an item
// the prototype's plus components x the material's).
int price(const Database& db, const std::string& id);
// Items.deal_price: price x the deal's coefficient minus the repair share of
// a worn weapon's or armour's wear, at least 0; a repair is that share, at
// least 1 when worn, else 0.
int dealPrice(const Database& db, const std::string& id, Deal mode, const Coef& rates = DefaultCoef);
// Items.unworn: preserve the material and enchantment, remove wear and spent charge.
inline std::string unworn(const std::string& id) { return id.substr(0, id.find('@')); }

// Items.wear: the "@<lost>" mark's durability lost (before any "~").
double wearOf(const std::string& id);

// Items.has_blueprint: a deconstructable weapon, armour or quick item with a
// material type (other than none).
bool hasBlueprint(const std::string& table, const DbRow& row);
// Shops.learns_prototype: fixed story equipment is not a recipe.
bool learnsPrototype(const std::string& table, const DbRow& row);

// What the party sold here: table -> lower-case prototype names (codes).
using Sold = std::map<std::string, std::vector<std::string>>;
// Goods in the order they were first added (as a Godot Dictionary).
using Goods = std::vector<std::pair<std::string, int>>;
void addGoods(Goods& goods, const std::string& id, int n);
int goodsCount(const Goods& goods, const std::string& id);

// Shops.lists: the record's rows of each table (its "shops" mask bit id - 1;
// the Gipath witch also the ic / it runes) plus the sold prototypes.
struct Lists {
	int idx = 0;
	std::vector<const DbRow*> weapons, armors, quick, materials, protos, mods;
};
Lists lists(const Database& db, int id, const Sold& sold, Edition e = Edition::Campaign);

// Shops.generate: a restock's goods. `schoolMax`: spell subtype -> the
// party's best knowledge of it ("*" for any subtype).
Goods generate(const Database& db, int id, const Sold& sold, const std::map<std::string, double>& schoolMax, Pcg& rng,
	Edition e = Edition::Campaign);

// 0x4b6760 case 0x9f (QuestComplete): only outside a network game (IsMultiplayerClient 0x57f440) does a
// completed quest flag every trader for a restock (0x4a88e0 sets each record's +0x38); the multiplayer branch
// finishes the quest map instead, so an original-multiplayer hand-in keeps the traders' stock (AUD-6b99c85).
// ItemStock DrawMaterial (rebuild items/item_stock.cpp:52-72): the percent chance a trader's stock takes a
// material of unit price q for a prototype of price p. Inside [2p/7 - p/5, p/5] it is
// trunc(110 - |(q - p/7) / (p/7 - p/5)| x 100), so the material nearest p/7 is always taken; outside, 10.
// Float maths as the original's.
inline int materialChance(float price, float unitPrice) {
	const float best = price * 0.14285715f, end = price * 0.2f;
	if (!(unitPrice >= best + best - end && unitPrice <= end)) return 10;
	const float t = (unitPrice - best) / (best - end) * 100.0f;
	return int(110.0f - (t < 0.0f ? -t : t));
}
inline bool questCompletionRestocks(bool originalMultiplayer) { return !originalMultiplayer; }
// A trader's saved record (Shops.blank): its goods, the restock flag, the
// prototypes sold to it and whether the Gipath runes were added.
struct Shop {
	Goods goods;
	Sold sold;
	bool restock = true, gipatInfusions = false;
};
// Shops.migrate_stock: the campaign's Gipath witch (record 2) gets 20 ic and
// 20 it runes once (kept counts stay).
void migrateStock(int id, Shop& shop, Edition e = Edition::Campaign);
// Items.kind with blueprints: weapon, armor, quick, quest, material, loot,
// spell, keystone, rune, blueprint or "".
std::string kind(const Database& db, const std::string& id);
// Session.tradeable_item: not unknown, not a quest item, a blueprint only of
// a craftable prototype.
bool tradeable(const Database& db, const std::string& id, bool questItem = false);
// Session._sold_to: a sold item joins the goods without its wear (loot is
// destroyed); the prototype of a sold weapon, armour, wand, blueprint,
// spell, keystone or rune joins the record's lists.
void soldTo(const Database& db, Shop& shop, const std::string& item);
// Session._trade_apply: sells, then buys, at the record's deal prices; all
// or nothing (an unknown, untradeable or missing item, a piece the record
// does not deal in, or too little money changes nothing). `bag` is the
// party's stacks, `money` the purse.
// Items.with_wear(item, 0): the wear mark dropped, a spent charge kept
// ("<id>@0~<spent>").
std::string repaired(const std::string& item);
// Script FixItems() (builtin 0xdf, CampaignState.fix_items): every item
// repaired; in the bag, stacks that become the same item merge into the
// first of them. Returns how many items (lists) or stacks (bag) changed.
int fixItems(std::vector<std::string>& items);
int fixItems(Goods& bag);
// Session._repair_apply with record `id` (one that sells items): each item, a
// weapon or armour with wear, is replaced in the first of `lists` holding a
// copy by its repaired copy, and the sum of their repair prices (Items.Deal
// Repair with Shops.coef) is paid. All or nothing (an empty or oversized
// batch, an unworn or other item, one not found, too little money).
bool repair(const Database& db, int id, const std::vector<std::string>& items, const std::vector<std::vector<std::string>*>& lists, int& money,
	Edition e = Edition::Campaign);
// The same with the party's bag as stacks (the repair screen's pile). AUD-85a25ee: it works on the stacks, splitting
// off each repaired copy where the copy list would have it, so the result is the copy list's restacked; `rows`, when
// given, is set to the most stack rows it held (before: every copy of the bag was expanded).
bool repair(const Database& db, int id, const std::vector<std::string>& items, Goods& bag, int& money, Edition e = Edition::Campaign,
	size_t* rows = nullptr);
// --- The item constructor (Items' blueprint helpers, Session._construct /
// _deconstruct). An item is its blueprint ("bp:<prototype>") plus
// `components` units of one material of the prototype's material type.
// Items.plain / spell_of: without wear and enchantment / the enchantment.
std::string plain(const std::string& id);
std::string spellOf(const std::string& id);
// Items.blueprint and info(id).material of a built item.
std::string blueprintOf(const Database& db, const std::string& id);
std::string materialOf(const Database& db, const std::string& id);
// Items.valid_blueprint: a craftable prototype's blueprint.
bool validBlueprint(const Database& db, const std::string& bp);
// Items.materials_for: the materials (lower-case names) of the blueprint's
// material type, in table order; materialFits: one of them.
std::vector<std::string> materialsFor(const Database& db, const std::string& bp);
bool materialFits(const Database& db, const std::string& bp, const std::string& mat);
// Items.components: the prototype's components, at least 1.
int components(const Database& db, const std::string& bp);
// Items.can_deconstruct: a deconstructable weapon or armour with a
// material, or a quick item (a wand) whose material type is not "none".
bool canDeconstruct(const Database& db, const std::string& id);
// Items.slots / energy: prototype + material "slots" / "mana" (float32).
int slots(const Database& db, const std::string& id);
float energy(const Database& db, const std::string& id);
// --- Belt items (Items.potion_spell / is_wand / spent / charge / with_charge /
// recharge). A quick item's prototype item_id (5 a wand, 8 a potion; -1 for
// none); its own spell ("Healing {E1}" -> "healing{e1}"); a wand: item_id 5
// with a material type other than "none", casting its enchantment.
int quickKind(const Database& db, const std::string& id);
std::string potionSpell(const Database& db, const std::string& id);
bool isWand(const Database& db, const std::string& id);
// Session "use": the potion's spell, else the wand's enchantment.
std::string beltSpell(const Database& db, const std::string& id);
// The charge spent ("<item>@<lost>~<spent>"), the charge left (Energy - spent,
// at least 0), the item with charge c (its wear kept; full: no mark).
double spentOf(const std::string& id);
float charge(const Database& db, const std::string& id);
std::string withCharge(const Database& db, const std::string& id, float c);
// After each world tick a spent item regains Energy x 0.001 (float32), up to Energy.
std::string recharge(const Database& db, const std::string& id);
// session.gd zone entry: belt items come into a zone full (their wear kept); weapons and armour carry their
// charge across and go on recharging in the world (port audit AUD-39f73d0).
std::vector<std::string> fillBelt(const Database& db, const std::vector<std::string>& quick);
// Combat.weapon_spell / armor_spells: the enchantment an item casts from its
// charge when it strikes or is struck: its spell when that has the "it" rune
// (flag 0x10000), else "".
std::string chargedSpell(const Database& db, const std::string& id);
// Session.spend_charge: the item's charge pays `cost` (false and unchanged
// when it is short; strict: also when it is only equal).
bool spendCharge(const Database& db, std::string& id, float cost, bool strict = false);
// armor_spells: Healing (spell prototype 24) fires after a blow the wearer
// lives through, every other enchantment as the blow lands.
bool firesWhenStruck(const Database& db, const std::string& spell);
// Session._ic_spells: the item's spell when that has the "ic" rune (flag
// 0x20000), cast on its own from the charge, else "".
std::string constantSpell(const Database& db, const std::string& id);
// GameData.tip_key: "  ( <key> )" after a tooltip's first line (unchanged
// for an empty tip or key).
std::string tipKey(const std::string& tip, const std::string& key);
// texts.res by key ("string infoitem_7"), for the tooltip labels.
using TextFn = std::function<std::string(const std::string&)>;
// BeltStrip.spell_rows: the title, then two to a line Stamina / School,
// Effect (Constant without effect runes) / Speed, Range / Area (none for a
// unit-only spell), Duration (Immediately below 2 ticks) / Targets; the title
// alone for no spell.
std::string spellRows(const Database& db, const TextFn& text, const std::string& title, const std::string& spell);
// BeltStrip.potion_rows: the title, Effect and Duration, one a line.
std::string potionRows(const Database& db, const TextFn& text, const std::string& title, const std::string& spell);
// BeltStrip.tooltip_text: a potion's rows, else its spell's; a wand's
// Stamina / School line becomes "Stamina %d/%d (%d)": the spell's stamina,
// the wand's Energy and its charge (`charge` < 0: the item's own).
std::string beltTooltip(const Database& db, const TextFn& text, const std::string& title, const std::string& item, float charge = -1.0f);
// Session._ic_spells for one living hero each 55 ms tick: `gear` is the worn
// armour then the weapon in hand, `countdowns` the entries by "<item before
// @>#<copy>", the copy counting earlier gear with the same item: an item that
// stays equipped keeps its countdown when an earlier piece is removed, as the
// original matches its periodic list by item (Port audit AUD-2e2809b; the
// gear index shifted). An entry above 0 counts down; else, when the charge exceeds the
// spell's stamina, the item pays it, `cast(index, spell)` runs and the entry
// becomes duration - 3 (8 when that is below 1). Healing (prototype 24) fires
// only while `hurt()` and once per tick. Entries for other items are dropped.
void constantSpells(const Database& db, std::vector<std::string>& gear, std::map<std::string, int>& countdowns,
	const std::function<bool()>& hurt, const std::function<void(int, const std::string&)>& cast);
// Items.can_enchant: an unenchanted weapon, armour or quick item; a weapon or
// armour only with an "ic" / "it" rune; the spell's complexity within the
// slots and its mana within the energy.
bool canEnchant(const Database& db, const std::string& id, const std::string& spell);
// Items.construct_price (coef Constr x the finished item's price, its spell
// included), deconstruct_price (coef Deconstr x the price plus the wear's
// repair share), buy_price (the spell or item buy deal).
int constructPrice(const Database& db, const std::string& bp, const std::string& mat, const std::string& spell, const Coef& rates);
int deconstructPrice(const Database& db, const std::string& id, const Coef& rates);
int buyPrice(const Database& db, const std::string& id, const Coef& rates);
// Fill from the chosen row first, then cover any remainder from the other.
int constructMaterialPurchase(int needed, int inBag, int inShop, bool preferShop);
// Taking `ready` apart, else building bp + mat (+ spell) with purchased pieces.
// readyFromShop: the ready item is a trader's (GitHub #324 item 5): its buy price is paid with the take-apart.
int constrCost(const Database& db, const std::string& ready, const std::string& bp, const std::string& mat, const std::string& spell,
	const Goods& bag, const Coef& rates, int materialInShop = 0, bool preferShopMaterials = false, bool readyFromShop = false);
// What construct needs on hand: the blueprint and components(bp) units of the material, between the bag and the
// trader's goods (GitHub #131, case 2: the deal offered a build the press then refused).
bool constructStocked(const Database& db, const std::string& bp, const std::string& mat, const Goods& bag, const Goods& goods);
// Session._construct with record `id` (one selling items): the blueprint comes
// from the bag if owned, material uses the chosen row first. Trader pieces are
// bought; the spell ("spell:<id>" from the bag or a bare id
// from `known`, the hero's spells) must fit and is used up; the item
// "<prototype>.<material>[|<spell>]" goes to the bag. All or nothing.
bool construct(const Database& db, int id, const std::string& bp, const std::string& mat, const std::string& spell, Shop& shop, Goods& bag,
	std::vector<std::string>* known, int& money, Edition e = Edition::Campaign, bool preferShopMaterials = false);
// Session._deconstruct: a bag item taken apart into its blueprint, its
// material units and (enchanted) a spell container.
bool deconstruct(const Database& db, int id, const std::string& item, Goods& bag, int& money, Edition e = Edition::Campaign);
// GitHub #324 item 5: a trader's item bought and taken apart in one deal: its buy price and the take-apart's, all or
// nothing; the item leaves the goods and its pieces reach the bag.
bool deconstructGoods(const Database& db, int id, const std::string& item, Shop& shop, Goods& bag, int& money, Edition e = Edition::Campaign);
// Session._spell_constr_apply: the spell constructor's pile as one
// transaction with record `id`. The first piece is a ready spell
// ("spell:<code>", from the bag, the goods or a spell `known` by the hero)
// taken apart into its keystone and runes, or a rune-less keystone that,
// with the runes after it (each fitting, from the bag or the goods), builds
// a spell the party can learn (`party`). The service (Deal SpellConstr /
// SpellDeconstr of the result) and the goods' pieces (SpellBuy) are paid at
// once; all or nothing. `made` gets "take_apart" / "build" and the pieces
// that went to the bag.
struct SpellPiece {
	std::string id, from;  // from: "bag", "shop" or "known"
};
struct SpellMade {
	std::string op;
	std::vector<std::string> items;
};
bool spellConstr(const Database& db, int id, const std::vector<SpellPiece>& pile, const spells::Limits& party, Shop& shop, Goods& bag,
	std::vector<std::string>* known, int& money, SpellMade& made, Edition e = Edition::Campaign);
bool trade(const Database& db, int id, const std::vector<std::string>& buy, const std::vector<std::string>& sell, Shop& shop,
	Goods& bag, int& money, Edition e = Edition::Campaign);
// Session.MAX_TRADE_ITEMS.
constexpr int MaxTradeItems = 4096;

}  // namespace shops
}  // namespace ei
