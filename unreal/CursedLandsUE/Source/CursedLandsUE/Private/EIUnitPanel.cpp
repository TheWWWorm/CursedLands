// The HUD's unit panel (game/src/ui/unit_panel.gd UnitPanel) on AEIHUD: the
// rules and sprites are ei::hud's (panelParts, panelTabAt, ...), the figure
// is AEIPortraits::PanelFigure, the texts are the panel's font 0 (Times New
// Roman at UiScale.font_px(k, 0), ei::camp::fontPx) with a 1 px shadow.
#include "EIHUD.h"
#include "EICoopFrontend.h"
#include "EICoopPlayerController.h"
#include "EIUnitView.h"
#include "EIText.h"
#include "EIFigureComponent.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "EIAudioSubsystem.h"
#include "EIFormats_camp.h"
#include "EIFormats_spells.h"
#include "EIGameMode.h"
#include "EIGameData.h"
#include "EIPlayerController.h"
#include "EIPortraits.h"
#include "EITipPaint.h"
#include "EIUnitPanelDetails.h"
#include "EIUIFont.h"
#include "EIUnit.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EIGameplaySettings.h"
#include "EIGamepadSubsystem.h"
#include "Widgets/SLeafWidget.h"

std::array<float, 7> EIUnitArmor(const AEIUnit& Unit, int32 Slot, bool bNamed, int32 Level)
{
	std::array<float, 7> Natural{};
	for (int32 T = 0; T < 7; ++T)
	{
		Natural[size_t(T)] = Unit.Protection(T);
	}
	std::array<std::array<float, 7>, 4> Worn{};
	for (int32 G = 0; G < 4 && G < Unit.Stats.Worn.Num(); ++G)
	{
		const TArray<float>& GroupLayers = Unit.Stats.Worn[G].Layers;
		for (int32 I = 0; I + 6 < GroupLayers.Num(); I += 7)
		{
			for (int32 T = 0; T < 7; ++T)
			{
				Worn[size_t(G)][size_t(T)] += GroupLayers[I + T];
			}
		}
	}
	int Types6[6] = {};
	bool Counts[6] = {};
	for (int32 I = 0; I < 6 && I < int32(Unit.Body.parts.size()); ++I)
	{
		Types6[I] = Unit.Body.parts[size_t(I)].type;
		Counts[I] = Unit.Body.parts[size_t(I)].state > 1;
	}
	if (Slot >= 0)
	{
		if (Slot >= 6 || Types6[Slot] < 0 || Types6[Slot] >= 4) return {};
		return Worn[size_t(Types6[Slot])];
	}
	return ei::hud::panelArmor(Natural, bNamed,
		ei::play::difficulty(Level, ei::play::DifficultyKey::Absorption, false, false), Types6, Counts, Worn);
}

