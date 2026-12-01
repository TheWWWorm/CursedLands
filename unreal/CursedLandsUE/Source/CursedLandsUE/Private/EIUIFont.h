#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"

struct FStandaloneCompositeFont;

// DialogPanel.font for Slate text (the message log and the dialog box):
// Times New Roman, else Liberation Serif or DejaVu Serif from the system's
// fonts; else the engine's Roboto.
namespace EIUIFont
{
// The composite font and the file it was loaded from (null when none).
const TSharedPtr<FStandaloneCompositeFont>& Composite(FString* OutFile = nullptr);
// The font file's hhea ascender and descender per em (0 when unread).
FVector2f Metrics();
// The font at Px pixels to the em (Slate sizes are points at 96 dpi).
FSlateFontInfo Info(int32 Px);
// The engine's Roboto at Px pixels to the em, where the remake uses Godot's plain theme font
// (the FPS counter, the targeting line, default buttons).
FSlateFontInfo Sans(int32 Px);
// Liberation Sans at Px pixels to the em: the wiki's theme font (game/fonts, shipped under
// Resources/WikiFonts with its licence); else Roboto.
FSlateFontInfo WikiSans(int32 Px);
// Its bold, and Liberation Serif: an article's table heads and headings (WikiHtml, WikiPanel._paper_theme).
FSlateFontInfo WikiBold(int32 Px);
FSlateFontInfo WikiSerif(int32 Px);
// Liberation Mono: the developer console's font (GameConsole.FONT), beside it; else Roboto.
FSlateFontInfo ConsoleMono(int32 Px);
// The remake's line pitch at Px: round(ascent) + round(descent), the
// original's GDI tmHeight; Slate's own height adds the line gap.
float LineHeight(int32 Px);
// DialogPanel.TEXT_COLOR and the shadow under it: the dialog box, the camp
// screens and the message log.
inline const FLinearColor TextColor(FColor(0xe4, 0xd7, 0xa7));
// Interface800.GREY: a disabled entry's text.
inline const FLinearColor GreyColor(FColor(0xa0, 0xa0, 0xa0));
inline const FLinearColor ShadowColor(FColor(8, 8, 8));
}
