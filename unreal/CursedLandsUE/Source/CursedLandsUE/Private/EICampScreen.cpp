#include "EICampScreen.h"
#include "EICoopFrontend.h"
#include "EITipPaint.h"
#include "EIPlayerController.h"

#include "EICamp.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIFormats_spells.h"
#include "EIPlayGameState.h"
#include "EIPlayerSwap.h"
#include "EIFormats_shops.h"
#include "EIPortraits.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "EICharacterView.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace
{
std::vector<std::string> Utf8List(const TArray<FString>& List)
{
	std::vector<std::string> Out;
	for (const FString& S : List)
	{
		Out.push_back(TCHAR_TO_UTF8(*S));
	}
	return Out;
}
}  // namespace

void SEICampScreen::Construct(const FArguments&)
{
	Register();
	SetVisibility(EVisibility::Collapsed);
}

void SEICampScreen::ScreenTutorial(bool bForced)
{
	// CampView.TUTORIALS: the page's topic.
	static const TMap<FString, FString> Topics = {{TEXT("weapons"), TEXT("camp_weapons")}, {TEXT("spells"), TEXT("camp_skills")},
		{TEXT("spelltrade"), TEXT("camp_spell_trade")}, {TEXT("spellconstr"), TEXT("camp_spell_constr")}, {TEXT("itemtrade"), TEXT("camp_item_trade")},
		{TEXT("itemconstr"), TEXT("camp_item_constr")}, {TEXT("repair"), TEXT("camp_repair")}};
	if (const FString* Topic = Topics.Find(Mode))
	{
		Hint.Show(Owner.Get(), *Topic, bForced);
	}
}

void SEICampScreen::SetShown(bool bOn)
{
	if (bOn) Register();  // shown last: on top for the pad
	SetVisibility(bOn ? EVisibility::Visible : EVisibility::Collapsed);
	if (bOn)
	{
		ScreenTutorial(false);  // InventoryPanel.open
	}
	else
	{
		Hint.Close();
	}
	if (FSlateApplication::IsInitialized())
	{
		if (bOn)
		{
			FSlateApplication::Get().SetKeyboardFocus(SharedThis(this));
		}
		else if (HasAnyUserFocus().IsSet() || HasMouseCapture())
		{
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
		}
	}
	if (!bOn)
	{
		Views.Reset();
		TurnDir = 0;
		bDoll = false;
		if (AEIPortraits* Stage = Owner.IsValid() ? AEIPortraits::Find(Owner->GetWorld()) : nullptr)
		{
			Stage->RetainItems(CellBase, CellBase + InfoCell + 2, {});
			Stage->ReleaseDoll();
		}
	}
}

// _draw_help's text: "camphelp <id>", its title and the rest joined.
static void HelpOf(UEIGameDataSubsystem* Data, int32 Id, FString& Title, FString& Body)
{
	Title.Reset();
	Body.Reset();
	if (!Data || !Data->IsOpen() || Id < 0)
	{
		return;
	}
	// The whole entry (TextLine keeps only its first line).
	TArray<FString> Lines;
	FString(UTF8_TO_TCHAR(Data->Game().text("camphelp " + std::to_string(Id)).c_str())).ParseIntoArray(Lines, TEXT("\n"), false);
	for (int32 I = 0; I < Lines.Num(); ++I)
	{
		const FString L = Lines[I].TrimStartAndEnd();
		if (I == 0)
		{
			Title = L;
		}
		else if (!L.IsEmpty())
		{
			Body += (Body.IsEmpty() ? TEXT("") : TEXT(" ")) + L;
		}
	}
}

// The hero's training as ei::training sees it.
static ei::play::Training TrainingFrom(const FEICharacterView& U) {return U.Training;}

bool SEICampScreen::ClosesOn(const FKey& Key)
{
	return Key == EKeys::Escape || AEICampaignViewController::FieldFixedKeys(TEXT("inventory")).Contains(Key);
}

const FSlateBrush* SEICampScreen::BrushFor(const FString& Texture) const
{
	if (FSlateBrush* B = Brushes.Find(Texture))
	{
		return B;
	}
	UTexture2D* T = Owner.IsValid() ? Owner->Texture(Texture) : nullptr;
	if (!T)
	{
		return nullptr;
	}
	FSlateBrush& B = Brushes.Add(Texture);
	B.SetResourceObject(T);
	return &B;
}

namespace
{
// GitHub #324 item 1: the material units the bag and the trader's goods hold together, so the constructor shows
// only as many filled cells as there are units (the same counts constructStocked refuses a build by).
ei::camp::ConstrView ConstrViewHeld(const ei::Database& Db, const ei::camp::ConstrPile& C, const UEICampSubsystem* Camp)
{
	if (!Camp || C.mat.empty()) return ei::camp::constrView(Db, C);
	const std::string Unit = "material." + C.mat;
	ei::shops::Goods HaveBag, HaveGoods;
	if (const AEIPlayGameState* GS = Camp->PlayState())
		for (const TPair<FString, int32>& P : GS->Bag) HaveBag.push_back({TCHAR_TO_UTF8(*P.Key), P.Value});
	for (const TPair<FString, int32>& P : Camp->ShopGoods()) HaveGoods.push_back({TCHAR_TO_UTF8(*P.Key), P.Value});
	return ei::camp::constrView(Db, C, ei::shops::goodsCount(HaveBag, Unit) + ei::shops::goodsCount(HaveGoods, Unit));
}
}  // namespace