namespace
{
// UnitPanel.TEXT / LOST and PART_TEXT by part type (head, torso, arm, leg).
const FLinearColor PanelTextColor = EIUIFont::TextColor;
const FLinearColor PanelLostColor(1.0f, 0.0f, 0.0f);
const TCHAR* PanelPartText[4] = {TEXT("string hl_skull"), TEXT("string hl_torso"), TEXT("string hl_arm"), TEXT("string hl_leg")};

FEICoopPanelAttributes BuildPanelAttributes(const AEIUnit& Unit, bool bParty)
{
	FEICoopPanelAttributes Out;
	Out.Health = ei::play::shownHp(Unit.HP);  // GitHub #254: rounded as the original's unit view
	Out.MaxHealth = ei::play::shownHp(Unit.Stats.MaxHP);
	Out.Stamina = int32(Unit.Mana);
	Out.MaxStamina = int32(Unit.Stats.MaxMana);
	// A party unit uses its current gait, other units use their race's run speed.
	const float Run = Unit.Stats.RaceRun;
	const float Walk = Unit.Stats.RaceWalk;
	float Race = Run;
	if (bParty)
	{
		Race = Unit.Stance == 2 ? (Unit.Stats.bStanceSpeeds ? Unit.Stats.RaceCrawl : Walk)
			: Unit.Stance == 1 ? (Unit.Stats.bStanceSpeeds ? Unit.Stats.RaceSneak : Walk) : Unit.bGaitRun ? Run : Walk;  // AUD-e355c89
	}
	Out.Speed = ei::hud::panelSpeed(Race, Unit.MovementFactor(), 1.f) * 7.5f;
	Out.Locomotion = Unit.Stats.Locomotion;
	Out.Sight = FMath::RoundToInt(Unit.SightCm() / 100.0f * Unit.SightFactor());
	const int32 Level = EIDifficultyLevel();
	Out.Attack = Unit.AttackRating(Level);
	Out.Defence = Unit.DefenceRating(Level);
	// PAR-274086e: the range a blow samples, the held item's for a named unit, scaled by Strength / Weakness as the
	// blow is (the original's GetAttackParams); before, the prototype's unbuffed stats.
	float ShownMin = 0, ShownMax = 0;
	TArray<float> ShownTypes;
	Unit.ShownDamageRange(ShownMin, ShownMax, ShownTypes);
	Out.DamageMin = int32(ShownMin);
	Out.DamageMax = int32(ShownMax);
	std::vector<float> Types;
	for (const float Type : ShownTypes)
	{
		Types.push_back(Type);
	}
	const int32 DamageKind = ei::hud::panelBestDamage(Types);
	Out.DamageKind = DamageKind < 7 ? DamageKind : INDEX_NONE;
	Out.Actions = int32(Unit.Actions());
	Out.BaseLevel = Unit.Stats.BaseLevel;
	Out.bHasSpells = !Unit.Stats.ProtoSpells.IsEmpty();
	// The original's Attributes renderer (FUN_00647000) and unit_panel.gd: a network game's party hero shows its
	// unspent experience (Session.multiplayer_game, the host's session; the guest receives the row).
	if (bParty && Unit.IsPartyHero())
		if (const UEICoopFrontend* Coop = UEICoopFrontend::Get(&Unit); Coop && Coop->InGame()) Out.Experience = int32(Unit.Experience);

	const auto Armor = EIUnitArmor(Unit, -1, ei::play::namedUnit(Unit.ScriptId, Unit.bPlayerUnit), Level);
	Out.Armour = int32(Armor[6]);
	std::vector<int> Above, Below;
	ei::hud::panelArmorLists(Armor, Above, Below);
	for (const int T : Above)
	{
		Out.Resistances |= uint8(1u << T);
	}
	for (const int T : Below)
	{
		Out.Vulnerabilities |= uint8(1u << T);
	}
	return Out;
}

TArray<FEICoopPanelEffect> BuildPanelEffects(const AEIUnit& Unit, const ei::Database* PublishedDb = nullptr,
	int32 MaxCount = FEICoopPanelDetails::MaxEffects)
{
	TArray<FEICoopPanelEffect> Effects;
	for (const auto& [Name, Buff] : Unit.Buffs)
	{
		if (Effects.Num() == MaxCount)
		{
			break;
		}
		const std::string Spell = ei::hud::panelEffectSpell(Name);
		if (PublishedDb && !ei::spells::parse(*PublishedDb, Spell).proto)
		{
			continue;
		}
		FEICoopPanelEffect& Row = Effects.AddDefaulted_GetRef();
		Row.Spell = UTF8_TO_TCHAR(Spell.c_str());
		Row.Steps = ei::hud::panelEffectSteps(Buff.ticks);
		Row.Seconds = ei::hud::panelBuffSeconds(Buff.ticks);
	}
	return Effects;
}

bool IsDetailTab(ei::hud::PanelTab Tab)
{
	return Tab == ei::hud::PanelTab::Attributes || Tab == ei::hud::PanelTab::Effects;
}
}  // namespace

FEICoopPanelDetails EIBuildPanelDetails(const AEIUnit& Unit, bool bParty, const AEIUnit* Viewer)
{
	FEICoopPanelDetails Details;
	Details.Attributes = BuildPanelAttributes(Unit, bParty);
	Details.Attributes.Level = Unit.Level();
	if (Viewer) Details.Attributes.ViewerLevel = Viewer->Level();
	if (const auto* Db = UEIGameDataSubsystem::Db(&Unit))
	{
		Details.Effects = BuildPanelEffects(Unit, Db);
	}
	Details.EffectCount = int32(Unit.Buffs.size());
	return Details;
}

