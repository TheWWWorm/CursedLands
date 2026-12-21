#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SLeafWidget.h"
#include "EIFormats_camp.h"
#include "EIFormats_playerswap.h"
#include "EITutorial.h"
#include "EIPadPanel.h"

class UEICampSubsystem;
class UTexture2D;
struct FEICharacterView;

// CampView's dressing mode as a Slate leaf widget over the viewport: the
// textures.res regions (ei::camp), the item figures through AEIPortraits item
// cells (render targets drawn by their M_EIPortrait material), the texts in
// the interface font. Clicks go to UEICampSubsystem::Press; the bag row
// scrolls with its end caps and the wheel.
class SEICampScreen : public SLeafWidget, public IEIPadPanel
{
public:
	SLATE_BEGIN_ARGS(SEICampScreen) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&);
	// Esc, and the fixed inventory shortcut B while no remapped action owns B (FieldFixedKeys, the field's rule;
	// PAR-429098b: B closed the camp even when the player had given it to a spell or gait key).
	static bool ClosesOn(const FKey& Key);
	// CampView.mode: "weapons" (the dressing screen) or "spells" (the skills
	// screen); set_mode (the bag's filter starts on spell goods there unless
	// the player chose one).
	FString Mode = TEXT("weapons");
	void SetMode(const FString& M);
	bool IsSkills() const { return Mode == TEXT("spells"); }
	// The hero screens (dressing, skills) against the trader's screens.
	bool IsHeroMode() const { return Mode == TEXT("weapons") || IsSkills(); }
	// CampView.trading(): the item or spell trade with the open record
	// (UEICampSubsystem::ShopId); spell_shop(): the spell trade.
	bool IsTrade() const { return Mode == TEXT("itemtrade") || Mode == TEXT("spelltrade"); }
	bool IsSpellShop() const { return Mode == TEXT("spelltrade"); }
	// The trader's repair screen: the item goods row, the bag, a 16-cell pile.
	bool IsRepair() const { return Mode == TEXT("repair"); }
	// CampView "swap" (PlayerSwap, the original multiplayer game's screen 9):
	// the bag, the partner's offer (the buy pile, no presses) and this
	// player's offer (the sell pile), the money field in the left widget;
	// the check mark agrees, the cross takes it back, Exit withdraws the offer.
	bool IsSwap() const { return Mode == TEXT("swap"); }
	FString SwapMoney;
	double SwapSentAt = -10.0;
	int32 SwapSends = 0;
	// swap_open: both piles from the host's table, the field empty.
	void SwapOpen();
	// _swap_sync (every frame): the partner's pile as the host has it; this
	// player's pile and money too once unchanged here for 0.75 s.
	void SwapSync();
	int64 SwapMoneyValue() const;
	void SwapPublish();
	void SwapSide(const std::string& Side);
	// swap_type: digits and Backspace edit the field; true when used.
	bool SwapType(TCHAR Char, bool bBackspace);
	const ei::swap::Offer* SwapMine() const;
	const ei::swap::Offer* SwapPartner() const;
	// The trader's item constructor: the item goods row, the bag (the hero's
	// spells first), the pile (c_ready, c_bp, c_mat, c_spell) as _content
	// shows it (the result, its blueprint, spell and material units) and the
	// result's info in the left widget (_result_item).
	bool IsConstr() const { return Mode == TEXT("itemconstr"); }
	ei::camp::ConstrPile Constr;
	ei::camp::ConstrView ConstrShown;
	FString ResultId;
	ei::play::ItemText ResultInfo;
	// The constructor's cell under an 800 x 600 point ("cready", "cbp",
	// "cspell", "cmat"; empty for none), what it shows and its area help.
	FString ConstrCellAt(float X, float Y, FString& Item, int32& Help) const;
	// The spell constructor: the spell goods row (spell_shop), the bag (the
	// hero's spells first), the pile (a ready spell or a keystone and runes)
	// with the party's limits, and the spell it makes in the left widget.
	bool IsSpellConstr() const { return Mode == TEXT("spellconstr"); }
	// spell_shop(): the goods row's spell set (the spell trade and constructor).
	bool SpellGoods() const { return IsSpellShop() || IsSpellConstr(); }
	ei::camp::SpellPile Spell;
	// The pile's cell under an 800 x 600 point ("sready", "skey", "srune"),
	// what it shows and its help; a limit line's help with no cell.
	FString SpellCellAt(float X, float Y, FString& Item, int32& Help) const;
	// _s_limits: the party's limits for the pile's school, or (an empty pile)
	// for the school of the piece offered.
	ei::spells::Limits SpellLimits() const;
	ei::spells::Limits SpellLimitsFor(const FString& Item) const;
	bool ShowsGoods() const { return IsTrade() || IsRepair() || IsConstr() || IsSpellConstr(); }
	// _passes with the screen's filter set (_filter_set 500): filter F's
	// kind for the item; bag_items: the bag row's items in order (the item
	// constructor's hero spells first; the trader's screens only tradeable
	// items not all piled).
	bool BagPasses(const ei::Database& Db, const FString& Item, int32 F) const;
	TArray<FString> BagList() const;
	// side_buttons: the dressing screen's without a trader, else the trader's.
	std::vector<std::string> Sides() const;
	// The trader's goods row (shop_items through its own filter and scroll,
	// one per goods set: items, spells), the buy and sell piles (their cells
	// _unique) and the record's prices (Items.deal_price with Shops.coef).
	FString Goods[ei::camp::BagCells];
	int32 GoodsCounts[ei::camp::BagCells] = {};
	TArray<FString> ShownGoods;
	int32 GoodsFilter[2] = {ei::camp::AllFilter, ei::camp::AllFilter}, GoodsScroll[2] = {}, GoodsScrolls[2][6] = {}, GoodsTotal = 0;
	TArray<FString> BuyPile, SellPile;
	FString BuyCells[ei::camp::PileCells], SellCells[ei::camp::PileCells];
	// repair_pile: worn bag items, one a cell ("rep<i>").
	TArray<FString> RepairPile;
	// The deal's repair price (Items.Deal Repair with Shops.coef).
	int32 RepairPrice(const FString& Item) const;
	// _move: a goods cell ("shop") onto the buy pile, a bag cell ("bag") onto
	// the sell pile (put_on.wav), a pile's cell ("buy" / "sell") back
	// (put_off.wav); refused (the screen does not take it, none left, the
	// pile full) with cancel.wav. The repair and constructor piles move
	// silently ("rep", "cready", "cbp", "cmat", "cspell" take back). On the
	// trade screens bWhole (Shift) moves the whole stack (ei::camp::stackCount).
	void Move(const FString& Item, const FString& Where, bool bWhole = false);
	int32 PileMoves = 0, PileRefusals = 0;
	int32 RefusalSounds = 0;
	int32 PilesKept = 0;  // GitHub #324: page changes that kept the constructors' piles (smoke)  // GitHub #324: the item constructor's refused row clicks that played the cancel sound
	int32 ReadyBuilds = 0;  // GitHub #131 case 4: builds taken by a click on the preview
	// _transfer_available: a goods ("shop") or bag ("bag") copy the trade
	// screen's pile would take now.
	bool TransferAvailable(const FString& Item, const FString& Where) const;
	// Held presses (scroll_repeat.gd, _transfer_hold), polled as the remake
	// does: a row or skill-list arrow keeps scrolling its list ("bag", "shop",
	// "known", "avail"; Shift held: to its end), a goods or bag cell on a
	// trade screen keeps moving copies; both stop when the left button is up,
	// a transfer also when the mode or trader changes or nothing is left.
	// bSmokeHeld / bSmokeShift stand for the button and Shift in the smoke.
	ei::camp::ScrollRepeat Repeat;
	FString RepeatList;
	// The bag and goods rows slide as the original's (GitHub #193): a held arrow drives the glide, Scroll and
	// GoodsScroll follow its whole cell, and the row is drawn a fraction of a cell further with the next item
	// coming in (BagNext, GoodsNext). Skill lists keep the remake's whole-row repeat.
	ei::camp::RowGlide BagGlide, GoodsGlide[2];
	int32 WheelGlides = 0;
	FString BagNext, GoodsNext;
	int32 BagNextCount = 0, GoodsNextCount = 0;
	float BagFrac = 0.0f, GoodsFrac = 0.0f;
	// Smoke: the fractional positions seen while a held arrow slid the row.
	int32 GlideFrames = 0;
	// Smoke (-EIPlayCampStale, GitHub #197): the next ticks see a minimised window (size 0) while the figures'
	// materials are released and collected; the paint skips what is gone (StaleSkips) instead of reading it.
	void SmokeDropFigures(int32 Frames);
	int32 SmokeMinimisedFrames = 0;
	mutable int32 StaleSkips = 0;
	float GlideMaxFrac = 0.0f;
	ei::camp::TransferHold Hold;
	FString HoldItem, HoldWhere, HoldMode;
	int32 HoldShop = 0, HoldMoves = 0, EdgeScrolls = 0;
	bool bSmokeHeld = false, bSmokeShift = false;
	// _start_transfer_hold after a plain press of a goods / bag cell; true when it began.
	bool StartHold(const FString& Item, const FString& Where, bool bShift);
	void ScrollList(const FString& Which, int32 Delta, bool bEdge);
	void BeginScroll(const FString& Which, int32 Delta, bool bEdge);
	void StopHolds();
	// bag_count / shop_left: what is left beside the piles.
	int32 BagLeft(const FString& Item) const;
	int32 GoodsStock(const FString& Item) const;
	int32 GoodsLeft(const FString& Item) const;
	// GoodsLeft with the item's stock already read (AUD-033e72d: the screen's tick reads the stock list once).
	int32 GoodsLeftOf(const FString& Item, int32 Stock) const;
	mutable int32 StockReads = 0;  // AUD-033e72d: shop stock lists built (one per tick, not one per row)
	int32 Price(const FString& Item, bool bBuy) const;
	mutable int32 PriceLookups = 0;  // AUD-4d8604f: Price calls (a quote prices each item of a pile once)
	ei::camp::TradeDeal Deal() const;
	// _on_yes: the piles settled (Session._trade_apply; buy.wav and the piles
	// emptied, else the offer stays), the repair pile or, in the dressing
	// screen with an item trader, the hero's worn gear repaired
	// (Session._repair_apply, buy.wav), the constructor's item built or taken
	// apart (buy.wav; the pile goes back either way); _on_cancel: the piles
	// emptied.
	void Accept();
	// A co-op guest's deal settled by the host: the pile clears with buy.wav, a refusal keeps it to correct.
	void GuestSettled(uint8 Kind, bool bDone, const FString& Op, const TArray<FString>& Made);
	void SettledSound(bool bSettled);  // CL-505: ei::camp::dealSettledSound, every seat
	int32 DealsSettled = 0, DealsRefused = 0;
	void CancelDeal();
	void ClearPiles();
	// GitHub #324 item 6: the buy, sell and repair piles only; the constructors keep theirs across pages.
	void ClearTradePiles();
	// GitHub #324 item 6: the kept constructor piles lose the parts no longer at hand.
	void KeepHeldPiles();
	// The left widget's mode help (MODE_HELP, "camphelp <id>").
	FString ModeHelpTitle, ModeHelpText;
	bool bFilterChosen = false;
	// The skills widget as laid out (_draw_skills), its lists' scrolls, the
	// hovered row and a held skill row repeating (_hold_cmd, -0.5 s first).
	ei::camp::SkillsView Skills;
	int32 KnownScroll = 0, AvailScroll = 0, HoverSkill = -1, SkillPresses = 0;
	FString HoldSkill;
	float HoldT = 0.0f;
	// The held command: raising a skill (left button) or, held with the right
	// button on a cost plate, unlearning a skill level or the family's highest
	// rank (_hold_cmd "untrain" / "unperk").
	bool bHoldUnlearn = false, bHoldPerk = false;
	// "Reset skills..." (_draw_refund) as laid out, and whether it is hovered.
	ei::camp::RefundButton Refund;
	bool bShowRefund = false, bHoverRefund = false;
	// A right-click at an 800 x 600 point (also the smoke's): unlearns the
	// skill or ability whose cost plate it is on; true when it began.
	bool UnlearnAt(float X, float Y);
	bool SelectCellAt(float X, float Y);  // a right press on a weapon cell (PAR-130178b)
	int32 Unlearns = 0;
	// The skills screen previews these choices until Accept.
	struct FPendingTrain
	{
		bool bPerk = false;
		bool bUnlearn = false;
		FString Target;
	};
	// One preview per character for the lifetime of this camp visit. The
	// character snapshot identifies a local actor or a guest entity and epoch.
	struct FTrainingDraft
	{
		TSharedPtr<FEICharacterView> Unit;
		TArray<FPendingTrain> Choices;
		ei::play::Training Preview;
		float Experience = 0.0f;
	};
	TArray<FTrainingDraft> PendingTraining;
	int32 DraftIndex(const FEICharacterView* Unit) const;
	const FTrainingDraft* DraftFor(const FEICharacterView* Unit) const;
	bool StageTraining(const FEICharacterView& Unit, bool bPerk, bool bUnlearn, const FString& Target);
	bool ApplyTrainingChoice(const FPendingTrain& Choice, ei::play::Training& Training, float& Experience) const;
	void DropTraining(const FEICharacterView* Unit = nullptr);
	// TrainingResetDialog over the screen: its rows, the focused and the
	// hovered row; a choice (0 restore, 1 full reset, 2 cancel) closes it.
	bool bResetDialog = false;
	std::vector<ei::camp::DialogRow> DialogRows;
	int32 DialogFocus = -1, DialogHover = -1, ResetChoices = 0;
	void OpenResetDialog();
	void ChooseReset(int32 Action);
	// The dialog's rows laid out in window pixels (LayoutResetDialog).
	struct FDialogLine
	{
		FSlateRect Box;
		TArray<FString> Lines;
		float FontPx = 0.0f, LineH = 0.0f;
	};
	TArray<FDialogLine> DialogLayout;
	FSlateRect DialogSurface;
	float DialogK = 1.0f;
	// A skill row: the skill name, "+" a known family's next rank cost, ...
	// as drawn: label, level and cost texts.
	TArray<FString> SkillLabels;
	// The right widget's description of the hovered skill or ability
	// (_draw_skill_desc / _draw_perk_desc).
	struct FRankText
	{
		FString Title, Effect, Cost;
		bool bKnown = false;
	};
	FString DescTitle, DescBody;
	TArray<FString> DescNumbers;
	TArray<FRankText> DescRanks;
	bool bPerkDesc = false, bPlainDesc = false;
	// _draw_unlearn_help: the hovered row's right-click line in the left widget.
	FString DescUnlearn;
	void SetOwner(UEICampSubsystem* InOwner) { Owner = InOwner; }
	void SetShown(bool bOn);
	// CampView.pad_targets: the cells, the side buttons, the filters and the row arrows on show, so the D-pad moves
	// between them and A clicks as the mouse does.
	virtual bool PadActive() const override { return GetVisibility().IsVisible(); }
	virtual void PadTargets(TArray<FBox2D>& Out) const override;
	mutable FGeometry PaintGeometry;
	// CampView.screen_tutorial: the page's first-visit hint (CampView.TUTORIALS),
	// on opening and on a page change; the tutorial key forces it.
	mutable FEIScreenHint Hint;
	void ScreenTutorial(bool bForced);
	// Every frame while shown: the hero's cells, the bag row and the figures,
	// the hero's figure turned while an arrow is held (Dt game seconds).
	void TickScreen(const FVector2D& ViewportSize, float Dt);

	// The cells shown now (smoke): top row, armour, bag row.
	FString Top[ei::camp::TopCells];
	FString Armor[ei::camp::ArmorSlots];
	FString Bag[ei::camp::BagCells];
	int32 BagCounts[ei::camp::BagCells] = {};
	int32 Scroll = 0, BagTotal = 0, Figures = 0, Clicks = 0, Scrolls = 0;
	int32 RedRows = 0;  // the bag's and the goods' cells drawn red in the last build (smoke)
	TArray<FString> RedItems;  // the items of those cells (smoke, GitHub #122)
	// The bag's filter (ei::camp::BagFilters, "all" by default) and each
	// filter's own scroll (_bag_scrolls); the bag's items it shows, in order.
	int32 Filter = ei::camp::AllFilter, FilterChanges = 0;
	int32 BagScrolls[6] = {};
	TArray<FString> ShownBag;
	// reset_filters (the screen opening); _set_bag_filter.
	void ResetFilters();
	void SetFilter(int32 F);
	// _bag_received: an item put into the bag switches the filter to one that
	// shows it (option switch_filters, on by default) and scrolls to its cell.
	void Received(const FString& Item);
	int32 FiltersKept = 0;  // arrivals that kept the filter (switch_filters off)
	// _shop_received: an item coming into the trader's goods (a sale, or a
	// bought piece put back) switches its goods row (items or spells, shown
	// or not) to the first filter that shows it (switch_filters) and scrolls
	// the row to it.
	void ShopReceived(const FString& Item);
	int32 ShopArrivals = 0, ShopSwitches = 0;
	// _rows_returned for the piles let go (the deal cancelled, the page
	// changed): the pieces back in the goods row and the bag.
	void ReturnPiles();
	static constexpr int32 CellBase = 400;  // AEIPortraits item cells
	// A click at an 800 x 600 point (also the smoke's); true when it pressed a
	// turn arrow, which then turns the figure until ReleaseTurn.
	// With Shift a trade cell moves its whole stack and an arrow scrolls to
	// the list's end; true also when a held arrow or transfer began.
	bool ClickAt(float X, float Y, bool bShift = false);
	void ReleaseTurn() { TurnDir = 0; }
	// The hero's figure (Paperdoll camp_angle, kept while the screen lives) and
	// the arrow held (+1 left, -1 right, 0 none).
	float Angle = 0.0f;
	// The hero widget (_draw_hero): the hero's name, whether its arrows show,
	// and its rows (ei::camp::heroRows) as drawn.
	FString HeroName;
	bool bCanStepHero = false;
	TArray<ei::camp::HeroRow> HeroRows;
	// _update_hover at an 800 x 600 point (also the smoke's): the item under
	// it, else an empty cell's or a side button's help id, else a hero row.
	void UpdateHover(float X, float Y);
	FString HoverItem, SelectedId;  // _hover_item, selected_id (the last pressed item)
	bool bPointerHover = true;      // the smoke drives the hover itself
	int32 HoverHelp = -1, HoverRow = -1;
	// The right widget as drawn (_info_ids / _draw_side): an item's text, else
	// a help or hero row's title and text.
	FString InfoId;
	ei::play::ItemText Info;
	// The hovered cell's turn (ItemView's spin) per item cell, reset when the
	// cell's item changes, and the info widgets' figures (left, right) as
	// drawn, "" for none (item cells InfoCell and InfoCell + 1).
	// An enchanted weapon or armour cell also pulses (ItemView._pulse /
	// _phase, ei::camp::itemPulse; -1 none), its phase kept with the item.
	struct FSpin
	{
		FString Item;
		ei::hud::ItemSpin S;
		int32 Pulse = -1;
		float Phase = 0.0f;
	};
	TMap<int32, FSpin> Spins;
	// Smoke: the cells pulsing in the last tick and "<item> <index> <r,g,b>".
	int32 PulseCells = 0;
	int32 RuneGlyphs = 0;  // GitHub #239: rune glyphs over the shown spells
	TArray<FString> PulseLog;
	// Smoke (-EIPlayCampPulse=<phase>): every pulse held at that phase; < 0 runs.
	float SmokePulsePhase = -1.0f;
	FString InfoModels[2];
	// Item cells: 0..61 the screen's, 62 / 63 the bag's and goods' sliding-in cell, InfoCell and InfoCell + 1 the info's.
	static constexpr int32 BagNextCell = 62, GoodsNextCell = 63, InfoCell = 64;
	// Ctrl held (or the smoke's): an enchanted item's info is its spell's.
	bool bCtrlView = false, bSmokeCtrl = false;
	FString HelpTitle, HelpText;
	// A body part row's per-type armour lines (label, value) between them (GitHub #132).
	TArray<TPair<FString, FString>> HelpLines;
	int32 TurnDir = 0, TurnPresses = 0;
	bool bDoll = false;
	// GameData.TipLayer over the screen (_get_tooltip): the pointer in 800 x
	// 600 points (the smoke's own while bPointerHover is off), the tip's
	// timer, the tip shown and the pointer in pixels where it was laid out.
	void PointAt(float X, float Y) { Pointer = FVector2f(X, Y); }
	FString TipFor(float X, float Y);
	ei::hud::TipTimer Tip;
	double TipPressSeen = 0.0;
	FString TipText;
	FVector2f Pointer = FVector2f(-1e6f, -1e6f), TipAnchor = FVector2f::ZeroVector;

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonUp(const FGeometry& G, const FPointerEvent& E) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& E) override { TurnDir = 0; }
	virtual FReply OnMouseWheel(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;
	virtual FReply OnKeyChar(const FGeometry& G, const FCharacterEvent& E) override;

private:
	struct FView
	{
		FSlateBrush Brush;
		ei::hud::Rect Pixels;
		FLinearColor Tint = FLinearColor::White;
		int32 Clip = 0;  // 1 the bag row, 2 the goods row: drawn inside the row's cells
		// GitHub #239: the spell's installed runes (modifiers2 glyphs) and where they go, 800 x 600.
		TArray<int32> Runes;
		std::vector<ei::hud::Rect> RuneCells;
		// The brush's material, watched: AEIPortraits alone holds it, and a tick skipped while the window is
		// minimised (Alt+Tab) can leave a brush whose material was released and collected (GitHub #197).
		TWeakObjectPtr<UObject> Live;
	};
	TWeakObjectPtr<UEICampSubsystem> Owner;
	TArray<FView> Views;
	FSlateBrush DollBrush;
	TWeakObjectPtr<UObject> DollLive;  // as FView::Live (GitHub #197)
	ei::talk::Frame Frame;
	mutable TMap<FString, FSlateBrush> Brushes;
	const FSlateBrush* BrushFor(const FString& Texture) const;
	FVector2f To800(const FGeometry& G, const FPointerEvent& E) const;
	TUniquePtr<ei::training::Perks> PerkPrices;
	const ei::Database* PerkDb = nullptr;
	// A skills row pressed (perk.wav, then its training), an arrow (one step).
	bool PressSkill(float X, float Y);
	void TrainRow(const ei::camp::SkillLine& L);
	void LayoutResetDialog(const FVector2D& ViewportSize);
	int32 DialogRowAt(const FVector2f& Pixel) const;
	void MoveDialogFocus(int32 Dir);
	void ScrollSkills(bool bKnown, int32 Delta, bool bEdge = false);
	void ScrollBy(int32 Delta, bool bEdge = false);
	// GitHub #278: a wheel notch over the bag or the goods glides a cell, as the arrows (RowGlide::nudge).
	void WheelGlide(bool bBag, int32 Delta);
	void ScrollGoods(int32 Delta, bool bEdge = false);
	bool bClickShift = false;  // the press's Shift, for PressSkill's arrows
	void SetGoodsFilter(int32 F);
};
