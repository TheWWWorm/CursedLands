#pragma once

#include "CoreMinimal.h"
#include "EIFormats_hud.h"
#include "Rendering/DrawElements.h"

// GameData.TipLayer for the Slate screens (the message box, the Load / Save
// screen, the zone objectives, the travel map), as the camp screen draws it:
// the edition's whole tip text after the pointer has rested
// (ei::hud::TipTimer, option tooltip_time x 0.25 s), its first line in the
// title colour and the rest in the body colour, wrapped at ei::hud::TipWrap
// of the view, in ei::hud::tipBox at the pointer.
namespace EITip
{
// A rectangle in the widget's pixels to its paint geometry.
using FPxRect = TFunctionRef<FPaintGeometry(float X, float Y, float W, float H)>;

struct FState
{
	double SeenPress = 0.0;  // the last global press this tip has taken
	ei::hud::TipTimer Timer;
	FVector2f Anchor = FVector2f::ZeroVector;
	FString Shown;  // the tip on screen (empty: none)
};
// TipLayer._process: Text is the tip under the pointer now (empty: none);
// Pointer in the widget's pixels. Returns the tip to show.
const FString& Update(FState& S, const FVector2f& Pointer, const FString& Text);
// A press or key hides it and restarts the wait.
void Press(FState& S);
// TipLayer._input: any key or mouse-button press anywhere hides every tip and restarts its wait (noted by the
// Slate input observer; each tip takes it on its next Update).
void NotePress();
double LastPressTime();
// Paints S.Shown at its anchor in a view of View pixels; returns the layer above it.
int32 Paint(FSlateWindowElementList& Out, int32 Layer, FPxRect Px, const FVector2f& View, const FState& S);
}
