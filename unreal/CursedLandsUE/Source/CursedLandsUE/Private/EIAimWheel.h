#pragma once
#include "CoreMinimal.h"
#include "EIFormats_gamepad.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SLeafWidget.h"

class UTexture2D;
class UEIGameDataSubsystem;

// PadWheel opened by the aimed-strike key (PadField.open_keyboard_aim): six body-part
// sectors around a "Default" centre. Drawn in the window's own pixels, its text and
// lines at their displayed size. The controller drives it (EIAimWheel.cpp).
class SEIAimWheel : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIAimWheel) {}
	SLATE_END_ARGS()
	void Construct(const FArguments&) { SetVisibility(EVisibility::HitTestInvisible); }

	void Open(int32 Width, int32 Height, bool bAnchored, float X, float Y, UEIGameDataSubsystem* Data);
	void Hover(float X, float Y);
	// PadWheel._geom from the control's current size, as it draws and reads the pointer: the open wheel follows a
	// resized window with the anchor it opened at (AUD-996feb8: it kept the geometry of the size it opened in).
	void Refit(int32 Width, int32 Height) const;
	const ei::pad::AimWheelGeom& Geom() const { return Wheel; }
	FVector2D CellCentre(int32 Part) const;
	// -1: the centre.
	int32 Selected = -1;
	// The text's fit, for the tests: every line inside the window and each caption in its cell.
	mutable bool bTextFits = true;
	mutable int32 PaintedLines = 0;

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(800, 600); }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const override;

private:
	mutable ei::pad::AimWheelGeom Wheel;
	bool bAnchoredOpen = false;
	FVector2D Anchor = FVector2D::ZeroVector;
	double OpenedAt = 0.0;
	struct FStrip
	{
		TStrongObjectPtr<UTexture2D> Texture;
		int32 Frames = 0;
		mutable FSlateBrush Brush;
	};
	FStrip Strips[6];
};
