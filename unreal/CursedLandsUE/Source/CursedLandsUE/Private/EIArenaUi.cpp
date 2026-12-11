#include "EIArenaUi.h"
#include "EIArtUpscale.h"
#include "EIArenaGameMode.h"
#include "EIArenaState.h"
#include "EIFormats_arena_icons.h"
#include "EIFormats_arena_ui.h"
#include "EIGameData.h"
#include "EIPortraits.h"
#include "EIUIFont.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "UObject/StrongObjectPtr.h"

namespace EIArenaUi
{
FLinearColor Hex(uint32 Rgb, float Alpha)
{
	FLinearColor C = FLinearColor(FColor(uint8(Rgb >> 16), uint8(Rgb >> 8), uint8(Rgb)));
	C.A = Alpha;
	return C;
}

FLinearColor Tribe(const FString& Key)
{
	if (Key == TEXT("beast")) return Hex(0xe2bc75);
	if (Key == TEXT("horde")) return Hex(0xed998b);
	if (Key == TEXT("warrior")) return Hex(0x9dc8e7);
	if (Key == TEXT("hunter")) return Hex(0xa5d99a);
	if (Key == TEXT("mage")) return Hex(0xc9a7ec);
	if (Key == TEXT("spirit")) return Hex(0x89e5d4);
	return Paper();
}

FString AssetRoot(const TCHAR* Sub)
{
	// A staged folder beside the content (tools/install_arena_ui_assets.py), else the
	// project's own Assets/ArenaUI. Neither is original game data. Load audit LDP: the icons ask for it on every paint,
	// so each folder's answer is kept for the process (the staged folder is installed before the game starts).
	static TMap<FString, FString> Roots;
	const FString Name(Sub);
	if (const FString* Known = Roots.Find(Name)) return *Known;
	const FString Staged = FPaths::ProjectContentDir() / TEXT("ArenaUI") / Sub;
	const FString Root = FPaths::DirectoryExists(Staged) ? Staged
		: FPaths::ProjectDir() / TEXT("Assets/ArenaUI") / Name;
	return Roots.Add(Name, Root);
}

static TSharedPtr<FStandaloneCompositeFont> LoadFont(const TCHAR* Name, const TCHAR* File)
{
	const FString Path = FPaths::ConvertRelativePathToFull(AssetRoot(TEXT("fonts")) / File);
	if (!FPaths::FileExists(Path)) return nullptr;
	// Godot's MSDF text is unhinted.
	return MakeShared<FStandaloneCompositeFont>(Name, Path, EFontHinting::None, EFontLoadingPolicy::LazyLoad);
}
static FSlateFontInfo Make(const TSharedPtr<FStandaloneCompositeFont>& Font, int32 Px, int32 Outline, const FLinearColor& Edge)
{
	FSlateFontInfo Info = Font.IsValid() ? FSlateFontInfo(Font, float(Px) * .75f) : EIUIFont::Info(Px);
	// Godot's outline_size on an MSDF font is a rim under a pixel. Slate's smallest outline is one
	// unit, 1.6 pixels at 1440p, so the rim is kept fine by its opacity.
	if (Outline > 0) { Info.OutlineSettings.OutlineSize = Outline; Info.OutlineSettings.OutlineColor = Edge.CopyWithNewOpacity(Edge.A * .45f); }
	return Info;
}
FSlateFontInfo Sans(int32 Px, int32 Outline, const FLinearColor& Edge) { static auto Font = LoadFont(TEXT("EIArenaSans"), TEXT("LiberationSans-Regular.ttf")); return Make(Font, Px, Outline, Edge); }
FSlateFontInfo Bold(int32 Px, int32 Outline, const FLinearColor& Edge) { static auto Font = LoadFont(TEXT("EIArenaBold"), TEXT("LiberationSans-Bold.ttf")); return Make(Font, Px, Outline, Edge); }
FSlateFontInfo Serif(int32 Px, int32 Outline, const FLinearColor& Edge) { static auto Font = LoadFont(TEXT("EIArenaSerif"), TEXT("LiberationSerif-Regular.ttf")); return Make(Font, Px, Outline, Edge); }
FVector2D Measure(const FString& Text, const FSlateFontInfo& Font) { return FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, Font); }

const FSlateBrush* StyleBrush(const FLinearColor& Fill, const FLinearColor& Border, float Radius)
{
	static TMap<FString, TUniquePtr<FSlateRoundedBoxBrush>> Cache;
	const FString Key = Fill.ToString() + Border.ToString() + FString::SanitizeFloat(Radius);
	if (auto* Found = Cache.Find(Key)) return Found->Get();
	auto& Slot = Cache.Add(Key, MakeUnique<FSlateRoundedBoxBrush>(Fill, Radius, Border, Border.A > 0 ? 1.f : 0.f));
	return Slot.Get();
}

