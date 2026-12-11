#include "EIGamepadWheel.h"
#include "EIGamepadGlyph.h"
#include "Engine/Texture2D.h"
#include "EIFormats_gamepad.h"
#include "EIUIFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

void SEIGamepadWheel::Choose(ei::pad::Vec Stick)
{
    if (Stick.length() < .3)
        bNeutral = true;
    if (!bNeutral)
        return;
    if (Stick.length() >= .3)
        bFlicked = true;
    std::vector<double> Angles;
    for (int32 I = 0; I < Items.Num(); ++I)
        Angles.push_back(AngleOf(I));
    Selected = ei::pad::wheelSector(Stick, Angles, Selected);
}
int32 SEIGamepadWheel::OnPaint(const FPaintArgs &, const FGeometry &G, const FSlateRect &,
                               FSlateWindowElementList &Out, int32 L, const FWidgetStyle &, bool) const
{
    Bounds.Reset();
    PaintedFrame = GFrameCounter;
    if (!bDriving)
        return L;
    const float Dpi = G.Scale;
    const FVector2D Size = G.GetLocalSize() * Dpi;
    const float K = float(Size.Y / 720.);
    const FSlateBrush *White = FCoreStyle::Get().GetBrush("WhiteBrush");
    auto Geo = [&](FVector2D P, FVector2D S)
    { return G.ToPaintGeometry(FVector2f(S), FSlateLayoutTransform(1 / Dpi, FVector2f(P / Dpi))); };
    auto Box = [&](FVector2D P, FVector2D S, FLinearColor C)
    { FSlateDrawElement::MakeBox(Out, L, Geo(P, S), White, ESlateDrawEffect::None, C); };
    auto Text = [&](const FString &Value, FVector2D Centre, float Limit, FLinearColor C)
    {
        const FSlateFontInfo Font = EIUIFont::Info(FMath::Max(12, FMath::RoundToInt(18 * K)));
        auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
        TArray<FString> Lines;
        FString Current;
        // Split at word boundaries, and split an unusually long word only when
        // necessary. Text remains at its authored physical size in every locale.
        TArray<FString> Words;
        Value.ParseIntoArray(Words, TEXT(" "), true);
        for (const FString &Word : Words)
        {
            FString Candidate = Current.IsEmpty() ? Word : Current + TEXT(" ") + Word;
            if (Measure->Measure(Candidate, Font).X <= Limit)
            {
                Current = Candidate;
                continue;
            }
            if (!Current.IsEmpty())
            {
                Lines.Add(Current);
                Current.Reset();
            }
            for (TCHAR Ch : Word)
            {
                Candidate = Current + FString::Chr(Ch);
                if (Measure->Measure(Candidate, Font).X > Limit && !Current.IsEmpty())
                {
                    Lines.Add(Current);
                    Current.Reset();
                }
                Current.AppendChar(Ch);
            }
        }
        if (!Current.IsEmpty())
            Lines.Add(Current);
        const float Height = float(Measure->Measure(TEXT("Ag"), Font).Y);
        for (int32 I = 0; I < Lines.Num(); ++I)
        {
            const FVector2D S = Measure->Measure(Lines[I], Font);
            const FVector2D P = Centre + FVector2D(-S.X * .5, (I - Lines.Num() * .5) * Height);
            Bounds.Add(FBox2D(P, P + S));
            FSlateDrawElement::MakeText(Out, L + 2, Geo(P + FVector2D(K, K), S), Lines[I], Font,
                                        ESlateDrawEffect::None, FLinearColor::Black);
            FSlateDrawElement::MakeText(Out, L + 3, Geo(P, S), Lines[I], Font, ESlateDrawEffect::None, C);
        }
    };
    const FLinearColor Ink(.94, .87, .68, 1);
    if (bOpen)
    {
        PaintOpen(G, Out, L);
        return L + 6;
    }
    // PadPrompts: the field's hint strip 128 k over the bottom (k = height / 600). Screens have none (PadUI).
    PaintHints(G, Out, L, FVector2D(Size.X * 0.5, Size.Y - HintsFromBottom * Size.Y / 600.0), float(Size.Y / 600.0));
    return L + 4;
}

