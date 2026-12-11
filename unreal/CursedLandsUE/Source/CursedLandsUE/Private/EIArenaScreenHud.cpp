// The in-play HUD of ArenaPveScreen: offers, tools, reserves, badge, sidebar, standings.
#include "EIArenaScreen.h"
#include "EIArenaHealth.h"
#include "EIArenaState.h"
#include "EIArenaText.h"
#include "EIAudioSubsystem.h"
#include "EIFormats_arena_content.h"
#include "EIOptions.h"
#include "EIUnit.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"

using namespace EIArenaUi;
namespace aui = ei::arena::ui;

namespace
{
FLinearColor AccentOf(int32 Tier) { return Hex(aui::costAccent(Tier)); }
// ArenaCreatureCard.outline: 2 px ink edge and a soft drop.
TSharedRef<STextBlock> Outlined(const FString& Text, const FSlateFontInfo& Font, const FLinearColor& Ink)
{
	return SNew(STextBlock).Text(FText::FromString(Text)).Font(Font).ColorAndOpacity(Ink).ShadowOffset(FVector2D(0, 1)).ShadowColorAndOpacity(FLinearColor(0, 0, 0, .5f)).Visibility(EVisibility::HitTestInvisible);
}
TSharedRef<STextBlock> Plain(const FString& Text, const FSlateFontInfo& Font, const FLinearColor& Ink)
{
	return SNew(STextBlock).Text(FText::FromString(Text)).Font(Font).ColorAndOpacity(Ink).Visibility(EVisibility::HitTestInvisible);
}
FString TribeIcon(const std::string& Key) { return FString(TEXT("alliance_")) + UTF8_TO_TCHAR(Key.c_str()); }
}

TSharedRef<SWidget> SEIArenaScreen::BuildOffer(int32 Index)
{
	auto M = Mode.Get();
	auto Run = R();
	const auto& Offer = Run->shop[Index];
	const auto Size = HudSize();
	const double Width = aui::offerWidth(aui::shopWidth(Size.X), int32(Run->shop.size()));
	if (Offer.family < 0)
	{
		return SNew(SBox).WidthOverride(Width).HeightOverride(aui::OfferHeight).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[Plain(EIArenaText::T(TEXT("Recruited")), Sans(13), Muted())];
	}
	const auto& Family = ei::arena::families()[Offer.family];
	const FString Prototype = UTF8_TO_TCHAR(ei::arena::prototype(Offer.family, Offer.rank).c_str());
	const FString Title = M->CreatureTitle(Prototype, Offer.family, Offer.rank);
	const bool Enabled = Run->purchaseError(Index).empty();
	const int32 Cost = Run->offerCost(Offer);
	const FLinearColor Base = AccentOf(Family.tier);
	const FLinearColor Accent = Enabled ? Base : FMath::Lerp(Base, Muted(), .55f);
	int32 Copies = 0, Ranks[3] = {0, 0, 0};
	for (const auto& E : Run->army) if (E.family == Offer.family) { Ranks[FMath::Clamp(E.rank, 0, 2)]++; if (E.rank == Offer.rank) ++Copies; }
	const int32 Needed = ei::arena::evolutionCopies(Offer.family, Offer.rank);
	const bool Upgrade = Run->shopCompletesUpgrade(Index);
	const auto Represented = ei::arena::allianceCounts(Run->army);
	const FString HoverKey = FString::Printf(TEXT("preview:%s:offer%d"), *Prototype, Index);

	FString Caption;
	for (const auto& Key : ei::arena::traits(Offer.family))
		for (const auto& Rule : ei::arena::allianceRules()) if (Rule.key == Key) Caption += (Caption.IsEmpty() ? FString() : FString(TEXT(" · "))) + EIArenaText::T(Rule.name);
	const FString OfferHelp = Title + TEXT("\n") + Caption + TEXT("\n") + EIArenaText::Format(TEXT("%d gold"), Cost);
	auto Traits = SNew(SHorizontalBox);
	for (const auto& Key : ei::arena::traits(Offer.family))
	{
		const auto Count = Represented.find(Key);
		const bool On = Count != Represented.end() && Count->second > 0;
		const FLinearColor Tint = On ? Tribe(UTF8_TO_TCHAR(Key.c_str())) : Muted();
		Traits->AddSlot().AutoWidth()[SNew(SEIArenaIcon).Icon(TribeIcon(Key)).Size(18).Ink(Tint).Edge(OutlineInk()).Glow(On ? .9f : 0.f).GlowInk(Tint)];
	}
	auto Price = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[SNew(SEIArenaIcon).Icon(TEXT("coin")).Size(18).Ink(Accent).Edge(OutlineInk())]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Plain(FString::FromInt(Cost), Bold(17, 1, OutlineInk()), Enabled ? Paper() : Muted())];
	if ((Copies > 0 || Upgrade) && Needed > 0)
		Price->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 0, 0)[Plain(FString::Printf(TEXT("%d/%d"), FMath::Min(Copies, Needed), Needed), Sans(13, 1, OutlineInk()), Upgrade ? Hex(0x9bfff0) : Paper())];
	constexpr float PriceHeight = 49.0f, OwnershipHeight = 17.0f;
	auto Info = SNew(SBox).WidthOverride(96).HeightOverride(PriceHeight)
		[SNew(SEIArenaInfo).Accent(Accent).Highlighted_Lambda([this, HoverKey, Enabled] { return Enabled && Hover.key == TCHAR_TO_UTF8(*HoverKey); })
			[SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Price]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 2, 0, 0)[Traits]]];
	auto Column = SNew(SVerticalBox);
	const float FigureHeight = float(aui::OfferHeight) - 8 - 2 - PriceHeight - OwnershipHeight;
	const FLinearColor Glow = Upgrade ? Hex(0x9bfff0, .95f) : Family.tier >= 4 ? Base.CopyWithNewOpacity(.18f) : FLinearColor::Transparent;
	const auto Preview = Figure(FString::Printf(TEXT("offer/%d"), Index), Prototype, Offer.family, Offer.rank,
		float(Width) - 8, FigureHeight, -.4f, Enabled ? 1.f : .65f, false, Glow);
	Column->AddSlot().FillHeight(1)[Preview];
	if (Index == 0 && FParse::Param(FCommandLine::Get(), TEXT("EIArenaUpgradeProbe")))
	{
		ProbeOfferFrame = Info;
		ProbeOfferFigure = Preview;
	}
	Column->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(0, 2, 0, 0)[Info];
	auto Owned = SNew(SHorizontalBox);
	for (int32 Rank = 0; Rank < 3; ++Rank)
		if (Ranks[Rank] > 0)
		{
			Owned->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(Rank ? 6 : 0, 0, 2, 0)[EIArenaStars::Widget(Rank + 1, -1)];
			Owned->AddSlot().AutoWidth().VAlign(VAlign_Center)[Plain(FString::Printf(TEXT("×%d"), Ranks[Rank]), Sans(12, 1, OutlineInk()), Paper())];
		}
	// The offer keeps its figure and price-frame positions when an ownership row appears.
	Column->AddSlot().AutoHeight().HAlign(HAlign_Center)[SNew(SBox).HeightOverride(OwnershipHeight)
		.Padding(0, 2, 0, 0).VAlign(VAlign_Center)[Owned]];
	auto Face = SNew(SOverlay)
		+ SOverlay::Slot().Padding(4)[Column]
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(6, 4, 0, 0)[EIArenaStars::Widget(Offer.rank + 1, Offer.family)];
	if (Upgrade) Face->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 48, 5, 0)[SNew(SEIArenaUpArrow)];
	auto Card = SNew(SBox).WidthOverride(Width).HeightOverride(aui::OfferHeight)
		[Button(FString::Printf(TEXT("buy/%d"), Index), Face, [M, Index, this] { const auto Ranks = M->CompanyRanks(); M->Action(TEXT("buy"), Index); UEIAudioSubsystem::Ui(M, TEXT("buttons\\camp\\buy.wav")); if (!M->OnlineGuest()) M->PresentCompanyChange(Ranks, 0, 0, false); Hover.clear(); }, Enabled, OfferHelp, EButton::Flat, HoverKey, false, Title, nullptr)];
	// The lock floats over the offer without moving it.
	const FString LockIcon = Offer.locked ? TEXT("lock") : TEXT("unlock");
	auto Lock = SNew(SBox).WidthOverride(28).HeightOverride(28)
		[Button(FString::Printf(TEXT("lock/%d"), Index), SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SEIArenaIcon).Icon(LockIcon).Size(16).Ink(Offer.locked ? Gold() : Muted())],
			[M, Index] { M->Action(TEXT("lock"), Index); }, Run->canShop(), EIArenaText::T(Offer.locked ? TEXT("Unlock recruit") : TEXT("Lock recruit")), EButton::Icon, FString(), false, EIArenaText::T(Offer.locked ? TEXT("Unlock recruit") : TEXT("Lock recruit")))];
	auto Box = SNew(SOverlay)
		+ SOverlay::Slot()[Card]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 0, 2, 0)[Lock];
	(void)Family;
	return Box;
}