const FButtonStyle& ButtonStyle(EButton Kind)
{
	// Buttons keep a pointer to their style: each lives apart from the map's storage.
	static TMap<int32, TUniquePtr<FButtonStyle>> Cache;
	if (const auto* Found = Cache.Find(int32(Kind))) return **Found;
	const FLinearColor None = FLinearColor::Transparent;
	FButtonStyle S;
	const auto Set = [&S](const FSlateBrush* Normal, const FSlateBrush* Hover, const FSlateBrush* Pressed, const FSlateBrush* Disabled)
	{ S.SetNormal(*Normal).SetHovered(*Hover).SetPressed(*Pressed).SetDisabled(*Disabled).SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0)); };
	switch (Kind)
	{
	case EButton::Primary: Set(StyleBrush(Hex(0x25251e), Gold()), StyleBrush(Hex(0x424033), Gold()), StyleBrush(Hex(0x504a35), Hex(0x5a624c)), StyleBrush(Hex(0x1a201f), Hex(0x4b5143))); break;
	case EButton::Icon: Set(StyleBrush(None, None), StyleBrush(Hex(0x344248), None), StyleBrush(Hex(0x344248), None), StyleBrush(None, None)); break;
	case EButton::Plain: Set(StyleBrush(None, None), StyleBrush(Hex(0x344248), Gold()), StyleBrush(Hex(0x485557), Hex(0x5a624c)), StyleBrush(None, None)); break;
	case EButton::Flat: Set(StyleBrush(None, None), StyleBrush(None, None), StyleBrush(None, None), StyleBrush(None, None)); break;
	case EButton::Mode: Set(StyleBrush(Hex(0x202726), Hex(0x4b5143)), StyleBrush(Hex(0x344248), Gold()), StyleBrush(Hex(0x424033), Gold()), StyleBrush(Hex(0x1a201f), Hex(0x4b5143))); break;
	case EButton::ModeOn: Set(StyleBrush(Hex(0x424033), Gold()), StyleBrush(Hex(0x424033), Gold()), StyleBrush(Hex(0x424033), Gold()), StyleBrush(Hex(0x424033), Gold())); break;
	case EButton::Toggle: Set(StyleBrush(Hex(0x485557), Hex(0x5a624c)), StyleBrush(Hex(0x424033), Gold()), StyleBrush(Hex(0x202726), Hex(0x4b5143)), StyleBrush(Hex(0x1a201f), Hex(0x4b5143))); break;
	// Godot's OptionButton keeps the default theme: a flat dark fill with no border, over the landing panel.
	case EButton::Option: Set(StyleBrush(Hex(0x141617), None, 3), StyleBrush(Hex(0x27292b), None, 3), StyleBrush(Hex(0x0b0e10), None, 3), StyleBrush(Hex(0x121719), None, 3)); break;
	case EButton::Tray: Set(StyleBrush(Hex(0x172322), Hex(0x63716c)), StyleBrush(Hex(0x2e3a31), Gold()), StyleBrush(Hex(0x2e3a31), Gold()), StyleBrush(Hex(0x172322), Hex(0x63716c))); break;
	default: Set(StyleBrush(Hex(0x202726), Hex(0x4b5143)), StyleBrush(Hex(0x344248), Gold()), StyleBrush(Hex(0x485557), Hex(0x5a624c)), StyleBrush(Hex(0x1a201f), Hex(0x4b5143))); break;
	}
	return *Cache.Add(int32(Kind), MakeUnique<FButtonStyle>(S));
}

namespace
{
struct FItemArt { TStrongObjectPtr<UTexture2D> Texture; FSlateBrush Brush; };
TMap<FString, TUniquePtr<FItemArt>>& ItemCache() { static TMap<FString, TUniquePtr<FItemArt>> Cache; return Cache; }
}

bool ItemArtFound(const FString& Kind) { return FPaths::FileExists(AssetRoot(TEXT("items")) / (Kind + TEXT(".png"))); }

static const FSlateBrush* ArtBrush(const FString& File, const FString& Key, int32 Pixels, bool bKeep)
{
	if (const auto* Found = ItemCache().Find(Key)) return &(*Found)->Brush;
	// A picture that cannot be read is not read again on the next paint (load audit LDP).
	static TSet<FString> Unreadable;
	if (Unreadable.Contains(Key)) return nullptr;
	FImage Source;
	if (!FImageUtils::LoadImage(*File, Source) || Source.Format != ERawImageFormat::BGRA8 || Source.SizeX <= 0 || Source.SizeY <= 0)
	{
		Unreadable.Add(Key);
		return nullptr;
	}
	const int32 Width = bKeep ? Source.SizeX : FMath::Clamp(Pixels, 8, Source.SizeX), Height = bKeep ? Source.SizeY : FMath::Clamp(Pixels, 8, Source.SizeY);
	const ei::Image Sharp = EIArtUpscale::Enabled()
		? EIArtUpscale::Resolve(EIArtUpscale::InterfaceImage(Source), false, EIArtUpscale::TextureLimit()) : ei::Image();
	UTexture2D* Texture = Sharp.valid()
		? UTexture2D::CreateTransient(Sharp.width, Sharp.height, PF_R8G8B8A8, NAME_None,
			TConstArrayView64<uint8>(Sharp.rgba().data(), Sharp.rgba().size())) : nullptr;
	// A premultiplied box filter to the size shown when using the original art.
	if (!Texture)
	{
		TArray<uint8> Shown;
		Shown.SetNumZeroed(Width * Height * 4);
		const uint8* In = Source.RawData.GetData();
		for (int32 Y = 0; Y < Height; ++Y)
			for (int32 X = 0; X < Width; ++X)
			{
				const int32 X0 = X * Source.SizeX / Width, X1 = FMath::Max(X0 + 1, (X + 1) * Source.SizeX / Width), Y0 = Y * Source.SizeY / Height, Y1 = FMath::Max(Y0 + 1, (Y + 1) * Source.SizeY / Height);
				double B = 0, G = 0, R = 0, A = 0;
				for (int32 V = Y0; V < Y1; ++V)
					for (int32 U = X0; U < X1; ++U)
					{
						const uint8* P = In + (V * Source.SizeX + U) * 4;
						const double Alpha = P[3] / 255.0;
						B += P[0] * Alpha; G += P[1] * Alpha; R += P[2] * Alpha; A += Alpha;
					}
				uint8* Out = Shown.GetData() + (Y * Width + X) * 4;
				if (A > 0) { Out[0] = uint8(FMath::Clamp(B / A, 0.0, 255.0)); Out[1] = uint8(FMath::Clamp(G / A, 0.0, 255.0)); Out[2] = uint8(FMath::Clamp(R / A, 0.0, 255.0)); }
				Out[3] = uint8(FMath::Clamp(A / ((X1 - X0) * (Y1 - Y0)) * 255.0, 0.0, 255.0));
			}
		Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8, NAME_None, Shown);
	}
	if (!Texture) return nullptr;
	Texture->Filter = bKeep ? TF_Nearest : TF_Bilinear;
	Texture->SRGB = true;
	Texture->UpdateResource();
	auto Art = MakeUnique<FItemArt>();
	Art->Texture.Reset(Texture);
	Art->Brush.SetResourceObject(Texture);
	Art->Brush.ImageSize = FVector2D(Width, Height);
	Art->Brush.DrawAs = ESlateBrushDrawType::Image;
	return &ItemCache().Add(Key, MoveTemp(Art))->Brush;
}