void SEICampScreen::TickScreen(const FVector2D& ViewportSize, float Dt)
{
	UEICampSubsystem* Camp = Owner.Get();
	UEIGameDataSubsystem* Data = Camp ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
	if (SmokeMinimisedFrames > 0)
	{
		--SmokeMinimisedFrames;
		return;
	}
	if (!Camp || !Db || ViewportSize.X <= 0.0 || ViewportSize.Y <= 0.0)
	{
		return;
	}
	Frame = ei::talk::fitFrame(float(ViewportSize.X), float(ViewportSize.Y));
	// _process_scroll / _process_transfer_hold: the held arrow and cell.
	const bool bHeld = bSmokeHeld || (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton));
	const bool bShiftNow = bSmokeShift || (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetModifierKeys().IsShiftDown());
	// GitHub #193: the bag and goods rows glide as the original's (ei::camp::RowGlide), last frame's totals.
	{
		auto Slide = [&](ei::camp::RowGlide& Glide, int32& First, int32 Total)
		{
			if (First != Glide.first())
			{
				Glide.jump(First);
			}
			if (Glide.hold != 0 && !bHeld)
			{
				Glide.release();
			}
			const int32 Before = First;
			Glide.tick(Dt, Total - ei::camp::BagCells);
			First = Glide.first();
			Scrolls += First != Before ? 1 : 0;
			if (Glide.frac() > 0.0f)
			{
				++GlideFrames;
				GlideMaxFrac = FMath::Max(GlideMaxFrac, Glide.frac());
			}
		};
		Slide(BagGlide, Scroll, BagTotal);
		const int32 GlideSet = SpellGoods() ? 1 : 0;
		Slide(GoodsGlide[GlideSet], GoodsScroll[GlideSet], GoodsTotal);
	}
	if (Repeat.active())
	{
		if (!bHeld)
		{
			Repeat.stop();
		}
		else if (const int32 Steps = Repeat.advance(Dt))
		{
			ScrollList(RepeatList, Steps, bShiftNow);
		}
	}
	if (Hold.on)
	{
		if (!bHeld || Mode != HoldMode || Camp->ShopId != HoldShop || !TransferAvailable(HoldItem, HoldWhere))
		{
			Hold.stop();
		}
		else if (Hold.step(Dt))
		{
			Move(HoldItem, HoldWhere);
			++HoldMoves;
			if (!TransferAvailable(HoldItem, HoldWhere))
			{
				Hold.stop();
			}
		}
	}
	// _process "weapons": the hero's cells; the bag row from its scroll.
	const FEICharacterView* U = Camp->Character();
	// Each cell carries its own copy's wear, so a press and the info card name that copy (AUD-7c914c6, AUD-0d67cf3).
	const ei::camp::Dressing D = U ? ei::camp::dress(*Db, Utf8List(U->WornWeaponCells()), Utf8List(U->QuickItems), Utf8List(U->WornArmors())) : ei::camp::Dressing();
	for (int32 I = 0; I < ei::camp::TopCells; ++I)
	{
		// Mode 1: the hero's spells along the top row.
		Top[I] = !IsSkills() ? FString(UTF8_TO_TCHAR(D.top[I].c_str())) : U && U->Spells.IsValidIndex(I) ? TEXT("spell:") + U->Spells[I] : FString();
	}
	for (int32 I = 0; I < ei::camp::ArmorSlots; ++I)
	{
		Armor[I] = UTF8_TO_TCHAR(D.armor[I].c_str());
	}
	if (!IsHeroMode())
	{
		// _key_shown in the trader's screens: no hero cells.
		for (FString& S : Top)
		{
			S.Reset();
		}
	}
	if (!(Mode == TEXT("weapons")))
	{
		// _key_shown "spells": the armour cells are hidden.
		for (FString& S : Armor)
		{
			S.Reset();
		}
	}
	// bag_items: the bag through its filter (the spell trade's bag row has the
	// spell filters as the skills screen's); a trade screen lists only
	// tradeable items not all in the sell pile.
	TArray<TPair<FString, int32>> BagItems;
	for (const FString& It : BagList())
	{
		BagItems.Add({It, BagLeft(It)});
	}
	// shop_items: the goods of this screen (items or spell pieces) left beside
	// the buy pile, through the row's filter; the piles' cells.
	ShownGoods.Reset();
	GoodsTotal = 0;
	for (int32 I = 0; I < ei::camp::BagCells; ++I)
	{
		Goods[I].Reset();
		GoodsCounts[I] = 0;
	}
	for (int32 I = 0; I < ei::camp::PileCells; ++I)
	{
		BuyCells[I].Reset();
		SellCells[I].Reset();
	}
	// AUD-033e72d: the stock is read once a tick and each row's count looked up by item (camp_view.gd's shop_count),
	// not the whole list rebuilt for every row. The first row of an item holds its count, as GoodsStock finds it.
	TMap<FString, int32> StockOf;
	if (ShowsGoods())
	{
		const int32 Set = SpellGoods() ? 1 : 0;
		const TArray<TPair<FString, int32>> Stock = Camp->ShopGoods();
		++StockReads;
		for (const TPair<FString, int32>& P : Stock)
		{
			if (!StockOf.Contains(P.Key)) StockOf.Add(P.Key, P.Value);
		}
		const auto Left = [this, &StockOf](const FString& Item)
		{
			const int32* N = StockOf.Find(Item);
			return GoodsLeftOf(Item, N ? *N : 0);
		};
		for (const TPair<FString, int32>& P : Stock)
		{
			const std::string Id = TCHAR_TO_UTF8(*P.Key);
			const std::string K = ei::shops::kind(*Db, Id);
			const bool bSpellish = K == "spell" || K == "keystone" || K == "rune";
			const bool bPasses = IsConstr() && GoodsFilter[Set] == ei::camp::ConstrGoodsFilter ? ei::camp::constrGoodsPasses(*Db, Id)
				: ei::camp::goodsPasses(*Db, Id, GoodsFilter[Set], SpellGoods());
			if (bSpellish == SpellGoods() && Left(P.Key) > 0 && bPasses)
			{
				ShownGoods.Add(P.Key);
			}
		}
		GoodsTotal = ShownGoods.Num();
		GoodsScroll[Set] = FMath::Clamp(GoodsScroll[Set], 0, FMath::Max(0, GoodsTotal - ei::camp::BagCells));
		for (int32 I = 0; I < ei::camp::BagCells; ++I)
		{
			const int32 J = GoodsScroll[Set] + I;
			Goods[I] = J < GoodsTotal ? ShownGoods[J] : FString();
			GoodsCounts[I] = J < GoodsTotal ? Left(Goods[I]) : 0;
		}
		const std::vector<std::string> Buys = ei::camp::unique(Utf8List(BuyPile)), Sells = ei::camp::unique(Utf8List(SellPile));
		for (int32 I = 0; I < ei::camp::PileCells; ++I)
		{
			BuyCells[I] = size_t(I) < Buys.size() ? FString(UTF8_TO_TCHAR(Buys[size_t(I)].c_str())) : FString();
			SellCells[I] = size_t(I) < Sells.size() ? FString(UTF8_TO_TCHAR(Sells[size_t(I)].c_str())) : FString();
		}
	}
	if (IsSwap())
	{
		SwapSync();
		const std::vector<std::string> Buys = ei::camp::unique(Utf8List(BuyPile)), Sells = ei::camp::unique(Utf8List(SellPile));
		for (int32 I = 0; I < ei::camp::PileCells; ++I)
		{
			BuyCells[I] = size_t(I) < Buys.size() ? FString(UTF8_TO_TCHAR(Buys[size_t(I)].c_str())) : FString();
			SellCells[I] = size_t(I) < Sells.size() ? FString(UTF8_TO_TCHAR(Sells[size_t(I)].c_str())) : FString();
		}
	}
	HelpOf(Data, ei::camp::modeHelp(TCHAR_TO_UTF8(*Mode)), ModeHelpTitle, ModeHelpText);
	ConstrShown = IsConstr() ? ConstrViewHeld(*Db, Constr, Camp) : ei::camp::ConstrView();
	if (!IsSpellConstr())
	{
		Spell = ei::camp::SpellPile();
	}
	BagTotal = BagItems.Num();
	ShownBag.Reset();
	for (const TPair<FString, int32>& P : BagItems)
	{
		ShownBag.Add(P.Key);
	}
	Scroll = FMath::Clamp(Scroll, 0, FMath::Max(0, BagTotal - ei::camp::BagCells));
	for (int32 I = 0; I < ei::camp::BagCells; ++I)
	{
		const int32 J = Scroll + I;
		Bag[I] = J < BagTotal ? BagItems[J].Key : FString();
		BagCounts[I] = J < BagTotal ? BagItems[J].Value : 0;
	}
	// GitHub #193: the row a fraction of a cell along shows the next item coming in.
	BagFrac = Scroll == BagGlide.first() ? BagGlide.frac() : 0.0f;
	const int32 NextBag = Scroll + ei::camp::BagCells;
	BagNext = BagFrac > 0.0f && NextBag < BagTotal ? BagItems[NextBag].Key : FString();
	BagNextCount = BagFrac > 0.0f && NextBag < BagTotal ? BagItems[NextBag].Value : 0;
	GoodsFrac = 0.0f;
	GoodsNext.Reset();
	GoodsNextCount = 0;
	if (ShowsGoods())
	{
		const int32 Set = SpellGoods() ? 1 : 0;
		GoodsFrac = GoodsScroll[Set] == GoodsGlide[Set].first() ? GoodsGlide[Set].frac() : 0.0f;
		const int32 NextGoods = GoodsScroll[Set] + ei::camp::BagCells;
		if (GoodsFrac > 0.0f && NextGoods < GoodsTotal)
		{
			GoodsNext = ShownGoods[NextGoods];
			const int32* N = StockOf.Find(GoodsNext);
			GoodsNextCount = GoodsLeftOf(GoodsNext, N ? *N : 0);
		}
	}
	// TipLayer._process: the tip under the pointer once it has rested there.
	const FString TipNow = TipFor(Pointer.X, Pointer.Y);
	if (EITip::LastPressTime() > TipPressSeen)  // any press elsewhere also hides it (TipLayer._input)
	{
		TipPressSeen = EITip::LastPressTime();
		Tip.press(TipPressSeen);
	}
	if (Tip.update(FPlatformTime::Seconds(), Pointer.X, Pointer.Y, TCHAR_TO_UTF8(*TipNow)))
	{
		TipAnchor = FVector2f(Frame.x(Pointer.X), Frame.y(Pointer.Y));
	}
	TipText = Tip.shown ? FString(UTF8_TO_TCHAR(Tip.text.c_str())) : FString();
	// The figures (CampView._layout / ItemView.show_item) through the stage's item cells.
	AEIPortraits* Stage = AEIPortraits::Get(Camp->GetWorld());
	Views.Reset();
	if (!Stage)
	{
		return;
	}
	TSet<int32> Cells;
	PulseCells = 0;
	RuneGlyphs = 0;
	PulseLog.Reset();
	const bool bFitIcons = !FParse::Param(FCommandLine::Get(), TEXT("EINoItemIconFit")) && EIOptions::Get("item_icon_fit") != 0;
	auto View = [&](int32 Cell, const FString& Item, const ei::hud::Rect& Slot, bool bArmour, const FLinearColor& Tint = FLinearColor::White, int32 Clip = 0)
	{
		if (Item.IsEmpty())
		{
			return;
		}
		// The remake's "item_icon_fit" option (on unless -EINoItemIconFit).
		ei::hud::ItemPlace P = ei::camp::slotPlace(Slot, bArmour, Frame, bFitIcons, ei::camp::bagKind(*Db, TCHAR_TO_UTF8(*Item)));
		// The cell under the pointer turns (_update_hover's key: the first
		// shown cell there with an item).
		FSpin& Spin = Spins.FindOrAdd(CellBase + Cell);
		const FString Look = UTF8_TO_TCHAR(ei::shops::unworn(TCHAR_TO_UTF8(*Item)).c_str());
		if (!Spin.Item.Equals(Look))
		{
			Spin = FSpin{Look, {}};
			Spin.Pulse = ei::camp::itemPulse(*Db, TCHAR_TO_UTF8(*Item));
		}
		if (Spin.Pulse >= 0)
		{
			Spin.Phase = SmokePulsePhase >= 0.0f ? SmokePulsePhase : ei::camp::pulseStep(Spin.Phase, Dt);
			P.addColor = ei::camp::pulseColor(Spin.Pulse, Spin.Phase);
			++PulseCells;
			PulseLog.Add(FString::Printf(TEXT("%s %d %.0f,%.0f,%.0f"), *Item, Spin.Pulse, P.addColor.r * 255.0f, P.addColor.g * 255.0f, P.addColor.b * 255.0f));
		}
		// Multiplying a dark model by red can still leave it black. The item
		// material adds this light only on the figure, preserving its alpha.
		if (Mode == TEXT("weapons") && Tint != FLinearColor::White)
			P.addColor.r = FMath::Max(P.addColor.r, 0.45f);
		const bool bTurns = P.spin.x != 0.0f || P.spin.y != 0.0f || P.spin.z != 0.0f;
		ei::hud::spinStep(Spin.S, bTurns && HoverItem == Item && Slot.contains(Pointer.X, Pointer.Y), Dt);
		P.angle = Spin.S.angle;
		Cells.Add(CellBase + Cell);
		if (UMaterialInstanceDynamic* M = Stage->ItemView(CellBase + Cell, Item, P, Frame.k))
		{
			FView& V = Views.AddDefaulted_GetRef();
			V.Brush.SetResourceObject(M);
			V.Brush.ImageSize = FVector2D(P.pixels.w, P.pixels.h);
			V.Pixels = P.pixels;
			V.Tint = Tint;
			V.Clip = Clip;
			V.Live = M;
			// GitHub #239: the original camp renderer (0x5eca10) draws a spell's runes round its slot; GitHub #275: only
			// a spell's, not an enchanted weapon's or armour's.
			const std::string RuneItem = TCHAR_TO_UTF8(*Item);
			const std::vector<int> Runes = ei::hud::campSlotRunes(ei::shops::kind(*Db, RuneItem))
				? ei::spells::runeIndices(*Db, RuneItem) : std::vector<int>();
			if (!Runes.empty() && Camp->Texture(TEXT("modifiers2")))  // counted only when the sheet can draw them
			{
				const ei::hud::Rect Art{Slot.x + 15.0f, Slot.y + 15.0f, Slot.w - 30.0f, Slot.h - 30.0f};
				V.RuneCells = EIOptions::Get("original_rune_layout") != 0 ? ei::hud::campRuneRects(Slot) : ei::hud::runeRects(Art, int(Runes.size()), false);
				for (const int K : Runes) V.Runes.Add(K);
				RuneGlyphs += int32(FMath::Min(Runes.size(), V.RuneCells.size()));
			}
		}
	};
	// _spell_art_tint: in the spell constructor a row's spell piece the pile
	// does not take now is drawn red.
	auto RowTint = [&](const FString& Item)
	{
		const std::string Id = TCHAR_TO_UTF8(*Item);
		const std::string K = ei::shops::kind(*Db, Id);
		const bool bPiece = K == "spell" || K == "keystone" || K == "rune";
		bool bEquipmentRefused = false;
		if (Mode == TEXT("weapons") && U && !Item.IsEmpty())
		{
			const auto Press = UEICampSubsystem::EquipmentPress(*Db, *U, Id, K, true, false);
			bEquipmentRefused = Press == ei::camp::Press::Refuse || Press == ei::camp::Press::Full;
		}
		// The item constructor: a material the piled blueprint is not made of (issue 125).
		// The skills screen: a bag item a press would not take into the hands (GitHub #122).
		const bool bRed = bEquipmentRefused || (IsSpellConstr() && bPiece && !ei::camp::spellAccepts(*Db, Spell, Id, SpellLimitsFor(Item)))
			|| (IsConstr() && !Item.IsEmpty() && ei::camp::constrRefused(*Db, Constr, Id))
			|| (IsSkills() && Owner.IsValid() && Owner->BagSpellRefused(Item));
		RedRows += bRed ? 1 : 0;
		if (bRed)
		{
			RedItems.Add(Item);
		}
		return bRed ? FLinearColor(1.0f, 0.4f, 0.4f) : FLinearColor::White;
	};
	RedRows = 0;
	RedItems.Reset();
	for (int32 I = 0; I < ei::camp::TopCells; ++I)
	{
		View(I, Top[I], ei::camp::topRect(I), false);
	}
	for (int32 I = 0; I < ei::camp::ArmorSlots; ++I)
	{
		View(ei::camp::TopCells + I, Armor[I], ei::camp::armorRect(I), true);
	}
	for (int32 I = 0; I < ei::camp::BagCells; ++I)
	{
		ei::hud::Rect R = ei::camp::bagRect(I);
		R.x -= BagFrac * 100.0f;
		View(ei::camp::TopCells + ei::camp::ArmorSlots + I, Bag[I], R, false, RowTint(Bag[I]), 1);
	}
	View(BagNextCell, BagNext, {50.0f + (float(ei::camp::BagCells) - BagFrac) * 100.0f, 500, 100, 100}, false, RowTint(BagNext), 1);
	// The trader's goods row and the piles.
	const int32 GoodsCell = ei::camp::TopCells + ei::camp::ArmorSlots + ei::camp::BagCells;
	for (int32 I = 0; I < ei::camp::BagCells; ++I)
	{
		View(GoodsCell + I, Goods[I], {50.0f + (float(I) - GoodsFrac) * 100.0f, 0, 100, 100}, false, RowTint(Goods[I]), 2);
	}
	View(GoodsNextCell, GoodsNext, {50.0f + (float(ei::camp::BagCells) - GoodsFrac) * 100.0f, 0, 100, 100}, false, RowTint(GoodsNext), 2);
	for (int32 I = 0; I < ei::camp::PileCells; ++I)
	{
		View(GoodsCell + ei::camp::BagCells + I, BuyCells[I], ei::camp::pileRect(false, I), false);
		View(GoodsCell + ei::camp::BagCells + ei::camp::PileCells + I, SellCells[I], ei::camp::pileRect(true, I), false);
	}
	for (int32 I = 0; I < ei::camp::RepairCells && IsRepair(); ++I)
	{
		View(GoodsCell + ei::camp::BagCells + 2 * ei::camp::PileCells + I, RepairPile.IsValidIndex(I) ? RepairPile[I] : FString(), ei::camp::repairRect(I), false);
	}
	if (IsConstr())
	{
		// Keep the crafted preview separate from the selected item and parts.
		const int32 Base = GoodsCell + ei::camp::BagCells + 2 * ei::camp::PileCells;
		View(Base, UTF8_TO_TCHAR(Constr.ready.c_str()), ei::camp::constrReadyRect(), true);
		View(Base + 1, UTF8_TO_TCHAR(ConstrShown.bp.c_str()), ei::camp::constrBpRect(), true);
		View(Base + 2, UTF8_TO_TCHAR(ConstrShown.spell.c_str()), ei::camp::constrSpellRect(), false);
		for (int32 I = 0; I < ConstrShown.mats && I < ei::camp::ConstrMatCells; ++I)
		{
			View(Base + 3 + I, UTF8_TO_TCHAR(ConstrShown.matUnit.c_str()), ei::camp::constrMatRect(I), false);
		}
		if (ei::camp::constrReadyBuilds(Constr))
		{
			ei::hud::Rect Model = ei::camp::constrPreviewRect();
			Model.y += 16.0f;
			Model.h -= 16.0f;
			View(Base + 3 + ei::camp::ConstrMatCells, UTF8_TO_TCHAR(ConstrShown.result.c_str()), Model, true);
		}
	}
	if (IsSpellConstr())
	{
		// The spell constructor's cells: the ready spell or the keystone, the runes.
		const int32 Base = GoodsCell + ei::camp::BagCells + 2 * ei::camp::PileCells;
		const FString Piece = UTF8_TO_TCHAR(Spell.item().c_str());
		View(Base, Spell.ready ? Piece : FString(), ei::camp::spellReadyRect(), false);
		View(Base + 1, Spell.ready ? FString() : Piece, ei::camp::spellKeyRect(), false);
		for (int32 I = 0; I < int32(Spell.runes.size()) && I < ei::camp::ConstrMatCells; ++I)
		{
			View(Base + 2 + I, UTF8_TO_TCHAR(Spell.runes[size_t(I)].c_str()), ei::camp::constrMatRect(I), false);
		}
	}
	Stage->RetainItems(CellBase, CellBase + InfoCell, Cells);  // with the sliding-in cells
	for (auto It = Spins.CreateIterator(); It; ++It)
	{
		if (!Cells.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
	Figures = Views.Num();
	// The hero widget: its name plate and rows (_hero_rows "weapons").
	HeroName = U ? U->DisplayName : FString();
	bCanStepHero = Camp->CanStepHero();
	HeroRows.Reset();
	if (U)
	{
		ei::camp::HeroInfo H;
		const FEIUnitStats& S = U->Stats;
		for (int32 T = 0; T < 7; ++T)
		{
			H.armour[size_t(T)] = S.Armour.IsValidIndex(T) ? S.Armour[T] : 0.0f;
			H.damageTypes[size_t(T)] = S.DamageTypes.IsValidIndex(T) ? S.DamageTypes[T] : 0.0f;
		}
		for (int32 G = 0; G < 4 && G < S.Worn.Num(); ++G)
		{
			const TArray<float>& L = S.Worn[G].Layers;
			for (int32 I = 0; I + 7 <= L.Num(); I += 7)
			{
				std::array<float, 7>& Layer = H.worn[size_t(G)].emplace_back();
				for (int32 T = 0; T < 7; ++T)
				{
					Layer[size_t(T)] = L[I + T];
				}
			}
		}
		H.armed = U->Weapons.Num() > 0;
		H.toHit = S.ToHit;
		H.parry = S.Parry;
		H.damageMin = S.DamageMin;
		H.damageMax = S.DamageMax;
		H.load = S.Load;
		H.maxLoad = S.MaxLoad;
		for (int32 K = 0; K < int32(H.knowledge.size()); ++K)
		{
			H.knowledge[size_t(K)] = S.Knowledge.IsValidIndex(K) ? S.Knowledge[K] : 0.0f;
		}
		// perk(): the "perk <code>" text's first line (else the code) and the rest joined.
		// GitHub #322: the whole text; TextLine keeps only the first line, which left the rows' help without its body.
		auto Perk = [Data](const std::string& Code)
		{
			const FString T = FString(UTF8_TO_TCHAR(Data->Game().text("perk " + Code).c_str())).Replace(TEXT("\r"), TEXT(""));
			TArray<FString> Lines;
			T.ParseIntoArray(Lines, TEXT("\n"), false);
			FString Title = Lines.IsEmpty() ? FString() : Lines[0].TrimStartAndEnd(), Body;
			for (int32 I = 1; I < Lines.Num(); ++I)
			{
				Body += (I > 1 ? TEXT(" ") : TEXT("")) + Lines[I].TrimStartAndEnd();
			}
			return std::make_pair(Title.IsEmpty() ? Code : std::string(TCHAR_TO_UTF8(*Title)), std::string(TCHAR_TO_UTF8(*Body.TrimStartAndEnd())));
		};
		auto Str = [Camp](const std::string& Key) { return std::string(TCHAR_TO_UTF8(*Camp->Text(UTF8_TO_TCHAR(Key.c_str())))); };
		H.str = S.Str;
		H.dex = S.Dex;
		H.intel = S.Intel;
		H.maxHp = S.MaxHP;
		H.maxMana = S.MaxMana;
		H.actions = S.Actions;
		H.totalExperience = U->TotalExperience;
		for (const ei::camp::HeroRow& R : IsSkills() ? ei::camp::attributeRows(H, Str, Perk) : ei::camp::heroRows(H, Str, Perk))
		{
			HeroRows.Add(R);
		}
	}
	// The skills widget (_draw_skills) and a held skill row (_process_training_hold).
	Skills = ei::camp::SkillsView();
	SkillLabels.Reset();
	if (IsSkills() && U && U->HasTraining())
	{
		if (!PerkPrices || PerkDb != Db)
		{
			PerkPrices = MakeUnique<ei::training::Perks>(*Db);
			PerkDb = Db;
		}
		const bool bAtCamp = Camp->CampAvailable() && U->IsAlive();
		if (!HoldSkill.IsEmpty() && !bResetDialog)
		{
			HoldT += Dt;
			if (HoldT >= 0.25f)
			{
				// "unperk" follows the family, not its row: removing its last
				// rank may move another ability into that row.
				if (bHoldUnlearn && bHoldPerk)
				{
					const FTrainingDraft* Draft = DraftFor(U);
					HoldSkill = UTF8_TO_TCHAR(ei::training::highestRank(Draft ? Draft->Preview : TrainingFrom(*U), ei::training::family(TCHAR_TO_UTF8(*HoldSkill))).c_str());
				}
				const bool bDone = bAtCamp && !HoldSkill.IsEmpty() && StageTraining(*U, bHoldUnlearn && bHoldPerk, bHoldUnlearn, HoldSkill);
				if (!bDone)
				{
					HoldSkill.Reset();
				}
				else if (bHoldUnlearn)
				{
					++Unlearns;
				}
			}
		}
		const FTrainingDraft* Draft = DraftFor(U);
		const ei::play::Training T = Draft ? Draft->Preview : TrainingFrom(*U);
		const float Experience = Draft ? Draft->Experience : U->Experience;
		// PAR-8a7f111: only the first ranks whose attribute floors this hero meets are offered (0x5260a0).
		const std::array<float, 3> Attributes = ei::training::heroAttributes(*Db, TCHAR_TO_UTF8(*U->Prototype), T);
		Skills = ei::camp::skillsView(*PerkPrices, T, Experience, bAtCamp, true, KnownScroll, AvailScroll, &Attributes);
		ei::play::Training Start;
		const bool bStart = U->StartingTraining(Owner.Get(),Start);
		Refund = ei::camp::refundButton(*PerkPrices, T, Experience, bStart ? &Start : nullptr, true, !U->IsAlive(), bAtCamp);
		Refund.enabled &= !Draft;
		bShowRefund = EIOptions::Get("skill_reset_button") != 0;
		KnownScroll = Skills.knownScroll;
		AvailScroll = Skills.availScroll;
		// The rows' names: Skills.title, a family's "perk <family>0" (with
		// "(perk_level n)" from rank 2).
		auto Title = [Data](const FString& Key, const FString& Fallback)
		{
			const FString T = Data->TextLine(TEXT("perk ") + Key);
			return T.IsEmpty() ? Fallback : T;
		};
		for (const ei::camp::SkillLine& L : Skills.lines)
		{
			const FString Code = UTF8_TO_TCHAR(L.code.c_str());
			if (L.kind == ei::camp::SkillLine::Skill)
			{
				SkillLabels.Add(Title(Code, Code));
				continue;
			}
			const FString Fam = UTF8_TO_TCHAR(ei::training::family(L.code).c_str());
			FString Name = Title(Fam + TEXT("0"), Fam);
			if (L.kind == ei::camp::SkillLine::Known && L.level >= 2)
			{
				Name = FString::Printf(TEXT("%s (%s%d)"), *Name, *Camp->Text(TEXT("perk_level")), L.level);
			}
			SkillLabels.Add(Name);
		}
	}
	else
	{
		HoldSkill.Reset();
		bShowRefund = false;
		bResetDialog = false;
	}
	if (bResetDialog)
	{
		LayoutResetDialog(ViewportSize);
	}
	// The hovered row's description.
	DescTitle.Reset();
	DescBody.Reset();
	DescNumbers.Reset();
	DescRanks.Reset();
	DescUnlearn.Reset();
	bPerkDesc = false;
	bPlainDesc = false;
	if (bHoverRefund && bShowRefund)
	{
		// The refund row: its title and help in the right widget.
		bPlainDesc = true;
		DescTitle = EIText::T(TEXT("Reset skills\u2026"));
		DescBody = EIText::T(UTF8_TO_TCHAR(Refund.help.c_str()));
	}
	if (Skills.lines.size() > size_t(FMath::Max(HoverSkill, 0)) && HoverSkill >= 0 && U)
	{
		const ei::camp::SkillLine& L = Skills.lines[size_t(HoverSkill)];
		if (L.removable)
		{
			DescUnlearn = EIText::T(TEXT("Right-click: unlearn one level (+%s points). Hold to keep lowering."))
				.Replace(TEXT("%s"), UTF8_TO_TCHAR(ei::training::costText(int64(int32(L.refund))).c_str()));
		}
		auto Split = [](const FString& T, FString& Title, FString& Body)
		{
			TArray<FString> Lines;
			T.ParseIntoArray(Lines, TEXT("\n"), false);
			Title = Lines.IsEmpty() ? FString() : Lines[0].TrimStartAndEnd();
			for (int32 I = 1; I < Lines.Num(); ++I)
			{
				Body += (I > 1 ? TEXT(" ") : TEXT("")) + Lines[I].TrimStartAndEnd();
			}
			Body.TrimStartAndEndInline();
		};
		auto Full = [Data](const std::string& Key) { return FString(UTF8_TO_TCHAR(Data->Game().text(Key).c_str())).Replace(TEXT("\r"), TEXT("")); };
		if (L.kind == ei::camp::SkillLine::Skill)
		{
			// _skill_desc: "perk <skill>" title and body; the level, then the
			// fighting skills' and Use/Steal's effective value.
			Split(Full("perk " + L.code), DescTitle, DescBody);
			for (const auto& [Key, Value] : ei::training::skillNumbers(ei::training::skillIndex(L.code), L.level, U->Stats.Dex))
			{
				DescNumbers.Add(FString::Printf(TEXT("%s %d"), *Camp->Text(FString::Printf(TEXT("infoskill_%d"), Key)), Value));
			}
		}
		else if (PerkPrices)
		{
			// _perk_desc: the family's "perk <family>0" title and body, then each
			// rank's name, effect and price (known ranks marked).
			bPerkDesc = true;
			const std::string Fam = ei::training::family(L.code);
			Split(Full("perk " + Fam + "0"), DescTitle, DescBody);
			// PAR-0bd7aaa: the training the rows show (the pending preview), not the live hero's ranks.
			const FTrainingDraft* Draft = DraftFor(U);
			const ei::play::Training Shown = Draft ? Draft->Preview : TrainingFrom(*U);
			const std::vector<int64_t> Costs = ei::camp::perkDescCosts(*PerkPrices, Shown, Fam);
			const int32 KnownRanks = L.kind == ei::camp::SkillLine::Known ? L.level : 0;
			const std::vector<ei::training::Perks::Rank> Ranks = PerkPrices->ranks(Fam);
			for (size_t I = 0; I < Ranks.size(); ++I)
			{
				FRankText& R = DescRanks.AddDefaulted_GetRef();
				FString Unused;
				Split(Full("perk " + Ranks[I].code), R.Title, Unused);
				const ei::training::Effect E = ei::training::perkEffect(Ranks[I].group, Ranks[I].modifier);
				if (E.key >= 0)
				{
					R.Effect = FString::Printf(TEXT("     %s %d%s"), *Camp->Text(FString::Printf(TEXT("infoskill_%d"), E.key)), E.value, E.percent ? TEXT("%") : TEXT(""));
				}
				const int64 C = I < Costs.size() ? Costs[I] : 0;
				R.Cost = FString::Printf(TEXT("     %s %lld"), *Camp->Text(TEXT("infoskill_18")), (long long)C);
				R.bKnown = int32(I) < KnownRanks;
			}
		}
	}
	// The right widget: the hovered item, else (with no help or hero row
	// hovered) the last pressed one; its wear from its "@" mark or the slot.
	InfoId = !HoverItem.IsEmpty() ? HoverItem : HoverHelp < 0 && HoverRow < 0 && DescTitle.IsEmpty() ? SelectedId : FString();
	const FString InfoItem = InfoId;
	// With Ctrl held an enchanted item shows its spell's info ("(CTRL - view)").
	bCtrlView = bSmokeCtrl || (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetModifierKeys().IsControlDown());
	FString Enchantment;
	if (bCtrlView && InfoId.Split(TEXT("|"), nullptr, &Enchantment))
	{
		Enchantment.Split(TEXT("@"), &Enchantment, nullptr);
		InfoId = TEXT("spell:") + Enchantment;
	}
	// The left widget in the item constructor: the result's info (also its
	// spell's with Ctrl held).
	ResultId = IsConstr() ? FString(UTF8_TO_TCHAR(ConstrShown.result.c_str()))
		: IsSpellConstr() ? FString(UTF8_TO_TCHAR(ei::camp::spellResult(*Db, Spell).c_str())) : FString();
	const FString ResultItem = ResultId;
	FString ResultSpell;
	if (bCtrlView && ResultId.Split(TEXT("|"), nullptr, &ResultSpell))
	{
		ResultSpell.Split(TEXT("@"), &ResultSpell, nullptr);
		ResultId = TEXT("spell:") + ResultSpell;
	}
	if (!ResultId.IsEmpty())
	{
		ResultInfo = ei::play::itemText(Data->Game(), TCHAR_TO_UTF8(*ResultId), ei::camp::wearOf(TCHAR_TO_UTF8(*ResultId)));
	}
	else
	{
		ResultInfo = ei::play::ItemText();
	}
	// The info widgets' figures (_info_ids / ItemView.info): the result
	// (left) and the shown item (right), not their spells with Ctrl, dimmed
	// behind the text.
	TSet<int32> InfoShown;
	for (int32 I = 0; I < 2; ++I)
	{
		const FString& Item = I == 0 ? ResultItem : InfoItem;
		const std::string Id = TCHAR_TO_UTF8(*Item);
		InfoModels[I].Reset();
		const ei::hud::ItemLook Look = Id.empty() ? ei::hud::ItemLook() : ei::hud::itemLook(*Db, Data->Game().redress.get(), Data->Game().textures.get(), Id);
		ei::hud::ItemPlace P;
		if (Look.model.empty() || !ei::camp::infoPlace(Data->Model(UTF8_TO_TCHAR(Look.model.c_str())), I == 0 ? 0.0f : 600.0f, Frame,
				ei::camp::bagKind(*Db, Id), P))
		{
			continue;
		}
		if (UMaterialInstanceDynamic* M = Stage->ItemView(CellBase + InfoCell + I, Item, P, Frame.k))
		{
			InfoShown.Add(CellBase + InfoCell + I);
			InfoModels[I] = Item;
			FView& V = Views.AddDefaulted_GetRef();
			V.Brush.SetResourceObject(M);
			V.Brush.ImageSize = FVector2D(P.pixels.w, P.pixels.h);
			V.Pixels = P.pixels;
			V.Tint = FLinearColor(ei::camp::InfoModelTint, ei::camp::InfoModelTint, ei::camp::InfoModelTint);
			V.Live = M;
		}
	}
	Stage->RetainItems(CellBase + InfoCell, CellBase + InfoCell + 2, InfoShown);
	HelpTitle.Reset();
	HelpText.Reset();
	HelpLines.Reset();
	if (!InfoId.IsEmpty())
	{
		// The entry carries its wear (worn cells, bag and shop entries alike): items.gd durability(id).
		const float Lost = ei::camp::wearOf(TCHAR_TO_UTF8(*InfoId));
		Info = ei::play::itemText(Data->Game(), TCHAR_TO_UTF8(*InfoId), Lost);
	}
	else if (HoverHelp >= 0)
	{
		HelpOf(Data, HoverHelp, HelpTitle, HelpText);
	}
	else if (HeroRows.IsValidIndex(HoverRow))
	{
		HelpTitle = UTF8_TO_TCHAR(HeroRows[HoverRow].helpTitle.c_str());
		HelpText = UTF8_TO_TCHAR(HeroRows[HoverRow].helpText.c_str());
		for (const auto& [Label, Value] : HeroRows[HoverRow].helpLines)
		{
			HelpLines.Add({UTF8_TO_TCHAR(Label.c_str()), UTF8_TO_TCHAR(Value.c_str())});
		}
	}
	// The hero on the pedestal (Paperdoll camp_frame), turned while an arrow is held.
	if (TurnDir != 0)
	{
		Angle = ei::camp::turned(Angle, TurnDir, Dt);
	}
	UMaterialInstanceDynamic* M = Mode != TEXT("weapons") ? nullptr : Stage->DollCharacter(U, Angle, Frame.k);
	bDoll = M != nullptr;
	if (M)
	{
		DollBrush.SetResourceObject(M);
		DollLive = M;
		DollBrush.ImageSize = FVector2D(ei::camp::DollRect.w * Frame.k, ei::camp::DollRect.h * Frame.k);
	}
}

FVector2f SEICampScreen::To800(const FGeometry& G, const FPointerEvent& E) const
{
	const FVector2f Local = G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale;
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	return FVector2f(F.toX(Local.X), F.toY(Local.Y));
}

void SEICampScreen::SetMode(const FString& M)
{
	if (M == Mode)
	{
		return;
	}
	// The trade piles go back when the screen changes (_rows_returned). GitHub #324 item 6: the item and spell
	// constructors keep theirs until the shop closes (UEICampSubsystem::Close), with the parts still at hand.
	ReturnPiles();
	ClearTradePiles();
	Mode = M;
	KeepHeldPiles();
	TurnDir = 0;
	HoldSkill.Reset();
	if (!bFilterChosen)
	{
		Filter = ei::camp::tradeBagFilter(TCHAR_TO_UTF8(*Mode));
		Scroll = 0;
	}
	HoverItem.Reset();
	HoverHelp = -1;
	HoverRow = -1;
	HoverSkill = -1;
	SelectedId.Reset();
	if (GetVisibility() == EVisibility::Visible)
	{
		ScreenTutorial(false);  // mode_changed while shown
	}
}

bool SEICampScreen::PressSkill(float X, float Y)
{
	if (bShowRefund && Refund.rect.contains(X, Y))
	{
		Owner->Sound(TEXT("buttons\\camp\\perk.wav"));
		++SkillPresses;
		if (Refund.enabled)
		{
			OpenResetDialog();
		}
		return true;
	}
	for (const ei::camp::SkillArrow& A : Skills.arrows)
	{
		if (A.dest.contains(X, Y))
		{
			BeginScroll(A.known ? TEXT("known") : TEXT("avail"), A.dir, bClickShift);
			return true;
		}
	}
	for (const ei::camp::SkillLine& L : Skills.lines)
	{
		if (L.hit.contains(X, Y))
		{
			// Every row clicks (perk.wav); one with a command trains, and a held
			// skill row keeps raising it.
			Owner->Sound(TEXT("buttons\\camp\\perk.wav"));
			++SkillPresses;
			TrainRow(L);
			return true;
		}
	}
	return false;
}

void SEICampScreen::TrainRow(const ei::camp::SkillLine& L)
{
	const FEICharacterView* U = Owner.IsValid() ? Owner->Character() : nullptr;
	if (!U || L.command.empty())
	{
		return;
	}
	const FString Target = UTF8_TO_TCHAR(L.target.c_str());
	if (StageTraining(*U, L.command == "perk", false, Target) && L.kind == ei::camp::SkillLine::Skill)
	{
		HoldSkill = Target;
		bHoldUnlearn = false;
		HoldT = -0.5f;
	}
}

bool SEICampScreen::SelectCellAt(float X, float Y)
{
	for (int32 I = 0; Owner.IsValid() && I < 4; ++I)
	{
		if (ei::camp::topRect(I).contains(X, Y)) return Owner->SelectWeapon(I);
	}
	return false;
}

bool SEICampScreen::UnlearnAt(float X, float Y)
{
	// Only a skill's or a known family's cost plate; the first row there decides.
	const FEICharacterView* U = Owner.IsValid() ? Owner->Character() : nullptr;
	for (const ei::camp::SkillLine& L : Skills.lines)
	{
		if (L.kind == ei::camp::SkillLine::Available || !ei::camp::unlearnArea(L).contains(X, Y))
		{
			continue;
		}
		HoldSkill.Reset();
		if (!L.removable || !U)
		{
			return false;
		}
		Owner->Sound(TEXT("buttons\\camp\\perk.wav"));
		bHoldPerk = L.kind == ei::camp::SkillLine::Known;
		HoldSkill = UTF8_TO_TCHAR(L.code.c_str());
		if (!StageTraining(*U, bHoldPerk, true, HoldSkill)) { HoldSkill.Reset(); return false; }
		++Unlearns;
		bHoldUnlearn = true;
		HoldT = -0.5f;
		return true;
	}
	return false;
}

void SEICampScreen::OpenResetDialog()
{
	const FEICharacterView* U = Owner.IsValid() ? Owner->Character() : nullptr;
	if (!U || !PerkPrices || bResetDialog || DraftFor(U))
	{
		return;
	}
	// TrainingResetDialog.open: each choice disabled with its reason.
	const ei::play::Training T = TrainingFrom(*U);
	ei::play::Training Start;
	const bool bStart = U->StartingTraining(Owner.Get(),Start);
	DialogRows = ei::camp::resetDialogRows(ei::training::refundReason(*PerkPrices, T, U->Experience, bStart ? &Start : nullptr, false),
		ei::training::refundReason(*PerkPrices, T, U->Experience, bStart ? &Start : nullptr, true));
	DialogFocus = ei::camp::resetDialogFocus(DialogRows);
	DialogHover = -1;
	DialogLayout.Reset();
	HoldSkill.Reset();
	TurnDir = 0;
	bResetDialog = true;
}

void SEICampScreen::ChooseReset(int32 Action)
{
	if (!bResetDialog || !Owner.IsValid())
	{
		return;
	}
	if (Action == 2)
	{
		Owner->Sound(TEXT("buttons\\messbox\\cancel.wav"));
	}
	else
	{
		// The session's "reset_training": refund_training's checks again.
		Owner->Sound(TEXT("buttons\\messbox\\ok.wav"));
		const FEICharacterView* U = Owner->Character();
		if (U && Owner->CampAvailable())
		{
			Owner->RefundCharacter(*U,Action == 1);
		}
		++ResetChoices;
	}
	bResetDialog = false;
	DialogLayout.Reset();
}

void SEICampScreen::LayoutResetDialog(const FVector2D& ViewportSize)
{
	// SettingsDialog.layout_shell: the safe rect less 16 pixels a side, the
	// shell scaled by UiScale.dialog, 660 units wide at most, centred; its
	// rows in a 24-unit padding, 16 apart, labels wrapped to the width.
	const TSharedPtr<FSlateFontMeasure> Measure =
		FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	const float W = float(ViewportSize.X), H = float(ViewportSize.Y);
	const float K = ei::camp::dialogScale(W, H);
	const float Width = FMath::Min(ei::camp::DialogWidth, (W - 32.0f) / K) * K;
	const float Inner = Width - 2.0f * ei::camp::DialogPad * K;
	DialogK = K;
	DialogLayout.Reset();
	float Total = 0.0f;
	for (const ei::camp::DialogRow& R : DialogRows)
	{
		FDialogLine& L = DialogLayout.AddDefaulted_GetRef();
		L.FontPx = FMath::RoundToFloat((R.kind == ei::camp::DialogRow::Title ? ei::camp::DialogTitleFont : ei::camp::DialogFont) * K);
		const FSlateFontInfo Font = EIUIFont::Info(int32(L.FontPx));
		L.LineH = Measure.IsValid() ? float(Measure->GetMaxCharacterHeight(Font)) : L.FontPx * 1.2f;
		const FString S = EIText::T(UTF8_TO_TCHAR(R.text.c_str()));
		if (R.kind == ei::camp::DialogRow::Button)
		{
			L.Lines.Add(S);
		}
		else
		{
			// Label.AUTOWRAP_WORD_SMART at the content width.
			TArray<FString> Words;
			S.ParseIntoArray(Words, TEXT(" "), true);
			FString Line;
			for (const FString& Word : Words)
			{
				const FString Next = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
				if (!Line.IsEmpty() && Measure.IsValid() && float(Measure->Measure(Next, Font).X) > Inner)
				{
					L.Lines.Add(Line);
					Line = Word;
				}
				else
				{
					Line = Next;
				}
			}
			L.Lines.Add(Line);
		}
		const float RowH = R.kind == ei::camp::DialogRow::Button ? FMath::Max(ei::camp::DialogButton * K, L.LineH)
			: L.LineH * float(L.Lines.Num());
		L.Box = FSlateRect(0.0f, Total, Inner, Total + RowH);
		Total += RowH + ei::camp::DialogGap * K;
	}
	Total -= ei::camp::DialogGap * K;
	const float SurfaceH = Total + 2.0f * ei::camp::DialogPad * K;
	const float Left = FMath::RoundToFloat((W - Width) * 0.5f), Upper = FMath::RoundToFloat((H - SurfaceH) * 0.5f);
	DialogSurface = FSlateRect(Left, Upper, Left + Width, Upper + SurfaceH);
	for (FDialogLine& L : DialogLayout)
	{
		L.Box = L.Box.OffsetBy(FVector2f(Left + ei::camp::DialogPad * K, Upper + ei::camp::DialogPad * K));
	}
}

int32 SEICampScreen::DialogRowAt(const FVector2f& Pixel) const
{
	for (int32 I = 0; I < DialogLayout.Num() && I < int32(DialogRows.size()); ++I)
	{
		const FSlateRect& B = DialogLayout[I].Box;
		if (DialogRows[size_t(I)].kind == ei::camp::DialogRow::Button && Pixel.X >= B.Left && Pixel.X < B.Right && Pixel.Y >= B.Top && Pixel.Y < B.Bottom)
		{
			return I;
		}
	}
	return -1;
}

void SEICampScreen::MoveDialogFocus(int32 Dir)
{
	// Focus moves between the enabled buttons (Godot skips disabled ones).
	const int32 N = int32(DialogRows.size());
	for (int32 Step = 1; Step <= N; ++Step)
	{
		const int32 I = ((DialogFocus + Dir * Step) % N + N) % N;
		if (DialogRows[size_t(I)].kind == ei::camp::DialogRow::Button && DialogRows[size_t(I)].enabled)
		{
			DialogFocus = I;
			return;
		}
	}
}

void SEICampScreen::ScrollSkills(bool bKnown, int32 Delta, bool bEdge)
{
	// _scroll_list "known" / "avail": ten and twenty-three rows shown.
	if (bKnown)
	{
		KnownScroll = ei::camp::scrollTarget(KnownScroll, Delta, Skills.knownCount - 10, bEdge);
	}
	else
	{
		AvailScroll = ei::camp::scrollTarget(AvailScroll, Delta, Skills.availCount - 23, bEdge);
	}
	EdgeScrolls += bEdge ? 1 : 0;
}

void SEICampScreen::ScrollList(const FString& Which, int32 Delta, bool bEdge)
{
	if (Which == TEXT("bag"))
	{
		ScrollBy(Delta, bEdge);
	}
	else if (Which == TEXT("shop"))
	{
		ScrollGoods(Delta, bEdge);
	}
	else if (Which == TEXT("known") || Which == TEXT("avail"))
	{
		ScrollSkills(Which == TEXT("known"), Delta, bEdge);
	}
}

void SEICampScreen::BeginScroll(const FString& Which, int32 Delta, bool bEdge)
{
	// _begin_scroll: one step now, held it repeats; Shift goes to the end.
	// The bag and goods rows instead slide while held, as the original's (GitHub #193, game.exe 0x620dd0).
	if (!bEdge && (Which == TEXT("bag") || Which == TEXT("shop")))
	{
		const int32 Set = SpellGoods() ? 1 : 0;
		ei::camp::RowGlide& Glide = Which == TEXT("bag") ? BagGlide : GoodsGlide[Set];
		const int32 First = Which == TEXT("bag") ? Scroll : GoodsScroll[Set];
		if (First != Glide.first())
		{
			Glide.jump(First);
		}
		Glide.press(Delta);
		Repeat.stop();
		return;
	}
	ScrollList(Which, Delta, bEdge);
	if (bEdge)
	{
		Repeat.stop();
	}
	else
	{
		Repeat.begin(Delta);
		RepeatList = Which;
	}
}

void SEICampScreen::SmokeDropFigures(int32 Frames)
{
	SmokeMinimisedFrames = Frames;
	if (AEIPortraits* Stage = Owner.IsValid() ? AEIPortraits::Find(Owner->GetWorld()) : nullptr)
	{
		Stage->ReleaseDoll();
		Stage->RetainItems(CellBase, CellBase + InfoCell + 2, {});
	}
	// At the frame's end: a collection inside the world's tick stops the engine.
	if (GEngine)
	{
		GEngine->ForceGarbageCollection(true);
	}
}

void SEICampScreen::StopHolds()
{
	Repeat.stop();
	for (ei::camp::RowGlide* G : {&BagGlide, &GoodsGlide[0], &GoodsGlide[1]})
	{
		if (G->hold != 0)
		{
			G->release();
		}
	}
	Hold.stop();
}

void SEICampScreen::ResetFilters()
{
	bFilterChosen = false;
	Filter = ei::camp::AllFilter;
	Scroll = 0;
	for (int32& S : BagScrolls)
	{
		S = 0;
	}
	for (int32 Set = 0; Set < 2; ++Set)
	{
		GoodsFilter[Set] = ei::camp::AllFilter;
		GoodsScroll[Set] = 0;
		for (int32& S : GoodsScrolls[Set])
		{
			S = 0;
		}
	}
}

std::vector<std::string> SEICampScreen::Sides() const
{
	const UEICampSubsystem* Camp = Owner.Get();
	if (IsSwap())
	{
		return ei::camp::swapSides();
	}
	const int32 Id = Camp ? Camp->ShopId : 0;
	if (Id != 0) return ei::camp::traderSides(TCHAR_TO_UTF8(*Mode), Camp->ItemGroup(), Camp->SpellGroup(), Camp->NoConstr(), true);
	auto Sides = ei::camp::dressingSides();
	if (IsSkills()) Sides.insert(Sides.end(), {"accept", "cancel"});
	return Sides;
}

bool SEICampScreen::BagPasses(const ei::Database& Db, const FString& Item, int32 F) const
{
	const std::string Id = TCHAR_TO_UTF8(*Item);
	if (IsConstr() && F == ei::camp::ConstrBagFilter)
	{
		return ei::camp::constrPasses(Db, Id);
	}
	if (IsSpellConstr() && F == ei::camp::ConstrBagFilter)
	{
		// The spell constructor's "constructor" filter: spell pieces.
		const std::string K = ei::shops::kind(Db, Id);
		return K == "spell" || K == "keystone" || K == "rune";
	}
	if (IsSpellConstr() && F == 1)
	{
		// The original item strip groups the two spell components on the same tab.
		const std::string K = ei::shops::kind(Db, Id);
		return K == "keystone" || K == "rune";
	}
	return ei::camp::passes(ei::camp::bagKind(Db, Id), Id, F, IsSkills() || SpellGoods(), IsRepair());
}

TArray<FString> SEICampScreen::BagList() const
{
	TArray<FString> Out;
	const UEICampSubsystem* Camp = Owner.Get();
	UEIGameDataSubsystem* Data = Camp ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	if (!Data || !Data->IsOpen() || !Data->Game().db)
	{
		return Out;
	}
	const ei::Database& Db = *Data->Game().db;
	const FEICharacterView* U = Camp->Character();
	for (int32 I = 0; (IsConstr() || IsSpellConstr()) && U && I < U->Spells.Num(); ++I)
	{
		const FString It = TEXT("spell:") + U->Spells[I];
		if (BagLeft(It) > 0 && BagPasses(Db, It, Filter))
		{
			Out.AddUnique(It);
		}
	}
	for (const TPair<FString, int32>& P : Camp->BagItems())
	{
		if (ShowsGoods() && (!ei::shops::tradeable(Db, TCHAR_TO_UTF8(*P.Key)) || BagLeft(P.Key) <= 0))
		{
			continue;
		}
		// camp_view.gd bag_items: a swap lists no quest items (the host refuses them too).
		if (IsSwap() && ei::play::itemKind(Db, TCHAR_TO_UTF8(*P.Key)) == "quest")
		{
			continue;
		}
		if (BagPasses(Db, P.Key, Filter))
		{
			Out.AddUnique(P.Key);
		}
	}
	return Out;
}

int32 SEICampScreen::BagLeft(const FString& Item) const
{
	const UEICampSubsystem* Camp = Owner.Get();
	const AEIPlayGameState* GS = Camp ? Camp->PlayState() : nullptr;
	const int32* N = GS ? GS->Bag.Find(Item) : nullptr;
	auto Count = [&Item](const TArray<FString>& Pile) { return Pile.FilterByPredicate([&Item](const FString& S) { return S == Item; }).Num(); };
	UEIGameDataSubsystem* Data = Camp && IsConstr() ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	if (Data && Data->IsOpen())
	{
		const std::string Id = TCHAR_TO_UTF8(*Item);
		const int32 InShop = Constr.preferShopMaterials && Id == "material." + Constr.mat ? GoodsStock(Item) : 0;
		return ei::camp::constrBagLeft(*Data->Game().db, Constr, Id, N ? *N : 0, InShop);
	}
	if (IsSpellConstr())
	{
		// A ready spell the shown hero knows lists once more than the bag holds.
		const FEICharacterView* U = Camp ? Camp->Character() : nullptr;
		const bool bKnown = U && Item.StartsWith(TEXT("spell:")) && U->Spells.Contains(Item.RightChop(6));
		return ei::camp::spellBagLeft(Spell, TCHAR_TO_UTF8(*Item), N ? *N : 0, bKnown);
	}
	if (IsSwap())
	{
		// The copies offered are already in the host's escrow.
		const ei::swap::Offer* Mine = SwapMine();
		const std::string Id = TCHAR_TO_UTF8(*Item);
		int32 Offered = 0;
		for (const std::string& S : Mine ? Mine->items : std::vector<std::string>())
		{
			Offered += S == Id ? 1 : 0;
		}
		return FMath::Max(0, (N ? *N : 0) + Offered - Count(SellPile));
	}
	return (N ? *N : 0) - Count(SellPile) - Count(RepairPile);
}

int32 SEICampScreen::GoodsStock(const FString& Item) const
{
	if (const UEICampSubsystem* Camp = Owner.Get())
	{
		++StockReads;
		for (const TPair<FString, int32>& P : Camp->ShopGoods())
		{
			if (P.Key == Item)
			{
				return P.Value;
			}
		}
	}
	return 0;
}

int32 SEICampScreen::GoodsLeft(const FString& Item) const
{
	return GoodsLeftOf(Item, GoodsStock(Item));
}

int32 SEICampScreen::GoodsLeftOf(const FString& Item, int32 Stock) const
{
	const UEICampSubsystem* Camp = Owner.Get();
	int32 N = Stock;
	// The constructor reserves the pieces that would be purchased.
	UEIGameDataSubsystem* Data = Camp && IsConstr() ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	const AEIPlayGameState* GS = Camp ? Camp->PlayState() : nullptr;
	if (Data && Data->IsOpen() && GS)
	{
		const int32* InBag = GS->Bag.Find(Item);
		N -= ei::camp::constrGoodsUsed(*Data->Game().db, Constr, TCHAR_TO_UTF8(*Item), InBag ? *InBag : 0, N);
	}
	N -= ei::camp::spellUsed(Spell, TCHAR_TO_UTF8(*Item), "shop");
	return N - BuyPile.FilterByPredicate([&Item](const FString& S) { return S == Item; }).Num();
}

ei::spells::Limits SEICampScreen::SpellLimits() const
{
	const UEICampSubsystem* Camp = Owner.Get();
	return Camp && !Spell.empty() ? Camp->PartyLimits(UTF8_TO_TCHAR(Spell.spell.c_str())) : ei::spells::Limits();
}

ei::spells::Limits SEICampScreen::SpellLimitsFor(const FString& Item) const
{
	const UEICampSubsystem* Camp = Owner.Get();
	if (!Camp || !Spell.empty())
	{
		return SpellLimits();
	}
	FString Code;
	return Item.Split(TEXT(":"), nullptr, &Code) ? Camp->PartyLimits(Code) : ei::spells::Limits();
}

FString SEICampScreen::SpellCellAt(float X, float Y, FString& Item, int32& Help) const
{
	Item.Reset();
	Help = -1;
	if (!IsSpellConstr())
	{
		return FString();
	}
	const FString Piece = UTF8_TO_TCHAR(Spell.item().c_str());
	if (ei::camp::spellReadyRect().contains(X, Y))
	{
		Item = Spell.ready ? Piece : FString();
		Help = ei::camp::SpellReadyHelp;
		return TEXT("sready");
	}
	if (ei::camp::spellKeyRect().contains(X, Y))
	{
		Item = Spell.ready ? FString() : Piece;
		Help = ei::camp::SpellKeyHelp;
		return TEXT("skey");
	}
	for (int32 I = 0; I < ei::camp::ConstrMatCells; ++I)
	{
		if (ei::camp::constrMatRect(I).contains(X, Y))
		{
			Item = size_t(I) < Spell.runes.size() ? FString(UTF8_TO_TCHAR(Spell.runes[size_t(I)].c_str())) : FString();
			Help = ei::camp::SpellRuneHelp;
			return TEXT("srune");
		}
	}
	// _limit_help: the limit lines.
	for (const bool bStamina : {false, true})
	{
		if (ei::camp::limitRect(bStamina).contains(X, Y))
		{
			Help = bStamina ? ei::camp::StaminaLimitHelp : ei::camp::KnowLimitHelp;
			return TEXT("limit");
		}
	}
	return FString();
}

FString SEICampScreen::ConstrCellAt(float X, float Y, FString& Item, int32& Help) const
{
	Item.Reset();
	Help = -1;
	if (!IsConstr())
	{
		return FString();
	}
	if (ei::camp::constrReadyBuilds(Constr) && ei::camp::constrPreviewRect().contains(X, Y))
	{
		Item = UTF8_TO_TCHAR(ConstrShown.result.c_str());
		return TEXT("cpreview");
	}
	const struct
	{
		const TCHAR* Key;
		ei::hud::Rect Rect;
		const std::string& Shown;
		int32 Help;
	} Cells[] = {{TEXT("cready"), ei::camp::constrReadyRect(), Constr.ready, ei::camp::ConstrReadyHelp},
		{TEXT("cbp"), ei::camp::constrBpRect(), ConstrShown.bp, ei::camp::ConstrBpHelp},
		{TEXT("cspell"), ei::camp::constrSpellRect(), ConstrShown.spell, ei::camp::ConstrSpellHelp}};
	for (const auto& C : Cells)
	{
		if (C.Rect.contains(X, Y))
		{
			Item = UTF8_TO_TCHAR(C.Shown.c_str());
			Help = C.Help;
			return C.Key;
		}
	}
	for (int32 I = 0; I < ei::camp::ConstrMatCells; ++I)
	{
		if (ei::camp::constrMatRect(I).contains(X, Y))
		{
			Item = I < ConstrShown.mats ? FString(UTF8_TO_TCHAR(ConstrShown.matUnit.c_str())) : FString();
			Help = ei::camp::ConstrMatHelp;
			return TEXT("cmat");
		}
	}
	return FString();
}

int32 SEICampScreen::Price(const FString& Item, bool bBuy) const
{
	const UEICampSubsystem* Camp = Owner.Get();
	UEIGameDataSubsystem* Data = Camp ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	if (!Data || !Data->IsOpen())
	{
		return 0;
	}
	++PriceLookups;
	const ei::Database& Db = *Data->Game().db;
	const std::string Id = TCHAR_TO_UTF8(*Item);
	const std::string K = ei::shops::kind(Db, Id);
	const bool bSpellish = K == "spell" || K == "keystone" || K == "rune";
	const ei::shops::Deal D = bBuy ? (bSpellish ? ei::shops::SpellBuy : ei::shops::Buy) : (bSpellish ? ei::shops::SpellSell : ei::shops::Sell);
	return ei::shops::dealPrice(Db, Id, D, ei::shops::coef(Camp->ShopId, Camp->ShopEdition()));
}

int32 SEICampScreen::RepairPrice(const FString& Item) const
{
	const UEICampSubsystem* Camp = Owner.Get();
	UEIGameDataSubsystem* Data = Camp ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	return Data && Data->IsOpen() ? ei::shops::dealPrice(*Data->Game().db, TCHAR_TO_UTF8(*Item), ei::shops::Repair, ei::shops::coef(Camp->ShopId, Camp->ShopEdition())) : 0;
}

ei::camp::TradeDeal SEICampScreen::Deal() const
{
	const UEICampSubsystem* Camp = Owner.Get();
	UEIGameDataSubsystem* Data = Camp ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	const AEIPlayGameState* GS = Camp ? Camp->PlayState() : nullptr;
	ei::camp::TradeDeal D;
	if (IsSpellConstr())
	{
		if (Data && Data->IsOpen())
		{
			// _spell_deal: Accept only while every staged piece is still there (AUD-a9b1e0c); settlement rechecks it.
			const bool bStocked = ei::camp::spellStocked(Spell,
				[this](const std::string& Id) { return int(BagLeft(UTF8_TO_TCHAR(Id.c_str()))); },
				[this](const std::string& Id) { return int(GoodsLeft(UTF8_TO_TCHAR(Id.c_str()))); });
			D = ei::camp::spellDeal(*Data->Game().db, Spell, ei::shops::coef(Camp->ShopId, Camp->ShopEdition()), SpellLimits(), bStocked);
		}
	}
	else if (IsConstr())
	{
		if (Data && Data->IsOpen())
		{
			// GitHub #131 case 2: a build the bag and the goods cannot supply is not offered.
			ei::shops::Goods HaveBag, HaveGoods;
			for (const TPair<FString, int32>& P : GS ? GS->Bag : TMap<FString, int32>())
			{
				HaveBag.push_back({TCHAR_TO_UTF8(*P.Key), P.Value});
			}
			for (const TPair<FString, int32>& P : Camp->ShopGoods())
			{
				HaveGoods.push_back({TCHAR_TO_UTF8(*P.Key), P.Value});
			}
			const bool bStocked = Constr.ready.empty() && !Constr.bp.empty() && !Constr.mat.empty()
				? ei::shops::constructStocked(*Data->Game().db, Constr.bp, Constr.mat, HaveBag, HaveGoods) : true;
			const int32 MaterialInShop = ei::shops::goodsCount(HaveGoods, "material." + Constr.mat);
			const int32 Cost = ei::shops::constrCost(*Data->Game().db, Constr.ready, Constr.bp, Constr.mat, Constr.spell,
				HaveBag, ei::shops::coef(Camp->ShopId, Camp->ShopEdition()), MaterialInShop, Constr.preferShopMaterials, Constr.readyFromShop);
			D = ei::camp::constrDeal(*Data->Game().db, Constr, Cost, bStocked);
		}
	}
	else if (IsRepair() || (Mode == TEXT("weapons") && Camp && Camp->ShopId != 0 && Camp->ItemGroup() && !Camp->NoConstr()))
	{
		std::vector<int> Prices;
		for (const FString& It : IsRepair() ? RepairPile : Camp->WornItems())
		{
			Prices.push_back(RepairPrice(It));
		}
		D = ei::camp::repairDeal(!IsRepair(), Prices);
	}
	else
	{
		// AUD-4d8604f: each copy is still quoted at its own rounded unit price, but an item's price is looked up once
		// per pile, not once per copy (a 4,096-copy pile priced the same item 4,096 times on every paint).
		std::vector<int> Buys, Sells;
		TMap<FString, int32> BuyPrice, SellPrice;
		for (const FString& It : BuyPile)
		{
			const int32* Known = BuyPrice.Find(It);
			Buys.push_back(Known ? *Known : BuyPrice.Add(It, Price(It, true)));
		}
		for (const FString& It : SellPile)
		{
			const int32* Known = SellPrice.Find(It);
			Sells.push_back(Known ? *Known : SellPrice.Add(It, Price(It, false)));
		}
		D = ei::camp::tradeDeal(TCHAR_TO_UTF8(*Mode), Buys, Sells);
	}
	if (IsSkills())
	{
		// deal_info "spells": the pending training's cost under its label (GitHub #292), ✓ and ✗ while there is one.
		const FTrainingDraft* Draft = DraftFor(Camp ? Camp->Character() : nullptr);
		return ei::camp::trainingDeal(Draft ? FMath::RoundToInt(Draft->Unit->Experience - Draft->Experience) : 0, Draft != nullptr);
	}
	// deal_info: outside the skills screen no deal beyond the purse.
	if (!IsSkills())
	{
		ei::camp::capDeal(D, GS ? GS->Money : 0);
	}
	return D;
}

bool SEICampScreen::TransferAvailable(const FString& Item, const FString& Where) const
{
	const UEICampSubsystem* Camp = Owner.Get();
	UEIGameDataSubsystem* Data = Camp ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	if (!IsTrade() || !Data || !Data->IsOpen() || Item.IsEmpty() || (Where != TEXT("shop") && Where != TEXT("bag")))
	{
		return false;
	}
	const ei::Database& Db = *Data->Game().db;
	const std::string Id = TCHAR_TO_UTF8(*Item);
	const bool bShop = Where == TEXT("shop");
	return ei::camp::tradeAccepts(TCHAR_TO_UTF8(*Mode), ei::shops::kind(Db, Id)) && ei::shops::tradeable(Db, Id)
		&& (bShop ? GoodsLeft(Item) : BagLeft(Item)) > 0
		&& ei::camp::pileAccepts(Utf8List(bShop ? BuyPile : SellPile), size_t(BuyPile.Num() + SellPile.Num()), Id);
}

bool SEICampScreen::StartHold(const FString& Item, const FString& Where, bool bShift)
{
	const UEICampSubsystem* Camp = Owner.Get();
	if (bShift || !Camp || !TransferAvailable(Item, Where))
	{
		return false;
	}
	Hold.start();
	HoldItem = Item;
	HoldWhere = Where;
	HoldMode = Mode;
	HoldShop = Camp->ShopId;
	return true;
}

void SEICampScreen::Move(const FString& Item, const FString& Where, bool bWhole)
{
	UEICampSubsystem* Camp = Owner.Get();
	UEIGameDataSubsystem* Data = Camp ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	if (Camp && IsSwap() && !Item.IsEmpty())
	{
		// _swap_move: a bag copy onto this player's offer (eight distinct
		// stacks), one of its copies back; the partner's pile takes no press.
		if (Where == TEXT("bag"))
		{
			TArray<FString> Next = SellPile;
			Next.Add(Item);
			const bool bQuest = Data && Data->IsOpen() && Data->Game().db && ei::play::itemKind(*Data->Game().db, TCHAR_TO_UTF8(*Item)) == "quest";
			if (bQuest || !ei::swap::pileFits(Utf8List(Next)) || BagLeft(Item) <= 0)
			{
				++PileRefusals;
				Camp->Sound(TEXT("buttons\\messbox\\cancel.wav"));
				return;
			}
			Camp->Sound(TEXT("buttons\\camp\\put_on.wav"));
			SellPile = MoveTemp(Next);
			++PileMoves;
			SwapPublish();
		}
		else if (Where == TEXT("sell") && SellPile.RemoveSingle(Item) > 0)
		{
			Camp->Sound(TEXT("buttons\\camp\\put_off.wav"));
			++PileMoves;
			Received(Item);
			SwapPublish();
		}
		return;
	}
	if (!Camp || !Data || !Data->IsOpen() || !ShowsGoods() || Item.IsEmpty())
	{
		return;
	}
	const ei::Database& Db = *Data->Game().db;
	const std::string Id = TCHAR_TO_UTF8(*Item);
	if (IsRepair())
	{
		// The repair pile's moves make no sound.
		if (Where == TEXT("bag") && ei::camp::repairPileAccepts(Id, size_t(RepairPile.Num())) && BagLeft(Item) > 0)
		{
			RepairPile.Add(Item);
			++PileMoves;
		}
		else if (Where == TEXT("rep") && RepairPile.RemoveSingle(Item) > 0)
		{
			++PileMoves;
		}
		else
		{
			++PileRefusals;
		}
		return;
	}
	if (IsSpellConstr())
	{
		// _move_now in the spell constructor, silent: a bag or goods piece the
		// pile takes (a ready spell from a bag copy first, else the hero's),
		// a rune back alone, the keystone or ready spell with the whole pile.
		bool bChanged = false;
		if (Where == TEXT("bag") || Where == TEXT("shop"))
		{
			const bool bBag = Where == TEXT("bag");
			std::string From = bBag ? "bag" : "shop";
			if (bBag && Item.StartsWith(TEXT("spell:")))
			{
				const AEIPlayGameState* GS = Camp->PlayState();
				const int32* InBag = GS ? GS->Bag.Find(Item) : nullptr;
				From = (InBag ? *InBag : 0) - ei::camp::spellUsed(Spell, Id, "bag") > 0 ? "bag" : "known";
			}
			bChanged = (bBag ? BagLeft(Item) : GoodsLeft(Item)) > 0 && ei::camp::spellTake(Db, Spell, Id, From, SpellLimitsFor(Item));
		}
		else
		{
			const bool bHad = !Spell.empty();
			const size_t Runes = Spell.runes.size();
			ei::camp::spellDrop(Spell, TCHAR_TO_UTF8(*Where), Id);
			bChanged = bHad != !Spell.empty() || Runes != Spell.runes.size();
		}
		bChanged ? ++PileMoves : ++PileRefusals;
		return;
	}
	if (IsConstr())
	{
		// _move_now in the item constructor, silent: a bag or goods item into
		// the pile, a pile cell's piece back.
		const ei::camp::ConstrPile Before = Constr;
		if (Where == TEXT("bag") || Where == TEXT("shop"))
		{
			const bool bBag = Where == TEXT("bag");
			if ((bBag ? BagLeft(Item) : GoodsLeft(Item)) > 0)
			{
				ei::camp::constrTake(Db, Constr, Id, bBag);
			}
			// GitHub #324 item 7: a red row item (the same rule as its tint) is refused with the cancel sound.
			if (Constr == Before && ei::camp::constrRefused(Db, Constr, Id))
			{
				++RefusalSounds;
				Camp->Sound(TEXT("buttons\\messbox\\cancel.wav"));
			}
		}
		else if (Where == TEXT("cpreview") && ei::camp::constrReadyBuilds(Constr))
		{
			// GitHub #131 case 4: the previewed item is taken as the accept button takes it, paying for the build;
			// one that cannot be made (money, stock) is refused and the pile stays.
			if (Deal().can)
			{
				++ReadyBuilds;
				Accept();
			}
			else
			{
				Camp->Sound(TEXT("buttons\\messbox\\cancel.wav"));
			}
		}
		else
		{
			ei::camp::constrDrop(Constr, TCHAR_TO_UTF8(*Where));
		}
		Constr == Before ? ++PileRefusals : ++PileMoves;
		ConstrShown = ConstrViewHeld(Db, Constr, Owner.Get());
		return;
	}
	const int32 Before = BuyPile.Num() + SellPile.Num();
	bool bChanged = false;
	if (Where == TEXT("shop") || Where == TEXT("bag"))
	{
		// Validated once, then the copies (Shift: the whole stack).
		const bool bShop = Where == TEXT("shop");
		TArray<FString>& Pile = bShop ? BuyPile : SellPile;
		if (TransferAvailable(Item, Where))
		{
			const int32 N = ei::camp::stackCount(bWhole, true, bShop ? GoodsLeft(Item) : BagLeft(Item), size_t(Before));
			for (int32 I = 0; I < N; ++I)
			{
				Pile.Add(Item);
			}
			bChanged = N > 0;
		}
	}
	else if (Where == TEXT("buy") || Where == TEXT("sell"))
	{
		TArray<FString>& Pile = Where == TEXT("buy") ? BuyPile : SellPile;
		const int32 N = ei::camp::stackCount(bWhole, false, Pile.FilterByPredicate([&Item](const FString& S) { return S == Item; }).Num(), 0);
		for (int32 I = 0; I < N; ++I)
		{
			Pile.RemoveSingle(Item);
		}
		bChanged = N > 0;
		// _rows_returned: back in the trader's goods or the bag.
		if (bChanged)
		{
			Where == TEXT("buy") ? ShopReceived(Item) : Received(Item);
		}
	}
	if (bChanged)
	{
		++PileMoves;
		Camp->Sound(Where == TEXT("shop") || Where == TEXT("bag") ? TEXT("buttons\\camp\\put_on.wav") : TEXT("buttons\\camp\\put_off.wav"));
	}
	else
	{
		++PileRefusals;
		Camp->Sound(TEXT("buttons\\messbox\\cancel.wav"));
	}
}

bool SEICampScreen::ApplyTrainingChoice(const FPendingTrain& Choice, ei::play::Training& Training, float& Experience) const
{
	if (!PerkPrices) return false;
	const std::string Code = TCHAR_TO_UTF8(*Choice.Target);
	if (Choice.bUnlearn) return ei::training::unlearnRank(*PerkPrices, Training, Experience, Choice.bPerk, Code);
	return Choice.bPerk ? PerkPrices->learn(Training, Experience, Code)
		: ei::training::raiseSkill(Training, Experience, ei::training::skillIndex(Code));
}

int32 SEICampScreen::DraftIndex(const FEICharacterView* Unit) const
{
	return Unit ? PendingTraining.IndexOfByPredicate([Unit](const FTrainingDraft& Draft) {
		return Draft.Unit->SameCharacter(*Unit);
	}) : INDEX_NONE;
}

const SEICampScreen::FTrainingDraft* SEICampScreen::DraftFor(const FEICharacterView* Unit) const
{
	const int32 Index = DraftIndex(Unit);
	return Index == INDEX_NONE ? nullptr : &PendingTraining[Index];
}

bool SEICampScreen::StageTraining(const FEICharacterView& Unit, bool bPerk, bool bUnlearn, const FString& Target)
{
	if (!Owner.IsValid() || !Owner->CampAvailable() || !Unit.IsAlive() || !Unit.HasTraining()) return false;
	const FPendingTrain Choice{bPerk, bUnlearn, Target};
	const int32 Index = DraftIndex(&Unit);
	ei::play::Training Training = Index == INDEX_NONE ? TrainingFrom(Unit) : PendingTraining[Index].Preview;
	float Experience = Index == INDEX_NONE ? Unit.Experience : PendingTraining[Index].Experience;
	if (!ApplyTrainingChoice(Choice, Training, Experience)) return false;
	FTrainingDraft& Draft = Index == INDEX_NONE ? PendingTraining.AddDefaulted_GetRef() : PendingTraining[Index];
	if (Index == INDEX_NONE) Draft.Unit = MakeShared<FEICharacterView>(Unit);
	Draft.Preview = MoveTemp(Training);
	Draft.Experience = Experience;
	Draft.Choices.Add(Choice);
	return true;
}

void SEICampScreen::DropTraining(const FEICharacterView* Unit)
{
	if (!Unit) PendingTraining.Reset();
	else if (const int32 Index = DraftIndex(Unit); Index != INDEX_NONE) PendingTraining.RemoveAtSwap(Index);
	HoldSkill.Reset();
}

void SEICampScreen::Accept()
{
	UEICampSubsystem* Camp = Owner.Get();
	if (Camp && IsSkills())
	{
		const FEICharacterView* Unit = Camp->Character();
		const FTrainingDraft* Draft = DraftFor(Unit);
		if (!Draft) return;
		if (!Unit->IsAlive() || !Unit->HasTraining() || !Camp->CampAvailable())
		{
			DropTraining(Unit);
			return;
		}
		// Recheck the complete deal against the current hero before issuing any training orders.
		ei::play::Training Training = TrainingFrom(*Unit);
		float Experience = Unit->Experience;
		for (const FPendingTrain& Choice : Draft->Choices)
		{
			if (!ApplyTrainingChoice(Choice, Training, Experience))
			{
				DropTraining(Unit);
				return;
			}
		}
		for (const FPendingTrain& Choice : Draft->Choices)
		{
			if (!Camp->TrainCharacter(*Unit,Choice.bPerk,Choice.bUnlearn,Choice.Target)) break;
		}
		Camp->Sound(TEXT("buttons\\camp\\buy.wav"));
		DropTraining(Unit);
		return;
	}
	if (!Camp || !Deal().can || Camp->GuestDealPending())
	{
		return;
	}
	if (IsSpellConstr())
	{
		// Session._spell_constr; the result takes the pile's place (taken
		// apart: the keystone and runes, built: the ready spell), all from the bag.
		FString Op;
		TArray<FString> Made;
		const bool bMade = Camp->SpellConstr(Spell, Op, Made);
		GuestSettled(uint8(ei::coopguest::Order::SpellConstr), bMade, bMade ? Op : FString(), bMade ? Made : TArray<FString>());
		return;
	}
	if (IsConstr())
	{
		// The ready item taken apart, else the item built; the spell is the
		// bag's container when there is one, else the hero's own.
		const AEIPlayGameState* GS = Camp->PlayState();
		bool bDone = false;
		if (!Constr.ready.empty())
		{
			bDone = Camp->Deconstruct(UTF8_TO_TCHAR(Constr.ready.c_str()), Constr.readyFromShop);
		}
		else
		{
			FString Enchant = UTF8_TO_TCHAR(Constr.spell.c_str());
			if (!Enchant.IsEmpty() && !(GS && GS->Bag.Contains(Enchant)))
			{
				Enchant.RemoveFromStart(TEXT("spell:"));
			}
			bDone = Camp->Construct(UTF8_TO_TCHAR(Constr.bp.c_str()), UTF8_TO_TCHAR(Constr.mat.c_str()), Enchant, Constr.preferShopMaterials);
		}
		// A refused build (short of material, money, or the trader's goods changed) keeps the blueprint and material
		// staged so the offer stays visible; only a settled deal clears the pile (AUD-a98a5f9). The host settles here,
		// a guest when the host's answer arrives: both through GuestSettled (ONE-502fe9a).
		GuestSettled(uint8(Constr.ready.empty() ? ei::coopguest::Order::Construct : ei::coopguest::Order::Deconstruct), bDone, FString(),
			bDone ? Camp->DealReceived : TArray<FString>());
		return;
	}
	if (IsRepair() || Mode == TEXT("weapons"))
	{
		const bool bRepaired = IsRepair() ? Camp->Repair(RepairPile) : Camp->RepairAll();
		GuestSettled(uint8(IsRepair() ? ei::coopguest::Order::Repair : ei::coopguest::Order::RepairAll), bRepaired, FString(), {});
		return;
	}
	if (!IsTrade())
	{
		return;
	}
	const bool bTraded = Camp->Trade(BuyPile, SellPile);
	GuestSettled(uint8(ei::coopguest::Order::Trade), bTraded, FString(), bTraded ? Camp->DealReceived : TArray<FString>());
}

void SEICampScreen::SettledSound(bool bSettled)
{
	if (UEICampSubsystem* Camp = Owner.Get(); Camp && *ei::camp::dealSettledSound(bSettled))
	{
		Camp->Sound(UTF8_TO_TCHAR(ei::camp::dealSettledSound(bSettled)));
	}
	++(bSettled ? DealsSettled : DealsRefused);
}

void SEICampScreen::GuestSettled(uint8 Kind, bool bDone, const FString& Op, const TArray<FString>& Made)
{
	UEICampSubsystem* Camp = Owner.Get();
	if (!Camp)
	{
		return;
	}
	using ei::coopguest::Order;
	if (Order(Kind) == Order::SpellConstr)
	{
		// CL-505: camp_view.gd constr_result: a refusal changes nothing and plays nothing, on every seat.
		if (!bDone || Made.IsEmpty())
		{
			SettledSound(false);
			return;
		}
		SettledSound(true);
		const std::string First = TCHAR_TO_UTF8(*Made[0].ToLower());
		Spell = ei::camp::SpellPile();
		Spell.ready = First.rfind("spell:", 0) == 0;
		Spell.spell = First.substr(Spell.ready ? 6 : 9);
		Spell.from = "bag";
		for (int32 I = 1; Op == TEXT("take_apart") && I < Made.Num(); ++I)
		{
			Spell.runes.push_back(TCHAR_TO_UTF8(*Made[I].ToLower()));
			Spell.runeFrom.push_back("bag");
		}
		return;
	}
	if (Order(Kind) == Order::Construct || Order(Kind) == Order::Deconstruct)
	{
		// One settlement for both seats: a refused build keeps the pile to correct, a settled one clears it.
		SettledSound(bDone);
		if (!bDone) return;
		// GitHub #324 item 4: the made item stays ready to take apart, the pieces stay to build again (before: the
		// pile emptied). Settled the same on both seats, from the host's pieces.
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Camp);
		Constr = Data && Data->IsOpen() && Data->Game().db
			? ei::camp::constrAfterDeal(*Data->Game().db, Order(Kind) == Order::Deconstruct, Utf8List(Made)) : ei::camp::ConstrPile();
		// The built item or the pieces arrive in the bag (Received: the filter's jump, the row in view; CL-504).
		for (const FString& It : Made) Received(It);
		ConstrShown = Data && Data->IsOpen() && Data->Game().db ? ConstrViewHeld(*Data->Game().db, Constr, Camp) : ei::camp::ConstrView();
		return;
	}
	// CL-505: camp_view.gd trade_result / repair_result keep a refused offer for correction, silently.
	SettledSound(bDone);
	if (!bDone) return;
	if (Order(Kind) == Order::Repair || Order(Kind) == Order::RepairAll)
	{
		RepairPile.Reset();
		return;
	}
	const TArray<FString> Sold = SellPile;
	ClearTradePiles();
	// The sale's pieces (not loot) arrive in the trader's goods (_expect_received("shop")).
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Camp);
	TSet<FString> Seen;
	for (const FString& It : Sold)
	{
		if (Data && Data->IsOpen() && Data->Game().db && ei::shops::kind(*Data->Game().db, TCHAR_TO_UTF8(*It)) != "loot" && !Seen.Contains(It))
		{
			Seen.Add(It);
			ShopReceived(It);
		}
	}
	// The bought pieces arrive in the bag (CL-504: before, only the host's own screen marked them).
	for (const FString& It : Made) Received(It);
}