TSharedRef<SWidget> SEIArenaScreen::BuildShop()
{
	auto M = Mode.Get();
	auto Run = R();
	auto Row = SNew(SHorizontalBox);
	for (int32 I = 0; I < int32(Run->shop.size()); ++I)
		Row->AddSlot().AutoWidth().VAlign(VAlign_Top).Padding(I ? aui::OfferGap : 0, 0, 0, 0)[BuildOffer(I)];
	// ArenaRoundButton: refresh and company level, both gold-priced.
	const int32 Refresh = Run->refreshCost();
	bool AllLocked = !Run->shop.empty();
	for (const auto& O : Run->shop) if (!O.locked) AllLocked = false;
	const FString RefreshError = AllLocked ? EIArenaText::T(TEXT("Unlock an offer before refreshing.")) : EIArenaText::T(Run->spendingError(Refresh));
	FString RefreshHelp = EIArenaText::Format(TEXT("Refresh · %d gold"), Refresh) + TEXT("\n") + EIArenaText::T(TEXT("Refresh unlocked offers. All locked recruits stay."));
	if (!RefreshError.IsEmpty()) RefreshHelp += TEXT("\n") + RefreshError;
	const bool CanRefresh = Run->canShop() && RefreshError.IsEmpty();
	auto RefreshFace = SNew(SEIArenaRoundFace).Emblem(TEXT("refresh")).Price(Refresh).Enabled(CanRefresh).Active_Lambda([this] { return IsKeyHovered(TEXT("refresh")); });
	const int32 Needed = Run->levelNeeded();
	const bool CanTrain = Run->canShop() && Run->experience() < ei::arena::MaxTraining && Run->spendingError(ei::arena::ui::TrainingCost).empty();
	auto TrainFace = SNew(SEIArenaRoundFace).Value(FString::FromInt(Run->capacity())).Price(Needed == 0 ? -1 : ei::arena::ui::TrainingCost).Enabled(CanTrain)
		.Progress(Needed == 0 ? 1.f : float(Run->levelProgress()) / Needed)
		.Caption(Needed == 0 ? EIArenaText::T(TEXT("Max level")) : EIArenaText::Format(TEXT("XP %d/%d"), Run->levelProgress(), Needed)).Active_Lambda([this] { return IsKeyHovered(TEXT("train")); });
	auto Tools = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).WidthOverride(aui::ToolWidth).HeightOverride(aui::ToolHeight)[Button(TEXT("refresh"), RefreshFace, [M] { M->Action(TEXT("refresh")); UEIAudioSubsystem::Ui(M, M->State()->Message.IsEmpty() ? TEXT("buttons\\camp\\buy.wav") : TEXT("buttons\\messbox\\cancel.wav")); }, CanRefresh, RefreshHelp, EButton::Flat, FString(), false, EIArenaText::Format(TEXT("Refresh · %d gold"), Refresh), nullptr)]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, aui::ToolGap, 0, 0)[SNew(SBox).WidthOverride(aui::ToolWidth).HeightOverride(aui::ToolHeight)[Button(TEXT("train"), TrainFace, [M, Level = Run->capacity(), Training = Run->training] { M->Action(TEXT("train")); /* a guest's answer arrives with the host's state (OnlineTrainPending) */ if (!M->OnlineGuest()) M->PresentCompanyChange({}, Level, Training, true); }, CanTrain, FString(), EButton::Flat, TEXT("company"), false, EIArenaText::Format(TEXT("Level %d"), Run->capacity()), nullptr)]];
	auto Panel = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top)[Row]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(aui::ShopToolGap, 0, 0, 0)[Tools];
	ShopPanel = Panel;
	// The hovered offer's name, below the card, centred and allowed to overhang.
	auto Layer = SNew(SOverlay) + SOverlay::Slot().VAlign(VAlign_Top).HAlign(HAlign_Left)[Panel];
	const auto Size = HudSize();
	const double Width = aui::offerWidth(aui::shopWidth(Size.X), int32(Run->shop.size()));
	for (int32 I = 0; I < int32(Run->shop.size()); ++I)
	{
		const auto& O = Run->shop[I];
		if (O.family < 0) continue;
		const FString Prototype = UTF8_TO_TCHAR(ei::arena::prototype(O.family, O.rank).c_str());
		const FString Key = FString::Printf(TEXT("preview:%s:offer%d"), *Prototype, I);
		FString Name = Mode.Get()->CreatureTitle(Prototype, O.family, O.rank);
		Layer->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(I * (Width + aui::OfferGap) - 14, aui::OfferHeight + 4, 0, 0))
			[SNew(SBox).WidthOverride(Width + 28).HeightOverride(38).VAlign(VAlign_Center).Visibility_Lambda([this, Key] { return Hover.key == TCHAR_TO_UTF8(*Key) ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				[SNew(STextBlock).Text(FText::FromString(Name)).Font(Sans(14, 1, OutlineInk())).ColorAndOpacity(Paper()).Justification(ETextJustify::Center).AutoWrapText(true).ShadowOffset(FVector2D(0, 2)).ShadowColorAndOpacity(FLinearColor::Black)]];
	}
	// CL-229: in a narrow window the offers at their minimum width are wider than the room; the shop, its tools and
	// hovered names draw smaller together instead of running under the purse and Ready.
	return SNew(SDPIScaler).DPIScale(float(aui::shopScale(aui::shopWidth(Size.X), int32(Run->shop.size()))))[Layer];
}

