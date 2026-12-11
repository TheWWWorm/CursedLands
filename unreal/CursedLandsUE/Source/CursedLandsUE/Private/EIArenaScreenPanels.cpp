// ArenaPveScreen's opening page, details rail, modals, results and notices.
#include "EIArenaScreen.h"
#include "EIArenaHealth.h"
#include "EIArenaSave.h"
#include "EIArenaState.h"
#include "EIArenaText.h"
#include "EIFormats_arena_content.h"
#include "EIFormats_arena_icons.h"
#include "EIGameData.h"
#include "EIPortraits.h"
#include "EIUnit.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/SlateHyperlinkRun.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyle.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"

using namespace EIArenaUi;
namespace aui = ei::arena::ui;

namespace
{
TSharedRef<STextBlock> Wrap(const FString& Text, const FSlateFontInfo& Font, const FLinearColor& Ink, ETextJustify::Type Justify = ETextJustify::Left)
{
	// Godot's Label adds line_spacing 3 between wrapped lines; Liberation's line is 1.149 em.
	const float Line = 1.149f * Font.Size / .75f;
	return SNew(STextBlock).Text(FText::FromString(Text)).Font(Font).ColorAndOpacity(Ink).AutoWrapText(true).Justification(Justify).LineHeightPercentage((Line + 3.f) / Line).ApplyLineHeightToBottomLine(false).Visibility(EVisibility::HitTestInvisible);
}
// CL-183: the same text wrapped at a known width. AutoWrapText wraps at the width the block was last arranged at, so
// a rebuilt block (the landing after a mode click) measures one line tall on its first frame and the page jumps.
TSharedRef<STextBlock> WrapAt(const FString& Text, const FSlateFontInfo& Font, const FLinearColor& Ink, const TAttribute<float>& Width, ETextJustify::Type Justify = ETextJustify::Left)
{
	TSharedRef<STextBlock> Block = Wrap(Text, Font, Ink, Justify);
	Block->SetAutoWrapText(false);
	Block->SetWrapTextAt(Width);
	return Block;
}
TSharedRef<SWidget> Rule() { return SNew(SBox).HeightOverride(1)[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Hex(0x4c5141)).Visibility(EVisibility::HitTestInvisible)]; }

// A small style set per text size: <b>value</> uses Liberation Sans Bold.
const ISlateStyle* RichStyles(int32 Px, const FLinearColor& Ink, FTextBlockStyle*& Normal)
{
	struct FEntry { TSharedPtr<FSlateStyleSet> Set; FTextBlockStyle Text; };
	static TMap<FString, TUniquePtr<FEntry>> Cache;
	const FString Key = FString::FromInt(Px) + Ink.ToString();
	if (auto* Found = Cache.Find(Key)) { Normal = &(*Found)->Text; return (*Found)->Set.Get(); }
	auto Entry = MakeUnique<FEntry>();
	Entry->Set = MakeShared<FSlateStyleSet>(*(TEXT("EIArenaRich") + Key));
	Entry->Text = FTextBlockStyle().SetFont(Sans(Px)).SetColorAndOpacity(Ink);
	Entry->Set->Set("b", FTextBlockStyle(Entry->Text).SetFont(Bold(Px)));
	Normal = &Entry->Text;
	const ISlateStyle* Out = Entry->Set.Get();
	Cache.Add(Key, MoveTemp(Entry));
	return Out;
}
TSharedRef<SWidget> Rich(const FString& Text, int32 Px, const FLinearColor& Ink = Paper())
{
	FTextBlockStyle* Normal = nullptr;
	const ISlateStyle* Styles = RichStyles(Px, Ink, Normal);
	return SNew(SRichTextBlock).Text(FText::FromString(Text)).TextStyle(Normal).DecoratorStyleSet(Styles).AutoWrapText(true).Visibility(EVisibility::HitTestInvisible);
}
// The theme's scroll thumb, #9c8a60 with no track.
const FScrollBarStyle& ThumbStyle()
{
	static FScrollBarStyle Style = []
	{
		FScrollBarStyle S = FCoreStyle::Get().GetWidgetStyle<FScrollBarStyle>("ScrollBar");
		const FSlateBrush* Thumb = StyleBrush(Hex(0x9c8a60), FLinearColor::Transparent, 1.f);
		const FSlateBrush* None = StyleBrush(FLinearColor::Transparent, FLinearColor::Transparent, 0.f);
		S.SetNormalThumbImage(*Thumb).SetHoveredThumbImage(*Thumb).SetDraggedThumbImage(*Thumb);
		S.SetVerticalBackgroundImage(*None).SetVerticalTopSlotImage(*None).SetVerticalBottomSlotImage(*None);
		S.SetHorizontalBackgroundImage(*None);
		return S;
	}();
	return Style;
}
// A hand-drawn drop arrow: ▾ is not in Liberation Sans.
class SEIArenaChevron : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaChevron) {} SLATE_END_ARGS()
	void Construct(const FArguments&) { SetVisibility(EVisibility::HitTestInvisible); }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(14, 8); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const override
	{
		const TArray<FVector2f> Line{{2, 1}, {7, 6}, {12, 1}};
		FSlateDrawElement::MakeLines(Out, Layer, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, Muted(), true, 1.6f);
		return Layer + 1;
	}
};
// The rank legend line: the stars are not in Liberation Sans either.
TSharedRef<SWidget> StarLegend(const FString& Text, int32 Px, const FLinearColor& Ink)
{
	auto Row = SNew(SHorizontalBox);
	int32 I = 0;
	FString Run;
	const auto Flush = [&] { if (!Run.IsEmpty()) { Row->AddSlot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(Run)).Font(Sans(Px)).ColorAndOpacity(Ink)]; Run.Reset(); } };
	while (I < Text.Len())
	{
		if (Text[I] == TCHAR(0x2605))
		{
			Flush();
			int32 Count = 0;
			while (I < Text.Len() && Text[I] == TCHAR(0x2605)) { ++Count; ++I; }
			// Godot's are glyphs of the 12 px text around them, not 14 apart.
			Row->AddSlot().AutoWidth().VAlign(VAlign_Center)[EIArenaStars::Widget(Count, -1, .85f, 11.25f)];
			continue;
		}
		Run.AppendChar(Text[I++]);
	}
	Flush();
	return Row;
}
}

TSharedRef<SWidget> SEIArenaScreen::BuildPicker()
{
	auto M = Mode.Get();
	auto& S = *M->State();
	const FString Commander = S.Commander;
	auto List = SNew(SVerticalBox);
	const auto AddRow = [&](const FString& Key, const FString& Text, bool Chosen, bool Enabled, TFunction<void()> Action)
	{
		auto Caption = SNew(STextBlock).Text(FText::FromString(Text)).Font(Sans(16)).ColorAndOpacity(Enabled ? (Chosen ? Gold() : Paper()) : Hex(0x858b80));
		ButtonTexts.Add(Key, Caption);
		List->AddSlot().AutoHeight()[SNew(SBox).MinDesiredHeight(30)[Button(Key, SNew(SBox).Padding(FMargin(10, 4)).VAlign(VAlign_Center)[Caption], [this, Action = MoveTemp(Action)] { Picker.Reset(); Action(); Refresh(); }, Enabled, FString(), EButton::Icon, FString(), false, Text)]];
	};
	if (Picker == TEXT("commander"))
	{
		std::vector<std::string> Ids{"hero", "merc1", "merc2", "merc3", "merc4", "merc5", "merc6", "merc7", "merc8", "merc9", "nalo"};
		if (S.Mode == 2) for (auto Id : {"lia_hero", "lia_merc2", "lia_merc8", "lia_merc10", "lia_merc7"}) Ids.push_back(Id);
		const FString Who = Commander.Left(Commander.Find(TEXT(":")) < 0 ? Commander.Len() : Commander.Find(TEXT(":")));
		for (const auto& Id : Ids)
		{
			const FString Name = UTF8_TO_TCHAR(Id.c_str());
			AddRow(TEXT("commander/") + Name, EIArenaText::Commander(Id), Who == Name, true, [M, Name] { M->SetCommander(Name); });
		}
	}
	else if (Picker == TEXT("skin"))
	{
		const FString Who = Commander.Left(Commander.Find(TEXT(":")) < 0 ? Commander.Len() : Commander.Find(TEXT(":")));
		TArray<FString> Skins;
		for (const std::string& Id : aui::commanderSkins(TCHAR_TO_UTF8(*Who))) if (Id.find(':') != std::string::npos || aui::commanderSkins(TCHAR_TO_UTF8(*Who)).size() > 1) Skins.Add(UTF8_TO_TCHAR(Id.c_str()));
		for (const FString& Id : Skins) AddRow(TEXT("skin/") + Id, EIArenaText::Skin(TCHAR_TO_UTF8(*Id)), Commander == Id, true, [M, Id] { M->SetCommander(Id); });
	}
	else
	{
		const TCHAR* Names[] = {TEXT("Standard expedition"), TEXT("Veteran expedition"), TEXT("Champion expedition")};
		for (int32 I = 0; I < 3; ++I) AddRow(FString::Printf(TEXT("challenge/%d"), I), EIArenaText::T(Names[I]), S.Challenge == I, I <= S.UnlockedChallenge, [M, I] { M->State()->Challenge = I; });
	}
	const FVector2D At = PickerAt;
	return SNew(SOverlay)
		+ SOverlay::Slot()[Button(TEXT("picker/cancel"), SNew(SSpacer), [this] { Picker.Reset(); Refresh(); }, true, FString(), EButton::Flat)]
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(At.X, At.Y, 0, 0))
			[SNew(SBox).WidthOverride(PickerWidth).MaxDesiredHeight(float(HudSize().Y - At.Y - 12))
				[SNew(SBorder).BorderImage(StyleBrush(Hex(0x141516), Hex(0x4b5143))).Padding(2)[SAssignNew(PickerScroll, SScrollBox) + SScrollBox::Slot()[List]]]];
}

