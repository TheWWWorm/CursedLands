// CampaignChoices.style_button (ui/campaign_choices.gd): the main menu's plain buttons in the original
// interface's stone, the "campinfo" surface tiled inside the "saveload" plate's carved rim, the
// interface font, grey at rest and the text colour when lit. Rasterized at the drawn size.
#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SLeafWidget.h"

class UTexture2D;

class SEIStoneButton : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIStoneButton) : _LayoutUnits(false) {}
	SLATE_ATTRIBUTE(FString, Text)
	SLATE_ATTRIBUTE(bool, Lit)  // a toggled choice stays lit
	SLATE_ATTRIBUTE(FVector2D, Pixels)  // its size in viewport pixels
	SLATE_ATTRIBUTE(float, Scale)  // the layout's scale: 20 px type, 7 x 12 px rim at 1
	SLATE_ATTRIBUTE(int32, TextPixels)  // the type's size at scale 1 (0: 20 px)
	SLATE_ARGUMENT(bool, LayoutUnits)  // Pixels and Scale are in Slate units, not the window's pixels
	SLATE_EVENT(FSimpleDelegate, OnClicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void SetTextures(UTexture2D* Saveload, UTexture2D* Campinfo);
	FString Label() const { return Text.Get(); }
	// The plate alone, for a widget that paints its own buttons: at Origin (window pixels from the widget) of Size.
	static void PaintPlate(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, FVector2f Origin, FVector2f Size, float K, float Light,
		const FSlateBrush& Rim, const FSlateBrush& Face);
	virtual FVector2D ComputeDesiredSize(float LayoutScale) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonUp(const FGeometry& G, const FPointerEvent& E) override;

private:
	TAttribute<FString> Text;
	TAttribute<bool> Lit;
	TAttribute<FVector2D> Pixels;
	TAttribute<float> Scale;
	TAttribute<int32> TextPixels;
	bool bLayoutUnits = false;
	FSimpleDelegate Clicked;
	FSlateBrush Rim, Face;
	bool bPressed = false;
};

// SettingsDialog's surface: Interface800.PANEL under the carved 5-unit frame of the saveload sheet.
class SEICarvedPanel : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEICarvedPanel) {}
	SLATE_ATTRIBUTE(float, Scale)  // Slate units a dialog unit
	SLATE_END_ARGS()
	void Construct(const FArguments& InArgs);
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;

private:
	TAttribute<float> Scale;
	FSlateBrush Rim;
};

namespace EIStone
{
// The interface's own sheets, kept for the life of the game.
UTexture2D* RimSheet();
UTexture2D* FaceSheet();
// SettingsDialog.make_button: a stone plate as wide as its label and 46 dialog units high, in the
// dialog's serif. S is Slate units a dialog unit.
TSharedRef<SWidget> Button(const TAttribute<FString>& Label, FName Tag, float S, FSimpleDelegate Action,
	TAttribute<bool> Enabled = true, TAttribute<bool> Lit = false, int32 Px = 22);
}
