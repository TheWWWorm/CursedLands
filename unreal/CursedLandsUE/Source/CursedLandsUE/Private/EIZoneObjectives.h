#pragma once

#include "CoreMinimal.h"
#include "EIFormats_hud.h"
#include "EITipPaint.h"
#include "EITutorial.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"

struct FEIFrozenFrame;
class UTexture2D;
class UWorld;

// The zone objectives screen (ui/zone_objectives.gd ZoneObjectives) over the
// frozen, greyed frame, in the 800 x 600 frame fitted to the window: the
// quests panel (five rows of the zone's q.<zone>.<quest> != 0, sorted, the
// done / failed cross icons, the selection bar, a scroll bar), the selected
// quest's description (its text, the experience and money, the objectives
// with a state; scrolling), the zone's picture (#maps' objectives texture)
// with the entrances (triangles pointing in from the nearest edge, the
// selected one larger and pulsing, unreachable ones red) and the quest's
// areas (red pulsing crosses), and the zone's title and text. Travel (from a
// map piece): the check (when an entrance can be reached; tutorial\ok.wav)
// travels by the selected entrance, the cross goes back (messbox\cancel.wav).
// Field (TAB in a game zone) and village (TAB in a village: the zones with
// open quests, the arrows step through them): only the close button. Rows
// objectives\select.wav, entrances objectives\enter.wav; Up / Down / PgUp
// / PgDn, Enter, Esc, the wheel; tips 80100..80201.
class SEIZoneObjectives : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIZoneObjectives) {}
	SLATE_END_ARGS()

	enum class EMode : uint8 { Travel, Field, Village };
	// AUD-e3165cb: the key that opened the page closes it: the quests action ("obj", Tab by default), and in a direct
	// view also its own quests key ("direct_quests", Q), as the player bound them (the page closed on Tab and Q only).
	static bool QuestsKeyCloses(const FKey& Key, bool bDirect, const TArray<FKey>& Quests, const TArray<FKey>& DirectQuests)
	{
		return Quests.Contains(Key) || (bDirect && DirectQuests.Contains(Key));
	}
	struct FOption
	{
		int32 Entrance = 1;
		float Hours = 0.0f;
	};

	void Construct(const FArguments& InArgs);
	void Setup(UWorld* InWorld);
	static void OpenForSeat(APlayerController* PC, const FString& CurrentZone, bool bVillage,
		TSharedPtr<SEIZoneObjectives>& Screen, TSharedPtr<FEIFrozenFrame>& Backdrop, bool& bPending);
	// TravelMap.open_objectives (travel_map.gd:907, every peer; CL-366): an explored piece's page over the frozen,
	// greyed route map with the zone's offered entrances; the map is covered while it is up and shown again on the
	// cross. Only the leader travels (zone_objectives.gd leader). The page opens only for the pick still waiting
	// while its map is open (AUD-e7a3ebb). RecordChoice is optional diagnostic logging.
	static void OpenTravelForSeat(APlayerController* PC, class AEITravelMap* Map, const FString& Zone,
		TFunction<void(const FString& Zone, int32 Entrance, float Hours)> RecordChoice,
		TSharedPtr<SEIZoneObjectives>& Screen, TSharedPtr<FEIFrozenFrame>& Backdrop, bool& bPending);
	static bool TravelPageWanted(const FEIFrozenFrame* Captured, const TSharedPtr<FEIFrozenFrame>& Backdrop, bool bPending,
		const class AEITravelMap* Map);
	// Travel: Options are the zone's offered entrances. Village: Zones to browse.
	void Open(EMode InMode, const FString& InZone, const TArray<FOption>& InOptions, const TArray<FString>& InZones, TSharedPtr<FEIFrozenFrame> InFrame);
	// A map or world being removed also owns a page whose capture is still pending.
	void Close(bool bCancelPending = false);
	void TakeFrame(UObject* Owner, TSharedPtr<FEIFrozenFrame>& Backdrop, bool& bPending);
	bool IsUp() const { return bUp; }
	FString WikiContext() const;
	TFunction<void(const FString& Zone, int32 Entrance, float Hours)> OnConfirm;
	TFunction<void()> OnBack;
	// Close lets go of the frozen frame behind the screen and calls this once, so the seat that opened it lets go of
	// its copy too (AUD-f0d2cbd: before, a 4K frame and its two textures stayed until the next opening).
	TFunction<void()> OnReleased;
	// zone_objectives.gd leader: a guest's travel screen shows the objectives without the travel button.
	bool bMayConfirm = true;
	// AUD-026302e: a seat's own answer for zone ZoneId's exit Index (from 0), else unset. Without one the entrance
	// asks travel's rule, EILmp::ExitOpen (the LMP variable mapping and the LiA Portal cellar return). A guest seat
	// answers its own zone from the host's replicated OpenExits.
	TFunction<TOptional<bool>(const FString& ZoneId, int32 Index)> ExitOpenRule;

	// What it shows (smoke checks).
	EMode Mode = EMode::Travel;
	FString Zone, Title;
	bool HasPicture() const { return Pic.IsValid(); }
	TArray<FString> Quests, Zones;
	int32 Sel = -1, Top = 0, ZoneIndex = 0, EntranceSel = -1, Opens = 0;
	std::vector<ei::objectives::Entrance> Entrances;
	std::vector<ei::Vec2> Areas;
	std::vector<ei::objectives::Line> Desc;
	// The selected quest's objective states the description was built from (AUD-d866fb5: a co-op guest's states arrive
	// while the page is open; the row showed the new state, the description the old one until reselected).
	std::map<int, float> DescStates;
	TArray<FString> ZoneLines;
	// The 800-space point of a control (smoke clicks): 0 check / close, 1 cross, 2 + n entrance n's.
	FVector2f ControlPoint(int32 Control) const;
	void ClickAt(const FVector2f& P800);
	void SelectRow(int32 Index);
	static FString LastRow;
	// ZoneObjectives.screen_tutorial: quest_global_map (travel) or
	// quest_mission, on a first visit; the tutorial key forces it.
	mutable FEIScreenHint Hint;

	virtual void Tick(const FGeometry& G, const double CurrentTime, const float DeltaTime) override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(800.0, 600.0); }
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonUp(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseWheel(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;
	// Smoke runs: the pointer rests at an 800 x 600 point; the tip it shows.
	void RestPointer(const FVector2f& P) { Pointer = P; }
	// AUD-cfce864: the description and the zone text are wrapped and measured once per text and font size (Godot's
	// retained rich text, replaced on a selection or zone change), not on every paint; a paint draws the rows inside
	// their boxes only. The layouts done, and the description text elements submitted.
	mutable int32 TextLayouts = 0, DescTextDraws = 0;
	const FString& ShownTip() const { return Tip.Shown; }

private:
	TWeakObjectPtr<UWorld> World;
	// The selected quest's objective states now (empty without a selection).
	std::map<int, float> SelectedStates() const;
	TSharedPtr<FEIFrozenFrame> Frame;
	TArray<FOption> Options;
	FSlateBrush GreyBrush, SaveloadBrush, CrossBrush, ScrollBrush, PicBrush;
	TStrongObjectPtr<UTexture2D> Saveload, Cross, Scroll, Pic;
	bool bUp = false;
	friend class FEICoopOneRouteMapTest;  // a page held up without the game's data
	friend class FEICoopOneTravelObjectivesTest;
	friend class FEIObjectivesFrameReleaseTest;  // AUD-f0d2cbd
	friend class FEIObjectivesHoldResetTest;  // AUD-b74cfab
	friend class FEIObjectivesTextLayoutTest;  // AUD-cfce864
	ei::objectives::Picture PicRect;
	int32 SectorsX = 1, SectorsY = 1;
	float Clock = 0.0f;
	FVector2f Pointer = FVector2f(-1.0f, -1.0f);
	mutable EITip::FState Tip;  // the hovered control's tip (TipLayer)
	mutable ei::hud::ScrollBar ListBar, DescBar, ZoneBar;
	mutable float DescHeight = 0.0f, ZoneHeight = 0.0f;
	struct FTextPiece
	{
		FString Text;
		FLinearColor Color;
		float X = 0.0f, W = 0.0f;  // pixels
	};
	uint32 TextRevision = 0;  // Desc or ZoneLines changed
	mutable TArray<TArray<FTextPiece>> DescRows;  // one per line height; an empty paragraph is an empty row
	mutable TArray<FString> ZoneRows;
	mutable uint32 RowsRevision = MAX_uint32;
	mutable int32 RowsPx = -1;
	mutable float RowsK = -1.0f;
	std::map<std::string, std::vector<ei::Vec2>> AllAreas;
	ei::objectives::QuestZones RowZones;
	void Fill(const FString& Id);
	bool CanTravel() const { return Mode == EMode::Travel && bMayConfirm && EntranceSel >= 0; }
	void Sound(const TCHAR* Path) const;
	void Back(const TCHAR* Path);
	void Travel();
	ei::objectives::HitAt HitAt(const FVector2f& P) const;
	FVector2f ToPoints(const FGeometry& G, const FVector2f& Local) const;
};
