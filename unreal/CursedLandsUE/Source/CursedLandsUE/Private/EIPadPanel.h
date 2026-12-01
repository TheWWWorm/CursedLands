// PadUI's "pad_panel" group: a screen that takes the gamepad itself. The topmost active one gets the presses first
// (PadPress, pad_press); its snap targets (PadTargets, pad_targets: rectangles in desktop pixels) make the D-pad
// move the pointer between them spatially (ei::pad::snap) and A click the focused one; B stays Escape.
// Screens register while they exist; the last registered active one is on top.
#pragma once

#include "CoreMinimal.h"
#include "Layout/Geometry.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/SCompoundWidget.h"

// A pointer-driven control that is a snap target without taking keyboard focus (the stone buttons: AUD-9460209, they
// handle the mouse only, so the focus rule alone left Mods and rules' tabs, actions and Back out of D-pad reach).
class FEIPadTargetMeta : public ISlateMetaData
{
public:
	SLATE_METADATA_TYPE(FEIPadTargetMeta, ISlateMetaData)
};

class IEIPadPanel
{
public:
	virtual ~IEIPadPanel() { Unregister(); }
	virtual bool PadActive() const = 0;
	virtual void PadTargets(TArray<FBox2D>& Out) const = 0;
	virtual bool PadPress(const FString& Action, bool bDown) { return false; }
	// pad_right_stick: the panel uses the right stick itself (true), else it scrolls as the mouse wheel.
	virtual bool PadRightStick(float X, float Y, float Dt) { return false; }

	static IEIPadPanel* Top();
	// Interface800.fit_rect: an 800 x 600 rectangle (x0, y0, x1, y1) of the frame fitted to a painted geometry, in
	// desktop pixels (PadUI.pad_rect).
	static FBox2D FrameRect(const FGeometry& G, float X0, float Y0, float X1, float Y1);
	// OnPaint's geometry is in window space; the pointer and every pad target are in desktop space (as Tick's and the
	// events' geometry). A panel caches this for PadTargets, so a window away from the desktop origin snaps right.
	static FGeometry DesktopGeometry(const FPaintArgs& Args, const FGeometry& G);
	// The targets of a screen built from controls (ModPanel._controls, CrashReportBox's buttons): every shown, enabled
	// descendant that takes keyboard focus (buttons, check, combo and spin boxes) inside the root's own rectangle.
	static void FocusableTargets(const TSharedRef<SWidget>& Root, TArray<FBox2D>& Out);
	// A control FocusableTargets takes: one that takes keyboard focus or carries FEIPadTargetMeta.
	static bool IsPadTarget(const SWidget& W);
	static int32 Registered();

protected:
	void Register();
	void Unregister();
};

// A box of controls that takes the pad: its focusable controls as snap targets, B its cancel.
class SEIPadControls : public SCompoundWidget, public IEIPadPanel
{
public:
	SLATE_BEGIN_ARGS(SEIPadControls) {}
	SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	TFunction<void()> OnCancel;
	virtual bool PadActive() const override { return GetVisibility().IsVisible(); }
	virtual void PadTargets(TArray<FBox2D>& Out) const override;
	virtual bool PadPress(const FString& Action, bool bDown) override;
};