TSharedRef<SWidget> SEIArenaScreen::BuildLanding()
{
	auto M = Mode.Get();
	auto& S = *M->State();
	const bool Expedition = S.Mode == 0;
	auto Contents = SNew(SVerticalBox);
	// The panel's inner width (its WidthOverride below less SEIArenaPanel's 12 and the box's 20 padding each side)
	// and the two columns' (30 apart).
	const auto Inner = [this] { return float(FMath::Clamp(HudSize().X - 48, 900.0, 940.0)) - 2.f * (12.f + 20.f); };
	const TAttribute<float> Full = TAttribute<float>::CreateLambda(Inner);
	const TAttribute<float> Column = TAttribute<float>::CreateLambda([Inner] { return (Inner() - 30.f) * .5f; });
	// Modes.
	auto Modes = SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(TEXT("Mode")))).Font(Sans(14)).ColorAndOpacity(Gold())];
	const TCHAR* Names[] = {TEXT("Expedition"), TEXT("Autochess"), TEXT("LiA autochess")};
	const TCHAR* Tips[] = {TEXT("Survive 30 rounds. You can lose twice."), TEXT("Face eight computer opponents. The last player standing wins."), TEXT("Adds Lost in Astral creatures and characters. Requires both games installed.")};
	for (int32 I = 0; I < 3; ++I)
		Modes->AddSlot().AutoWidth().Padding(10, 0, 0, 0)
			[TextButton(FString::Printf(TEXT("mode/%d"), I), EIArenaText::T(Names[I]), [M, I] { M->SelectMode(I); }, true, EIArenaText::T(Tips[I]), I == S.Mode ? EButton::ModeOn : EButton::Mode, 16, false, 180, 44)];
	// Selecting the mode with missing campaign data shows the existing error.
	if (S.AstralRoot.IsEmpty() && S.Mode != 2) if (auto Caption = ButtonTexts.FindRef(TEXT("mode/2")).Pin()) Caption->SetColorAndOpacity(Hex(0x858b80));
	Contents->AddSlot().AutoHeight()[Modes];
	Contents->AddSlot().AutoHeight().Padding(0, 22, 0, 0)[WrapAt(EIArenaText::T(S.Mode == 2 ? TEXT("LiA autochess") : Expedition ? TEXT("Trials of the Allods") : TEXT("Autochess")), Serif(46), Paper(), Full)];
	Contents->AddSlot().AutoHeight().Padding(0, 22, 0, 0)[Rule()];
	// Two columns: choices, and the character.
	auto Left = SNew(SVerticalBox);
	const float Gap = 16;
	Left->AddSlot().AutoHeight()[WrapAt(EIArenaText::T(TEXT("Recruit your army")), Serif(28), Gold(), Column)];
	Left->AddSlot().AutoHeight().Padding(0, Gap, 0, 0)[WrapAt(EIArenaText::T(TEXT("Recruit creatures and collect matching copies to make them stronger.")), Sans(17), Paper(), Column)];
	Left->AddSlot().AutoHeight().Padding(0, Gap, 0, 0)[WrapAt(EIArenaText::Format(TEXT("Starting gold: %d"), ei::arena::OpeningGold), Sans(24), Gold(), Column)];
	const bool Saved = EIArenaSave::Resumable(S.Mode);
	if (Saved)
	{
		const int32 Wave = EIArenaSave::SavedWave(S.Mode);
		const FString Caption = Wave > 0
			? EIArenaText::Format(Expedition ? TEXT("Continue · wave %d") : TEXT("Continue · round %d"), Wave)
			: EIArenaText::T(TEXT("Continue"));
		Left->AddSlot().AutoHeight().Padding(0, Gap, 0, 0)[TextButton(TEXT("continue"), Caption, [M] { M->BeginRun(1, 0, M->State()->Commander, M->State()->AstralRoot, true); }, true, EIArenaText::T(TEXT("Resume with the same army and shop.")), EButton::Primary)];
	}
	const auto Picking = [this](const FString& Which, TSharedRef<SWidget>* Anchor) {};
	(void)Picking;
	const auto Option = [this, M](const FString& Which, const FString& Text, float Height, const FString& Help) -> TSharedRef<SWidget>
	{
		auto Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(Text)).Font(Sans(16)).ColorAndOpacity(Paper())]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)[SNew(SEIArenaChevron)];
		const FString Key = TEXT("picker/") + Which;
		return SNew(SBox).MinDesiredHeight(Height)
			[Button(Key, SNew(SBox).Padding(FMargin(8, 4)).VAlign(VAlign_Center)[Row], [this, Which, Key]
				{
					auto W = TestButton(Key);
					if (W && Root)
					{
						const auto& G = W->GetCachedGeometry();
						PickerAt = Root->GetCachedGeometry().AbsoluteToLocal(G.LocalToAbsolute(FVector2D(0, G.GetLocalSize().Y)));
						PickerWidth = float(G.GetLocalSize().X * G.Scale / Root->GetCachedGeometry().Scale);
					}
					Picker = Which;
					Refresh();
				}, true, Help, EButton::Option, FString(), false, Text)];
	};
	if (Expedition)
	{
		const TCHAR* Levels[] = {TEXT("Standard expedition"), TEXT("Veteran expedition"), TEXT("Champion expedition")};
		Left->AddSlot().AutoHeight().Padding(0, Gap, 0, 0)[Option(TEXT("challenge"), EIArenaText::T(Levels[FMath::Clamp(S.Challenge, 0, 2)]), 40, EIArenaText::T(TEXT("Win an expedition to unlock the next difficulty.")))];
	}
	const FString SeedHelp = EIArenaText::T(TEXT("Optional: enter a whole number to replay the same shops and encounters."));
	Left->AddSlot().AutoHeight().Padding(0, Gap, 0, 0)
		[SNew(SBox).MinDesiredHeight(28)[Button(TEXT("seedtoggle"), SNew(SBox).VAlign(VAlign_Center).Padding(FMargin(0, 2))[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(TEXT("Set seed")))).Font(Sans(16)).ColorAndOpacity(Paper())], [this] { bSeedOpen = !bSeedOpen; Refresh(); }, true, SeedHelp, EButton::Flat, FString(), false, EIArenaText::T(TEXT("Set seed")))]];
	if (bSeedOpen)
	{
		static FEditableTextBoxStyle Style = FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
		Style.SetBackgroundImageNormal(*StyleBrush(Hex(0x141516), Hex(0x4b5143))).SetBackgroundImageHovered(*StyleBrush(Hex(0x141516), Gold())).SetBackgroundImageFocused(*StyleBrush(Hex(0x141516), Gold())).SetBackgroundImageReadOnly(*StyleBrush(Hex(0x141516), Hex(0x4b5143))).SetForegroundColor(Paper());
		Left->AddSlot().AutoHeight().Padding(0, Gap, 0, 0)
			[SNew(SBox).MinDesiredHeight(38)[SAssignNew(Seed, SEditableTextBox).Style(&Style).Font(Sans(16)).Text(FText::FromString(S.SeedText)).HintText(FText::FromString(EIArenaText::T(TEXT("Random seed"))))
				.OnTextChanged_Lambda([M](const FText& Text) { M->State()->SeedText = Text.ToString(); }).ToolTipText(FText::FromString(SeedHelp))]];
		Buttons.Add(TEXT("seed"), Seed);
	}
	Left->AddSlot().AutoHeight().Padding(0, Gap, 0, 0)
		[TextButton(TEXT("begin"), EIArenaText::T(Expedition ? TEXT("Begin expedition") : TEXT("Start game")), [this, M, Saved]
			{
				const FString Text = M->State()->SeedText.TrimStartAndEnd();
				int64 Number = FMath::RandRange(1, 99999999);
				if (!Text.IsEmpty() && !LexTryParseString(Number, *Text)) { M->State()->Message = EIArenaText::T(TEXT("Enter a whole number for the seed.")); M->RefreshScreen(); return; }
				if (Saved && !Text.Equals(TEXT("__confirmed"))) { OpenModal(ModalConfirm); return; }
				M->BeginRun(FMath::Clamp<int64>(Number, 1, 99999999), M->State()->Challenge, M->State()->Commander, M->State()->AstralRoot, false);
			}, true, FString(), EButton::Primary, 20, false, 0, 52)];
	if (!Expedition)
		Left->AddSlot().AutoHeight().Padding(0, Gap, 0, 0)[TextButton(TEXT("online"), EIArenaText::T(TEXT("Play online")), [M] { M->Action(TEXT("online")); }, true, EIArenaText::T(TEXT("Host or join a nine-player tournament. Computers fill empty seats.")))];
	if (!S.Message.IsEmpty()) Left->AddSlot().AutoHeight().Padding(0, Gap, 0, 0)[WrapAt(S.Message, Sans(14), Hex(0xefbf87), Column)];
	// The character.
	auto Right = SNew(SVerticalBox);
	const std::string Commander = TCHAR_TO_UTF8(*S.Commander);
	const FString Who = S.Commander.Left(S.Commander.Find(TEXT(":")) < 0 ? S.Commander.Len() : S.Commander.Find(TEXT(":")));
	Right->AddSlot().AutoHeight().HAlign(HAlign_Center)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(TEXT("Choose your character")))).Font(Serif(24)).ColorAndOpacity(Gold())];
	const FString Prototype = UTF8_TO_TCHAR(ei::arena::ContentView::commanderPrototype(Commander).c_str());
	Right->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(0, 8, 0, 0)[Figure(TEXT("character"), Prototype, -1, 0, 240, 220, -.5236f, 1, true)];
	Right->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[Option(TEXT("commander"), EIArenaText::Commander(Commander), 40, EIArenaText::T(TEXT("Your character represents you on the board. This choice does not change your army.")))];
	constexpr float SkinRowHeight = 36;
	if (Who == TEXT("hero") || Who == TEXT("lia_hero"))
		Right->AddSlot().AutoHeight().Padding(0, 8, 0, 0)
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(TEXT("Skin")))).Font(Sans(16)).ColorAndOpacity(Paper())]
				+ SHorizontalBox::Slot().FillWidth(1)[Option(TEXT("skin"), EIArenaText::Skin(Commander), SkinRowHeight, EIArenaText::T(TEXT("Choose an original story appearance. This only changes your character's look.")))]];
	else
		Right->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[SNew(SSpacer).Size(FVector2D(0, SkinRowHeight))];
	const FString Regions = S.Mode == 2 ? EIArenaText::T(TEXT("Cursed Lands + Lost in Astral")) : EIArenaText::T(TEXT("Gipath")) + TEXT(" · ") + EIArenaText::T(TEXT("Ingos")) + TEXT(" · ") + EIArenaText::T(TEXT("Suslanger"));
	Right->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[WrapAt(Regions, Sans(15), Gold(), Column, ETextJustify::Center)];
	Right->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[Rule()];
	Right->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[WrapAt(EIArenaText::T(Expedition ? TEXT("Survive 30 rounds. You can lose twice.") : TEXT("Face eight computer opponents. The last player standing wins.")), Sans(16), Paper(), Column, ETextJustify::Center)];
	Right->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[WrapAt(EIArenaText::T(Expedition ? TEXT("Recruit and arrange your team before the timer ends. The creatures handle the fighting.") : TEXT("Start with 100 health. Fight creeps in rounds 1–3 and every fifth round, and other players in between.")), Sans(14), Muted(), Column, ETextJustify::Center)];
	Contents->AddSlot().AutoHeight().Padding(0, 22, 0, 0)
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[Left]
			+ SHorizontalBox::Slot().FillWidth(1).Padding(30, 0, 0, 0)[Right]];
	TSharedRef<SWidget> Panel = SNew(SBox).WidthOverride(TAttribute<FOptionalSize>::CreateLambda([this] { return FOptionalSize(float(FMath::Clamp(HudSize().X - 48, 900.0, 940.0))); }))
		[SNew(SEIArenaPanel).Surface(FLinearColor(.035f, .055f, .065f, .96f)).Strip(FrameTexture(M))[SNew(SBox).Padding(20)[Contents]]];
	LandingPanel = Panel;
	return Panel;
}

