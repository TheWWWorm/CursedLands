#include "EIArenaScreen.h"
#include "EIArenaHealth.h"
#include "EIArenaVolley.h"
#include "EIOptionsScreen.h"
#include "EIArenaSave.h"
#include "EIArenaState.h"
#include "EIArenaText.h"
#include "EIAudioSubsystem.h"
#include "EIFormats_arena_content.h"
#include "EIFormats_arena_online.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPortraits.h"
#include "EIUnit.h"
#include "EIWiki.h"
#include "Misc/App.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameViewportClient.h"
#include "Engine/UserInterfaceSettings.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Slate/SGameLayerManager.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SViewport.h"
#include "Widgets/Text/STextBlock.h"

using namespace EIArenaUi;
namespace aui = ei::arena::ui;

void SEIArenaScreen::Construct(const FArguments& Args)
{
	Mode = Args._Mode;
	SetVisibility(EVisibility::SelfHitTestInvisible);
	Refresh();
}

ei::arena::Run* SEIArenaScreen::R() const { auto M = Mode.Get(); return M ? M->Run() : nullptr; }
std::string SEIArenaScreen::Stage() const
{
	auto M = Mode.Get();
	const auto* Run = R();
	if (!Run) return std::string();
	const auto* L = League();
	if (!L || !M->OnlineSession() || M->OnlineGuest()) return Run->stage;
	return ei::arena::online::seatStage(Run->stage, L->health(0) <= 0, int(L->alivePlayers().size()));
}
ei::arena::Tournament* SEIArenaScreen::League() const { auto M = Mode.Get(); return M && M->State() && M->State()->Mode && M->Run() ? static_cast<ei::arena::Tournament*>(M->Run()) : nullptr; }
bool SEIArenaScreen::Preparing() const { auto M = Mode.Get(); return M && M->State() && !M->State()->bLanding && R() && R()->stage == "prepare"; }
double SEIArenaScreen::RoundPanelHeight() const
{
	if (const double H = RoundPanel ? RoundPanel->GetDesiredSize().Y : 0.0; H > 0) LastRoundHeight = H;
	return LastRoundHeight > 0 ? LastRoundHeight : 44.0;
}
bool SEIArenaScreen::Fighting() const { auto M = Mode.Get(); return M && M->State() && !M->State()->bLanding && R() && R()->stage == "fight"; }
// The run is over for this screen: won or lost, and for an online guest the room has ended too. An eliminated guest's
// own stage is "lost" while the others play on; ArenaOnlineView keeps the room's stage until the tournament ends, so
// the standings stay to watch the other players and the result panel waits (CL-199).
bool SEIArenaScreen::TrayUnderStandings() const
{
	// The standings column shows (League, no modal, not the reward or the end): the tray goes under it (CL-195).
	const auto* Run = R();
	return League() && Modal == ModalNone && Run && Run->stage != "reward" && !Concluded();
}

bool SEIArenaScreen::Concluded() const
{
	auto M = Mode.Get();
	auto Run = R();
	const std::string Own = Stage();
	if (!M || !M->State() || !Run || (Own != "won" && Own != "lost")) return false;
	// The room's stage: the host's league holds it, a guest's room row carries it.
	const std::string Room = M->OnlineGuest() ? std::string(TCHAR_TO_UTF8(*M->State()->OnlineGlobalStage)) : Run->stage;
	return !M->OnlineSession() || ei::arena::online::combatStage(Own, Room) == Own;
}

double SEIArenaScreen::HudScale() const
{
	FVector2D Pixels(1920, 1080);
	if (auto M = Mode.Get()) if (auto View = M->GetWorld()->GetGameViewport()) View->GetViewportSize(Pixels);
	return aui::hudScale(Pixels.X, Pixels.Y);
}
FVector2D SEIArenaScreen::HudSize() const
{
	FVector2D Pixels(1920, 1080);
	if (auto M = Mode.Get()) if (auto View = M->GetWorld()->GetGameViewport()) View->GetViewportSize(Pixels);
	return Pixels / HudScale();
}
float SEIArenaScreen::PresentationScale() const
{
	FVector2D Pixels(1920, 1080);
	auto M = Mode.Get();
	auto View = M ? M->GetWorld()->GetGameViewport() : nullptr;
	if (View) View->GetViewportSize(Pixels);
	const float Desired = float(aui::hudScale(Pixels.X, Pixels.Y));
	float Inherited = GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(FMath::RoundToInt(Pixels.X), FMath::RoundToInt(Pixels.Y)));
	if (View) if (auto Layers = View->GetGameLayerManager())
	{
		// The host is already below UE's viewport DPI scaler, independently
		// of our own child. Never multiply height scaling by viewport DPI twice.
		const auto Host = Layers->GetViewportWidgetHostPaintGeometry().GetLocalSize();
		if (Host.X > 0 && Pixels.X > 0) Inherited = float(Pixels.X / Host.X);
	}
	return Desired / FMath::Max(.01f, Inherited);
}

TOptional<FSlateRect> SEIArenaScreen::BattleAreaPixels() const
{
	auto M = Mode.Get();
	if (!M || !M->State() || M->State()->bLanding) return {};
	FVector2D Pixels = FVector2D::ZeroVector;
	if (auto View = M->GetWorld()->GetGameViewport()) View->GetViewportSize(Pixels);
	if (Pixels.X <= 0 || Pixels.Y <= 0) return {};
	if (M->State()->bOverview) return FSlateRect(0, 0, Pixels.X, Pixels.Y);
	// ArenaPveField.battle_screen_rect: stable, not the measured HUD, so the board
	// never jumps as the shop opens or a rail appears.
	const aui::Box Safe = aui::battleScreenRect(Pixels.X, Pixels.Y, aui::hudScale(Pixels.X, Pixels.Y));
	return FSlateRect(Safe.x, Safe.y, Safe.right(), Safe.bottom());
}

TSharedPtr<SWidget> SEIArenaScreen::TestButton(const FString& Key) const { auto Found = Buttons.Find(Key); return Found ? Found->Pin() : nullptr; }
void SEIArenaScreen::RevealTestButton(const FString& Key)
{
	auto W = TestButton(Key);
	if (!W) return;
	for (const auto& Scroll : {PickerScroll, StandingScroll, RailScroll, GuideScroll})
		if (Scroll) Scroll->ScrollDescendantIntoView(W, false);
}
TOptional<FVector2D> SEIArenaScreen::WidgetCentre(const FString& Key) const
{
	auto W = TestButton(Key);
	if (!W || W->GetCachedGeometry().GetLocalSize().IsNearlyZero()) return {};
	return FVector2D(W->GetCachedGeometry().LocalToAbsolute(W->GetCachedGeometry().GetLocalSize() * .5));
}
void SEIArenaScreen::SetTestPointer(const FVector2D& Absolute) { TestPointer = Absolute; }
void SEIArenaScreen::ClearTestPointer() { TestPointer.Reset(); }

bool SEIArenaScreen::CursorAbsolute(FVector2D& Out) const
{
	if (TestPointer.IsSet()) { Out = *TestPointer; return true; }
	auto M = Mode.Get();
	if (!M) return false;
	Out = FSlateApplication::Get().GetCursorPos();
	// Match the viewport coordinates used by the controller's world trace,
	// including a virtual/offscreen cursor and the desktop's DPI transform.
	if (auto View = M->GetWorld()->GetGameViewport()) if (auto Widget = View->GetGameViewportWidget())
	{
		float X = 0, Y = 0; FVector2D Pixels;
		View->GetViewportSize(Pixels);
		if (auto PC = M->GetWorld()->GetFirstPlayerController(); PC && PC->GetMousePosition(X, Y) && Pixels.X > 0 && Pixels.Y > 0)
		{
			const auto& G = Widget->GetCachedGeometry();
			Out = G.LocalToAbsolute(FVector2D(X / Pixels.X, Y / Pixels.Y) * G.GetLocalSize());
		}
	}
	return true;
}
bool SEIArenaScreen::PointerPixels(FVector2D& Out) const
{
	auto M = Mode.Get();
	auto View = M ? M->GetWorld()->GetGameViewport() : nullptr;
	FVector2D Cursor;
	if (!View || !View->GetGameViewportWidget() || !CursorAbsolute(Cursor)) return false;
	const auto& G = View->GetGameViewportWidget()->GetCachedGeometry();
	FVector2D Pixels;
	View->GetViewportSize(Pixels);
	if (G.GetLocalSize().IsNearlyZero()) return false;
	Out = FVector2D(G.AbsoluteToLocal(Cursor)) / G.GetLocalSize() * Pixels;
	return true;
}
FVector2D SEIArenaScreen::ToHud(const FVector2D& Absolute) const
{
	if (!Root) return Absolute;
	return Root->GetCachedGeometry().AbsoluteToLocal(Absolute);
}

bool SEIArenaScreen::AllowsCameraInput() const
{
	auto M = Mode.Get();
	auto S = M ? M->State() : nullptr;
	if (!S || S->bLanding || S->bMenu || Modal != ModalNone || EIWiki::Up(M->GetWorld())) return false;
	if (FSlateApplication::IsInitialized()) if (auto Focus = FSlateApplication::Get().GetKeyboardFocusedWidget())
		if (Focus->GetTypeAsString().Contains(TEXT("EditableText"))) return false;
	return true;
}
bool SEIArenaScreen::AllowsWorldInput() const
{
	return WorldInputBlocker().IsEmpty();
}

FString SEIArenaScreen::WorldInputBlocker() const
{
	auto M = Mode.Get();
	if (!AllowsCameraInput()) return TEXT("camera");
	if (!M || M->State()->bPaused) return TEXT("paused");
	FVector2D Cursor;
	if (!CursorAbsolute(Cursor)) return TEXT("cursor");
	for (const auto& Pair : Buttons)
		if (auto W = Pair.Value.Pin()) if (W->GetVisibility().IsVisible() && W->GetCachedGeometry().IsUnderLocation(Cursor)) return Pair.Key;
	if (RailWidget && RailWidget->GetVisibility().IsVisible() && RailWidget->GetCachedGeometry().IsUnderLocation(Cursor)) return TEXT("rail");
	return FString();
}

