#pragma once

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

// The village's quest offers (ui/side_quest_panel.gd SideQuestPanel, remake
// only; G in a village): "Village quests", each offer's line (its title, zone
// and experience, then its description) with Accept, else "Finish your
// current task first." / "Nobody here needs help right now.", and Close.
// Accept closes it and starts the quest (EISideQuests::Accept). Scaled by
// the window's height (K = height / 600) like the guide, so it stays sharp.
class SEISideQuests : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEISideQuests) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs) {}
	void Setup(UWorld* InWorld) { World = InWorld; }
	// SideQuestPanel.open: the offers as they are now.
	void Open();
	// Opens over these rows (id, text; an empty id is a message line): Open's own step, and the layout tests'.
	void OpenRows(const TArray<TPair<FString, FString>>& IdText);
	void Close();
	bool IsUp() const { return bUp; }
	// A click at a widget-local pixel (also the smoke's).
	void ClickAt(const FVector2f& P);

	// What it shows (smoke checks): the offered ids, the lines as laid out.
	TArray<FString> Offered;
	TArray<FString> ShownLines;
	int32 Opens = 0, Accepts = 0;
	// AUD-cabe5dd: the rows are wrapped once per entries, width and font size (side_quest_panel.gd fills its rows on
	// open), not on every paint; a paint only places them. The wraps done, and the Accept buttons drawn.
	mutable int32 RowLayouts = 0, AcceptsDrawn = 0;
	// The last layout's Accept buttons (widget pixels), each only its part inside the scrolled list (invalid when the
	// row is scrolled out of view), for clicks and smoke clicks.
	mutable TArray<FBox2f> AcceptRects;
	// The part of a button drawn inside the list's clip, invalid when none is (AUD-507290d: a hidden or clipped part
	// of an Accept button took clicks outside the list).
	static FBox2f VisibleButton(const FBox2f& Button, const FBox2f& List);
	mutable FBox2f CloseRect;

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Clip, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseWheel(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;
	virtual bool SupportsKeyboardFocus() const override { return true; }

private:
	struct FEntry
	{
		FString Id, Text;  // Id empty: the message line
	};
	TArray<FEntry> Entries;
	struct FRowCache
	{
		TArray<TArray<FString>> Lines;  // per entry
		float Width = -1.0f;
		int32 Px = -1;
		uint32 Revision = MAX_uint32;
	};
	mutable FRowCache RowCache;
	uint32 EntriesRevision = 0;
	TWeakObjectPtr<UWorld> World;
	bool bUp = false;
	float Scroll = 0.0f;
	FVector2f Pointer = FVector2f(-1.0f, -1.0f);
	FVector2f LastSize = FVector2f(800.0f, 600.0f);
	mutable float ContentH = 0.0f, ViewH = 0.0f;
};

namespace EISideQuests
{
// G: an open panel closes; else it opens where the seat is in a village (bVillage, the seat's SeatVillage). Returns
// whether it is up. CL-522: every seat's one toggle (AEICampaignViewController::FieldToggleSideQuests).
bool TogglePanel(UWorld* World, bool bVillage);
// The world's panel, made and attached to the game viewport on first use. AUD-f0420a9: another world's panel is
// taken off the viewport first, and a world's cleanup takes its panel off (each trip left one attached before).
SEISideQuests* Panel(UWorld* World);
// The world's panel if one was made, without making one (the field's read-only queries: is it up).
SEISideQuests* Find(UWorld* World);
// -EIPlaySideQuests (AEIPlayGameMode::TameSmoke) and its fields (CharmFields).
void SmokeTick(UWorld* World, float Elapsed, float PlaySeconds, const FString& PlayLog);
void SmokeFields(UWorld* World, class FJsonObject& J);
}