void SEICampScreen::CancelDeal()
{
	if (IsSkills() && Owner.IsValid()) DropTraining(Owner->Character());
	ReturnPiles();
	ClearPiles();
}

void SEICampScreen::ClearPiles()
{
	ClearTradePiles();
	Constr = ei::camp::ConstrPile();
	Spell = ei::camp::SpellPile();
}

void SEICampScreen::ClearTradePiles()
{
	BuyPile.Reset();
	SellPile.Reset();
	RepairPile.Reset();
}

void SEICampScreen::KeepHeldPiles()
{
	const UEICampSubsystem* Camp = Owner.Get();
	const AEIPlayGameState* GS = Camp ? Camp->PlayState() : nullptr;
	const FEICharacterView* U = Camp ? Camp->Character() : nullptr;
	const ei::camp::HeldCount Held = [&](const std::string& Id, const std::string& From)
	{
		const FString Item = UTF8_TO_TCHAR(Id.c_str());
		if (From == "shop") return int(GoodsStock(Item));
		if (From == "known") return U && Item.StartsWith(TEXT("spell:")) && U->Spells.Contains(Item.RightChop(6)) ? 1 : 0;
		const int32* N = GS ? GS->Bag.Find(Item) : nullptr;
		return N ? int(*N) : 0;
	};
	ei::camp::constrKeepHeld(Constr, Held);
	ei::camp::spellKeepHeld(Spell, Held);
	++PilesKept;
}

