#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "GameFramework/HUD.h"
#include "EIFormats_hud.h"
#include "EIFormats_tutorial.h"
#include "EIFormats_enemybars.h"
#include "EIFlyingNumber.h"
#include "EIHUD.generated.h"

namespace ei::unitview { struct Record; }
struct FEIControlGuideFrame;

// Canvas HUD of the playable slice: the selection rectangle, selected unit
// names and a controls line. Text uses the engine's Roboto through Slate's
// font cache at the drawn size (Scale = canvas height / 1080), so it is
// rasterized for the display rather than enlarged, crisp at 1440p and 2160p.
UCLASS()
class CURSEDLANDSUE_API AEIHUD : public AHUD
{
	GENERATED_BODY()

public:
	// minimap.gd _center on every seat: a direct view's subject (the host's unit or a guest's replica), else the
	// camera's look-at point. The picture, the marks and a map click all read it (AUD-1310cf7), and the
	// ambient particles, wildlife and fish centre on it (PAR-4f2e997).
	static FVector MinimapCentre(const class AEICameraPawn* Cam);
	friend class FEIUiDriver;
	friend class FEISpellTextureCacheTest;  // CursedLands.Campaign.Hud.SpellTextureCached (AUD-adde770)
	friend class FEIPanelTabTipKeysTest;
	friend class FEILogTabTipKeysTest;  // AUD-1beaee0: the log tabs name their bound keys
	friend class FEICoopOneUnderMenusTest;  // CL-368: the targeting line drawn under the menus
	friend class FEICoopOneFaceWikiTest;  // CL-421: the host's drawn face strip
	// Minimap._draw_marks' mine[0] for a seat, decided on the authority (CL-362): the first living unit of Roster (the
	// seat's units in roster order) that Player commands (0 the host; game.gd my_units). The host's DrawMinimap and
	// PublishGuest's red list for each guest ask it; red is AEIUnit::IsRedOnMinimap towards it.
	static const class AEIUnit* MinimapObserver(const TArray<const class AEIUnit*>& Roster, int64 Player);
	virtual void DrawHUD() override;
	// The canvas calls of this HUD; a UI state capture records them (EIUiState.h).
	void DrawRect(FLinearColor Color, float X, float Y, float W, float H);
	void DrawLine(float X0, float Y0, float X1, float Y1, FLinearColor Color, float Thickness = 0.0f);
	void DrawUiItem(class FCanvasTileItem& Item);
	void DrawUiItem(class FCanvasTriangleItem& Item);
	// Source DirectControl lower guide; gameplay feedback remains separate.
	// DirectControl.Reticle: the cross by the strike preview, its marks and hit ticks, and the status line.
    void DrawDirectReticle(const FEIControlGuideFrame& Frame);
	void DrawGuideHint(const FString& Text, float Baseline, float K, const FLinearColor& Colour, bool bBacking);
	FString ReticleStatus, InteractionHintText, ReticleAim;
	int32 ReticleKind = 0;
	bool bReticleReady = false, bReticleHitTicks = false;
    void DrawControlGuide(const FEIControlGuideFrame& Frame);
	void ControlGuideFields(class FJsonObject& J) const;
	const TArray<FString>& HoverTipForDiagnostics() const { return TipLines; }
	int32 ControlGuideLayout = 0, ControlGuideLines = 0;
	bool bControlReticleDrawn = false;
	uint64 ControlGuidePaintFrame = 0;
	TArray<FString> ControlGuideText;
	TArray<FBox2D> ControlGuideBounds;
	virtual void Tick(float DeltaSeconds) override;
	void EnemyBarFields(class FJsonObject& J) const;
	bool EnemyBarPaintFor(const AActor* Subject, FJsonObject& Row) const;
	// DialogPanel._hide_hud: nothing of the HUD is drawn while a conversation's
	// box is up (UEIBriefingSubsystem), the message log's text included.
	void SetConversationShown(bool bOn);

	// The quest journal (journal_panel.gd, a remake addition on J): the open
	// quests with their description and given objectives, then the titles of
	// the completed ones, from the campaign variables and texts.res.
	// It opens at the top; the wheel and Page Up / Down scroll it.
	void ToggleJournal() { SetJournal(!bJournal); }
	void SetJournal(bool bOpen)
	{
		JournalFirst = bOpen && !bJournal ? 0 : JournalFirst;
		bJournal = bOpen;
	}
	bool IsJournalOpen() const { return bJournal; }
	// NotifyLine.notify: texts.res "string notify_saving" (and the like), font 2, green, centred in (0, 280)-(800, 320)
	// of the 800 x 600 screen; it stands 1.2 seconds, then fades over 0.4 (EIHUD.cpp NotifyHold / NotifyFade), in real time (GitHub #168).
	void Notify(const FString& Text);
	// GameHUD.notify(key) on either seat (ONE-notify): the text line `Key` (or Fallback) on this player's HUD.
	static void NotifyLine(const APlayerController* PC, const TCHAR* Key, const TCHAR* Fallback = nullptr);
	FString NotifyText;
	int32 Notifies = 0, NotifyFrames = 0;
	// PartyFaces.unit_at_screen: the unit whose face holds the point, else null.
	class AEIUnit* FaceUnitAt(float X, float Y) const;
	class AEIUnit* FaceUnitAt(float X, float Y, float W, float H) const;  // in a W x H viewport (the seat's FieldCursorKind)
	// Moves the journal's text by Lines (positive: down); a page is the shown lines less one.
	void ScrollJournal(int32 Lines);
	// The wheel on the open journal (positive: up, as the camera's zoom in).
	void WheelJournal(int32 Clicks);
	void PageJournal(int32 Pages) { ScrollJournal(Pages * FMath::Max(1, JournalVisible - 1)); }
	// The last drawn journal: lines shown, lines out of view, the first shown, all lines.
	int32 JournalLinesDrawn = 0, JournalLinesCut = 0, JournalFirst = 0, JournalTotal = 0;
	// AUD-c8d451f: the journal's lines are measured and wrapped again only when its entries, the language, the body
	// font or the width change (journal_panel.gd refreshes on open and on state updates); draws and layouts done.
	int32 JournalDraws = 0, JournalLayouts = 0;
	TSharedPtr<struct FEIJournalLayout> JournalLayout;
	float JournalThumbTop = 0.0f, JournalThumbHeight = 0.0f;  // the scroll bar's thumb (px), 0 when all fits
	// The scroll bar's press area (the bar and the gap beside it) and its minimum thumb; a held thumb follows the
	// pointer while the left button stays down (AUD-226d081: the painted bar did not scroll). Both seats.
	FBox2D JournalTrack = FBox2D(ForceInit);
	float JournalTrackTop = 0.0f, JournalTrackHeight = 0.0f, JournalThumbMin = 0.0f;
	bool bJournalThumbDrag = false;
	float JournalThumbGrab = 0.0f;

