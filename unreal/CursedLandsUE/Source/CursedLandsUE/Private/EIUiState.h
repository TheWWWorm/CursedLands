// Test-only recorder of what the interface draws, the Unreal half of the UI state
// comparison (tools/parity/ui_state.py; Godot's half is godot/ei_ui_rec.gd). AEIHUD's
// canvas helpers report here during the one captured frame; Slate's draw elements are read
// from the window's element list after that frame's paint. Off, each hook is a test of a bool.
#pragma once

#include "CoreMinimal.h"

class FCanvasTextItem;
class FCanvasTileItem;
class FCanvasTriangleItem;
class UTexture;
struct FCanvasUVTri;
struct FSlateFontInfo;

namespace ei
{
struct Image;
}

namespace EIUiState
{
extern bool GEnabled;    // -EIUiStates= given: textures keep their names and pixels
extern bool GRecording;  // the captured frame

inline bool Recording() { return GRecording; }

// EIUnreal::MakeTexture: the name and pixels of a texture for its later draws.
void RegisterTexture(const UTexture* Texture, const ei::Image& Image);

void CanvasRect(const FLinearColor& Color, float X, float Y, float W, float H);
void CanvasLine(const FLinearColor& Color, float X0, float Y0, float X1, float Y1);
void CanvasTile(const FCanvasTileItem& Item);
void CanvasTriangles(const FCanvasTriangleItem& Item);
void CanvasText(const FString& Text, const FLinearColor& Color, float X, float Y, const FSlateFontInfo& Font);
// A standard text widget: Slate's shaped text elements hold glyphs, not the string.
void WidgetText(const FString& Text, const FLinearColor& Color, const FSlateFontInfo& Font, float Scale, float X, float Y, float W, float H, int32 Layer);
// A line a panel draws word by word at the font's true widths: the whole line, in its place.
void WidgetLine(const FString& Text, const FLinearColor& Color, const FSlateFontInfo& Font, float X, float Y, float W, float H, int32 Layer);
// A picture a panel draws as strokes (the wiki's icons): its name and place.
void WidgetPicture(const FString& Name, float X, float Y, float W, float H, int32 Layer);
// Single glyphs painted in this box this frame are parts of lines already given to WidgetLine.
void WidgetGlyphs(const FBox2f& Box);
// A standard widget that takes clicks: its hit rectangle in window pixels.
void WidgetButton(const FString& Role, bool bEnabled, float X, float Y, float W, float H, int32 Layer);

// Starts a capture: the next engine frame's canvas and Slate draws are kept.
void Begin();
// Ends it and writes <Path> as ui_state.py reads it.
void Finish(const FString& Path, const FString& State, const TArray<FString>& Panels);
int32 ElementCount();
}  // namespace EIUiState