// ---- Details rail ----

FString SEIArenaScreen::UnitSummary(const FString& Prototype, int32 Family, int32 Rank, const FString& Item, AEIUnit* Unit) const
{
	auto M = Mode.Get();
	auto Rules = M ? M->Rules() : nullptr;
	if (!Rules) return FString();
	TArray<FString> Lines;
	const auto Series = [&](const TFunction<FString(const ei::arena::BudgetStats&)>& Value, const std::array<ei::arena::BudgetStats, 3>& Rows)
	{
		std::vector<std::string> Parts;
		for (const auto& Row : Rows) Parts.push_back(TCHAR_TO_UTF8(*Value(Row)));
		return FString(UTF8_TO_TCHAR(aui::series(Parts, Rank).c_str()));
	};
	static const TCHAR* DamageTypes[] = {TEXT("Piercing"), TEXT("Slashing"), TEXT("Crushing"), TEXT("Fire"), TEXT("Acid"), TEXT("Lightning"), TEXT("General")};
	const auto Number = [](double V) { return FString(UTF8_TO_TCHAR(aui::number(V).c_str())); };
	std::array<ei::arena::BudgetStats, 3> Rows;
	bool Three = Family >= 0;
	if (Three) Rows = Rules->rankValues(Family, FieldArmy(), TCHAR_TO_UTF8(*Item));
	else Rows[0] = Rules->preview(TCHAR_TO_UTF8(*Prototype));
	const auto& Current = Rows[Three ? Rank : 0];
	const auto Line = [&](const TCHAR* Title, const TFunction<FString(const ei::arena::BudgetStats&)>& Value) { Lines.Add(EIArenaText::T(Title) + TEXT("  ") + (Three ? Series(Value, Rows) : Value(Current))); };
	Line(TEXT("Health"), [&](const auto& S) { return Number(S.maxHp); });
	const auto Armor = [&](int32 Start, const TCHAR* Title)
	{
		FString Text = EIArenaText::T(Title) + TEXT("  ") + (Three ? Series([&](const auto& S) { return FString::FromInt(aui::armorBase(S.armor[Start], S.armor[Start + 1], S.armor[Start + 2])); }, Rows) : FString::FromInt(aui::armorBase(Current.armor[Start], Current.armor[Start + 1], Current.armor[Start + 2])));
		for (int32 Type = Start; Type < Start + 3; ++Type)
		{
			bool Differs = false;
			for (int32 I = 0; I < (Three ? 3 : 1); ++I) if (FMath::RoundToInt(Rows[I].armor[Type]) != aui::armorBase(Rows[I].armor[Start], Rows[I].armor[Start + 1], Rows[I].armor[Start + 2])) Differs = true;
			if (Differs) Text += TEXT(" · ") + EIArenaText::T(DamageTypes[Type]) + TEXT(" ") + (Three ? Series([&](const auto& S) { return FString::FromInt(FMath::RoundToInt(S.armor[Type])); }, Rows) : FString::FromInt(FMath::RoundToInt(Current.armor[Type])));
		}
		Lines.Add(Text);
	};
	Armor(0, TEXT("Physical armor"));
	Armor(3, TEXT("Elemental armor"));
	Lines.Add(EIArenaText::T(TEXT("Attack %s")).Replace(TEXT("%s"), *(Three ? Series([&](const auto& S) { return Number(S.attack); }, Rows) : Number(Current.attack))));
	Line(TEXT("Defense"), [&](const auto& S) { return Number(S.defense); });
	{
		int32 Best = 6;
		for (int32 Type = 0; Type < 7; ++Type) if (Best >= 7 || Current.types[Type] > Current.types[Best]) Best = Type;
		const FString Damage = Three ? Series([&](const auto& S) { return FString::Printf(TEXT("%d–%d"), int32(S.minimum), int32(S.maximum)); }, Rows) : FString::Printf(TEXT("%d–%d"), int32(Current.minimum), int32(Current.maximum));
		Lines.Add(EIArenaText::T(TEXT("Damage")) + TEXT("  ") + Damage + TEXT(" · ") + EIArenaText::T(DamageTypes[Best]));
	}
	Line(TEXT("Action speed"), [&](const auto& S) { return Number(S.actions); });
	if (Unit && Unit->HP < Unit->Stats.MaxHP) Lines.Insert(EIArenaText::Format(TEXT("Remaining health: %d"), FMath::Max(0, FMath::CeilToInt(Unit->HP))), 1);
	if (Current.regeneration > 0)
	{
		const auto Rate = [](const ei::arena::BudgetStats& S) { return FString::Printf(TEXT("%.2f"), S.regeneration); };
		Lines.Add(EIArenaText::T(TEXT("Recovery: %s health/s")).Replace(TEXT("%s"), *(Three ? Series(Rate, Rows) : Rate(Current))));
	}
	// CL-584: ArenaUnitInfo.summary's spells (the port had left them out): each damaging spell and its hit at every
	// rank, then "Casting disabled" under a Berserker item or a no-cast effect on the fighter.
	{
		std::vector<std::vector<ei::arena::SpellPreview>> Spells;
		if (Three) { const auto Ranks = Rules->rankSpells(Family, FieldArmy(), TCHAR_TO_UTF8(*Item)); Spells.assign(Ranks.begin(), Ranks.end()); }
		else Spells.push_back(Rules->previewSpells(TCHAR_TO_UTF8(*Prototype)));
		UEIGameDataSubsystem* Data = M ? UEIGameDataSubsystem::Get(M) : nullptr;
		const auto Title = [Data](const std::string& Code) { return Data && Data->IsOpen() ? ei::spells::title(Data->Game(), Code) : Code; };
		const std::string Text = aui::spellLine(Spells, Three ? Rank : 0, Title, TCHAR_TO_UTF8(*EIArenaText::T(TEXT("Spells: "))), TCHAR_TO_UTF8(*EIArenaText::T(TEXT("per pulse"))));
		if (!Text.empty())
		{
			Lines.Add(UTF8_TO_TCHAR(Text.c_str()));
			bool NoCast = Three && Current.castingDisabled;
			if (Unit) for (const auto& Buff : Unit->Buffs) NoCast = NoCast || Buff.second.noCast;
			if (NoCast) Lines.Add(EIArenaText::T(TEXT("Casting disabled")));
		}
	}
	const double General = Current.armor[6];
	TArray<FString> Weak, Strong;
	for (int32 Type = 0; Type < 6; ++Type)
	{
		if (Current.armor[Type] < General) Weak.Add(EIArenaText::T(DamageTypes[Type]));
		else if (Current.armor[Type] > General) Strong.Add(EIArenaText::T(DamageTypes[Type]));
	}
	Lines.Add(Weak.IsEmpty() ? EIArenaText::T(TEXT("Weaknesses: none")) : EIArenaText::T(TEXT("Weaknesses: %s")).Replace(TEXT("%s"), *FString::Join(Weak, TEXT(", "))));
	if (!Strong.IsEmpty()) Lines.Add(EIArenaText::T(TEXT("Resistant to: %s")).Replace(TEXT("%s"), *FString::Join(Strong, TEXT(", "))));
	return FString::Join(Lines, TEXT("\n"));
}

