#pragma once
#include "CoreMinimal.h"
#include "EIFormats_arena_ui.h"
#include "EIArenaUi.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SButton.h"
class AEIArenaGameMode;
class SBox;
class SEditableTextBox;
class SOverlay;
class SScrollBox;
class STextBlock;
class SVerticalBox;
class SWidget;
struct FEIArenaBoard;
namespace ei::arena { struct Entry; class Run; class Tournament; }

// ArenaPveScreen: one scaled canvas over the field. The HUD rebuilds when the
// state it shows changes; clocks and hover details read the state each frame.
class SEIArenaScreen : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SEIArenaScreen) {} SLATE_ARGUMENT(AEIArenaGameMode*, Mode) SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	void Refresh();
	TSharedPtr<SWidget> TestButton(const FString& Key) const;
	void Fields(class FJsonObject& Json) const;
	void RevealTestButton(const FString& Key);
	bool AllowsWorldInput() const;
	// What refuses a world click at the cursor ("" when it is allowed): "camera", "paused", "cursor", "rail" or a button's key.
	FString WorldInputBlocker() const;
	bool AllowsCameraInput() const;
	TOptional<FSlateRect> BattleAreaPixels() const;
	virtual void Tick(const FGeometry& Geometry, const double CurrentTime, const float DeltaTime) override;

	// _unhandled_key_input: Escape, in Godot's order; Space only during a battle.
	void CancelPressed();
	// _select: everything a click on a creature can mean; the mode applies it.
	void NoteArmyBefore();
	void PresentEvolutions();
	// An online guest's purchase settles on the host: its upgrades show when the confirmed army arrives.
	void PresentRanks(const TMap<int32, int32>& Before);
	void ClearSelectionUi();
	// The state capture and smokes drive the pointer without touching the owner's mouse.
	void SetTestPointer(const FVector2D& Absolute);
	void SetTestPressed(bool bPressed) { bTestPressed = bPressed; }
	void ClearTestPointer();
	TOptional<FVector2D> WidgetCentre(const FString& Key) const;
	const class AEIUnit* HoverUnit() const { return HoveredUnit.Get(); }
	// arena_pve_screen.gd _open_wiki (AUD-4ee5a66): the creature page under the pointer (a board unit, a card, the rail),
	// empty for the wiki's home; WikiBlocked: an Arena modal is up (the key opens nothing, as _modal_layer.visible).
	FString WikiPage() const;
	bool WikiBlocked() const { return Modal != ModalNone; }
	bool PointerPixels(FVector2D& Out) const;
	void OpenModal(int32 Kind);
	void CloseModal();
	void OpenGuide();
	void TestNotice(int32 Uid);
	// The state capture: the same paths a round's end takes.
	void TestVolley(int32 Player, int32 Damage, int32 Team);
	void TestGlance(double Pitch, double Yaw) { CommanderMotion.holdGlance(Pitch, Yaw); }
	bool BannerVisibleResult() const { return Banner.visible && Banner.current.kind == "result"; }
	bool bShopOpen = true, bStandingsExpanded = false;
	FString Picker;

	// ModalOptions draws no panel: the Options screen (EIOptionsScreen) is over the board.
	enum EModal { ModalNone, ModalMenu, ModalGuide, ModalEquipment, ModalConfirm, ModalLeave, ModalOptions };
	int32 Modal = ModalNone;

	// The header's phase line, for the co-op driver's reports.
	FString ShownPhase() const { return PhaseText(); }
	// The header's clock line ("First place", "Eliminated", the countdown), for the pair driver (ONE-3b9fe37).
	FString ShownClock() const { return ClockText(); }
	// The damage report's roster: the fought army while preparing (aui::damageArmy, AUD-e66d1a7), else FieldArmy.
	const std::vector<ei::arena::Entry>& DamageArmy() const;