// The panel's texts (viewport pixels), each with its 1 px (scaled) shadow.
class SEIPanelText : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIPanelText) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&) { SetVisibility(EVisibility::HitTestInvisible); }
	struct FItem
	{
		FString Text;
		FLinearColor Color;
		FVector2f At;
		FSlateFontInfo Font;
		float Shadow = 1.0f;
	};
	TArray<FItem> Items;
	// GameData.TipLayer over the field (EITipPaint): set each frame a tip shows.
	EITip::FState Tip;
	FVector2f TipView = FVector2f::ZeroVector;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle&, bool) const override
	{
		const float Scale = G.Scale;
		for (const FItem& I : Items)
		{
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				if (Pass == 0 && I.Shadow <= 0.0f)
				{
					continue;  // an outlined text (its font's outline) has no shadow
				}
				const float D = Pass == 0 ? I.Shadow : 0.0f;
				const FPaintGeometry At = G.ToPaintGeometry(FVector2f(4096.0f, 512.0f), FSlateLayoutTransform(1.0f / Scale, (I.At + FVector2f(D, D)) / Scale));
				FSlateDrawElement::MakeText(Out, Layer + Pass, At, I.Text, I.Font, ESlateDrawEffect::None, Pass == 0 ? EIUIFont::ShadowColor : I.Color);
			}
		}
		if (!Tip.Shown.IsEmpty())
		{
			auto Px = [&G, Scale](float X, float Y, float W, float H)
			{
				return G.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale));
			};
			// Leave room for the outlined control guide below the tooltip fill.
			return EITip::Paint(Out, Layer + 3, Px, TipView, Tip);
		}
		return Layer + 2;
	}
};

void AEIHUD::ReleasePanelText()
{
	if (PanelText.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(PanelText.ToSharedRef());
	}
	PanelText.Reset();
}

void AEIHUD::DrawPanelBuffIcons(const TArray<FEICoopPanelEffect>& Effects, float Off, float K)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (Effects.IsEmpty() || !Data || !Data->IsOpen() || !Data->Game().db) return;
	const TSharedPtr<FSlateFontMeasure> Measure =
		FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	const float Side = ei::hud::panelBuffSide(Effects.Num());
	int32 Row = 0;
	for (const FEICoopPanelEffect& Effect : Effects)
	{
		const ei::hud::Rect R = ei::hud::panelBuffIcon(Row++, Side);
		const ei::spells::Spell Sp = ei::spells::parse(*Data->Game().db, TCHAR_TO_UTF8(*Effect.Spell));
		const int32 Texture = Sp.proto ? int32(ei::Database::number(*Sp.proto, "texture_type", -1.0f)) : -1;
		UTexture2D* Icon = Texture >= 0 ? SpellIcon(Texture, false) : nullptr;
		if (!Icon)
		{
			continue;
		}
		FCanvasTileItem Tile(FVector2D((R.x - Off) * K, R.y * K), Icon->GetResource(), FVector2D(R.w * K, R.h * K),
			FVector2D(0.0f, 1.0f), FVector2D(1.0f, 0.0f), FLinearColor::White);
		Tile.BlendMode = SE_BLEND_Translucent;
		DrawUiItem(Tile);
		const FString Seconds = FString::FromInt(Effect.Seconds);
		int32 Size = ei::hud::panelBuffFontPx(R.w, K);
		auto FontAt = [K](int32 At)
		{
			FSlateFontInfo F = EIUIFont::Info(At);
			F.OutlineSettings.OutlineSize = FMath::Max(1, FMath::RoundToInt(K));
			F.OutlineSettings.OutlineColor = FLinearColor::Black;
			return F;
		};
		auto Width = [&](int32 At) { return Measure.IsValid() ? float(Measure->Measure(Seconds, FontAt(At)).X) : float(Seconds.Len() * At) * 0.5f; };
		while (Size > 6 && Width(Size) > R.w * K - 2.0f * K)
		{
			--Size;
		}
		const FSlateFontInfo Font = FontAt(Size);
		// draw_string's baseline 2 units above the icon's lower edge.
		const float Ascent = Measure.IsValid() ? float(Measure->GetMaxCharacterHeight(Font) + Measure->GetBaseline(Font)) : float(Size) * 0.8f;
		if (PanelText.IsValid())
		{
			PanelText->Items.Add({Seconds, FLinearColor::White, FVector2f((R.x - Off) * K + (R.w * K - Width(Size)) * 0.5f, (R.y + R.h) * K - 2.0f * K - Ascent), Font, 0.0f});
		}
		++PanelBuffIcons;
		PanelBuffSeconds.Add(Seconds);
	}
}