void SEICampScreen::ScrollGoods(int32 Delta, bool bEdge)
{
	const int32 Set = SpellGoods() ? 1 : 0;
	const int32 Next = ei::camp::scrollTarget(GoodsScroll[Set], Delta, GoodsTotal - ei::camp::BagCells, bEdge);
	EdgeScrolls += bEdge ? 1 : 0;
	if (Next != GoodsScroll[Set])
	{
		GoodsScroll[Set] = Next;
		++Scrolls;
	}
}

void SEICampScreen::SetGoodsFilter(int32 F)
{
	const int32 Set = SpellGoods() ? 1 : 0;
	if (F < 0 || F >= 6 || F == GoodsFilter[Set])
	{
		return;
	}
	GoodsScrolls[Set][GoodsFilter[Set]] = GoodsScroll[Set];
	GoodsFilter[Set] = F;
	GoodsScroll[Set] = GoodsScrolls[Set][F];
	++FilterChanges;
}

void SEICampScreen::SetFilter(int32 F)
{
	if (F < 0 || F >= 6 || F == Filter)
	{
		return;
	}
	BagScrolls[Filter] = Scroll;
	Filter = F;
	Scroll = BagScrolls[F];
	++FilterChanges;
}

void SEICampScreen::Received(const FString& Item)
{
	UEICampSubsystem* Camp = Owner.Get();
	UEIGameDataSubsystem* Data = Camp ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	if (!Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	const ei::Database& Db = *Data->Game().db;
	// Option switch_filters (SwitchFilters): off, the row keeps its filter.
	if (EIOptions::Get("switch_filters") != 0)
	{
		SetFilter(ei::camp::receivedFilter(Filter, [this, &Db, &Item](int F) { return BagPasses(Db, Item, F); }));
	}
	else
	{
		++FiltersKept;
	}
	const TArray<FString> Row = BagList();
	Scroll = ei::camp::scrollTo(Row.IndexOfByPredicate([&Item](const FString& S) { return S.Equals(Item, ESearchCase::IgnoreCase); }), Scroll);
}

void SEICampScreen::ShopReceived(const FString& InItem)
{
	UEICampSubsystem* Camp = Owner.Get();
	UEIGameDataSubsystem* Data = Camp ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	if (!Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	const ei::Database& Db = *Data->Game().db;
	// Items.with_wear(it, 0.0): the trader keeps the piece repaired with its spent charge, the row looks for that
	// exact id (AUD-1a712c4: before, everything from the '@' was cut, so a charged sale was not found).
	const FString Item = UTF8_TO_TCHAR(ei::shops::repaired(TCHAR_TO_UTF8(*InItem.ToLower())).c_str());
	const std::string Id = TCHAR_TO_UTF8(*Item);
	const std::string K = ei::shops::kind(Db, Id);
	const bool bSpellish = K == "spell" || K == "keystone" || K == "rune";
	const int32 Set = bSpellish ? 1 : 0;
	++ShopArrivals;
	auto Passes = [this, &Db, &Id, bSpellish](int32 F)
	{
		return IsConstr() && F == ei::camp::ConstrGoodsFilter ? ei::camp::constrGoodsPasses(Db, Id) : ei::camp::goodsPasses(Db, Id, F, bSpellish);
	};
	if (EIOptions::Get("switch_filters") != 0 && !Passes(GoodsFilter[Set]))
	{
		for (int32 F = 0; F < 6; ++F)
		{
			if (Passes(F))
			{
				GoodsScrolls[Set][GoodsFilter[Set]] = GoodsScroll[Set];
				GoodsFilter[Set] = F;
				GoodsScroll[Set] = GoodsScrolls[Set][F];
				++FilterChanges;
				++ShopSwitches;
				break;
			}
		}
	}
	// The row as it now shows: scrolled so the piece is in view.
	int32 Index = 0, Found = -1;
	for (const TPair<FString, int32>& P : Camp->ShopGoods())
	{
		const std::string G = TCHAR_TO_UTF8(*P.Key);
		const std::string GK = ei::shops::kind(Db, G);
		const bool bGSpellish = GK == "spell" || GK == "keystone" || GK == "rune";
		const bool bGPasses = IsConstr() && GoodsFilter[Set] == ei::camp::ConstrGoodsFilter ? ei::camp::constrGoodsPasses(Db, G)
			: ei::camp::goodsPasses(Db, G, GoodsFilter[Set], bSpellish);
		if (bGSpellish != bSpellish || GoodsLeft(P.Key) <= 0 || !bGPasses)
		{
			continue;
		}
		if (P.Key.Equals(Item, ESearchCase::IgnoreCase))
		{
			Found = Index;
		}
		++Index;
	}
	if (Found >= 0)
	{
		GoodsScroll[Set] = ei::camp::scrollTo(Found, GoodsScroll[Set]);
	}
}

void SEICampScreen::ReturnPiles()
{
	const TArray<FString> Buys = BuyPile, Sells = SellPile;
	BuyPile.Reset();
	SellPile.Reset();
	TSet<FString> Seen;
	for (const FString& It : Buys)
	{
		if (!Seen.Contains(TEXT("s:") + It))
		{
			Seen.Add(TEXT("s:") + It);
			ShopReceived(It);
		}
	}
	for (const FString& It : Sells)
	{
		if (!Seen.Contains(TEXT("b:") + It))
		{
			Seen.Add(TEXT("b:") + It);
			Received(It);
		}
	}
}

void SEICampScreen::WheelGlide(bool bBag, int32 Delta)
{
	const int32 Set = SpellGoods() ? 1 : 0;
	ei::camp::RowGlide& Glide = bBag ? BagGlide : GoodsGlide[Set];
	const int32 First = bBag ? Scroll : GoodsScroll[Set];
	if (First != Glide.first())
	{
		Glide.jump(First);
	}
	Glide.nudge(Delta);
	++WheelGlides;
}

void SEICampScreen::ScrollBy(int32 Delta, bool bEdge)
{
	// _scroll_list: one cell, kept within the bag (Shift: its end).
	const int32 Next = ei::camp::scrollTarget(Scroll, Delta, BagTotal - ei::camp::BagCells, bEdge);
	EdgeScrolls += bEdge ? 1 : 0;
	if (Next != Scroll)
	{
		Scroll = Next;
		++Scrolls;
	}
}

bool SEICampScreen::ClickAt(float X, float Y, bool bShift)
{
	bClickShift = bShift;
	StopHolds();
	UEICampSubsystem* Camp = Owner.Get();
	if (!Camp)
	{
		return false;
	}
	++Clicks;
	// TURN_RECTS first: held, the arrow turns the hero (move.wav).
	if (const int32 Dir = Mode == TEXT("weapons") ? ei::camp::turnAt(X, Y) : 0)
	{
		TurnDir = Dir;
		++TurnPresses;
		Camp->Sound(TEXT("buttons\\camp\\move.wav"));
		return true;
	}
	// The hero widget's arrows.
	if (const int32 Step = bCanStepHero && IsHeroMode() ? ei::camp::heroStepAt(X, Y) : 0)
	{
		HoldSkill.Reset();
		Camp->StepHero(Step);
		return false;
	}
	// _press_side: Exit (transit.wav), a new mode (slot.wav), Accept (its
	// sound on the trade's result), Cancel (cancel.wav).
	const std::string Side = ei::camp::sideAt(Sides(), X, Y);
	if (IsSwap() && !Side.empty())
	{
		SwapSide(Side);
		return false;
	}
	if (Side == "exit")
	{
		Camp->Sound(TEXT("buttons\\globalmap\\transit.wav"));
		Camp->Close();
		return false;
	}
	if (Side == "accept")
	{
		Accept();
		return false;
	}
	if (Side == "cancel")
	{
		Camp->Sound(TEXT("buttons\\messbox\\cancel.wav"));
		CancelDeal();
		return false;
	}
	if (!Side.empty())
	{
		const FString M = UTF8_TO_TCHAR(Side.c_str());
		if (M != Mode)
		{
			Camp->Sound(TEXT("buttons\\camp\\slot.wav"));
			SetMode(M);
		}
		return false;
	}
	if (IsSkills() && PressSkill(X, Y))
	{
		return Repeat.active();
	}
	// _row_hit: the bag row's arrows scroll it (scroll.wav; held they
	// repeat), its filter buttons choose the filter (mode.wav).
	if (const int32 Arrow = ei::camp::rowArrowAt(X, Y))
	{
		Camp->Sound(TEXT("buttons\\camp\\scroll.wav"));
		BeginScroll(TEXT("bag"), Arrow, bShift);
		return Repeat.active() || BagGlide.hold != 0;
	}
	if (const int32 F = ei::camp::filterAt(X, Y); F >= 0)
	{
		Camp->Sound(TEXT("buttons\\camp\\mode.wav"));
		bFilterChosen = true;
		SetFilter(F);
		return false;
	}
	// The trader's goods row: its arrows and filters, then its cells and the
	// piles' cells move goods (the repair screen's goods only show).
	if (ShowsGoods())
	{
		if (const int32 Arrow = ei::camp::rowArrowAt(X, Y, 0))
		{
			Camp->Sound(TEXT("buttons\\camp\\scroll.wav"));
			BeginScroll(TEXT("shop"), Arrow, bShift);
			return Repeat.active() || GoodsGlide[SpellGoods() ? 1 : 0].hold != 0;
		}
		if (const int32 F = ei::camp::filterAt(X, Y, 0); F >= 0)
		{
			Camp->Sound(TEXT("buttons\\camp\\mode.wav"));
			SetGoodsFilter(F);
			return false;
		}
		for (int32 I = 0; I < ei::camp::BagCells; ++I)
		{
			if (!Goods[I].IsEmpty() && ei::hud::Rect{50.0f + float(I) * 100.0f, 0, 100, 100}.contains(X, Y))
			{
				SelectedId = Goods[I];
				if (IsTrade() || IsConstr() || IsSpellConstr())
				{
					Move(Goods[I], TEXT("shop"), bShift);
				}
				return StartHold(Goods[I], TEXT("shop"), bShift);
			}
		}
		FString ConstrItem;
		int32 ConstrHelp = -1;
		FString Key = ConstrCellAt(X, Y, ConstrItem, ConstrHelp);
		if (Key.IsEmpty())
		{
			Key = SpellCellAt(X, Y, ConstrItem, ConstrHelp);
		}
		if (!Key.IsEmpty() && !ConstrItem.IsEmpty())
		{
			SelectedId = ConstrItem;
			Move(ConstrItem, Key);
			return false;
		}
		if (!Key.IsEmpty() && EIOptions::Get("switch_filters") != 0)
		{
			// GH-337: CampPages::TopicClicked (game.exe 0x6110b0). Empty parts cycle the
			// corresponding stock tabs. A filled slot has already returned its piece above.
			const auto Cycle = [this](int32 First, int32 Count)
			{
				const int32 Current = GoodsFilter[SpellGoods() ? 1 : 0];
				SetGoodsFilter(Current >= First && Current < First + Count - 1 ? Current + 1 : First);
			};
			switch (ConstrHelp)
			{
			case ei::camp::ConstrReadyHelp:
			case ei::camp::SpellReadyHelp:
				SetFilter(2);
				SetGoodsFilter(5);
				break;
			case ei::camp::ConstrBpHelp:
				SetFilter(0);
				Cycle(0, 4);
				break;
			case ei::camp::ConstrMatHelp:
				SetFilter(0);
				SetGoodsFilter(4);
				break;
			case ei::camp::ConstrSpellHelp:
				SetFilter(2);
				break;
			case ei::camp::SpellKeyHelp:
				SetFilter(1);
				Cycle(0, 3);
				break;
			case ei::camp::SpellRuneHelp:
				SetFilter(1);
				Cycle(3, 2);
				break;
			}
			return false;
		}
		for (int32 I = 0; I < RepairPile.Num() && IsRepair(); ++I)
		{
			if (ei::camp::repairRect(I).contains(X, Y))
			{
				SelectedId = RepairPile[I];
				Move(RepairPile[I], TEXT("rep"));
				return false;
			}
		}
		for (int32 I = 0; I < ei::camp::PileCells && IsTrade(); ++I)
		{
			for (const bool bSell : {false, true})
			{
				const FString& Cell = bSell ? SellCells[I] : BuyCells[I];
				if (!Cell.IsEmpty() && ei::camp::pileRect(bSell, I).contains(X, Y))
				{
					SelectedId = Cell;
					Move(Cell, bSell ? TEXT("sell") : TEXT("buy"), bShift);
					return false;
				}
			}
		}
	}
	for (int32 I = 0; I < ei::camp::PileCells && IsSwap(); ++I)
	{
		if (!SellCells[I].IsEmpty() && ei::camp::pileRect(true, I).contains(X, Y))
		{
			SelectedId = SellCells[I];
			Move(SellCells[I], TEXT("sell"));
			return false;
		}
		if (!BuyCells[I].IsEmpty() && ei::camp::pileRect(false, I).contains(X, Y))
		{
			SelectedId = BuyCells[I];
			return false;
		}
	}
	for (int32 I = 0; I < ei::camp::BagCells; ++I)
	{
		if (!Bag[I].IsEmpty() && ei::camp::bagRect(I).contains(X, Y))
		{
			SelectedId = Bag[I];
			if (IsSwap())
			{
				Move(Bag[I], TEXT("bag"));
				return false;
			}
			if (ShowsGoods())
			{
				Move(Bag[I], TEXT("bag"), bShift);
				return StartHold(Bag[I], TEXT("bag"), bShift);
			}
			Camp->Press(Bag[I], TEXT("bag"));
			return false;
		}
	}
	for (int32 I = 0; I < ei::camp::TopCells; ++I)
	{
		if (!Top[I].IsEmpty() && ei::camp::topRect(I).contains(X, Y))
		{
			SelectedId = Top[I];
			Camp->Press(Top[I], IsSkills() ? TEXT("known") : I < 4 ? TEXT("worn") : TEXT("belt"));
			return false;
		}
	}
	for (int32 I = 0; I < ei::camp::ArmorSlots; ++I)
	{
		if (!Armor[I].IsEmpty() && ei::camp::armorRect(I).contains(X, Y))
		{
			SelectedId = Armor[I];
			Camp->Press(Armor[I], TEXT("worn"));
			return false;
		}
	}
	return false;
}

FString SEICampScreen::TipFor(float X, float Y)
{
	UEICampSubsystem* Camp = Owner.Get();
	UEIGameDataSubsystem* Data = Camp ? UEIGameDataSubsystem::Get(Camp) : nullptr;
	if (!Data || !Data->IsOpen())
	{
		return FString();
	}
	// A side button's or the bag row's ("tip <id>", all its lines: the title,
	// then the explanation), else a filled cell's.
	// The skills screen's own filter kinds have the remake's tips.
	if (const int32 F = ei::camp::filterAt(X, Y); ((IsSkills() || IsSpellShop()) && (F == 0 || F == 2)) || (IsSpellConstr() && F == 2))
	{
		return EIText::T(F == 0 ? TEXT("Spells, keystones and runes") : TEXT("Ready spells"));
	}
	// The constructor's own bag filter (0): the mode title. The goods' 5 keeps its "All items" (GitHub #136).
	if (IsConstr() && ei::camp::filterAt(X, Y) == ei::camp::ConstrBagFilter)
	{
		return Camp->Text(TEXT("mode_itemconstr"));
	}
	if (IsSpellConstr() && ei::camp::filterAt(X, Y) == ei::camp::ConstrBagFilter)
	{
		return Camp->Text(TEXT("mode_spellconstr"));
	}
	if (IsRepair() && ei::camp::filterAt(X, Y) == 2)
	{
		return EIText::T(TEXT("Damaged equipment"));
	}
	const std::string TipSide = IsSwap() ? ei::camp::sideAt(Sides(), X, Y) : std::string();
	if (const int32 Id = !TipSide.empty() ? ei::camp::swapTip(TipSide) : ei::camp::tipAt(Sides(), X, Y))
	{
		return FString(UTF8_TO_TCHAR(Data->Game().text("tip " + std::to_string(Id)).c_str())).TrimStartAndEnd();
	}
	if (ShowsGoods())
	{
		// The goods row's arrows and filters (the items' tips 21000 + f, the
		// spells' 21200 + f; their "ready spells" the remake's text).
		int32 Id = ei::camp::rowArrowAt(X, Y, 0) ? ei::camp::RowArrowTip : 0;
		if (const int32 F = ei::camp::filterAt(X, Y, 0); F >= 0)
		{
			if (SpellGoods() && F == 5)
			{
				return EIText::T(TEXT("Ready spells"));
			}
			Id = (SpellGoods() ? ei::camp::SpellGoodsTip : ei::camp::ItemGoodsTip) + F;
		}
		if (Id)
		{
			return FString(UTF8_TO_TCHAR(Data->Game().text("tip " + std::to_string(Id)).c_str())).TrimStartAndEnd();
		}
	}
	auto Cell = [Data](const FString& Item, int32 Count)
	{
		return Item.IsEmpty() ? FString()
			: FString(UTF8_TO_TCHAR(ei::camp::cellTip(ei::play::itemTitle(Data->Game(), TCHAR_TO_UTF8(*Item)), Count).c_str()));
	};
	for (int32 I = 0; I < ei::camp::BagCells && ShowsGoods(); ++I)
	{
		if (ei::hud::Rect{50.0f + float(I) * 100.0f, 0, 100, 100}.contains(X, Y))
		{
			return Cell(Goods[I], GoodsCounts[I]);
		}
	}
	FString ConstrItem;
	int32 ConstrHelp = -1;
	if (!ConstrCellAt(X, Y, ConstrItem, ConstrHelp).IsEmpty() || !SpellCellAt(X, Y, ConstrItem, ConstrHelp).IsEmpty())
	{
		return Cell(ConstrItem, 1);
	}
	for (int32 I = 0; I < RepairPile.Num() && IsRepair(); ++I)
	{
		if (ei::camp::repairRect(I).contains(X, Y))
		{
			return Cell(RepairPile[I], 1);
		}
	}
	for (int32 I = 0; I < ei::camp::PileCells && (IsTrade() || IsSwap()); ++I)
	{
		if (ei::camp::pileRect(false, I).contains(X, Y))
		{
			return Cell(BuyCells[I], 1);
		}
		if (ei::camp::pileRect(true, I).contains(X, Y))
		{
			return Cell(SellCells[I], 1);
		}
	}
	for (int32 I = 0; I < ei::camp::TopCells && IsHeroMode(); ++I)
	{
		if (ei::camp::topRect(I).contains(X, Y))
		{
			return Cell(Top[I], 1);
		}
	}
	for (int32 I = 0; I < ei::camp::ArmorSlots; ++I)
	{
		if (ei::camp::armorRect(I).contains(X, Y))
		{
			return Cell(Armor[I], 1);
		}
	}
	for (int32 I = 0; I < ei::camp::BagCells; ++I)
	{
		if (ei::camp::bagRect(I).contains(X, Y))
		{
			return Cell(Bag[I], BagCounts[I]);
		}
	}
	return FString();
}

FReply SEICampScreen::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	// Any press hides the tip and restarts its wait.
	Tip.press(FPlatformTime::Seconds());
	if (E.GetEffectingButton() == EKeys::LeftMouseButton && Hint.Click(Owner.Get(), G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale))
	{
		return FReply::Handled();  // the hint card's "?" / "x" / Guide
	}
	if (bResetDialog)
	{
		const int32 Row = E.GetEffectingButton() == EKeys::LeftMouseButton ? DialogRowAt(G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale) : -1;
		if (Row >= 0 && DialogRows[size_t(Row)].enabled)
		{
			ChooseReset(DialogRows[size_t(Row)].action);
		}
		return FReply::Handled();
	}
	if (E.GetEffectingButton() == EKeys::RightMouseButton && Mode == TEXT("weapons"))
	{
		const FVector2f P = To800(G, E);
		SelectCellAt(P.X, P.Y);
		return FReply::Handled();
	}
	if (E.GetEffectingButton() == EKeys::RightMouseButton && IsSkills())
	{
		const FVector2f P = To800(G, E);
		UnlearnAt(P.X, P.Y);
		return FReply::Handled();
	}
	if (E.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const FVector2f P = To800(G, E);
		if (ClickAt(P.X, P.Y, E.IsShiftDown()))
		{
			// A held arrow or cell captures the mouse: the release stops it anywhere.
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
	}
	return FReply::Handled();
}

FReply SEICampScreen::OnMouseButtonUp(const FGeometry&, const FPointerEvent& E)
{
	// Releasing the held command's own button stops it.
	if (E.GetEffectingButton() == (bHoldUnlearn ? EKeys::RightMouseButton : EKeys::LeftMouseButton))
	{
		HoldSkill.Reset();
	}
	if (E.GetEffectingButton() == EKeys::LeftMouseButton && (TurnDir != 0 || Repeat.active() || Hold.on || BagGlide.hold != 0 || GoodsGlide[0].hold != 0 || GoodsGlide[1].hold != 0))
	{
		TurnDir = 0;
		StopHolds();
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Handled();
}

void SEICampScreen::UpdateHover(float X, float Y)
{
	HoverItem.Reset();
	HoverHelp = -1;
	HoverRow = -1;
	bHoverRefund = false;
	const std::string Side = ei::camp::sideAt(Sides(), X, Y);
	if (!Side.empty())
	{
		HoverHelp = ei::camp::buttonHelp(Side);
		return;
	}
	// The cells in _content's order: the top row (or the goods row), the
	// armour (or the piles), the bag row.
	HoverSkill = -1;
	FString ConstrItem;
	int32 ConstrHelp = -1;
	if (!ConstrCellAt(X, Y, ConstrItem, ConstrHelp).IsEmpty() || !SpellCellAt(X, Y, ConstrItem, ConstrHelp).IsEmpty())
	{
		ConstrItem.IsEmpty() ? void(HoverHelp = ConstrHelp) : void(HoverItem = ConstrItem);
		return;
	}
	for (int32 I = 0; I < ei::camp::RepairCells && IsRepair(); ++I)
	{
		if (ei::camp::repairRect(I).contains(X, Y))
		{
			RepairPile.IsValidIndex(I) ? void(HoverItem = RepairPile[I]) : void(HoverHelp = ei::camp::RepairPileHelp);
			return;
		}
	}
	for (int32 I = 0; I < ei::camp::PileCells && IsSwap(); ++I)
	{
		for (const bool bSell : {false, true})
		{
			if (ei::camp::pileRect(bSell, I).contains(X, Y))
			{
				const FString& Cell = bSell ? SellCells[I] : BuyCells[I];
				Cell.IsEmpty() ? void(HoverHelp = ei::camp::swapPileHelp(bSell)) : void(HoverItem = Cell);
				return;
			}
		}
	}
	if (ShowsGoods())
	{
		for (int32 I = 0; I < ei::camp::BagCells; ++I)
		{
			if (ei::hud::Rect{50.0f + float(I) * 100.0f, 0, 100, 100}.contains(X, Y))
			{
				Goods[I].IsEmpty() ? void(HoverHelp = ei::camp::goodsHelp(SpellGoods())) : void(HoverItem = Goods[I]);
				return;
			}
		}
		for (int32 I = 0; I < ei::camp::PileCells && IsTrade(); ++I)
		{
			for (const bool bSell : {false, true})
			{
				if (ei::camp::pileRect(bSell, I).contains(X, Y))
				{
					const FString& Cell = bSell ? SellCells[I] : BuyCells[I];
					Cell.IsEmpty() ? void(HoverHelp = ei::camp::pileHelp(bSell, IsSpellShop())) : void(HoverItem = Cell);
					return;
				}
			}
		}
	}
	for (int32 I = 0; I < ei::camp::TopCells && IsHeroMode(); ++I)
	{
		if (ei::camp::topRect(I).contains(X, Y))
		{
			// _area_help: the spell slots' help is 1.
			Top[I].IsEmpty() ? void(HoverHelp = IsSkills() ? 1 : ei::camp::topHelp(I)) : void(HoverItem = Top[I]);
			return;
		}
	}
	for (int32 I = 0; I < ei::camp::ArmorSlots && Mode == TEXT("weapons"); ++I)
	{
		if (ei::camp::armorRect(I).contains(X, Y))
		{
			Armor[I].IsEmpty() ? void(HoverHelp = ei::camp::armorHelp(I)) : void(HoverItem = Armor[I]);
			return;
		}
	}
	for (int32 I = 0; I < ei::camp::BagCells; ++I)
	{
		if (ei::camp::bagRect(I).contains(X, Y))
		{
			Bag[I].IsEmpty() ? void(HoverHelp = ei::camp::BagHelp) : void(HoverItem = Bag[I]);
			return;
		}
	}
	// The skills widget's rows describe their skill or ability.
	if (IsSkills() && bShowRefund && Refund.rect.contains(X, Y))
	{
		bHoverRefund = true;
		return;
	}
	for (size_t I = 0; I < Skills.lines.size(); ++I)
	{
		if (Skills.lines[I].hit.contains(X, Y))
		{
			HoverSkill = int32(I);
			return;
		}
	}
	HoverRow = IsHeroMode() ? ei::camp::heroRowAt(X, Y, HeroRows.Num()) : -1;
	if (HeroRows.IsValidIndex(HoverRow) && HeroRows[HoverRow].helpTitle.empty())
	{
		HoverRow = -1;
	}
}

FReply SEICampScreen::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	if (bResetDialog)
	{
		DialogHover = DialogRowAt(G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale);
		return FReply::Handled();
	}
	if (bPointerHover)
	{
		const FVector2f P = To800(G, E);
		UpdateHover(P.X, P.Y);
		Pointer = P;
	}
	return FReply::Unhandled();
}

FReply SEICampScreen::OnMouseWheel(const FGeometry& G, const FPointerEvent& E)
{
	if (bResetDialog)
	{
		return FReply::Handled();
	}
	const FVector2f P = To800(G, E);
	const int32 Delta = E.GetWheelDelta() > 0.0f ? -1 : 1;
	if (P.Y >= 500.0f && P.Y < 600.0f)
	{
		Hold.stop();
		if (E.IsShiftDown()) ScrollBy(Delta, E.IsShiftDown());
		else WheelGlide(true, Delta);
	}
	else if (ShowsGoods() && P.Y >= 0.0f && P.Y < 100.0f)
	{
		Hold.stop();
		if (E.IsShiftDown()) ScrollGoods(Delta, true);
		else WheelGlide(false, Delta);
	}
	else if (const int32 List = IsSkills() ? ei::camp::skillListAt(P.X, P.Y) : 0)
	{
		ScrollSkills(List == 1, Delta, E.IsShiftDown());
	}
	return FReply::Handled();
}

FReply SEICampScreen::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
	Tip.press(FPlatformTime::Seconds());
	if (!bResetDialog && AEIPlayerController::OptionKeysNow(TEXT("tutorial_script")).Contains(E.GetKey()))
	{
		ScreenTutorial(true);  // InventoryPanel: the tutorial key, (1)
		return FReply::Handled();
	}
	// The dialog: Esc cancels (UiInput.is_cancel), Enter / Space press the
	// focused button, the arrows and Tab move the focus.
	if (bResetDialog)
	{
		const FKey Key = E.GetKey();
		if (Key == EKeys::Escape)
		{
			ChooseReset(2);
		}
		else if ((Key == EKeys::Enter || Key == EKeys::SpaceBar) && DialogRows.size() > size_t(FMath::Max(DialogFocus, 0)) && DialogFocus >= 0
			&& DialogRows[size_t(DialogFocus)].enabled)
		{
			ChooseReset(DialogRows[size_t(DialogFocus)].action);
		}
		else if (Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Tab)
		{
			MoveDialogFocus(Key == EKeys::Up || (Key == EKeys::Tab && E.IsShiftDown()) ? -1 : 1);
		}
		return FReply::Handled();
	}
	if (IsSwap())
	{
		// The swap screen: Esc withdraws the offer as Exit does; Backspace edits the money field.
		if (E.GetKey() == EKeys::Escape)
		{
			SwapSide("exit");
			return FReply::Handled();
		}
		if (E.GetKey() == EKeys::BackSpace && SwapType(0, true))
		{
			return FReply::Handled();
		}
	}
	// inventory_panel.gd: after the reset dialog and the swap's money field, Enter opens the chat line and Backspace
	// clears it in a network game.
	if ((E.GetKey() == EKeys::Enter || E.GetKey() == EKeys::BackSpace) && UEICoopFrontend::ChatKey(Owner.Get(), E))
	{
		return FReply::Handled();
	}
	// Esc leaves as Exit does; B toggles it shut (GameHUD.toggle_inventory).
	if (ClosesOn(E.GetKey()) && Owner.IsValid())
	{
		Owner->Close();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SEICampScreen::OnKeyChar(const FGeometry&, const FCharacterEvent& E)
{
	// swap_type: the money field's digits.
	const TCHAR Ch = E.GetCharacter();
	return IsSwap() && Ch >= TEXT('0') && Ch <= TEXT('9') && SwapType(Ch, false) ? FReply::Handled() : FReply::Unhandled();
}

int32 SEICampScreen::OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle&, bool) const
{
	PaintGeometry = IEIPadPanel::DesktopGeometry(Args, G);
	const float Scale = G.Scale;
	const FVector2f Abs = G.GetAbsolutePosition();
	const FVector2f Size = G.GetLocalSize() * Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	auto At = [&](const FSlateRect& R)
	{
		return G.ToPaintGeometry(FVector2f(R.Right - R.Left, R.Bottom - R.Top), FSlateLayoutTransform(1.0f / Scale, FVector2f(R.Left / Scale, R.Top / Scale)));
	};
	auto Px = [&](const ei::hud::Rect& R) { return FSlateRect(F.x(R.x), F.y(R.y), F.x(R.x) + R.w * F.k, F.y(R.y) + R.h * F.k); };
	// The bag and goods rows' cells, between their end arrows (x 50 to 750): what slides is drawn inside (GitHub #193).
	auto RowsClip = [&]() { return FSlateClippingZone(At(Px({50, 0, 700, 600}))); };
	// The original's black backdrop over the whole window.
	FSlateDrawElement::MakeBox(Out, Layer, At(FSlateRect(0, 0, Size.X, Size.Y)), FCoreStyle::Get().GetBrush("WhiteBrush"),
		ESlateDrawEffect::None, FLinearColor::Black);
	// _region: a sheet's UV rect (v counted from the unflipped sheet's bottom;
	// a negative size mirrors it) into an 800 x 600 rect.
	auto Region = [&](const ei::camp::Region& R, const FLinearColor& Tint, int32 L)
	{
		const FSlateBrush* Brush = BrushFor(UTF8_TO_TCHAR(R.texture.c_str()));
		if (!Brush)
		{
			return;
		}
		const FSlateRect D = Px(R.dest);
		const float U0 = R.uv.x / 256.0f, U1 = (R.uv.x + R.uv.w) / 256.0f;
		const float V0 = 1.0f - R.uv.y / 256.0f, V1 = 1.0f - (R.uv.y + R.uv.h) / 256.0f;
		const FColor C = Tint.ToFColor(true);
		const FVector2f P[4] = {{D.Left, D.Top}, {D.Right, D.Top}, {D.Right, D.Bottom}, {D.Left, D.Bottom}};
		const FVector2f UV[4] = {{U0, V0}, {U1, V0}, {U1, V1}, {U0, V1}};
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
		{
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), Abs + P[I], UV[I], C));
		}
		const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
		FSlateDrawElement::MakeCustomVerts(Out, L, FSlateApplication::Get().GetRenderer()->GetResourceHandle(*Brush), Verts, Indices, nullptr, 0, 0);
	};
	for (const ei::camp::Region& R : ei::camp::backdrop())
	{
		Region(R, FLinearColor::White, Layer + 1);
	}
	if (ShowsGoods())
	{
		// The goods row (the selected filter bright, the others at 0.6), its
		// filled cells' insets, the trade centre.
		const std::vector<ei::camp::Region> GoodsRow = ei::camp::goodsRow(GoodsScroll[SpellGoods() ? 1 : 0], GoodsTotal, SpellGoods());
		Out.PushClip(RowsClip());
		for (int32 I = 0; I <= ei::camp::BagCells; ++I)
		{
			if (I == ei::camp::BagCells && GoodsFrac <= 0.0f)
			{
				break;
			}
			ei::camp::Region C = GoodsRow[0];
			C.dest.x = 50.0f + (float(I) - GoodsFrac) * 100.0f;
			Region(C, FLinearColor::White, Layer + 1);
			if (!(I < ei::camp::BagCells ? Goods[I] : GoodsNext).IsEmpty())
			{
				Region({"campslots", {65.0f + (float(I) - GoodsFrac) * 100.0f, 15, 70, 70}, {157, 157, 70, 70}}, FLinearColor::White, Layer + 2);
			}
		}
		Out.PopClip();
		for (size_t I = ei::camp::BagCells; I < GoodsRow.size(); ++I)
		{
			const bool bDim = I >= size_t(ei::camp::BagCells + 2) && int32(I) - (ei::camp::BagCells + 2) != GoodsFilter[SpellGoods() ? 1 : 0];
			Region(GoodsRow[I], bDim ? FLinearColor(FColor(153, 153, 153)) : FLinearColor::White, Layer + 1);
		}
	}
	// The mode's centre (GH-301: the swap screen drew the dressing's slots and paperdoll under its trade centre).
	for (const ei::camp::Region& R : ei::camp::centre(TCHAR_TO_UTF8(*Mode)))
	{
		Region(R, FLinearColor::White, Layer + 1);
	}
	// GitHub #324/#326: with a blueprint, the material cells it still needs show a pulsing red frame (the original
	// constructor's 80 x 80 highlight, 5 px wide, its alpha going smoothly 130..240) and the cells it does not use a
	// still, neutral shade; filled cells show their material (ei::camp::constrCellState).
	if (IsConstr() && !ConstrShown.bp.empty())
	{
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
		const ei::camp::ConstrPulse Pulse = ei::camp::constrPulse(Args.GetCurrentTime());
		const FLinearColor PulseColour(0.55f + 0.35f * Pulse.p, 0.10f + 0.06f * Pulse.p, 0.06f, Pulse.alpha);
		for (int32 I = 0; I < ei::camp::ConstrMatCells; ++I)
		{
			const ei::hud::Rect C = ei::camp::constrMatRect(I);
			const float X = C.x + C.w * 0.5f - 40.0f, Y = C.y + C.h * 0.5f - 40.0f;
			switch (ei::camp::constrCellState(ConstrShown, I))
			{
			case ei::camp::ConstrCell::Needed:
				for (const ei::hud::Rect& Side : {ei::hud::Rect{X, Y, 80, 5}, ei::hud::Rect{X, Y + 75, 80, 5},
						ei::hud::Rect{X, Y + 5, 5, 70}, ei::hud::Rect{X + 75, Y + 5, 5, 70}})
				{
					FSlateDrawElement::MakeBox(Out, Layer + 2, At(Px(Side)), White, ESlateDrawEffect::None, PulseColour);
				}
				break;
			case ei::camp::ConstrCell::Unused:
				FSlateDrawElement::MakeBox(Out, Layer + 2, At(Px({X, Y, 80, 80})), White, ESlateDrawEffect::None,
					FLinearColor(0.0f, 0.0f, 0.0f, 0.45f));
				break;
			default:
				break;
			}
		}
	}
	const bool bBuildPreview = IsConstr() && ei::camp::constrReadyBuilds(Constr);
	if (bBuildPreview)
	{
		const ei::hud::Rect R = ei::camp::constrPreviewRect();
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
		FSlateDrawElement::MakeBox(Out, Layer + 1, At(Px(R)), White, ESlateDrawEffect::None, FLinearColor(FColor(108, 96, 71)));
		FSlateDrawElement::MakeBox(Out, Layer + 2, At(Px({R.x + 1, R.y + 1, R.w - 2, R.h - 2})), White,
			ESlateDrawEffect::None, FLinearColor(FColor(22, 20, 16)));
	}
	// The skills widget's cost plates and the lists' arrows.
	for (const ei::camp::SkillLine& L : Skills.lines)
	{
		if (L.plate)
		{
			const float PlateX = L.kind == ei::camp::SkillLine::Available ? 550.0f : 350.0f;
			Region({"campinfo", {PlateX, L.rect.y, 40, 15}, ei::camp::CostPlateUv}, FLinearColor::White, Layer + 2);
		}
	}
	for (const ei::camp::SkillLine& L : Skills.lines)
	{
		if (L.minus)
		{
			Region({"campinfo", ei::camp::unlearnArea(L), ei::camp::CostPlateUv}, FLinearColor::White, Layer + 2);
		}
	}
	if (IsSkills() && bShowRefund)
	{
		Region({"campinfo", Refund.rect, ei::camp::CostPlateUv}, FLinearColor::White, Layer + 2);
	}
	for (const ei::camp::SkillArrow& A : Skills.arrows)
	{
		Region({"campinfo", A.dest, A.uv}, FLinearColor::White, Layer + 2);
	}
	// The bag row: the selected filter bright, the others at 0.6.
	const std::vector<ei::camp::Region> Row = ei::camp::bagRow(Scroll, BagTotal);
	Out.PushClip(RowsClip());
	for (int32 I = 0; I <= ei::camp::BagCells; ++I)
	{
		if (I == ei::camp::BagCells && BagFrac <= 0.0f)
		{
			break;
		}
		ei::camp::Region C = Row[0];
		C.dest.x = 50.0f + (float(I) - BagFrac) * 100.0f;
		Region(C, FLinearColor::White, Layer + 1);
		if (!(I < ei::camp::BagCells ? Bag[I] : BagNext).IsEmpty())
		{
			ei::camp::Region In = ei::camp::filledInset(0);
			In.dest.x += (float(I) - BagFrac) * 100.0f;
			Region(In, FLinearColor::White, Layer + 2);
		}
	}
	Out.PopClip();
	for (size_t I = ei::camp::BagCells; I < Row.size(); ++I)
	{
		const bool bDim = I >= size_t(ei::camp::BagCells + 2) && int32(I) - (ei::camp::BagCells + 2) != Filter;
		Region(Row[I], bDim ? FLinearColor(FColor(153, 153, 153)) : FLinearColor::White, Layer + 1);
	}
	// The hero widget's name plate and arrows (the hero screens).
	for (const ei::camp::Region& R : IsHeroMode() ? ei::camp::heroPlate(bCanStepHero) : std::vector<ei::camp::Region>())
	{
		Region(R, FLinearColor::White, Layer + 2);
	}
	// The side buttons (the open mode bright; ui_active_buttons: Exit too; Accept /
	// Cancel at 0.5 unless the deal can be made / undone).
	const ei::camp::TradeDeal Dl = Deal();
	const std::vector<std::string> ShownSides = Sides();  // PAR-5c6eddb: once a paint, not once per side button
	for (const ei::camp::SideButton& B : ei::camp::sideButtons())
	{
		for (const std::string& Shown : ShownSides)
		{
			if (Shown == B.id)
			{
				// CampView._button_lit: off, the original's tint (the current mode alone is bright).
				const ei::swap::Offer* SwapOwn = IsSwap() ? SwapMine() : nullptr;
				const bool bSwapAgreed = SwapOwn && SwapOwn->agreed;
				const bool bLit = IsSwap() ? (B.id == "accept" && !bSwapAgreed) || (B.id == "cancel" && bSwapAgreed)
					: B.id == "accept" ? Dl.can : B.id == "cancel" ? Dl.cancel
					: ei::camp::sideLit(UTF8_TO_TCHAR(B.id.c_str()) == Mode, EIOptions::Get("ui_active_buttons") != 0, B.id == "exit");
				Region({"campinfo", B.dest, B.uv}, bLit ? FLinearColor::White : FLinearColor(FColor(128, 128, 128)), Layer + 2);
			}
		}
	}
	// The hero's figure, only inside the six depth-cleared rects (CAMP_CLIP):
	// each a part of the doll's view and of its render target.
	StaleSkips += bDoll && !DollLive.IsValid() ? 1 : 0;
	if (bDoll && DollLive.IsValid() && Mode == TEXT("weapons"))
	{
		const ei::hud::Rect& V = ei::camp::DollRect;
		for (const ei::hud::Rect& C : ei::camp::DollClip)
		{
			FSlateBrush Part = DollBrush;
			Part.SetUVRegion(FBox2f(FVector2f((C.x - V.x) / V.w, (C.y - V.y) / V.h), FVector2f((C.x + C.w - V.x) / V.w, (C.y + C.h - V.y) / V.h)));
			FSlateDrawElement::MakeBox(Out, Layer + 3, At(Px(C)), &Part, AEIPortraits::SlateEffect, FLinearColor::White);
		}
	}
	// The figures.
	for (const FView& V : Views)
	{
		if (!V.Live.IsValid())
		{
			++StaleSkips;
			continue;  // GitHub #197: its material is gone
		}
		if (V.Clip)
		{
			Out.PushClip(RowsClip());
		}
		FSlateDrawElement::MakeBox(Out, Layer + 3, At(FSlateRect(V.Pixels.x, V.Pixels.y, V.Pixels.x + V.Pixels.w, V.Pixels.y + V.Pixels.h)),
			&V.Brush, AEIPortraits::SlateEffect, V.Tint);
		// GitHub #239: the runes over the spell, from the 256 x 256 modifiers2 sheet (32 px glyphs, as the creation screen).
		for (int32 K = 0; K < V.Runes.Num() && K < int32(V.RuneCells.size()); ++K)
		{
			const ei::hud::Rect Glyph = ei::hud::runeGlyph(V.Runes[K], 256.0f);
			if (Glyph.w > 0.0f) Region({"modifiers2", V.RuneCells[size_t(K)], Glyph}, V.Tint, Layer + 3);
		}
		if (V.Clip)
		{
			Out.PopClip();
		}
	}
	// _t: font 0 / 1 texts with a shadow, left / right / centred in their rect
	// (two pixels wider); a left-aligned text too wide ends in "...", a
	// right-aligned one spills to the left.
	const float Shadow = FMath::Max(1.0f, FMath::RoundToFloat(F.k));
	const TSharedPtr<FSlateFontMeasure> Measure =
		FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	auto Text = [&](const ei::hud::Rect& R, FString S, const FLinearColor& Color, int32 Align, int32 Fi = 1)
	{
		if (S.IsEmpty())
		{
			return;
		}
		const int32 FontPx = ei::camp::fontPx(Fi, F.k);
		const FSlateFontInfo Font = EIUIFont::Info(FontPx);
		auto Width = [&](const FString& T) { return Measure.IsValid() ? float(Measure->Measure(T, Font).X) : float(T.Len() * FontPx) * 0.5f; };
		const FSlateRect Box = Px(R);
		const float Room = Box.Right - Box.Left + 2.0f;
		if (Align < 0 && Width(S) > Room)
		{
			while (S.Len() > 1 && Width(S + TEXT("...")) > Room)
			{
				S.LeftChopInline(1);
			}
			S += TEXT("...");
		}
		const float W = Width(S);
		const float X = Align < 0 ? Box.Left : Align > 0 ? Box.Right + 2.0f - W : (Box.Left + Box.Right + 2.0f - W) * 0.5f;
		const FSlateRect T(X, Box.Top, X + W + 4.0f * FontPx, Box.Top + 2.0f * FontPx);
		FSlateDrawElement::MakeText(Out, Layer + 4, At(T.OffsetBy(FVector2f(Shadow, Shadow))), S, Font, ESlateDrawEffect::None, EIUIFont::ShadowColor);
		FSlateDrawElement::MakeText(Out, Layer + 5, At(T), S, Font, ESlateDrawEffect::None, Color);
	};
	if (bBuildPreview)
	{
		const ei::hud::Rect R = ei::camp::constrPreviewRect();
		Text({R.x, R.y + 4, R.w, 15}, EIText::T(TEXT("Build preview")), EIUIFont::TextColor, 0);
	}
	if (const UEICampSubsystem* Camp = IsSwap() ? nullptr : Owner.Get())
	{
		const AEIPlayGameState* GS = Camp->PlayState();
		// The deal widget's purse and the mode's title.
		// _money_line: the skills screen shows the hero's unspent experience.
		const FEICharacterView* Hero = Camp->Character();
		Text({0, 410, 200, 20}, IsSkills() ? FString::Printf(TEXT("%s %d"), *Camp->Text(TEXT("camp_current_exp")), Hero ? int32(Hero->Experience) : 0)
			: FString::Printf(TEXT("%s %d"), *Camp->Text(TEXT("camp_current_money")), GS ? GS->Money : 0), FLinearColor::White, 0);
		// A deal: its label and "%+d" of minus its total.
		if (!Dl.label.empty())
		{
			Text({0, 430, 200, 20}, Camp->Text(UTF8_TO_TCHAR(Dl.label.c_str())), FLinearColor::White, 0);
			Text({0, 450, 200, 20}, UTF8_TO_TCHAR(ei::camp::dealAmount(Dl.total).c_str()), FLinearColor::White, 0);
		}
		// MODE_TITLES.
		Text({600, 410, 200, 20}, Camp->Text(IsSkills() ? TEXT("mode_spells") : Mode == TEXT("itemtrade") ? TEXT("mode_itemtrade")
			: Mode == TEXT("spelltrade") ? TEXT("mode_spelltrade") : IsRepair() ? TEXT("mode_itemrepair") : IsConstr() ? TEXT("mode_itemconstr")
			: IsSpellConstr() ? TEXT("mode_spellconstr") : TEXT("mode_weapons")), FLinearColor::White, 0);
		// _draw_constr_limits: with a keystone the party's best knowledge and
		// stamina with the pile's needs, else the labels alone.
		if (IsSpellConstr())
		{
			const FString Know = Camp->Text(TEXT("infoitem_35")), Stamina = Camp->Text(TEXT("infoitem_36"));
			UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Camp);
			if (Spell.empty() || Spell.ready || !Data || !Data->IsOpen())
			{
				Text({210, 450, 190, 20}, Know, EIUIFont::TextColor, -1);
				Text({210, 470, 190, 20}, Stamina, EIUIFont::TextColor, -1);
			}
			else
			{
				const ei::spells::Limits L = SpellLimits();
				const ei::spells::Sums Need = ei::camp::spellNeeds(*Data->Game().db, Spell);
				Text({210, 450, 190, 20}, FString::Printf(TEXT("%s %d (%d)"), *Know, L.know, int32(Need.complex)), EIUIFont::TextColor, -1);
				Text({210, 470, 190, 20}, FString::Printf(TEXT("%s %d (%d)"), *Stamina, L.stamina, int32(Need.mana)), EIUIFont::TextColor, -1);
			}
		}
	}
	// _wrap / _tb: word-wrapped lines (paragraphs at "\n") of a width in 800 x
	// 600 points, drawn h apart (a font line), at most MaxLines; returns the count.
	auto LineH = [&](int32 Fi)
	{
		const FSlateFontInfo Font = EIUIFont::Info(ei::camp::fontPx(Fi, F.k));
		return (Measure.IsValid() ? float(Measure->GetMaxCharacterHeight(Font)) : float(ei::camp::fontPx(Fi, F.k)) * 1.2f) / F.k;
	};
	auto Wrap = [&](const FString& S, float Width, int32 Fi)
	{
		const FSlateFontInfo Font = EIUIFont::Info(ei::camp::fontPx(Fi, F.k));
		TArray<FString> Out, Paras;
		S.Replace(TEXT("\r"), TEXT("")).ParseIntoArray(Paras, TEXT("\n"), false);
		for (const FString& Para : Paras)
		{
			TArray<FString> Words;
			Para.ParseIntoArray(Words, TEXT(" "), true);
			FString Line;
			for (const FString& Word : Words)
			{
				const FString T = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
				if (Line.IsEmpty() || !Measure.IsValid() || float(Measure->Measure(T, Font).X) <= Width * F.k)
				{
					Line = T;
				}
				else
				{
					Out.Add(Line);
					Line = Word;
				}
			}
			Out.Add(Line);
		}
		return Out;
	};
	auto TextBox = [&](float X, float Y, float W, const FString& S, int32 Fi, const FLinearColor& C, int32 MaxLines, int32 Align = 0)
	{
		const TArray<FString> Lines = Wrap(S, W, Fi);
		const int32 N = FMath::Min(Lines.Num(), MaxLines);
		const float H = LineH(Fi);
		for (int32 I = 0; I < N; ++I)
		{
			Text({X, Y + H * float(I), W, H}, Lines[I], C, Align, Fi);
		}
		return N;
	};
	// _draw_item_info at a widget's left edge (the right widget's, or the
	// left's for the constructor's result).
	auto ItemInfo = [&](float Left, const ei::play::ItemText& It)
	{
		const float H = LineH(0);
		const int32 NameLines = TextBox(Left, ei::camp::InfoTop, ei::camp::InfoWidth, UTF8_TO_TCHAR(It.name.c_str()), 0, FLinearColor::White, 2);
		float Y = FMath::Max(ei::camp::InfoTextTop, ei::camp::InfoTop + float(NameLines) * H + 4.0f);
		for (const std::string& R : It.rows)
		{
			Text({Left, Y, ei::camp::InfoWidth, 15}, UTF8_TO_TCHAR(R.c_str()), EIUIFont::TextColor, -1, 0);
			Y += FMath::Max(15.0f, H);
		}
		Y += It.gap;
		const FString Runes = UTF8_TO_TCHAR(It.wrap.c_str());
		const int32 RuneLines = Runes.IsEmpty() ? 0 : Wrap(Runes, ei::camp::InfoWidth, 0).Num();
		const ei::camp::InfoBudget B = ei::camp::infoBudget(Y, H, int(It.tail.size()), It.lines, RuneLines);
		if (!It.desc.empty() && B.desc > 0)
		{
			Y += float(TextBox(Left, Y, ei::camp::InfoWidth, UTF8_TO_TCHAR(It.desc.c_str()), 0, EIUIFont::TextColor, B.desc)) * H;
		}
		for (int32 I = 0; I < B.tail; ++I)
		{
			Text({Left, Y, ei::camp::InfoWidth, 15}, UTF8_TO_TCHAR(It.tail[size_t(I)].c_str()), EIUIFont::TextColor, -1, 0);
			Y += H;
		}
		// A spell's runes, left aligned, last.
		if (B.wrap > 0)
		{
			TextBox(Left, Y, ei::camp::InfoWidth, Runes, 0, EIUIFont::TextColor, B.wrap, -1);
		}
	};
	// The right widget: an item's info (_draw_item_info), else the help.
	if (!InfoId.IsEmpty())
	{
		ItemInfo(ei::camp::InfoLeft, Info);
	}
	else if (!DescTitle.IsEmpty() && bPlainDesc)
	{
		TextBox(615, 110, 170, DescTitle, 0, FLinearColor::White, 2);
		TextBox(615, 140, 170, DescBody, 0, EIUIFont::TextColor, 16);
	}
	else if (!DescTitle.IsEmpty() && bPerkDesc)
	{
		// _draw_perk_desc: the title (two lines), three rank blocks 45 apart,
		// the family's text from 290 (six lines).
		TextBox(615, 110, 170, DescTitle, 0, FLinearColor::White, 2);
		float Y = 140;
		for (const FRankText& R : DescRanks)
		{
			Text({615, Y, 170, 15}, R.Title, EIUIFont::TextColor, -1, 0);
			if (R.bKnown)
			{
				Text({615, Y, 170, 15}, Owner.IsValid() ? Owner->Text(TEXT("infoskill_21")) : FString(), EIUIFont::TextColor, 1, 0);
			}
			Text({615, Y + 15, 170, 15}, R.Effect, EIUIFont::TextColor, -1, 0);
			Text({615, Y + 30, 185, 15}, R.Cost, EIUIFont::TextColor, -1, 0);
			Y += 45;
		}
		TextBox(615, 290, 170, DescBody, 0, EIUIFont::TextColor, 6);
	}
	else if (!DescTitle.IsEmpty())
	{
		// _draw_skill_desc: the title, its numbers, the text 15 below them.
		TextBox(615, 110, 170, DescTitle, 0, FLinearColor::White, 2);
		float Y = 140;
		for (const FString& N : DescNumbers)
		{
			Text({615, Y, 170, 15}, N, EIUIFont::TextColor, -1, 0);
			Y += 15;
		}
		TextBox(615, Y + 15, 170, DescBody, 0, EIUIFont::TextColor, 13);
	}
	else if (!HelpTitle.IsEmpty() || !HelpText.IsEmpty())
	{
		TextBox(ei::camp::InfoLeft, ei::camp::InfoTop, ei::camp::InfoWidth, HelpTitle, 0, FLinearColor::White, 2);
		// A body part's armour per damage type (GitHub #132): label left, value right, 15 apart, the text 15 below.
		float Y = ei::camp::InfoTextTop;
		for (const TPair<FString, FString>& L : HelpLines)
		{
			Text({ei::camp::InfoLeft, Y, ei::camp::InfoWidth, 15}, L.Key, EIUIFont::TextColor, -1, 0);
			if (!L.Value.IsEmpty())
			{
				Text({ei::camp::InfoLeft, Y, ei::camp::InfoWidth, 15}, L.Value, EIUIFont::TextColor, 1, 0);
			}
			Y += 15;
		}
		TextBox(ei::camp::InfoLeft, HelpLines.IsEmpty() ? Y : Y + 15, ei::camp::InfoWidth, HelpText, 0, EIUIFont::TextColor, HelpLines.IsEmpty() ? 16 : 16 - HelpLines.Num() - 1);
	}
	// The trader's screens: the left widget's mode help (_draw_help), in the
	// item constructor the result's info while there is one.
	if (!ResultId.IsEmpty() && (IsConstr() || IsSpellConstr()))
	{
		ItemInfo(ei::camp::InfoLeft - 600.0f, ResultInfo);
	}
	else if (!IsHeroMode())
	{
		TextBox(15, 110, 170, ModeHelpTitle, 0, FLinearColor::White, 2);
		TextBox(15, 140, 170, ModeHelpText, 0, EIUIFont::TextColor, 16);
	}
	// _draw_hero: the name (font 1, white, centred), the rows (font 0) 15 apart.
	Text({0, 127, 200, 16}, IsHeroMode() ? HeroName : FString(), FLinearColor::White, 0);
	for (int32 I = 0; I < HeroRows.Num() && IsHeroMode(); ++I)
	{
		const ei::camp::HeroRow& HR = HeroRows[I];
		const ei::hud::Rect R{ei::camp::HeroRowLeft, ei::camp::HeroRowsTop + float(I) * ei::camp::HeroRowStep,
			(IsSkills() ? ei::camp::HeroRowRightSkills : ei::camp::HeroRowRight) - ei::camp::HeroRowLeft, 15};
		const FLinearColor C = HR.red ? FLinearColor(1.0f, 0.0f, 0.0f) : EIUIFont::TextColor;
		Text(R, UTF8_TO_TCHAR(HR.label.c_str()), C, -1, 0);
		Text(R, UTF8_TO_TCHAR(HR.value.c_str()), C, 1, 0);
	}
	// _draw_skills: the headings, each row's name, a skill's level, the cost
	// on its plate (dimmed while it cannot be paid).
	if (IsSkills() && Owner.IsValid())
	{
		const UEICampSubsystem* C = Owner.Get();
		Text({200, 110, 200, 15}, C->Text(TEXT("skills")), FLinearColor::White, 0, 0);
		Text({200, 305, 200, 15}, C->Text(TEXT("perks")), FLinearColor::White, 0, 0);
		Text({400, 110, 200, 15}, C->Text(TEXT("perks_av")), FLinearColor::White, 0, 0);
		const FLinearColor Dim(FColor(0x82, 0x82, 0x82));
		for (size_t I = 0; I < Skills.lines.size(); ++I)
		{
			const ei::camp::SkillLine& L = Skills.lines[I];
			Text(L.rect, SkillLabels.IsValidIndex(int32(I)) ? SkillLabels[int32(I)] : FString(), EIUIFont::TextColor, -1, 0);
			if (L.kind == ei::camp::SkillLine::Skill)
			{
				Text({L.rect.x - 40, L.rect.y, L.rect.w, L.rect.h}, FString::FromInt(L.level), EIUIFont::TextColor, 1, 0);
			}
			if (L.plate)
			{
				Text(L.rect, UTF8_TO_TCHAR(ei::training::costText(L.cost).c_str()), L.affordable ? EIUIFont::TextColor : Dim, 1, 0);
			}
			else if (L.minus)
			{
				Text(L.rect, TEXT("\u2212"), EIUIFont::TextColor, 1, 0);
			}
		}
		if (bShowRefund)
		{
			const ei::hud::Rect& R = Refund.rect;
			Text({R.x + 2, R.y + 6, R.w - 4, R.h - 8}, EIText::T(TEXT("Reset skills\u2026")), Refund.enabled ? EIUIFont::TextColor : Dim, 0, 0);
		}
		if (!DescUnlearn.IsEmpty())
		{
			TextBox(12, 300, 176, DescUnlearn, 0, EIUIFont::TextColor, 3);
		}
	}
	if (const UEICampSubsystem* Camp = IsSwap() ? Owner.Get() : nullptr)
	{
		// _draw_swap_side: the partner's answer and money, the money field
		// (its plate, its caret blinking), this player's purse and the label.
		const AEIPlayGameState* GS = Camp->PlayState();
		auto Lmp = [Camp](const TCHAR* Key, const TCHAR* Fallback) { return EIPlayerSwap::LmpText(Camp, Key, FString(), Fallback); };
		if (const ei::swap::Offer* Po = SwapPartner())
		{
			TextBox(20, 110, 160, Lmp(TEXT("xch_remote_header"), TEXT("Your partner's response to proposed swap:")), 1, FLinearColor::White, 2);
			Text({0, 150, 200, 20}, Po->agreed ? Lmp(TEXT("xch_remote_ok"), TEXT("Agreed")) : Lmp(TEXT("xch_remote_cancel"), TEXT("Do not agree")),
				EIUIFont::TextColor, 0);
			TextBox(20, 210, 160, Lmp(TEXT("xch_money_remote"), TEXT("Amount you are offered for a swap:")), 1, FLinearColor::White, 2);
			Text({0, 250, 200, 20}, FString::FromInt(Po->money), FLinearColor::White, 0);
		}
		Region({"campinfo", {0, 280, 100, 40}, {254, 34, -100, 40}}, FLinearColor::White, Layer + 2);
		Region({"campinfo", {100, 280, 100, 40}, {154, 34, 100, 40}}, FLinearColor::White, Layer + 2);
		TextBox(20, 310, 160, Lmp(TEXT("xch_money_offer"), TEXT("Amount you offered for a swap:")), 1, FLinearColor::White, 2);
		Text({0, 350, 200, 16}, SwapMoney, FLinearColor::White, 0);
		if (int64(FPlatformTime::Seconds() * 2.0) % 2 == 0)
		{
			const FSlateFontInfo Font = EIUIFont::Info(ei::camp::fontPx(1, F.k));
			const float W = Measure.IsValid() && !SwapMoney.IsEmpty() ? float(Measure->Measure(SwapMoney, Font).X) / F.k : 0.0f;
			FSlateDrawElement::MakeBox(Out, Layer + 5, At(Px({100.0f + W * 0.5f + 1.0f, 351, 1.5f, 14})), FCoreStyle::Get().GetBrush("WhiteBrush"),
				ESlateDrawEffect::None, FLinearColor(FColor(0xff, 0xb3, 0x31)));
		}
		Text({0, 410, 200, 20}, FString::Printf(TEXT("%s %d"), *Lmp(TEXT("xch_current_money"), TEXT("Your money:")), GS ? GS->Money : 0), FLinearColor::White, 0);
		Text({0, 430, 200, 20}, Lmp(TEXT("xch_accept"), TEXT("Confirm swap")), FLinearColor::White, 0);
	}
	// _draw_row_texts: a stack's count when it is not 1 and, in a trade
	// screen, the deal price of what the screen takes (the goods' buying,
	// the bag's selling price) at y + 65; the piles' counts and prices.
	// The bag and goods rows slide (GitHub #193): eight cells, each row a fraction of a cell along, inside the cells.
	Out.PushClip(RowsClip());
	for (int32 I = 0; I <= ei::camp::BagCells; ++I)
	{
		const bool bIn = I < ei::camp::BagCells;
		const FString& BagAt = bIn ? Bag[I] : (BagFrac > 0.0f ? BagNext : FString());
		const FString& GoodsAt = bIn ? Goods[I] : (GoodsFrac > 0.0f ? GoodsNext : FString());
		const int32 BagN = bIn ? BagCounts[I] : BagNextCount, GoodsN = bIn ? GoodsCounts[I] : GoodsNextCount;
		const float XB = 50.0f + (float(I) - BagFrac) * 100.0f, XG = 50.0f + (float(I) - GoodsFrac) * 100.0f;
		if (!BagAt.IsEmpty() && BagN != 1)
		{
			Text({XB + 15.0f, 515, 70, 20}, FString::FromInt(BagN), EIUIFont::TextColor, 1);
		}
		if (!GoodsAt.IsEmpty() && GoodsN != 1)
		{
			Text({XG + 15.0f, 15, 70, 20}, FString::FromInt(GoodsN), EIUIFont::TextColor, 1);
		}
		if ((IsTrade() || IsConstr() || IsSpellConstr()) && Owner.IsValid())
		{
			UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Owner.Get());
			const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
			// _row_accepts: the constructor prices the goods its pile takes now.
			const bool bGoodsPrice = Db && !GoodsAt.IsEmpty() && (IsConstr() ? ei::camp::constrAccepts(*Db, Constr, TCHAR_TO_UTF8(*GoodsAt), true)
				: IsSpellConstr() ? ei::camp::spellAccepts(*Db, Spell, TCHAR_TO_UTF8(*GoodsAt), SpellLimitsFor(GoodsAt))
				: ei::camp::tradeAccepts(TCHAR_TO_UTF8(*Mode), ei::shops::kind(*Db, TCHAR_TO_UTF8(*GoodsAt))));
			if (bGoodsPrice)
			{
				Text({XG + 15.0f, ei::camp::PriceOffset, 70, 20}, FString::FromInt(Price(GoodsAt, true)), EIUIFont::TextColor, 0);
			}
			if (IsTrade() && !BagAt.IsEmpty() && Db && ei::camp::tradeAccepts(TCHAR_TO_UTF8(*Mode), ei::shops::kind(*Db, TCHAR_TO_UTF8(*BagAt))))
			{
				Text({XB + 15.0f, 500.0f + ei::camp::PriceOffset, 70, 20}, FString::FromInt(Price(BagAt, false)), EIUIFont::TextColor, 0);
			}
		}
	}
	Out.PopClip();
	// The repair pile's prices.
	for (int32 I = 0; I < RepairPile.Num() && IsRepair(); ++I)
	{
		const ei::hud::Rect R = ei::camp::repairRect(I);
		Text({R.x + 15.0f, R.y + ei::camp::PriceOffset, 70, 20}, FString::FromInt(RepairPrice(RepairPile[I])), EIUIFont::TextColor, 0);
	}
	for (int32 I = 0; I < ei::camp::PileCells && (IsTrade() || IsSwap()); ++I)
	{
		for (const bool bSell : {false, true})
		{
			const FString& Cell = bSell ? SellCells[I] : BuyCells[I];
			if (Cell.IsEmpty())
			{
				continue;
			}
			const ei::hud::Rect R = ei::camp::pileRect(bSell, I);
			const int32 Count = (bSell ? SellPile : BuyPile).FilterByPredicate([&Cell](const FString& S) { return S == Cell; }).Num();
			if (Count > 1)
			{
				Text({R.x + 15.0f, R.y + 15.0f, 70, 20}, FString::FromInt(Count), EIUIFont::TextColor, 1);
			}
			if (IsSwap())
			{
				continue;  // quantities, without a shop's price
			}
			Text({R.x + 15.0f, R.y + ei::camp::PriceOffset, 70, 20}, FString::FromInt(Price(Cell, !bSell)), EIUIFont::TextColor, 0);
		}
	}
	// TipLayer._draw_tip: the box (filled, a 1-pixel frame) and its lines at
	// (6, 4) k one under another, the title's (wrapped) lines orange.
	if (!TipText.IsEmpty() && Measure.IsValid())
	{
		const float Kx = Size.X / 800.0f, Ky = Size.Y / 600.0f;
		const FSlateFontInfo Font = EIUIFont::Info(ei::hud::tipFontPx(Size.X));
		auto Hex = [](unsigned C) { return FLinearColor(FColor(uint8(C >> 16), uint8(C >> 8), uint8(C))); };
		TArray<FString> Paras, Lines;
		int32 TitleLines = 1;
		TipText.Replace(TEXT("\r"), TEXT("")).ParseIntoArray(Paras, TEXT("\n"), false);
		for (int32 P = 0; P < Paras.Num(); ++P)
		{
			TArray<FString> Words;
			Paras[P].ParseIntoArray(Words, TEXT(" "), false);
			FString Cur;
			for (const FString& Word : Words)
			{
				const FString Next = Cur.IsEmpty() ? Word : Cur + TEXT(" ") + Word;
				if (!Cur.IsEmpty() && float(Measure->Measure(Next, Font).X) > Size.X * ei::hud::TipWrap)
				{
					Lines.Add(Cur);
					TitleLines += P == 0 ? 1 : 0;
					Cur = Word;
				}
				else
				{
					Cur = Next;
				}
			}
			Lines.Add(Cur);
		}
		auto LineSize = [&](const FString& S) { return Measure->Measure(S.IsEmpty() ? FString(TEXT("w")) : S, Font); };
		float W = 0.0f, H = 0.0f;
		for (const FString& S : Lines)
		{
			W = FMath::Max(W, float(Measure->Measure(S, Font).X));
			H += float(LineSize(S).Y);
		}
		const ei::hud::Rect B = ei::hud::tipBox(TipAnchor.X, TipAnchor.Y, W, H, Size.X, Size.Y);
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
		const FLinearColor Title = Hex(ei::hud::TipTitle);
		FSlateDrawElement::MakeBox(Out, Layer + 7, At(FSlateRect(B.x, B.y, B.x + B.w, B.y + B.h)), White, ESlateDrawEffect::None, Hex(ei::hud::TipFill));
		const FSlateRect Edges[4] = {FSlateRect(B.x, B.y, B.x + B.w, B.y + 1.0f), FSlateRect(B.x, B.y + B.h - 1.0f, B.x + B.w, B.y + B.h),
			FSlateRect(B.x, B.y, B.x + 1.0f, B.y + B.h), FSlateRect(B.x + B.w - 1.0f, B.y, B.x + B.w, B.y + B.h)};
		for (const FSlateRect& E : Edges)
		{
			FSlateDrawElement::MakeBox(Out, Layer + 8, At(E), White, ESlateDrawEffect::None, Title);
		}
		float Y = B.y + 4.0f * Ky;
		for (int32 I = 0; I < Lines.Num(); ++I)
		{
			const FVector2D S = LineSize(Lines[I]);
			const float X = B.x + 6.0f * Kx;
			FSlateDrawElement::MakeText(Out, Layer + 9, At(FSlateRect(X, Y, X + float(S.X) + 4.0f, Y + float(S.Y))), Lines[I], Font,
				ESlateDrawEffect::None, I < TitleLines ? Title : Hex(ei::hud::TipBody));
			Y += float(S.Y);
		}
	}
	// TrainingResetDialog: the darkened screen (Interface800.dim_layer keeps
	// about 0.44 of the picture; it greys it too), the carved frame (PANEL
	// under saveload's border strip, 5 units), the black inset, then the rows:
	// the gold title, labels and notes centred with a 1-unit shadow, and the
	// stone buttons (CampaignChoices.StonePlate: saveload's rim and campinfo's
	// face, tiled at their source scale; 0.65 normal, 1.0 hovered, 0.4
	// disabled).
	if (bResetDialog && DialogLayout.Num() == int32(DialogRows.size()))
	{
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
		const float K = DialogK;
		const int32 L0 = Layer + 11;
		FSlateDrawElement::MakeBox(Out, L0, At(FSlateRect(0, 0, Size.X, Size.Y)), White, ESlateDrawEffect::None, FLinearColor(0, 0, 0, 0.5625f));
		// A textured quad in window pixels with sheet UVs (v from the sheet's bottom, as Region).
		auto Quad = [&](const FVector2f (&D)[4], const FVector2f (&Uv)[4], const FString& Sheet, const FLinearColor& Tint, int32 L)
		{
			const FSlateBrush* Brush = BrushFor(Sheet);
			if (!Brush)
			{
				return;
			}
			const FColor C = Tint.ToFColor(true);
			TArray<FSlateVertex> Verts;
			for (int32 I = 0; I < 4; ++I)
			{
				Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), Abs + D[I], FVector2f(Uv[I].X / 256.0f, 1.0f - Uv[I].Y / 256.0f), C));
			}
			const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
			FSlateDrawElement::MakeCustomVerts(Out, L, FSlateApplication::Get().GetRenderer()->GetResourceHandle(*Brush), Verts, Indices, nullptr, 0, 0);
		};
		// StonePlate._tile: whole source tiles from the rect's corner, the last clipped.
		auto Tile = [&](const FSlateRect& D, const ei::hud::Rect& Src, const FString& Sheet, const FLinearColor& Tint, int32 L)
		{
			const float Tw = Src.w * K, Th = Src.h * K;
			if (Tw <= 0.0f || Th <= 0.0f)
			{
				return;
			}
			for (float Y = D.Top; Y < D.Bottom - 0.01f; Y += Th)
			{
				for (float X = D.Left; X < D.Right - 0.01f; X += Tw)
				{
					const float W = FMath::Min(Tw, D.Right - X), H = FMath::Min(Th, D.Bottom - Y);
					const float U1 = Src.x + Src.w * W / Tw, V1 = Src.y + Src.h * H / Th;
					const FVector2f P[4] = {{X, Y}, {X + W, Y}, {X + W, Y + H}, {X, Y + H}};
					const FVector2f Uv[4] = {{Src.x, Src.y}, {U1, Src.y}, {U1, V1}, {Src.x, V1}};
					Quad(P, Uv, Sheet, Tint, L);
				}
			}
		};
		const FSlateRect S = DialogSurface;
		FSlateDrawElement::MakeBox(Out, L0 + 1, At(S), White, ESlateDrawEffect::None, FLinearColor(0, 0, 0, 160.0f / 255.0f));
		const float E = 5.0f * K;
		const FVector2f Corner[4] = {{S.Left, S.Top}, {S.Right, S.Top}, {S.Right, S.Bottom}, {S.Left, S.Bottom}};
		const FVector2f InnerC[4] = {{S.Left + E, S.Top + E}, {S.Right - E, S.Top + E}, {S.Right - E, S.Bottom - E}, {S.Left + E, S.Bottom - E}};
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const int32 Next = (Side + 1) % 4;
			const FVector2f D[4] = {Corner[Side], Corner[Next], InnerC[Next], InnerC[Side]};
			const FVector2f Uv[4] = {{2, 254}, {180, 254}, {180, 249}, {2, 249}};
			Quad(D, Uv, TEXT("saveload"), FLinearColor::White, L0 + 2);
		}
		FSlateDrawElement::MakeBox(Out, L0 + 2, At(FSlateRect(S.Left + E, S.Top + E, S.Right - E, S.Bottom - E)), White, ESlateDrawEffect::None, FLinearColor::Black);
		const FLinearColor Ink(FColor(0xe4, 0xd7, 0xa7)), Grey(FColor(0xa0, 0xa0, 0xa0)), Gold(FColor(0xff, 0xb3, 0x31)), Off(FColor(0x68, 0x68, 0x68));
		const FLinearColor Shade(FColor(8, 8, 8));
		const float Drop = FMath::Max(1.0f, FMath::RoundToFloat(K));
		for (int32 I = 0; I < DialogLayout.Num(); ++I)
		{
			const FDialogLine& Line = DialogLayout[I];
			const ei::camp::DialogRow& DRow = DialogRows[size_t(I)];
			const FSlateFontInfo Font = EIUIFont::Info(int32(Line.FontPx));
			FLinearColor Color = DRow.kind == ei::camp::DialogRow::Title ? Gold : DRow.kind == ei::camp::DialogRow::Note ? Grey : Ink;
			float Y = Line.Box.Top;
			if (DRow.kind == ei::camp::DialogRow::Button)
			{
				const bool bHot = DRow.enabled && (I == DialogHover);
				const float Light = !DRow.enabled ? 0.4f : bHot ? 1.0f : 0.65f;
				const FLinearColor Tint(Light, Light, Light);
				const FSlateRect B = Line.Box;
				// The rim's margins (12, 11, 7, 6 units) around the tiled face.
				const float Lm = 12.0f * K, Rm = 11.0f * K, Tm = 7.0f * K, Bm = 6.0f * K;
				Tile(FSlateRect(B.Left + Lm, B.Top + Tm, B.Right - Rm, B.Bottom - Bm), {14, 14, 100, 100}, TEXT("campinfo"), Tint, L0 + 3);
				const float Dx[4] = {B.Left, B.Left + Lm, B.Right - Rm, B.Right};
				const float Dy[4] = {B.Top, B.Top + Tm, B.Bottom - Bm, B.Bottom};
				const float Sx[4] = {122, 134, 241, 252};
				const float Sy[4] = {108, 115, 121, 127};
				for (int32 Ry = 0; Ry < 3; ++Ry)
				{
					for (int32 Rx = 0; Rx < 3; ++Rx)
					{
						if (Rx != 1 || Ry != 1)
						{
							Tile(FSlateRect(Dx[Rx], Dy[Ry], Dx[Rx + 1], Dy[Ry + 1]), {Sx[Rx], Sy[Ry], Sx[Rx + 1] - Sx[Rx], Sy[Ry + 1] - Sy[Ry]},
								TEXT("saveload"), Tint, L0 + 3);
						}
					}
				}
				Color = !DRow.enabled ? Off : (bHot || I == DialogFocus) ? Ink : Grey;
				if (I == DialogFocus)
				{
					// The focus style: a 1-unit TEXT outline 3 units inside.
					const float In = 3.0f * K, Bw = FMath::Max(1.0f, FMath::RoundToFloat(K));
					const FSlateRect Fr(B.Left + In, B.Top + In, B.Right - In, B.Bottom - In);
					for (const FSlateRect& Edge : {FSlateRect(Fr.Left, Fr.Top, Fr.Right, Fr.Top + Bw), FSlateRect(Fr.Left, Fr.Bottom - Bw, Fr.Right, Fr.Bottom),
							 FSlateRect(Fr.Left, Fr.Top, Fr.Left + Bw, Fr.Bottom), FSlateRect(Fr.Right - Bw, Fr.Top, Fr.Right, Fr.Bottom)})
					{
						FSlateDrawElement::MakeBox(Out, L0 + 4, At(Edge), White, ESlateDrawEffect::None, Ink);
					}
				}
				Y = (B.Top + B.Bottom - Line.LineH) * 0.5f;
			}
			for (const FString& Str : Line.Lines)
			{
				const float Wd = Measure.IsValid() ? float(Measure->Measure(Str, Font).X) : 0.0f;
				const float X = (Line.Box.Left + Line.Box.Right - Wd) * 0.5f;
				const FSlateRect T(X, Y, X + Wd + 4.0f * Line.FontPx, Y + 2.0f * Line.FontPx);
				FSlateDrawElement::MakeText(Out, L0 + 4, At(T.OffsetBy(FVector2f(Drop, Drop))), Str, Font, ESlateDrawEffect::None, Shade);
				FSlateDrawElement::MakeText(Out, L0 + 5, At(T), Str, Font, ESlateDrawEffect::None, Color);
				Y += Line.LineH;
			}
		}
		return L0 + 6;
	}
	// The page's hint (TutorialPanel in CampView): the shop's right description
	// column, 180 units wide from 610 with its bottom at 300 (by the frame's
	// width); retired as soon as an item or a description is hovered or picked.
	const bool bBusy = !HoverItem.IsEmpty() || !SelectedId.IsEmpty() || HoverHelp >= 0;
	if (bBusy && Hint.Hints.visible && !Hint.Hints.manual)
	{
		Hint.Hints.close(false, EITutorial::Progress());
	}
	Hint.Update(Owner.Get(), !bBusy && !bResetDialog);
	EITutorial::FLayout HL;
	HL.K = F.k;
	HL.Width = 180.0f;
	HL.X = F.x(610.0f);
	HL.Bottom = F.y(300.0f);
	Hint.Card = EITutorial::Lay(Hint.Hints, HL, EITutorial::DeviceFor(Owner.Get()));  // its help label for the device in use
	return EITutorial::Paint(Out, G, Layer + 10, Hint.Card);
}