void SEIArenaScreen::RailCreature(const FString& Prototype, int32 Uid, int32 Family, int32 Rank, int32 Offer, AEIUnit* Unit)
{
	auto M = Mode.Get();
	auto Run = R();
	auto& S = *M->State();
	const FLinearColor Accent = EIArenaStars::Tint(Family);
	const FString Item = [&]() -> FString { if (Uid <= 0) return FString(); const auto& Company = League() ? League()->company(S.Watched) : *Run; return UTF8_TO_TCHAR(Company.itemFor(Uid).c_str()); }();
	RailBody->AddSlot().AutoHeight()[Wrap(M->CreatureTitle(Prototype, Family, Rank), Serif(21), Accent)];
	auto Details = SNew(SVerticalBox);
	if (Family >= 0)
	{
		auto Flow = SNew(SHorizontalBox);
		for (const auto& Key : ei::arena::traits(Family))
		{
			Flow->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[SNew(SEIArenaIcon).Icon(FString(TEXT("alliance_")) + UTF8_TO_TCHAR(Key.c_str())).Size(16).Ink(Tribe(UTF8_TO_TCHAR(Key.c_str()))).Edge(OutlineInk()).Glow(.9f).GlowInk(Tribe(UTF8_TO_TCHAR(Key.c_str())))];
			for (const auto& Rule_ : ei::arena::allianceRules()) if (Rule_.key == Key)
				Flow->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(Rule_.name))).Font(Sans(13)).ColorAndOpacity(Gold())];
		}
		Details->AddSlot().AutoHeight()[Flow];
		const auto& Row = ei::arena::families()[Family];
		Details->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::Format(TEXT("Tier %d · %d gold"), Row.tier, Row.cost), Sans(12), Muted())];
		if (Row.retired) Details->AddSlot().AutoHeight().Padding(0, 2, 0, 0)[Wrap(EIArenaText::T(TEXT("Retired from recruitment")), Sans(12), Muted())];
		else if (Run->sharesPool())
		{
			const auto Left = Run->poolLeft();
			const auto Found = Left.find(Family);
			Details->AddSlot().AutoHeight().Padding(0, 2, 0, 0)[Wrap(EIArenaText::Format(TEXT("Shared pool: %d/%d left"), FMath::Max(0, Found == Left.end() ? 0 : Found->second), ei::arena::poolSize(Family)), Sans(12), Muted())];
		}
	}
	Details->AddSlot().AutoHeight().Padding(0, 2, 0, 0)[EIArenaStars::Widget(Rank + 1, Family)];
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 10, 0)[SNew(SBox).WidthOverride(64 + 44).HeightOverride(56).HAlign(HAlign_Center)[Figure(TEXT("rail"), Prototype, Family, Rank, 64, 56)]]
			+ SHorizontalBox::Slot().FillWidth(1)[Details]];
	// Godot's label boxes are whole heights; these rows add up as its VBox does.
	RailBody->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Rule()];
	if (Family >= 0)
	{
		RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::Hook(Family), Sans(13), Accent)];
		RailBody->AddSlot().AutoHeight().Padding(0, 6.5f, 0, 0)[StarLegend(EIArenaText::T(TEXT("★ / ★★ / ★★★ · Current rank in bold")), 12, Muted())];
	}
	RailText = UnitSummary(Prototype, Family, Rank, Item, Unit);
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Rich(RailText, 13)];
	if (Unit && Family >= 0 && (!Item.IsEmpty() || [&] { for (const auto& Pair : ei::arena::allianceCounts(FieldArmy())) if (Pair.second >= 2) return true; return false; }()))
		RailBody->AddSlot().AutoHeight().Padding(0, 4.5f, 0, 0)[Wrap(EIArenaText::T(TEXT("Stats include equipment and alliances. Triggered effects activate in battle.")), Sans(12), Muted())];
	if (Offer < 0 && (Uid > 0 || Unit))
	{
		RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Rule()];
		const auto* ItemRule = ei::arena::itemRule(TCHAR_TO_UTF8(*Item));
		const auto& Company = League() ? League()->company(S.Watched) : *Run;
		int32 ItemUid = 0;
		for (const auto& Owned : Company.items) if (Owned.unitUid == Uid) ItemUid = Owned.uid;
		auto Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)[SNew(SBox).WidthOverride(28).HeightOverride(28)[SNew(SEIArenaItemFace).Kind(Item).Size(28).Tier(ItemRule ? ItemRule->tier : 0).Framed(true)]]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Wrap(ItemRule ? EIArenaText::T(ItemRule->name) : EIArenaText::T(TEXT("Empty item slot")), Sans(14), Gold())];
		RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 1.5f)[Row];
		if (ItemRule)
		{
			RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::ItemHelp(TCHAR_TO_UTF8(*Item)), Sans(13), Paper())];
			if (S.Watched != 0 && ItemUid > 0)
			{
				// A rival's equipment reads as inert; nothing of theirs can be moved.
				const auto* Carrier = Company.unit(Uid);
				TSharedRef<SWidget> Marker = SNew(SBox).IsEnabled(false);
				RailBody->AddSlot().AutoHeight()[Marker];
				const FString Key = FString::Printf(TEXT("rivalitem/%d"), ItemUid);
				Buttons.Add(Key, Marker);
				Labels.Add(Key, EIArenaText::T(ItemRule->name) + TEXT(" · ") + (Carrier ? M->CreatureTitle(UTF8_TO_TCHAR(Carrier->prototype.c_str()), Carrier->family, Carrier->rank) : FString()));
			}
		}
	}
	if (Family >= 0)
	{
		RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Rule()];
		auto Path = SNew(SHorizontalBox);
		const auto& Army = League() && Unit ? League()->company(S.Watched).army : Run->army;
		for (int32 Step = 0; Step < 3; ++Step)
		{
			if (Step) Path->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(2, 0)[SNew(STextBlock).Text(FText::FromString(TEXT("›"))).Font(Sans(13, 1, OutlineInk())).ColorAndOpacity(Paper())];
			int32 Count = 0;
			for (const auto& E : Army) if (E.family == Family && E.rank == Step) ++Count;
			auto Image = SNew(SOverlay) + SOverlay::Slot()[SNew(SBox).WidthOverride(36).HeightOverride(36)[SNew(SEIArenaPortraitArt).Family(Family).Rank(Step)]];
			// "✓" and the count when there are several; Liberation has no check mark, so it is drawn.
				if (Count > 0) Image->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Bottom)[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(10).HeightOverride(10)[SNew(SEIArenaCheck)]]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(Count > 1 ? FString::FromInt(Count) : FString())).Font(Sans(12, 1, OutlineInk())).ColorAndOpacity(Hex(0x9bfff0))]];
			Path->AddSlot().AutoWidth()
				[SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[Image]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 4, 0, 0)[EIArenaStars::Widget(Step + 1, Family, .85f, 9.4f)]];
		}
		RailBody->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(0, 4, 0, 0)[Path];
		if (Offer >= 0 && Run->shopCompletesUpgrade(Offer)) RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::T(TEXT("The highlighted shop copies complete an evolution.")), Sans(12), Hex(0x9bfff0))];
	}
	if (Offer >= 0)
	{
		const FString Error = EIArenaText::T(Run->purchaseError(Offer));
		if (!Error.IsEmpty()) RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(Error, Sans(12), Muted())];
	}
}