void AEIHUD::DrawPanelTabMark(ei::hud::PanelTab Hover, float Off, float K)
{
	if (Hover == ei::hud::PanelTab::None) return;
	const ei::hud::Rect R = ei::hud::panelTabRect(Hover);
	const float Slide = Hover == ei::hud::PanelTab::Toggle ? 0.0f : Off;
	DrawRect(PanelTextColor, (R.x + 1.0f - Slide) * K, (R.y + 2.0f) * K, 1.5f * K, (R.h - 4.0f) * K);
}

const FEICoopPanelDetails* AEICoopPlayerController::SeatPanelDetails(uint64 Unit, FEICoopPanelDetails& Local)
{
	HUDRequestPanelDetails(int64(Unit));
	return HUDPanelDetails(int64(Unit));
}

const FEICoopPanelDetails* AEIPlayerController::SeatPanelDetails(uint64 Unit, FEICoopPanelDetails& Local)
{
	const AEIUnit* U = UnitByKey(Unit);
	if (!U) return nullptr;
	const auto& Members = PartyUnits();
	const AEIUnit* Viewer = Members.IsEmpty() ? nullptr : Members[0].Get();
	Local = EIBuildPanelDetails(*U, U->bPlayerUnit, Viewer);
	return &Local;
}

AEIUnit* AEIHUD::PanelUnitForDiagnostics() const
{
	return Cast<AEIUnit>(PanelSubject.Get());
}

// UnitPanel: one read of the unit for the panel, including the name, pools, injuries and shown outfit.
// The native seat builds the requested details locally. A replica's seat requests them from the authority.
void AEIHUD::DrawPanelView(AEICampaignViewController& PC, const ei::unitview::Record* View, AActor* Subject,
	const ei::coophud::Context& Context, bool bSupportsDetails, TFunctionRef<const FEICoopPanelDetails*(bool)> QueryDetails)
{
	FPanelSeat Seat;
	Seat.bDetailsSupported = bSupportsDetails;
	if (!Seat.bDetailsSupported && IsDetailTab(Panel.view)) Panel.view = ei::hud::PanelTab::General;
	const auto Model = ei::coophud::panel(View, Context);
	Seat.bPresent = Model.present && Subject;
	Seat.bCompare = PC.FieldHasOwnUnits();
	Seat.bPointer = PC.FieldPointerAt(Seat.MX, Seat.MY);
	const auto* Details = QueryDetails(Seat.bPresent && Seat.bDetailsSupported && PanelWantsDetails());
	FEICoopPanelDetails Shown;
	if (Seat.bPresent)
	{
		if (Details)
		{
			// A details reply can lag behind the displayed pools (CL-36).
			Shown = *Details;
			Shown.Attributes.Health = ei::play::shownHp(View->health);
			Shown.Attributes.MaxHealth = ei::play::shownHp(View->maxHealth);
			Shown.Attributes.Stamina = int32(View->stamina);
			Shown.Attributes.MaxStamina = int32(View->maxStamina);
			Seat.Details = &Shown;
		}
		auto& Unit = Seat.Unit;
		Unit.present = true;
		Unit.party = Model.party;
		Unit.health = Model.health;
		Unit.stamina = Model.stamina;
		Unit.ruler = View->hasPanelScale ? View->infoScale : 0;
		auto& Lines = Seat.Lines;
		Lines.Name = EIUnitView::LocalizedName(*View, this);
		Lines.bParts = View->hasBody;
		Lines.Health = View->health;
		Lines.Stamina = View->stamina;
		Lines.bParty = Model.party;
		for (size_t I = 0; I < View->body.size(); ++I)
		{
			Lines.PartState[I] = Unit.partState[I] = Model.state[I];
			Lines.PartLost[I] = Unit.partLost[I] = Model.lost[I];
			Lines.PartType[I] = View->body[I].type;
			Unit.partFraction[I] = Model.fraction[I];
		}
		Seat.Figure = [Subject, View](AEIPortraits& Stage, float K, float Shade)
		{
			return Stage.PanelFigureView(Subject, *View, Subject->FindComponentByClass<UEIFigureComponent>(), K, Shade);
		};
	}
	DrawPanel(Seat);
}