namespace
{
// PadWheel's colours (sRGB, as Godot's Color8) and Interface800's panel and bar.
const FColor WheelBronze(176, 124, 50), WheelBronzeHi(238, 204, 128), WheelBronzeDark(58, 38, 12), WheelCell(24, 15, 4, 235);
const FColor WheelPanel(0, 0, 0, 0xa0), WheelBar(0xa0, 0x68, 0x00, 0xc8);
constexpr float WheelInnerRatio = 0.52f;
FColor WheelDarkened(FColor C, float By)
{
    return FColor(uint8(C.R * (1 - By)), uint8(C.G * (1 - By)), uint8(C.B * (1 - By)), C.A);
}
}

void SEIGamepadWheel::PaintOpen(const FGeometry& G, FSlateWindowElementList& Out, int32 L) const
{
    const float Dpi = G.Scale;
    const FVector2D Size = FVector2D(G.GetLocalSize()) * Dpi;
    // _geom: r = a quarter of the short side, the centre 6 % of the height above the middle, the cell by count.
    const float R = float(FMath::Min(Size.X, Size.Y)) * 0.25f;
    const FVector2D C = Size * 0.5 + FVector2D(0, -Size.Y * 0.06);
    const float CellSize = R * (Items.Num() <= 8 ? 0.34f : 0.29f);
    const float K = float(FMath::Max(FMath::Min(Size.X, Size.Y), 1.0) / 600.0);  // UiScale.by_min_side
    const auto Geo = [&](FVector2D P, FVector2D S) { return G.ToPaintGeometry(FVector2f(S), FSlateLayoutTransform(1 / Dpi, FVector2f(P / Dpi))); };
    const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
    const FSlateResourceHandle WhiteHandle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*White);
    const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const auto Fan = [&](int32 Layer, const FVector2D& Middle, const TArray<FVector2D>& Rim, const FColor& Color)
    {
        TArray<FSlateVertex> Verts;
        TArray<SlateIndex> Indices;
        const auto Vertex = [&](const FVector2D& P)
        {
            FSlateVertex V;
            V.Position = FVector2f(G.LocalToAbsolute(FVector2f(P / Dpi)));
            V.Color = Color;
            V.TexCoords[0] = V.TexCoords[1] = 0.5f;
            V.TexCoords[2] = V.TexCoords[3] = 1.0f;
            Verts.Add(V);
        };
        Vertex(Middle);
        for (const FVector2D& P : Rim) Vertex(P);
        for (int32 I = 1; I + 1 < Verts.Num(); ++I)
        {
            Indices.Add(0);
            Indices.Add(SlateIndex(I));
            Indices.Add(SlateIndex(I + 1));
        }
        FSlateDrawElement::MakeCustomVerts(Out, Layer, WhiteHandle, Verts, Indices, nullptr, 0, 0);
    };
    const auto Line = [&](int32 Layer, const TArray<FVector2D>& Points, const FColor& Color, float Width)
    {
        TArray<FVector2f> P;
        for (const FVector2D& Q : Points) P.Add(FVector2f(Q));
        FSlateDrawElement::MakeLines(Out, Layer, G.ToPaintGeometry(FVector2f(Size), FSlateLayoutTransform(1 / Dpi, FVector2f::ZeroVector)), P, ESlateDrawEffect::None, FLinearColor(Color), true, Width);
    };
    const auto Dir = [](double Degrees) { const double A = FMath::DegreesToRadians(Degrees); return FVector2D(FMath::Sin(A), -FMath::Cos(A)); };
    const auto Circle = [&](float Radius)
    {
        TArray<FVector2D> Rim;
        for (int32 I = 0; I <= 96; ++I) Rim.Add(C + Dir(360.0 * I / 96) * Radius);
        return Rim;
    };
    // Godot's draw_string: the baseline at y, centred in [x, x + width].
    const auto Text = [&](int32 Layer, const FString& Value, FVector2D Baseline, int32 Px, const FLinearColor& Color, float Width)
    {
        const FSlateFontInfo Font = EIUIFont::Info(Px);
        const FVector2D S = Measure->Measure(Value, Font);
        const float Ascent = float(Measure->GetMaxCharacterHeight(Font) + Measure->GetBaseline(Font));
        const FVector2D P(Baseline.X + (Width - S.X) * 0.5, Baseline.Y - Ascent);
        if (S.X > Width + 1.0f || P.X < 0 || P.Y < 0 || P.X + S.X > Size.X || P.Y + S.Y > Size.Y) bWheelTextFits = false;
        Bounds.Add(FBox2D(P, P + S));
        FSlateDrawElement::MakeText(Out, Layer, Geo(P, S), Value, Font, ESlateDrawEffect::None, Color);
    };
    const auto Wrap = [&](const FString& Value, int32 Px, float Width)
    {
        const FSlateFontInfo Font = EIUIFont::Info(Px);
        TArray<FString> Lines, Paras;
        Value.ParseIntoArray(Paras, TEXT("\n"), false);
        for (const FString& Para : Paras)
        {
            TArray<FString> Words;
            Para.ParseIntoArray(Words, TEXT(" "), true);
            FString Current;
            for (const FString& Word : Words)
            {
                const FString T = Current.IsEmpty() ? Word : Current + TEXT(" ") + Word;
                if (!Current.IsEmpty() && Measure->Measure(T, Font).X > Width)
                {
                    Lines.Add(Current);
                    Current = Word;
                }
                else Current = T;
            }
            if (!Current.IsEmpty()) Lines.Add(Current);
        }
        return Lines;
    };
    const auto Widest = [&](const TArray<FString>& Lines, int32 Px)
    {
        float W = 0;
        for (const FString& S : Lines) W = FMath::Max(W, float(Measure->Measure(S, EIUIFont::Info(Px)).X));
        return W;
    };
    bWheelTextFits = true;
    const FLinearColor Ink = EIUIFont::TextColor, Grey = EIUIFont::GreyColor;
    // The backing disc, the sectors (nearest-angle bounds, as flick picks), the rims.
    const float Inner = R * WheelInnerRatio, Outer = R + CellSize * 1.3f;
    Fan(L, C, Circle(R + CellSize * 1.35f), WheelPanel);
    for (int32 I = 0; I < Items.Num(); ++I)
    {
        double Before = 360.0, After = 360.0;
        for (int32 J = 0; J < Items.Num(); ++J)
        {
            if (J == I) continue;
            Before = FMath::Min(Before, FMath::Fmod(AngleOf(I) - AngleOf(J) + 720.0, 360.0));
            After = FMath::Min(After, FMath::Fmod(AngleOf(J) - AngleOf(I) + 720.0, 360.0));
        }
        const double Start = AngleOf(I) - Before * 0.5, End = AngleOf(I) + After * 0.5;
        TArray<FVector2D> Edge;
        for (int32 Step = 0; Step <= 16; ++Step) Edge.Add(C + Dir(FMath::Lerp(Start, End, Step / 16.0)) * Outer);
        for (int32 Step = 0; Step <= 16; ++Step) Edge.Add(C + Dir(FMath::Lerp(End, Start, Step / 16.0)) * Inner);
        const bool bSel = I == Selected;
        FColor Fill = bSel ? WheelBar : WheelCell;
        if (!Items[I].bEnabled) Fill = WheelDarkened(Fill, 0.45f);
        TArray<FVector2D> Closed = Edge;
        Closed.Add(Edge[0]);
        Fan(L + 1, C + Dir(AngleOf(I)) * (Inner + Outer) * 0.5, Closed, Fill);
        Line(L + 2, Closed, bSel ? WheelBronzeHi : WheelBronze, (bSel ? 2.5f : 1.5f) * K);
        if (Items[I].bOn)
        {
            // The equipped weapon / current gait keeps its arc after the focus moves.
            TArray<FVector2D> Arc;
            const double A0 = Start + FMath::RadiansToDegrees(0.03), A1 = End - FMath::RadiansToDegrees(0.03);
            for (int32 Step = 0; Step <= 32; ++Step) Arc.Add(C + Dir(FMath::Lerp(A0, A1, Step / 32.0)) * (Outer - 4.0f * K));
            Line(L + 3, Arc, WheelBronzeHi, 3.0f * K);
        }
    }
    Line(L + 2, Circle(R + CellSize * 1.35f), WheelBronzeDark, 4.0f * K);
    Line(L + 2, Circle(Outer), WheelBronze, 1.5f * K);
    Line(L + 2, Circle(Inner), WheelBronze, 1.5f * K);
    // The selection's pointer from the centre.
    if (Items.IsValidIndex(Selected))
    {
        const FVector2D D = Dir(AngleOf(Selected)), Side = FVector2D(-D.Y, D.X) * 7.0f * K, Tip = C + D * (Inner + 6.0f * K);
        Fan(L + 3, Tip, {Tip + D * 9.0f * K, Tip + Side, Tip - Side, Tip + D * 9.0f * K}, WheelBronzeHi);
    }
    // Each sector's picture (a cursor strip, animated when picked, or a spell icon) with its caption, else the
    // short caption: 13 x k, narrowed to two lines inside 1.8 cells.
    IconBrushes.SetNum(Items.Num());
    CellPixels = CellSize;
    for (int32 I = 0; I < Items.Num(); ++I)
    {
        const FVector2D P = C + Dir(AngleOf(I)) * R;
        if (UObject* Model = Items[I].Model.Get())
        {
            // PadWheel._place_items: the model 1.7 cells across round the cell, greyed when disabled.
            FSlateBrush& Brush = IconBrushes[I];
            Brush.DrawAs = ESlateBrushDrawType::Image;
            Brush.SetResourceObject(Model);
            Brush.SetUVRegion(FBox2f(FVector2f(0, 0), FVector2f(1, 1)));
            const float S = CellSize * 1.7f;
            Brush.ImageSize = FVector2D(S, S);
            FSlateDrawElement::MakeBox(Out, L + 4, Geo(P - FVector2D(S, S) * 0.5, FVector2D(S, S)), &Brush, ESlateDrawEffect::None,
                Items[I].bEnabled ? FLinearColor::White : FLinearColor(0.45f, 0.45f, 0.45f));
            continue;
        }
        if (UTexture2D* Tex = Items[I].Icon.Get())
        {
            FSlateBrush& Brush = IconBrushes[I];
            Brush.DrawAs = ESlateBrushDrawType::Image;
            Brush.SetResourceObject(Tex);
            Brush.ImageSize = FVector2D(32, 32);
            const int32 Frames = FMath::Max(1, Items[I].IconFrames);
            const int32 Frame = I == Selected ? int32((FPlatformTime::Seconds() - OpenedAt) / 0.125) % Frames : 0;
            Brush.SetUVRegion(FBox2f(FVector2f(float(Frame) / Frames, 0), FVector2f(float(Frame + 1) / Frames, 1)));
            const bool bCaption = Items[I].bCaption;
            const float S = CellSize * (bCaption ? 0.95f : 1.25f);
            const FVector2D Centre = bCaption ? P - FVector2D(0, CellSize * 0.18f) : P;
            FSlateDrawElement::MakeBox(Out, L + 4, Geo(Centre - FVector2D(S, S) * 0.5, FVector2D(S, S)), &Brush, ESlateDrawEffect::None,
                Items[I].bEnabled ? FLinearColor::White : FLinearColor(0.4f, 0.4f, 0.4f));
            if (bCaption)
                Text(L + 4, Items[I].Short, FVector2D(P.X - CellSize, P.Y + CellSize * 0.68f), FMath::Max(10, int32(12.0f * K)), Items[I].bEnabled ? Ink : Grey, CellSize * 2.0f);
            continue;
        }
        const FString Short = Items[I].Short.IsEmpty() ? Items[I].Label : Items[I].Short;
        int32 Px = FMath::Max(8, int32(13.0f * K));
        TArray<FString> Lines = Wrap(Short, Px, CellSize * 1.8f);
        while (Px > 8 && (Lines.Num() > 2 || Widest(Lines, Px) > CellSize * 1.8f))
        {
            --Px;
            Lines = Wrap(Short, Px, CellSize * 1.8f);
        }
        float Y = float(P.Y) + Px * 0.35f - (Lines.Num() - 1) * Px * 0.575f;
        for (const FString& S : Lines)
        {
            Text(L + 4, S, FVector2D(P.X - CellSize, Y), Px, Items[I].bEnabled ? Ink : Grey, CellSize * 2.0f);
            Y += Px * 1.15f;
        }
    }
    // The title and the page names over the wheel.
    const float Top = float(C.Y) - R - CellSize * 1.35f - 10.0f * K;
    if (!Title.IsEmpty())
        Text(L + 4, Title, FVector2D(C.X - 300.0f * K, Top - (Pages.Num() > 1 ? 22.0f * K : 0.0f)), FMath::Max(1, int32(18.0f * K)), Ink, 600.0f * K);
    if (Pages.Num() > 1)
    {
        TArray<FString> Parts;
        for (int32 I = 0; I < Pages.Num(); ++I) Parts.Add(I == PageShown ? TEXT("[") + Pages[I] + TEXT("]") : Pages[I]);
        Text(L + 4, FString::Join(Parts, TEXT("   ")), FVector2D(C.X - 300.0f * K, Top), int32(14.0f * K), Ink, 600.0f * K);
    }
    // The picked entry's label in the centre and its tip below the wheel.
    if (Items.IsValidIndex(Selected))
    {
        const FItem& Cur = Items[Selected];
        const int32 Px = int32(15.0f * K);
        const float LineHeight = Px * 1.15f;
        const TArray<FString> Lines = Wrap(Cur.Label, Px, R * 0.95f);
        float Y = float(C.Y) - (Lines.Num() - 1) * LineHeight * 0.5f + Px / 3.0f;
        for (const FString& S : Lines)
        {
            Text(L + 4, S, FVector2D(C.X - R * 0.5f, Y), Px, Cur.bEnabled ? Ink : Grey, R);
            Y += LineHeight;
        }
        if (!Cur.Tip.IsEmpty())
        {
            const int32 TipPx = int32(13.0f * K);
            const float TipHeight = FMath::Max(TipPx * 1.15f, 15.0f * K);
            float TY = float(C.Y) + R + CellSize * 1.35f + 58.0f * K;
            TArray<FString> TipLines = Wrap(Cur.Tip, TipPx, 520.0f * K);
            if (TipLines.Num() > 4) TipLines.SetNum(4);
            const float TW = Widest(TipLines, TipPx);
            FSlateDrawElement::MakeBox(Out, L + 2, Geo(FVector2D(C.X - TW * 0.5f - 10.0f * K, TY - TipHeight), FVector2D(TW + 20.0f * K, TipLines.Num() * TipHeight + 8.0f * K)),
                White, ESlateDrawEffect::None, FLinearColor(WheelPanel));
            for (const FString& S : TipLines)
            {
                Text(L + 4, S, FVector2D(C.X - 260.0f * K, TY), TipPx, Ink, 520.0f * K);
                TY += TipHeight;
            }
        }
    }
    // PadPrompts.draw_hints right under the wheel.
    PaintHints(G, Out, L, FVector2D(C.X, C.Y + R + CellSize * 1.35f + 34.0f * K), K);
}