TSharedRef<SWidget> SEIArenaScreen::BuildBench()
{
	auto M = Mode.Get();
	auto Run = R();
	auto& S = *M->State();
	auto Status = SNew(SVerticalBox);
	auto Heading = SNew(SBox).MinDesiredWidth(90).MinDesiredHeight(40).HAlign(HAlign_Center).VAlign(VAlign_Center)
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[SNew(SEIArenaIcon).Icon(TEXT("company")).Size(18).Ink(Paper()).Edge(OutlineInk())]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Outlined(EIArenaText::Format(TEXT("Army %d/%d"), Run->deployedCount(), Run->capacity()), Sans(16, 1, OutlineInk()), Paper())]];
	RegisterHover(Heading, TEXT("company"), FString());
	Status->AddSlot().AutoHeight()[Heading];
	Status->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(0, 1, 0, 0)[Outlined(EIArenaText::Format(TEXT("Reserves %d/%d"), Run->benchCount(), Run->benchLimit()), Sans(13, 1, OutlineInk()), Paper())];
	auto Slots = Run->reserveSlots();
	const auto Selected = Run->unit(S.Selected);
	const bool Returning = S.SelectedPlayer == 0 && Selected && Run->canShop() && (Run->stage == "prepare" || !Selected->deployed);
	const auto Size = HudSize();
	const double Offer = aui::offerWidth(aui::shopWidth(Size.X), FMath::Max(1, int32(Run->shop.size())));
	const double SlotWidth = aui::reserveSlotWidth(Size.X - aui::BenchLeft - aui::BenchRight, int32(Slots.size()), Offer);
	auto Row = SNew(SHorizontalBox);
	for (int32 I = 0; I < int32(Slots.size()); ++I)
	{
		const auto* E = Run->unit(Slots[I]);
		auto Face = SNew(SOverlay);
		const bool Active = E ? E->uid == S.Selected && S.SelectedPlayer == 0 : Returning;
		if (E)
		{
			const FString Prototype = UTF8_TO_TCHAR(E->prototype.c_str());
			Face->AddSlot().Padding(FMargin(0, 14, 0, 20))[Figure(FString::Printf(TEXT("reserve/%d"), E->uid), Prototype, E->family, E->rank, float(SlotWidth), 86)];
			Face->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(5, 1, 0, 0)[EIArenaStars::Widget(E->rank + 1, E->family)];
			if (Run->stage != "fight" && (!E->item.empty() || S.PickedItem > 0))
				Face->AddSlot().HAlign(S.PickedItem > 0 ? HAlign_Center : HAlign_Right).VAlign(S.PickedItem > 0 ? VAlign_Center : VAlign_Top).Padding(0, 0, S.PickedItem > 0 ? 0 : 2, 0)
					[SNew(SBox).WidthOverride(S.PickedItem > 0 ? aui::TargetSize : aui::BadgeSize).HeightOverride(S.PickedItem > 0 ? aui::TargetSize : aui::BadgeSize)
						[SNew(SEIArenaItemFace).Kind(UTF8_TO_TCHAR(E->item.c_str())).Size(S.PickedItem > 0 ? aui::TargetSize : aui::BadgeSize).Tier(E->item.empty() ? 0 : ei::arena::itemRule(E->item) ? ei::arena::itemRule(E->item)->tier : 0)]];
		}
		else if (Returning)
		{
			const FString Word = EIArenaText::T(TEXT("Return"));
			const bool Fits = EIArenaUi::Measure(Word, Sans(13)).X + 6 <= SlotWidth;
			Face->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Center)[Fits ? StaticCastSharedRef<SWidget>(Plain(Word, Sans(14), Paper())) : StaticCastSharedRef<SWidget>(SNew(SEIArenaIcon).Icon(TEXT("return")).Size(22).Ink(Paper()))];
		}
		// SlotLine, gold when this slot is the target or the selection.
		Face->AddSlot().HAlign(HAlign_Fill).VAlign(VAlign_Bottom).Padding(FMargin(10, 0, 10, 2))
			[SNew(SBox).HeightOverride(Active ? 2 : 1)[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Active ? Gold() : Hex(0xb8bfb8, .32f)).Visibility(EVisibility::HitTestInvisible)]];
		const FString Help = E ? FString() : EIArenaText::T(Returning ? TEXT("Move the selected creature to this reserve slot.") : TEXT("Recruits wait here until you deploy them."));
		const FString HoverKey = E ? FString::Printf(TEXT("preview:%s:%d"), UTF8_TO_TCHAR(E->prototype.c_str()), E->uid) : FString();
		const int32 Uid = E ? E->uid : 0;
		const bool Enabled = E ? Run->canShop() : Returning;
		Row->AddSlot().AutoWidth().Padding(I ? aui::SlotGap : 0, 0, 0, 0)
			[SNew(SBox).WidthOverride(SlotWidth).HeightOverride(aui::SlotHeight)
				[Button(FString::Printf(TEXT("reserve/%d"), I), Face, [M, I, Uid]
				{
					const auto& State = *M->State();
					const bool SelectingTarget = State.Watched == 0 && State.PickedItem > 0;
					const bool MovingUnit = State.Selected > 0 && State.SelectedPlayer == 0;
					if (Uid > 0 && (SelectingTarget || MovingUnit)) M->Action(TEXT("select"), Uid);
					else M->Action(TEXT("reserve"), I);
				}, Enabled, Help, EButton::Plain, HoverKey, false,
					E ? M->CreatureTitle(UTF8_TO_TCHAR(E->prototype.c_str()), E->family, E->rank) : EIArenaText::T(TEXT("Return")))]];
	}
	auto Column = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 0, 0, 4)[Status]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Row];
	BenchBar = Row;
	return Column;
}