void AEIHUD::DrawPanelLines(const FPanelLines& L, UEIGameDataSubsystem* Data, const FPanelLinePainter& Text)
{
	Text({5, 5, 150, 15}, L.Name, PanelTextColor, true, true);
	if (Panel.view == ei::hud::PanelTab::Parts && L.bParts && Data)
	{
		for (int32 I = 0; I < 6; ++I)
		{
			if (L.PartState[I] == 0)
			{
				continue;
			}
			// Centred over the bar (its frame spans x + 20 .. + 80).
			const ei::Vec2 At = ei::hud::panelPartPos(I);
			const int32 Type = FMath::Clamp(L.PartType[I], 0, 3);
			FString Label = Data->TextLine(PanelPartText[Type]);
			if (Label.IsEmpty()) Label = FString(PanelPartText[Type]).RightChop(7);
			Text({At.x - 15, At.y, 90, 15}, Label, L.PartLost[I] ? PanelLostColor : PanelTextColor, true, false);
		}
	}
	if (Panel.view == ei::hud::PanelTab::General || Panel.view == ei::hud::PanelTab::Parts)
	{
		Text({130, 185, 30, 15}, FString::FromInt(ei::play::shownHp(L.Health)), PanelTextColor, false, false);
		if (L.bParty)
		{
			Text({130, 200, 30, 15}, FString::FromInt(int32(L.Stamina)), PanelTextColor, false, false);
		}
	}
}

void AEIHUD::AddPanelText(const FString& Text, const FLinearColor& Color, const FVector2f& At, const FSlateFontInfo& Font, float Shadow)
{
	if (PanelText.IsValid())
	{
		PanelText->Items.Add({Text, Color, At, Font, Shadow});
	}
}

void AEIHUD::BeginPanelText()
{
	if (!PanelText.IsValid() && GEngine && GEngine->GameViewport && FSlateApplication::IsInitialized())
	{
		PanelText = SNew(SEIPanelText);
		GEngine->GameViewport->AddViewportWidgetContent(PanelText.ToSharedRef(), 10);
	}
	ClearPanelText();
}

void AEIHUD::ClearPanelText()
{
	if (PanelText.IsValid())
	{
		PanelText->Items.Reset();
		PanelText->Tip.Shown.Reset();
	}
}

void AEIHUD::ShowPanelTip(const FString& Text, const FVector2f& Pointer, const FVector2f& View)
{
	if (!PanelText.IsValid())
	{
		return;
	}
	PanelText->Tip.Shown = Text;
	PanelText->TipView = View;
	// TipLayer places the box when the text appears; it stays while the text does.
	if (Text != TipAnchored)
	{
		TipAnchored = Text;
		TipAnchor = Pointer;
	}
	PanelText->Tip.Anchor = TipAnchor;
}

void AEIHUD::KeyPanel(int32 View)
{
	if (const auto* Seat = Cast<AEICampaignViewController>(PlayerOwner);
		Seat && View > 1 && !Seat->HUDPanelDetailsSupported())
	{
		return;
	}
	++PanelKeys;
	if (ei::hud::keyPanel(Panel, ei::hud::PanelTab(1 + FMath::Clamp(View, 0, 3))))
	{
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\sling.wav"));
	}
	PanelPickLeft = 0.0f;
}

bool AEIHUD::ClickPanel(float X, float Y, float W, float H)
{
	const ei::hud::PanelTab T = ei::hud::panelTabAtScreen(Panel, X, Y, W, H);
	if (T == ei::hud::PanelTab::None)
	{
		return false;
	}
	++PanelClicks;
	if (ei::hud::clickPanel(Panel, T))
	{
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\sling.wav"));
	}
	else
	{
		// GitHub #226: the original's panel click handler (game.exe 0x648330) plays buttons\battle\click.wav for the
		// four view tabs (hit 1..4) and the sling only for the Open / Close spot. Before, a tab click was silent.
		// Its keys (, . / ', 0x63aeab) stay silent when they only switch the view, as here.
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
		++PanelTabSounds;
	}
	PanelPickLeft = 0.0f;
	return true;
}

