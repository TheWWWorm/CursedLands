#pragma once

#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"

// The guide's "Getting started" section (ui/wiki_panel.gd's guide pages,
// game/wiki_catalog.gd refresh_guides / _recent_hints, game/tutorial_guide.gd
// article): the recent hints and every topic at the left, the chosen topic's
// article at the right (its prompt and tips, the help key, the original's
// "tutorial <id>" pages). Opened from the hint card's Guide button and the
// HUD's book; Esc or x closes it; reading a topic marks it read.
#include "EIPauseClaim.h"

class SEIGuide : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIGuide) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void Setup(UWorld* InWorld) { World = InWorld; }
	// TutorialPanel.open_guide's key: "guide/<id>", or "guide/recent".
	void Open(const FString& Key);
	void Close();
	bool IsUp() const { return bUp; }
	// Select an entry ("recent" or a topic id).
	void Select(const FString& Id);
	// A click at a widget-local pixel (also the smoke's).
	void ClickAt(const FVector2f& P);
	// The widget's pixel size (the painter's), which shows a chosen row still waiting for one (AUD-ee99d5e).
	void Arrange(const FVector2f& Size);
	// Entry I's row lies whole inside the list at the current scroll.
	bool EntryShown(int32 I) const;

	// What it shows (smoke checks): the entries, the chosen one, the article's
	// lines as laid out, the opens.
	TArray<FString> Entries;
	FString Current;
	TArray<FString> ArticleLines;
	int32 Opens = 0, Selections = 0;
	float ArticleScroll = 0.0f, ListScroll = 0.0f;

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Clip, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseWheel(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;
	virtual bool SupportsKeyboardFocus() const override { return true; }

private:
	struct FLine
	{
		FString Text, Link;  // Link: a recent hint's topic
		bool bHeading = false, bTitle = false;
	};
	// The panel's layout in widget pixels for a size (HUD units x K = height / 600).
	struct FFrame
	{
		float K = 1.0f;
		FBox2f Panel, List, Article, Close;
		int32 Px = 15, HeadPx = 18;
		float LineH = 18.0f, EntryH = 22.0f;
	};
	FFrame Layout(const FVector2f& Size) const;
	void Build(const FFrame& F) const;
	FString EntryTitle(const FString& Id) const;

	TWeakObjectPtr<UWorld> World;
	bool bUp = false;
	// AUD-7af7d80: the guide holds the game still while it is read (TutorialPanel.open_guide pauses, as the wiki).
	FEIPauseClaim Pause;
	int32 Hover = -1;
	FVector2f LastSize = FVector2f::ZeroVector;
	// The chosen row is scrolled into view once the size is known (Open before the first paint).
	bool bRevealCurrent = false;
	void RevealCurrent();
	mutable TArray<FLine> Lines;
	mutable float LinesWidth = -1.0f;
	mutable FString LinesFor;
	mutable int32 LinesPx = 0;
};