void SEIGamepadWheel::PaintHints(const FGeometry& G, FSlateWindowElementList& Out, int32 L, FVector2D Bottom, float K) const
{
    if (Prompts.Num() == 0)
        return;
    const float Dpi = G.Scale;
    const auto Geo = [&](FVector2D P, FVector2D S) { return G.ToPaintGeometry(FVector2f(S), FSlateLayoutTransform(1 / Dpi, FVector2f(P / Dpi))); };
    const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
    const int32 Px = FMath::Max(1, int32(13.0f * K));
    const FSlateFontInfo Font = EIUIFont::Info(Px);
    const float Ascent = float(Measure->GetMaxCharacterHeight(Font) + Measure->GetBaseline(Font));
    const float GlyphSize = 22.0f * K, Gap = 14.0f * K;
    TArray<float> Widths;
    TArray<TArray<FString>> Buttons;
    float Total = 0;
    for (const TPair<FString, FString>& P : Prompts)
    {
        const float W = float(Measure->Measure(P.Value, Font).X);
        Widths.Add(W);
        TArray<FString>& Parts = Buttons.AddDefaulted_GetRef();
        P.Key.ParseIntoArray(Parts, TEXT("+"), true);
        if (Parts.IsEmpty()) Parts.Add(P.Key);
        Total += float(Parts.Num()) * (GlyphSize + 2.0f * K) + 3.0f * K + W + Gap;
    }
    Total -= Gap;
    float X = float(Bottom.X) - Total * 0.5f;
    const float Y = float(Bottom.Y);
    FSlateDrawElement::MakeBox(Out, L + 2, Geo(FVector2D(X - 10.0f * K, Y - GlyphSize - 4.0f * K), FVector2D(Total + 20.0f * K, GlyphSize + 8.0f * K)),
        White, ESlateDrawEffect::None, FLinearColor(0, 0, 0, 0.45f));
    const std::string HintFamily = TCHAR_TO_UTF8(*GlyphFamily);
    for (int32 I = 0; I < Prompts.Num(); ++I)
    {
        // PadPrompts.draw_hints: a hint whose third field is false draws its glyph at (0.45, 0.45, 0.45, 0.8) and its
        // label in Interface800.GREY (PAR-0bb11eb).
        const bool bOn = !PromptsOff.Contains(I);
        const FLinearColor Tint = bOn ? FLinearColor::White : FLinearColor(0.45f, 0.45f, 0.45f, 0.8f);
        const FLinearColor Ink = bOn ? EIUIFont::TextColor : EIUIFont::GreyColor;
        // PadPrompts.draw_hints: each button's PadInput.glyph picture, else its label (the PlayStation shapes drawn).
        for (const FString& Button : Buttons[I])
        {
            const std::string Name = TCHAR_TO_UTF8(*Button);
            const FVector2D Icon(X + GlyphSize * 0.5f, Y - GlyphSize * 0.5f);
            const float R = GlyphSize * 0.5f - K;  // the glyph's radius; its bounds one K wider
            if (UTexture2D* Picture = EIGamepadGlyph::Picture(Name, HintFamily))
            {
                FSlateBrush& Brush = GlyphBrushes.FindOrAdd(Button + TEXT("|") + GlyphFamily);
                Brush.SetResourceObject(Picture);
                Brush.ImageSize = FVector2D(GlyphSize, GlyphSize);
                FSlateDrawElement::MakeBox(Out, L + 4, Geo(FVector2D(X, Y - GlyphSize), FVector2D(GlyphSize, GlyphSize)), &Brush, ESlateDrawEffect::None, Tint);
                Bounds.Add(FBox2D(FVector2D(X, Y - GlyphSize), FVector2D(X + GlyphSize, Y)));
            }
            else
            {
                const FString Label = UTF8_TO_TCHAR(ei::pad::label(Name, HintFamily).c_str());
                if (EIGamepadGlyph::DrawFace(Out, G, L + 4, Label, Icon, R, 2.0f * K, EIUIFont::TextColor))
                    Bounds.Add(FBox2D(Icon - FVector2D(R + K, R + K), Icon + FVector2D(R + K, R + K)));
                else
                {
                    const FVector2D S(Measure->Measure(Label, Font));
                    const FVector2D At(X, Y - 4.0f * K - Ascent);
                    Bounds.Add(FBox2D(At, At + S));
                    FSlateDrawElement::MakeText(Out, L + 4, Geo(At, S), Label, Font, ESlateDrawEffect::None, EIUIFont::TextColor);
                }
            }
            X += GlyphSize + 2.0f * K;
        }
        X += 3.0f * K;
        const FVector2D S(Widths[I], Measure->Measure(Prompts[I].Value, Font).Y);
        const FVector2D At(X, Y - 4.0f * K - Ascent);
        Bounds.Add(FBox2D(At, At + S));
        FSlateDrawElement::MakeText(Out, L + 4, Geo(At, S), Prompts[I].Value, Font, ESlateDrawEffect::None, Ink);
        X += Widths[I] + Gap;
    }
}