void AEIHUD::DrawPanelDetails(const FEICoopPanelDetails& Details, bool bParty, bool bCompare,
	UEIGameDataSubsystem& Data, float K, const FPanelLinePainter& Text)
{
	if (Panel.view == ei::hud::PanelTab::Attributes)
	{
		const auto Txt = [&Data](const FString& Key)
		{
			const FString Value = Data.TextLine(Key);
			FString Left, Right;
			return !Value.IsEmpty() ? Value : Key.Split(TEXT(" "), &Left, &Right) ? Right : Key;
		};
		const FEICoopPanelAttributes& A = Details.Attributes;
		TArray<FString> Lines;
		Lines.Add(FString::Printf(TEXT("%s %d/%d"), *Txt(TEXT("string infounit_0")), A.Health, A.MaxHealth));
		Lines.Add(FString::Printf(TEXT("%s %d/%d"), *Txt(TEXT("string infounit_1")), A.Stamina, A.MaxStamina));
		// PAR-f3da802: 0x647000 adds "move_<kind - 1>" for a locomotion over 1: "(Levitates)" for a flier, "(Stands)"
		// for a rooted Fungus (before: move_3 "(Flies)" by altitude, nothing for a rooted unit).
		const FString Move = A.Locomotion > 1 ? Txt(FString::Printf(TEXT("string move_%d"), A.Locomotion - 1)) : FString();
		Lines.Add(FString::Printf(TEXT("%s %.1f %s"), *Txt(TEXT("string infounit_2")), A.Speed, *Move).TrimEnd());
		Lines.Add(FString::Printf(TEXT("%s %d%s"), *Txt(TEXT("string infounit_6")), A.Sight, *Txt(TEXT("string infounit_13"))));
		Lines.Add(FString::Printf(TEXT("%s %d"), *Txt(TEXT("string infounit_3")), A.Attack));
		Lines.Add(FString::Printf(TEXT("%s %d"), *Txt(TEXT("string infounit_4")), A.Defence));
		FString Damage = FString::Printf(TEXT("%s %d-%d"), *Txt(TEXT("string infounit_9")), A.DamageMin, A.DamageMax);
		if (A.DamageKind >= 0 && A.DamageKind < 7)
		{
			Damage += TEXT(" ") + Txt(FString::Printf(TEXT("string dmg_%d"), A.DamageKind));
		}
		Lines.Add(MoveTemp(Damage));
		Lines.Add(FString::Printf(TEXT("%s %d"), *Txt(TEXT("string infounit_15")), A.Actions));
		Lines.Add(FString::Printf(TEXT("%s %d"), *Txt(TEXT("string infounit_10")), A.Armour));
		const uint8 Mask = bParty ? A.Vulnerabilities : A.Resistances;
		if (Mask)
		{
			TArray<FString> Kinds;
			for (int32 T = 0; T < 6; ++T)
			{
				if (Mask & (1u << T))
				{
					Kinds.Add(Txt(FString::Printf(TEXT("string dmg_%d"), T)));
				}
			}
			Lines.Add(Txt(bParty ? TEXT("string infounit_12") : TEXT("string infounit_11"))
				+ TEXT(" ") + FString::Join(Kinds, TEXT(", ")));
		}
		if (bParty && A.Experience >= 0)
		{
			Lines.Add(FString::Printf(TEXT("%s %d"), *Txt(TEXT("string camp_current_exp")), A.Experience));
		}
		if (!bParty)
		{
			if (A.bHasSpells)
			{
				Lines.Add(Txt(TEXT("string infounit_5")));
			}
			if (bCompare)
			{
				Lines.Add(Txt(TEXT("string infounit_16")) + TEXT(" ")
					+ Txt(UTF8_TO_TCHAR(ei::hud::panelConsiderKey(A.Level, A.ViewerLevel).c_str())));
			}
		}
		for (int32 I = 0; I < Lines.Num(); ++I)
		{
			Text({5, 35.0f + 15.0f * float(I), 150, 15}, Lines[I], PanelTextColor, false, true);
		}
		PanelAttributes = MoveTemp(Lines);
		return;
	}

	// Each effect shows the same icon, title and 15-tick timer on both peers.
	const float Off = ei::hud::panelOffset(Panel.slide);
	for (int32 I = 0; I < Details.Effects.Num() && I < FEICoopPanelDetails::EffectRows; ++I)
	{
		const FEICoopPanelEffect& Effect = Details.Effects[I];
		const std::string Spell = TCHAR_TO_UTF8(*Effect.Spell);
		const ei::spells::Spell Sp = ei::spells::parse(*Data.Game().db, Spell);
		const int32 Texture = Sp.proto ? int32(ei::Database::number(*Sp.proto, "texture_type", -1.0f)) : -1;
		if (UTexture2D* Icon = Texture >= 0 ? SpellIcon(Texture, false) : nullptr)
		{
			const ei::hud::Rect R = ei::hud::panelEffectIcon(I);
			FCanvasTileItem Tile(FVector2D((R.x - Off) * K, R.y * K), Icon->GetResource(), FVector2D(R.w * K, R.h * K),
				FVector2D(0.0f, 1.0f), FVector2D(1.0f, 0.0f), FLinearColor::White);
			Tile.BlendMode = SE_BLEND_Translucent;
			DrawUiItem(Tile);
		}
		Text(ei::hud::panelEffectName(I), UTF8_TO_TCHAR(ei::spells::title(Data.Game(), Spell).c_str()), PanelTextColor, false, true);
		Text(ei::hud::panelEffectTime(I), FString::FromInt(Effect.Steps), PanelTextColor, false, false);
	}
}