const FSlateBrush* ItemBrush(const FString& Kind, int32 Pixels)
{
	const int32 Size = FMath::Clamp(Pixels, 8, 256);
	return ArtBrush(AssetRoot(TEXT("items")) / (Kind + TEXT(".png")), Kind + TEXT("@") + FString::FromInt(Size), Size, false);
}
const FSlateBrush* PortraitBrush(int32 Family, int32 Rank)
{
	const FString Name = FString::Printf(TEXT("%02d-%d"), Family, Rank);
	return ArtBrush(AssetRoot(TEXT("portraits")) / (Name + TEXT(".png")), TEXT("portrait/") + Name, 64, true);
}

void DrawIcon(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FString& Name, const FSlateRect& Rect, const FLinearColor& Ink, const FLinearColor& Edge, float Glow, const FLinearColor& GlowInk)
{
	const auto* Icon = ei::arena::icons::find(TCHAR_TO_UTF8(*Name));
	if (!Icon) return;
	const FVector2D Size = Rect.GetSize();
	const float K = FMath::Min(Size.X, Size.Y) / 24.f;
	const FVector2D Origin = Rect.GetCenter() - FVector2D(12, 12) * K;
	const float Pixel = FMath::Max(.01f, G.GetAccumulatedLayoutTransform().GetScale());
	for (int32 Pass = 0; Pass < 3; ++Pass)
		for (int32 I = 0; I < Icon->count; ++I)
		{
			const auto& Line = Icon->lines[I];
			TArray<FVector2f> Points;
			Points.Reserve(Line.count);
			for (int32 P = 0; P < Line.count; ++P) Points.Add(FVector2f(Origin) + FVector2f(Line.points[P * 2], Line.points[P * 2 + 1]) * K);
			// Slate's antialiased line feathers inside its thickness; Godot rasterizes the SVG stroke solid.
			const float Width = Line.width * K * 1.3f;
			if (Pass == 0 && Glow > 0) FSlateDrawElement::MakeLines(Out, Layer, G.ToPaintGeometry(), Points, ESlateDrawEffect::None, GlowInk.CopyWithNewOpacity(.35f * Glow), true, Width + 4.f / Pixel + 1.5f);
			else if (Pass == 1 && Edge.A > 0) FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(), Points, ESlateDrawEffect::None, Edge, true, Width + 2.f / Pixel + .5f);
			else if (Pass == 2) FSlateDrawElement::MakeLines(Out, Layer + 2, G.ToPaintGeometry(), Points, ESlateDrawEffect::None, Ink, true, Width);
		}
}

void DrawCircle(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FVector2D& Centre, float Radius, const FLinearColor& Fill)
{
	FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(FVector2D(Radius * 2), FSlateLayoutTransform(Centre - FVector2D(Radius))), StyleBrush(FLinearColor::White, FLinearColor::Transparent, Radius), ESlateDrawEffect::None, Fill);
}
void DrawArc(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FVector2D& Centre, float Radius, float From, float To, const FLinearColor& Ink, float Width)
{
	TArray<FVector2f> Points;
	const int32 Count = FMath::Max(8, FMath::CeilToInt(64 * FMath::Abs(To - From) / UE_TWO_PI));
	for (int32 I = 0; I <= Count; ++I)
	{
		const float A = FMath::Lerp(From, To, float(I) / Count);
		Points.Add(FVector2f(Centre) + FVector2f(FMath::Cos(A), FMath::Sin(A)) * Radius);
	}
	FSlateDrawElement::MakeLines(Out, Layer, G.ToPaintGeometry(), Points, ESlateDrawEffect::None, Ink, true, Width);
}
void DrawRing(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FVector2D& Centre, float Radius, const FLinearColor& Ink, float Width) { DrawArc(G, Out, Layer, Centre, Radius, 0, UE_TWO_PI, Ink, Width); }
void DrawCentredText(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FString& Text, const FVector2D& Baseline, const FSlateFontInfo& Font, const FLinearColor& Ink)
{
	const FVector2D Extent = Measure(Text, Font);
	// Godot places a baseline; Liberation's ascent is 0.905 of the pixel size.
	const float Ascent = Font.Size / .75f * .905f;
	FSlateDrawElement::MakeText(Out, Layer, G.ToPaintGeometry(Extent, FSlateLayoutTransform(Baseline - FVector2D(Extent.X * .5, Ascent))), Text, Font, ESlateDrawEffect::None, Ink);
}

UTexture2D* FrameTexture(const UObject* Context)
{
	static TStrongObjectPtr<UTexture2D> Texture;
	if (!Texture.IsValid())
		if (auto* Data = UEIGameDataSubsystem::Get(Context); Data && Data->IsOpen())
		{
			const ei::Image Image = Data->Game().loadImage("saveload");
			if (Image.valid()) Texture.Reset(EIUnreal::MakeTexture(Image, true, true));
		}
	return Texture.Get();
}

