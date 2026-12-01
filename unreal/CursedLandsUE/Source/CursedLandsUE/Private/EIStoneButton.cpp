#include "EIStoneButton.h"

#include "EIFormats_talk.h"
#include "EISaveScreens.h"
#include "EIUIFont.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Styling/CoreStyle.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"

namespace
{
const FLinearColor GreyText(FColor(0xa0, 0xa0, 0xa0));  // Interface800.GREY
}

void SEIStoneButton::Construct(const FArguments& InArgs)
{
	Text = InArgs._Text;
	Lit = InArgs._Lit;
	Pixels = InArgs._Pixels;
	Scale = InArgs._Scale;
	TextPixels = InArgs._TextPixels;
	bLayoutUnits = InArgs._LayoutUnits;
	Clicked = InArgs._OnClicked;
	// A D-pad target in a panel built from controls; A clicks it through the pointer (AUD-9460209).
	AddMetadata(MakeShared<FEIPadTargetMeta>());
}

void SEIStoneButton::SetTextures(UTexture2D* Saveload, UTexture2D* Campinfo)
{
	Rim.SetResourceObject(Saveload);
	Face.SetResourceObject(Campinfo);
	Rim.ImageSize = FVector2f(256.0f, 256.0f);
	Face.ImageSize = FVector2f(256.0f, 256.0f);
}

FVector2D SEIStoneButton::ComputeDesiredSize(float LayoutScale) const
{
	// LayoutScale is not the window's DPI: Slate units are the window's pixels over its scale, last painted.
	const float Dpi = GetCachedGeometry().Scale > 0.01f ? GetCachedGeometry().Scale : 1.0f;
	return bLayoutUnits ? Pixels.Get() : Pixels.Get() / FMath::Max(Dpi, 0.01f);
}

void SEIStoneButton::PaintPlate(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, FVector2f Origin, FVector2f Size, float K, float Light,
	const FSlateBrush& Rim, const FSlateBrush& Face)
{
	// Pieces of a 256-unit sheet, repeated at their source scale, never stretched; the sheets are as stored,
	// the regions from the top as the remake's flipped pictures.
	const FVector2f Abs = G.GetAbsolutePosition() + Origin;
	const FColor Vertex = FLinearColor(Light, Light, Light, 1.0f).ToFColor(false);
	auto Tile = [&](const FSlateBrush& Sheet, FVector2f To, FVector2f Span, FVector2f From, FVector2f Part, int32 On)
	{
		if (!Sheet.GetResourceObject() || Part.X <= 0.0f || Part.Y <= 0.0f || !FSlateApplication::IsInitialized())
		{
			return;
		}
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Sheet);
		const FVector2f Step = Part * K;
		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indices;
		for (float Y = 0.0f; Y < Span.Y - 0.01f; Y += Step.Y)
		{
			for (float X = 0.0f; X < Span.X - 0.01f; X += Step.X)
			{
				const FVector2f Drawn(FMath::Min(Step.X, Span.X - X), FMath::Min(Step.Y, Span.Y - Y));
				const FVector2f Used = Drawn / K;
				const float Xs[4] = {X, X + Drawn.X, X + Drawn.X, X}, Ys[4] = {Y, Y, Y + Drawn.Y, Y + Drawn.Y};
				const float Us[4] = {From.X, From.X + Used.X, From.X + Used.X, From.X}, Vs[4] = {From.Y, From.Y, From.Y + Used.Y, From.Y + Used.Y};
				const SlateIndex Base = SlateIndex(Verts.Num());
				for (int32 I = 0; I < 4; ++I)
				{
					Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + To.X + Xs[I], Abs.Y + To.Y + Ys[I]),
						FVector2f(Us[I] / 256.0f, 1.0f - Vs[I] / 256.0f), Vertex));
				}
				Indices.Append({Base, SlateIndex(Base + 1), SlateIndex(Base + 2), Base, SlateIndex(Base + 2), SlateIndex(Base + 3)});
			}
		}
		FSlateDrawElement::MakeCustomVerts(Out, On, Handle, Verts, Indices, nullptr, 0, 0);
	};
	// The saveload plate's region (122,108) 130 x 19, margins 12 / 11 x 7 / 6.
	const float L = 12.0f * K, R = 11.0f * K, T = 7.0f * K, B = 6.0f * K;
	const FVector2f Inner(FMath::Max(Size.X - L - R, 0.0f), FMath::Max(Size.Y - T - B, 0.0f));
	Tile(Face, FVector2f(L, T), Inner, FVector2f(14.0f, 14.0f), FVector2f(100.0f, 100.0f), Layer);
	const float Sx[4] = {122.0f, 134.0f, 241.0f, 252.0f}, Sy[4] = {108.0f, 115.0f, 121.0f, 127.0f};
	const float Dx[4] = {0.0f, L, Size.X - R, Size.X}, Dy[4] = {0.0f, T, Size.Y - B, Size.Y};
	for (int32 Y = 0; Y < 3; ++Y)
	{
		for (int32 X = 0; X < 3; ++X)
		{
			if (X != 1 || Y != 1)
			{
				Tile(Rim, FVector2f(Dx[X], Dy[Y]), FVector2f(Dx[X + 1] - Dx[X], Dy[Y + 1] - Dy[Y]), FVector2f(Sx[X], Sy[Y]), FVector2f(Sx[X + 1] - Sx[X], Sy[Y + 1] - Sy[Y]), Layer + 1);
			}
		}
	}
}