void SEICampScreen::PadTargets(TArray<FBox2D>& Out) const
{
	if (PaintGeometry.GetLocalSize().Y <= 0.0f) return;
	const auto Add = [&](const ei::hud::Rect& R) { if (R.w > 0 && R.h > 0) Out.Add(FrameRect(PaintGeometry, R.x, R.y, R.x + R.w, R.y + R.h)); };
	const std::vector<std::string> Shown = Sides();
	for (const ei::camp::SideButton& B : ei::camp::sideButtons())
		if (std::find(Shown.begin(), Shown.end(), B.id) != Shown.end()) Add(B.dest);
	if (IsHeroMode())
		for (int32 I = 0; I < ei::camp::TopCells; ++I) Add(ei::camp::topRect(I));
	if (Mode == TEXT("weapons"))
		for (int32 I = 0; I < ei::camp::ArmorSlots; ++I) Add(ei::camp::armorRect(I));
	for (int32 I = 0; I < ei::camp::BagCells; ++I) Add(ei::camp::bagRect(I));
	if (ShowsGoods())
		for (int32 I = 0; I < ei::camp::BagCells; ++I) Add({50.0f + float(I) * 100.0f, 0, 100, 100});
	if (IsTrade() || IsSwap())
		for (int32 I = 0; I < ei::camp::PileCells; ++I) { Add(ei::camp::pileRect(false, I)); Add(ei::camp::pileRect(true, I)); }
	if (IsRepair())
		for (int32 I = 0; I < ei::camp::RepairCells; ++I) Add(ei::camp::repairRect(I));
	if (IsConstr())
	{
		Add(ei::camp::constrReadyRect()); Add(ei::camp::constrBpRect()); Add(ei::camp::constrSpellRect());
		if (ei::camp::constrReadyBuilds(Constr)) Add(ei::camp::constrPreviewRect());
	}
	if (IsSpellConstr()) { Add(ei::camp::spellReadyRect()); Add(ei::camp::spellKeyRect()); }
	if (IsConstr() || IsSpellConstr())
		for (int32 I = 0; I < ei::camp::ConstrMatCells; ++I) Add(ei::camp::constrMatRect(I));
	// The bag row (y 500) and, over goods, the trader's row (y 0): the filters and the scroll arrows.
	for (const float Y0 : {500.0f, 0.0f})
	{
		if (Y0 == 0.0f && !ShowsGoods()) continue;
		for (int32 I = 0; I < 6; ++I) { ei::hud::Rect R = ei::camp::filterRect(I); R.y += Y0; Add(R); }
		Add({30, Y0 + 35, 32, 30});
		Add({738, Y0 + 35, 32, 30});
	}
}

