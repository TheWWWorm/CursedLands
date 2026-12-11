#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SLeafWidget.h"
#include "EIFormats.h"
#include "EIFormats_hud.h"
#include "EIFormats_talk.h"

class UEIBriefingSubsystem;
class UTexture2D;

// The conversation box (ui/dialog_panel.gd DialogPanel and its TopicList):
// a viewport widget over the 800 x 600 frame fitted to the window. In the
// topic list it draws the rows (the hovered one white) and picks one with a
// click; during a conversation the phrase box shows the phrases as justified
// text with the name line, scrolled by the "Scrollbar" bar and the wheel. A
// click or Space shows the next phrase, Enter / Esc skip to the last one, and
// a phrase advances by itself once its time or its speech line ends. While it
// is up it takes the mouse and the keys it uses; others reach the game.
class SEIDialogBox : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIDialogBox) {}
	SLATE_END_ARGS()

	enum class EMode : uint8 { Hidden, Topics, Staging, Playing, Last };

	void Construct(const FArguments&);
	void SetOwner(UEIBriefingSubsystem* InOwner) { Owner = InOwner; }
	// The "saveload" frame and "Scrollbar" sheets (unflipped textures; null: plain colours).
	void SetTextures(UTexture2D* Saveload, UTexture2D* Scroll);

	// show_briefing: the phrases with their speakers' shown names (empty: none).
	void ShowBriefing(const FString& VarName, const FString& BriefId, const std::vector<ei::talk::Phrase>& InPhrases, const TArray<FString>& Names);
	// STAGING: up and empty while the actors walk to their marks (Space skips).
	void ShowStaging();
	// show_topics: the rows, "Goodbye" last.
	void ShowTopics(const TArray<FString>& Rows);
	// A white line from the game during the conversation.
	void Note(const FString& Text);
	// Hides the box without completing anything (the zone ends).
	void Hide();
	void Next();
	void Skip();
	void Finish();
	// TopicList.picked: a row's topic (past the topics: Goodbye).
	void PickTopic(int32 Row);
	// DialogPanel.pad_press: in the topics the D-pad moves the lit row (scrolling the five shown) and A picks it;
	// during the talk A is the next phrase and Y skips (the walk to the marks, the talk, the last phrase).
	bool PadPress(const FString& Action, bool bDown, bool bRepeat);
	// pad_right_stick: scrolls the phrase text, 300 units a second.
	void PadRightStick(float Y, float Dt);
	// Real time: the phrase timer and the held bar arrows; the layout at the window's size.
	void TickPanel(float Dt, const FVector2D& ViewportSize);

	EMode Mode = EMode::Hidden;
	int32 Phrase = 0;
	int32 PhraseCount() const { return int32(Phrases.size()); }
	FString VarId;
	float Timer = 0.0f;
	int32 TopicTop = 0, Hover = -1;
	TArray<FString> TopicRows;
	// The laid-out lines' text (smoke): one string per line.
	TArray<FString> LineTexts() const;
	int32 LaidPx = 0;
	float LineHeight = 0.0f;
	ei::hud::ScrollBar Bar{{ei::talk::PhraseText.x, ei::talk::PhraseText.y, ei::talk::PhraseText.w, ei::talk::PhraseText.h}, 20.0f};
	ei::hud::ScrollBar TopicBar{{ei::talk::TopicBar.x, ei::talk::TopicBar.y, ei::talk::TopicBar.w, ei::talk::TopicBar.h}, 1.0f};
	int32 Clicks = 0, Skips = 0, Advanced = 0, Picks = 0, Voiced = 0;
	int32 OpenSounds = 0;  // GitHub #226: topic lists opened with click1 (smoke)
	bool bVoiced = false;  // the shown phrase plays its speech.res line
	bool bPhraseOver = false;  // the shown phrase's voice or time is up (ei::talk::phraseOver)
	// The quest items shown now (#show <item> N) and figures drawn (smoke).
	std::vector<ei::talk::ItemShow> Shows;
	int32 ShowFigures = 0;
	static constexpr int32 ShowSlotBase = 200;  // AEIPortraits item cells

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonUp(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseWheel(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;

private:
	struct FItem
	{
		FString Text;
		FLinearColor Color;
		float Width = 0.0f;
		bool bNewline = false;
	};
	TWeakObjectPtr<UEIBriefingSubsystem> Owner;
	std::vector<ei::talk::Phrase> Phrases;
	TArray<FString> Speakers;
	FString Brief;
	TArray<FItem> Items;
	std::vector<ei::talk::Line> Lines;
	float Space = 0.0f;
	bool bSkipping = false;
	ei::talk::Frame Frame;
	FSlateBrush SaveloadBrush, ScrollBrush;
	// The shown items' figures: AEIPortraits item cells (render targets
	// through M_EIPortrait) for the slots' 240 x 240 point views.
	struct FShowView
	{
		int32 Slot = 0;
		FSlateBrush Brush;
		ei::hud::Rect Pixels;
	};
	TArray<FShowView> ShowViews;
	bool bShowCells = false;  // AEIPortraits holds item cells for the shows
	void TickShows();
	void ClearShows();
	bool bSaveload = false, bScroll = false;

	void Show(bool bQuick = false);
	void AppendPhrase(const FString& Who, const FString& Text, const FLinearColor& Color);
	void Append(const FString& Text, const FLinearColor& Color);
	void AddText(const FString& Text, const FLinearColor& Color);
	void AddWords(const FString& Text, const FLinearColor& Color);
	// _reflow: the view keeps its distance from the end.
	void Reflow(float GrowFrom);
	void Layout();
	void SetShown(bool bOn);
	ei::hud::ScrollBar& ActiveBar() { return Mode == EMode::Topics ? TopicBar : Bar; }
	FVector2f To800(const FGeometry& G, const FPointerEvent& E) const;
	void AfterScroll();
	void ClickSound() const;
};