FString SEIArenaScreen::WikiPage() const
{
	const auto Page = [](const FString& Prototype) { return Prototype.IsEmpty() ? FString() : TEXT("creature/") + Prototype.ToLower(); };
	if (const AEIUnit* Unit = HoverUnit()) return Page(Unit->Prototype);
	FVector2D Cursor;
	if (!CursorAbsolute(Cursor)) return FString();
	// A board fighter's row ("world:<id>") or a card's ("preview:<prototype>:...").
	const auto Creature = [this](const FString& Key) -> FString
	{
		if (Key.StartsWith(TEXT("world:")))
		{
			const auto* M = Mode.Get();
			const FEIArenaState* S = M ? M->State() : nullptr;
			const uint32 Id = uint32(FCString::Atoi(*Key.Mid(6)));
			if (!S) return FString();
			const auto It = S->Boards.find(S->Watched);
			if (It != S->Boards.end() && It->second)
				for (const auto& A : It->second->Actors)
					if (const AEIUnit* U = A->Unit.Get(); U && U->GetUniqueID() == Id) return U->Prototype;
			return FString();
		}
		return FString(UTF8_TO_TCHAR(aui::previewCreature(TCHAR_TO_UTF8(*Key)).c_str()));
	};
	for (const FHoverRow& Row : HoverRows)
		if (const auto W = Row.Widget.Pin(); W && W->GetVisibility().IsVisible() && W->GetCachedGeometry().IsUnderLocation(Cursor))
			if (const FString Found = Creature(Row.Key); !Found.IsEmpty()) return Page(Found);
	if (RailKind == TEXT("creature") && RailHost.IsValid() && RailHost->GetVisibility().IsVisible()
		&& RailHost->GetCachedGeometry().IsUnderLocation(Cursor)) return Page(Creature(RailKey));
	return FString();
}

bool SEIArenaScreen::IsHovering(const FVector2D& Cursor) const
{
	for (const auto& Pair : Buttons)
		if (auto W = Pair.Value.Pin()) if (W->GetVisibility().IsVisible() && W->GetCachedGeometry().IsUnderLocation(Cursor)) return true;
	return false;
}
bool SEIArenaScreen::IsKeyHovered(const TCHAR* Key) const
{
	FVector2D Cursor;
	auto W = TestButton(Key);
	return W && CursorAbsolute(Cursor) && W->GetCachedGeometry().IsUnderLocation(Cursor);
}

void SEIArenaScreen::RegisterHover(TSharedRef<SWidget> Widget, const FString& Key, const FString& Help, const FString& Title, const FString& Item)
{
	FHoverRow Row;
	Row.Widget = Widget; Row.Key = Key; Row.Help = Help; Row.Title = Title; Row.Item = Item;
	Row.bInModal = Modal != ModalNone;
	HoverRows.Add(MoveTemp(Row));
}

TSharedRef<SWidget> SEIArenaScreen::Button(const FString& Key, TSharedRef<SWidget> Content, TFunction<void()> Action, bool Enabled, const FString& Help, EButton Kind, const FString& HoverKey, bool bFramed, const FString& Label, const TCHAR* Cue)
{
	TSharedRef<SWidget> Shown = Content;
	TSharedRef<SButton> Widget = SNew(SButton).ButtonStyle(&ButtonStyle(Kind)).IsEnabled(Enabled).ContentPadding(FMargin(0)).IsFocusable(false)
		.HAlign(HAlign_Fill).VAlign(VAlign_Fill)
		.OnClicked_Lambda([Action = MoveTemp(Action), Mode = Mode, Cue]
		{
			if (Cue && Mode.IsValid()) UEIAudioSubsystem::Ui(Mode.Get(), Cue);
			Action();
			return FReply::Handled();
		})[Shown];
	Buttons.Add(Key, Widget);
	Labels.Add(Key, Label);
	Helps.Add(Key, Help);
	if (!Help.IsEmpty() || !HoverKey.IsEmpty())
	{
		FHoverRow Row;
		Row.Widget = Widget; Row.Key = HoverKey; Row.Help = Help; Row.bInModal = Modal != ModalNone;
		HoverRows.Add(MoveTemp(Row));
	}
	if (bFramed)
	{
		UTexture2D* Strip = FrameTexture(Mode.Get());
		return SNew(SOverlay)
			+ SOverlay::Slot()[Widget]
			+ SOverlay::Slot()[SNew(SEIArenaPanel).Surface(FLinearColor::Transparent).Strip(Strip).Visibility(EVisibility::HitTestInvisible).Pad(FMargin(0))[SNew(SSpacer)]];
	}
	return Widget;
}

TSharedRef<SWidget> SEIArenaScreen::TextButton(const FString& Key, const FString& Text, TFunction<void()> Action, bool Enabled, const FString& Help, EButton Kind, int32 Px, bool bSerif, float MinW, float MinH)
{
	auto Caption = SNew(STextBlock).Text(FText::FromString(Text)).Font(bSerif ? Serif(Px) : Sans(Px)).ColorAndOpacity(Enabled ? Paper() : Hex(0x858b80)).Justification(ETextJustify::Center);
	ButtonTexts.Add(Key, Caption);
	const bool Framed = Kind == EButton::Primary;
	return SNew(SBox).MinDesiredWidth(MinW > 0 ? FOptionalSize(MinW) : FOptionalSize()).MinDesiredHeight(MinH)
		[Button(Key, SNew(SBox).Padding(FMargin(10, 4)).HAlign(HAlign_Center).VAlign(VAlign_Center)[Caption], MoveTemp(Action), Enabled, Help, Kind, FString(), Framed, Text)];
}

TSharedRef<SWidget> SEIArenaScreen::IconButton(const FString& Key, const FString& Icon, TFunction<void()> Action, const FString& Help, float Size, float IconSize, const FLinearColor& Ink, bool Enabled, EButton Kind)
{
	return SNew(SBox).WidthOverride(Size).HeightOverride(Size)
		[Button(Key, SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(SEIArenaIcon).Icon(Icon).Size(IconSize).Ink(Enabled ? Ink : Ink.CopyWithNewOpacity(.55f))], MoveTemp(Action), Enabled, Help, Kind, FString(), false, Help)];
}

TSharedRef<SWidget> SEIArenaScreen::Figure(const FString& Key, const FString& Prototype, int32 Family, int32 Rank, float W, float H,
	float Turn, float Opacity, bool bBust, const FLinearColor& Glow)
{
	FiguresShown.Add(Key);
	return SNew(SEIArenaFigure).Mode(Mode.Get()).Key(Key).Prototype(Prototype).Family(Family).Rank(Rank).Width(W).Height(H)
		.Turn(Turn).Opacity(Opacity).Bust(bBust).Glow(Glow);
}

// ---- State ----

FString SEIArenaScreen::PlayerTitle(int32 Player) const
{
	auto M = Mode.Get();
	if (!M) return FString();
	const FString Online = M->OnlineName(Player);
	if (!Online.IsEmpty()) return Online;
	if (Player == 0) return M->LocalPlayerName();  // AUD-d9225d1: the configured name (before: "Player")
	auto L = League();
	return L ? EIArenaText::Commander(L->company(Player).commander) : FString();
}
FString SEIArenaScreen::RoundTitle() const
{
	auto Run = R();
	if (!Run) return FString();
	return League() ? EIArenaText::Format(TEXT("Round %d"), Run->wave) : EIArenaText::Format(TEXT("Wave %d/%d"), Run->wave, Run->waveLimit);
}
FString SEIArenaScreen::EncounterTitle(int32 Player) const
{
	auto L = League();
	if (!L) return FString();
	const int32 Opponent = L->opponentFor(Player);
	if (Opponent < 0) return EIArenaText::T(TEXT("Creep round"));
	bool Copy = false;
	for (const auto& Pair : L->pairings) if (Pair.a == Player && Pair.ghost) Copy = true;
	return EIArenaText::T(Copy ? TEXT("Opponent: %s (copy)") : TEXT("Opponent: %s")).Replace(TEXT("%s"), *PlayerTitle(Opponent));
}
FString SEIArenaScreen::ClockText() const
{
	auto M = Mode.Get();
	auto Run = R();
	if (!M || !Run) return FString();
	auto& S = *M->State();
	// The seat's own stage on either seat (ONE-3b9fe37): an eliminated host reads "Eliminated" as a guest does.
	const std::string Own = Stage();
	if (Own == "prepare") return EIArenaText::Format(TEXT("Battle in %ds"), FMath::CeilToInt(Run->preparationLeft));
	if (Own == "result")
	{
		const TCHAR* Key = League() ? TEXT("Next round in %ds") : Run->wave % 5 == 0 ? TEXT("Camp in %ds") : TEXT("Next wave in %ds");
		return EIArenaText::Format(Key, FMath::CeilToInt(S.ResultLeft));
	}
	if (Own == "won" || Own == "lost")
		return EIArenaText::T(League() ? (Own == "won" ? TEXT("First place") : TEXT("Eliminated")) : (Own == "won" ? TEXT("Expedition complete") : TEXT("The expedition ends")));
	const auto It = S.Boards.find(S.Watched);
	const int32 Time = It != S.Boards.end() && It->second ? int32(It->second->Time) : 0;
	const int32 Limit = int32(ei::arena::BattleSeconds);
	return FString::Printf(TEXT("%d:%02d / %d:%02d"), Time / 60, Time % 60, Limit / 60, Limit % 60);
}
bool SEIArenaScreen::ClockUrgent() const
{
	auto M = Mode.Get();
	auto Run = R();
	if (!M || !Run) return false;
	if (Run->stage == "prepare") return Run->preparationLeft <= 10;
	auto& S = *M->State();
	const auto It = S.Boards.find(S.Watched);
	return It != S.Boards.end() && It->second && It->second->IsPresentingCombat() && ei::arena::BattleSeconds - It->second->Time <= 10;
}
FString SEIArenaScreen::PhaseText() const
{
	auto M = Mode.Get();
	auto Run = R();
	if (!M || !Run) return FString();
	auto& S = *M->State();
	if (Run->stage == "prepare") return EIArenaText::T(TEXT("Preparing"));
	const auto It = S.Boards.find(S.Watched);
	const FEIArenaBoard* B = It != S.Boards.end() ? It->second.get() : nullptr;
	if (S.bPaused) return EIArenaText::T(TEXT("Paused"));
	if (B && B->IsPresentingCombat()) return EIArenaText::T(TEXT("Battle"));
	// The watched board's own outcome, whatever the round has settled to since.
	int32 Winner = int32((League() ? League()->company(S.Watched).lastResult : Run->lastResult).get("winner").number(-1));
	if (auto L = League()) { const auto Board = L->boardResults.find(S.Watched); if (Board != L->boardResults.end()) Winner = Board->second.winner; }
	// Q-49: a board that could not be set up did not count.
	if (auto L = League()) { const auto Board = L->boardResults.find(S.Watched); if (Board != L->boardResults.end() && Board->second.voided) return EIArenaText::T(TEXT("Round void")); }
	else if (Run->lastResult.get("void").boolean()) return EIArenaText::T(TEXT("Round void"));
	return EIArenaText::T(Winner == -1 ? TEXT("Draw") : Winner == 0 ? TEXT("Victory") : TEXT("Defeat"));
}
const std::vector<ei::arena::Entry>& SEIArenaScreen::FieldArmy() const
{
	// _field_army: the fighting round's frozen army, or the watched company now.
	auto M = Mode.Get();
	auto Run = R();
	static const std::vector<ei::arena::Entry> Empty;
	if (!M || !Run) return Empty;
	auto& S = *M->State();
	if (Run->stage != "prepare")
	{
		const auto It = S.Boards.find(S.Watched);
		if (It != S.Boards.end() && It->second && !It->second->RoundArmy.empty()) return It->second->RoundArmy;
	}
	return League() ? League()->company(S.Watched).army : Run->army;
}
int32 SEIArenaScreen::StandingResult(int32 Player) const
{
	auto L = League();
	return L ? L->standingResult(Player, L->preparingBattle) : -2;  // the tournament's round (AUD-759a24b)
}
FLinearColor SEIArenaScreen::StandingColor(int32 Player) const
{
	const int32 Result = StandingResult(Player);
	if (Result == 0) return Hex(0x24612f);
	if (Result > 0) return Hex(0x9e2832);
	auto M = Mode.Get();
	return M && M->State()->Watched == Player ? SnowAccent() : Gold();
}