void DrawFrame(const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FSlateRect& Rect, float Width, UTexture2D* Strip)
{
	if (!Strip)
	{
		const FVector2f A(Rect.Left + .5f, Rect.Top + .5f), B(Rect.Right - .5f, Rect.Bottom - .5f);
		const TArray<FVector2f> Line{A, {B.X, A.Y}, B, {A.X, B.Y}, A};
		FSlateDrawElement::MakeLines(Out, Layer, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, Hex(0x8e7951), true, 1.f);
		return;
	}
	static FSlateBrush Brush;
	Brush.SetResourceObject(Strip);
	Brush.ImageSize = FVector2D(256, 256);
	const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Brush);
	const auto Transform = G.GetAccumulatedRenderTransform();
	const FVector2f O[4] = {{float(Rect.Left), float(Rect.Top)}, {float(Rect.Right), float(Rect.Top)}, {float(Rect.Right), float(Rect.Bottom)}, {float(Rect.Left), float(Rect.Bottom)}};
	const FVector2f I[4] = {O[0] + FVector2f(Width, Width), O[1] + FVector2f(-Width, Width), O[2] - FVector2f(Width, Width), O[3] + FVector2f(Width, -Width)};
	// Godot gives the polygon (outer, next outer, next inner, inner) these atlas
	// corners, its 2..180 x 249..254 strip of the 256 square, in order.
	// ei::Image rows run the other way from Godot's: the same strip, seen from row 256 - y.
	const FVector2f Uv[4] = {FVector2f(2, 2) / 256.f, FVector2f(180, 2) / 256.f, FVector2f(180, 7) / 256.f, FVector2f(2, 7) / 256.f};
	for (int32 Side = 0; Side < 4; ++Side)
	{
		const int32 Next = (Side + 1) % 4;
		TArray<FSlateVertex> Verts;
		const FVector2f P[4] = {O[Side], O[Next], I[Next], I[Side]};
		for (int32 K = 0; K < 4; ++K) Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, P[K], Uv[K], FColor::White));
		const TArray<SlateIndex> Tris{0, 1, 2, 0, 2, 3};
		FSlateDrawElement::MakeCustomVerts(Out, Layer, Handle, Verts, Tris, nullptr, 0, 0);
	}
}
} // namespace EIArenaUi

using namespace EIArenaUi;

void SEIArenaIcon::Construct(const FArguments& Args)
{
	Icon = Args._Icon; Size = Args._Size; Ink = Args._Ink; Edge = Args._Edge; Glow = Args._Glow; GlowInk = Args._GlowInk;
	SetVisibility(EVisibility::HitTestInvisible);
}
int32 SEIArenaIcon::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	DrawIcon(G, Out, Layer, Icon, FSlateRect(FVector2D::ZeroVector, G.GetLocalSize()), Ink.Get(), Edge, Glow, GlowInk);
	return Layer + 3;
}

void EIArenaUi::DrawFlyingNumber(AEIArenaGameMode* Mode, const FGeometry& G, FSlateWindowElementList& Out, int32 Layer, const FVector2D& Anchor, const FVector2D& View, int32 Number, int32 Flags, float AgeMs, bool bParty)
{
	struct FNumbers { TStrongObjectPtr<UTexture2D> Texture; FSlateBrush Brush; int32 Factor = 0; float Width = 0, Height = 0; };
	static TUniquePtr<FNumbers> Art;
	namespace aui = ei::arena::ui;
	const float Scale = float(aui::glyphScale(View.X, View.Y));
	// A digit is 8 x 12 glyph units over 16 x 20 texels: the taller ratio decides.
	const int32 Factor = aui::spriteFactor(12.0 * Scale, 20.0);
	if (!Art || Art->Factor != Factor || !Art->Texture)
	{
		UEIGameDataSubsystem* Data = Mode ? UEIGameDataSubsystem::Get(Mode) : nullptr;
		const ei::Image Picture = Data && Data->IsOpen() ? Data->Game().loadImage("numbers") : ei::Image();
		if (!Picture.valid()) return;
		ei::Image Sharp = EIArtUpscale::Enabled()
			? EIArtUpscale::Resolve(Picture, false, EIArtUpscale::TextureLimit()) : ei::Image();
		if (!Sharp.valid())
		{
			Sharp.width = Picture.width * Factor;
			Sharp.height = Picture.height * Factor;
			Sharp.mips = {aui::resampleSprite(Picture.rgba().data(), Picture.width, Picture.height, Factor)};
		}
		Art = MakeUnique<FNumbers>();
		Art->Texture.Reset(EIUnreal::MakeTexture(Sharp, true, true, false, false));
		Art->Factor = Factor;
		Art->Width = float(Picture.width);
		Art->Height = float(Picture.height);
		Art->Brush.SetResourceObject(Art->Texture.Get());
		Art->Brush.ImageSize = FVector2D(Sharp.width, Sharp.height);
	}
	const std::vector<ei::hud::FlyingGlyph> Glyphs = ei::hud::flyingGlyphs(float(Anchor.X), float(Anchor.Y), Number, Flags, AgeMs, float(View.X), float(View.Y));
	if (Glyphs.empty()) return;
	const FVector2D Local = G.GetLocalSize();
	const FVector2f Ratio(float(Local.X / View.X), float(Local.Y / View.Y));
	const FColor Ink = (Flags & 8) ? FColor(0x40, 0xff, 0xff) : bParty ? FColor(0xff, 0x40, 0x40) : FColor(0x40, 0xff, 0x40);
	const uint8 Alpha = uint8(FMath::Clamp(1.f - AgeMs / 3000.f, 0.f, 1.f) * 255.f);
	const FColor Tint(Ink.R, Ink.G, Ink.B, Alpha);
	const auto Transform = G.GetAccumulatedRenderTransform();
	TArray<FSlateVertex> V;
	TArray<SlateIndex> I;
	for (const auto& Glyph : Glyphs)
	{
		// Sources are in the flipped picture; this texture is as stored.
		const float U0 = Glyph.source.x / Art->Width, U1 = (Glyph.source.x + Glyph.source.w) / Art->Width;
		const float V0 = 1.f - Glyph.source.y / Art->Height, V1 = 1.f - (Glyph.source.y + Glyph.source.h) / Art->Height;
		const FVector2f A(Glyph.rect.x * Ratio.X, Glyph.rect.y * Ratio.Y), B((Glyph.rect.x + Glyph.rect.w) * Ratio.X, (Glyph.rect.y + Glyph.rect.h) * Ratio.Y);
		const SlateIndex First = SlateIndex(V.Num());
		V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, A, FVector2f(U0, V0), Tint));
		V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(B.X, A.Y), FVector2f(U1, V0), Tint));
		V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, B, FVector2f(U1, V1), Tint));
		V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(A.X, B.Y), FVector2f(U0, V1), Tint));
		I.Append({First, SlateIndex(First + 1), SlateIndex(First + 2), First, SlateIndex(First + 2), SlateIndex(First + 3)});
	}
	FSlateDrawElement::MakeCustomVerts(Out, Layer, FSlateApplication::Get().GetRenderer()->GetResourceHandle(Art->Brush), V, I, nullptr, 0, 0);
}

