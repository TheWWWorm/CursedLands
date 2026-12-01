#pragma once
// Option pad_light (PadInput.light): the light bar of each connected DualSense or
// DualShock 4 shows a colour (ei::padlight). Windows writes SDL's HID output reports
// on a worker, only when the colour changes; other platforms do nothing.
#include "CoreMinimal.h"
#include "EIFormats_padlight.h"

namespace EIPadLight
{
void Set(const ei::padlight::Rgb& Colour);
// Smoke reports: the last colour asked for, reports written, Sony pads found by the last write.
ei::padlight::Rgb Last();
int32 Writes();
int32 Pads();
}
