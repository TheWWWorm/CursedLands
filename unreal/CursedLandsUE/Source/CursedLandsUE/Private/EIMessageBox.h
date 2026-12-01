#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"
#include "EIFormats_hud.h"
#include "EITipPaint.h"
#include "EIPadPanel.h"

class UTexture2D;

// The original's message box (ui/message_box.gd MessageBox) over the 800 x
// 600 frame fitted to the window: a dark panel in the "saveload" frame, the
// title (font 2, the name colour) and the message (font 2) centred and
// word-wrapped at 370 points, the check and cross sprites under it
// (ei::hud::messageBox). A click on one, Enter or Esc answers (ok.wav /
// cancel.wav); while it is up it takes the mouse and the keys. The pointer
// over the check or the cross shows its tip (MessageBox._get_tooltip: the
// edition's tip 50100 / 50101).
class SEIMessageBox : public SLeafWidget, public IEIPadPanel
{
public:
	SLATE_BEGIN_ARGS(SEIMessageBox) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&);
	// The "saveload" sheet (unflipped; null: plain colours).
	void SetTexture(UTexture2D* Saveload);
	// The frozen, greyed frame behind the box (GameHUD's game over): the frame arrives a frame later.
	void SetBackdrop(TSharedPtr<struct FEIFrozenFrame> InFrame) { Backdrop = InFrame; }
	// MessageBox.ask: the texts (already looked up), the check alone or both.
	void Ask(const FString& InTitle, const FString& InMessage, bool bOkAlone, TFunction<void(bool)> InAnswered);
	// MessageBox.ask with esc_closes (options_panel.gd _ask_unsaved): Esc only puts the box away, with no answer,
	// and calls Dismissed (AUD-3f89202, owner Q-75: Options' "Save them?" keeps the screen and its edits on Esc).
	void AskEscCloses(const FString& InTitle, const FString& InMessage, bool bOkAlone, TFunction<void(bool)> InAnswered,
		TFunction<void()> InDismissed);
	void Answer(bool bYes);
	void Dismiss();
	int32 Dismissals = 0;
	bool IsUp() const { return bUp; }
	// The layout of the last paint (800 x 600 points) and its frame scale.
	mutable ei::hud::MessageBoxLayout Layout;
	mutable float FrameK = 0.0f;
	mutable TArray<FString> TitleLines, MessageLines;
	FString Title, Message;
	bool bOkOnly = false;
	int32 Answers = 0;
	// The pointer in the 800 x 600 frame (negative: none) and the tip shown
	// under it by the last paint.
	FVector2f Pointer = FVector2f(-1.0f, -1.0f);
	mutable EITip::FState Tip;
	const FString& ShownTip() const { return Tip.Shown; }
	// Smoke runs: the pointer over the check (1) or the cross (0).
	void HoverButton(bool bCheck);
	// The pad (MessageBox.pad_targets): the check and the cross as snap targets.
	virtual bool PadActive() const override { return bUp; }
	virtual void PadTargets(TArray<FBox2D>& Out) const override;
	mutable FGeometry PaintGeometry;

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual void OnMouseLeave(const FPointerEvent& E) override;
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;

private:
	TSharedPtr<struct FEIFrozenFrame> Backdrop;
	mutable FSlateBrush BackdropBrush;
	FSlateBrush SaveloadBrush;
	// The brush does not keep its sheet: a box whose maker held no reference (the menu's region error, the Godot
	// import notice) painted a collected texture a minute later ("Index >= 0", issues 174 and 197).
	TStrongObjectPtr<UTexture2D> SaveloadHeld;
	bool bSaveload = false, bUp = false;
	TFunction<void(bool)> Answered;
	bool bEscCloses = false;
	TFunction<void()> Dismissed;
	// Wraps the texts at the frame's scale and lays the box out (OnPaint keeps it current).
	void Relayout(float K) const;
};