int32 SEIArenaCheck::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	const FVector2f S(G.GetLocalSize());
	TArray<FVector2f> Line{FVector2f(.08f, .55f) * S, FVector2f(.38f, .85f) * S, FVector2f(.92f, .15f) * S};
	FSlateDrawElement::MakeLines(Out, Layer, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, OutlineInk().CopyWithNewOpacity(.6f), true, 3.f);
	FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, Hex(0x9bfff0), true, 1.5f);
	return Layer + 1;
}

void SEIArenaPanel::Construct(const FArguments& Args)
{
	Surface = FLinearColor::FromSRGBColor(FLinearColor(Args._Surface.R, Args._Surface.G, Args._Surface.B).ToFColor(false)).CopyWithNewOpacity(Args._Surface.A); Edge = Args._Edge; bDecorated = Args._Decorated; bAccented = Args._Accented; Strip = Args._Strip;
	ChildSlot.Padding(Args._Pad)[Args._Content.Widget];
}
namespace
{
// CL-581: the rail's settle (CL-189) paints it at render opacity 0 for two frames; these painters drew with fixed
// colours, so its frame, figure and portraits showed during those 'hidden' frames before the rail was in place.
bool Unpainted(const FWidgetStyle& Style) { return Style.GetColorAndOpacityTint().A <= 0.001f; }
}

int32 SEIArenaPanel::OnPaint(const FPaintArgs& A, const FGeometry& G, const FSlateRect& C, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool Enabled) const
{
	if (bDecorated && !Unpainted(Style))
	{
		const FVector2D Size = G.GetLocalSize();
		FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, Surface);
		if (bAccented)
		{
			const TArray<FVector2f> Line{{1, 1}, {float(Size.X) - 1, 1}, {float(Size.X) - 1, float(Size.Y) - 1}, {1, float(Size.Y) - 1}, {1, 1}};
			FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, Edge, true, 2.f);
			FSlateDrawElement::MakeBox(Out, Layer + 1, G.ToPaintGeometry(FVector2D(2, FMath::Max(0.0, Size.Y - 18)), FSlateLayoutTransform(FVector2D(5, 9))), FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, Edge.CopyWithNewOpacity(.5f));
		}
		else DrawFrame(G, Out, Layer + 1, FSlateRect(FVector2D::ZeroVector, Size), 3.f, Strip.Get());
		Layer += 2;
	}
	return SCompoundWidget::OnPaint(A, G, C, Out, Layer, Style, Enabled);
}

void SEIArenaInfo::Construct(const FArguments& Args)
{
	Accent = Args._Accent; Highlighted = Args._Highlighted;
	SetVisibility(EVisibility::SelfHitTestInvisible);
	ChildSlot.Padding(FMargin(9, 4))[Args._Content.Widget];
}
int32 SEIArenaInfo::OnPaint(const FPaintArgs& A, const FGeometry& G, const FSlateRect& C, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool Enabled) const
{
	const FVector2f Size(G.GetLocalSize());
	const FVector2f Low(1, 1), High = Size - FVector2f(1, 1);
	const float Cut = FMath::Min(6.f, (High.Y - Low.Y) * .25f);
	const FVector2f Points[8] = {{Low.X + Cut, Low.Y}, {High.X - Cut, Low.Y}, {High.X, Low.Y + Cut}, {High.X, High.Y - Cut}, {High.X - Cut, High.Y}, {Low.X + Cut, High.Y}, {Low.X, High.Y - Cut}, {Low.X, Low.Y + Cut}};
	const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FCoreStyle::Get().GetBrush("WhiteBrush"));
	const auto Transform = G.GetAccumulatedRenderTransform();
	const bool Hot = Highlighted.Get(false);
	const auto Fan = [&](const FVector2f& Shift, const FLinearColor& Color, int32 At)
	{
		TArray<FSlateVertex> V; TArray<SlateIndex> I;
		const FColor C8 = Color.ToFColor(true);
		V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, (Low + High) * .5f + Shift, FVector2f(.5f), C8));
		for (int32 K = 0; K < 8; ++K) { V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, Points[K] + Shift, FVector2f(.5f), C8)); I.Append({0, SlateIndex(K + 1), SlateIndex((K + 1) % 8 + 1)}); }
		FSlateDrawElement::MakeCustomVerts(Out, At, Handle, V, I, nullptr, 0, 0);
	};
	Fan(FVector2f(0, 2), FLinearColor(0, 0, 0, .22f), Layer);
	Fan(FVector2f(0, 0), FLinearColor(.0048f, .0070f, .0080f, Hot ? .76f : .64f) * FLinearColor(1, 1, 1, 1), Layer + 1);
	TArray<FVector2f> Line(Points, 8);
	Line.Add(Points[0]);
	FSlateDrawElement::MakeLines(Out, Layer + 2, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, FMath::Lerp(Accent, FLinearColor::White, Hot ? .45f : .2f), true, 1.f);
	const TArray<FVector2f> Sheen{{Low.X + Cut, Low.Y + 2}, {High.X - Cut, Low.Y + 2}};
	FSlateDrawElement::MakeLines(Out, Layer + 2, G.ToPaintGeometry(), Sheen, ESlateDrawEffect::None, Accent.CopyWithNewOpacity(.2f), true, 1.f);
	return SCompoundWidget::OnPaint(A, G, C, Out, Layer + 3, Style, Enabled);
}