void SEIArenaScreen::RailAlliance(const FString& Key)
{
	auto M = Mode.Get();
	auto Run = R();
	auto& S = *M->State();
	const std::string Id = TCHAR_TO_UTF8(*Key);
	const auto Counts = ei::arena::allianceCounts(FieldArmy());
	const auto Found = Counts.find(Id);
	const int32 Count = Found == Counts.end() ? 0 : Found->second;
	const ei::arena::AllianceRule* Rule_ = nullptr;
	for (const auto& Row : ei::arena::allianceRules()) if (Row.key == Id) Rule_ = &Row;
	if (!Rule_) return;
	RailBody->AddSlot().AutoHeight()[Wrap(EIArenaText::T(Rule_->name), Serif(22), Gold())];
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::Format(TEXT("On field: %d/%d"), Count, ei::arena::allianceTarget(Id, Count)), Sans(14), Paper())];
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::AllianceEffect(Id, ei::arena::allianceRank(Id, Count)), Sans(14), Gold())];
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::AllianceHelp(Id), Sans(13), Paper())];
	TArray<FString> Thresholds;
	for (int32 T : Rule_->thresholds) Thresholds.Add(FString::FromInt(T));
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::T(TEXT("Bonuses at %s different creatures.")).Replace(TEXT("%s"), *FString::Join(Thresholds, TEXT(" / "))), Sans(12), Gold())];
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::T(TEXT("Only deployed creatures count. Copies and evolved forms of the same creature count once.")), Sans(12), Muted())];
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Rule()];
	auto Grid = SNew(SGridPanel).FillColumn(0, 1);
	int32 Line = 0;
	const auto& Company = League() ? League()->company(S.Watched) : *Run;
	for (int32 Family : ei::arena::activeFamilies(Run->expansion))
	{
		const auto Traits = ei::arena::traits(Family);
		if (std::find(Traits.begin(), Traits.end(), Id) == Traits.end()) continue;
		bool Owned = false, Deployed = false;
		for (const auto& E : Company.army) if (E.family == Family) Owned = true;
		for (const auto& E : FieldArmy()) if (E.family == Family && E.deployed) Deployed = true;
		const FLinearColor Ink = Deployed ? Gold() : Muted();
		Grid->AddSlot(0, Line).Padding(0, Line ? 5 : 0, 8, 0)[Wrap(EIArenaText::T(ei::arena::families()[Family].name), Sans(13), Ink)];
		Grid->AddSlot(1, Line).Padding(0, Line ? 5 : 0, 0, 0)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(Deployed ? TEXT("On field") : Owned ? TEXT("In reserves") : TEXT("Not recruited")))).Font(Sans(12)).ColorAndOpacity(Ink)];
		++Line;
	}
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Grid];
}

void SEIArenaScreen::RailCompany()
{
	auto Run = R();
	RailBody->AddSlot().AutoHeight()[Wrap(EIArenaText::Format(TEXT("Level %d"), Run->capacity()), Sans(22), Gold())];
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::Format(TEXT("Army %d/%d"), Run->deployedCount(), Run->capacity()), Sans(14), Paper())];
	if (Run->levelNeeded() > 0)
	{
		RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::Format(TEXT("XP %d/%d"), Run->levelProgress(), Run->levelNeeded()), Sans(13), Paper())];
		RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::Format(TEXT("Buy %d XP · %d gold"), ei::arena::ui::TrainingXp, ei::arena::ui::TrainingCost), Sans(13), Paper())];
		RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::Format(TEXT("Next level: %d XP"), Run->levelNeeded() - Run->levelProgress()), Sans(12), Muted())];
		const FString Error = EIArenaText::T(Run->spendingError(ei::arena::ui::TrainingCost));
		if (!Error.IsEmpty()) RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(Error, Sans(12), Gold())];
	}
	else RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::T(TEXT("Maximum level")), Sans(13), Gold())];
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::T(TEXT("Each completed round grants 1 XP. Higher levels add army slots and improve shop odds.")), Sans(12), Muted())];
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Rule()];
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::T(TEXT("Shop odds")), Sans(15), Gold())];
	const bool Shared = Run->sharesPool();
	auto Grid = SNew(SGridPanel).FillColumn(0, 1).FillColumn(1, 1).FillColumn(2, 1);
	if (Shared) Grid->SetColumnFill(3, 1);
	int32 Column = 0;
	for (const TCHAR* Word : {TEXT("Tier"), TEXT("Gold"), TEXT("Chance"), TEXT("Pool")})
	{
		if (Column == 3 && !Shared) break;
		Grid->AddSlot(Column++, 0).Padding(0, 0, 12, 2)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(Word))).Font(Sans(12)).ColorAndOpacity(Muted())];
	}
	const auto& Odds = ei::arena::shopOdds(Run->capacity());
	for (int32 Tier = 0; Tier < 5; ++Tier)
	{
		const FLinearColor Ink = Odds[Tier] > 0 ? Paper() : Muted();
		int32 Low = 1000, High = 0;
		for (const auto& Family : ei::arena::families()) if (!Family.retired && Family.tier == Tier + 1) { Low = FMath::Min(Low, Family.cost); High = FMath::Max(High, Family.cost); }
		TArray<FString> Values{FString::FromInt(Tier + 1), Low == High ? FString::FromInt(Low) : FString::Printf(TEXT("%d-%d"), Low, High), FString::Printf(TEXT("%d%%"), Odds[Tier])};
		if (Shared) Values.Add(FString::FromInt(ei::arena::PoolCopies[Tier]));
		for (int32 I = 0; I < Values.Num(); ++I) Grid->AddSlot(I, Tier + 1).Padding(0, 0, 12, 2)[SNew(STextBlock).Text(FText::FromString(Values[I])).Font(Sans(13)).ColorAndOpacity(Ink)];
	}
	RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Grid];
	if (Shared) RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::T(TEXT("All companies recruit from one shared pool: the Pool column gives the copies of each creature. Sold creatures and eliminated companies return their copies.")), Sans(12), Muted())];
	if (!Run->boons.empty())
	{
		RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Rule()];
		for (const auto& Boon : Run->boons)
		{
			RailBody->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[Wrap(EIArenaText::Boon(Boon, false), Sans(13), Gold())];
			RailBody->AddSlot().AutoHeight().Padding(0, 2, 0, 0)[Wrap(EIArenaText::Boon(Boon, true), Sans(12), Muted())];
		}
	}
}

void SEIArenaScreen::BuildRail(const FString& Key)
{
	auto M = Mode.Get();
	auto Run = R();
	if (!M || !Run || !RailHost) return;
	auto& S = *M->State();
	RailKey = Key;
	SAssignNew(RailBody, SVerticalBox);
	FiguresShown.Remove(TEXT("rail"));
	bool Accented = false;
	FLinearColor Edge = FLinearColor::White;
	if (Key.StartsWith(TEXT("alliance:"))) { RailKind = TEXT("company"); RailAlliance(Key.Mid(9)); }
	else if (Key == TEXT("company")) { RailKind = TEXT("company"); RailCompany(); }
	else if (Key.StartsWith(TEXT("world:")))
	{
		RailKind = TEXT("creature");
		const uint32 Id = FCString::Atoi(*Key.Mid(6));
		const auto It = S.Boards.find(S.Watched);
		if (It != S.Boards.end() && It->second)
			for (auto& A : It->second->Actors)
				if (auto U = A->Unit.Get(); U && U->GetUniqueID() == Id)
				{
					const auto& P = A->Placement.Core;
					const int32 Family = P.family;
					Accented = true; Edge = EIArenaStars::Tint(Family);
					RailCreature(U->Prototype, P.team == 0 ? P.uid : 0, Family, P.rank, -1, U);
					break;
				}
	}
	else if (Key.StartsWith(TEXT("preview:")))
	{
		RailKind = TEXT("creature");
		TArray<FString> Parts;
		Key.ParseIntoArray(Parts, TEXT(":"));
		const FString Prototype = Parts.IsValidIndex(1) ? Parts[1] : FString();
		const FString Tail = Parts.IsValidIndex(2) ? Parts[2] : FString();
		if (Tail.StartsWith(TEXT("offer")))
		{
			const int32 Index = FCString::Atoi(*Tail.Mid(5));
			if (Index >= 0 && Index < int32(Run->shop.size()) && Run->shop[Index].family >= 0)
			{
				const auto& O = Run->shop[Index];
				if (Prototype == UTF8_TO_TCHAR(ei::arena::prototype(O.family, O.rank).c_str()))
				{
					Accented = true; Edge = EIArenaStars::Tint(O.family);
					RailCreature(Prototype, 0, O.family, O.rank, Index, nullptr);
				}
			}
		}
		else if (const auto* E = Run->unit(FCString::Atoi(*Tail)); E && Prototype == UTF8_TO_TCHAR(E->prototype.c_str()))
		{
			Accented = true; Edge = EIArenaStars::Tint(E->family);
			RailCreature(Prototype, E->uid, E->family, E->rank, -1, nullptr);
		}
	}
	const bool bHasRows = RailBody->GetChildren()->Num() > 0;
	if (bHasRows) FiguresShown.Add(TEXT("rail"));
	if (auto Stage = AEIPortraits::Find(M->GetWorld())) Stage->RetainSlotFigures(FiguresShown);
	if (!bHasRows)
	{
		// A purchase, reroll or board change can retire the old hover target before the HUD rebuild.
		ClearSelectionUi();
		RailWidget.Reset();
		return;
	}
	const bool bWasShown = RailShown();
	RailHost->SetContent(SAssignNew(RailWidget, SEIArenaPanel).Accented(Accented).Edge(Edge).Surface(FLinearColor(.045f, .06f, .065f, .94f)).Strip(FrameTexture(M)).Pad(FMargin(12, 8, 12, 10))
		[SAssignNew(RailScroll, SScrollBox).ScrollBarStyle(&ThumbStyle()).ScrollBarThickness(FVector2D(6, 6)) + SScrollBox::Slot()[RailBody.ToSharedRef()]]);
	// CL-189: its auto-wrapped texts learn their width when painted (STextBlock::OnPaint), so a newly hovered
	// creature's rail came out one line per paragraph shorter on its first frame (43 px at 4K in Russian) and then
	// grew. A new rail is painted transparent and untouchable for two frames (width, then height) and then shown, as
	// arena_tooltips.gd sizes a tip before placing it; a hidden widget is never painted and would not learn. One
	// already shown keeps showing while it is rebuilt.
	if (bWasShown) { RailHost->SetVisibility(EVisibility::Visible); RailHost->SetRenderOpacity(1.f); }
	else { RailHost->SetVisibility(EVisibility::HitTestInvisible); RailHost->SetRenderOpacity(0.f); RailSettle = 2; }
	// A hover builds the rail from the screen's Tick, inside paint: laid out now, its figure is not first drawn at zero
	// size, which cleared its picture (CL-549, as Refresh).
	ChildSlot.GetWidget()->SlatePrepass(GetPrepassLayoutScaleMultiplier());
}