int32 SEIStoneButton::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle& Style, bool bParentEnabled) const
{
	// The menu's bars dim with their row behind the mods page.
	const float Fade = Style.GetColorAndOpacityTint().A;
	const float Slate = G.Scale;
	const FVector2f Size = FVector2f(G.GetLocalSize()) * Slate;
	const float K = FMath::Max(Scale.Get(), 0.01f) * (bLayoutUnits ? Slate : 1.0f);
	const bool bEnabled = bParentEnabled && IsEnabled();
	const bool bLit = bEnabled && (Lit.Get(false) || IsHovered() || bPressed);
	const float Light = (!bEnabled ? 0.4f : bLit ? 1.0f : 0.65f) * FMath::Min(1.0f, Fade * 1.6f);
	const FLinearColor Tint(Light, Light, Light, 1.0f);
	auto Px = [&G, Slate](float X, float Y, float W, float H)
	{
		return G.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(1.0f / Slate, FVector2f(X, Y) / Slate));
	};
	PaintPlate(G, Out, Layer, FVector2f::ZeroVector, Size, K, Light, Rim, Face);
	if (!FSlateApplication::IsInitialized())
	{
		return Layer + 1;
	}
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const int32 Base = TextPixels.Get(0);
	const FSlateFontInfo Font = EIUIFont::Info(FMath::RoundToInt(float(Base > 0 ? Base : 20) * K));
	TArray<FString> Lines;
	Text.Get().ParseIntoArray(Lines, TEXT("\n"), false);
	const float LineH = float(Measure->Measure(TEXT("Jy"), Font).Y);
	float Y = (Size.Y - LineH * float(Lines.Num())) * 0.5f;
	const float Shadow = FMath::Max(1.0f, FMath::RoundToFloat(K));
	const FLinearColor Colour = (!bEnabled ? GreyText * 0.65f : bLit ? EIUIFont::TextColor : GreyText).CopyWithNewOpacity(Fade);
	for (const FString& Line : Lines)
	{
		const float W = float(Measure->Measure(Line, Font).X);
		const float X = (Size.X - W) * 0.5f;
		FSlateDrawElement::MakeText(Out, Layer + 2, Px(X + Shadow, Y + Shadow, W + 4.0f, LineH), Line, Font, ESlateDrawEffect::None, EIUIFont::ShadowColor);
		FSlateDrawElement::MakeText(Out, Layer + 3, Px(X, Y, W + 4.0f, LineH), Line, Font, ESlateDrawEffect::None, Colour);
		Y += LineH;
	}
	return Layer + 3;
}