TSharedRef<SWidget> SEIArenaScreen::BuildRoundBadge()
{
	auto M = Mode.Get();
	auto Run = R();
	auto Body = SNew(SVerticalBox);
	// Godot's label boxes are whole heights (23, 16, 18, 16) and its heading sits higher in its box.
	Body->AddSlot().AutoHeight()[SNew(SBox).MinDesiredHeight(24)[SNew(STextBlock).Font(Serif(20)).ColorAndOpacity(Paper()).Text_Lambda([this] { return FText::FromString(RoundTitle()); })]];
	Body->AddSlot().AutoHeight().Padding(0, 3, 0, 0)[SNew(SBox).MinDesiredHeight(16)[SNew(STextBlock).Font(Sans(14)).Text_Lambda([this] { return FText::FromString(PhaseText()); })
		.ColorAndOpacity_Lambda([this]() -> FSlateColor { auto Now = R(); return Now && Now->stage != "prepare" && Now->stage != "fight" ? Gold() : Muted(); })]];
	Body->AddSlot().AutoHeight().Padding(0, 3, 0, 0)[SNew(SBox).MinDesiredHeight(18)[SNew(STextBlock).Font(Sans(16)).Text_Lambda([this] { return FText::FromString(ClockText()); })
		.ColorAndOpacity_Lambda([this]() -> FSlateColor {
			if (!ClockUrgent()) return Gold();
			const float Alpha = .72f + .28f * (.5f + .5f * FMath::Cos(TimeNow * UE_TWO_PI * 1.5f));
			return Hex(0xff9377, Alpha); })]];
	if (League())
		Body->AddSlot().AutoHeight().Padding(0, 4.5f, 0, 0)[SNew(SBox).MinDesiredWidth(150)[SNew(STextBlock).Font(Sans(14)).ColorAndOpacity(Gold()).AutoWrapText(true).WrapTextAt(150).Text_Lambda([this] { auto State = Mode.Get()->State(); return FText::FromString(EncounterTitle(State->Watched)); })]];
	else
		Body->AddSlot().AutoHeight()[SNew(SSpacer)];
	TSharedRef<SWidget> Panel = SNew(SBox).MinDesiredWidth(160).MinDesiredHeight(44)
		[SNew(SEIArenaPanel).Surface(FLinearColor(.055f, .055f, .04f, .85f)).Strip(FrameTexture(M)).Pad(FMargin(12, 8, 12, 12))[Body]];
	RoundPanel = Panel;
	const FString Encounter = League() ? EncounterTitle(M->State()->Watched) : FString();
	RegisterHover(Panel, FString(), RoundTitle() + TEXT(" · ") + Encounter + TEXT("\n") + EIArenaText::T(TEXT("Seed %s")).Replace(TEXT("%s"), *LexToString(Run->runSeed)) + TEXT("\n") + EIArenaText::T(TEXT("Battles last at most 90 seconds. Ten seconds without damage ends a battle in a draw.")));
	return Panel;
}

