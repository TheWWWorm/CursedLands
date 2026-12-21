#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EIFormats_camp.h"
#include "EIFormats_coopguest.h"
#include "EICamp.generated.h"

class AEIUnit;
struct FEICharacterView;
class SEICampScreen;
class UTexture2D;

// The camp screen (ui/camp_view.gd CampView in ui/inventory_panel.gd's
// InventoryPanel), its dressing mode ("weapons") so far: B opens it over the
// whole window (GameHUD.toggle_inventory), Esc, B or Exit close it. The
// original's 800 x 600 layout in the window's fitted frame (SEICampScreen):
// the "campinfo" stone, the top row's four weapon and four belt cells, the
// paperdoll panel with the seven armour slots, the party bag's row with its
// end caps and filter icons, the purse and the mode's title. Each item is its
// inventory figure (AEIPortraits item cells). A click on a bag item puts it on
// (a weapon, armour replacing the piece of its slot, a quick item onto the
// belt), on a worn one takes it off, in a village only (Session.camp_available);
// elsewhere the click is refused. Items keep their wear in the bag as
// "<id>@<lost>" (Items.with_wear).
// The hero stands on the pedestal as its own figure (AEIPortraits::Doll),
// idling; the painted arrows below turn it while held.
// The left widget shows the hero's name plate (with arrows stepping through
// the party's heroes) and its rows: armour per body part, the weapon's
// attack, defence and damage, the load (ei::camp::heroRows).
// The right widget describes the hovered (else the last pressed) item, or a
// button's, empty cell's or hero row's help; the bag row's filters choose
// what it shows; tooltips show once the pointer rests (SEICampScreen).
// The skills screen (mode "spells") shows the attributes, the skills and
// abilities with their prices; a click trains at once (AEIUnit::Train).
// Not ported yet: the info widget's item model, the spell tables' parts of
// item info, the heroes' spells (the skills screen's top row), unlearning
// and the skills reset, the trader's modes (trade, repair, the item and
// spell constructors), the gamepad and touch input.
UCLASS()
class CURSEDLANDSUE_API UEICampSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UEICampSubsystem* Get(const UObject* WorldContext);
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEICampSubsystem, STATGROUP_Tickables); }
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual void Deinitialize() override;

	// The host runs a guest's order on that guest's hero and trader, its own
	// screen and sounds untouched (Session.apply_command).
	struct FActing
	{
		FActing(UEICampSubsystem& InCamp, AEIUnit* Unit, int32 Shop);
		~FActing();
		UEICampSubsystem& Camp;
		int32 SavedShop;
	};
	// Session.open_shop without a screen: the record restocked, "constr.current" set.
	bool PrepareShop(int32 Id);
	// The camp screen on a prepared trader (Session.open_shop's screen part): the host's OpenShop after
	// PrepareShop, and a guest's "shop" event on the trader the host just prepared (CL-399: one step for both).
	bool PresentShop(int32 Id);
	// InventoryPanel.open_swap (a pairing with another player); TickSwap the
	// per-frame part: the trading flag, the swap screen opened or closed with
	// the pairing, the base strip (EIBaseStrip.h) shown in a village.
	void OpenSwap();
	void TickSwap();
	void HideStrip();
	bool StripShown() const;
	int32 SwapOpens = 0;
	TSharedPtr<class SEIBaseStrip> Strip;
	// MpCampHost (the network character screen's View): the camp on a stand-in hero
	// and party state outside any game. It stays the only hero, the camp is always
	// available, and Closed runs once when the screen closes, after which the
	// stand-ins are the caller's again.
	void OpenStandIn(AEIUnit* Hero, class AEIPlayGameState* State, TFunction<void()> Closed);
	bool IsStandIn() const { return StandInHero.IsValid(); }
	int32 StandInOpens = 0, StandInCloses = 0;
	// The party state the camp works on: the stand-in's, else the world's.
	class AEIPlayGameState* PlayState() const;
	void Toggle();
	void Open();
	void Close();
	bool IsOpen() const;
	// InventoryPanel._hero: the hero stepped to, else the first selected party
	// unit, else the party's first.
	AEIUnit* Hero() const;
	const FEICharacterView* Character() const;
    int64 CharacterForOrder() const;
    bool TrainCharacter(const FEICharacterView& Drawn,bool Perk,bool Unlearn,const FString& Target);
    bool RefundCharacter(const FEICharacterView& Drawn,bool Full);
	// The living party heroes in the party's order (my_units with a hero).
	TArray<AEIUnit*> Heroes() const;
	// _can_step_hero / _step_hero: the hero widget's arrows step through them
	// (hero.wav) while there is more than one.
	bool CanStepHero() const;
	void StepHero(int32 Dir);
	int32 HeroSteps = 0;
	// Session.camp_available: a village, or the global map's camp.
	bool CampAvailable() const;
	// The heroes and mercenaries of the party, dead ones too (Session.open_shop's
	// roster, party_units for the spell constructor's limits).
	TArray<AEIUnit*> Roster() const;
	// Session.party_units(player): the heroes the player at the screen controls (the constructor's limits).
	TArray<AEIUnit*> ConstrParty() const;
    TArray<FEICharacterView> PartyCharacters(bool Constructor) const;
	// CampView._press on an item from "bag", "worn" (weapon or armour) or "belt";
	// on the skills screen a spell container from the bag or "known" (a hero's
	// spell in the top row).
	// Shared by the dressing screen's bag icons and the actual press (GH-356).
	static ei::camp::Press EquipmentPress(const ei::Database& Db, const FEICharacterView& View,
		const std::string& Id, const std::string& Kind, bool bFromBag, bool bBelt);
	void Press(const FString& Item, const FString& Where);
	// The skills screen's press (_press_accepts mode 1, Session "learn" /
	// "unlearn"): a bag spell the hero can use (Spells.usable_by) joins its
	// spells with put_on.wav (more than seven: nothing more), a known one goes
	// to the bag as a spell container with put_off.wav; anything else, or
	// away from a camp, is refused with cancel.wav.
	void PressSpell(const FString& Item, bool bFromBag);
	// Whether PressSpell would refuse a bag item or find the hands full (GitHub #122: the skills screen draws it red).
	bool BagSpellRefused(const FString& Item) const;
	int32 SpellLearns = 0, SpellUnlearns = 0;
	// The camp smoke's hovered bag spell (800 x 600 units).
	FVector2f SpellInfoAt = FVector2f(-1.0f, -1.0f);
	// CampView.bag_items with the filter "all": the bag's stacks with their counts.
	TArray<TPair<FString, int32>> BagItems() const;
	// The trader whose screen is open (script var "constr.current", Shops);
	// 0: the dressing screen alone.
	int32 ShopId = 0;
	// Which record table the traders use (Shops.records): the original's network game in LMP (NET_RECORDS: every
	// trader sells items and spells at the usual rates), LiA's (trader 5 not free), else the campaign's
	// (GitHub #188, #192).
	ei::shops::Edition ShopEdition() const;
	// The briefing's "constr<N>" topic (Session.open_shop): the record restocks
	// when flagged (Shops.generate with the party's best knowledge of each
	// spell subtype; -EIShopSeed=<n> seeds it with n + the id, else at
	// random), the Gipath runes are added once, and the camp screen opens on
	// the trader's first mode. False for an unknown record.
	bool OpenShop(int32 Id);
	int32 Restocks = 0;
	// Session.shop_stock / shop_count: the open record's tradeable goods with
	// their counts, in the order they were added.
	TArray<TPair<FString, int32>> ShopGoods() const;
	// Session._trade_apply with the open record (all or nothing): true when
	// the buys and sales were settled with the purse and the bag.
	bool Trade(const TArray<FString>& Buy, const TArray<FString>& Sell);
	int32 Trades = 0, TradesRefused = 0;
	// Session._repair_apply with the open record, all at once: the repair
	// screen's pile from the bag (Repair) or the shown hero's worn weapons and
	// armour (the dressing screen's "repair all"); true when paid.
	bool Repair(const TArray<FString>& Items);
	// Quoted: the worn list a guest's quote priced; the settlement refuses when the live list differs (AUD-db6056b).
	bool RepairAll(const TArray<FString>* Quoted = nullptr);
	int32 Repairs = 0, RepairsRefused = 0;
	// Session._construct / _deconstruct with the open record (all or nothing):
	// the blueprint and material units from the bag, the rest bought from the
	// goods, the spell ("spell:<id>" from the bag, else a bare id the shown
	// hero knows) used up; or a bag item taken apart into its blueprint,
	// material units and spell. True when paid.
	bool Construct(const FString& Bp, const FString& Mat, const FString& Spell, bool bPreferShopMaterials = false);
	// bFromShop: a trader's item, bought and taken apart in one deal (GitHub #324 item 5).
	bool Deconstruct(const FString& Item, bool bFromShop = false);
	int32 Constructs = 0, Deconstructs = 0, ConstrRefused = 0;
	// Spells.party_limits for the spell's school: the party's best rounded
	// knowledge and best whole maximum stamina.
	ei::spells::Limits PartyLimits(const FString& Spell) const;
	// Session._spell_constr with the open record: the spell constructor's
	// pile (ei::shops::spellConstr) as one transaction; Made gets the pieces
	// that went to the bag ("take_apart": the keystone and runes, "build": the
	// spell). True when paid.
	bool SpellConstr(const ei::camp::SpellPile& Pile, FString& Op, TArray<FString>& Made);
	int32 SpellConstructs = 0, SpellConstrRefused = 0;
	// A co-op guest's deal goes to the host and settles when its answer comes, after the state it changed
	// (session.gd's trade / repair / spell_constr replies): the order's sequence until then, one deal at a time.
	int64 GuestDeal = 0;
	uint8 GuestDealKind = 0;
	bool GuestDealPending() const { return GuestDeal > 0; }
	void SettleGuestDeal(int64 Acknowledged, int64 Sequence, bool bDone, const FString& Op, const TArray<FString>& Made);
	int32 GuestDealsSent = 0, GuestDealsSettled = 0, GuestDealsRefused = 0;
	// The shown hero's worn weapons and armour as "<id>@<lost>" (the worn ones).
	TArray<FString> WornItems() const;
	// CampView item_group / spell_group / _noconstr: the open record's item and
	// spell screens with the script's overrides ("i.off<g>constr" = 1 hides
	// them, "i.on<g>constr" = 1 forces them; "i.noconstr" = 1: no repair all).
	bool ItemGroup() const;
	bool SpellGroup() const;
	bool NoConstr() const;
	// camp_view.gd select_weapon (PAR-130178b): the shown hero's top weapon cell `Cell` becomes the active weapon, on
	// every seat through the weapon bar's own order (EIEquipmentView::SelectIn), with change.wav.
	bool SelectWeapon(int32 Cell);
	int32 WeaponSelects = 0;
	// CampView._str: texts.res "string <key>", its first line.
	FString Text(const FString& Key) const;
	UTexture2D* Texture(const FString& Name) const;
	// CampView._ui_sound: a wav under sounds' buttons folder, recorded in PressSounds.
	void Sound(const FString& Wav);

	TSharedPtr<SEICampScreen> Screen;
	TSharedPtr<class SWidget> StripBox;
	TArray<TWeakObjectPtr<AActor>> StripKeys;
	int32 Opens = 0, Closes = 0, Equips = 0, Unequips = 0, BeltGives = 0, BeltTakes = 0, Refusals = 0, Full = 0;
	FString LastPress;  // "<where> <item> -> <result>"
	TArray<FString> PressSounds;  // the press sounds' file names, last 16
	// The bag rows the last trade, build or take-apart brought (camp_view.gd _expect_received): the settlement's Made
	// on every seat, the host's screen and a guest's alike (CL-504: only the host's own screen had marked them).
	TArray<FString> DealReceived;