FString SEIArenaScreen::StateKey() const
{
	auto M = Mode.Get();
	auto S = M ? M->State() : nullptr;
	auto Run = R();
	if (!S) return FString();
	TStringBuilder<1024> K;
	K << S->bLanding << S->bOverview << S->bMenu << S->bPaused << S->Mode << S->Watched << S->Selected << S->SelectedPlayer << S->PickedItem << S->Challenge;
	// The evolution notice is not in the key: it opens and closes in its own host (CL-582).
	K << *S->Message << '|' << *S->Commander << '|' << Modal << bShopOpen << bStandingsExpanded << *Picker << bSeedOpen << EquipmentChoice.IsSet();
	if (!Run) return FString(K.ToString());
	K << Run->stage.c_str() << Run->wave << Run->gold << Run->lives << Run->preparingBattle << M->CanUndo() << Run->training << int32(Run->rewards.size()) << int32(Run->pendingItems.size());
	for (const auto& O : Run->shop) K << O.family << O.rank << O.locked;
	for (const auto& E : Run->army) { K << E.uid << E.rank << E.deployed << E.benchSlot.value_or(-1) << E.item.c_str(); }
	for (const auto& I : Run->items) K << I.uid << I.unitUid;
	if (auto L = League())
	{
		for (int32 P = 0; P < ei::arena::PlayerCount; ++P) K << L->health(P) << ',';
		for (int32 P : L->placements) K << P;
		K << int32(L->boardResults.size());
		if (S->Watched) for (const auto& E : L->company(S->Watched).army) K << E.uid << E.deployed;
	}
	K << M->OnlineOwnReady();
	return FString(K.ToString());
}

// ---- Refresh ----

