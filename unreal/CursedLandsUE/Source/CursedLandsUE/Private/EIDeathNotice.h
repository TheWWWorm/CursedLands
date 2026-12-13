#pragma once

#include "CoreMinimal.h"
#include "EIPadPanel.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SLeafWidget.h"
#include "EIFormats_hud.h"

class UTexture2D;
class SEIDeathNotice;
class SEIMessageBox;

// GameHUD._show_coop_game_over on either seat (ONE-gameover): the gameover sound, the seat's own notice widget
// (made on first use with its saveload frame), the decided title and text, and the buttons. The seat supplies its
// load action (the host opens its load board; a guest asks for the host's newest save, CL-172) and whether it may
// load (a guest without the permission waits for the host). Main menu leaves the session on either seat.
namespace EIDeathNotices
{
bool ShowCoopGameOver(UObject& Seat, TSharedPtr<SEIDeathNotice>& Notice, TObjectPtr<UTexture2D>& Texture, const FString& TitleKey,
	const FString& TextKey, bool bAllowLoad, TFunction<void()> Load);
// GameHUD._show_end_of_game on every seat (CL-372): no sound; not while the seat's box is up, its Esc menu is open or
// its game is over. The ordinary box (texts.res end_of_game / end_of_game_msg in the saveload frame, z 40, made on
// first use) with the pointer shown; either answer only closes it, thaws the seat and gives the pointer back. The seat
// supplies its facts, its box slot and Freeze / Thaw (the host pauses its own world under it, (box, 1, 1); a guest's
// world is the host's). The texts come back for the smoke fields.
bool ShowEndOfGame(UObject& Seat, TSharedPtr<SEIMessageBox>& Box, bool bEscOpen, bool bGameOver, TFunction<void()> Freeze,
	TFunction<void()> Thaw, FString* OutTitle = nullptr, FString* OutText = nullptr);
}

// The remake's game-over notice (ui/game_over_notice.gd GameOverNotice,
// option sp_death_notice): at the main hero's death, while companions live
// on, a small panel at the top centre of the 800 x 600 frame (height-scaled,
// centred across) in the message box's look: texts.res game_over (font 2,
// the title colour) and game_over_msg (font 1) centred, an optional hint
// (the revive option's), and three saveload group buttons Load, Main menu and
// Hide (0.6 at rest, 1.0 under the pointer; their tips under it). The game is
// not paused: only the panel and its frame take the mouse, clicks elsewhere go
// on to the field (ei::hud::deathNotice).
class SEIDeathNotice : public SLeafWidget, public IEIPadPanel
{
public:
	SLATE_BEGIN_ARGS(SEIDeathNotice) {}
	SLATE_END_ARGS()

	enum EChoice : int32 { Load = 0, Menu = 1, Hide = 2 };

	void Construct(const FArguments&);
	void SetTexture(UTexture2D* Saveload);
	void Show(const FString& InTitle, const FString& InMessage, const FString& InHint, TFunction<void(int32)> InChosen);
	void Close();
	// A button pressed (ok.wav, Hide cancel.wav), then the notice goes.
	void Choose(int32 Choice);
	bool IsUp() const { return bUp; }
	// CoopPermissions: a guest without the Load permission waits for the host.
	bool bAllowLoad = true;

	FString Title, Message, Hint;
	int32 Hover = -1, Choices = 0;
	// The actions of the shown buttons (ei::hud::deathNoticeActions): a guest without Load has two.
	mutable TArray<int32> Actions;
	int32 ActionAt(int32 Slot) const { return Actions.IsValidIndex(Slot) ? Actions[Slot] : -1; }
	// The layout of the last paint (800 x 600 points) and its scale.
	mutable ei::hud::DeathNoticeLayout Layout;
	mutable float FrameK = 0.0f;
	mutable TArray<FString> TitleLines, MessageLines, HintLines;

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual void OnMouseLeave(const FPointerEvent& E) override { Hover = -1; }
	// The pad: the buttons as snap targets; B hides the notice.
	virtual bool PadActive() const override { return bUp; }
	virtual void PadTargets(TArray<FBox2D>& Out) const override;
	virtual bool PadPress(const FString& Action, bool bDown) override;
	mutable FGeometry PaintGeometry;

private:
	FSlateBrush SaveloadBrush;
	bool bSaveload = false, bUp = false;
	FVector2f Pointer = FVector2f::ZeroVector;  // local pixels, for the tip
	TFunction<void(int32)> Chosen;
	void Relayout(float K) const;
	friend class FEIDeathNoticeActionsTest;  // CursedLands.Coop.Session.DeathNoticeFollowsLoadPermission
	// The 800 x 600 point under a local pixel position.
	FVector2f ToPoints(const FGeometry& G, const FVector2f& Local) const;
};
