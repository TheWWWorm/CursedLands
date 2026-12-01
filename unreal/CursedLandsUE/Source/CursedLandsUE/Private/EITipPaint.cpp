#include "EITipPaint.h"

#include "EIOptions.h"
#include "EIUIFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace EITip
{
namespace
{
double LastPress = 0.0;
}

void NotePress()
{
	LastPress = FPlatformTime::Seconds();
}

double LastPressTime()
{
	return LastPress;
}

const FString& Update(FState& S, const FVector2f& Pointer, const FString& Text)
{
	if (LastPress > S.SeenPress)
	{
		S.SeenPress = LastPress;
		S.Timer.press(LastPress);
	}
	S.Timer.delay = float(EIOptions::Get("tooltip_time")) * 0.25f;
	if (S.Timer.update(FPlatformTime::Seconds(), Pointer.X, Pointer.Y, TCHAR_TO_UTF8(*Text)))
	{
		S.Anchor = Pointer;
	}
	S.Shown = S.Timer.shown ? FString(UTF8_TO_TCHAR(S.Timer.text.c_str())) : FString();
	return S.Shown;
}

void Press(FState& S)
{
	S.Timer.press(FPlatformTime::Seconds());
	S.Shown.Reset();
}

int32 Paint(FSlateWindowElementList& Out, int32 Layer, FPxRect Px, const FVector2f& View, const FState& S)
{
	const TSharedPtr<FSlateFontMeasure> Measure =
		FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	if (S.Shown.IsEmpty() || !Measure.IsValid())
	{
		return Layer;
	}
	const float Kx = View.X / 800.0f, Ky = View.Y / 600.0f;
	const FSlateFontInfo Font = EIUIFont::Info(ei::hud::tipFontPx(View.X));
	auto Hex = [](unsigned C) { return FLinearColor(FColor(uint8(C >> 16), uint8(C >> 8), uint8(C))); };
	// TipLayer._wrap: a line wider than the wrap breaks at spaces; the first
	// line's pieces keep the title colour.
	TArray<FString> Paras, Lines;
	int32 TitleLines = 1;
	S.Shown.Replace(TEXT("\r"), TEXT("")).TrimStartAndEnd().ParseIntoArray(Paras, TEXT("\n"), false);
	for (int32 P = 0; P < Paras.Num(); ++P)
	{
		TArray<FString> Words;
		Paras[P].ParseIntoArray(Words, TEXT(" "), false);
		FString Cur;
		for (const FString& Word : Words)
		{
			const FString Next = Cur.IsEmpty() ? Word : Cur + TEXT(" ") + Word;
			if (!Cur.IsEmpty() && float(Measure->Measure(Next, Font).X) > View.X * ei::hud::TipWrap)
			{
				Lines.Add(Cur);
				TitleLines += P == 0 ? 1 : 0;
				Cur = Word;
			}
			else
			{
				Cur = Next;
			}
		}
		Lines.Add(Cur);
	}
	auto LineSize = [&](const FString& L) { return Measure->Measure(L.IsEmpty() ? FString(TEXT("w")) : L, Font); };
	float W = 0.0f, H = 0.0f;
	for (const FString& L : Lines)
	{
		W = FMath::Max(W, float(Measure->Measure(L, Font).X));
		H += float(LineSize(L).Y);
	}
	// TipLayer._draw_tip: the filled box, its 1-pixel frame, the lines at (6, 4) k.
	const ei::hud::Rect B = ei::hud::tipBox(S.Anchor.X, S.Anchor.Y, W, H, View.X, View.Y);
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	const FLinearColor Title = Hex(ei::hud::TipTitle);
	FSlateDrawElement::MakeBox(Out, Layer, Px(B.x, B.y, B.w, B.h), White, ESlateDrawEffect::None, Hex(ei::hud::TipFill));
	FSlateDrawElement::MakeBox(Out, Layer + 1, Px(B.x, B.y, B.w, 1.0f), White, ESlateDrawEffect::None, Title);
	FSlateDrawElement::MakeBox(Out, Layer + 1, Px(B.x, B.y + B.h - 1.0f, B.w, 1.0f), White, ESlateDrawEffect::None, Title);
	FSlateDrawElement::MakeBox(Out, Layer + 1, Px(B.x, B.y, 1.0f, B.h), White, ESlateDrawEffect::None, Title);
	FSlateDrawElement::MakeBox(Out, Layer + 1, Px(B.x + B.w - 1.0f, B.y, 1.0f, B.h), White, ESlateDrawEffect::None, Title);
	float Y = B.y + 4.0f * Ky;
	for (int32 I = 0; I < Lines.Num(); ++I)
	{
		const FVector2D Ls = LineSize(Lines[I]);
		FSlateDrawElement::MakeText(Out, Layer + 2, Px(B.x + 6.0f * Kx, Y, float(Ls.X) + 4.0f, float(Ls.Y)), Lines[I], Font, ESlateDrawEffect::None,
			I < TitleLines ? Title : Hex(ei::hud::TipBody));
		Y += float(Ls.Y);
	}
	return Layer + 2;
}
}  // namespace EITip