// ---- Results ----

TSharedRef<SWidget> SEIArenaScreen::BuildRewards()
{
	auto M = Mode.Get();
	auto Run = R();
	auto Row = SNew(SHorizontalBox);
	for (int32 I = 0; I < int32(Run->rewards.size()); ++I)
	{
		const auto& Reward = Run->rewards[I];
		const std::string Kind = Reward.get("kind").text();
		const bool Companion = Kind == "companion";
		const bool Disabled = Companion && Run->benchCount() > Run->benchLimit();
		auto Column = SNew(SVerticalBox);
		Column->AddSlot().AutoHeight()[Wrap(EIArenaText::Boon(Kind, false), Serif(20), Gold())];
		const FString Prototype = Companion ? FString(UTF8_TO_TCHAR(Reward.get("prototype").text().c_str())) : FString();
		if (Companion) Column->AddSlot().AutoHeight().Padding(0, 10, 0, 0).HAlign(HAlign_Center)[Figure(FString::Printf(TEXT("reward/%d"), I), Prototype, -1, 0, 160, 110)];
		else Column->AddSlot().AutoHeight().Padding(0, 10, 0, 0)[SNew(SBox).HeightOverride(110)[SNew(SEIArenaRewardArt).Mode(M).Item(EIArenaText::BoonArt(Kind)).Slot(900 + I)]];
		if (Companion) Column->AddSlot().AutoHeight().Padding(0, 10, 0, 0)[Wrap(M->CreatureTitle(Prototype), Sans(14), Gold())];
		Column->AddSlot().AutoHeight().Padding(0, 10, 0, 0)[Wrap(EIArenaText::Boon(Kind, true), Sans(14), Paper())];
		Row->AddSlot().FillWidth(1).Padding(I ? 12 : 0, 0, 0, 0)
			[Button(FString::Printf(TEXT("reward/%d"), I), SNew(SBox).Padding(14)[Column], [M, I] { M->Action(TEXT("reward"), I); }, !Disabled,
				Disabled ? EIArenaText::T(TEXT("Your reserves already hold an extra ally. Choose another reward.")) : FString(), EButton::Mode, FString(), false, EIArenaText::Boon(Kind, false))];
	}
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(TEXT("A moment at camp")))).Font(Serif(28)).ColorAndOpacity(Gold())]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 16, 0, 0)[Wrap(EIArenaText::T(TEXT("Take one reward before the next battle.")), Sans(15), Muted())]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 16, 0, 0)[Row];
}

TSharedRef<SWidget> SEIArenaScreen::BuildResult()
{
	auto M = Mode.Get();
	auto Run = R();
	auto L = League();
	const auto& Result = Run->lastResult;
	const bool Won = int32(Result.get("winner").number(-1)) == 0;
	const FLinearColor Ink = Won ? Gold() : Paper();
	const FSlateFontInfo Edge = Sans(18, 1, Hex(0x05090a));
	const auto Column = SNew(SVerticalBox);
	const auto Outline = [](const FString& Text, const FSlateFontInfo& Font, const FLinearColor& Color) { return SNew(STextBlock).Text(FText::FromString(Text)).Font(Font).ColorAndOpacity(Color).AutoWrapText(true).ShadowOffset(FVector2D(0, 2)).ShadowColorAndOpacity(FLinearColor(0, 0, 0, .85f)); };
	const std::string Own = Stage();
	const FString Title = EIArenaText::T(L ? (Own == "won" ? TEXT("First place") : TEXT("Eliminated")) : (Run->stage == "won" ? TEXT("Expedition complete") : TEXT("The expedition ends")));
	Column->AddSlot().AutoHeight()[Outline(Title, Serif(28, 1, Hex(0x05090a)), Ink)];
	const FString RewardText = L ? (Won ? EIArenaText::Format(TEXT("+%d gold"), int32(Result.get("gold").number(0))) : EIArenaText::Format(TEXT("Health %d/100"), Run->lives))
		: (Won && Run->stage != "won" ? EIArenaText::Format(TEXT("+%d gold"), int32(Result.get("gold").number(0))) : EIArenaText::Format(TEXT("Lives %d/%d"), Run->lives, 3));
	auto Reward = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)[SNew(SEIArenaIcon).Icon(Won ? TEXT("coin") : TEXT("life")).Size(18).Ink(Gold())]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Outline(RewardText, Edge, Ink)];
	Column->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Reward];
	FString Details = EIArenaText::Fill(TEXT("Battle: %d seconds · Damage dealt: %d · Damage taken: %d"), {int32(Result.get("seconds").number(0)), int32(Result.get("damage").isArray() && Result.get("damage").array().size() > 0 ? Result.get("damage").array()[0].number(0) : 0), int32(Result.get("damage").isArray() && Result.get("damage").array().size() > 1 ? Result.get("damage").array()[1].number(0) : 0)});
	Details = RoundTitle() + TEXT(" · ") + (L ? EncounterTitle(0) : FString()) + TEXT("\n") + Details;
	RegisterHover(Reward, FString(), Details);
	if (Result.get("empty_army").boolean(false)) Column->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Outline(EIArenaText::T(TEXT("No creatures were recruited.")), Sans(15, 1, Hex(0x05090a)), Muted())];
	if (L) Column->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Outline(EIArenaText::Format(TEXT("Place %d of %d"), L->placements.empty() ? 0 : L->placements[0], ei::arena::PlayerCount), Sans(20, 1, Hex(0x05090a)), Gold())];
	if (Run->stage == "won" && !L) Column->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Outline(EIArenaText::T(Run->challenge == 2 ? TEXT("The ruins are yours.") : TEXT("A harder expedition awaits.")), Sans(16, 1, Hex(0x05090a)), Paper())];
	if (M->OnlineSession())
		Column->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[TextButton(TEXT("mainmenu"), EIArenaText::T(TEXT("Leave game")), [M] { M->Action(TEXT("mainmenu")); })];
	else
		Column->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[TextButton(TEXT("new"), EIArenaText::T(L ? TEXT("New game") : TEXT("New expedition")), [M] { M->Action(TEXT("new")); }, true, FString(), EButton::Primary, 16, false, 0, 44)];
	return Column;
}

TSharedRef<SWidget> SEIArenaScreen::BuildOutcome()
{
	auto M = Mode.Get();
	auto Run = R();
	const auto Size = HudSize();
	const bool Reward = Run->stage == "reward";
	const double Width = FMath::Min(Reward ? 900.0 : 292.0, Size.X - 48);
	TSharedRef<SWidget> Body = Reward ? BuildRewards() : BuildResult();
	TSharedRef<SWidget> Panel = SNew(SBox).WidthOverride(Width)
		[SNew(SEIArenaPanel).Surface(FLinearColor(.045f, .06f, .065f, 1)).Decorated(Reward).Strip(FrameTexture(M)).Pad(Reward ? FMargin(12, 10) : FMargin(0))[Body]];
	OutcomeWidget = Panel;
	if (Reward)
		return SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)[Panel];
	return SNew(SBox).HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0, 158, 16, 0))[Panel];
}

// ---- Modals ----

TSharedRef<SWidget> SEIArenaScreen::BuildMenuBody()
{
	auto M = Mode.Get();
	auto Run = R();
	auto& S = *M->State();
	auto Box = SNew(SVerticalBox);
	const auto Add = [&](TSharedRef<SWidget> Widget, float Top = 12) { Box->AddSlot().AutoHeight().Padding(0, Top, 0, 0)[Widget]; };
	Add(TextButton(TEXT("menu/menu"), EIArenaText::T(Run && Run->stage == "fight" ? TEXT("Return to battle") : TEXT("Continue")), [this] { CloseModal(); }, true, FString(), EButton::Primary), 0);
	const bool Landing = S.bLanding;
	Add(TextButton(TEXT("arrange"), EIArenaText::T(TEXT("Auto arrange")), [this, M] { Modal = ModalNone; M->Action(TEXT("menu")); M->Action(TEXT("arrange")); }, !Landing && Run && Run->stage == "prepare" && !Run->preparingBattle, EIArenaText::T(TEXT("Deploy your strongest creatures with ranged allies behind the front line."))));
	Add(TextButton(TEXT("undo"), EIArenaText::T(TEXT("Undo")), [this, M] { Modal = ModalNone; M->Action(TEXT("menu")); M->Action(TEXT("undo")); }, !Landing && M->CanUndo(), EIArenaText::T(TEXT("Undo a preparation action. Shop refreshes cannot be refunded."))));
	Add(TextButton(TEXT("menu/guide"), EIArenaText::T(TEXT("Guide")), [this] { OpenGuide(); }));
	Add(TextButton(TEXT("menu/options"), EIArenaText::T(TEXT("Options")), [M] { M->Action(TEXT("options")); }));
	Add(Rule());
	Add(TextButton(TEXT("menu/mainmenu"), EIArenaText::T(M->OnlineSession() ? TEXT("Leave game") : TEXT("Main menu")), [this, M] { if (M->OnlineSession()) { Modal = ModalLeave; Refresh(); } else M->Action(TEXT("mainmenu")); }));
	return Box;
}

