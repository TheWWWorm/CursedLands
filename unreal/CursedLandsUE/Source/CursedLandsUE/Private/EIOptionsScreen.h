#pragma once

#include "CoreMinimal.h"
#include "EIStageMaterial.h"
#include "EIFormats_options.h"
#include "EIFormats_dropdown.h"
#include "EIFormats_gamepad.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"

struct FEIFrozenFrame;
class SEIMessageBox;
class UTexture2D;
class UWorld;

// The Options screen (ui/options_panel.gd OptionsPanel) over the frozen,
// greyed frame, in the 800 x 600 frame fitted to the window: the escMenu
// signpost's "options" board below (AEIPortraits::Board, sliding in over 0.5 s
// from the Esc menu), the panel with the page title (font 2), the 13 group
// buttons (the original's 11, the remake's Screen after Graphics and Remake
// last; the lit one at full colour), the page's rows (sliders, switches and
// choices, the key actions with their keys), the selection bar and ✓ / ✗ with
// the original's tips. The original's rows the port does not apply are grey.
// The volumes and the Screen rows apply at once and ✗ restores them; ✓ writes
// every row (EIOptions). Remake: the Remake page links its Interface and
// Gameplay sections (their « row and Esc lead back); ✗ / Esc after a change
// asks whether to save it. Group click / PgUp / PgDn and row click / Up / Down
// select (save\select.wav), a switch click, a double click or Enter steps it
// (messbox\ok.wav), Left / Right move a slider or step a choice, slider arrows
// run 16 units a second and the thumb drags. The key rows list the player's
// keys for the port's own actions (the rest grey): a double click or Enter
// waits for a key (the row in red; Esc stops, a mouse or pad button is
// refused), which replaces the row's keys, after the "key_already_mapped"
// box when another action has it (it then leaves that action); ✓ keeps the
// key map (EIOptions, AEIPlayerController::ApplyKeyBindings), ✗ drops it.
class SEIOptions : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIOptions) {}
	SLATE_END_ARGS()

	struct FRow
	{
		ei::options::RowKind Kind = ei::options::RowKind::Switch;
		FString Name, Label, Tip, Keys;
		int32 Max = 0, To = -1;
		bool bApplied = true;
		TArray<FString> Choices;
		int32 ClearOnlyValue = 0;  // unsupported saved value beside Off
	};

	void Construct(const FArguments& InArgs);
	void Setup(UWorld* InWorld, UTexture2D* Saveload, UTexture2D* Scrollbar, TSharedPtr<SEIMessageBox> InBox);
	// OptionsPanel.open: the frame behind; bSlide: from the Esc menu.
	void Open(TSharedPtr<FEIFrozenFrame> InFrame, bool bSlide);
	void Close(bool bDiscarded = false);
	bool IsUp() const { return bUp; }
	TFunction<void(bool bDiscarded)> OnClosed;

	// The page and the values (smoke checks and the input below).
	int32 Group = 0, Sel = -1;
	int32 CameFrom = 0;  // _came_from: the group button whose page was shown last
	int32 ParentOf(int32 G) const;
	ei::options::Values Values, Snapshot;
	// In a campaign the difficulty row is its rule (ModStore.apply_rules: the
	// session's, saved with the game), at the menu the options file's.
	bool bCampaign = false;
	// The screen's copy of the key map (the port's own actions) and as opened.
	ei::options::KeyMap Keys, KeysSnapshot;
	bool bWaiting = false;
 bool bPathPresetTouched=false;
	int32 KeyAssigns = 0;
	// A key while a key row waits (_key_pressed).
	void PressKey(const FKey& K);
 void PadButton(const FString& Button);
 ei::pad::Bindings PadKeys,PadKeysSnapshot;
	FString KeysText(const FString& Action) const;
	bool OriginalLookOn() const;
	static bool LookOn(const ei::options::Values& Of);
	// options_panel.gd _look_from: the detected tier Original look went on over in this visit (-2: not switched on here).
	int LookFrom = -2;
	bool ClassicLayout() const;
 FString PadBindingsHelp(const FString& Action)const;
 void PadBindingFields(class FJsonObject& Json)const;
 struct FPadBindingDraw {
  FString Action,Primary,Token,Painted,Help;
  FBox2D Slot,Ink;
  FVector2D Centre=FVector2D::ZeroVector;
  float Radius=0,Thickness=0;
  bool bVector=false,bElided=false;
  // _draw_pad_buttons: the family's button pictures (PadInput.glyph) instead of drawn face shapes or labels.
  bool bPictures=false;
 };
 mutable TArray<FPadBindingDraw> PadBindingDraws;
 mutable TMap<FString, FSlateBrush> PadGlyphBrushes;
 mutable uint64 PadBindingPaintFrame=0;
 mutable FString PadBindingTip;
 struct FGraphicsTextDraw {FString Text;FBox2D Bounds{FVector2D::ZeroVector,FVector2D::ZeroVector};bool bElided=false;};
 struct FGraphicsRowDraw {FString Name,Help;FGraphicsTextDraw Label,Value;FBox2D LabelSlot,ValueSlot;int32 PendingValue=0,ChoiceIndex=0;bool bApplied=false;};
 mutable TArray<FGraphicsRowDraw> GraphicsPaintRows;
 mutable uint64 GraphicsPaintFrame=0;
 mutable FString GraphicsPaintTip;
 mutable FBox2D GraphicsTipBounds{FVector2D::ZeroVector,FVector2D::ZeroVector};
 void GraphicsPaintFields(class FJsonObject& Json)const;
 struct FPathRowDraw : FGraphicsRowDraw {bool bLink=false;TArray<FString> Choices;};
 mutable TArray<FPathRowDraw> PathPaintRows;
 mutable uint64 PathPaintFrame=0;
 mutable FString PathPaintTip;
 mutable FBox2D PathTipBounds{FVector2D::ZeroVector,FVector2D::ZeroVector};
 mutable FGraphicsTextDraw PathTitleDraw;
 mutable FBox2D PathTitleSlot{FVector2D::ZeroVector,FVector2D::ZeroVector};
 void PathPaintFields(class FJsonObject& Json)const;

	TMap<int32, FRow> Rows;
	float Slide = 1.0f;
	int32 Opens = 0, Accepts = 0, Cancels = 0, Boxes = 0, LeaveApplies = 0, VramWarnings = 0;
	void ShowGroup(int32 G);
	void SetValue(const FString& Name, int32 V);
	// bList: a pointer click or Enter, which opens a long choice's dropdown; a smoke's click steps the value.
	void Toggle(int32 R, bool bList = false);
	// A choice with more than three entries opens as a dropdown (EIFormats_dropdown.h): the row, -1 none.
	int32 DropRow = -1, DropHover = -1;
	mutable int32 DropFirst = 0;
	bool DropShown(const FRow& Row) const;
	ei::dropdown::List DropList() const;
	void OpenDrop(int32 R);
	void PickDrop(int32 Index);
	void Accept();
	void Cancel();
	bool Changed() const;
	// Before a row that leaves the screen (Game files…, Detect best settings): pending changes are applied as the
	// check mark applies them (options_panel.gd); false when the save failed and the screen stays.
	bool ApplyBeforeLeaving();
	// The open Game setup's return to this screen (AUD-7408c94; tests call it).
	TFunction<void()> GameSetupReturn;
	// The open Player name dialog's close (AUD-1719080; tests press it as Cancel).
	TFunction<void()> PlayerNameClose;
	FString Title(int32 G) const;
	FString SwitchText(const FRow& Row) const;
	// A choice row's place in its list and the value kept for a place: the
	// resolution keeps the size's code (ei::options::resolutionCode), the
	// others the index itself.
	int32 ChoiceIndex(const FRow& Row) const;
	int32 ChoiceValue(const FRow& Row, int32 Index) const;
	std::vector<ei::options::Size> ResList;  // the monitor's sizes when the page was shown
	FString TipAt(const FVector2f& P800) const;
	// The 800-space point of a row's control / label (smoke clicks).
	static FVector2f RowPoint(int32 R, bool bControl);
	static FVector2f GroupPoint(int32 Group);
	void ClickAt(const FVector2f& P800, bool bDouble, bool bPointer = false);
	void Key(const FKey& K);
	void HoverAt(const FVector2f& P800) { Pointer = P800; }

	virtual void Tick(const FGeometry& G, const double CurrentTime, const float DeltaTime) override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(800.0, 600.0); }
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonUp(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;
	virtual FReply OnMouseWheel(const FGeometry& G, const FPointerEvent& E) override;

private:
	TWeakObjectPtr<UWorld> World;
	TSharedPtr<SEIMessageBox> Box;
	TSharedPtr<FEIFrozenFrame> Frame;
	ei::options::KeyMap KeyDefaults;
	void Assign(const FString& Action, const FKey& K);
	FSlateBrush SaveloadBrush, ScrollBrush, GreyBrush, BoardBrush;
	FEIStageMaterial BoardMaterial{nullptr, &BoardBrush};  // CL-309: let go with its world
	bool bUp = false, bHideText = false, bGameSetupUp = false;
	int32 Drag = -1, Hold = -1, HoldDir = 0;
	float HoldAcc = 0.0f;
	FVector2f Pointer = FVector2f(-1.0f, -1.0f);
	FString Text(const FString& Key, const FString& Fallback) const;
	FString TipText(const FString& Key) const;
	// A key action's name as its row and the "Key already mapped" question show it.
	FString ActionLabel(const FString& Name) const;
	std::map<int, ei::options::Row> HitRows() const;
	void Restore();
	bool Finish();
	// After a commit: the message box for a choice that waits for a restart (FSR frame generation), then Close.
	bool bRestartNotice = false;
	bool bPortableNotice = false;  // the saves move at the next start (GitHub #372)
	int32 RestartNotices = 0;
	void CloseAfterNotices();
	void Sound(const TCHAR* Path) const;
	FVector2f ToPoints(const FGeometry& G, const FVector2f& Local) const;
};

// A screen's own Options, outside a campaign's Esc menu (the main menu's game_menu.gd, Autochess's arena_pve_screen.gd
// _open_options): built once in the owner's slots with its saveload box, then opened over a frozen frame of the view.
// OnClosed is set on the first build only. False when there is no game viewport to show it in.
bool EIOpenOwnOptions(UObject* Owner, TSharedPtr<SEIOptions>& Screen, TSharedPtr<class SEIMessageBox>& Box,
	TObjectPtr<UTexture2D>& Saveload, TObjectPtr<UTexture2D>& Scrollbar, TFunction<void()> OnClosed);

// Shared original Options definitions for the no-package setup rule editor.
void EIOptionsRuleTexts(const FString& Name,FString& Label,FString& Help,TArray<FString>& Choices);