bool AEIHUD::PanelTick(AEICampaignViewController* Seat, uint64& Pick)
{
	// Face enter, switch and leave refresh the preview immediately, even when paused (GH-351).
	// Other controls still block picking through to the world (unit_panel.gd _pick, AUD-d83bb06).
	ei::hud::advancePanel(Panel, float(FApp::GetDeltaTime()));
	PanelPickLeft -= float(FApp::GetDeltaTime());
	float X = 0.0f, Y = 0.0f;
	int32 W = 0, H = 0;
	const bool Pointer = !bJournal && !UEIGamepadSubsystem::IgnoresHover(Seat) && Seat->FieldPointerAt(X, Y);
	if (Pointer) Seat->GetViewportSize(W, H);
	const bool InView = W > 0 && H > 0;
	const ei::hud::Layout L{float(W), float(H)};
	const uint64 Face = InView && Y >= L.y(ei::hud::faceCell(0, 1).y) && FieldWidgetsVisible()
		? FieldFaceKeyAt(*Seat, X, Y, float(W), float(H)) : 0;
	// An explicit examination or a retired body must be reflected even between hover polls.
	const uint64 Inspected = Seat->SeatExaminedUnit();
	if (PanelPickLeft > 0.0f && Face == LastPanelFace && Inspected == LastPanelExamined
		&& (!PanelEntity || (PanelSubject.IsValid() && PanelSubject.Get() == Seat->SeatMemberBody(PanelEntity)))) return false;
	LastPanelExamined = Inspected;
	LastPanelFace = Face;
	PanelPickLeft = 0.1f;
	uint64 Under = Face;
	if (!Face && Pointer && (!InView || !CursorOverHud(X, Y, float(W), float(H)))) Under = Seat->FieldPointerUnit();
	const auto Living = [Seat](uint64 Key)
	{
		FEISeatUnit U;
		return Key && Seat->SeatUnit(Key, U) && U.bAlive;
	};
	Pick = ei::hud::panelPick(Inspected, Living(Inspected), Under, Living(Under), Seat->SeatFirstSelected());
	return true;
}

bool AEIHUD::PanelWantsDetails() const
{
	return ei::hud::panelOffset(Panel.slide) < 180.0f && (IsDetailTab(Panel.view)
		|| (Panel.view == ei::hud::PanelTab::General && UEIGameplaySettings::BuffIconsNow() == 1));
}