TSharedRef<SWidget> SEIArenaScreen::BuildGuideBody()
{
	auto M = Mode.Get();
	const bool Tournament = League() != nullptr;
	const bool Online = M->OnlineSession();
	TArray<TPair<const TCHAR*, const TCHAR*>> Topics;
	const auto T = [&](const TCHAR* A, const TCHAR* B) { Topics.Add(TPair<const TCHAR*, const TCHAR*>(A, B)); };
	T(TEXT("Economy"), Tournament ? TEXT("Every round pays 5 gold, plus interest. Wins add 1 gold and can earn a streak bonus. Every round also grants 1 XP.") : TEXT("Every round pays a bounty and interest on savings at battle start. Victories add a win bonus and a streak bonus. Defeat costs one life, then advances to the next wave."));
	T(TEXT("Preparation"), Online ? TEXT("Everyone has 60 seconds to recruit and arrange their army. The round starts early when all surviving human players are ready. Changing your army cancels ready. Menus and scouting do not pause the timer.") : Tournament ? TEXT("You have 60 seconds to recruit and arrange your army. Rivals prepare at the same time. Menus pause the countdown; watching another board does not.") : TEXT("Preparation lasts 60 seconds on Standard, 45 on Veteran and 30 on Champion. Start early when ready. Menus pause the countdown. An empty field deploys reserves at expiry; with no recruits, you lose the wave."));
	T(TEXT("Recruitment"), TEXT("New recruits join the field if there is room, or wait in reserves. Company level determines shop odds. Train for stronger offers, or refresh to find matching copies."));
	T(TEXT("Shop"), TEXT("Open the shop during battle to recruit, refresh or buy XP. Reserves can be sold. Deployed creatures and their bonuses stay unchanged until the next round."));
	T(TEXT("Evolution"), TEXT("Collect matching creatures to evolve them. Stars mark each stronger form. The creature details show how many you need."));
	T(TEXT("Your army"), TEXT("Select a creature, then its place on the field. Select a reserve, then an ally to swap them. Drag reserves between slots, or select one and then its destination. An empty reserve slot withdraws a creature. Select a creature to reveal the sell area."));
	T(TEXT("Battle"), Online ? TEXT("Both teams fight under AI control. The host runs all battles on the same clock and can switch between normal and double speed. Hover a creature for details. Online battles cannot be paused.") : TEXT("Both teams fight under AI control. Damaging spells cannot hurt allies in Trials. Hover a creature for details. Space pauses combat; the speed control switches between normal and double speed."));
	T(TEXT("Alliances"), TEXT("Different deployed creatures with matching traits activate bonuses. Multiple alliances can be active together. Reserves and duplicates do not add to the count."));
	if (Online) T(TEXT("Players"), TEXT("Up to nine players compete with their own armies. Computers fill empty seats and take over disconnected players. At zero health you are eliminated and can keep watching. If the host leaves, the game ends for everyone."));
	else if (Tournament) T(TEXT("Players"), TEXT("Eight computer opponents build their own armies. Losing costs health based on the round and surviving enemies’ tier and stars. At zero health you are eliminated. Click a player to inspect their army."));
	else T(TEXT("Company"), TEXT("Visit camp every five rounds for experience, supplies or company upgrades. Survive all thirty waves to unlock harder expeditions."));
	if (Tournament)
	{
		T(TEXT("Rounds"), TEXT("Rounds 1–3 and every fifth round are against creeps, which cannot damage player health. Other rounds pair surviving players. Defeat damage depends on surviving enemies’ tier and stars, plus 1 damage per 10 rounds. With an odd player count, one army fights a copy without damaging its owner."));
		T(TEXT("Draw"), TEXT("A draw against another player costs both players 10 health."));
	}
	T(TEXT("Equipment"), TEXT("Each creature carries one item. After rounds 3, 5 and every fifth round, choose one of three rewards. Equip or move items freely during preparation. Selling returns equipment; evolution keeps the surviving creature's item and returns the others to your inventory."));
	T(TEXT("Camera"), TEXT("Use WASD to move the camera. Hold Q/E or drag with the right or middle mouse button to rotate. Both drags also tilt the camera; Shift + middle-drag pans. Use the wheel to zoom. Home restores the starting view."));
	auto Content = SNew(SVerticalBox);
	for (const auto& Topic : Topics)
	{
		// A VBoxContainer's separation is between children, and its scroll bar takes room from the text.
		Content->AddSlot().AutoHeight().Padding(0, Content->NumSlots() ? 12 : 0, 0, 0)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(Topic.Key))).Font(Sans(18)).ColorAndOpacity(Gold())];
		Content->AddSlot().AutoHeight().Padding(0, 12, 0, 0)[Wrap(EIArenaText::T(Topic.Value), Sans(15), Paper())];
		if (FCString::Strcmp(Topic.Key, TEXT("Battle")) == 0)
		{
			Content->AddSlot().AutoHeight().Padding(0, 12, 0, 0)[Wrap(EIArenaText::T(TEXT("In Trials, armor absorbs at most 80% of each damage type. This applies to both teams, including spells.")), Sans(15), Paper())];
			Content->AddSlot().AutoHeight().Padding(0, 12, 0, 0)[Wrap(EIArenaText::T(TEXT("Battles last at most 90 seconds. Ten seconds without damage ends a battle in a draw.")), Sans(15), Paper())];
		}
	}
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).MaxDesiredHeight(float(FMath::Min(440.0, HudSize().Y - 220)))[SAssignNew(GuideScroll, SScrollBox).ScrollBarStyle(&ThumbStyle()).ScrollBarThickness(FVector2D(6, 6)) + SScrollBox::Slot().Padding(0, 0, 8, 0)[Content]]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[TextButton(TEXT("modal/closebutton"), EIArenaText::T(TEXT("Close")), [this] { CloseModal(); }, true, FString(), EButton::Primary)];
}

int32 SEIArenaScreen::LitRewardCard() const
{
	const auto* Run = R();
	if (!Run || !CanChooseEquipment()) return -1;
	for (int32 I = 0; I < int32(Run->pendingItems.size()); ++I)
		if (IsKeyHovered(*FString::Printf(TEXT("chooseitem/%d"), I))) return I;
	return -1;
}

TSharedRef<SWidget> SEIArenaScreen::BuildEquipmentBody()
{
	auto Run = R();
	auto Row = SNew(SHorizontalBox);
	for (int32 I = 0; I < int32(Run->pendingItems.size()); ++I)
	{
		const std::string Kind = Run->pendingItems[I];
		const FString Art = UTF8_TO_TCHAR(Kind.c_str());
		const auto* ItemRule = ei::arena::itemRule(Kind);
		const int32 Tier = ItemRule ? ItemRule->tier : 1;
		const FLinearColor Accent = Hex(aui::costAccent(Tier));
		auto Column = SNew(SVerticalBox);
		Column->AddSlot().AutoHeight().HAlign(HAlign_Center)[SNew(STextBlock).Text(FText::FromString(EIArenaText::Format(TEXT("Tier %d"), Tier) + TEXT(" · ") + EIArenaText::ItemRole(Kind))).TransformPolicy(ETextTransformPolicy::ToUpper).Font(Bold(12)).ColorAndOpacity(Accent)];
		Column->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(0, 8, 0, 0)[SNew(SBox).WidthOverride(112).HeightOverride(112)[SNew(SEIArenaImage).Brush(ItemBrush(Art, FMath::RoundToInt(112 * HudScale())))]];
		Column->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[SNew(SBox).MinDesiredHeight(50).VAlign(VAlign_Center)[Wrap(ItemRule ? EIArenaText::T(ItemRule->name) : FString(), Serif(25), Paper(), ETextJustify::Center)]];
		Column->AddSlot().AutoHeight().Padding(0, 8, 0, 0)[SNew(SBox).HeightOverride(1)[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(Accent.CopyWithNewOpacity(.3f))]];
		// CL-188: the whole card is the choice and lights under the pointer (SEIArenaRewardFrame); no separate
		// "Choose item" bar that reads as a buy button.
		Column->AddSlot().FillHeight(1).Padding(0, 8, 0, 0)[Rich(EIArenaText::ItemEffectMarkup(Kind), 14, Hex(0xd9d8ce))];
		auto Card = SNew(SEIArenaRewardFrame).Tier(Tier).Accent(Accent)
			.Lit_Lambda([this, I] { return LitRewardCard() == I; })[SNew(SBox).Padding(16)[Column]];
		Row->AddSlot().FillWidth(1).Padding(I ? 18 : 0, 0, 0, 0)
			[SNew(SBox).MinDesiredWidth(250).MinDesiredHeight(370)[Button(FString::Printf(TEXT("chooseitem/%d"), I), Card,
				[this, I] { ChooseEquipment(I); }, CanChooseEquipment(), FString(), EButton::Flat, FString(), false,
				ItemRule ? EIArenaText::T(ItemRule->name) : FString())]];
	}
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Row]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 16, 0, 0)[Wrap(EIArenaText::T(TEXT("If you do not choose, the first reward goes to your inventory when battle starts.")), Sans(13), Muted(), ETextJustify::Center)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 16, 0, 0)[Wrap(EIArenaText::T(TEXT("Item tiers 1–5 unlock after rounds 3, 5, 10, 15 and 20. Each reward offers three items of the same tier.")), Sans(12), Muted(), ETextJustify::Center)];
}

