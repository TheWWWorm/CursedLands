#pragma once
// The camp screen (ui/camp_view.gd CampView, ui/inventory_panel.gd), its
// dressing mode ("weapons") first: the original's 800 x 600 layout drawn in
// the window's fitted frame (talk::fitFrame), the textures.res regions it is
// made of, the item cells and their figures, and what a click on an item does.

#include <array>
#include <functional>
#include <string>
#include <vector>

#include "EIFormats.h"
#include "EIFormats_hud.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include "EIFormats_talk.h"
#include "EIFormats_training.h"

namespace ei {
namespace camp {

constexpr int TopCells = 8, ArmorSlots = 7, BagCells = 7;
// Worn armour by armors.db type_id: helm, cuirass, leggings, shirt, pants,
// boots, gloves (hl pl lg sh pt bt gl), centred in the paperdoll panel.
constexpr float ArmorCenter[ArmorSlots][2] = {{250, 150}, {250, 300}, {250, 450}, {550, 150}, {550, 350}, {550, 450}, {550, 250}};

// _slot_rect: the top row's cell i (four weapons, then four belt cells), the
// armour slot i (100 x 100 round its centre), the bag row's cell i.
hud::Rect topRect(int i);
hud::Rect armorRect(int i);
hud::Rect bagRect(int i);

// A textures.res image drawn into an 800 x 600 rect from a UV rect of its
// 256 x 256 sheet (in the original's v-down order); a negative UV width or
// height mirrors it.
struct Region {
	std::string texture;  // lower case
	hud::Rect dest, uv;
};
// _draw_backdrop: the "campinfo" stone over the four 200-wide columns.
std::vector<Region> backdrop();
// _draw for "weapons": the top row's "campslots" frames (crossed swords for
// the weapons, a helmet for the belt) and the paperdoll "camp1".."camp4".
std::vector<Region> dressing();
// The skills screen's top row: the hero's spell slots, the campslots star
// frame (UV 14,142) in each of the eight cells.
std::vector<Region> skillsTop();
// _draw_row: the bag row at y 500 on "inventory01": seven cells, the end caps
// (the left one mirrored; the arrow shaded while the row can scroll that
// way), the six filter buttons (the bag's icons at U + 168).
std::vector<Region> bagRow(int scroll, int count);
// _region over a filled bag cell: the dark inset that hides the empty cell's symbol.
Region filledInset(int cell);
// The filter buttons' rects relative to the row (FILTER_RECTS).
hud::Rect filterRect(int i);
// FILTER_SETS "bag" in the dressing screen: blueprints and materials, runes,
// ready goods (weapons, armour, quick items, spells), loot, quest items, all
// (the default, reset_filters); their tips start at 21100.
constexpr const char* BagFilters[6] = {"make", "runes", "ready", "loot", "quest", "all"};
constexpr int AllFilter = 5, BagFilterTip = 21100;
// Items.kind with blueprints ("bp:<item>"): weapon, armor, quick, quest,
// material, loot, spell, keystone, rune, blueprint or "".
std::string bagKind(const Database& db, const std::string& id);
// _passes for the bag set: whether an item of that kind shows under filter f.
// The skills screen's bag row (_filter_set "spells"): filter 0 shows the
// spell pieces (ready spells, keystones, runes) and 2 the ready spells.
// In the repair screen (`repair`) filter 2 is "repairable": weapons, armour
// and quick items with wear.
bool passes(const std::string& kind, const std::string& id, int f, bool spells = false, bool repair = false);
std::string filterKind(int f, bool spells, bool repair = false);
// _row_hit on the bag row (y 500): a filter button 0..5, else -1; the scroll
// arrows (30,535 and 738,535, 32 x 30, tested first) -1 / +1, else 0.
int filterAt(float x, float y, float y0 = 500);
int rowArrowAt(float x, float y, float y0 = 500);
// _bag_received: an item arriving in the bag under a filter that hides it
// switches to the first other filter (not "all") that shows it (option
// switch_filters, on by default); returns the filter.
int receivedFilter(int filter, const std::string& kind, const std::string& id, bool switchFilters = true);
// The same through the screen's own filter set (_filter_set: the skills and
// spell trade's spell filters, repair's "repairable", the constructor's 0):
// shows(f) tells whether filter f shows the item.
int receivedFilter(int filter, const std::function<bool(int)>& shows, bool switchFilters = true);
// ...then scrolls so its cell (index in the filtered row) is in view.
int scrollTo(int index, int scroll);
// _scroll_list's next position: `delta` cells kept within [0, last]; with
// Shift (edge) the list's start (delta < 0) or end.
int scrollTarget(int current, int delta, int last, bool edge);
// scroll_repeat.gd: a held row or skill-list arrow scrolls again after
// 0.4 s, then at intervals shrinking from 0.18 s to 0.055 s over the next
// 1.6 s (real seconds); advance returns the steps due (x the direction), at
// most 32 a call (a suspended application's backlog is dropped).
struct ScrollRepeat {
	int direction = 0;
	float elapsed = 0, due = 0.4f;
	bool active() const { return direction != 0; }
	void begin(int step);
	void stop() { direction = 0; }
	int advance(float dt);
};
// The original's sliding bag and goods rows (GitHub #193; game.exe 0x620a10 update, 0x620dd0 press, 0x620fd0 /
// 0x620ed0 release, 0x621b10 draw). pos is the row's first shown cell as a float; a held arrow queues cells
// (`pending`, the first at once, then one per 0.1 s), the row accelerates at 15 cells/s^2 up to 7 cells/s, eases
// into each queued stop and, on release, settles on the next whole cell at least half a cell ahead. dt is the frame's
// real time, as the original's timeGetTime step.
struct RowGlide {
	float pos = 0, pending = 0, speed = 0, held = 0;
	int hold = 0;  // -1 left, +1 right, 0 none
	void press(int direction);
	void release();
	// GitHub #278: one wheel notch queues a cell to glide to, as a tap of the arrow does, without holding.
	void nudge(int direction);
	// last: the row's last first cell (count - BagCells); clamps as the original.
	void tick(float dt, int last);
	// A position set elsewhere (filters, Shift, the wheel, an arriving item): the row stands there.
	void jump(int first);
	int first() const { return int(pos); }
	float frac() const { return pos - float(int(pos)); }
	bool moving() const { return pending != 0 || hold != 0; }
};
// _move's count on a trade screen: one copy, or with Shift the whole stack:
// what is left of it (in the bag or the goods) up to shops::MaxTradeItems in
// both piles, or a pile's copies back.
int stackCount(bool whole, bool toPile, int have, size_t bothPiles);
// _start_transfer_hold / _process_transfer_hold: a goods or bag cell held
// down (without Shift) moves another copy after 0.5 s, then every 0.075 s,
// at most one a tick (a stalled frame does not dump a stack).
constexpr float TransferDelay = 0.5f, TransferInterval = 0.075f;
struct TransferHold {
	bool on = false;
	float t = 0;
	void start() { on = true; t = -TransferDelay; }
	void stop() { on = false; t = 0; }
	bool step(float dt);
};

// SIDE_BUTTONS: the side panels' mode buttons (the "campinfo" 40 x 30
// sprites), Exit and the Accept / Cancel pair.
struct SideButton {
	std::string id;
	hud::Rect dest, uv;
	int tip = 0;
};
const std::vector<SideButton>& sideButtons();
// side_buttons in the dressing screen without a trader: the two hero modes
// and Exit (Accept / Cancel need the trader's item group).
std::vector<std::string> dressingSides();
// Its hit test: the button under an 800 x 600 point, "" for none.
std::string sideAt(const std::vector<std::string>& shown, float x, float y);

// _get_tooltip without a trader: a shown side button's tip (SIDE_BUTTONS),
// the bag row's arrows' (20400, tested first) or a filter button's (21100 +
// its index), else 0 (an item cell's tip is its item's title, cellTip).
int tipAt(const std::vector<std::string>& shown, float x, float y);
constexpr int RowArrowTip = 20400;
// An item cell's tip: Items.title, then " x<n>" for a stack of n > 1.
std::string cellTip(const std::string& title, int count);

// --- The trader's item and spell trade screens ("itemtrade" / "spelltrade").
// FILTER_SETS "items" / "spells": the goods row's filters (tips 21000 / 21200
// + the filter, icons at U + 0 / 84); a trader's row starts on filter 5.
constexpr const char* ItemGoodsFilters[6] = {"bp_weapon", "bp_light", "bp_heavy", "potions", "materials", "ready"};
constexpr const char* SpellGoodsFilters[6] = {"elemental", "sense", "astral", "rune_basic", "rune_special", "ready_spell"};
constexpr int ItemGoodsTip = 21000, SpellGoodsTip = 21200, PileCells = 8;
// _passes for the goods row's filter f: weapon / light / heavy armour /
// quick item blueprints (and quick items for "potions"), materials, ready
// goods (weapons, armour, quick items, ready spells); keystones of a school,
// basic or special runes (spell_modifiers type 6), ready spells.
bool goodsPasses(const Database& db, const std::string& id, int f, bool spellShop);
// _draw_row(0, "inventory02", ...): the goods row like the bag's (bagRow) at
// y 0, the items' or spells' filter icons.
std::vector<Region> goodsRow(int scroll, int count, bool spellShop);
// The swap screen's name row (_draw_row(0, "inventorym01", [], -1)): the cells
// and both row ends without arrows, no filters.
std::vector<Region> swapRow();
// The swap screen's side buttons and their tips (SWAP_TIPS); its piles' help
// (the partner's 28, this player's 29).
std::vector<std::string> swapSides();
int swapTip(const std::string& side);
inline int swapPileHelp(bool sell) { return sell ? 29 : 28; }
// _draw's trade centre: 100 x 100 cells of "trade1".."trade4" (the buying
// rows 1 / 2, the selling rows 3 / 4), UV origin alternating 28 / 128.
// The repair screen's centre: the same tiles of "repair1".."repair4".
std::vector<Region> tradeCentre(const std::string& base = "trade");
// _draw's centre for a CampView mode: the swap's name row and trade centre (GH-301: never the dressing's
// slots and paperdoll under it), a trader screen's centre, the skills screen's top row, else the dressing's.
std::vector<Region> centre(const std::string& mode);
// The repair screen's pile: 16 cells ("rep<i>", centres 250 + 100 (i % 4),
// 150 + 100 (i / 4)); help 25.
constexpr int RepairCells = 16, RepairPileHelp = 25;
hud::Rect repairRect(int i);
// _move "bag" in the repair screen: a worn item while the pile has room.
bool repairPileAccepts(const std::string& id, size_t pile);
// CampView._group: a trader's item or spell screens, unless the script var
// "i.off<g>constr" is 1, or forced by "i.on<g>constr" = 1.
bool groupOffered(bool sells, float offVar, float onVar);
// _slot_rect "buy<i>" (y 100..300) / "sell<i>" (y 300..500), four a row.
hud::Rect pileRect(bool sell, int i);
// mode_offered / side_buttons with a trader whose record sells items and / or
// spells: the hero modes, the trade modes, repair and (unless "i.noconstr")
// the item and spell constructors it offers, Exit, and Accept / Cancel
// outside the hero screens.
// pendingTraining: option skill_reset_button off, the skills screen has its deal.
std::vector<std::string> traderSides(const std::string& mode, bool items, bool spells, bool noconstr = false, bool pendingTraining = false);
// CampView._button_lit (the remake: with ui_active_buttons every button shown).
// A mode button is bright only for the open mode, as in the original; the option keeps Exit bright (GitHub #124:
// every available mode stayed bright and none showed where the player was).
inline bool sideLit(bool isCurrentMode, bool activeOption, bool isExit = false) { return isCurrentMode || (activeOption && isExit); }
// first_mode: item trade, else spell trade, else the dressing screen.
std::string firstMode(bool items, bool spells);
// set_mode's bag filter on a fresh visit: 0 in the spell trade (its spell
// pieces) and the item constructor ("constructor"), 2 in repair, else 5.
int tradeBagFilter(const std::string& mode);
// _row_accepts in a trade screen (the same for the goods and the bag): the
// spell trade takes spell pieces, the item trade anything else but quest items.
bool tradeAccepts(const std::string& mode, const std::string& kind);
// _area_help: the goods row 23 (spells 24), the bag 22, the buy pile 11 (17),
// the sell pile 12 (18); MODE_HELP for the left widget: 100 / 101.
int goodsHelp(bool spells);
int pileHelp(bool sell, bool spells);
int modeHelp(const std::string& mode);
// _unique: the pile's items in first-added order (its cells).
std::vector<std::string> unique(const std::vector<std::string>& pile);
// _pile_accepts: fewer than MAX_TRADE_ITEMS in both piles, the item already
// in the pile or a free cell.
bool pileAccepts(const std::vector<std::string>& pile, size_t bothPiles, const std::string& id);
// deal_info in a trade screen: "camp_item_trade" / "camp_spell_trade" with
// the buys' price less the sales' while a pile holds something.
struct TradeDeal {
	std::string label;
	int total = 0;
	bool can = false, cancel = false;
};
TradeDeal tradeDeal(const std::string& mode, const std::vector<int>& buyPrices, const std::vector<int>& sellPrices);
// deal_info for repairs: "camp_repair_all" (the dressing screen with a
// trader: the hero's worn weapons and armour, Accept only) or
// "camp_item_repair" (the pile, Accept and Cancel), the prices' sum.
TradeDeal repairDeal(bool all, const std::vector<int>& prices);
// deal_info "spells" (camp_view.gd, GitHub #292): the staged training's experience under "camp_level_up", as a
// purchase's price under "camp_item_trade"; Accept and Cancel while something is staged. The port always stages
// training (Godot's _immediate_training is its skill reset option, which applies at once).
TradeDeal trainingDeal(int cost, bool pending);
// deal_info's last rule: outside the skills screen a deal costing more than
// the purse cannot be accepted.
void capDeal(TradeDeal& d, int money);
// --- The item constructor ("itemconstr"): the pile (_slot_rect) a ready item
// at (200, 250), the blueprint at (300, 200), a spell at (300, 300) and the
// material units four a column from (400, 100); help 13 / 14 / 15 / 16.
hud::Rect constrReadyRect();
hud::Rect constrPreviewRect();
hud::Rect constrBpRect();
hud::Rect constrSpellRect();
hud::Rect constrMatRect(int i);
constexpr int ConstrMatCells = 8, ConstrReadyHelp = 13, ConstrBpHelp = 14, ConstrMatHelp = 15, ConstrSpellHelp = 16;
// The centre: "constritem1".."constritem4" as 200 x 200 quadrants.
std::vector<Region> constrCentre(const std::string& base = "constritem");
// c_ready / c_bp / c_mat (a material name) / c_spell ("spell:<id>").
struct ConstrPile {
	std::string ready, bp, mat, spell;
	bool preferShopMaterials = false;
	// GitHub #324 item 5: the ready item is a trader's, bought with its take-apart.
	bool readyFromShop = false;
	bool empty() const { return ready.empty() && bp.empty() && mat.empty() && spell.empty(); }
	bool operator==(const ConstrPile&) const = default;
};
// _spell_fits: a blueprint and its material lie in the pile, no spell yet,
// and the spell fits the item they make (Items.can_enchant).
bool spellFits(const Database& db, const ConstrPile& c, const std::string& spell);
// _move_now from the bag or the goods: a blueprint replaces the blueprint
// (and a material that does not fit it), a fitting material the material, a
// fitting spell the spell; a bag item that can be taken apart replaces the
// whole pile. False when nothing changed.
bool constrTake(const Database& db, ConstrPile& c, const std::string& id, bool fromBag);
// _move_now on a pile cell ("cready", "cbp", "cmat", "cspell"): the ready
// item goes back, the blueprint and the material go back with the ready item,
// the spell alone. The preview (no ready item) keeps its material: a click on it
// builds (constrReadyBuilds; GitHub #131 case 4).
void constrDrop(ConstrPile& c, const std::string& cell);
// The separate preview offers a build when its blueprint and material are piled.
bool constrReadyBuilds(const ConstrPile& c);
// GitHub #324 item 4: the pile a settled deal leaves. A build keeps the made item in the ready cell (to take apart
// again); taking an item apart keeps its blueprint, material and spell (to build again). made: the deal's pieces
// as they reached the bag (UEICampSubsystem::DealReceived). Before: the pile emptied after every deal.
ConstrPile constrAfterDeal(const Database& db, bool deconstructed, const std::vector<std::string>& made);
// GitHub #324 item 6: a kept pile after another shop page, with only the parts still at hand. held(id, from) counts
// an id where the pile takes it from ("bag", "shop", "known"); a part no longer held leaves the pile.
using HeldCount = std::function<int(const std::string& id, const std::string& from)>;
void constrKeepHeld(ConstrPile& c, const HeldCount& held);
// The inspected item or assembly preview and the selected assembly inputs.
struct ConstrView {
	std::string result, bp, spell, matUnit;
	int mats = 0;
	// GitHub #324: the blueprint's material cells nothing fills yet (no material, or fewer units held), drawn as
	// needed after the filled ones.
	int needed = 0;
};
// held: the material units the bag and the trader's goods hold together (-1: not counted). A blueprint's
// material cells fill only as far as they reach; the rest stay empty (GitHub #324, item 1).
ConstrView constrView(const Database& db, const ConstrPile& c, int held = -1);
// GitHub #326: what material cell i (0..ConstrMatCells-1) of the item constructor shows. With a blueprint: the
// filled cells, then the needed ones it still lacks, then the cells the blueprint does not use. Without a
// blueprint every cell is plain (a lone material fills its first cell).
enum class ConstrCell { Plain, Filled, Needed, Unused };
ConstrCell constrCellState(const ConstrView& v, int i);
// GitHub #326: the needed cells' pulsing frame, as the original constructor's highlight: p = (cos(5 t) + 1) / 2,
// the alpha going smoothly from 130 to 240 (of 255). t: seconds.
struct ConstrPulse {
	float p = 0.0f, alpha = 0.0f;
};
ConstrPulse constrPulse(double t);
// deal_info: "camp_item_deconstr" (a ready item) or "camp_item_constr"
// (blueprint + material; acceptable unless the spell does not fit), the cost
// given; Cancel while anything lies in the pile.
// stocked: the bag and the trader's goods hold the blueprint and every material unit it takes
// (shops::constructStocked); without them the construction cannot be accepted (GitHub #131, case 2).
TradeDeal constrDeal(const Database& db, const ConstrPile& c, int cost, bool stocked = true);
// _row_accepts in the item constructor (the goods row only): a ready spell
// that fits, a blueprint or a ready item into an empty pile, a fitting
// material for the blueprint.
bool constrAccepts(const Database& db, const ConstrPile& c, const std::string& id, bool goods);
// The item constructor's rows, bag and goods: a material the pile's blueprint cannot be made of is drawn red,
// as a spell piece the spell does not take is in the spell constructor (issue 125).
bool constrMaterialRefused(const Database& db, const ConstrPile& c, const std::string& id);
// GitHub #324 item 7: the one rule for a row item the item constructor would not take now, drawn red and refused
// with the cancel sound: a material the pile cannot use (constrMaterialRefused) or a spell that does not fit (spellFits).
bool constrRefused(const Database& db, const ConstrPile& c, const std::string& id);
// The item constructor's goods filter 5 ("All items"): only made weapons and armour that come apart, as the
// original (GitHub #136; blueprints and materials have their own goods filters).
bool constrGoodsPasses(const Database& db, const std::string& id);
// _passes "constructor" (the bag's filter 0 and the goods' filter 5 there):
// blueprints, materials, items that can be taken apart and ready spells.
constexpr int ConstrBagFilter = 0, ConstrGoodsFilter = 5;
bool constrPasses(const Database& db, const std::string& id);
// bag_count in the item constructor: a spell (a bag container or one the hero
// knows, listed first) once unless piled; else the bag's copies less the
// ready item or blueprint and the material units the blueprint takes.
int constrBagLeft(const Database& db, const ConstrPile& c, const std::string& id, int inBag, int inShop = 0);
// shop_left's share: the blueprint and material units bought from the trader.
int constrGoodsUsed(const Database& db, const ConstrPile& c, const std::string& id, int inBag, int inShop = 0);
// --- The spell constructor ("spellconstr"): a ready spell's cell at
// (200, 250), the keystone's at (300, 250), the runes as the material units
// (help 19 / 20 / 21); the centre "constrspell1".."constrspell4"; the limit
// lines (210, 450) and (210, 470) with their help 26 / 27.
hud::Rect spellReadyRect();
hud::Rect spellKeyRect();
hud::Rect limitRect(bool stamina);
constexpr int SpellReadyHelp = 19, SpellKeyHelp = 20, SpellRuneHelp = 21, KnowLimitHelp = 26, StaminaLimitHelp = 27;
std::vector<Region> spellCentre();
// s_spell (a spell code), s_kind (a ready spell or a keystone), s_from
// ("bag", "shop", "known") and the runes with where each came from.
struct SpellPile {
	std::string spell, from;
	bool ready = false;
	std::vector<std::string> runes, runeFrom;
	bool empty() const { return spell.empty(); }
	// _s_item: "spell:<code>" or "keystone:<code>"; spell_preview: the
	// keystone with the runes (a ready spell itself).
	std::string item() const;
	std::string preview(const Database& db) const;
};
// GitHub #324 item 6: the spell constructor's kept pile after another shop page: without its spell or keystone it
// empties; a rune no longer held where it came from leaves.
void spellKeepHeld(SpellPile& s, const HeldCount& held);
// _spell_accepts: a ready spell only into an empty pile; a rune-less
// keystone into an empty pile within the party's limits; a rune next to a
// keystone (no ready spell) that fits it with the sums within the limits.
bool spellAccepts(const Database& db, const SpellPile& s, const std::string& id, const spells::Limits& party);
// _move_now: an accepted piece from `from` onto the pile (false otherwise);
// a pile cell's piece back ("srune": that rune, "sready" / "skey": all).
bool spellTake(const Database& db, SpellPile& s, const std::string& id, const std::string& from, const spells::Limits& party);
void spellDrop(SpellPile& s, const std::string& cell, const std::string& id);
// _s_used: the pile's pieces `id` taken from `from`.
int spellUsed(const SpellPile& s, const std::string& id, const std::string& from);
// bag_count in the spell constructor: the bag's copies (plus the hero's
// known spell for a ready spell) less the pile's.
int spellBagLeft(const SpellPile& s, const std::string& id, int inBag, bool known);
// _spell_deal / deal_info: "camp_spell_deconstr" (a ready spell) or
// "camp_spell_constr" (the build the party can learn; else no deal), the
// service plus the goods' pieces; `ok` whether the pieces are all there.
TradeDeal spellDeal(const Database& db, const SpellPile& s, const shops::Coef& rates, const spells::Limits& party, bool ok);
// _spell_deal's ok: every piece is still there where it was taken from, the trader's goods for a "shop" piece
// (shop_left) and the bag or the hero's known spell otherwise (bag_count), each count already less the pile's own
// pieces. A rune another player bought after it was staged leaves a count below zero (AUD-a9b1e0c).
bool spellStocked(const SpellPile& s, const std::function<int(const std::string&)>& bagLeft,
	const std::function<int(const std::string&)>& shopLeft);
// _draw_constr_limits' needs: the pile's summed complexity and
// max(the summed stamina, the keystone's own) (runes can lower the cost).
spells::Sums spellNeeds(const Database& db, const SpellPile& s);
// CampView._result_item in the spell constructor: "spell:" + the preview.
std::string spellResult(const Database& db, const SpellPile& s);
// deal_text's amount: "0", else "%+d" of minus the total.
std::string dealAmount(int total);
// The row texts' price line: y + 65 in the cell (_price_offset, the
// original rune layout off).
constexpr float PriceOffset = 65.0f;

// _layout: an item cell's figure, 37.5 pixels a model unit at k = 1 in the
// interface perspective at its centre (depth 400 / ItemView.K / 37.5), turned
// pi about x; worn armour is clipped to its centre +-35, others get 240.
constexpr float ItemViewK = 0.48157462f;
// With `fit` (the remake's "item_icon_fit" option, on by default) the view
// is at most 80 points and the figure is fitted into it (hud::itemFit),
// turning as CampView turns it: weapons about the diagonal (1, 1, 0) / sqrt 2,
// spell pieces and blueprints not at all, the rest about the vertical.
// Spell pieces (spells, keystones, runes) are turned pi about z instead (the
// original's 0x3008 objects; about x their cards showed mirrored). Weapons
// and other items, not blueprints, turn about their axis while hovered,
// fitted or not (ItemView._axis).
hud::ItemPlace slotPlace(const hud::Rect& slot, bool armour, const talk::Frame& frame, bool fit = false, const std::string& kind = {});
constexpr float FitCell = 80.0f;
// The camp's rest orientation of an item figure of the given bagKind.
hud::Quat campTurn(const std::string& kind);
// ItemView's enchanted pulse in the camp (not the info widgets): a weapon or
// armour piece with a spell (Items.spell_of) pulses in the colour of its spell
// prototype's subtype_id when that is 0..7 (PULSE: red, cyan, green, yellow,
// yellow, magenta, magenta, blue); -1 = none. pulseIndex is the rule,
// itemPulse looks the item up.
int pulseIndex(const std::string& kind, bool enchanted, int subtypeId);
int itemPulse(const Database& db, const std::string& id);
// ItemView._process: phase = fmod(phase + dt x 5, 2 pi) in real time, the
// colour trunc(PULSE[i] x (sin(phase) + 1) x 0.15 x 255) / 255 per channel.
float pulseStep(float phase, float dt);
Color pulseColor(int index, float phase);
// _layout's info widgets (ItemView.info, mode 9): the left / right widget's
// item (x0 0 / 600) as a figure behind its text, its view the widget's
// 200 x 300 area. ItemView.info_placement: the one-part figure's authored
// centre (variant 0, x and y) moves the point (x0 + 100, 300) by (-cx, cy) x
// 60; at depth 3 and scale 120 x K x 3 / 800 / max(max x, max y) (as a unit
// figure at depth 3 / scale); the camp's rest orientation, no turn; drawn at
// 127 / 255 (modulate). False for another figure (not drawn).
constexpr hud::Rect InfoModelRect{0, 100, 200, 300};
constexpr float InfoModelTint = 127.0f / 255.0f;
bool infoPlace(const FigModel* model, float x0, const talk::Frame& frame, const std::string& kind, hud::ItemPlace& out);

// Paperdoll camp_frame: the hero's figure on the pedestal, drawn through the
// interface camera's view of DollRect, standing at pixel (px, 440) at depth
// 6, scaled 1.2, turned by the camp angle about the view's vertical axis
// after pi / 2 about x (EI up to the screen's up, its front to the viewer);
// the original lets it show only inside the six depth-cleared rects.
constexpr hud::Rect DollRect{272, 100, 256, 400};
constexpr hud::Rect DollClip[6] = {{290, 100, 220, 400}, {272, 190, 18, 70}, {272, 340, 18, 70}, {510, 190, 18, 20},
	{510, 290, 18, 20}, {510, 390, 18, 20}};
constexpr float DollScale = 1.2f, DollDepth = 6.0f, DollY = 440.0f;
hud::CamPoint dollPoint(float px = 400.0f);
hud::Quat dollTurn(float angle);
// The camp samples the idle by the clock (timeGetTime / 1024 x 15 frames of
// 55 ms): its clip time advances this many seconds a real second.
constexpr float DollClipRate = 15.0f / 1024.0f * 55.0f;
// CL-570: the poses of the idle the doll's turning pivot is averaged over.
constexpr int DollPivotSamples = 16;
// TURN_RECTS: the pedestal's painted arrows; held, the left one turns the
// figure's front to the left (the angle grows) at TURN_SPEED rad/s. turnAt is
// +1, -1 or 0 for a point; turned is the new angle (C fmod, signed).
constexpr hud::Rect TurnRects[2] = {{300, 470, 30, 30}, {470, 470, 30, 30}};
constexpr float TurnSpeed = 2.0f;
int turnAt(float x, float y);
float turned(float angle, int dir, float dt);

// _draw_hero "weapons": the hero widget's name plate (two "campinfo" halves,
// the left one mirrored) and, with another hero to step to, its arrows; a
// click on HeroStepRects steps back (-1) or on (+1), heroStepAt.
std::vector<Region> heroPlate(bool canStep);
constexpr hud::Rect HeroStepRects[2] = {{0, 125, 30, 20}, {170, 125, 30, 20}};
int heroStepAt(float x, float y);
// The arrows' step through the camp's members (CL-351: the host's heroes and a guest's own units alike): the
// arrows show with another member to step to; the step wraps around (C %, from no current member -1 too).
// -1 for an empty list.
inline bool canStepMember(int count) { return count > 1; }
inline int stepMember(int count, int current, int dir) {
    return count <= 0 ? -1 : ((current + dir) % count + count) % count;
}
// _hero_rows "weapons": the hero's numbers in the widget's rows, 15 apart
// from y 165, label left and value right in 20..175 (font 0): "Armour:",
// each body part's best armour (natural + the layers worn there, over the
// seven damage types, "%.1f"), then with a weapon its attack, defence and
// damage (its first damage type's name), the load "%d/%d" with a red
// overload line, and the magic knowledge heading. Str(key) is texts.res
// "string <key>" (its first line); encumbrance the "perk encumbrance" title.
struct HeroInfo {
	std::array<float, 7> armour{};                        // natural, per damage type
	std::array<float, 5> knowledge{};                     // fire, lightning, acid, sense, astral (0x527eb0)
	std::array<std::vector<std::array<float, 7>>, 4> worn;  // head, torso, arms, legs layers
	bool armed = false;
	float toHit = 0, parry = 0, damageMin = 0, damageMax = 0;
	std::array<float, 7> damageTypes{};
	float load = 0, maxLoad = 0;
	// The skills screen's attributes and pools.
	float str = 0, dex = 0, intel = 0, maxHp = 0, maxMana = 0, actions = 0, totalExperience = 0;
};
// Each row's help (the hover description): title and text, or none.
struct HeroRow {
	std::string label, value;
	bool red = false;
	std::string helpTitle, helpText;
	// Numbers drawn between the help's title and text (label left, value right): a body part's armour per
	// damage type, "Armour:" then "   <type>:" "%.1f" for the first six (GitHub #132, the original's part help); an
	// attribute's effects as whole lines without a value (GitHub #371).
	std::vector<std::pair<std::string, std::string>> helpLines;
};
float partArmour(const std::array<float, 7>& natural, const std::vector<std::array<float, 7>>& layers);
// A body part's armour of one damage type: natural + the layers worn there.
float partArmourOf(const std::array<float, 7>& natural, const std::vector<std::array<float, 7>>& layers, int type);
// Perk(code): the "perk <code>" text's title (else the code) and its body.
using PerkText = std::function<std::pair<std::string, std::string>(const std::string&)>;
std::vector<HeroRow> heroRows(const HeroInfo& h, const std::function<std::string(const std::string&)>& str, const PerkText& perk);
// _hero_desc: the row under an 800 x 600 point of the hero widget, -1 for none.
// _hero_rows "spells": Strength / Dexterity / Intelligence, a blank row,
// Health / Stamina / Actions / Experience (each "%d" with its perk text as
// help), then the load and overload rows. The three attributes' help also
// shows what the attribute gives now (helpLines, GitHub #371).
std::vector<HeroRow> attributeRows(const HeroInfo& h, const std::function<std::string(const std::string&)>& str, const PerkText& perk);
int heroRowAt(float x, float y, int rows);

// _draw_skills, the skills widget at (200, 100) with immediate training (the
// remake's default skill_reset_button): the six skills (y 135..225, level
// right-aligned at x 300..340, cost on a plate at 350), the known families
// from y 330 (ten shown, their highest rank, the next rank's cost), the
// available first ranks from y 135 at x 415 (23 shown, cost plate at 550)
// and the lists' scroll arrows. A row can train when it has a command: a
// skill or a known family's next rank at a camp (atCamp: in a village, the
// hero alive and the player's own) with the experience for it, an available
// rank for the player's own hero with the experience.
struct SkillLine {
	enum Kind { Skill, Known, Available } kind = Skill;
	hud::Rect rect;       // the text rect (165 x 15)
	hud::Rect hit;        // the hit rect (175 wide for skills and known families)
	std::string code;     // the skill, the known family's highest rank or the available rank
	int level = 0;        // a skill's level, a known family's rank
	bool plate = false;   // the cost and its plate are shown
	int64_t cost = 0;
	bool affordable = false;
	std::string command;  // "train" / "perk", "" when the row cannot train
	std::string target;   // the skill or the rank to learn
	// Right-click unlearning (immediate training at a camp): the skill or the
	// known rank it lowers and the experience it returns; a row without a
	// cost plate then shows the plate with "-".
	bool removable = false, minus = false;
	double refund = 0;
};
struct SkillArrow {
	hud::Rect dest, uv;
	bool known = true;  // the known families' list, else the available one
	int dir = 0;
};
struct SkillsView {
	std::vector<SkillLine> lines;
	std::vector<SkillArrow> arrows;
	int knownScroll = 0, availScroll = 0, knownCount = 0, availCount = 0;
};
// attributes: the hero's Strength, Dexterity and Intelligence; a first rank whose floors it misses is not offered
// (PAR-8a7f111, Perks::available).
// CampView._perk_desc's prices: each rank of the family priced against the ranks of the training the skill rows show
// (the pending preview while choices wait for Accept, AUD-1913529). PAR-0bd7aaa: they were priced from the live
// hero's ranks, so a staged rank and the ones after it disagreed with the rows' plates and the Accept total.
inline std::vector<int64_t> perkDescCosts(training::Perks& perks, const play::Training& shown, const std::string& fam) {
	std::vector<int64_t> out;
	for (const training::Perks::Rank& r : perks.ranks(fam)) out.push_back(perks.cost(shown.perks, r.code));
	return out;
}
SkillsView skillsView(training::Perks& perks, const play::Training& t, float exp, bool atCamp, bool mine, int knownScroll, int availScroll,
	const std::array<float, 3>* attributes = nullptr);
constexpr hud::Rect CostPlateUv{124, 138, 40, 15};
// The lists' wheel areas (touch_scroll): known 210,320 180 x 170, available 410,125 180 x 365.
int skillListAt(float x, float y);  // 1 known, 2 available, 0 none
// A skill or known row's right-click area: its cost plate (350, y) 40 x 15.
hud::Rect unlearnArea(const SkillLine& l);
// _draw_refund: "Reset skills..." (20,355) 160 x 28 on the stretched cost
// plate, its text inset (2,6) and 4 x 8 smaller, lit when the hero (the
// player's own, alive, at a camp) can take a partial or a full reset; the help
// is an English RemakeText key.
// GitHub #200: above the experience line (y 410), where it stood before GitHub #87 moved it to (20,462) in place of
// accept and cancel; the skills screen shows those again, and the button covered both.
struct RefundButton {
	hud::Rect rect{20, 355, 160, 28};
	bool enabled = false;
	std::string help;
};
RefundButton refundButton(training::Perks& p, const play::Training& t, float exp, const play::Training* baseline,
	bool mine, bool dead, bool atCamp);
// TrainingResetDialog (training_reset_dialog.gd on SettingsDialog): its rows
// top to bottom, all centred: the gold title, a muted note, then each choice's
// button and description; a choice that cannot run (its reason not "") is
// disabled and its reason follows as a muted note. Actions: 0 restores the
// starting skills, 1 is the full reset, 2 cancels. The first enabled choice
// takes the focus.
struct DialogRow {
	enum Kind { Title, Label, Note, Button } kind = Label;
	std::string text;  // an English RemakeText key
	int action = -1;
	bool enabled = true;
};
std::vector<DialogRow> resetDialogRows(const std::string& partialReason, const std::string& fullReason);
int resetDialogFocus(const std::vector<DialogRow>& rows);  // the focused row's index
// UiScale.dialog over the safe rect (the window less 16 pixels a side):
// 1248 x 768 at 1, clamped to 1..3.
float dialogScale(float w, float h);
// SettingsDialog in dialog units: 660 wide at most (the safe width / scale),
// 24 padding, rows 16 apart, buttons 46 tall, text 22 px, the title 24 px.
constexpr float DialogWidth = 660, DialogPad = 24, DialogGap = 16, DialogButton = 46, DialogFont = 22, DialogTitleFont = 24;
constexpr float HeroRowsTop = 165, HeroRowStep = 15, HeroRowLeft = 20, HeroRowRight = 175, HeroRowRightSkills = 180;

// The help ids ("camphelp <id>"): BUTTON_HELP for a side button, and
// _area_help for an empty cell: a weapon cell 2, a belt cell 3, an armour
// slot 4 + its type, a bag cell 22. -1 for none.
int buttonHelp(const std::string& id);
int topHelp(int cell);
int armorHelp(int slot);
constexpr int BagHelp = 22;
// _draw_help / _draw_item_info's right widget: the title (white, centred,
// two lines) at 615,110 and the text (16 lines) from 140, 170 wide.
constexpr float InfoLeft = 615, InfoWidth = 170, InfoTop = 110, InfoTextTop = 140, InfoBottom = 400;
// _draw_item_info's line budget below y (the rows and gap drawn), h a font
// line in 800 x 600 units: the trailing rows first, then a spell's rune line
// (its wrapped lines, at most three), then the description's lines (at most
// `lines`) until y 400.
struct InfoBudget {
	int tail = 0, wrap = 0, desc = 0;
};
InfoBudget infoBudget(float y, float h, int tail, int lines, int wrap = 0);

// The dressing screen's cells (_process "weapons"): the weapon cells from the
// left, the belt (quick items) from the right cell leftwards, the armour by
// its type; "" for an empty cell.
struct Dressing {
	std::string top[TopCells];
	std::string armor[ArmorSlots];
};
Dressing dress(const Database& db, const std::vector<std::string>& weaponCells, const std::vector<std::string>& quick,
	const std::vector<std::string>& armors);
// armors.db type_id of an armour item, -1 for anything else.
int armorType(const Database& db, const std::string& id);

// _press in the dressing screen (and _press_accepts): from the bag a weapon
// is put on (a fifth refused), armour put on (the worn piece of its slot to
// the bag), a quick item onto the belt (a full belt refuses); no broken weapon
// or armour; from the hero a weapon or armour comes off, a belt item back.
enum class Press { Refuse, Equip, GiveQuick, Unequip, TakeQuick, Full };
Press press(const std::string& kind, bool fromBag, bool broken, bool belt, int weapons, int quick);
// Camp._press's sounds for a press kind: put_on for a piece going on (a full list's too), put_off for one coming
// off, and a second put_off when an armour piece replaces the worn one of its slot (CL-349: the host and a guest's
// screen both play these).
// HeroEquipPanel::RightDown (camp_view.gd select_weapon): a right press on top cell `cell` below 4 and below the hero's
// weapon count makes that weapon the active one, with change.wav (PAR-130178b).
inline bool weaponCellSelects(int cell, int weapons) { return cell >= 0 && cell < 4 && cell < weapons; }
constexpr const char* WeaponSelectSound = "buttons\\camp\\change.wav";

inline std::vector<const char*> pressSounds(Press p, bool replacesWorn) {
    switch (p) {
    case Press::Refuse: return {"buttons\\messbox\\cancel.wav"};
    case Press::Equip: return replacesWorn ? std::vector<const char*>{"buttons\\camp\\put_on.wav", "buttons\\camp\\put_off.wav"}
                                           : std::vector<const char*>{"buttons\\camp\\put_on.wav"};
    case Press::Full: case Press::GiveQuick: return {"buttons\\camp\\put_on.wav"};
    case Press::Unequip: case Press::TakeQuick: return {"buttons\\camp\\put_off.wav"};
    }
    return {};
}
constexpr int BeltSlots = 4;
// Camp._press_spell: a spell from the bag the hero cannot use is refused, the eight hands full (the original's eight
// spell objects, case 0x3008) keep it in the bag, else it is learnt; a known spell goes back to the bag. Its sound:
// cancel for a refusal, put_on for a spell from the bag (a full hand too), put_off for one unlearnt (CL-348: the host
// and a guest's screen both press through these, and BagSpellRefused asks the same rule).
constexpr int SpellHands = 8;
enum class SpellPress { Refuse, Learn, Full, Unlearn };
inline SpellPress spellPress(bool fromBag, bool usable, int known) {
    if (!fromBag) return SpellPress::Unlearn;
    if (!usable) return SpellPress::Refuse;
    return known >= SpellHands ? SpellPress::Full : SpellPress::Learn;
}
inline const char* spellPressSound(SpellPress p) {
    switch (p) {
    case SpellPress::Refuse: return "buttons\\messbox\\cancel.wav";
    case SpellPress::Learn: case SpellPress::Full: return "buttons\\camp\\put_on.wav";
    case SpellPress::Unlearn: return "buttons\\camp\\put_off.wav";
    }
    return "";
}

// Session "unequip" of carried weapon wi (weapons: the active one first;
// slots: the weapon bar's cells): it leaves both lists; when it was the active
// one, the cell now at its place (clamped to the last) becomes active. Returns
// the remaining weapons as indices into the old list, in their new order.
std::vector<int> unequipWeapon(const std::vector<std::string>& weapons, std::vector<std::string>& slots, int wi);

// _fpx: font fi (0, 1, 2: 10.4, 11.2, 14.4 pt) truncated to tenths of a
// point at the frame's scale, then to pixels at 96 DPI (6 at least).
int fontPx(int fi, float k);

// Items.with_wear / wear: an item's durability lost after "@" ("<id>@<lost>",
// to 0.001; no mark when nothing is lost) and back. A spent charge ("~<spent>")
// stays on the item: "<id>@<lost>~<spent>", "<id>@0~<spent>" with no wear.
std::string withWear(const std::string& id, float lost);
// Worn as withWear stores it (three decimals): what the repair quote and its settlement both take (AUD-661b457).
bool wornForRepair(float lost);
float wearOf(const std::string& id);
std::string unworn(const std::string& id);
// Session.find_item: the same string, else the same item whatever its wear and
// charge (case-insensitive); -1 for none.
int findEntry(const std::vector<std::string>& list, const std::string& item);
// The worn entry a camp cell shows (AUD-7c914c6): each item packed with its own wear (withWear), then findEntry, so
// of two copies the one with this wear is found, and a copy of any wear when none matches exactly.
int findWorn(const std::vector<std::string>& items, const std::vector<float>& wear, const std::string& pressed);

// CL-505: camp_view.gd trade_result / repair_result / constr_result, the one settlement every seat runs: a settled
// deal plays buy.wav and clears its pile; a refused one keeps the pile for correction and plays nothing.
inline const char* dealSettledSound(bool settled) { return settled ? "buttons\\camp\\buy.wav" : ""; }

}  // namespace camp
}  // namespace ei