TSharedRef<SWidget> SEIArenaScreen::BuildActions()
{
	auto M = Mode.Get();
	auto Run = R();
	auto& S = *M->State();
	const bool League_ = League() != nullptr;
	const auto Income = Run->incomePreview(Run->stage == "fight" ? Run->battleSavings : -1);
	auto Treasury = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Sans(19, 1, OutlineInk())).ColorAndOpacity(Paper()).Text_Lambda([this] { auto Now = R(); return FText::AsNumber(Now ? Now->gold : 0); })];
	if (Run->wave < Run->waveLimit)
		Treasury->AddSlot().AutoHeight()[Plain(EIArenaText::Format(TEXT("Income +%d"), Income.total()), Sans(12, 1, OutlineInk()), Paper())];
	const FString IncomeHelp = EIArenaText::T(TEXT("Bounty %d · Victory %d · Interest %d · Streak %d")).Replace(TEXT("Bounty %d"), TEXT("Bounty @0")) + TEXT("");
	auto Purse = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SEIArenaIcon).Icon(TEXT("coin")).Size(22).Ink(Paper()).Edge(OutlineInk())]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0, 0, 0)[Treasury]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0, 0, 0)[SNew(SEIArenaIcon).Icon(TEXT("life")).Size(22).Ink(Paper()).Edge(OutlineInk())]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0, 0, 0)[Plain(League_ ? FString::FromInt(Run->lives) : FString::Printf(TEXT("%d/3"), Run->lives), Sans(17, 1, OutlineInk()), Paper())];
	RegisterHover(Purse, FString(), EIArenaText::Fill(TEXT("Bounty %d · Victory %d · Interest %d · Streak %d"), {Income.base, Income.victory, Income.interest, Income.streak}) + TEXT("\n") + EIArenaText::T(TEXT("Savings earn 1 gold per 10, up to 5. Win three battles in a row for +1 gold, or six for +2. Defeat breaks the streak.")));
	auto Column = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[Purse];
	(void)IncomeHelp;
	if (Run->stage == "prepare")
	{
		const bool Online = M->OnlineSession();
		Column->AddSlot().AutoHeight().Padding(0, 10, 0, 0)
			[TextButton(TEXT("start"), EIArenaText::T(Online ? (M->OnlineOwnReady() ? TEXT("Not ready") : TEXT("Ready")) : TEXT("Start battle")), [M] { M->Action(TEXT("start")); }, !Run->preparingBattle && Run->deployedCount() > 0 && (!Online || Run->lives > 0),
				Online ? EIArenaText::T(TEXT("Start when every human is ready, or when the timer ends. Changing your army cancels ready.")) : FString(), EButton::Primary, 21, true, 152, 44)];
		if (!Run->pendingItems.empty())
			Column->AddSlot().AutoHeight().Padding(0, 6, 0, 0)
				[TextButton(TEXT("chooseitems"), EIArenaText::T(TEXT("Choose item")), [this] { OpenModal(ModalEquipment); },
					CanChooseEquipment(), FString(), EButton::Normal, 16, true, 152, 32)];
	}
	else if (!M->OnlineSession() || Run->stage == "fight")
	{
		auto Time = SNew(SHorizontalBox);
		if (!M->OnlineSession())
			Time->AddSlot().AutoWidth().Padding(0, 0, 12, 0)[IconButton(TEXT("pause"), S.bPaused ? TEXT("play") : TEXT("pause"), [M] { M->Action(TEXT("pause")); }, EIArenaText::T(S.bPaused ? TEXT("Resume") : TEXT("Pause")) + TEXT(" · ") + EIArenaText::T(TEXT("Space")), 44, 22, Paper(), Run->stage == "fight")];
		Time->AddSlot().AutoWidth()[TextButton(TEXT("speed"), FString::Printf(TEXT("%d×"), FMath::RoundToInt(S.Speed)), [M] { M->Action(TEXT("speed")); }, !M->OnlineSession() || M->OnlineServerSeat(0) == 0,
			EIArenaText::T(TEXT("Battle speed")) + TEXT("\n") + EIArenaText::T(M->OnlineSession() ? TEXT("The host controls battle speed for everyone.") : TEXT("Click to switch between normal and double speed. This choice is remembered for all runs.")), EButton::Normal, 16, false, 66, 44)];
		Column->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(0, 10, 0, 0)[Time];
	}
	TSharedRef<SWidget> Panel = SNew(SBox).MinDesiredWidth(196)[Column];
	ActionsPanel = Panel;
	return Panel;
}

TSharedRef<SWidget> SEIArenaScreen::BuildAlliances()
{
	auto M = Mode.Get();
	const auto Counts = ei::arena::allianceCounts(FieldArmy());
	auto Grid = SNew(SGridPanel);
	int32 Index = 0;
	for (const auto& Rule : ei::arena::allianceRules())
	{
		const auto Found = Counts.find(Rule.key);
		const int32 Count = Found == Counts.end() ? 0 : Found->second;
		const FString Key = UTF8_TO_TCHAR(Rule.key.c_str());
		TArray<int32> Thresholds;
		for (int32 T : Rule.thresholds) Thresholds.Add(T);
		const FString Help = EIArenaText::T(Rule.name) + FString::Printf(TEXT(" · %d/%d\n"), Count, ei::arena::allianceTarget(Rule.key, Count)) + EIArenaText::AllianceEffect(Rule.key, ei::arena::allianceRank(Rule.key, Count));
		Grid->AddSlot(Index % 3, Index / 3).Padding(Index % 3 ? 10 : 0, Index / 3 ? 6 : 0, 0, 0)
			[SNew(SBox).WidthOverride(70).HeightOverride(50)
				[Button(TEXT("alliance/") + Key, SNew(SEIArenaBadgeFace).Key(Key).Count(Count).Thresholds(Thresholds), [this, Key] { Hover.pin(TCHAR_TO_UTF8(*(TEXT("alliance:") + Key))); BuildRail(TEXT("alliance:") + Key); }, true, Help, EButton::Flat, TEXT("alliance:") + Key, false, EIArenaText::T(Rule.name))]];
		++Index;
	}
	(void)M;
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Outlined(EIArenaText::T(TEXT("Alliances")), Serif(21, 1, OutlineInk()), Gold())]
		+ SVerticalBox::Slot().AutoHeight()[Grid];
}