void AEIHUD::DrawPanel(const FPanelSeat& Seat)
{
	const ei::hud::PanelLayout L{float(Canvas->ClipY), float(Canvas->ClipX)};
	const float K = L.k();
	const float Off = ei::hud::panelOffset(Panel.slide);
	PanelName = Seat.bPresent ? Seat.Lines.Name : FString();
	PanelTexts.Reset();
	PanelAttributes.Reset();
	PanelBuffSeconds.Reset();
	PanelBuffIcons = 0;
	BeginPanelText();
	// Hovering the tabs: their tips (texts.res tip 10100..10104, with the view's key: GameData.tip_key). The panel is
	// at the top, so the tip hangs under the pointer (CL-514: the host's had been put back above it).
	const ei::hud::PanelTab Hover = Seat.bPointer ? ei::hud::panelTabAt(Panel, Seat.MX / K, Seat.MY / K) : ei::hud::PanelTab::None;
	PanelTip = !Seat.bDetailsSupported && IsDetailTab(Hover) ? EIText::T(TEXT("This view is not available in this co-op session."))
		: PanelTabTip(Hover);
	if (!PanelTip.IsEmpty())
	{
		PanelTip.ParseIntoArray(TipLines, TEXT("\n"), true);
		TipX = Seat.MX;
		TipBottom = Seat.MY + 24.0f * K;
		bTipBelow = true;
	}
	// The dark strip under the tabs.
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.7f), -Off * K, 0.0f, 20.0f * K, 220.0f * K);
	// The figure, greyed but in the general view, not drawn under the attributes.
	AEIPortraits* Stage = AEIPortraits::Get(GetWorld());
	if (Stage && Seat.bPresent && Seat.Figure && Off < 180.0f && Panel.view != ei::hud::PanelTab::Attributes)
	{
		if (UMaterialInstanceDynamic* M = Seat.Figure(*Stage, K, Panel.view == ei::hud::PanelTab::General ? 1.0f : 0.5f))
		{
			const ei::hud::Rect& F = ei::hud::PanelFigure;
			FCanvasTileItem Tile(FVector2D((F.x - Off) * K, F.y * K), M->GetRenderProxy(), FVector2D(F.w * K, F.h * K));
			DrawUiItem(Tile);
		}
	}
	else if (Stage)
	{
		Stage->ReleasePanelFigure();
	}
	// The tabs, arrow, bars, ruler and frame; the effects view marks more than six effects.
	ei::hud::PanelUnit Unit = Seat.Unit;
	Unit.effects = Seat.Details ? Seat.Details->EffectCount : 0;
	const std::vector<ei::hud::Tri> Tris = ei::hud::panelParts(L, Panel, Unit, Hover);
	PanelTris = int32(Tris.size());
	DrawTris(Tris);
	DrawPanelTabMark(Hover, Off, K);
	if (!Seat.bDetailsSupported)
	{
		for (const auto Tab : {ei::hud::PanelTab::Attributes, ei::hud::PanelTab::Effects})
		{
			const auto Rect = ei::hud::panelTabRect(Tab);
			DrawRect(FLinearColor(0, 0, 0, .65f), (Rect.x - Off) * K, Rect.y * K, Rect.w * K, Rect.h * K);
		}
	}
	if (!Seat.bPresent || Off >= 180.0f)
	{
		return;
	}
	// _text: font 0 with a 1 px (scaled) shadow in a figure-area rect.
	const TSharedPtr<FSlateFontMeasure> Measure =
		FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	const int32 Px = ei::camp::fontPx(0, K);
	const float Shadow = FMath::Max(1.0f, FMath::RoundToFloat(K));
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	auto Text = [&](const ei::hud::Rect& R800, const FString& S, const FLinearColor& Color, bool bCentre, bool bFit)
	{
		if (S.IsEmpty())
		{
			return;
		}
		const ei::hud::Rect R = ei::hud::panelText(Panel, R800);
		int32 Size = Px;
		auto Width = [&](int32 At) { return Measure.IsValid() ? float(Measure->Measure(S, EIUIFont::Info(At)).X) : float(S.Len() * At) * 0.5f; };
		// The name keeps one line: the size drops until it and its shadow fit.
		while (bFit && Size > 1 && Width(Size) + Shadow > R.w * K)
		{
			--Size;
		}
		const float X = bCentre ? R.x * K + (R.w * K - Width(Size)) * 0.5f : R.x * K;
		AddPanelText(S, Color, FVector2f(X, R.y * K), EIUIFont::Info(Size), Shadow);
		PanelTexts.Add(S);
	};
	DrawPanelLines(Seat.Lines, Data, Text);
	if (!Seat.Details || !Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	if (IsDetailTab(Panel.view))
	{
		DrawPanelDetails(*Seat.Details, Seat.Unit.party, Seat.bCompare, *Data, K, Text);
	}
	else if (Panel.view == ei::hud::PanelTab::General && UEIGameplaySettings::BuffIconsNow() == 1)
	{
		// _draw_buff_icons (option character_buff_icons): every running effect as an icon down the top right.
		DrawPanelBuffIcons(Seat.Details->Effects, Off, K);
	}
}

void AEIHUD::DrawUnitPanel(AEICampaignViewController* PC)
{
	uint64 Pick = 0;
	if (PanelTick(PC, Pick))
	{
		PanelEntity = Pick;
		PanelSubject = Pick ? PC->SeatMemberBody(Pick) : nullptr;
	}
	ei::unitview::Record Local;
	const auto* View = PanelSubject.IsValid() ? PC->SeatMemberView(PanelEntity, Local, EEISeatView::Panel) : nullptr;
	FEICoopPanelDetails Details;
	DrawPanelView(*PC, View, PanelSubject.Get(), PC->HUDContext(), PC->HUDPanelDetailsSupported(),
		[this, PC, &Details](bool bWanted) { return PC->SeatPanelDetails(bWanted ? PanelEntity : 0, Details); });
}