private:
	struct FHoverRow { TWeakPtr<SWidget> Widget; FString Key, Help, Title, Item; bool bInModal = false; };
	struct FNotice { int32 Uid = 0, Family = -1, OldRank = 0, Rank = 0; FString From, To; bool bNextRound = false; };

	TWeakObjectPtr<AEIArenaGameMode> Mode;
	TMap<FString, TWeakPtr<SWidget>> Buttons;
	TMap<FString, TWeakPtr<STextBlock>> ButtonTexts;
	TMap<FString, FString> Labels, Helps;
	TArray<FHoverRow> HoverRows;
	TSharedPtr<SEditableTextBox> Seed;
	TSharedPtr<class SEIArenaHealth> Health;
	TSharedPtr<class SEIArenaVolley> Volley;
	struct FLoss { int32 Player = 0, Damage = 0, Frames = 2; TArray<FVector2D> Starts; };
	TArray<FLoss> Losses;
	// The run whose results the volley shows (aui::volleyOutlived, AUD-614cba0).
	const void* VolleyRun = nullptr;
	TArray<FVector2D> VolleyStarts(int32 Team) const;
	bool WidgetPixels(const FString& Key, FVector2D& Out) const;
	// _update_commander and the landing page's preview.
	ei::arena::ui::PortraitMotion CommanderMotion, CharacterMotion;
	FString PortraitCommander, CharacterShown, PortraitSubject;
	TMap<int32, int32> PortraitRanks;
	int32 PortraitLevel = 0;
	void UpdateBust(float Real);
	TSharedPtr<SOverlay> Root;
	TSharedPtr<SBox> RailHost;
	TSharedPtr<SVerticalBox> RailBody;
	TSharedPtr<SWidget> RailWidget, RoundPanel, ActionsPanel, ShopPanel, BenchBar, LandingPanel, TooltipWidget, SidebarWidget, OutcomeWidget, StandingsWidget, TrayWidget, MeasuredShop;
	TWeakPtr<SWidget> ProbeOfferFrame, ProbeOfferFigure;
	TSharedPtr<SScrollBox> PickerScroll, GuideScroll, LandingScroll, RailScroll, StandingScroll, CompanyScroll, InspectorScroll, CommanderScroll;
	TArray<TSharedPtr<SWidget>> InputPanels;
	// A rebuilt panel has no geometry until its first paint; report where it last was.
	mutable TMap<FString, FBox2D> LastPanels;
	// CL-183: a rebuilt round badge measures 0 until its first prepass; the standings, tray and rail below it keep its
	// last measured height so they do not jump up for a frame whenever the screen rebuilds (closing the menu).
	mutable double LastRoundHeight = 0;
	double RoundPanelHeight() const;
	TSet<FString> FiguresShown;
	FString ShownKey, RailKey, RailKind, TipText, TipTitle, TipItem, SeenStage, BuiltStateKey;
	FString RailText;  // the rail's stats text (UnitSummary) as last built, for the state dumps (CL-584)
	ei::arena::ui::HoverTracker Hover;
	ei::arena::ui::TooltipTimer Tip;
	ei::arena::ui::RoundBanner Banner;
	FString BannerTitle, BannerDetail;
	FLinearColor BannerColor = FLinearColor::White;
	TOptional<FVector2D> TestPointer;
	bool bSeedOpen = false, bTipShown = false, bOverRail = false;
	// CL-189: frames a new tip stays hidden while Slate measures its text, so it first shows where it belongs.
	int32 TipSettle = 0;
	// CL-189: frames a newly shown rail is painted transparent before it shows; RailShown is the rail the player sees.
	int32 RailSettle = 0;
	bool RailShown() const { return RailHost && RailHost->GetVisibility().IsVisible() && RailSettle == 0; }
	FVector2D TipAt = FVector2D::ZeroVector, TipSize = FVector2D::ZeroVector;
	float PickerWidth = 0;
	FVector2D PickerAt = FVector2D::ZeroVector;
	float StateCheck = 0, TimeNow = 0;
	// _capture_health_changes, _update_eliminations and _update_name_flashes.
	TMap<int32, int32> HealthSeen; TSet<int32> EliminatedSeen; TMap<int32, float> NameFlash;
	TArray<FString> EliminationQueue; FString EliminationText; float EliminationLeft = 0;
	int64 HealthSession = -1;
	// ArenaEvolutionNotice.
	TArray<FNotice> Notices; FNotice NoticeNow; bool bNotice = false; float NoticeAge = 0;
	TMap<int32, int32> RanksBefore;
	bool bResultCounted = false;
	// _begin_reserve_drag and _begin_item_drag, read from the pointer each frame: a press
	// on a reserve or an owned item that moves becomes a drag; its release is the drop.
	bool bTestPressed = false, bPointerWasDown = false, bDragging = false;
	FString DragKey, DragText, DragItem;
	FVector2D DragFrom = FVector2D::ZeroVector, DragAt = FVector2D::ZeroVector;
	void UpdateDrag(const FVector2D& Cursor);
	void DropDrag(const FVector2D& Cursor);
	FString ButtonUnder(const FVector2D& Cursor) const;
	TWeakObjectPtr<const class AEIUnit> HoveredUnit;
	int64 LastItemReward = -1;
	struct FEquipmentChoice
	{
		std::string Kind;
		TSet<int32> OwnedBefore;
		int64 Seed = 0;
		int32 Wave = 0, RewardRound = 0;
		double ExpiresAt = 0;
	};
	TOptional<FEquipmentChoice> EquipmentChoice;
	bool CanChooseEquipment() const;
	// CL-188: the reward card under the pointer while a choice is open (-1: none); it paints lit.
	int32 LitRewardCard() const;
	void ChooseEquipment(int32 Offer);
	void UpdateEquipmentChoice();
	bool IsHovering(const FVector2D& Cursor) const;
	bool IsKeyHovered(const TCHAR* Key) const;

	double HudScale() const;
	FVector2D HudSize() const;
	float PresentationScale() const;
	bool CursorAbsolute(FVector2D& Out) const;
	FVector2D ToHud(const FVector2D& Absolute) const;
	FString StateKey() const;
	FString PlayerTitle(int32 Player) const;
	FString RoundTitle() const;
	FString EncounterTitle(int32 Player) const;
	FString ClockText() const;
	bool ClockUrgent() const;
	FString PhaseText() const;
	bool Preparing() const;
	bool Fighting() const;
	bool Concluded() const;
	bool TrayUnderStandings() const;
	ei::arena::Run* R() const;
	// The local seat's own stage: a guest's projection already holds it; the host's screen reads the room through
	// the same ei::arena::online::seatStage (ArenaOnlineView on every peer, ONE-3b9fe37).
	std::string Stage() const;
	ei::arena::Tournament* League() const;
	const std::vector<ei::arena::Entry>& FieldArmy() const;
	int32 StandingResult(int32 Player) const;
	FLinearColor StandingColor(int32 Player) const;
	void UpdateBanner(float Dt, bool Covered);
	void CaptureHealthChanges();
	void UpdateHover(float Dt);
	void UpdateTooltip(float Dt, const FVector2D& Pointer);

	TSharedRef<SWidget> Button(const FString& Key, TSharedRef<SWidget> Content, TFunction<void()> Action, bool Enabled = true, const FString& Help = FString(), EIArenaUi::EButton Kind = EIArenaUi::EButton::Normal, const FString& HoverKey = FString(), bool bFramed = false, const FString& Label = FString(), const TCHAR* Cue = TEXT("buttons\\menu\\ok.wav"));
	TSharedRef<SWidget> TextButton(const FString& Key, const FString& Text, TFunction<void()> Action, bool Enabled = true, const FString& Help = FString(), EIArenaUi::EButton Kind = EIArenaUi::EButton::Normal, int32 Px = 16, bool bSerif = false, float MinW = 0, float MinH = 40);
	TSharedRef<SWidget> IconButton(const FString& Key, const FString& Icon, TFunction<void()> Action, const FString& Help, float Size = 44, float IconSize = 22, const FLinearColor& Ink = FLinearColor::White, bool Enabled = true, EIArenaUi::EButton Kind = EIArenaUi::EButton::Icon);
	void RegisterHover(TSharedRef<SWidget> Widget, const FString& Key, const FString& Help, const FString& Title = FString(), const FString& Item = FString());
	TSharedRef<SWidget> Figure(const FString& Key, const FString& Prototype, int32 Family, int32 Rank, float W, float H,
		float Turn = -.35f, float Opacity = 1, bool bBust = false, const FLinearColor& Glow = FLinearColor::Transparent);

	TSharedRef<SWidget> BuildLanding();
	TSharedRef<SWidget> BuildOverview();
	TSharedRef<SWidget> BuildShop();
	TSharedRef<SWidget> BuildOffer(int32 Index);
	TSharedRef<SWidget> BuildBench();
	TSharedRef<SWidget> BuildRoundBadge();
	TSharedRef<SWidget> BuildActions();
	TSharedRef<SWidget> BuildSidebar();
	TSharedRef<SWidget> BuildAlliances();
	TSharedRef<SWidget> BuildItemTray();
	TSharedRef<SWidget> BuildDamage();
	FString DamageSignatureNow() const;
	TSharedPtr<SBox> DamageHost;
	// CL-582: the evolution notice's own host (Godot's ArenaEvolutionNotice node): it opens and closes in place.
	TSharedPtr<SBox> NoticeHost;
	void ShowNotice();
	// CL-582: a rebuild that starts in Tick runs inside Slate's paint, after this frame's layout pass; it lays itself
	// out at once. The counts are for the state dumps.
	void RefreshFromTick();
	int32 TickRebuilds = 0, UnlaidRebuilds = 0, NoticesShown = 0;
	int32 DamageRebuilds = 0, UnlaidDamageRebuilds = 0;
	FString DamageShown;
	float DamageCheck = 0;
	TSharedRef<SWidget> BuildStandings();
	TSharedRef<SWidget> BuildOutcome();
	TSharedRef<SWidget> BuildRewards();
	TSharedRef<SWidget> BuildResult();
	TSharedRef<SWidget> BuildModal();
	TSharedRef<SWidget> BuildMenuBody();
	TSharedRef<SWidget> BuildGuideBody();
	TSharedRef<SWidget> BuildEquipmentBody();
	TSharedRef<SWidget> BuildEvolution();
	TSharedRef<SWidget> BuildTooltip();
	TSharedRef<SWidget> BuildPicker();
	void BuildRail(const FString& Key);
	void RailCreature(const FString& Prototype, int32 Uid, int32 Family, int32 Rank, int32 Offer, class AEIUnit* Unit);
	void RailAlliance(const FString& Key);
	void RailCompany();
	FString UnitSummary(const FString& Prototype, int32 Family, int32 Rank, const FString& Item, class AEIUnit* Unit) const;
};