TSharedRef<SWidget> SEIArenaScreen::BuildItemTray()
{
	auto M = Mode.Get();
	auto Run = R();
	auto& S = *M->State();
	const bool Editable = Run->stage == "prepare" && !Run->preparingBattle && Run->canShop() && S.Watched == 0 && !S.bOverview && Modal == ModalNone;
	const FString Rule = EIArenaText::T(Editable ? TEXT("Click an item, then a creature. You can also drag items onto creatures.") : TEXT("Equipment is locked during combat. You can inspect every item."));
	auto Heading = Outlined(EIArenaText::T(TEXT("Items")), Serif(19, 1, OutlineInk()), Gold());
	RegisterHover(Heading, FString(), Rule + TEXT("\n") + EIArenaText::T(Run->items.empty() ? TEXT("No equipment yet. Rewards arrive after round 3, then after every fifth round.") : TEXT("One item per creature. Change equipment during preparation.")));
	auto Box = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Heading];
	if (Run->items.empty())
	{
		Box->AddSlot().AutoHeight().Padding(0, aui::TrayGap, 0, 0)[Outlined(EIArenaText::T(TEXT("No items yet")), Sans(14, 1, OutlineInk()), Paper())];
		return Box;
	}
	auto Grid = SNew(SGridPanel);
	for (int32 I = 0; I < int32(Run->items.size()); ++I)
	{
		const auto& Item = Run->items[I];
		const FString Kind = UTF8_TO_TCHAR(Item.kind.c_str());
		const auto* ItemRule = ei::arena::itemRule(Item.kind);
		const auto* Holder = Run->unit(Item.unitUid);
		const FString Carrier = Holder ? EIArenaText::T(TEXT("Equipped by %s")).Replace(TEXT("%s"), *M->CreatureTitle(UTF8_TO_TCHAR(Holder->prototype.c_str()), Holder->family, Holder->rank)) : EIArenaText::T(TEXT("In inventory"));
		const FString Title = ItemRule ? EIArenaText::T(ItemRule->name) : FString();
		const int32 Uid = Item.uid;
		auto Slot = SNew(SBox).WidthOverride(aui::TraySize).HeightOverride(aui::TraySize)
			[Button(FString::Printf(TEXT("item/%d"), Uid), SNew(SEIArenaItemFace).Kind(Kind).Size(aui::TraySize).Tier(ItemRule ? ItemRule->tier : 0).Selected(S.PickedItem == Uid).Equipped(Item.unitUid > 0).Attention(Editable && Item.unitUid == 0),
				[M, Uid] { M->Action(TEXT("item"), Uid); }, Editable, FString(), EButton::Flat, FString(), false, Title + TEXT(" · ") + Carrier)];
		RegisterHover(Slot, FString(), EIArenaText::ItemHelp(Item.kind) + TEXT("\n\n") + Carrier + TEXT("\n") + Rule, Title, Kind);
		Grid->AddSlot(I % aui::TrayColumns, I / aui::TrayColumns).Padding(I % aui::TrayColumns ? aui::TrayGap : 0, I / aui::TrayColumns ? aui::TrayGap : 0, 0, 0)[Slot];
	}
	Box->AddSlot().AutoHeight().Padding(0, aui::TrayGap, 0, 0)[Grid];
	if (S.PickedItem > 0 && Editable)
	{
		auto Actions = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[TextButton(TEXT("unequip"), EIArenaText::T(TEXT("Return to stash")), [M] { M->Action(TEXT("unequip")); }, true, EIArenaText::T(TEXT("Drop here to return the item to your stash.")), EButton::Tray, 13, false, 0, 28)]
			+ SHorizontalBox::Slot().AutoWidth().Padding(aui::TrayGap, 0, 0, 0)[TextButton(TEXT("cancelitem"), TEXT("×"), [M] { M->State()->PickedItem = 0; M->RefreshScreen(); }, true, EIArenaText::T(TEXT("Cancel assignment")) + TEXT(" · ") + EIArenaText::T(TEXT("Escape")), EButton::Tray, 13, false, 28, 28)];
		Box->AddSlot().AutoHeight().Padding(0, aui::TrayGap, 0, 0)[Actions];
	}
	return Box;
}

const std::vector<ei::arena::Entry>& SEIArenaScreen::DamageArmy() const
{
	auto M = Mode.Get();
	if (!M || !M->State()) return FieldArmy();
	const auto& S = *M->State();
	return aui::damageArmy(Stage() == "prepare", S.DamageArmyByPlayer.Find(S.Watched), FieldArmy());
}
FString SEIArenaScreen::DamageSignatureNow() const
{
	auto M = Mode.Get();
	if (!M || !M->State()) return FString();
	auto& S = *M->State();
	const auto* Amounts = S.DamageByPlayer.Find(S.Watched);
	std::map<int, double> Ledger;
	if (Amounts) for (const auto& P : *Amounts) Ledger[P.Key] = P.Value;
	std::vector<int> Deployed;
	for (const auto& E : DamageArmy()) if (E.deployed) Deployed.push_back(E.uid);
	return UTF8_TO_TCHAR(aui::damageSignature(aui::damageRows(Deployed, Ledger)).c_str());
}

