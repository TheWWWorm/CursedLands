#pragma once
#include "CoreMinimal.h"
#include <string>

struct FGeometry;
class FSlateWindowElementList;

namespace EIGamepadGlyph
{
// Positions, radius and thickness are physical pixels in this widget.
// True only when a face shape was actually submitted to Slate.
bool DrawFace(FSlateWindowElementList& Out,const FGeometry& Geometry,int32 Layer,
    const FString& Token,FVector2D Centre,float Radius,float Thickness,const FLinearColor& Colour);
// PadInput.glyph: art/pad_glyphs/<family>_<button>.png (dpad*.png for every family); null when absent.
// Read from the game's own art folder, as the arena reads its assets.
class UTexture2D* Picture(const std::string& Button,const std::string& Family);
// The picture's file name, without its extension (PadInput.GLYPH).
FString PictureName(const std::string& Button,const std::string& Family);
// Readable localized button names for help; shape characters never reach fonts.
FString ButtonName(const std::string& Button,const std::string& Family);
}