void SEIArenaRoundFace::Construct(const FArguments& Args)
{
	Emblem = Args._Emblem; Value = Args._Value; Caption = Args._Caption; Price = Args._Price; Progress = Args._Progress; bEnabled = Args._Enabled; Active = Args._Active;
	SetVisibility(EVisibility::HitTestInvisible);
}
int32 SEIArenaRoundFace::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	const FVector2D Centre(G.GetLocalSize().X * .5, 33);
	const bool Hot = bEnabled && Active.Get(false);
	const FLinearColor Ink = bEnabled ? Paper() : Muted();
	DrawCircle(G, Out, Layer, Centre, 28, Hex(Hot ? 0x344248 : 0x182321));
	DrawRing(G, Out, Layer + 1, Centre, 28, Hot ? Gold() : Hex(0x69716a), 2);
	if (Progress >= 0)
	{
		DrawRing(G, Out, Layer + 1, Centre, 24, Hex(0x414b46), 3);
		if (Progress > 0) DrawArc(G, Out, Layer + 2, Centre, 24, -UE_HALF_PI, -UE_HALF_PI + UE_TWO_PI * FMath::Clamp(Progress, 0.f, 1.f), bEnabled ? Gold() : Muted(), 3);
	}
	if (!Emblem.IsEmpty()) DrawIcon(G, Out, Layer + 3, Emblem, FSlateRect(Centre - FVector2D(14), Centre + FVector2D(14)), Ink);
	else DrawCentredText(G, Out, Layer + 3, Value, Centre + FVector2D(0, 9), Sans(27), Ink);
	if (Price >= 0)
	{
		const FVector2D Badge = Centre + FVector2D(22, -23);
		DrawCircle(G, Out, Layer + 6, Badge, 11, bEnabled ? Gold() : Hex(0x8a8060));
		DrawRing(G, Out, Layer + 7, Badge, 11, Hex(0x50462e), 1);
		DrawCentredText(G, Out, Layer + 8, FString::FromInt(Price), Badge + FVector2D(0, 5), Sans(14), Hex(0x19211e));
	}
	if (!Caption.IsEmpty()) DrawCentredText(G, Out, Layer + 8, Caption, FVector2D(G.GetLocalSize().X * .5, 72), Sans(13), Ink);
	return Layer + 9;
}

void SEIArenaBadgeFace::Construct(const FArguments& Args)
{
	Key = Args._Key; Count = Args._Count; Thresholds = Args._Thresholds;
	SetVisibility(EVisibility::HitTestInvisible);
}
int32 SEIArenaBadgeFace::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	int32 Level = 0;
	for (int32 T : Thresholds) if (Count >= T) ++Level;
	const bool Active = Level > 0;
	const FLinearColor Ink = Tribe(Key);
	const FSlateRect Box(0, 2, 38, 40);
	const auto White = FCoreStyle::Get().GetBrush("WhiteBrush");
	FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(FVector2D(38, 38), FSlateLayoutTransform(FVector2D(0, 2))), White, ESlateDrawEffect::None,
		Active ? (Hex(0x000000).CopyWithNewOpacity(.92f) + FLinearColor(Ink.R * .056f, Ink.G * .056f, Ink.B * .056f, 0)) : FLinearColor(.0023f, .0030f, .0030f, .8f));
	const FLinearColor Rim = Active ? Ink : Hex(0x65706a);
	const TArray<FVector2f> Line{{.5f, 2.5f}, {37.5f, 2.5f}, {37.5f, 39.5f}, {.5f, 39.5f}, {.5f, 2.5f}};
	FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, Rim, true, 1.f);
	DrawIcon(G, Out, Layer + 1, FString(TEXT("alliance_")) + Key, FSlateRect(6, 8, 32, 34), Active ? Ink : Hex(0x929a92));
	for (int32 Group = 0; Group < Thresholds.Num(); ++Group)
	{
		const int32 Previous = Group == 0 ? 0 : Thresholds[Group - 1];
		for (int32 Pip = 0; Pip < Thresholds[Group] - Previous; ++Pip)
			FSlateDrawElement::MakeBox(Out, Layer + 1, G.ToPaintGeometry(FVector2D(4, 14), FSlateLayoutTransform(FVector2D(42 + Group * 6, 23 - Pip * 17))), White, ESlateDrawEffect::None, Count > Previous + Pip ? Ink : Hex(0x3b403c));
	}
	DrawCentredText(G, Out, Layer + 4, FString::FromInt(Count), FVector2D(19, 49), Sans(12), Paper());
	return Layer + 5;
}