	// The corner dials (hud_dial.gd HudDial, ei::hud): the move dial (bottom
	// left: gaits, the Aggressive / Defensive disc) and the clock (bottom
	// right: pause / normal / accelerated, the sky ring by the hour, the quest
	// scroll that pulses after a quest note until it is clicked).
	// The party faces (party_faces.gd PartyFaces, bottom centre): each own
	// member's face (AEIPortraits) in a 56 x 90 cell with its health and
	// stamina bars, the bronze frame round selected members and the film
	// camera over the followed one; a click selects the member, a double
	// click makes the camera follow it.
	// The weapon bar (ui/weapon_bar.gd WeaponBar): the first selected hero's
	// weapon cells right of the move dial, each weapon its inventory figure
	// (the active one higher and brighter); a click on another makes it the
	// active weapon (buttons\battle\weapon.wav); hovering shows its name,
	// damage, actions and range.
	// A click on a dial, a face or the weapon bar is handled here and not
	// passed to the field (true).
	bool ClickHud(float X, float Y);
	// GameHUD.inspect_quest_item: the item's description in a box; read-only.
	void InspectQuestItem(const FString& Item);
	bool IsItemInfoUp() const;
	bool ItemInfoUp() const;
	// ui/action_strip.gd and ui/village_name.gd (EIActionStrip.cpp).
	bool ClickJournal(float X, float Y);
	bool FieldWidgetsVisible() const;
	void DrawActionStrip(class APlayerController* PC, float Scale);
	bool ClickActionStrip(float X, float Y, float Scale);
	// The strip cell under a point (-1 none), Scale the 800 x 600 frame's: what a click arms, what the tip names and
	// what the field cursor treats as interface (AUD-6343c78: it showed a field cursor over the cells).
	int32 StripCellAt(float X, float Y, float Scale) const;
	// The release of a HUD press, every seat's (the host's OnClickEnd, a guest's HUDLeftRelease): the action strip
	// acts on the cell under the release, as action_strip.gd and the original's release handler (AUD-d8ae6e0).
	// True when the press it ends was the strip's.
	bool ReleaseHud(float X, float Y, bool bHasPointer);
	int32 StripHeld = -1;  // the strip cell the held press went down on, -1 when none
	void DrawVillageName(class AEICampaignViewController* PC);  // either seat (CL-363)
	// The field parts under the menus' frozen frames, one rule for every seat (CL-368): the action strip (bField: the
	// field's widgets shown), the village name, the targeting line and the strip's tip, none while the seat's Esc menu,
	// objectives screen or route map is up (SeatMenusOver).
	void DrawUnderMenus(class AEICampaignViewController* PC, bool bField, float Scale);
	void DrawVillageNameAt(const FString& Title, float X, float Y);
	class UTexture2D* StripIcon(const TCHAR* Name);
	// The selected cell's add: its picture's opaque part at 0x40 (ActionStrip._glow).
	class UTexture2D* StripGlow(const TCHAR* Name);
	int32 StripCells(class APlayerController* PC) const;
	UPROPERTY(Transient) TMap<FString, TObjectPtr<class UTexture2D>> StripIcons;
	UPROPERTY(Transient) TMap<FString, TObjectPtr<class UTexture2D>> StripGlows;
	int32 StripShown = 0, StripClicks = 0;
	FString VillageNameShown, VillageNameSeen;
	// Same authored HUD for the bounded authority/replica controller. All data
	// comes from its read model; mutation remains in the ownership facade.
	bool ClickCoopHud(class AEICoopPlayerController* PC, float X, float Y);
	// The weapon bar's and the belt's clicks on either seat (ONE-gear): a weapon cell made active (WeaponUnit: the
	// host's selected unit; a guest's drawn equipment view), a lower belt cell picked or used at once by the seat's
	// SeatUseBelt, a quest item's cell inspected.
	bool ClickGearAt(class AEICampaignViewController* Seat, class AEIUnit* WeaponUnit, float X, float Y, float W, float H);
	int64 CoopFaceAt(class AEICoopPlayerController* PC, float X, float Y, float W, float H) const;
	// The face strip's room in 800 units at a W x H canvas (ei::coophud::faceRoom).
	static float CoopFaceRoom(float W, float H);
	// enemy_bars.gd _engaged over this party's links: whether Unit is fighting the party (CL-340: the host's bars and
	// a guest's view, with its own hero and companions, ask the same rule). Aimed: the seat's aimed target or null.
	static bool EnemyBarFighting(class AEIUnit& Unit, const TArray<class AEIUnit*>& Party, const class AEIUnit* Aimed);
	// ei::enemybars::hostileToParty over these units (CL-651: a guest's aimed unit's half of fighting).
	static bool EnemyBarHostileToParty(const class AEIUnit& Unit, const TArray<class AEIUnit*>& Party);
	// The spell column's picked cell on either seat: the seat's armed spell (SeatArmedSpell), never a belt item's.
	static bool SpellCellPicked(const class AEICampaignViewController* Seat, const FString& Spell);
	// enemy_bars.gd entries(): w.is_enemy(lead, u) and w.is_enemy(u, lead) towards the seat's lead (its first living
	// unit), the host's bars and a guest's view alike (CL-516: the guest's incoming half had been the quick casts'
	// visible-enemy list, which leaves out a fogged or hidden unit).
	static void EnemyBarHostility(const class AEIUnit& Unit, const class AEIUnit* Lead, bool& bPartyEnemyTo, bool& bEnemyToParty);
	// Whether a candidate passes every gate of ei::enemybars::entries but the relationship (dead, hidden, shown, range,
	// owner): the host asks it before the hostility and engagement queries, as Godot gates before its engagement loop
	// (AUD-db942d1: they ran for every unit on the map).
	static bool EnemyBarMayShow(const ei::enemybars::View& View, ei::enemybars::Unit Candidate);
	bool CursorOverHud(float X, float Y, float W, float H) const;
	FString WikiItemAt(float X, float Y, float W, float H) const;
	// keyboard.ini weapon1..4 (WeaponBar.key_select): the first selected
	// hero's weapon in that cell becomes the active one (weapon.wav).
	bool KeySelectWeapon(int32 Cell);
	bool KeySelectWeapon(const struct FEIEquipmentView& Drawn, int32 Cell);
	// The tutorial hints (EITutorial.cpp, ui/tutorial_panel.gd TutorialPanel):
	// the script's "tutorial <id>" asks for a topic's card, which shows at a
	// quiet moment of the field (no menu, conversation, movie or village) for
	// 9 s, fading out, with next.wav: the title, the mouse and keyboard
	// prompt, "?" (the tutorial key: expanded with its tips, kept until
	// closed) and "x" (hide); the move and clock dials' topics outline their
	// dial. Option show_tutorial; each topic shows once (the progress file
	// beside the options file).
	void RequestTutorial(const FString& Id);
	void ShowLastTutorial();
	// TutorialPanel.show_help: the topic `Id` (canonical) becomes the last one and its guide page opens (PAR-9f7fc04).
	void ShowHelp(const FString& Id);
	// The pad's "Hide hint" (PadField: hud._tutorial.visible): the card shown, and its "x".
	bool TutorialHintShown() const { return TutorialCard.bIsValid; }
	void HideTutorialHint();
	void TickTutorial(float Dt, bool bUsable);
	void DrawTutorial(float Scale, const FBox2D* GuestFaceCue = nullptr);
	void ResetGuestTutorialContext();
	void ClearTutorialPaint();
	bool ClickTutorial(float X, float Y);
	ei::tutorial::Hints Tutorial;
	// TutorialContext: the party's actions and fights, sampled every 0.25 s
	// while the field shows (the topics done, the fight's hold, zt7).
	ei::tutorial::Context TutorialObserver;
	float TutorialSampleTime = 0.0f;
	void SampleTutorial(float Dt);
	int32 TutorialSamples = 0, TutorialActed = 0, TutorialFightCloses = 0, TutorialActCloses = 0, TutorialCombatSamples = 0;
	FString TutorialActedLog;  // smoke: the topics marked done, in order
	FString TutorialHealSpell;  // the context's healing spell (zt7's cue)
	FBox2D TutorialCue = FBox2D(ForceInit);  // the cue drawn last (smoke)
	FBox2D CoopTutorialFaceCue = FBox2D(ForceInit);
	int32 TutorialBookTips = 0;
	FString TutorialBookTip;  // the book's tip as last shown (smoke)
	int32 TutorialRequests = 0, TutorialCues = 0;
	bool bTutorialUsable = false;  // the field shows (the card hides, kept, otherwise)
	FBox2D TutorialCard = FBox2D(ForceInit), TutorialHelp = FBox2D(ForceInit), TutorialClose = FBox2D(ForceInit);
	// The guide (EIGuide.h): the card's Guide button and the HUD's book open
	// it (TutorialPanel.open_guide: the current or last topic, else the recent hints).
	FBox2D TutorialGuideButton = FBox2D(ForceInit), TutorialBook = FBox2D(ForceInit);
	TSharedPtr<class SEIGuide> Guide;
	void OpenGuide(const FString& Key = FString());
	bool IsGuideUp() const;
	int32 GuideOpens = 0;
	// The card's text (Slate draws the interface font; Canvas the plate under it).
	TSharedPtr<class SEITutorialText> TutorialText;
	void ReleaseTutorialText();
	int32 WeaponKeys = 0;
	int32 WeaponCells = 0, WeaponTiles = 0, WeaponActive = -1, WeaponClicks = 0;
	FString WeaponTip;  // the hovered weapon's tooltip lines
	// The belt (ui/belt_strip.gd BeltStrip): left of the clock, the first
	// selected hero's quick items (bottom row, from the right) and the party's
	// quest items (top row), each its inventory figure; hovering a filled
	// cell shows the item's name, a click on one is taken from the field.
	// Using a potion or wand and inspecting a quest item wait for the spells.
	TArray<FString> BeltItems;  // the eight cells drawn last ("" empty)
	TSharedPtr<class SEIMessageBox> ItemInfoBox;
	FString ItemInfoItem;  // the quest item ItemInfoBox shows
	TStrongObjectPtr<UTexture2D> ItemInfoSheet;
	int32 BeltFilled = 0, BeltTiles = 0, BeltClicks = 0;
	int32 BeltPicked = INDEX_NONE;  // GitHub #317: the cell drawn picked
	int32 BeltInspected = INDEX_NONE;  // the quest item cell drawn picked while its information is open
	// belt_strip.gd inspected_quest_item: the quest item whose information box is up (empty: none).
	FString InspectedQuestItem() const;
	FString BeltTip;
	// The spell column (ui/spell_slots.gd SpellSlots, ei::hud::spellCell): the
	// first selected hero's first eight spells in 40-point cells against the
	// right edge above the clock, each its textures.res "spell%04d" picture
	// (the prototype's texture_type, flipped as the remake's icon()); one the
	// hero cannot use at 0.4, the picked one grown by 15 % with 0x40 added
	// over its picture; the spell's installed runes as glyphs over the top of
	// its picture. Hover: its rows with the key, and why not for an unusable
	// one; a press picks it, a double click casts it at once (AEIPlayerController::UseSpell).
	TArray<FString> SpellCells;  // the cells drawn last
	TArray<FString, TInlineAllocator<8>> SpellShortcutLabels;
	int32 SpellTiles = 0, SpellGlows = 0, SpellCellClicks = 0, SpellDimmed = 0, SpellRunes = 0;
	FString SpellTip;
	int32 FacesDrawn = 0, FaceTiles = 0, FaceClicks = 0, FaceFollows = 0;
#if !UE_BUILD_SHIPPING
	float FaceHealthLimit = 0.f, FaceManaLimit = 0.f;
#endif
	int32 FaceOwn = 0;  // FaceUnits before the other players' heroes (PartyFaces' read-only cells)
	// The strip drawn last (ei::hud::faceStrip, a guest's layout too: ONE-c51fa46): a cell, the cell under a point.
	ei::hud::Rect FaceCellAt(int32 I) const;
	int32 HostFaceAt(float W, float H, float X, float Y) const;
	void DrawNotify();
	double NotifyAt = -1.0;  // real seconds of the last Notify
	ei::hud::DialState MoveDial, ClockDial;
	float DialSize = 0.0f;
	int32 DialTris = 0, DialClicks = 0;
	FString DialTip;  // the hovered part's tip (texts.res "tip <id>")
	void ClearQuestPulse() { ClockDial.pulse = false; }
	// The message log (ui/message_log.gd MessageLog, ei::hud::MessageLog): top
	// centre, the field's messages or the collected items (the party's money
	// and bag, built once a zone or a load starts) in the dialog box's font
	// (Times New Roman 15 px at 600 high), with the Messages / Collected items
	// tabs, the Open / Close spot that slides it up, and the dialog box's
	// scroll bar when the text overflows. L / K (keyMode) and the buttons
	// play buttons\battle\sling.wav when it slides, click.wav for a button.
	// The window and its mode last across zones and loads.
	void KeyLog(int32 Mode);
	bool CanShowGuestLog(const class AEICoopPlayerController* PC) const;
	void ResetGuestLog();
	bool IsFieldLogShown() const;
	float FieldLogBottom(float ViewWidth, float ViewHeight) const;
	const TArray<FString>& CollectedItemLines() const { return Listing; }
	void RebuildListing();
	const ei::hud::MessageLog& MessageLog() const { return Log; }
	int32 LogClicks = 0, LogLines[2] = {0, 0}, LogFontPx = 0;
	float LogLineHeight = 0.0f;  // pixels
	FString LogTip, LogFont;  // the hovered button's tip; the text's font file
	// The minimap (ui/minimap.gd Minimap, ei::hud::Minimap): top right, the
	// zone's map.txt picture centred on the camera's look-at point, north up,
	// unzoomed round a zoomed 16-gon, with the markers (listed units: green
	// selected, red hostile to the party's side, else yellow; pink quest
	// lights; yellow exits), the bronze ring and frame, the camera's heading
	// arrow and the N / + / - buttons. A click on the picture moves the
	// camera there (it stops following); + / - held zoom (click.wav); N and
	// key N turn the camera north (click.wav); the Open / Close spot and key
	// M slide it right off the screen (sling.wav). Open / closed and the zoom
	// last across zones (the camera is not in the port's saves yet). A zone
	// without a picture shows none of it.
	void ToggleMinimap();
	void MinimapNorth();
	ei::hud::Minimap& MinimapPanel() { return MapPanel; }
	const ei::hud::Minimap& MinimapState() const { return MapPanel; }
	// A load's saved minimap zoom, used when the new level's minimap opens.
	static void LoadMinimapZoom(float Zoom) { SavedMap.zoom = Zoom; }
	int32 MapTris = 0, MapMarks = 0, MapUnits = 0, MapClicks = 0, MapGotos = 0, MapExits = 0, MapQuestLights = 0, MapHostile = 0, MapBodies = 0;
	int32 MapFeeds = 0;  // AUD-fdad8cb: marker feeds gathered (none while the panel is closed)
	FString MapTip, MapTexture;  // the hovered button's tip; the picture's name ("" none)
	FLinearColor MapMarkColors[4];
	float MapHeading = 0.0f;
	// The unit panel (ui/unit_panel.gd UnitPanel, ei::hud::UnitPanel; EIUnitPanel.cpp):
	// top left, the unit under the cursor, else the first selected one: its
	// figure (AEIPortraits::PanelFigure), name, health and stamina bars and
	// height ruler (general view) or its hit locations (parts view), the view
	// tabs and the Open / Close spot that slides it left. The tabs and keys
	// , . / ' (keyboard.ini w_info1..4) switch views; opening or closing
	// plays buttons\battle\sling.wav. The attributes and spell effects views
	// show the tabs and the frame only (not ported yet).
	void KeyPanel(int32 View);
	// UnitPanel.examine (the gamepad's examined unit): shown instead of the
	// hovered or selected one while it lives; null clears it.
	void ExamineUnit(class AEIUnit* Unit);
	class AEIUnit* ExaminedUnit() const { return Examined.Get(); }
	// unit_panel.gd _pick's hover gate on every seat: the pointer's unit counts with no interface under the pointer
	// (gui_get_hovered_control) and the mouse not ignored for the pad (ignore_hover, AUD-d83bb06).
	bool PanelReadsHover(const class AEICampaignViewController* Seat) const;
	// A spell's textures.res picture for the pad wheel (SpellSlots.icon).
	class UTexture2D* WheelSpellIcon(int32 Texture) { return SpellIcon(Texture, false); }
	// PadPrompts' marker over the pad's soft target (EIGamepadTarget.cpp).
	void DrawPadMarker(APlayerController* PC);
	void CyclePadPanelView(int32 Step);
	void DrawPadMarkerAt(APlayerController* PC, const FVector& Feet, const FVector& Head, const FString& Name, int32 Cursor, bool bUnit);
	// The bar's anchor over a body standing at Base: its rendered head's top, else the authored height; the pad's
	// mark takes it too (AUD-f04611e).
	static FVector EnemyBarTop(FVector Base, const class UEIFigureComponent& Figure, bool* bOutBounds = nullptr, bool* bOutHead = nullptr);
	// WorldLabels (L3 held): the labels drawn last (smoke).
	void DrawPadWorldLabels(APlayerController* PC);
	TArray<FString> WorldLabelTexts;
	int32 PadMarkersDrawn = 0;
	const ei::hud::UnitPanel& UnitPanelState() const { return Panel; }
	int64 CoopPanelSubjectForDiagnostics() const { return CoopPanelEntity; }
	int32 PanelClicks = 0, PanelKeys = 0, PanelTris = 0;
	int32 PanelTabSounds = 0;  // GitHub #226: view tab clicks that played battle\click.wav (smoke)
	int32 OverheadBarsDrawn = 0;
	FString PanelName, PanelTip;  // the shown unit's name, the hovered tab's tip
	TArray<FString> PanelTexts;   // the texts drawn last (smoke)
	// Option character_buff_icons: the general view's icons and seconds drawn last.
	int32 PanelBuffIcons = 0;
	TArray<FString> PanelBuffSeconds;
	// ReviveOverlay's label and bars drawn last; the most bars at once.
	FString ReviveLabel;
	int32 ReviveBars = 0, ReviveBarsMax = 0;
	TArray<FString> PanelAttributes;  // the attributes view's lines when last shown (smoke)

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	void DrawSelectionFrame(const FVector2D& A,const FVector2D& B);
    void DrawCoopHUD(class AEICoopPlayerController* PC);
	void DrawCoopGear(class AEICoopPlayerController* PC, float Scale);
	// The weapon bar, the belt and their tips on every seat (CL-518): the seat's equipment view (EIEquipmentView::Read,
	// whose Ready is the one hero rule) and its pointer. Before, the host restated Ready for the bar and read the
	// belt apart; a guest returned after the weapon tip.
	void DrawGear(const struct FEIEquipmentView& Equipment, bool bPointer, float MX, float MY, float Scale);
	// A guest's dials, minimap, purse and journal (EICoopGuestHud.cpp).
	void DrawCoopGuestField(class AEICoopPlayerController* PC);
	// GameHUD's frame on every seat (CL-524): the field's widgets and their order, one list. A seat gives what it
	// draws over its own units (the selection frame, the flying numbers, the panel, the faces, the dials, log and
	// minimap, the bar and belt, the lever tip and the pointer); the rest are the seats' shared widgets. Before,
	// DrawHUD and DrawCoopHUD each listed the widgets, so a new one could reach one seat only.
	struct FFieldFrameSeat
	{
		class AEICampaignViewController* Seat = nullptr;
		bool bBox = false;
		FVector2D BoxA = FVector2D::ZeroVector, BoxB = FVector2D::ZeroVector;
		bool bPointer = false;  // the field tip's pointer, off the HUD
		float MX = 0.0f, MY = 0.0f;
		TFunction<void()> Numbers, Panel, Faces, Dials, Gear;
		TFunction<bool(TArray<FString>&)> LeverTip;
		const FBox2D* TutorialFaceCue = nullptr;
	};
	void DrawFieldFrame(const FFieldFrameSeat& Frame);
	// GameHUD's input, one routing for every seat (CL-532): the journal, the tutorial card, the action strip, the
	// minimap, the unit panel, the log, a face, the spell column, the gear and the dials. A seat gives only its
	// primitives: whether its log and its panel's detail tabs show, its face under a point, its gear and dial clicks.
	struct FFieldClickSeat
	{
		class AEICampaignViewController* Seat = nullptr;
		bool bTutorial = true, bLog = true, bPanelDetails = true;
		TFunction<bool(float X, float Y, uint64& Unit, AActor*& Body, bool& bOwn)> FaceAt;
		TFunction<bool(float X, float Y)> Gear, Dial;
	};
	bool ClickFieldHud(const FFieldClickSeat& Click, float X, float Y, float W, float H);
	bool ClickFieldDial(float X, float Y, float W, float H);
	bool ClickCoopGuestField(class AEICoopPlayerController* PC, float X, float Y, float W, float H);
	FString MapZoneShown;
	void DrawCoopPanel(class AEICoopPlayerController* PC);
	// UnitPanel._draw's mark on the hovered tab, both seats.
	void DrawPanelTabMark(ei::hud::PanelTab Hover, float Off, float K);
	// _draw_buff_icons, both seats: the effects' icons down the top right with their seconds left.
	void DrawPanelBuffIcons(const TArray<struct FEICoopPanelEffect>& Effects, float Off, float K);
	void DrawCoopFaces(class AEICoopPlayerController* PC);
	TArray<int64> CoopFaceEntities;
	int64 CoopPanelEntity = 0;
	void DrawFlyingNumbers(class APlayerController* PC);
	void DrawFlyingNumbersAt(class APlayerController* PC, const AActor* Subject,
		class UEIFigureComponent* Figure, FVector Head, bool bParty, TArray<FEIFlyingNumber>& Numbers);
	void DrawReplicaFlyingNumbers(class AEICoopPlayerController* PC);
	void DrawShadowText(const FString& Text, const FLinearColor& Color, float X, float Y, class UFont* Font, float Scale);
	void DrawJournal(class UFont* Font, float Scale);
	void DrawDials(class AEIPlayerController* PC, class UFont* Font, float Scale);
	// The dials from the selection's gaits and aggression and the clock's sector.
	void PaintDials(const std::vector<int>& Gaits, const std::vector<int>& Aggression, int32 Clock, bool bCursor, float MX, float MY, float Scale);
	// Textured triangles on Texture (the battle00 atlas when null).
	void DrawTris(const std::vector<ei::hud::Tri>& Tris, class UTexture2D* Texture = nullptr, float Opacity = 1.0f);
	void UpdateEnemyBars(float DeltaSeconds);
	void DrawEnemyBars(APlayerController* PC);
	void UpdateReplicaEnemyBars(class AEICoopSessionPlayerController& PC, const struct FEICoopGuestView& Guest, float DeltaSeconds);
	void EnemyBarSmoke(float DeltaSeconds);
	TSharedPtr<struct FEIEnemyBarProbe> EnemyBarProbe;
	ei::enemybars::Unit EnemyBarActor(AActor& Subject);
	// Whether a bar anchored there would be drawn on this seat's screen (drawable's front and clip rule), for the cap's
	// count (AUD-5a5df2f). True without a player view to test against.
	bool EnemyBarInView(const FVector& Top) const;
	ei::enemybars::Unit EnemyBarUnit(class AEIUnit* Unit);
	ei::enemybars::Unit EnemyBarReplica(class AEICoopReplica& Replica, const ei::unitview::Record& View);
	struct FEnemyBarActor { TWeakObjectPtr<AActor> Subject; uint64 Identity = 0; };
	struct FEnemyBarPaint {
		double Alpha = 0, Fraction = 0, Top = 0;
		ei::enemybars::Geometry Geometry;
		FString HeadMode;
	};
	ei::enemybars::State EnemyBarState;
	TMap<uint32, FEnemyBarActor> EnemyBarActors;
	TMap<uint32, FEnemyBarPaint> EnemyBarPaints;
	uint64 EnemyBarIdentity = 0;
	bool bEnemyBarsActive = false;
	void DrawMinimap(class AEIPlayerController* PC, float Scale);
	// The panel round the camera's look-at point; Feed lists the markers.
	// Minimap._draw_marks' units on every seat (ONE-minimap): the shown, living bodies the fog lists, with the quest
	// lights' points. Party and Red are the seat's (a unit of its own party, PAR-9cdabe9; is_enemy towards its own
	// hero); Unsettled hides
	// a body whose first fog pass is still due (the host's).
	// Bodies: the seat's own LMP bodies (Player: the seat's player, SeatLocalPlayer), the original's multiplayer list
	// (AUD-33ac017).
	friend class FEIMinimapPartyGreenTest;
	// PAR-9cdabe9: the host seat's party test for the minimap: a unit this seat's player commands.
	static bool MinimapPartyMember(const class AEIUnit* Unit, int64 Player);
	static void MinimapFeed(UWorld& World, const FVector& At, bool bFog, TFunctionRef<bool(const AActor&)> Unsettled,
		TFunctionRef<bool(const AActor&)> Party, TFunctionRef<bool(const AActor&)> Red, int64 Player,
		std::vector<ei::hud::MapUnit>& Units, std::vector<ei::Vec2>& Quest, std::vector<ei::Vec2>& Bodies);
	void PaintMinimap(class APlayerController* PC, const class AEICameraPawn* Cam, TFunctionRef<void(const FVector&, std::vector<ei::hud::MapUnit>&, std::vector<ei::Vec2>&, std::vector<ei::Vec2>&)> Feed, bool bCursor, float MX, float MY, float Scale);
	class AEICameraPawn* ViewCamera() const;
	bool ClickMinimap(float X, float Y, float W, float H);
	friend class FEICoopOnePanelLinesTest;  // CursedLands.Coop.Architecture.OnePanelLines (CL-514)
	friend class FEIPanelExperienceTest;  // CursedLands.Coop.Panel.NetworkExperienceRow (AUD-e6c8893)
	friend class FEIPanelHeroLevelTest;  // CursedLands.Coop.Panel.ConsiderHeroLevel (PAR-7d9c4ba)
	friend class FEIPanelMoveKindTest;  // CursedLands.Coop.Panel.SpeedMoveKind (PAR-f3da802)
	friend class FEIEnemyBarIdReuseTest;  // CursedLands.Campaign.Hud.EnemyBarIdReuse (AUD-e8320de)
	friend class FEIMinimapDirectCentreTest;  // CursedLands.Campaign.Hud.MinimapDirectCentre (AUD-1310cf7)
	friend class FEIJournalScrollbarTest;  // CursedLands.Campaign.Hud.JournalScrollbar (AUD-226d081)
	friend class FEILogPortraitClickTest;  // CursedLands.Campaign.Hud.LogTabsReachablePortrait (AUD-1e10b08)
	void DrawUnitPanel(class AEIPlayerController* PC);
	using FPanelLinePainter = TFunctionRef<void(const ei::hud::Rect&, const FString&, FLinearColor, bool, bool)>;
	void DrawPanelDetails(const struct FEICoopPanelDetails& Details, bool bParty, bool bCompare,
		class UEIGameDataSubsystem& Data, float K, const FPanelLinePainter& Text);
	// The panel's own lines on every seat (CL-514): the name, the parts view's labels (the text table's line, else the
	// key's own word) and the health (shown_hp, rounded) and stamina numbers. A seat supplies its unit's facts: the
	// host its unit, a guest the unit's view. Before, a guest truncated the health (12.6 showed 12, 13 on the host)
	// and drew no part label the table lacked.
	struct FPanelLines
	{
		FString Name;
		bool bParts = false;  // the unit has a body to label
		int32 PartType[6] = {}, PartState[6] = {};
		bool PartLost[6] = {};
		float Health = 0.0f, Stamina = 0.0f;
		bool bParty = false;
	};
	void DrawPanelLines(const FPanelLines& Lines, class UEIGameDataSubsystem* Data, const FPanelLinePainter& Text);
	// UnitPanel._draw on every seat (CL-514): the strip, the figure, the tabs, bars and parts, the tab tips, the lines,
	// the details and the general view's effect icons. A seat gives its pick's facts: the host its unit and the
	// details it builds for a guest (EIBuildPanelDetails), a guest the unit's view and the host's details. Before, each
	// seat drew its own panel: a guest's effects view never marked more than six effects and its icons stopped at
	// six, and the host's tab tip hung above the pointer.
	struct FPanelSeat
	{
		bool bPresent = false;  // a unit picked, with a body to show
		ei::hud::PanelUnit Unit;  // the tabs, bars, ruler and parts (its effects are the details')
		FPanelLines Lines;
		const struct FEICoopPanelDetails* Details = nullptr;  // the details views' and the icons' facts (null: none here)
		bool bDetailsSupported = true;  // a co-op session without them masks the details tabs
		bool bCompare = false;  // Game.my_units() is not empty: the consider line
		bool bPointer = false;
		float MX = 0.0f, MY = 0.0f;
		TFunction<class UMaterialInstanceDynamic*(class AEIPortraits&, float K, float Shade)> Figure;  // null: none
	};
	void DrawPanel(const FPanelSeat& Seat);
	// UnitPanel._process in real time: the slide, and true when the 0.1 s pick is due.
	bool PanelTick();
	// The panel in view on a details view, or on the general view with the effect icons (character_buff_icons).
	bool PanelWantsDetails() const;
	// Remake option "revive" (ReviveOverlay, EIRevive.cpp): the progress bars
	// over the units at the work and "Help <name> up" by the pointer.
	void DrawReviveOverlay(APlayerController* PC);
	// A text for the panel's Slate text layer this frame (viewport pixels;
	// a shadow of `Shadow` px, none at 0).
	void DrawTargetingLine(class APlayerController* Controller);
	void ActionStripTip(class APlayerController* PC);
	// GameData.tip_key: the action's key after the tip's first line.
	FString TipWithKey(const FString& Tip, const TCHAR* Action) const;
	// message_log.gd _get_tooltip: a log button's tip; the Messages and Collected items tabs name the keys bound to
	// w_text1 / w_text2 now (AUD-1beaee0).
	FString LogButtonTip(ei::hud::LogButton Button, const FString& Tip) const;
	// UnitPanel._get_tooltip: a tab's tip (texts.res tip 10100..10104) with its view's bound key (w_info1..4), both seats.
	FString PanelTabTip(ei::hud::PanelTab Tab) const;
	FString TargetingLine;
	FBox2D JournalClose = FBox2D(ForceInit);
	FBox2D JournalPanel = FBox2D(ForceInit);  // the drawn panel; a PanelContainer stops the clicks on it
	// JournalPanel: a quest's block links to its wiki page.
	struct FJournalLink {FBox2D Box;FString Key;};
	TArray<FJournalLink> JournalLinks;
	void ShowPanelTip(const FString& Text, const FVector2f& Pointer, const FVector2f& View);
	FString TipAnchored;
	FVector2f TipAnchor = FVector2f::ZeroVector;
	void AddPanelText(const FString& Text, const FLinearColor& Color, const FVector2f& At, const FSlateFontInfo& Font, float Shadow);
	bool ClickPanel(float X, float Y, float W, float H);
	// FlyingHP's "numbers" picture.
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> NumbersPicture;
	bool NumbersTried = false;
	int32 FlyingUnanchored = 0;  // AUD-e76d8fc: numbers left undrawn for want of a drawn anchor part
	ei::hud::UnitPanel Panel;
	TWeakObjectPtr<class AEIUnit> PanelUnit, Examined;
	float PanelPickLeft = 0.0f;
	// The panel's texts in the Times composite font: a Slate widget over the
	// viewport (canvas text does not draw a composite font), refilled each frame.
	TSharedPtr<class SEIPanelText> PanelText;
	void ReleasePanelText();
	void BeginPanelText();
	void ClearPanelText();
	bool MinimapShown() const { return MapPicture != nullptr; }
	ei::hud::Minimap MapPanel;
	static ei::hud::Minimap SavedMap;  // open / closed and the zoom across zones
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> MapPicture;
	bool bMapPictureTried = false;
	ei::Vec2 MapSize, MapView{0.0f, 1.0f};
	TWeakObjectPtr<class AEIMapActor> MapActor;
	double MapClock = -1.0;
	void DrawPartyFaceCell(const class AEICampaignViewController& Seat, class AEIPortraits* Stage, AActor* Subject,
		const ei::unitview::Record& View, const ei::hud::Layout& L, const ei::hud::Rect& Cell,
		bool bOwn, bool bSelected, bool bFollowed, std::vector<ei::hud::Tri>& Parts);
	void DrawFaces(class AEIPlayerController* PC);
	class AEIUnit* SelectedWeaponUnit() const;
	void CaptureWeaponBar(class AEIUnit* Unit);
	void CaptureEquipmentView(const struct FEIEquipmentView& View);
	void DrawWeaponCells();
	void DrawBeltCells();
	TSharedPtr<struct FEIEquipmentView> EquipmentShown;
	bool SelectDrawnWeapon(class AEIUnit* Unit, int32 Cell);
	void DrawSpells(class APlayerController* Controller, float Scale);
	// "spell%04d" (bGlow: its alpha as the picked cell's added 0x40), loaded once.
	class UTexture2D* SpellIcon(int32 Texture, bool bGlow);
	// AUD-adde770: a spell's icon texture (its prototype's texture_type, -1 none), parsed once per spell while the
	// database, the campaign and the mounted mods stay the same (the spell bar asked every slot every frame).
	int32 SpellTexture(class UEIGameDataSubsystem& Data, const FString& Spell);
	TMap<FString, int32> SpellTextures;
	const void* SpellTexturesDb = nullptr;
	uint64 SpellTexturesMods = 0;
	FString SpellTexturesCampaign;
	int32 SpellTextureParses = 0;
	// SpellSlots.rune_icons: modifier index 0..27's glyph in the "modifiers2"
	// atlas (UV0 / UV1 for a flipped tile), another index's own
	// "modifier%04d"; null when missing. Loaded once.
	class UTexture2D* RuneIcon(int32 Index, FVector2D& UV0, FVector2D& UV1);
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> RuneAtlas;
	FVector2D RuneAtlasSize = FVector2D::ZeroVector;
	bool bRuneAtlasTried = false;
	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<class UTexture2D>> RuneIcons;
	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<class UTexture2D>> SpellIcons;
	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<class UTexture2D>> SpellGlowIcons;
	int32 LastBeltCell = -1;
	double LastBeltClickTime = 0.0;
	unsigned BeltMask() const;
	// BeltStrip._process and the weapon bar's and belt's _get_tooltip, both seats: the hero's first four quick
	// items and the party's first four quest items; the tip over a weapon cell or a belt cell (its bound key).
	void FillBeltItems(const TArray<FString>& Quick, bool bOwnHero);
	void WeaponTipAt(int32 Hover, float MX, float Scale);
	void BeltTipAt(int32 Hover, float MX, float Scale);
	TWeakObjectPtr<class AEIUnit> WeaponUnit;
	// The hovered dial part's or weapon's tip, drawn after everything else
	// (over the text lines), centred on the mouse's x with its bottom at Bottom.
	TArray<FString> TipLines;
	float TipX = 0.0f, TipBottom = 0.0f;
	void DrawTip(class UFont* Font, float Scale);
	bool TipDelayElapsed();
	// Game.world_tooltip and TipLayer, both seats: with no other tip, the lever under the pointer that asks for
	// more skill, below the pointer; every tip waits for the tip delay.
	void DrawFieldTip(UFont* Font, float Scale, float MX, float MY, TFunctionRef<bool(TArray<FString>&)> LeverTip);
	bool bTipBelow = false;  // TipBottom is the tip's top (under the top-centre log)
	void LoadAtlas();
	void DrawLog(APlayerController* PC, float Scale);
	void HideLog();
	bool ClickLog(float X, float Y, float W, float H);
	ei::hud::MessageLog Log;
	static ei::hud::MessageLog SavedLog;  // the window and mode across zones (UI manager)
	struct FLogLine
	{
		FString Text;
		FLinearColor Color;
	};
	TArray<FLogLine> LogWrapped[2];
	FString LogWrapKey[2];
	// The messages' lines are kept by appending (EIFieldLogWrap, AUD-d318e9e): each retained message's line count and
	// MessagesAdded at the last wrap. LogWrapRevision counts each page's changes, so the shown copy follows only those.
	TArray<int32> LogMessageLines;
	int32 LogWrappedAdded = 0;
	int32 LogWrapRevision[2] = {0, 0};
	TArray<FString> Listing;  // the collected items' lines
	int32 ListingBuilds = 0, ListingRevision = -1, ListingMoney = -1;
	double LogClock = -1.0;
	TSharedPtr<class SEILogText> LogText;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> ScrollTexture;
	bool bScrollTextureTried = false;
	TArray<FString> WeaponItems;  // the cells drawn last
	TArray<FGuid> DrawnWeaponInstances;
	float WeaponHeight = 0.0f;    // the screen height they were drawn for
	TArray<TWeakObjectPtr<class AEIUnit>> FaceUnits;  // the cells drawn last
	std::vector<ei::hud::Rect> FaceCells;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> DialTexture;
	bool bDialTextureTried = false;
	double DialClock = -1.0;
	int32 SeenQuestNotes = 0;
	TArray<FString> Wrap(const FString& Text, class UFont* Font, float Scale, float Width) const;
	// The text's size in pixels at that scale.
	FVector2D Measure(const FString& Text, float Scale) const;
	bool bJournal = false;
	float FpsShown = 0.0f;  // the FPS counter's smoothed rate (option show_fps)
	double TipPressSeen = 0.0;  // the last global press taken (EITip::NotePress)
	TArray<FString> TipShown;  // the tip whose delay runs (option tooltip_time)
	double TipSince = 0.0;
	int32 JournalVisible = 0;
};