TSharedRef<SWidget> SEIArenaScreen::BuildDamage()
{
	auto M = Mode.Get();
	auto& S = *M->State();
	struct FRow { const ei::arena::Entry* Entry; double Amount; };
	TArray<FRow> Rows;
	const auto* Amounts = S.DamageByPlayer.Find(S.Watched);
	std::map<int, double> Ledger;
	if (Amounts) for (const auto& P : *Amounts) Ledger[P.Key] = P.Value;
	std::vector<int> Deployed;
	std::map<int, const ei::arena::Entry*> ByUid;
	for (const auto& E : DamageArmy()) if (E.deployed) {Deployed.push_back(E.uid);ByUid[E.uid] = &E;}
	const auto Sorted = aui::damageRows(Deployed, Ledger);
	double Top = 1;
	for (const auto& D : Sorted) {Rows.Add({ByUid[D.uid], D.amount});Top = FMath::Max(Top, D.amount);}
	DamageShown = UTF8_TO_TCHAR(aui::damageSignature(Sorted).c_str());
	auto List = SNew(SVerticalBox);
	for (int32 I = 0; I < Rows.Num(); ++I)
	{
		const auto& E = *Rows[I].Entry;
		const FString Title = M->CreatureTitle(UTF8_TO_TCHAR(E.prototype.c_str()), E.family, E.rank);
		const float Fraction = float(Rows[I].Amount / Top);
		auto Bar = SNew(SOverlay)
			+ SOverlay::Slot()[SNew(SBorder).BorderImage(StyleBrush(Hex(0x25342d), FLinearColor::Transparent)).Padding(0)[SNew(SSpacer)]]
			+ SOverlay::Slot().HAlign(HAlign_Left)[SNew(SBox).WidthOverride(FMath::Max(0.f, 182.f * Fraction))[SNew(SBorder).BorderImage(StyleBrush(Hex(0xa6c981), FLinearColor::Transparent)).Padding(0)[SNew(SSpacer)]]];
		auto Line = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(Title)).Font(Sans(15, 1, OutlineInk())).ColorAndOpacity(Paper()).OverflowPolicy(ETextOverflowPolicy::Ellipsis).ShadowOffset(FVector2D(0, 1)).ShadowColorAndOpacity(FLinearColor(0, 0, 0, .5f))]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[EIArenaStars::Widget(E.rank + 1, E.family)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 0, 0)[Outlined(FString::FromInt(FMath::RoundToInt(Rows[I].Amount)), Sans(15, 1, OutlineInk()), Paper())];
		auto Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 7, 0)[SNew(SBox).WidthOverride(32).HeightOverride(32)[SNew(SEIArenaPortraitArt).Family(E.family).Rank(E.rank)]]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Line] + SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[SNew(SBox).HeightOverride(4)[Bar]]];
		List->AddSlot().AutoHeight().Padding(0, I ? 5 : 0, 0, 0)[Row];
	}
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Outlined(EIArenaText::T(TEXT("Damage")), Serif(21, 1, OutlineInk()), Gold())]
		// Godot's gap is 6; Slate's line box already holds the outline.
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[List];
}

TSharedRef<SWidget> SEIArenaScreen::BuildSidebar()
{
	auto M = Mode.Get();
	auto Run = R();
	auto& S = *M->State();
	auto Box = SNew(SVerticalBox);
	const auto Company = League() ? &League()->company(S.Watched) : Run;
	const bool Scouting = League() && S.Watched != 0;
	const double Top = aui::SidebarTop;  // CL-197: raised, fixed
	const double BenchTop = HudSize().Y - 218;
	const bool HasArmy = !FieldArmy().empty();
	bool HasDeployed = false;
	for (const auto& E : DamageArmy()) if (E.deployed) HasDeployed = true;  // the damage report's roster
	const double AllianceHeight = HasArmy ? 140 : 0;
	const double ScoutHeight = Scouting ? 56 : 0;
	const bool Tray = Run->stage != "fight" && !TrayUnderStandings();  // CL-195: else under the standings
	const double Available = BenchTop - Top - AllianceHeight - ScoutHeight - 40;
	const double TrayMinimum = Tray ? 24 + aui::TrayGap + aui::TraySize : 0;
	bool Any = false;
	const auto Gap = [&Any] { const float Out = Any ? 12.f : 0.f; Any = true; return Out; };
	if (Scouting)
	{
		auto Text = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Outlined(PlayerTitle(S.Watched), Sans(14, 1, OutlineInk()), Gold())]
			+ SVerticalBox::Slot().AutoHeight()[Outlined(EIArenaText::Format(TEXT("Level %d"), Company->capacity()) + TEXT(" · ") + EIArenaText::Format(TEXT("%d gold"), Company->gold), Sans(13, 1, OutlineInk()), Gold())];
		auto Row = SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Text]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 0, 0)[IconButton(TEXT("home"), TEXT("return"), [M] { M->Watch(0); }, EIArenaText::T(TEXT("Return to your army.")), 28, 16, Gold())];
		RegisterHover(Text, FString(), EncounterTitle(S.Watched) + TEXT("\n") + EIArenaText::Format(TEXT("Level %d"), Company->capacity()) + TEXT(" · ") + EIArenaText::Format(TEXT("%d gold"), Company->gold));
		Box->AddSlot().AutoHeight().Padding(0, Gap(), 0, 0)[Row];
	}
	if (HasDeployed && Available >= TrayMinimum + 92) Box->AddSlot().AutoHeight().Padding(0, Gap(), 0, 0)[SAssignNew(DamageHost, SBox)[BuildDamage()]];
	if (HasArmy) Box->AddSlot().AutoHeight().Padding(0, Gap(), 0, 0)[BuildAlliances()];
	if (Tray) Box->AddSlot().AutoHeight().Padding(0, Gap(), 0, 0)[BuildItemTray()];
	TSharedRef<SWidget> Panel = SNew(SBox).WidthOverride(aui::SidebarWidth).Padding(FMargin(12, 10))[Box];
	SidebarWidget = Panel;
	return Panel;
}