private:
	// -EIPlayCamp (EICampSmoke.cpp): opens the screen, takes a worn armour
	// piece and a weapon off and puts them back by clicks, holds the left turn
	// arrow for a moment, with screenshots beside -EIPlayLog and the fields in
	// <log>-camp.json.
	void SmokeTick();
	struct FSmoke
	{
		bool bOn = false;
		int32 Step = 0;
		float Seconds = 20.0f;
		FString Log, Armor, Weapon;
		TSharedPtr<class FJsonObject> Json;
	} Smoke;
	bool ShowsOwnScreen() const { return !bActing && IsOpen(); }
	bool SendGuestDeal(ei::coopguest::Order Kind, const FString& A, const FString& B, const TArray<FString>& List1, const TArray<FString>& List2, bool bFlag);
	TWeakObjectPtr<AEIUnit> Acting;
	bool bActing = false;
	TWeakObjectPtr<AEIUnit> StandInHero;
	TWeakObjectPtr<class AEIPlayGameState> StandInState;
	TFunction<void()> StandInClosed;
	void EnsureScreen();
	void AddToBag(const FString& Item);
	bool TakeFromBag(const FString& Item);
	FString BagEntry(const FString& Item) const;
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UTexture2D>> Textures;
	bool bTexturesTried = false;
	bool bHudWasShown = true;
	mutable TSharedPtr<FEICharacterView> CharacterCache;
    mutable TSharedPtr<TArray<FEICharacterView>> PartyCache;
    mutable int64 PartySerial=-1,PartyEpoch=-1;
    mutable uint64 CharacterFrame=MAX_uint64;
    mutable int64 CharacterSerial=-1,CharacterEpoch=-1,CharacterEntity=-1;
    int64 ChosenEntity=0;
	TWeakObjectPtr<AEIUnit> Chosen;  // InventoryPanel._hero_uid
	friend class FEICampRepairKeepsFigureTest;  // CursedLands.Campaign.Camp.RepairAllKeepsTheFigure
	friend class FEICampWeaponSelectTest;  // PAR-130178b
	friend class FEIGuestConstrPartyTest;  // CursedLands.Coop.Guest.ConstructorLimitsOfTheActingPlayer (AUD-fa97d67)
};