FReply SEIStoneButton::OnMouseButtonDown(const FGeometry&, const FPointerEvent& E)
{
	if (E.GetEffectingButton() != EKeys::LeftMouseButton || !IsEnabled())
	{
		return FReply::Unhandled();
	}
	bPressed = true;
	return FReply::Handled().CaptureMouse(AsShared());
}

FReply SEIStoneButton::OnMouseButtonUp(const FGeometry& G, const FPointerEvent& E)
{
	if (!bPressed || E.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	bPressed = false;
	if (IsEnabled() && G.IsUnderLocation(E.GetScreenSpacePosition()))  // as SButton (AUD-eaa4dce)
	{
		Clicked.ExecuteIfBound();
	}
	return FReply::Handled().ReleaseMouseCapture();
}

void SEICarvedPanel::Construct(const FArguments& InArgs)
{
	Scale = InArgs._Scale;
	Rim.SetResourceObject(EIStone::RimSheet());
	SetVisibility(EVisibility::HitTestInvisible);
}

int32 SEICarvedPanel::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	const float Slate = G.Scale;
	const FVector2f Size = FVector2f(G.GetLocalSize()) * Slate;
	const float S = FMath::Max(Scale.Get(1.0f), 0.01f) * Slate;
	FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, float(0xa0) / 255.0f));
	if (!Rim.GetResourceObject() || !FSlateApplication::IsInitialized()) return Layer + 1;
	const FVector2f Abs = G.GetAbsolutePosition();
	const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Rim);
	for (const ei::talk::Quad& Q : ei::talk::frameQuads({0.0f, 0.0f, Size.X / S, Size.Y / S}))
	{
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
		{
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(),
				FVector2f(Abs.X + Q.x[I] * S, Abs.Y + Q.y[I] * S), FVector2f(Q.u[I] / 256.0f, 1.0f - Q.v[I] / 256.0f), FColor::White));
		}
		FSlateDrawElement::MakeCustomVerts(Out, Layer + 1, Handle, Verts, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
	}
	return Layer + 2;
}

namespace EIStone
{
static UTexture2D* Sheet(const char* Name, TWeakObjectPtr<UTexture2D>& Keep)
{
	if (!Keep.IsValid() && GEngine && GEngine->GameViewport)
	{
		if (UTexture2D* Made = EIInterfaceTexture(GEngine->GameViewport->GetWorld(), Name))
		{
			Made->AddToRoot();
			Keep = Made;
		}
	}
	return Keep.Get();
}
UTexture2D* RimSheet()
{
	static TWeakObjectPtr<UTexture2D> Keep;
	return Sheet("saveload", Keep);
}
UTexture2D* FaceSheet()
{
	static TWeakObjectPtr<UTexture2D> Keep;
	return Sheet("campinfo", Keep);
}
TSharedRef<SWidget> Button(const TAttribute<FString>& Label, FName Tag, float S, FSimpleDelegate Action, TAttribute<bool> Enabled, TAttribute<bool> Lit, int32 Px)
{
	const TSharedRef<SEIStoneButton> B = SNew(SEIStoneButton).Tag(Tag).Text(Label).Lit(Lit).IsEnabled(Enabled).LayoutUnits(true).TextPixels(Px)
		.Scale(S).OnClicked(Action)
		.Pixels_Lambda([Label, S, Px]
		{
			const FVector2D Text = FSlateApplication::IsInitialized()
				? FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Label.Get(), EIUIFont::Info(FMath::RoundToInt(float(Px) * S))) : FVector2D(100.0);
			return FVector2D(Text.X + 40.0 * double(S), 46.0 * double(S));
		});
	B->SetTextures(RimSheet(), FaceSheet());
	return B;
}
}