void SEIArenaItemFace::Construct(const FArguments& Args)
{
	Kind = Args._Kind; Size = Args._Size; Tier = Args._Tier; bSelected = Args._Selected; bEquipped = Args._Equipped; bAttention = Args._Attention; bFramed = Args._Framed;
	SetVisibility(EVisibility::HitTestInvisible);
}
int32 SEIArenaItemFace::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	const FVector2D Local = G.GetLocalSize();
	const FVector2D Centre = Local * .5;
	const float Edge = FMath::Min(Local.X, Local.Y);
	const float Radius = Edge * .5f - 2;
	const float Scale = G.GetAccumulatedLayoutTransform().GetScale();
	const float Ink = 1;
	(void)Ink;
	if (bFramed) // ArenaItemEmblem with its medallion (rail rows and tooltips).
	{
		DrawCircle(G, Out, Layer, Centre, Edge * .48f, Hex(0x101917));
		if (Tier > 1) DrawRing(G, Out, Layer + 1, Centre, Edge * .48f, FLinearColor(FColor::FromHex(FString::Printf(TEXT("%06x"), ei::arena::ui::costAccent(Tier)))), FMath::Max(1.5f, Edge / 20.f));
		if (const auto* Brush = Kind.IsEmpty() ? nullptr : ItemBrush(Kind, FMath::RoundToInt(Edge * .86f * Scale)))
			FSlateDrawElement::MakeBox(Out, Layer + 2, G.ToPaintGeometry(FVector2D(Edge * .86f), FSlateLayoutTransform(Centre - FVector2D(Edge * .43f))), Brush);
		else if (Kind.IsEmpty())
		{
			// Empty slots use a quiet bag, with no item color or ownership implied.
			const float U = Edge / 32.f;
			const FVector2D O = Centre - FVector2D(16 * U);
			DrawRing(G, Out, Layer + 1, Centre, 14 * U, Hex(0x63716c), 1.4f);
			const TArray<FVector2f> Bag{FVector2f(O + FVector2D(10, 13) * U), FVector2f(O + FVector2D(22, 13) * U), FVector2f(O + FVector2D(24, 24) * U), FVector2f(O + FVector2D(8, 24) * U), FVector2f(O + FVector2D(10, 13) * U)};
			FSlateDrawElement::MakeLines(Out, Layer + 2, G.ToPaintGeometry(), Bag, ESlateDrawEffect::None, Hex(0x9b9e89), true, 1.5f);
			DrawArc(G, Out, Layer + 2, O + FVector2D(16, 13) * U, 4 * U, UE_PI, UE_TWO_PI, Hex(0x9b9e89), 1.5f);
			const TArray<FVector2f> Mark{FVector2f(O + FVector2D(16, 17) * U), FVector2f(O + FVector2D(16, 21) * U)};
			FSlateDrawElement::MakeLines(Out, Layer + 2, G.ToPaintGeometry(), Mark, ESlateDrawEffect::None, Hex(0x9b9e89), true, 1.5f);
		}
		return Layer + 3;
	}
	const FLinearColor Rarity = FLinearColor(FColor::FromHex(FString::Printf(TEXT("%06x"), ei::arena::ui::costAccent(Tier))));
	DrawCircle(G, Out, Layer, Centre, Radius, Hex(0x111b20));
	if (bAttention && !bEquipped)
	{
		const float Strength = .5f + .5f * FMath::Sin(float(FPlatformTime::Seconds()) * UE_TWO_PI * .65f);
		for (int32 Ring = 5; Ring > 0; --Ring) DrawRing(G, Out, Layer + 1, Centre, Radius + Ring, Hex(0x9bfff0, (.04f + Strength * .05f) * (6 - Ring)), 2);
	}
	if (Tier > 1) DrawRing(G, Out, Layer + 2, Centre, Radius, Rarity, 2);
	else if (Kind.IsEmpty()) DrawRing(G, Out, Layer + 2, Centre, Radius, Hex(0x687b80), 1.5f);
	if (const auto* Brush = Kind.IsEmpty() ? nullptr : ItemBrush(Kind, FMath::RoundToInt((Edge - 8) * Scale)))
		FSlateDrawElement::MakeBox(Out, Layer + 3, G.ToPaintGeometry(Local - FVector2D(8), FSlateLayoutTransform(FVector2D(4))), Brush);
	if (Kind.IsEmpty())
	{
		const TArray<FVector2f> H{FVector2f(Centre + FVector2D(-7, 0)), FVector2f(Centre + FVector2D(7, 0))}, V{FVector2f(Centre + FVector2D(0, -7)), FVector2f(Centre + FVector2D(0, 7))};
		FSlateDrawElement::MakeLines(Out, Layer + 3, G.ToPaintGeometry(), H, ESlateDrawEffect::None, Hex(0xa0b5b7), true, 2.f);
		FSlateDrawElement::MakeLines(Out, Layer + 3, G.ToPaintGeometry(), V, ESlateDrawEffect::None, Hex(0xa0b5b7), true, 2.f);
	}
	if (bSelected) DrawRing(G, Out, Layer + 4, Centre, Radius - 3, Paper(), 1.5f);
	if (bEquipped)
	{
		const FVector2D Mark(Local.X - 8, Local.Y - 8);
		DrawCircle(G, Out, Layer + 5, Mark, 6, Hex(0x182c23));
		const TArray<FVector2f> Tick{FVector2f(Mark + FVector2D(-3, 0)), FVector2f(Mark + FVector2D(-1, 2)), FVector2f(Mark + FVector2D(4, -3))};
		FSlateDrawElement::MakeLines(Out, Layer + 6, G.ToPaintGeometry(), Tick, ESlateDrawEffect::None, Hex(0xa5e5b4), true, 2.f);
	}
	return Layer + 7;
}

int32 SEIArenaVignette::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	const FVector2f Size(G.GetLocalSize());
	const auto Transform = G.GetAccumulatedRenderTransform();
	const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*FCoreStyle::Get().GetBrush("WhiteBrush"));
	constexpr int32 Columns = 12, Rows = 28;
	TArray<FSlateVertex> V; TArray<SlateIndex> I;
	V.Reserve((Columns + 1) * (Rows + 1));
	const auto Smooth = [](float A, float B, float X) { const float T = FMath::Clamp((X - A) / (B - A), 0.f, 1.f); return T * T * (3 - 2 * T); };
	for (int32 Y = 0; Y <= Rows; ++Y)
		for (int32 X = 0; X <= Columns; ++X)
		{
			const float U = float(X) / Columns, W = float(Y) / Rows;
			const float Side = Smooth(.30f, .53f, FMath::Abs(U - .5f));
			const float Top = 1 - Smooth(0, .25f, W), Bottom = Smooth(.78f, 1, W);
			const float Alpha = FMath::Max(Side * .05f, FMath::Max(Top * .40f, Bottom * .50f));
			// Colour (0.015, 0.025, 0.029) is a display value, as the shader's output.
			V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(Transform, FVector2f(U * Size.X, W * Size.Y), FVector2f(.5f), FColor(4, 6, 7, uint8(Alpha * 255))));
		}
	for (int32 Y = 0; Y < Rows; ++Y)
		for (int32 X = 0; X < Columns; ++X)
		{
			const SlateIndex A = Y * (Columns + 1) + X, B = A + 1, C = A + Columns + 1, D = C + 1;
			I.Append({A, B, D, A, D, C});
		}
	FSlateDrawElement::MakeCustomVerts(Out, Layer, Handle, V, I, nullptr, 0, 0);
	return Layer + 1;
}