TSharedRef<SWidget> SEIArenaScreen::BuildStandings()
{
	auto M = Mode.Get();
	auto L = League();
	auto& S = *M->State();
	auto Rows = SNew(SVerticalBox);
	auto Heading = TextButton(TEXT("standings"), EIArenaText::T(TEXT("Players")) + FString::Printf(TEXT(" · %d"), int32(L->alivePlayers().size())), [this] { bStandingsExpanded = !bStandingsExpanded; Refresh(); }, true, EIArenaText::T(TEXT("Expand or collapse player details.")), EButton::Normal, 14, false, 0, 24);
	Rows->AddSlot().AutoHeight()[SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Fill)[Heading]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 0, 0)[IconButton(TEXT("overview"), TEXT("boards"), [M] { M->Watch(0, true); }, EIArenaText::T(TEXT("All boards")) + TEXT("\n") + EIArenaText::T(TEXT("See all nine boards. Click a board to watch it.")), 28, 18, Paper())]];
	TArray<int32> Players;
	for (int32 P = 0; P < ei::arena::PlayerCount; ++P) Players.Add(P);
	Players.Sort([L](int32 A, int32 B) { return L->health(A) != L->health(B) ? L->health(A) > L->health(B) : A < B; });
	for (int32 Player : Players)
	{
		const bool Alive = L->health(Player) > 0;
		const bool Selected = S.Watched == Player;
		const FString Title = PlayerTitle(Player);
		const bool Fighting_ = L->stage == "fight" && Alive && !L->boardResults.count(Player);
		const auto Ink = [this, Player]() -> FLinearColor
		{
			FLinearColor Color = StandingColor(Player);
			if (const float* Flash = NameFlash.Find(Player)) Color = FMath::Lerp(Color, Hex(0xff6e69), .65f + .35f * FMath::Abs(FMath::Sin(*Flash * 9.f)));
			return Color;
		};
		auto Name = SNew(SHorizontalBox);
		Name->AddSlot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(3).HeightOverride(22).Visibility(Selected ? EVisibility::HitTestInvisible : EVisibility::Hidden)[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(SnowAccent())]];
		// The name starts 7 in, as Godot's: its room decides who keeps a whole name at 4K.
		Name->AddSlot().AutoWidth().Padding(4, 0, 0, 0)[SNew(SSpacer)];
		if (Fighting_) Name->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[SNew(SEIArenaIcon).Icon(TEXT("alliance_warrior")).Size(16).Ink(Gold()).Edge(OutlineInk())];
		Name->AddSlot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(Title)).Font(Sans(14, 1, OutlineInk().CopyWithNewOpacity(.55f))).OverflowPolicy(ETextOverflowPolicy::Ellipsis).ColorAndOpacity_Lambda([Ink]() -> FSlateColor { return Ink(); })];
		FString Help = EIArenaText::T(TEXT("Watch this player's board.")) + TEXT("\n") + Title;
		const int32 Result = StandingResult(Player);
		if (Result != -2) Help += TEXT("\n") + EIArenaText::T(TEXT("Last battle: %s")).Replace(TEXT("%s"), *EIArenaText::T(Result == 0 ? TEXT("Victory") : Result > 0 ? TEXT("Defeat") : TEXT("Draw")));
		const int32 Place = Player < int32(L->placements.size()) ? L->placements[Player] : 0;
		const FString Number = Alive ? FString::FromInt(L->health(Player)) : Place > 0 ? FString::Printf(TEXT("#%d"), Place) : EIArenaText::T(TEXT("Out"));
		// PAR-bd090e1: "Out" tells when the final place comes (Godot's tooltip; before, none).
		const char* NumberHelp = ei::arena::ui::standingNumberHelp(L->health(Player), Place);
		const FText NumberTip = NumberHelp ? FText::FromString(EIArenaText::T(UTF8_TO_TCHAR(NumberHelp))) : FText::GetEmpty();
		auto Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[SNew(SBox).MinDesiredHeight(22)[Button(FString::Printf(TEXT("watch/%d"), Player), Name, [M, Player] { M->Watch(Player); }, Alive || Player == 0, Help, EButton::Flat, FString(), false, Title)]]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)[SNew(SBox).MinDesiredWidth(24).HAlign(HAlign_Right)[SNew(STextBlock).Text(FText::FromString(Number)).ToolTipText(NumberTip).Font(Sans(14, 1, OutlineInk().CopyWithNewOpacity(.55f))).ColorAndOpacity(L->health(Player) < 25 && Alive ? Hex(0x712b35) : Gold())]];
		Rows->AddSlot().AutoHeight().Padding(0, 2, 0, 0)[Row];
		if (bStandingsExpanded)
		{
			const auto& Company = L->company(Player);
			Rows->AddSlot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(EIArenaText::Format(TEXT("Level %d"), Company.capacity()) + TEXT(" · ") + EIArenaText::Format(TEXT("%d gold"), Company.gold))).Font(Sans(13, 1, OutlineInk().CopyWithNewOpacity(.55f))).ColorAndOpacity(Gold()).OverflowPolicy(ETextOverflowPolicy::Ellipsis)];
		}
	}
	TSharedRef<SWidget> Panel = SNew(SBox).WidthOverride(aui::standingsWidth(bStandingsExpanded))
		// CL-585: only a rail in this column hides the list (before: any rail, so the level button's hover emptied it).
		.Visibility_Lambda([this]
		{
			const auto Size = HudSize();
			return RailShown() && aui::railCoversStandings(Size.X, Size.Y, RailKind != TEXT("hover"), RailKind == TEXT("creature"), bStandingsExpanded)
				? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible;
		})
		.MaxDesiredHeight_Lambda([this] { const auto Size = HudSize(); return FOptionalSize(float(aui::standingsBox(Size.X, Size.Y, aui::roundPanelBottom(RoundPanelHeight()), bStandingsExpanded, 100000).h)); })
		[SAssignNew(StandingScroll, SScrollBox).ScrollBarVisibility(EVisibility::Collapsed) + SScrollBox::Slot()[Rows]];
	StandingsWidget = Panel;
	return Panel;
}

TSharedRef<SWidget> SEIArenaScreen::BuildOverview()
{
	auto M = Mode.Get();
	auto Layer = SNew(SOverlay);
	auto Bar = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[TextButton(TEXT("watch/0"), EIArenaText::T(TEXT("Your board")), [M] { M->Watch(0); }, true, EIArenaText::T(TEXT("Return to your army.")))]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(aui::OverviewBarGap, 0, 0, 0)[Outlined(EIArenaText::T(TEXT("Click a board to watch it.")), Sans(16, 1, OutlineInk()), Paper())];
	Layer->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(aui::OverviewBarLeft, aui::OverviewBarTop, 0, 0)[Bar];
	Layer->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0, aui::MenuTop, aui::MenuRight, 0))
		[SNew(SBox).WidthOverride(aui::MenuWidth).HeightOverride(aui::MenuHeight)[Button(TEXT("menu"), SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(TEXT("Menu")))).Font(Serif(20)).ColorAndOpacity(Paper())],
			[M] { M->Action(TEXT("menu")); }, true, FString(), EButton::Normal, FString(), false, EIArenaText::T(TEXT("Menu")))]];
	return Layer;
}