// ------------------------------------------------------------ the swap screen

const ei::swap::Offer* SEICampScreen::SwapMine() const
{
	const UEICampSubsystem* Camp = Owner.Get();
	const ei::swap::Table* T = Camp ? EIPlayerSwap::Offers(Camp) : nullptr;
	return T ? ei::swap::find(*T, EIPlayerSwap::Me(Camp)) : nullptr;
}

const ei::swap::Offer* SEICampScreen::SwapPartner() const
{
	const UEICampSubsystem* Camp = Owner.Get();
	const ei::swap::Table* T = Camp ? EIPlayerSwap::Offers(Camp) : nullptr;
	const int64 P = T ? ei::swap::partner(*T, EIPlayerSwap::Me(Camp)) : -1;
	return P >= 0 ? ei::swap::find(*T, P) : nullptr;
}

static TArray<FString> SwapItems(const ei::swap::Offer* O)
{
	TArray<FString> Out;
	for (const std::string& S : O ? O->items : std::vector<std::string>())
	{
		Out.Add(UTF8_TO_TCHAR(S.c_str()));
	}
	return Out;
}

void SEICampScreen::SwapOpen()
{
	SetMode(TEXT("swap"));
	SellPile = SwapItems(SwapMine());
	BuyPile = SwapItems(SwapPartner());
	SwapMoney.Reset();
	SwapSentAt = -10.0;
}