namespace { int32 GUnlaidFigurePaints = 0; }
int32 EIArenaUi::UnlaidFigurePaints() { return GUnlaidFigurePaints; }

void SEIArenaFigure::Construct(const FArguments& Args)
{
	Mode = Args._Mode; Key = Args._Key; Prototype = Args._Prototype; Family = Args._Family; Rank = Args._Rank; Turn = Args._Turn; bBust = Args._Bust; Opacity = Args._Opacity; Width = Args._Width; Height = Args._Height;
	Glow = Args._Glow;
	SetVisibility(EVisibility::HitTestInvisible);
}
int32 SEIArenaFigure::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool) const
{
	auto* M = Mode.Get();
	auto* Stage = M ? AEIPortraits::Get(M->GetWorld()) : nullptr;
	auto* Unit = M ? M->PreviewUnit(Prototype, Family, Rank) : nullptr;
	static const bool bSlotTrace = FParse::Param(FCommandLine::Get(), TEXT("EIPortraitTrace"));
	if (bSlotTrace && (!Stage || !Unit))
		UE_LOG(LogTemp, Display, TEXT("EI slot clear: frame=%llu slot=%s why=%s"), uint64(GFrameCounter), *Key, Stage ? TEXT("no-unit") : TEXT("no-stage"));
	if (!Stage || !Unit) return Layer;
	const float Scale = G.GetAccumulatedLayoutTransform().GetScale();
	const FVector2D Local = G.GetLocalSize();
	if (Local.X * Scale < 1.0 || Local.Y * Scale < 1.0) ++GUnlaidFigurePaints;
	const FIntPoint Pixels(FMath::Max(8, FMath::RoundToInt(Local.X * Scale)), FMath::Max(8, FMath::RoundToInt(Local.Y * Scale)));
	auto* Material = Stage->SlotFigure(Key, Unit, Pixels, Turn, bBust, Glow);
	if (!Material) return Layer;
	Brush.SetResourceObject(Material);
	Brush.ImageSize = Local;
	// Prepared (the preview and its slot) while unpainted, so the first shown frame has it ready.
	if (Unpainted(Style)) return Layer;
	FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), &Brush, AEIPortraits::SlateEffect, FLinearColor(1, 1, 1, Opacity * Style.GetColorAndOpacityTint().A));
	return Layer + 1;
}

int32 SEIArenaImage::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool) const
{
	const FSlateBrush* Shown = Getter ? Getter() : Brush;
	if (Shown && !Unpainted(Style)) FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), Shown, ESlateDrawEffect::None, FLinearColor(1, 1, 1, Style.GetColorAndOpacityTint().A));
	return Layer + 1;
}
int32 SEIArenaPortraitArt::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool) const
{
	if (Unpainted(Style)) return Layer + 1;
	if (const FSlateBrush* Shown = PortraitBrush(Family, Rank)) FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), Shown, ESlateDrawEffect::None, FLinearColor(1, 1, 1, Style.GetColorAndOpacityTint().A));
	return Layer + 1;
}
void SEIArenaRewardArt::Construct(const FArguments& Args)
{
	Mode = Args._Mode;
	Item = Args._Item;
	Slot = Args._Slot;
	SetVisibility(EVisibility::HitTestInvisible);
}

int32 SEIArenaRewardArt::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	auto* M = Mode.Get();
	auto* Stage = M ? AEIPortraits::Get(M->GetWorld()) : nullptr;
	if (!Stage) return Layer;
	const float Scale = G.GetAccumulatedLayoutTransform().GetScale();
	const FVector2D Local = G.GetLocalSize();
	auto* Material = Stage->SlotItem(Slot, Item, FIntPoint(FMath::Max(8, FMath::RoundToInt(Local.X * Scale)), FMath::Max(8, FMath::RoundToInt(Local.Y * Scale))));
	if (!Material) return Layer;
	Brush.SetResourceObject(Material);
	Brush.ImageSize = Local;
	FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), &Brush, AEIPortraits::SlateEffect);
	return Layer + 1;
}
int32 SEIArenaRewardFrame::OnPaint(const FPaintArgs& A, const FGeometry& G, const FSlateRect& C, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool Enabled) const
{
	const FVector2D Size = G.GetLocalSize();
	const auto White = FCoreStyle::Get().GetBrush("WhiteBrush");
	const float Light = Lit.Get() && ShouldBeEnabled(Enabled) ? 1.f : 0.f;
	FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), White, ESlateDrawEffect::None, Hex(0x101514));
	for (float Radius = 115; Radius > 12; Radius -= 8) DrawCircle(G, Out, Layer, FVector2D(Size.X * .5, 91), Radius, Accent.CopyWithNewOpacity(.006f + Light * .0045f));
	if (Tier > 1 || Light > 0)
	{
		const auto Rim = [&](float Inset, float Width, const FLinearColor& Ink)
		{
			const FVector2f Low(Inset, Inset), High = FVector2f(Size) - FVector2f(Inset, Inset);
			const TArray<FVector2f> Line{Low, {High.X, Low.Y}, High, {Low.X, High.Y}, Low};
			FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, Ink, true, Width);
		};
		const FLinearColor Edge = FMath::Lerp(Accent, FLinearColor::White, Light * .25f);
		Rim(2, 3, Edge);
		Rim(7, 1, Accent.CopyWithNewOpacity(.25f + Light * .25f));
	}
	return SCompoundWidget::OnPaint(A, G, C, Out, Layer + 2, Style, Enabled);
}
int32 SEIArenaUpArrow::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const
{
	const TArray<FVector2f> Line{{7, 21}, {7, 12}, {2, 12}, {11, 2}, {20, 12}, {15, 12}, {15, 21}, {7, 21}};
	FSlateDrawElement::MakeLines(Out, Layer, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, OutlineInk(), true, 3.f);
	FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(), Line, ESlateDrawEffect::None, Hex(0x9bfff0), true, 1.5f);
	return Layer + 2;
}
