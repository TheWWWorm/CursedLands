#pragma once
#include "CoreMinimal.h"
#include "EIFormats_gamepad.h"
#include "Widgets/SLeafWidget.h"

// Physical-pixel Slate text and line geometry; no raster icon enlargement.
// Labels are gameplay command labels, never internal action/item IDs.
class SEIGamepadWheel : public SLeafWidget
{
  public:
    SLATE_BEGIN_ARGS(SEIGamepadWheel) {}
    SLATE_END_ARGS()
    void Construct(const FArguments &)
    {
        SetVisibility(EVisibility::HitTestInvisible);
    }
    // PadWheel's entry: its label (the centre), a short sector caption, the tip below, greyed when disabled,
    // the "on" arc (the current weapon, gait or pending spell), its own angle (-1: evenly spaced).
    struct FItem
    {
        FString Label;
        TFunction<void()> Run;
        FString Short, Tip;
        bool bEnabled = true, bOn = false;
        double Angle = -1.0;
        TWeakObjectPtr<class UTexture2D> Icon;  // its picture; a strip of IconFrames 32 px frames
        int32 IconFrames = 1;
        bool bCaption = false;  // the short label under the picture (an aimed part)
        FString ItemId;                      // PadWheel._place_items: an item's model (ItemView), turning while picked
        TWeakObjectPtr<class UObject> Model;  // its view's material, set by the subsystem each frame
    };
    mutable float CellPixels = 0.0f;  // the last paint's cell size (the item views are rendered at 1.7 cells)
    double OpenedAt = 0.0;
    float HintsFromBottom = 128.0f;  // the strip's baseline over the bottom, in k (128 the field, 14 the signpost)
    mutable TArray<FSlateBrush> IconBrushes;
    // PadPrompts.draw_hints: [glyph] text pairs on a dark strip, `Bottom` its baseline centre.
    void PaintHints(const FGeometry& G, FSlateWindowElementList& Out, int32 L, FVector2D Bottom, float K) const;
    TArray<FString> Pages;  // the page names, PageShown bracketed (PadWheel.pages, PadWheel.page)
    int32 PageShown = 0;
    double AngleOf(int32 I) const
    {
        return Items.IsValidIndex(I) && Items[I].Angle >= 0.0 ? Items[I].Angle : 360.0 * I / FMath::Max(1, Items.Num());
    }
    TArray<FItem> Items;
    TArray<TPair<FString, FString>> Prompts;  // PadPrompts' hints: the button(s) ("A", "LB+RB") and the label
    TSet<int32> PromptsOff;                   // the hints drawn greyed (their third field false)
    FString GlyphFamily = TEXT("xbox");       // PadInput.family: whose glyph pictures the hints show
    mutable TMap<FString, FSlateBrush> GlyphBrushes;
    FString Title, Family;
    bool bOpen = false, bDriving = false, bNeutral = false, bUi = false;
    bool bFlicked = false;  // the stick or the D-pad chose since the wheel opened (AUD-8467cc2)
    int32 Selected = -1, Page = 0, PaintedItems = 0;
    mutable uint64 PaintedFrame = 0;
    mutable TArray<FBox2D> Bounds;
    std::string Opener;
    ei::pad::WheelPages KeptPages;  // PadField._page: each wheel's last page on this field (PAR-a6e0e27)
    virtual FVector2D ComputeDesiredSize(float) const override
    {
        return FVector2D(800, 600);
    }
    virtual int32 OnPaint(const FPaintArgs &, const FGeometry &G, const FSlateRect &,
                          FSlateWindowElementList &Out, int32 Layer, const FWidgetStyle &,
                          bool) const override;
    void Choose(ei::pad::Vec Stick);
    // PadWheel._draw: the disc, the sectors, the rims, the pointer, the captions, the title and pages, the centre
    // label, the tip and the button hints under the wheel.
    void PaintOpen(const FGeometry& G, FSlateWindowElementList& Out, int32 L) const;
    mutable bool bWheelTextFits = true;
};
