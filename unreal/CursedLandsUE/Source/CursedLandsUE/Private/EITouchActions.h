// TouchActions (ui/touch_actions.gd): the touch controls' two additions beside the HUD. "≡" opens the keyboard-only entry
// points (inventory, journal, menu, select all, centre, cancel, force move, force attack, a village's side quests); Aim
// arms one of the six aimed strikes for the next click, its part shown by the original cursor_attack_* strips. Shown on a
// phone or handheld, or with -EITouch on a PC. Outside its buttons it takes no input (the world's touches pass).
#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class AEIPlayerController;
class AEICoopSessionPlayerController;
class SCanvas;
class SUniformGridPanel;
class UTexture2D;

class SEITouchActions : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SEITouchActions) {}
	SLATE_ARGUMENT(TWeakObjectPtr<AEIPlayerController>, Controller)
	SLATE_ARGUMENT(TWeakObjectPtr<AEICoopSessionPlayerController>, Guest)  // a co-op guest's bar instead
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	virtual void Tick(const FGeometry& Geometry, const double CurrentTime, const float DeltaTime) override;

	// Shown at all: a phone or handheld, or -EITouch (TouchInput.enabled).
	static bool Enabled();
	// Smoke and tests: open the menu or the aim popup as a tap on their buttons would; the entries' English names.
	void ToggleMenu();
	void ToggleAim();
	bool IsPopupOpen() const { return bPopup; }
	bool IsAimOpen() const { return bAimOpen; }
	TArray<FString> EntryNames() const { return Names; }
	// Carries out the entry with that English name (the popup's button), false if it is not shown.
	bool Press(const FString& Name);
	// The entry drawn lit: an aim part while it is the seat's armed part (touch_actions.gd set_pressed_no_signal).
	bool EntryLit(const FString& Name) const;
	FVector2D MenuButtonAt() const { return MenuAt; }
	FVector2D AimButtonAt() const { return AimAt; }
	float CellSize() const { return Cell; }
	// What Slate's hit test finds at the menu button's centre: "button" when the touch reaches it, else the top widget's type.
	FString MenuHit() const;

private:
	struct FStrip
	{
		TStrongObjectPtr<UTexture2D> Texture;
		FSlateBrush Brush;
		int32 Frames = 0;
	};
	TWeakObjectPtr<AEIPlayerController> PC;
	TWeakObjectPtr<AEICoopSessionPlayerController> GuestPC;
	TSharedPtr<SUniformGridPanel> Grid;
	FStrip Strips[6];
	bool bPopup = false, bAimOpen = false, bStripsTried = false;
	bool bMenuShown = false, bAimShown = false, bSmokeOpened = false, bDpiLogged = false;
	float Cell = 48.0f;
	FVector4 LoggedPlacement = FVector4(0, 0, 0, 0);
	FGeometry LastGeometry;
	FVector2D Size = FVector2D(1280, 720), MenuAt, AimAt, PopupAt;
	TArray<FString> Names;
	TArray<TFunction<void()>> Actions;
	TArray<int32> EntryParts;  // each entry's aim part, -1 for a menu entry

	TSharedRef<SWidget> Face(TAttribute<FText> Label, const FSlateBrush* Icon, TFunction<bool()> Pressed, int32 Part = -1) const;
	void Fill();

	void Entry(const FString& Name, TFunction<void()> Action, int32 Aim = -1);
	void LoadStrips();
	int32 ArmedPart() const;  // the touch aim's part, the host's or the guest's
	bool PartLit(int32 Part) const;  // an aim part's face drawn lit (EntryLit and Face)
	const FSlateBrush* StripBrush(int32 Part, bool bAnimate);
};