void SEIArenaScreen::Refresh()
{
	auto M = Mode.Get();
	if (!M || !M->State()) return;
	auto& S = *M->State();
	auto Run = M->Run();
	if (!S.bMenu && Modal != ModalNone && Modal != ModalEquipment) Modal = ModalNone;
	if (S.bMenu && Modal == ModalNone) Modal = ModalMenu;
	if (Run && SeenStage != FString(Run->stage.c_str()))
	{
		if (Run->stage == "prepare") bShopOpen = true;
		else if (Run->stage == "fight") bShopOpen = false;
		SeenStage = Run->stage.c_str();
	}
	BuiltStateKey = StateKey();
	Buttons.Reset(); ButtonTexts.Reset(); Labels.Reset(); Helps.Reset(); InputPanels.Reset(); HoverRows.Reset(); FiguresShown.Reset();
	RoundPanel.Reset(); ActionsPanel.Reset(); ShopPanel.Reset(); BenchBar.Reset(); LandingPanel.Reset(); SidebarWidget.Reset(); OutcomeWidget.Reset(); StandingsWidget.Reset(); TrayWidget.Reset(); MeasuredShop.Reset();
	PickerScroll.Reset(); StandingScroll.Reset(); GuideScroll.Reset();
	// A modal or a bench with no deployed fighters can omit the sidebar on this rebuild.
	DamageHost.Reset();
	Root = SNew(SOverlay);
	Root->AddSlot()[SAssignNew(Health, SEIArenaHealth).Mode(M)];
	UTexture2D* Strip = FrameTexture(M);
	const auto ScaleOf = [this] { return PresentationScale(); };

	if (S.bOverview)
	{
		Root->AddSlot()[BuildOverview()];
	}
	else
	{
		Root->AddSlot()[SNew(SEIArenaVignette)];
		if (S.bLanding)
		{
			// The landing page sits between a clear band at the top and bottom.
			Root->AddSlot().Padding(FMargin(0, 78, 0, 24))[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.0019f, .0030f, .0052f, .52f)).Visibility(EVisibility::HitTestInvisible)];
			// Fit the centred landing panel within the band, including its bottom edge on short displays.
			Root->AddSlot().Padding(FMargin(24, 90, 24, 36))
				[SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)[BuildLanding()]];
		}
		else if (Run)
		{
			// Bust first: it extends beneath reserves without covering their art or input.
			auto Company = League() ? &League()->company(S.Watched) : Run;
			Root->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Bottom)[Figure(TEXT("commander"), UTF8_TO_TCHAR(ei::arena::ContentView::commanderPrototype(Company->commander).c_str()), -1, 0, aui::PortraitWidth, aui::PortraitHeight, -.5236f, 1, true)];
			Root->AddSlot().HAlign(HAlign_Fill).VAlign(VAlign_Bottom).Padding(FMargin(aui::BenchLeft, 0, aui::BenchRight, aui::BenchBottom))[BuildBench()];
			// _process: the sidebar and standings give way to any modal.
			if (Modal == ModalNone) Root->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(aui::SidebarLeft, aui::SidebarTop, 0, 0))[BuildSidebar()];
			// After the sidebar: a hovered offer's name now reaches over the raised sidebar (CL-197).
			if (bShopOpen) Root->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(aui::ShopLeft, aui::ShopTop, 0, 0))[BuildShop()];
			Root->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(0, 0, 116, 0)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0, aui::ActionsTop, 16, 0)[BuildActions()]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0, aui::MenuTop, 0, 0)[BuildRoundBadge()]
			];
			if (League() && Modal == ModalNone && Run->stage != "reward" && !Concluded())
			{
				// CL-195 (owner 2026-11-21): the item tray under the standings, collapsed or expanded.
				auto Column = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)[BuildStandings()];
				if (TrayUnderStandings() && Run->stage != "fight")
					Column->AddSlot().AutoHeight().HAlign(HAlign_Right).Padding(0, 12, 0, 0)[SAssignNew(TrayWidget, SBox).WidthOverride(aui::SidebarWidth).Padding(FMargin(12, 0))[BuildItemTray()]];
				Root->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(TAttribute<FMargin>::CreateLambda([this] { return FMargin(0, aui::roundPanelBottom(RoundPanelHeight()) + 12, 16, 0); }))[Column];
			}
			// _shop_toggle under Menu.
			Root->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0, aui::ToggleTop, aui::MenuRight, 0))
				[SNew(SBox).WidthOverride(aui::MenuWidth).HeightOverride(aui::ToggleHeight)[Button(TEXT("shop"), SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(TEXT("Shop")))).Font(Sans(16)).ColorAndOpacity(Paper())],
					[this] { bShopOpen = !bShopOpen; Hover.clear(); Refresh(); }, true, EIArenaText::T(bShopOpen ? TEXT("Close shop") : TEXT("Open shop")), bShopOpen ? EButton::Toggle : EButton::Normal)]];
			// The inspector rail, filled when hover asks.
			Root->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(TAttribute<FMargin>::CreateLambda([this]
				{
					const auto Size = HudSize();
					const double Badge = aui::roundPanelBottom(RoundPanelHeight());
					const auto Box = aui::railBox(Size.X, Size.Y, RailKind != TEXT("hover"), RailKind == TEXT("creature"), Badge, Size.Y - 164, Size.Y - aui::PortraitHeight, 0);
					return FMargin(0, Box.y, Size.X - Box.right(), 0);
				}))
				[SAssignNew(RailHost, SBox).Visibility(EVisibility::Collapsed).WidthOverride_Lambda([this] { return FOptionalSize(RailKind == TEXT("hover") ? 320.f : 400.f); })
					.MaxDesiredHeight_Lambda([this]
					{
						const auto Size = HudSize();
						const double Badge = aui::roundPanelBottom(RoundPanelHeight());
						return FOptionalSize(float(aui::railBox(Size.X, Size.Y, RailKind != TEXT("hover"), RailKind == TEXT("creature"), Badge, Size.Y - 164, Size.Y - aui::PortraitHeight, 100000).h));
					})];
			// _sell_target at the bench's right end.
			const auto* Selected = Run->unit(S.Selected);
			if (Selected && S.SelectedPlayer == 0 && Run->canShop() && (Run->stage == "prepare" || !Selected->deployed))
			{
				auto Row = SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[SNew(SEIArenaIcon).Icon(TEXT("sell")).Size(20).Ink(Paper())]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(EIArenaText::Format(TEXT("Sell · +%d gold"), M->SaleValue(*Selected)))).Font(Sans(16)).ColorAndOpacity(Paper())];
				Root->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Bottom).Padding(FMargin(0, 0, 220, 230))
					[SNew(SBox).WidthOverride(194).HeightOverride(44)[Button(TEXT("sell"), SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)[Row], [this, M] { M->Action(TEXT("sell")); UEIAudioSubsystem::Ui(M, TEXT("buttons\\camp\\put_off.wav")); Hover.clear(); }, true, M->CreatureTitle(UTF8_TO_TCHAR(Selected->prototype.c_str()), Selected->family, Selected->rank), EButton::Primary, FString(), true, TEXT("sell"), nullptr)]];
			}
			// The hint and error line.
			const auto MessageText = [this, M]() -> FString
			{
				auto& State = *M->State();
				auto Now = M->Run();
				if (!State.Message.IsEmpty()) return State.Message;
				if (!Now) return FString();
				if (State.PickedItem > 0) for (const auto& Item : Now->items) if (Item.uid == State.PickedItem)
					if (const auto* Rule = ei::arena::itemRule(Item.kind)) return EIArenaText::T(TEXT("Choose a creature to carry %s")).Replace(TEXT("%s"), *EIArenaText::T(Rule->name));
				if (Now->stage == "prepare" && Now->army.empty()) return EIArenaText::T(TEXT("Recruit your first creature."));
				if (Now->lives <= 0 && M->OnlineSession()) return EIArenaText::T(TEXT("You have been eliminated. You can keep watching."));
				return FString();
			};
			Root->AddSlot().HAlign(HAlign_Fill).VAlign(VAlign_Bottom).Padding(FMargin(24, 0, 220, 6))
				[SNew(STextBlock).Font(Sans(13)).ShadowOffset(FVector2D(0, 2)).ShadowColorAndOpacity(FLinearColor::Black).Visibility(EVisibility::HitTestInvisible)
					.ColorAndOpacity_Lambda([M]() -> FSlateColor { return M->State()->Message.IsEmpty() ? Muted() : Hex(0xefbf87); })
					.Text_Lambda([MessageText] { return FText::FromString(MessageText()); })];
			// ArenaRoundBanner and the elimination notice.
			Root->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(TAttribute<FMargin>::CreateLambda([this] { return FMargin(0, aui::bannerTop(bShopOpen), 0, 0); }))
				[SNew(SBox).WidthOverride(TAttribute<FOptionalSize>::CreateLambda([this] { return FOptionalSize(float(aui::bannerWidth(HudSize().X))); })).Visibility_Lambda([this] { return Banner.visible ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					[SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[SNew(STextBlock).Font(Bold(34, 3, OutlineInk())).ShadowOffset(FVector2D(0, 2)).ShadowColorAndOpacity_Lambda([this] { return FLinearColor(0, 0, 0, .7f * float(Banner.opacity)); })
							.ColorAndOpacity_Lambda([this]() -> FSlateColor { return BannerColor.CopyWithNewOpacity(float(Banner.opacity)); }).Text_Lambda([this] { return FText::FromString(BannerTitle); })]
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 2)[SNew(STextBlock).Font(Sans(15, 1, OutlineInk())).Justification(ETextJustify::Center).AutoWrapText(true)
							.ColorAndOpacity_Lambda([this]() -> FSlateColor { return Paper().CopyWithNewOpacity(float(Banner.opacity)); }).Text_Lambda([this] { return FText::FromString(BannerDetail); }).Visibility_Lambda([this] { return BannerDetail.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })]]];
			Root->AddSlot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(TAttribute<FMargin>::CreateLambda([this] { return FMargin(0, aui::bannerTop(bShopOpen) + 82, 0, 0); }))
				[SNew(SBox).WidthOverride(460).Visibility_Lambda([this] { return EliminationLeft > 0 && Modal == ModalNone ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					[SNew(STextBlock).Font(Sans(18)).AutoWrapText(true).Justification(ETextJustify::Center).ColorAndOpacity_Lambda([this]() -> FSlateColor { return Paper().CopyWithNewOpacity(FMath::Clamp(EliminationLeft / .3f, 0.f, 1.f)); }).Text_Lambda([this] { return FText::FromString(EliminationText); })]];
			Root->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(aui::SidebarLeft + aui::SidebarWidth + 12, aui::SidebarTop, 0, 0))
				[SAssignNew(NoticeHost, SBox).Visibility_Lambda([this] { return bNotice ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					[bNotice ? BuildEvolution() : SNullWidget::NullWidget]];
			// arena_pve_screen.gd: the outcome dock waits for the shown battle to settle (PAR-529d868).
			if ((Run->stage == "reward" || Concluded()) && (!Mode.IsValid() || !Mode->State() || Mode->State()->SettleLeft <= 0))
			{
				if (Run->stage == "reward") Root->AddSlot()[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(.0015f, .0019f, .0015f, .32f))];
				Root->AddSlot()[BuildOutcome()];
			}
		}
		// Menu is above everything but the modal layer, on the landing page too.
		Root->AddSlot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0, aui::MenuTop, aui::MenuRight, 0))
			[SNew(SBox).WidthOverride(aui::MenuWidth).HeightOverride(aui::MenuHeight)[Button(TEXT("menu"), SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(EIArenaText::T(TEXT("Menu")))).Font(Serif(20)).ColorAndOpacity(Paper())],
				[M] { M->Action(TEXT("menu")); }, true, FString(), EButton::Normal, FString(), false, EIArenaText::T(TEXT("Menu")))]];
	}
	if (!Volley) SAssignNew(Volley, SEIArenaVolley).Mode(M);
	Root->AddSlot()[Volley.ToSharedRef()];
	if (Modal != ModalNone && Modal != ModalOptions) Root->AddSlot()[BuildModal()];
	if (!Picker.IsEmpty()) Root->AddSlot()[BuildPicker()];
	Root->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(TAttribute<FMargin>::CreateLambda([this] { return FMargin(TipAt.X, TipAt.Y, 0, 0); }))[BuildTooltip()];
	// The drag preview, offset so the pointer and the drop target stay visible.
	Root->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(TAttribute<FMargin>::CreateLambda([this] { return FMargin(DragAt.X + 12, DragAt.Y + 12, 0, 0); }))
		[SNew(SBox).Visibility_Lambda([this] { return bDragging ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
			[SNew(SOverlay)
				+ SOverlay::Slot()[SNew(SBox).WidthOverride(44).HeightOverride(44).Visibility_Lambda([this] { return DragItem.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })[SNew(SEIArenaImage).BrushLambda([this]() -> const FSlateBrush* { return DragItem.IsEmpty() ? nullptr : ItemBrush(DragItem, FMath::RoundToInt(44 * HudScale())); })]]
				+ SOverlay::Slot()[SNew(STextBlock).Font(Sans(18, 1, OutlineInk())).ColorAndOpacity(Paper()).Text_Lambda([this] { return FText::FromString(DragText); })]]];
	ChildSlot[SNew(SDPIScaler).DPIScale_Lambda(ScaleOf)[Root.ToSharedRef()]];
	if (auto Stage = AEIPortraits::Find(M->GetWorld())) Stage->RetainSlotFigures(FiguresShown);
	(void)Strip;
	if (!Hover.shown.empty() || !RailKey.IsEmpty())
	{
		const FString Again = RailKey;
		RailKey.Reset();
		if (!Again.IsEmpty() && !S.bOverview && !S.bLanding) BuildRail(Again);
	}
	// SWidget::Paint ticks this widget and then paints it, and its Tick rebuilds (a dropped reserve or item, the
	// camp's item choice, a changed state key): a new tree there has had no prepass and would be drawn at zero size
	// for a frame, the whole HUD blinking with every figure's picture cleared (CL-582, CL-549). Every rebuild is laid
	// out now; one started outside paint is laid out again by Slate's own pass.
	ChildSlot.GetWidget()->SlatePrepass(GetPrepassLayoutScaleMultiplier());
}

void SEIArenaScreen::ClearSelectionUi() { Hover.clear(); RailKey.Reset(); RailKind.Reset(); if (RailHost) RailHost->SetVisibility(EVisibility::Collapsed); }

void SEIArenaScreen::OpenModal(int32 Kind)
{
	auto M = Mode.Get();
	if (!M) return;
	Modal = Kind;
	Picker.Reset();
	ClearSelectionUi();
	if (!M->State()->bMenu && Kind != ModalEquipment) M->Action(TEXT("menu")); else Refresh();
}
void SEIArenaScreen::CloseModal()
{
	auto M = Mode.Get();
	if (!M) return;
	Modal = ModalNone;
	if (M->State()->bMenu) M->Action(TEXT("menu")); else Refresh();
}
void SEIArenaScreen::OpenGuide() { Modal = ModalGuide; Refresh(); }

bool SEIArenaScreen::CanChooseEquipment() const
{
	auto* Run = R();
	return Preparing() && !Run->preparingBattle && Run->canShop() && !Run->pendingItems.empty() && !EquipmentChoice;
}

void SEIArenaScreen::ChooseEquipment(int32 Offer)
{
	auto* M = Mode.Get();
	auto* Run = R();
	if (!M || !CanChooseEquipment() || Offer < 0 || Offer >= int32(Run->pendingItems.size())) return;

	FEquipmentChoice Choice;
	Choice.Kind = Run->pendingItems[Offer];
	Choice.Seed = Run->runSeed;
	Choice.Wave = Run->wave;
	Choice.RewardRound = Run->itemRewardRound;
	Choice.ExpiresAt = FPlatformTime::Seconds() + 5.0;
	for (const auto& Item : Run->items) Choice.OwnedBefore.Add(Item.uid);
	EquipmentChoice = MoveTemp(Choice);
	Modal = ModalNone;
	if (M->State()->Watched != 0 || M->State()->bOverview) M->Watch(0);
	M->Action(TEXT("chooseitem"), Offer);
	UpdateEquipmentChoice();
}

void SEIArenaScreen::UpdateEquipmentChoice()
{
	if (!EquipmentChoice) return;
	auto* M = Mode.Get();
	const auto* Run = R();
	const auto& Choice = *EquipmentChoice;
	if (!M || !Preparing() || Run->wave != Choice.Wave || Run->runSeed != Choice.Seed
		|| Run->itemRewardRound != Choice.RewardRound)
	{
		EquipmentChoice.Reset();
		return;
	}
	for (const auto& Item : Run->items)
	{
		if (Item.kind != Choice.Kind || Choice.OwnedBefore.Contains(Item.uid)) continue;
		const int32 Uid = Item.uid;
		EquipmentChoice.Reset();
		if (M->State()->Watched == 0 && !M->State()->bOverview) M->Action(TEXT("item"), Uid);
		return;
	}
	// An online guest receives the new item in a later host state.
	if (!M->OnlineGuest() || Run->pendingItems.empty() || FPlatformTime::Seconds() >= Choice.ExpiresAt)
		EquipmentChoice.Reset();
}

void SEIArenaScreen::CancelPressed()
{
	auto M = Mode.Get();
	auto S = M ? M->State() : nullptr;
	if (!S) return;
	if (!Picker.IsEmpty()) { Picker.Reset(); Refresh(); return; }
	// The Options screen takes its own keys (Escape goes back a page or closes it, then closes the modal).
	if (Modal == ModalOptions && M->OptionsPanel.IsValid() && M->OptionsPanel->IsUp()) return;
	if (Modal != ModalNone) { CloseModal(); return; }
	if (S->PickedItem || S->Selected || !Hover.key.empty() || !RailKey.IsEmpty())
	{
		Hover.clear(true); RailKey.Reset(); RailKind.Reset(); if (RailHost) RailHost->SetVisibility(EVisibility::Collapsed);
		S->PickedItem = 0; S->Selected = 0; S->SelectedPlayer = S->Watched; M->RefreshScreen();
		return;
	}
	if (S->bOverview || S->Watched != 0) { M->Watch(0); return; }
	M->Action(TEXT("menu"));
}

// ---- Per-frame ----

void SEIArenaScreen::UpdateBanner(float Dt, bool Covered)
{
	auto Run = R();
	if (!Run) return;
	const auto& Last = Run->lastResult;
	const bool Resolved = (Run->stage == "fight" && int32(Last.get("wave").number(-1)) == Run->wave) || Run->stage == "result" || Run->stage == "won" || Run->stage == "lost";
	const int32 Winner = int32(Last.get("winner").number(-1)), Loss = int32(Last.get("health_lost").number(0));
	Banner.update(Run->wave, Run->stage, Resolved, Winner, Loss, Dt, Covered);
	const auto& Event = Banner.current;
	BannerColor = Hex(0xffe3a1);
	BannerDetail.Reset();
	if (Event.kind == "result")
	{
		BannerTitle = EIArenaText::T(Event.result == 0 ? TEXT("Victory") : Event.result < 0 ? TEXT("Draw") : TEXT("Defeat"));
		if (Event.result != 0) BannerColor = Hex(0xff9a8d);
		if (Event.healthLost > 0) BannerDetail = EIArenaText::Format(TEXT("%d health lost"), Event.healthLost);
		return;
	}
	BannerTitle = RoundTitle();
	if (Event.kind == "fight") BannerDetail = EIArenaText::T(TEXT("Battle begins"));
	else if (Event.kind == "prepare" && Last.has("income"))
	{
		const auto& Income = Last.get("income");
		TArray<FString> Parts;
		for (const auto& Pair : {std::pair<const char*, const TCHAR*>{"base", TEXT("+%d base gold")}, {"interest", TEXT("+%d interest")}, {"victory", TEXT("+%d victory")}, {"streak", TEXT("+%d streak")}})
			if (int32(Income.get(Pair.first).number(0)) > 0) Parts.Add(EIArenaText::Format(Pair.second, int32(Income.get(Pair.first).number(0))));
		if (!Parts.IsEmpty()) BannerDetail = FString::Join(Parts, TEXT("   ")) + TEXT("\n") + EIArenaText::Format(TEXT("%d total gold"), int32(Income.get("total").number(0)));
	}
}

void SEIArenaScreen::CaptureHealthChanges()
{
	auto L = League();
	if (!L) return;
	if (HealthSession != L->runSeed) { HealthSession = L->runSeed; HealthSeen.Reset(); EliminatedSeen.Reset(); NameFlash.Reset(); EliminationQueue.Reset(); EliminationLeft = 0; }
	const bool Initial = HealthSeen.IsEmpty();
	for (int32 P = 0; P < ei::arena::PlayerCount; ++P)
	{
		const int32 Now = L->health(P);
		const int32 Before = HealthSeen.FindRef(P, Now);
		HealthSeen.Add(P, Now);
		if (Now > 0) EliminatedSeen.Remove(P);
		if (Now <= 0 && !EliminatedSeen.Contains(P))
		{
			EliminatedSeen.Add(P);
			if (!Initial)
			{
				const int32 Place = P < int32(L->placements.size()) ? L->placements[P] : 0;
				EliminationQueue.Add(Place > 0 ? EIArenaText::T(TEXT("%s has been eliminated (place #%d).")).Replace(TEXT("%s"), *PlayerTitle(P)).Replace(TEXT("%d"), *FString::FromInt(Place)) : EIArenaText::T(TEXT("%s has been eliminated.")).Replace(TEXT("%s"), *PlayerTitle(P)));
			}
		}
		if (Now < Before)
		{
			NameFlash.Add(P, 2.f);
			// _capture_health_changes: the bolts leave the fighters of the side that dealt the loss,
			// when that side is on the board being watched; the standings rebuild first.
			const int32 Viewed = Mode.IsValid() ? Mode->State()->Watched : 0;
			const int32 Team = P == Viewed ? 1 : P == L->opponentFor(Viewed) ? 0 : -1;
			Losses.Add({P, Before - Now, 2, VolleyStarts(Team)});
		}
	}
}

TArray<FVector2D> SEIArenaScreen::VolleyStarts(int32 Team) const
{
	TArray<FVector2D> Starts;
	auto M = Mode.Get();
	auto S = M ? M->State() : nullptr;
	auto PC = M ? M->GetWorld()->GetFirstPlayerController() : nullptr;
	if (!S || !PC || Team < 0 || S->bOverview) return Starts;
	const auto Found = S->Boards.find(S->Watched);
	if (Found == S->Boards.end() || !Found->second) return Starts;
	FVector2D Size;
	if (auto View = M->GetWorld()->GetGameViewport()) View->GetViewportSize(Size);
	for (auto& A : Found->second->Actors)
	{
		auto U = A->Unit.Get();
		FVector From;
		FVector2D At;
		if (!U || !U->IsAlive() || A->View.team != Team || !U->CastPoint(From)) continue;
		if (PC->ProjectWorldLocationToScreen(From, At, true) && At.X >= 0 && At.Y >= 0 && At.X < Size.X && At.Y < Size.Y) Starts.Add(At);
	}
	return Starts;
}

bool SEIArenaScreen::WidgetPixels(const FString& Key, FVector2D& Out) const
{
	auto M = Mode.Get();
	auto View = M ? M->GetWorld()->GetGameViewport() : nullptr;
	const TWeakPtr<SWidget>* Found = Buttons.Find(Key);
	auto W = Found ? Found->Pin() : nullptr;
	if (!View || !View->GetGameViewportWidget() || !W || W->GetCachedGeometry().GetLocalSize().IsNearlyZero()) return false;
	const auto& G = View->GetGameViewportWidget()->GetCachedGeometry();
	FVector2D Pixels;
	View->GetViewportSize(Pixels);
	if (G.GetLocalSize().IsNearlyZero()) return false;
	const FVector2D Absolute = W->GetCachedGeometry().LocalToAbsolute(W->GetCachedGeometry().GetLocalSize() * .5);
	Out = FVector2D(G.AbsoluteToLocal(Absolute)) / G.GetLocalSize() * Pixels;
	return true;
}

void SEIArenaScreen::TestVolley(int32 Player, int32 Damage, int32 Team)
{
	NameFlash.Add(Player, 2.f);
	Losses.Add({Player, Damage, 2, VolleyStarts(Team)});
}

void SEIArenaScreen::UpdateBust(float Real)
{
	auto M = Mode.Get();
	auto S = M ? M->State() : nullptr;
	auto Stage = M ? AEIPortraits::Find(M->GetWorld()) : nullptr;
	if (!S || !Stage) return;
	const auto Apply = [Stage, Real](const TCHAR* Key, aui::PortraitMotion& Motion)
	{
		const aui::PortraitPose Pose = Motion.update(Real);
		const aui::HeadQuat Q = aui::headTurn(Pose);
		Stage->SlotBust(Key, FQuat(Q.x, Q.y, Q.z, Q.w), float(Pose.smile), float(Pose.frown));
	};
	if (S->bLanding)
	{
		if (CharacterShown != S->Commander) { CharacterShown = S->Commander; CharacterMotion.reset(GetTypeHash(S->Commander)); }
		Apply(TEXT("character"), CharacterMotion);
		PortraitSubject.Reset();
		return;
	}
	auto Run = R();
	if (!Run || S->bOverview) { PortraitSubject.Reset(); return; }
	auto L = League();
	const int32 Player = L ? S->Watched : 0;
	const ei::arena::Run& Company = L ? L->company(Player) : *Run;
	const FString Who = UTF8_TO_TCHAR(Company.commander.c_str());
	const FString Subject = FString::Printf(TEXT("%lld:%d:%s"), (long long)Run->runSeed, Player, *Who);
	if (PortraitCommander != Who) { PortraitCommander = Who; CommanderMotion.reset(GetTypeHash(Who)); }
	// Preparation keeps the previous result; a new battle returns the face to neutral until its board resolves.
	const bool bFighting = L ? (L->stage == "fight" && L->health(Player) > 0 && !L->boardResults.count(Player)) : Run->stage == "fight";
	int32 Winner = bFighting ? -2 : int32(Company.lastResult.get("winner").number(-2));
	// The tournament round of the result: a rival's own wave stays at 30 past the Expedition limit (AUD-759a24b).
	const int32 ResultRound = L && Company.lastResult.has("wave") ? ei::arena::Tournament::resultRound(Company.lastResult) : int32(Company.lastResult.get("wave").number(Run->wave));
	std::string Event = "battle:" + std::to_string(ResultRound);
	const int32 Place = L && Player < int32(L->placements.size()) ? L->placements[Player] : 0;
	const bool bEliminated = L ? L->health(Player) <= 0 : Run->stage == "lost";
	const bool bChampion = L ? Place == 1 : Run->stage == "won";
	if (bEliminated || Place > 1) { Winner = 1; Event = "match:lost"; }
	else if (bChampion) { Winner = 0; Event = "match:won"; }
	const bool bSame = Subject == PortraitSubject;
	CommanderMotion.setResult(Winner, Event, bSame);
	// Acknowledged rosters: an evolution or a new level smiles, not a scout's first look.
	TMap<int32, int32> Ranks;
	bool bUpgraded = false;
	for (const auto& E : Company.army)
	{
		Ranks.Add(E.uid, E.rank);
		if (const int32* Was = PortraitRanks.Find(E.uid)) if (E.rank > *Was) bUpgraded = true;
	}
	if (bSame && !bEliminated && !bChampion && (bUpgraded || Company.capacity() > PortraitLevel)) CommanderMotion.celebrate();
	PortraitSubject = Subject;
	PortraitRanks = MoveTemp(Ranks);
	PortraitLevel = Company.capacity();
	Apply(TEXT("commander"), CommanderMotion);
}

void SEIArenaScreen::UpdateHover(float Dt)
{
	auto M = Mode.Get();
	auto S = M ? M->State() : nullptr;
	if (!S) return;
	// CL-189: a new rail shows once laid out.
	if (RailSettle > 0 && --RailSettle == 0 && RailHost && RailHost->GetVisibility().IsVisible())
	{
		RailHost->SetVisibility(EVisibility::Visible);
		RailHost->SetRenderOpacity(1.f);
	}
	FVector2D Cursor;
	if (!CursorAbsolute(Cursor)) return;
	std::string Key;
	bool OverRail = RailWidget && RailShown() && RailWidget->GetCachedGeometry().IsUnderLocation(Cursor);
	if (S->bLanding || S->bOverview || Modal != ModalNone || S->PickedItem > 0)
	{
		if (!Hover.shown.empty() || !RailKey.IsEmpty()) { Hover.clear(); RailKey.Reset(); RailKind.Reset(); if (RailHost) RailHost->SetVisibility(EVisibility::Collapsed); }
		return;
	}
	for (int32 I = HoverRows.Num() - 1; I >= 0 && Key.empty(); --I)
		if (auto W = HoverRows[I].Widget.Pin()) if (!HoverRows[I].Key.IsEmpty() && W->GetVisibility().IsVisible() && W->GetCachedGeometry().IsUnderLocation(Cursor)) Key = TCHAR_TO_UTF8(*HoverRows[I].Key);
	if (Key.empty() && !OverRail && !IsHovering(Cursor))
	{
		// A creature on the field, as ArenaField._pick.
		auto PC = M->GetWorld()->GetFirstPlayerController();
		auto View = M->GetWorld()->GetGameViewport();
		if (PC && View && View->GetGameViewportWidget())
		{
			const auto& G = View->GetGameViewportWidget()->GetCachedGeometry();
			FVector2D Pixels; View->GetViewportSize(Pixels);
			const FVector2D Local = G.AbsoluteToLocal(Cursor) / G.GetLocalSize() * Pixels;
			if (auto U = M->PickArenaUnit(float(Local.X), float(Local.Y))) { Key = "world:" + std::to_string(U->GetUniqueID()); HoveredUnit = U; }
			else HoveredUnit = nullptr;
		}
	}
	const bool Changed = Hover.update(Dt, Key, OverRail);
	if (Changed)
	{
		const FString Shown = UTF8_TO_TCHAR(Hover.shown.c_str());
		if (Shown.IsEmpty()) { RailKey.Reset(); RailKind.Reset(); if (RailHost) RailHost->SetVisibility(EVisibility::Collapsed); }
		else BuildRail(Shown);
	}
}

void SEIArenaScreen::UpdateTooltip(float Dt, const FVector2D& Pointer)
{
	FVector2D Cursor;
	if (!CursorAbsolute(Cursor)) return;
	FString Key, Text, Title, Item;
	for (int32 I = HoverRows.Num() - 1; I >= 0; --I)
	{
		const auto& Row = HoverRows[I];
		auto W = Row.Widget.Pin();
		if (W && !Row.Help.IsEmpty() && (Modal == ModalNone || Row.bInModal) && W->GetVisibility().IsVisible() && W->GetCachedGeometry().IsUnderLocation(Cursor))
		{
			Key = FString::Printf(TEXT("%d:%s"), I, *Row.Help); Text = Row.Help; Title = Row.Title; Item = Row.Item;
			break;
		}
	}
	const bool Pressed = FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
	auto M = Mode.Get();
	const bool Suspended = M && M->State()->PickedItem > 0;
	const bool Show = Tip.update(Dt, Suspended ? std::string() : std::string(TCHAR_TO_UTF8(*Key)), Pressed);
	if (Show != bTipShown || (Show && TipText != Text))
	{
		// arena_tooltips.gd sizes the tip before placing it; Slate measures the new text on the next layout pass,
		// so the placement below would use the old text's height for a frame (CL-189). Two frames: width, then height.
		if (Show) TipSettle = 2;
		bTipShown = Show; TipText = Text; TipTitle = Title; TipItem = Item;
	}
	else if (TipSettle > 0) --TipSettle;
	if (TooltipWidget)
	{
		const auto Size = HudSize();
		double Width = 80;
		TArray<FString> Lines;
		TipText.ParseIntoArrayLines(Lines, false);
		for (const auto& Line : Lines) Width = FMath::Max(Width, EIArenaUi::Measure(Line, Sans(14)).X);
		if (!TipTitle.IsEmpty()) Width = FMath::Max(Width, EIArenaUi::Measure(TipTitle, Sans(18)).X);
		const auto Box = aui::tooltipBox(Pointer.X, Pointer.Y, Width, TooltipWidget->GetDesiredSize().Y, !TipItem.IsEmpty(), Size.X, Size.Y);
		TipAt = FVector2D(Box.x, Box.y);
		TipSize = FVector2D(Box.w, Box.h);
	}
}

void SEIArenaScreen::Tick(const FGeometry& Geometry, const double CurrentTime, const float DeltaTime)
{
	SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
	auto M = Mode.Get();
	auto S = M ? M->State() : nullptr;
	if (!S) return;
	const float Real = FMath::Min(.25f, float(FApp::GetDeltaTime()));
	TimeNow += Real;
	CaptureHealthChanges();
	StateCheck += Real;
	if (StateCheck >= .05f)
	{
		StateCheck = 0;
		UpdateEquipmentChoice();
		// A camp's item choice opens by itself once per reward, as _refresh.
		if (auto Run = R(); CanChooseEquipment() && Modal == ModalNone && LastItemReward != Run->itemRewardRound + int64(Run->runSeed) * 1000)
		{
			LastItemReward = Run->itemRewardRound + int64(Run->runSeed) * 1000;
			Modal = ModalEquipment;
			Hover.clear();
		}
		if (Modal == ModalEquipment && (!R() || R()->pendingItems.empty() || !Preparing())) Modal = ModalNone;
		if (StateKey() != BuiltStateKey) RefreshFromTick();
	}
	// ArenaPveScreen._damage_wait: the sidebar follows the fight every 0.2 s without a rebuild (AUD-8c6c399).
	DamageCheck += Real;
	if (DamageCheck >= .2f)
	{
		DamageCheck = 0;
		if (DamageHost.IsValid() && DamageSignatureNow() != DamageShown)
		{
			const auto Panel = BuildDamage();
			DamageHost->SetContent(Panel);
			// CL-824: Tick runs during paint, after Slate measured this frame's widgets.
			// Measure just this panel, at the same scale as the HUD's SDPIScaler.
			Panel->SlatePrepass(GetPrepassLayoutScaleMultiplier() * PresentationScale());
			++DamageRebuilds;
			if (Panel->GetDesiredSize().IsNearlyZero()) ++UnlaidDamageRebuilds;
		}
	}
	const bool Covered = S->bLanding || Modal != ModalNone || S->bOverview;
	UpdateBanner(Real, Covered);
	if (!Covered)
	{
		EliminationLeft = FMath::Max(0.f, EliminationLeft - Real);
		if (EliminationLeft <= 0 && !EliminationQueue.IsEmpty()) { EliminationText = EliminationQueue[0]; EliminationQueue.RemoveAt(0); EliminationLeft = 3.5f; }
	}
	for (auto It = NameFlash.CreateIterator(); It; ++It) { It.Value() -= Real; if (It.Value() <= 0) It.RemoveCurrent(); }
	// ArenaResultVolley.clear: the landing page or another run discards the queued losses and the effects in flight.
	if (const void* RunNow = M ? static_cast<const void*>(M->Run()) : nullptr; aui::volleyOutlived(S->bLanding, RunNow, VolleyRun))
	{
		Losses.Reset();
		if (Volley) Volley->Clear();
		VolleyRun = S->bLanding ? nullptr : RunNow;
	}
	// _show_health_loss: two frames on, the rebuilt row is the target; it is followed as it moves.
	for (int32 I = Losses.Num() - 1; I >= 0; --I)
	{
		if (--Losses[I].Frames > 0) continue;
		const FLoss Loss = Losses[I];
		Losses.RemoveAt(I);
		const FString Key = FString::Printf(TEXT("watch/%d"), Loss.Player);
		FVector2D Row, Pixels;
		auto View = M ? M->GetWorld()->GetGameViewport() : nullptr;
		// _show_health_loss: creature details hide the player list, and nothing flies to a hidden name.
		if (!View || !Volley || !StandingsWidget || !StandingsWidget->GetVisibility().IsVisible() || RailKind == TEXT("creature") || !WidgetPixels(Key, Row)) continue;
		View->GetViewportSize(Pixels);
		TWeakPtr<SEIArenaScreen> Weak = StaticCastSharedRef<SEIArenaScreen>(AsShared());
		Volley->Present(Loss.Starts, [Weak, Key](FVector2D& Out) { auto Self = Weak.Pin(); return Self && Self->WidgetPixels(Key, Out); }, Loss.Damage, Loss.Player == 0, float(aui::hudScale(Pixels.X, Pixels.Y)), Pixels);
	}
	if (Volley)
	{
		FVector2D Now;
		if (auto View = M ? M->GetWorld()->GetGameViewport() : nullptr) View->GetViewportSize(Now);
		Volley->Advance(Real, Now);
	}
	UpdateBust(Real);
	if (bNotice)
	{
		NoticeAge += Real;
		if (NoticeAge >= 3.4f || !R() || !R()->canShop()) { NoticeAge = 0; if (Notices.IsEmpty() || !R() || !R()->canShop()) { bNotice = false; Notices.Reset(); } else { NoticeNow = Notices[0]; Notices.RemoveAt(0); } ShowNotice(); }
	}
	UpdateHover(Real);
	FVector2D Cursor;
	if (CursorAbsolute(Cursor))
	{
		UpdateDrag(Cursor);
		UpdateTooltip(Real, ToHud(Cursor));
	}
}

void SEIArenaScreen::TestNotice(int32 Uid)
{
	auto Run = R();
	if (const auto* E = Run ? Run->unit(Uid) : nullptr)
	{
		NoticeNow = FNotice();
		NoticeNow.Uid = E->uid; NoticeNow.Family = E->family; NoticeNow.OldRank = E->rank; NoticeNow.Rank = E->rank;
		NoticeNow.From = NoticeNow.To = UTF8_TO_TCHAR(E->prototype.c_str());
		bNotice = true; NoticeAge = 0;
		Refresh();
	}
}

FString SEIArenaScreen::ButtonUnder(const FVector2D& Cursor) const
{
	for (const auto& Pair : Buttons)
		if (auto W = Pair.Value.Pin()) if (W->GetVisibility().IsVisible() && W->GetCachedGeometry().IsUnderLocation(Cursor)) return Pair.Key;
	return FString();
}

void SEIArenaScreen::UpdateDrag(const FVector2D& Cursor)
{
	auto M = Mode.Get();
	auto Run = R();
	const bool Down = bTestPressed || FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
	if (Down && !bPointerWasDown)
	{
		DragKey.Reset();
		DragFrom = Cursor;
		const FString Key = ButtonUnder(Cursor);
		if (M && Run && Modal == ModalNone && !M->State()->bOverview && M->State()->Watched == 0 && Run->canShop())
		{
			if (Key.StartsWith(TEXT("reserve/")))
			{
				const auto Slots = Run->reserveSlots();
				const int32 Index = FCString::Atoi(*Key.Mid(8));
				if (Index >= 0 && Index < int32(Slots.size()) && Slots[Index] > 0) DragKey = Key;
			}
			else if (Key.StartsWith(TEXT("item/")) && Run->stage == "prepare") DragKey = Key;
		}
	}
	if (Down && !bDragging && !DragKey.IsEmpty() && FVector2D::Distance(ToHud(Cursor), ToHud(DragFrom)) > 6)
	{
		bDragging = true;
		DragText.Reset(); DragItem.Reset();
		if (DragKey.StartsWith(TEXT("item/")))
		{
			const int32 Uid = FCString::Atoi(*DragKey.Mid(5));
			for (const auto& Item : Run->items) if (Item.uid == Uid) DragItem = UTF8_TO_TCHAR(Item.kind.c_str());
			M->Action(TEXT("item"), Uid);
		}
		else
		{
			const auto Slots = Run->reserveSlots();
			if (const auto* E = Run->unit(Slots[FCString::Atoi(*DragKey.Mid(8))]))
			{
				DragText = M->CreatureTitle(UTF8_TO_TCHAR(E->prototype.c_str()), E->family, E->rank);
				M->State()->Selected = 0;
			}
		}
	}
	if (bDragging) DragAt = ToHud(Cursor);
	if (!Down && bPointerWasDown)
	{
		if (bDragging) DropDrag(Cursor);
		bDragging = false;
		DragKey.Reset();
	}
	bPointerWasDown = Down;
}

void SEIArenaScreen::DropDrag(const FVector2D& Cursor)
{
	auto M = Mode.Get();
	auto Run = R();
	if (!M || !Run) return;
	const FString Target = ButtonUnder(Cursor);
	const auto Slots = Run->reserveSlots();
	if (DragKey.StartsWith(TEXT("reserve/")))
	{
		// _drop_on_reserve: only another reserve slot takes it.
		const int32 Index = FCString::Atoi(*DragKey.Mid(8));
		if (Target.StartsWith(TEXT("reserve/")) && Target != DragKey && Index < int32(Slots.size()))
		{
			auto& S = *M->State();
			S.Selected = Slots[Index];
			S.SelectedPlayer = 0;
			M->Action(TEXT("reserve"), FCString::Atoi(*Target.Mid(8)));
			S.Selected = 0;
			M->RefreshScreen();
		}
		return;
	}
	// _drop_item_on_creature, _drop_item_on_field and _drop_item_on_stash; else it is cancelled.
	int32 Uid = 0;
	if (Target.StartsWith(TEXT("reserve/")))
	{
		const int32 Index = FCString::Atoi(*Target.Mid(8));
		if (Index >= 0 && Index < int32(Slots.size())) Uid = Slots[Index];
	}
	else if (Target.IsEmpty())
	{
		FVector2D Pixels;
		if (PointerPixels(Pixels)) if (auto U = M->PickArenaUnit(float(Pixels.X), float(Pixels.Y)))
		{
			const auto It = M->State()->Boards.find(0);
			if (It != M->State()->Boards.end() && It->second)
				for (auto& A : It->second->Actors) if (A->Unit.Get() == U && A->Placement.Core.team == 0) Uid = A->Placement.Core.uid;
		}
	}
	if (Uid > 0) M->Action(TEXT("select"), Uid);
	else if (Target == TEXT("unequip")) M->Action(TEXT("unequip"));
	else { M->State()->PickedItem = 0; M->RefreshScreen(); }
}

void SEIArenaScreen::NoteArmyBefore()
{
	RanksBefore.Reset();
	if (auto Run = R()) for (const auto& E : Run->army) RanksBefore.Add(E.uid, E.rank);
}
void SEIArenaScreen::PresentRanks(const TMap<int32, int32>& Before)
{
	RanksBefore = Before;
	PresentEvolutions();
}
void SEIArenaScreen::PresentEvolutions()
{
	auto Run = R();
	if (!Run) return;
	for (const auto& E : Run->army)
		if (const int32* Old = RanksBefore.Find(E.uid); Old && E.rank > *Old)
		{
			FNotice N;
			N.Uid = E.uid; N.Family = E.family; N.OldRank = *Old; N.Rank = E.rank;
			N.From = UTF8_TO_TCHAR(ei::arena::prototype(E.family, *Old).c_str()); N.To = UTF8_TO_TCHAR(E.prototype.c_str());
			N.bNextRound = Run->stage != "prepare" && E.deployed;
			Notices.Add(N);
		}
	RanksBefore.Reset();
	if (!Notices.IsEmpty()) UEIAudioSubsystem::Ui(Mode.Get(), TEXT("buttons\\camp\\perk.wav"));
	if (!bNotice && !Notices.IsEmpty()) { NoticeNow = Notices[0]; Notices.RemoveAt(0); bNotice = true; NoticeAge = 0; ShowNotice(); }
}
void SEIArenaScreen::ShowNotice()
{
	// CL-582: before, opening and closing the notice rebuilt the whole HUD from Tick, which blinked.
	if (!NoticeHost.IsValid()) return;
	NoticeHost->SetContent(bNotice ? BuildEvolution() : SNullWidget::NullWidget);
	ChildSlot.GetWidget()->SlatePrepass(GetPrepassLayoutScaleMultiplier());
	NoticesShown += bNotice ? 1 : 0;
}
void SEIArenaScreen::RefreshFromTick()
{
	++TickRebuilds;
	Refresh();  // laid out at its end (CL-582)
	if (ChildSlot.GetWidget()->GetDesiredSize().IsNearlyZero()) ++UnlaidRebuilds;
}

// ---- Fields for the smokes ----

void SEIArenaScreen::Fields(FJsonObject& J) const
{
	J.SetNumberField(TEXT("arena_buttons"), Buttons.Num());
	J.SetNumberField(TEXT("arena_reward_lit"), LitRewardCard());
	auto Current = Mode.Get();
	if (Current) if (auto P = AEIPortraits::Find(Current->GetWorld()))
	{
		J.SetNumberField(TEXT("arena_portraits"), P->FacesBuilt + P->BodyFacesBuilt + P->SlotFiguresBuilt);
		J.SetNumberField(TEXT("arena_portraits_missing"), P->FacesMissing);
		J.SetNumberField(TEXT("arena_slot_figures"), P->NumSlotFigures());
		J.SetNumberField(TEXT("arena_slot_captures"), P->SlotCaptures);
	}
	if (Health) Health->Fields(J);
	TArray<TSharedPtr<FJsonValue>> Values;
	const float Inverse = Current && Current->GetWorld()->GetGameViewport() && Root ? 1.f : 1.f;
	(void)Inverse;
	for (const auto& Pair : Buttons) if (auto W = Pair.Value.Pin())
	{
		auto B = MakeShared<FJsonObject>();
		B->SetStringField(TEXT("key"), Pair.Key); B->SetBoolField(TEXT("enabled"), W->IsEnabled());
		B->SetStringField(TEXT("label"), Labels.FindRef(Pair.Key)); B->SetStringField(TEXT("help"), Helps.FindRef(Pair.Key));
		auto Rect = W->GetCachedGeometry().GetLayoutBoundingRect();
		B->SetNumberField(TEXT("x"), Rect.Left); B->SetNumberField(TEXT("y"), Rect.Top); B->SetNumberField(TEXT("w"), Rect.Right - Rect.Left); B->SetNumberField(TEXT("h"), Rect.Bottom - Rect.Top);
		if (auto Entry = ButtonTexts.Find(Pair.Key)) if (auto Text = Entry->Pin())
		{
			const auto Desired = Text->GetDesiredSize();
			const auto Available = W->GetCachedGeometry().GetLocalSize() - FVector2D(20, 8);
			B->SetNumberField(TEXT("text_desired_w"), Desired.X); B->SetNumberField(TEXT("text_desired_h"), Desired.Y);
			B->SetNumberField(TEXT("text_available_w"), Available.X); B->SetNumberField(TEXT("text_available_h"), Available.Y);
		}
		Values.Add(MakeShared<FJsonValueObject>(B));
	}
	J.SetArrayField(TEXT("arena_hit_targets"), Values);
	J.SetNumberField(TEXT("arena_ui_relative_scale"), PresentationScale());
	if (Volley)
	{
		J.SetNumberField(TEXT("arena_volley_launches"), Volley->Launches);
		J.SetNumberField(TEXT("arena_volley_stars"), Volley->StarsSpawned);
		J.SetNumberField(TEXT("arena_volley_particles"), Volley->LiveParticles());
		J.SetNumberField(TEXT("arena_volley_numbers"), Volley->Popups());
	}
	J.SetNumberField(TEXT("arena_ui_scale"), HudScale());
	const bool Overview = Current && Current->State() && Current->State()->bOverview;
	J.SetBoolField(TEXT("arena_shop_visible"), bShopOpen && Current && Current->State() && !Current->State()->bLanding && !Overview);
	if (const auto* Shop = R())
	{
		J.SetNumberField(TEXT("arena_shop_offers"), int32(Shop->shop.size()));
		J.SetNumberField(TEXT("arena_shop_scale"), aui::shopScale(aui::shopWidth(HudSize().X), int32(Shop->shop.size())));
	}
	J.SetBoolField(TEXT("arena_overview_bar_visible"), Overview);
	J.SetStringField(TEXT("arena_overview_hint"), Overview ? EIArenaText::T(TEXT("Click a board to watch it.")) : FString());
	J.SetStringField(TEXT("arena_rail"), RailKey);
	J.SetStringField(TEXT("arena_rail_kind"), RailKind);
	J.SetStringField(TEXT("arena_rail_text"), RailKey.IsEmpty() ? FString() : RailText);
	J.SetNumberField(TEXT("arena_tick_rebuilds"), TickRebuilds);
	J.SetNumberField(TEXT("arena_unlaid_rebuilds"), UnlaidRebuilds);
	J.SetNumberField(TEXT("arena_damage_rebuilds"), DamageRebuilds);
	J.SetNumberField(TEXT("arena_unlaid_damage_rebuilds"), UnlaidDamageRebuilds);
	J.SetNumberField(TEXT("arena_unlaid_figure_paints"), EIArenaUi::UnlaidFigurePaints());
	J.SetNumberField(TEXT("arena_notices_shown"), NoticesShown);
	J.SetBoolField(TEXT("arena_notice"), bNotice);
	J.SetStringField(TEXT("arena_rail_kind"), RailShown() ? RailKind : FString());
	J.SetBoolField(TEXT("arena_standings_shown"), StandingsWidget.IsValid() && StandingsWidget->GetVisibility().IsVisible());
	J.SetStringField(TEXT("arena_tooltip"), bTipShown ? TipText : FString());
	J.SetNumberField(TEXT("arena_modal"), Modal);
	J.SetBoolField(TEXT("arena_banner_visible"), Banner.visible);
	J.SetStringField(TEXT("arena_banner"), BannerTitle);
	TArray<TSharedPtr<FJsonValue>> Panels;
	auto View = Current ? Current->GetWorld()->GetGameViewport() : nullptr;
	const auto AddPanel = [&](const TCHAR* Name, const TSharedPtr<SWidget>& Panel)
	{
		if (!Panel || !View || !View->GetGameViewportWidget()) return;
		const auto& G = Panel->GetCachedGeometry();
		const auto& Host = View->GetGameViewportWidget()->GetCachedGeometry();
		FVector2D Pixels; View->GetViewportSize(Pixels);
		FVector2D Min, Max;
		const bool bMeasured = !G.GetLocalSize().IsNearlyZero() && !Host.GetLocalSize().IsNearlyZero();
		if (!bMeasured)
		{
			const FBox2D* Last = LastPanels.Find(Name);
			if (!Last) return;
			Min = Last->Min; Max = Last->Max;
		}
		else
		{
			const FVector2D Ratio = Pixels / Host.GetLocalSize();
			Min = FVector2D(Host.AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector))) * Ratio;
			Max = FVector2D(Host.AbsoluteToLocal(G.LocalToAbsolute(G.GetLocalSize()))) * Ratio;
			LastPanels.Add(Name, FBox2D(Min, Max));
		}
		auto Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("key"), Name); Item->SetNumberField(TEXT("x"), Min.X); Item->SetNumberField(TEXT("y"), Min.Y); Item->SetNumberField(TEXT("w"), Max.X - Min.X); Item->SetNumberField(TEXT("h"), Max.Y - Min.Y);
		Item->SetBoolField(TEXT("measured"), bMeasured);
		Panels.Add(MakeShared<FJsonValueObject>(Item));
	};
	AddPanel(TEXT("shop"), ShopPanel); AddPanel(TEXT("actions"), ActionsPanel); AddPanel(TEXT("round"), RoundPanel); AddPanel(TEXT("sidebar"), SidebarWidget); AddPanel(TEXT("bench"), BenchBar);
	AddPanel(TEXT("standings"), StandingsWidget); AddPanel(TEXT("tray"), TrayWidget); AddPanel(TEXT("landing"), LandingPanel); AddPanel(TEXT("outcome"), OutcomeWidget);
	if (RailShown()) AddPanel(TEXT("rail"), RailWidget);
	// CL-189: the pointer's tooltip once it shows.
	if (TooltipWidget && TooltipWidget->GetVisibility().IsVisible()) AddPanel(TEXT("tooltip"), TooltipWidget);
	if (ProbeOfferFrame.IsValid())
	{
		AddPanel(TEXT("upgrade-price-frame"), ProbeOfferFrame.Pin());
		AddPanel(TEXT("upgrade-figure"), ProbeOfferFigure.Pin());
		J.SetBoolField(TEXT("arena_offer_can_upgrade"), R() && R()->shopCompletesUpgrade(0));
	}
	J.SetArrayField(TEXT("arena_panels"), Panels);
	if (auto Rect = BattleAreaPixels(); Rect.IsSet())
	{
		TArray<TSharedPtr<FJsonValue>> Area;
		for (float Value : {Rect->Left, Rect->Top, Rect->Right, Rect->Bottom}) Area.Add(MakeShared<FJsonValueNumber>(Value));
		J.SetArrayField(TEXT("arena_playfield"), Area);
	}
	if (Overview && Current) if (auto PC = Current->GetWorld()->GetFirstPlayerController())
	{
		TArray<TSharedPtr<FJsonValue>> Cells;
		for (const auto& Pair : Current->State()->Boards) if (Pair.second)
		{
			const auto Origin = ei::arena::boardOrigin(Pair.first);
			FVector2D Point = FVector2D::ZeroVector;
			const bool Projected = PC->ProjectWorldLocationToScreen(FVector((Origin.x + 32) * 100, -(Origin.y + 32) * 100, 0), Point, true);
			auto Cell = MakeShared<FJsonObject>();
			Cell->SetNumberField(TEXT("player"), Pair.first); Cell->SetNumberField(TEXT("x"), Point.X); Cell->SetNumberField(TEXT("y"), Point.Y);
			Cell->SetBoolField(TEXT("projected"), Projected); Cell->SetBoolField(TEXT("visible"), Pair.second->Map.IsValid() && !Pair.second->Map->IsHidden());
			Cells.Add(MakeShared<FJsonValueObject>(Cell));
		}
		J.SetArrayField(TEXT("arena_overview_boards"), Cells);
	}
}