TSharedRef<SWidget> SEIArenaScreen::BuildModal()
{
	auto M = Mode.Get();
	auto& S = *M->State();
	const auto Size = HudSize();
	const bool Tournament = S.Mode != 0;
	FString Title;
	float Width = 360;
	TSharedPtr<SWidget> Body;
	bool Decorated = true;
	switch (Modal)
	{
	case ModalGuide: Title = EIArenaText::T(Tournament ? TEXT("Autochess guide") : TEXT("Expedition guide")); Width = 640; Body = BuildGuideBody(); break;
	case ModalEquipment: Title = EIArenaText::T(TEXT("Choose one item")); Width = float(FMath::Min(960.0, Size.X - 48)); Body = BuildEquipmentBody(); Decorated = false; break;
	case ModalConfirm:
		Title = EIArenaText::T(Tournament ? TEXT("New game") : TEXT("New expedition")); Width = 480;
		Body = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Wrap(EIArenaText::T(Tournament ? TEXT("Start a new game? This replaces your saved autochess game.") : TEXT("Start a new expedition? This replaces your current expedition.")), Sans(16), Paper())]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)
				[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1)[TextButton(TEXT("confirm/cancel"), EIArenaText::T(TEXT("Cancel")), [this] { CloseModal(); })]
					+ SHorizontalBox::Slot().FillWidth(1).Padding(12, 0, 0, 0)[TextButton(TEXT("confirm/begin"), EIArenaText::T(Tournament ? TEXT("Start game") : TEXT("Begin expedition")), [this, M]
						{
							const FString Text = M->State()->SeedText.TrimStartAndEnd();
							int64 Number = FMath::RandRange(1, 99999999);
							if (!Text.IsEmpty()) LexTryParseString(Number, *Text);
							Modal = ModalNone;
							if (M->State()->bMenu) M->Action(TEXT("menu"));
							M->BeginRun(FMath::Clamp<int64>(Number, 1, 99999999), M->State()->Challenge, M->State()->Commander, M->State()->AstralRoot, false);
						}, true, FString(), EButton::Primary)]];
		break;
	case ModalLeave:
		Title = EIArenaText::T(TEXT("Leave game")); Width = 480;
		Body = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Wrap(EIArenaText::T(M->OnlineServerSeat(0) == 0 ? TEXT("Leaving closes the online game for everyone.") : TEXT("A computer will take over your army if you leave.")), Sans(16), Paper())]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[TextButton(TEXT("leave/cancel"), EIArenaText::T(TEXT("Cancel")), [this] { CloseModal(); })]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[TextButton(TEXT("leave/confirm"), EIArenaText::T(TEXT("Leave game")), [M] { M->Action(TEXT("mainmenu")); })];
		break;
	default:
		if (M->OnlineLost())
		{
			// arena_online_screen.gd _disconnected: "Connection lost", the reason and only the way to the main menu
			// (PAR-bf91c63: before, the ordinary menu's Continue resumed the tournament offline).
			Title = EIArenaText::T(TEXT("Connection lost")); Width = 480;
			Body = SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Wrap(M->State()->OnlineClosedText, Sans(16), Paper())]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[TextButton(TEXT("menu/mainmenu"), EIArenaText::T(TEXT("Main menu")), [M] { M->Action(TEXT("mainmenu")); }, true, FString(), EButton::Primary)];
			break;
		}
		Title = EIArenaText::T(Tournament ? TEXT("Autochess") : TEXT("Trials of the Allods")); Body = BuildMenuBody(); break;
	}
	auto Heading = SNew(SHorizontalBox);
	const bool Centre = Modal == ModalEquipment;
	if (Centre) Heading->AddSlot().AutoWidth()[SNew(SBox).WidthOverride(44)];
	Heading->AddSlot().FillWidth(1).VAlign(VAlign_Center)[Wrap(Title, Serif(Centre ? 34 : 28), Centre ? Hex(0xf1dfb6) : Gold(), Centre ? ETextJustify::Center : ETextJustify::Left)];
	Heading->AddSlot().AutoWidth().VAlign(VAlign_Center)[IconButton(TEXT("modal/close"), TEXT("close"), [this] { CloseModal(); }, EIArenaText::T(TEXT("Close")), 44, 22, Paper())];
	auto Column = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Heading];
	if (!Centre) Column->AddSlot().AutoHeight().Padding(0, 12, 0, 0)[Rule()];
	Column->AddSlot().AutoHeight().Padding(0, 12, 0, 0)[Body.ToSharedRef()];
	return SNew(SOverlay)
		+ SOverlay::Slot()[Button(TEXT("modal/dim"), SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.0019f, .0023f, .0019f, .65f)), [this] { CloseModal(); }, true, FString(), EButton::Flat)]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SBox).WidthOverride(Width)[SNew(SEIArenaPanel).Surface(FLinearColor(.045f, .06f, .065f, 1)).Decorated(Decorated).Strip(FrameTexture(M))[Column]]];
}

TSharedRef<SWidget> SEIArenaScreen::BuildEvolution()
{
	auto M = Mode.Get();
	auto Rules = M->Rules();
	const auto& N = NoticeNow;
	const auto FigureColumn = [&](const FString& Id, int32 Rank, bool Upgraded, const TCHAR* Key)
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[EIArenaStars::Widget(Rank + 1, N.Family)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[Figure(Key, Id, N.Family, Rank, 100, 66)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 0)[SNew(SBox).MinDesiredHeight(44)[Wrap(M->CreatureTitle(Id, N.Family, Rank), Sans(16), Upgraded ? Gold() : Muted(), ETextJustify::Center)]];
	};
	auto Box = SNew(SVerticalBox);
	Box->AddSlot().AutoHeight().HAlign(HAlign_Center)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(TEXT("Evolved")))).Font(Serif(20)).ColorAndOpacity(Gold())];
	Box->AddSlot().AutoHeight().Padding(0, 6, 0, 0)
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[FigureColumn(N.From, N.OldRank, false, TEXT("evolve/from"))]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12, 0)[SNew(STextBlock).Text(FText::FromString(TEXT("→"))).Font(Sans(24)).ColorAndOpacity(Gold())]
			+ SHorizontalBox::Slot().FillWidth(1)[FigureColumn(N.To, N.Rank, true, TEXT("evolve/to"))]];
	if (Rules)
	{
		const auto Before = Rules->preview(N.Family, N.OldRank), After = Rules->preview(N.Family, N.Rank);
		Box->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Wrap(EIArenaText::Format(TEXT("Health %d → %d"), int32(Before.maxHp), int32(After.maxHp)) + TEXT("\n") + EIArenaText::Format(TEXT("Attack %d → %d"), int32(Before.attack), int32(After.attack)), Sans(14), Paper(), ETextJustify::Center)];
	}
	if (N.bNextRound) Box->AddSlot().AutoHeight().Padding(0, 6, 0, 0)[Wrap(EIArenaText::T(TEXT("On the field next round.")), Sans(13), Gold(), ETextJustify::Center)];
	return SNew(SBox).WidthOverride(292)[SNew(SEIArenaPanel).Surface(FLinearColor(.045f, .06f, .065f, 1)).Strip(FrameTexture(M)).Visibility(EVisibility::HitTestInvisible)[Box]];
}

TSharedRef<SWidget> SEIArenaScreen::BuildTooltip()
{
	auto M = Mode.Get();
	const FMargin Padding(12, 10);
	constexpr float IconSize = 72, IconGap = 12;
	// Slate's auto-wrap learns the allotted width on paint. Size the text from the
	// tooltip's actual width while it is still hidden, including the heading's icon.
	const auto TextWidth = [this, Padding] { return FMath::Max(1.f, float(TipSize.X) - Padding.GetTotalSpaceAlong<Orient_Horizontal>()); };
	auto Body = SNew(STextBlock).Font(Sans(14)).ColorAndOpacity(Paper()).WrapTextAt_Lambda(TextWidth).Text_Lambda([this] { return FText::FromString(TipText); });
	auto Heading = SNew(STextBlock).Font(Sans(18)).ColorAndOpacity(Gold())
		.WrapTextAt_Lambda([this, TextWidth] { return FMath::Max(1.f, TextWidth() - (TipItem.IsEmpty() ? 0.f : IconSize + IconGap)); })
		.Text_Lambda([this] { return FText::FromString(TipTitle); }).Visibility_Lambda([this] { return TipTitle.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; });
	auto Column = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, IconGap, 0)[SNew(SBox).WidthOverride(IconSize).HeightOverride(IconSize).Visibility_Lambda([this] { return TipItem.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
					[SNew(SEIArenaImage).BrushLambda([this] { return TipItem.IsEmpty() ? nullptr : ItemBrush(TipItem, FMath::RoundToInt(72 * HudScale())); })]]
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[Heading]]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)[Body];
	auto Panel = SNew(SBox).WidthOverride_Lambda([this] { return FOptionalSize(FMath::Max(80.f, float(TipSize.X))); }).Visibility_Lambda([this] { return bTipShown && !TipText.IsEmpty() && TipSettle == 0 ? EVisibility::HitTestInvisible : EVisibility::Hidden; })
		[SNew(SEIArenaPanel).Pad(Padding).Surface(FLinearColor(.045f, .06f, .065f, .99f)).Strip(FrameTexture(M))[Column]];
	TooltipWidget = Panel;
	return Panel;
}