void SEICampScreen::SwapSync()
{
	BuyPile = SwapItems(SwapPartner());
	const ei::swap::Offer* Mine = SwapMine();
	if (!Mine || FPlatformTime::Seconds() - SwapSentAt < 0.75)
	{
		return;
	}
	const TArray<FString> Items = SwapItems(Mine);
	if (Items != SellPile)
	{
		SellPile = Items;
	}
	if (Mine->money != SwapMoneyValue())
	{
		SwapMoney = Mine->money > 0 ? FString::FromInt(Mine->money) : FString();
	}
}

int64 SEICampScreen::SwapMoneyValue() const
{
	return FMath::Clamp<int64>(SwapMoney.IsNumeric() ? FCString::Atoi64(*SwapMoney) : 0, 0, ei::swap::MoneyMax);
}

void SEICampScreen::SwapPublish()
{
	SwapSentAt = FPlatformTime::Seconds();
	++SwapSends;
	if (const UEICampSubsystem* Camp = Owner.Get())
	{
		EIPlayerSwap::Send(Camp, 2, 0, SellPile, SwapMoneyValue());
	}
}

bool SEICampScreen::SwapType(TCHAR Char, bool bBackspace)
{
	if (!IsSwap())
	{
		return false;
	}
	std::string Field = TCHAR_TO_UTF8(*SwapMoney);
	if (!ei::swap::moneyKey(Field, bBackspace ? '\b' : char(Char >= 0 && Char < 128 ? Char : 0)))
	{
		return false;
	}
	const FString Next = UTF8_TO_TCHAR(Field.c_str());
	if (Next != SwapMoney)
	{
		SwapMoney = Next;
		SwapPublish();
	}
	return true;
}

void SEICampScreen::SwapSide(const std::string& Side)
{
	UEICampSubsystem* Camp = Owner.Get();
	if (!Camp)
	{
		return;
	}
	const ei::swap::Offer* Mine = SwapMine();
	const ei::swap::Offer* Po = SwapPartner();
	const AEIPlayGameState* GS = Camp->PlayState();
	if (Side == "accept")
	{
		if (Mine && !Mine->agreed && Po && SwapMoneyValue() <= int64(GS ? GS->Money : 0))
		{
			Camp->Sound(TEXT("buttons\\camp\\buy.wav"));
			EIPlayerSwap::Send(Camp, 3, Po->rev);
		}
		else
		{
			Camp->Sound(TEXT("buttons\\messbox\\cancel.wav"));
		}
	}
	else if (Side == "cancel")
	{
		if (Mine && Mine->agreed)
		{
			Camp->Sound(TEXT("buttons\\messbox\\cancel.wav"));
			EIPlayerSwap::Send(Camp, 4);
		}
	}
	else if (Side == "exit")
	{
		Camp->Sound(TEXT("buttons\\globalmap\\transit.wav"));
		EIPlayerSwap::Send(Camp, 1);
	}
}
