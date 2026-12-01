#include "EIUiState.h"

#include "CanvasItem.h"
#include "Debugging/SlateDebugging.h"
#include "EIFormats.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/FontMeasure.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/Clipping.h"
#include "Misc/FileHelper.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/SlateBrush.h"
#include "Textures/SlateShaderResource.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace EIUiState
{
bool GEnabled = false;
bool GRecording = false;
}  // namespace EIUiState

namespace
{
constexpr int32 ThumbCells = 8;

struct FSourcePixels
{
	FString Name;
	int32 Width = 0, Height = 0;
	TArray<uint8> Rgba;
	TWeakObjectPtr<const UTexture> Alive;
};

struct FElement
{
	FString Kind;  // "text", "image", "fill", "view"
	FBox2f Rect = FBox2f(ForceInit);
	FString Text, Tex, Font, Shape, Thumb, Src;
	FLinearColor Color = FLinearColor::White;
	float Px = 0.0f;
	bool bEnabled = true;
	bool bBlock = false;
	int32 Layer = -1;  // Slate's paint layer; the canvas is under it
};

TMap<const UTexture*, FSourcePixels> GTextures;
TMap<const FTexture*, const UTexture*> GResources;
TMap<const FSlateShaderResourceProxy*, const UTexture*> GProxies;
TArray<FElement> GElements;
FDelegateHandle GSlateHook;

// The displayed colour, as Godot's values: the canvas and Slate take linear colours and show them encoded.
FLinearColor Display(const FLinearColor& C)
{
	const FColor S = C.ToFColorSRGB();
	return FLinearColor(float(S.R) / 255.0f, float(S.G) / 255.0f, float(S.B) / 255.0f, C.A);
}

const FSourcePixels* SourceOf(const UTexture* T)
{
	return T ? GTextures.Find(T) : nullptr;
}

FString Nibbles(const FSourcePixels& S, float U, float V)
{
	U -= FMath::FloorToFloat(U);
	V -= FMath::FloorToFloat(V);
	const int32 X = FMath::Clamp(int32(U * float(S.Width)), 0, S.Width - 1);
	const int32 Y = FMath::Clamp(int32(V * float(S.Height)), 0, S.Height - 1);
	const uint8* P = S.Rgba.GetData() + (int64(Y) * S.Width + X) * 4;
	auto N = [](uint8 B) { return FMath::Clamp(int32(float(B) / 255.0f * 15.0f + 0.5f), 0, 15); };
	return FString::Printf(TEXT("%x%x%x%x"), N(P[0]), N(P[1]), N(P[2]), N(P[3]));
}

// One triangle's positions and UVs.
struct FUVTri
{
	FVector2f P[3];
	FVector2f UV[3];
	FLinearColor Tint = FLinearColor::White;
};

// The 8 x 8 picture of what the triangles show in the box, as drawn (ei_ui_rec.gd's _thumb).
FString TriThumb(const FSourcePixels* S, const FBox2f& Box, const TArray<FUVTri>& Tris)
{
	if (!S || S->Rgba.IsEmpty())
	{
		return FString();
	}
	const FVector2f Size = Box.GetSize();
	if (Size.X <= 0.0f || Size.Y <= 0.0f)
	{
		return FString();
	}
	FString Out;
	Out.Reserve(ThumbCells * ThumbCells * 4);
	for (int32 Y = 0; Y < ThumbCells; ++Y)
	{
		for (int32 X = 0; X < ThumbCells; ++X)
		{
			const FVector2f At = Box.Min + FVector2f((float(X) + 0.5f) / ThumbCells * Size.X, (float(Y) + 0.5f) / ThumbCells * Size.Y);
			bool bHit = false;
			for (const FUVTri& T : Tris)
			{
				const float D = (T.P[1].Y - T.P[2].Y) * (T.P[0].X - T.P[2].X) + (T.P[2].X - T.P[1].X) * (T.P[0].Y - T.P[2].Y);
				if (FMath::Abs(D) < 1e-6f)
				{
					continue;
				}
				const float L0 = ((T.P[1].Y - T.P[2].Y) * (At.X - T.P[2].X) + (T.P[2].X - T.P[1].X) * (At.Y - T.P[2].Y)) / D;
				const float L1 = ((T.P[2].Y - T.P[0].Y) * (At.X - T.P[2].X) + (T.P[0].X - T.P[2].X) * (At.Y - T.P[2].Y)) / D;
				const float L2 = 1.0f - L0 - L1;
				if (L0 < -0.001f || L1 < -0.001f || L2 < -0.001f)
				{
					continue;
				}
				const FVector2f UV = T.UV[0] * L0 + T.UV[1] * L1 + T.UV[2] * L2;
				Out += Nibbles(*S, UV.X, UV.Y);
				bHit = true;
				break;
			}
			if (!bHit)
			{
				Out += TEXT("----");
			}
		}
	}
	return Out;
}

FBox2f BoxOf(const TArray<FUVTri>& Tris)
{
	FBox2f Box(ForceInit);
	for (const FUVTri& T : Tris)
	{
		for (int32 I = 0; I < 3; ++I)
		{
			Box += T.P[I];
		}
	}
	return Box;
}

void AddImage(const UTexture* Texture, const TArray<FUVTri>& Tris, const FLinearColor& Tint, const TCHAR* Src)
{
	if (Tris.IsEmpty() || Tint.A <= 0.0f)
	{
		return;
	}
	const FSourcePixels* S = SourceOf(Texture);
	FElement E;
	E.Kind = TEXT("image");
	E.Rect = BoxOf(Tris);
	E.Tex = S ? S->Name : Texture ? Texture->GetName() : TEXT("?");
	E.Thumb = TriThumb(S, E.Rect, Tris);
	E.Color = Display(Tint);
	E.Src = Src;
	GElements.Add(MoveTemp(E));
}

// One picture: consecutive triangles joined at a corner, in place and on the sheet
// (a quad's two triangles, a bevelled plate's ten); neighbours from the sheet's other parts stay apart.
void AddTriangles(const UTexture* Texture, const TArray<FUVTri>& Tris, const FLinearColor& Tint, const TCHAR* Src, bool bAdditive = false)
{
	auto Joined = [](const FUVTri& A, const FUVTri& B)
	{
		int32 Shared = 0;
		for (int32 I = 0; I < 3; ++I)
		{
			for (int32 J = 0; J < 3; ++J)
			{
				Shared += FVector2f::DistSquared(A.P[I], B.P[J]) < 0.01f && FVector2f::DistSquared(A.UV[I], B.UV[J]) < 1e-6f ? 1 : 0;
			}
		}
		return Shared >= 1;
	};
	for (int32 I = 0; I < Tris.Num();)
	{
		TArray<FUVTri> One;
		One.Add(Tris[I++]);
		while (I < Tris.Num() && One.ContainsByPredicate([&](const FUVTri& T) { return Joined(T, Tris[I]); }))
		{
			One.Add(Tris[I++]);
		}
		AddImage(Texture, One, One[0].Tint, Src);
		if (bAdditive && !GElements.IsEmpty())
		{
			GElements.Last().Thumb.Reset();  // a glow: its own pixels, not the picture's
		}
	}
}

TArray<FUVTri> QuadTris(const FVector2f& P0, const FVector2f& P1, const FVector2f& UV0, const FVector2f& UV1)
{
	TArray<FUVTri> Tris;
	FUVTri A;
	A.P[0] = P0;
	A.P[1] = FVector2f(P1.X, P0.Y);
	A.P[2] = P1;
	A.UV[0] = UV0;
	A.UV[1] = FVector2f(UV1.X, UV0.Y);
	A.UV[2] = UV1;
	FUVTri B;
	B.P[0] = P0;
	B.P[1] = P1;
	B.P[2] = FVector2f(P0.X, P1.Y);
	B.UV[0] = UV0;
	B.UV[1] = UV1;
	B.UV[2] = FVector2f(UV0.X, UV1.Y);
	Tris.Add(A);
	Tris.Add(B);
	return Tris;
}

const UTexture* TextureOfResource(const FTexture* Resource)
{
	const UTexture* const* Found = Resource ? GResources.Find(Resource) : nullptr;
	return Found ? *Found : nullptr;
}

FString FontName(const FSlateFontInfo& Font)
{
	const FCompositeFont* Composite = Font.GetCompositeFont();
	if (Composite && !Composite->DefaultTypeface.Fonts.IsEmpty())
	{
		return FPaths::GetBaseFilename(Composite->DefaultTypeface.Fonts[0].Font.GetFontFilename());
	}
	return FString();
}

void AddText(const FString& Text, const FBox2f& Box, const FLinearColor& Color, const FSlateFontInfo& Font, float Scale, const TCHAR* Src)
{
	if (Text.TrimStartAndEnd().IsEmpty() || Color.A <= 0.0f)
	{
		return;
	}
	FElement E;
	E.Kind = TEXT("text");
	E.Text = Text;
	E.Rect = Box;
	E.Color = Display(Color);
	E.Px = float(Font.Size) * 96.0f / 72.0f * Scale;
	E.Font = FontName(Font);
	E.Src = Src;
	GElements.Add(MoveTemp(E));
}

FBox2f TransformedBox(const FSlateRenderTransform& T, const FVector2f& Size)
{
	FBox2f Box(ForceInit);
	Box += T.TransformPoint(FVector2f(0.0f, 0.0f));
	Box += T.TransformPoint(FVector2f(Size.X, 0.0f));
	Box += T.TransformPoint(FVector2f(0.0f, Size.Y));
	Box += T.TransformPoint(FVector2f(Size.X, Size.Y));
	return Box;
}

TArray<FBox2f> GGlyphBoxes;

// False when the element's clip state leaves nothing of it.
bool ClipShows(const FSlateWindowElementList& List, const FSlateDrawElement& E, const FBox2f& Box)
{
	const FClipStateHandle& Handle = E.GetClippingHandle();
	const FSlateClippingState* Clip = Handle.GetCachedClipState();
	if (!Clip && Handle.GetPrecachedClipIndex() != INDEX_NONE)
	{
		const TArray<FSlateClippingState>& States = List.GetClippingManager().GetClippingStates();
		Clip = States.IsValidIndex(Handle.GetPrecachedClipIndex()) ? &States[Handle.GetPrecachedClipIndex()] : nullptr;
	}
	if (!Clip || !Clip->ScissorRect.IsSet())
	{
		return true;
	}
	const FSlateClippingZone& Z = Clip->ScissorRect.GetValue();
	FBox2f Zone(ForceInit);
	Zone += Z.TopLeft;
	Zone += Z.BottomRight;
	return Zone.Intersect(Box);
}

const UTexture* TextureOfProxy(const FSlateShaderResourceProxy* Proxy)
{
	const UTexture* const* Found = Proxy ? GProxies.Find(Proxy) : nullptr;
	return Found ? *Found : nullptr;
}

void RefreshProxies()
{
	FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer();
	if (!Renderer)
	{
		return;
	}
	TSet<const UTexture*> Known;
	for (const TPair<const FSlateShaderResourceProxy*, const UTexture*>& P : GProxies)
	{
		Known.Add(P.Value);
	}
	for (const TPair<const UTexture*, FSourcePixels>& P : GTextures)
	{
		if (Known.Contains(P.Key) || !P.Value.Alive.IsValid())
		{
			continue;
		}
		FSlateBrush Brush;
		Brush.SetResourceObject(const_cast<UTexture*>(P.Key));
		Brush.ImageSize = FVector2f(float(FMath::Max(1, P.Value.Width)), float(FMath::Max(1, P.Value.Height)));
		const FSlateResourceHandle Handle = Renderer->GetResourceHandle(Brush);
		if (Handle.IsValid() && Handle.GetResourceProxy())
		{
			GProxies.Add(Handle.GetResourceProxy(), P.Key);
		}
	}
}

// The window's painted elements, in layer order, as records.
void ReadSlate(const FSlateWindowElementList& List)
{
	if (!EIUiState::GRecording || !FSlateApplication::IsInitialized())
	{
		return;
	}
	const TSharedPtr<SWindow> Game = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
	if (Game.IsValid() && List.GetPaintWindow() != Game.Get())
	{
		return;
	}
	RefreshProxies();
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	struct FPainted
	{
		int32 Layer = 0;
		int32 Order = 0;
		FElement E;
	};
	const int32 First = GElements.Num();
	TArray<TPair<int32, int32>> Layers;  // element index offset -> layer
	const FSlateDrawElementMap& Map = List.GetUncachedDrawElements();
	auto AddLayer = [&Layers, First](int32 Layer) { Layers.Add({Layer, Layers.Num()}); };
	for (const FSlateBoxElement& B : Map.Get<(uint8)EElementType::ET_Box>())
	{
		const FBox2f Box = TransformedBox(B.GetRenderTransform(), FVector2f(B.GetLocalSize()));
		if (!ClipShows(List, B, Box))
		{
			continue;
		}
		const FSlateShaderResourceProxy* Proxy = B.GetResourceProxy();
		const FLinearColor Tint = B.GetTint();
		if (Tint.A <= 0.0f)
		{
			continue;
		}
		const UTexture* Texture = TextureOfProxy(Proxy);
		if (Texture)
		{
			FBox2f UV = B.GetBrushUVRegion();
			FVector2f U0 = UV.Min, U1 = UV.Max;
			if (UV.Min == UV.Max)
			{
				U0 = FVector2f(0.0f, 0.0f);
				U1 = FVector2f(1.0f, 1.0f);
			}
			if (B.GetBrushMirroring() == ESlateBrushMirrorType::Horizontal || B.GetBrushMirroring() == ESlateBrushMirrorType::Both)
			{
				Swap(U0.X, U1.X);
			}
			if (B.GetBrushMirroring() == ESlateBrushMirrorType::Vertical || B.GetBrushMirroring() == ESlateBrushMirrorType::Both)
			{
				Swap(U0.Y, U1.Y);
			}
			AddImage(Texture, QuadTris(Box.Min, Box.Max, U0, U1), Tint, TEXT("slate"));
			AddLayer(B.GetLayer());
		}
		else if (Proxy && Proxy->Resource && Proxy->Resource->GetType() == ESlateShaderResource::Material)
		{
			FElement E;
			E.Kind = TEXT("view");
			E.Rect = Box;
			E.Src = TEXT("slate");
			GElements.Add(MoveTemp(E));
			AddLayer(B.GetLayer());
		}
		else
		{
			FElement E;
			E.Kind = TEXT("fill");
			E.Rect = Box;
			E.Color = Display(Tint);
			E.Shape = Proxy ? TEXT("brush") : TEXT("rect");
			E.Src = TEXT("slate");
			GElements.Add(MoveTemp(E));
			AddLayer(B.GetLayer());
		}
	}
	for (const FSlateTextElement& T : Map.Get<(uint8)EElementType::ET_Text>())
	{
		const FString Text(T.GetText());
		const float Scale = T.GetScale();
		const FVector2D Size = Measure->Measure(Text, T.GetFontInfo(), Scale);
		const FVector2f At = T.GetRenderTransform().TransformPoint(FVector2f(0.0f, 0.0f));
		if (Text.Len() == 1 && GGlyphBoxes.ContainsByPredicate([&At](const FBox2f& Box) { return Box.IsInside(At); }))
		{
			continue;
		}
		const FBox2f Box(At, At + FVector2f(float(Size.X), float(Size.Y)));
		if (!ClipShows(List, T, Box))
		{
			continue;
		}
		const int32 Before = GElements.Num();
		AddText(Text, Box, T.GetTint(), T.GetFontInfo(), Scale, TEXT("slate"));
		if (GElements.Num() > Before)
		{
			AddLayer(T.GetLayer());
		}
	}
	GGlyphBoxes.Reset();
	for (const FSlateCustomVertsElement& C : Map.Get<(uint8)EElementType::ET_CustomVerts>())
	{
		TArray<FUVTri> Tris;
		FLinearColor Tint = FLinearColor::White;
		for (int32 I = 0; I + 2 < C.Indices.Num(); I += 3)
		{
			FUVTri T;
			for (int32 V = 0; V < 3; ++V)
			{
				const FSlateVertex& Vertex = C.Vertices[C.Indices[I + V]];
				T.P[V] = Vertex.Position;
				T.UV[V] = FVector2f(Vertex.TexCoords[0], Vertex.TexCoords[1]);
				Tint = FLinearColor(Vertex.Color);
			}
			T.Tint = Tint;
			Tris.Add(T);
		}
		if (const UTexture* Texture = TextureOfProxy(C.ResourceProxy))
		{
			const int32 Before = GElements.Num();
			AddTriangles(Texture, Tris, Tint, TEXT("slate"));
			for (int32 I = Before; I < GElements.Num(); ++I)
			{
				AddLayer(C.GetLayer());
			}
		}
		else if (!Tris.IsEmpty())
		{
			FElement E;
			E.Kind = TEXT("fill");
			E.Rect = BoxOf(Tris);
			E.Color = Display(Tint);
			E.Shape = TEXT("poly");
			E.Src = TEXT("slate");
			GElements.Add(MoveTemp(E));
			AddLayer(C.GetLayer());
		}
	}
	for (const FSlateLineElement& L : Map.Get<(uint8)EElementType::ET_Line>())
	{
		FBox2f Box(ForceInit);
		for (const FVector2f& P : L.GetPoints())
		{
			Box += L.GetRenderTransform().TransformPoint(P);
		}
		if (Box.bIsValid && L.GetTint().A > 0.0f)
		{
			FElement E;
			E.Kind = TEXT("fill");
			E.Rect = Box;
			E.Color = Display(L.GetTint());
			E.Shape = TEXT("line");
			E.Src = TEXT("slate");
			GElements.Add(MoveTemp(E));
			AddLayer(L.GetLayer());
		}
	}
	for (const TPair<int32, int32>& L : Layers)
	{
		GElements[First + L.Value].Layer = L.Key;
	}
}

void Escape(FString& Out, const FString& S)
{
	Out += TEXT('"');
	for (const TCHAR C : S)
	{
		switch (C)
		{
		case TEXT('"'):
			Out += TEXT("\\\"");
			break;
		case TEXT('\\'):
			Out += TEXT("\\\\");
			break;
		case TEXT('\n'):
			Out += TEXT("\\n");
			break;
		case TEXT('\r'):
			Out += TEXT("\\r");
			break;
		case TEXT('\t'):
			Out += TEXT("\\t");
			break;
		default:
			if (uint32(C) < 32u)
			{
				Out += FString::Printf(TEXT("\\u%04x"), uint32(C));
			}
			else
			{
				Out.AppendChar(C);
			}
		}
	}
	Out += TEXT('"');
}
}  // namespace

void EIUiState::RegisterTexture(const UTexture* Texture, const ei::Image& Image)
{
	if (!GEnabled || !Texture || !Image.valid())
	{
		return;
	}
	FSourcePixels& S = GTextures.FindOrAdd(Texture);
	S.Name = UTF8_TO_TCHAR(Image.name.c_str());
	S.Width = Image.width;
	S.Height = Image.height;
	S.Alive = Texture;
	S.Rgba.SetNumUninitialized(int64(Image.rgba().size()));
	FMemory::Memcpy(S.Rgba.GetData(), Image.rgba().data(), Image.rgba().size());
	if (const FTexture* Resource = Texture->GetResource())
	{
		GResources.Add(Resource, Texture);
	}
}

void EIUiState::CanvasRect(const FLinearColor& Color, float X, float Y, float W, float H)
{
	if (Color.A <= 0.0f)
	{
		return;
	}
	FElement E;
	E.Kind = TEXT("fill");
	E.Rect = FBox2f(FVector2f(X, Y), FVector2f(X + W, Y + H));
	E.Color = Display(Color);
	E.Shape = TEXT("rect");
	E.Src = TEXT("canvas");
	GElements.Add(MoveTemp(E));
}

void EIUiState::CanvasLine(const FLinearColor& Color, float X0, float Y0, float X1, float Y1)
{
	FElement E;
	E.Kind = TEXT("fill");
	E.Rect = FBox2f(ForceInit);
	E.Rect += FVector2f(X0, Y0);
	E.Rect += FVector2f(X1, Y1);
	E.Color = Display(Color);
	E.Shape = TEXT("line");
	E.Src = TEXT("canvas");
	GElements.Add(MoveTemp(E));
}

void EIUiState::CanvasTile(const FCanvasTileItem& Item)
{
	// The item's colour has no getter.
	struct FAccess : FCanvasItem
	{
		static FLinearColor FCanvasItem::*Member() { return &FAccess::Color; }
	};
	const FLinearColor Colour = Item.*FAccess::Member();
	const FVector2f P0(Item.Position), P1(Item.Position + Item.Size);
	if (Item.MaterialRenderProxy)
	{
		FElement E;
		E.Kind = TEXT("view");
		E.Rect = FBox2f(P0, P1);
		E.Src = TEXT("canvas");
		GElements.Add(MoveTemp(E));
		return;
	}
	if (const UTexture* Texture = TextureOfResource(Item.Texture))
	{
		AddImage(Texture, QuadTris(P0, P1, FVector2f(Item.UV0), FVector2f(Item.UV1)), Colour, TEXT("canvas"));
		if (Item.BlendMode == SE_BLEND_Additive && !GElements.IsEmpty())
		{
			GElements.Last().Thumb.Reset();  // a glow: its own pixels, not the picture's
		}
	}
	else
	{
		CanvasRect(Colour, P0.X, P0.Y, P1.X - P0.X, P1.Y - P0.Y);
	}
}

void EIUiState::CanvasTriangles(const FCanvasTriangleItem& Item)
{
	TArray<FUVTri> Tris;
	Tris.Reserve(Item.TriangleList.Num());
	FLinearColor Tint = FLinearColor::White;
	for (const FCanvasUVTri& T : Item.TriangleList)
	{
		FUVTri U;
		U.P[0] = FVector2f(T.V0_Pos);
		U.P[1] = FVector2f(T.V1_Pos);
		U.P[2] = FVector2f(T.V2_Pos);
		U.UV[0] = FVector2f(T.V0_UV);
		U.UV[1] = FVector2f(T.V1_UV);
		U.UV[2] = FVector2f(T.V2_UV);
		Tint = T.V0_Color;
		U.Tint = T.V0_Color;
		Tris.Add(U);
	}
	const UTexture* Texture = TextureOfResource(Item.Texture);
	if (Texture)
	{
		AddTriangles(Texture, Tris, Tint, TEXT("canvas"), Item.BlendMode == SE_BLEND_Additive);
	}
	else if (!Tris.IsEmpty())
	{
		// Plain colour (the minimap's marks over the white texture).
		for (const FUVTri& T : Tris)
		{
			FElement E;
			E.Kind = TEXT("fill");
			FBox2f Box(ForceInit);
			Box += T.P[0];
			Box += T.P[1];
			Box += T.P[2];
			E.Rect = Box;
			E.Color = Display(Tint);
			E.Shape = TEXT("poly");
			E.Src = TEXT("canvas");
			GElements.Add(MoveTemp(E));
		}
	}
}

void EIUiState::CanvasText(const FString& Text, const FLinearColor& Color, float X, float Y, const FSlateFontInfo& Font)
{
	FVector2D Size(0.0, 0.0);
	if (FSlateApplication::IsInitialized())
	{
		Size = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, Font);
	}
	AddText(Text, FBox2f(FVector2f(X, Y), FVector2f(X + float(Size.X), Y + float(Size.Y))), Color, Font, 1.0f, TEXT("canvas"));
}

void EIUiState::WidgetText(const FString& Text, const FLinearColor& Color, const FSlateFontInfo& Font, float Scale, float X, float Y, float W, float H, int32 Layer)
{
	AddText(Text, FBox2f(FVector2f(X, Y), FVector2f(X + W, Y + H)), Color, Font, Scale, TEXT("widget"));
	if (!GElements.IsEmpty() && GElements.Last().Src == TEXT("widget") && GElements.Last().Text == Text)
	{
		GElements.Last().bBlock = true;
		GElements.Last().Layer = Layer;
	}
}

void EIUiState::WidgetLine(const FString& Text, const FLinearColor& Color, const FSlateFontInfo& Font, float X, float Y, float W, float H, int32 Layer)
{
	AddText(Text, FBox2f(FVector2f(X, Y), FVector2f(X + W, Y + H)), Color, Font, 1.0f, TEXT("widget"));
	if (!GElements.IsEmpty() && GElements.Last().Src == TEXT("widget") && GElements.Last().Text == Text)
	{
		GElements.Last().Layer = Layer;
	}
}

void EIUiState::WidgetGlyphs(const FBox2f& Box)
{
	if (!GGlyphBoxes.Contains(Box)) GGlyphBoxes.Add(Box);
}

void EIUiState::WidgetPicture(const FString& Name, float X, float Y, float W, float H, int32 Layer)
{
	FElement E;
	E.Layer = Layer;
	E.Kind = TEXT("image");
	E.Tex = Name;
	E.Rect = FBox2f(FVector2f(X, Y), FVector2f(X + W, Y + H));
	E.Src = TEXT("widget");
	GElements.Add(MoveTemp(E));
}

void EIUiState::WidgetButton(const FString& Role, bool bEnabled, float X, float Y, float W, float H, int32 Layer)
{
	FElement E;
	E.Layer = Layer;
	E.Kind = TEXT("button");
	E.Rect = FBox2f(FVector2f(X, Y), FVector2f(X + W, Y + H));
	E.Shape = Role;
	E.bEnabled = bEnabled;
	E.Src = TEXT("widget");
	GElements.Add(MoveTemp(E));
}

void EIUiState::Begin()
{
	GElements.Reset();
#if WITH_SLATE_DEBUGGING
	if (!GSlateHook.IsValid())
	{
		GSlateHook = FSlateDebugging::EndWindow.AddStatic(&ReadSlate);
	}
#endif
	GRecording = true;
}

int32 EIUiState::ElementCount()
{
	return GElements.Num();
}

void EIUiState::Finish(const FString& Path, const FString& State, const TArray<FString>& Panels)
{
	GRecording = false;
	int32 W = 0, H = 0;
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		const FIntPoint Size = GEngine->GameViewport->Viewport->GetSizeXY();
		W = Size.X;
		H = Size.Y;
	}
	// Bottom layer first: the comparer needs to know what covers what.
	GElements.StableSort([](const FElement& A, const FElement& B) { return A.Layer < B.Layer; });
	FString J;
	J.Reserve(GElements.Num() * 512);
	J += TEXT("{\"schema\":1,\"engine\":\"unreal\",\"state\":");
	Escape(J, State);
	J += FString::Printf(TEXT(",\"size\":[%d,%d],\"k\":%.4f,\"panels\":["), W, H, float(H) / 600.0f);
	for (int32 I = 0; I < Panels.Num(); ++I)
	{
		J += I ? TEXT(",") : TEXT("");
		Escape(J, Panels[I]);
	}
	J += TEXT("],\"elements\":[");
	for (int32 I = 0; I < GElements.Num(); ++I)
	{
		const FElement& E = GElements[I];
		J += I ? TEXT(",\n{") : TEXT("\n{");
		J += TEXT("\"kind\":");
		Escape(J, E.Kind);
		const FVector2f Size = E.Rect.GetSize();
		J += FString::Printf(TEXT(",\"rect\":[%.2f,%.2f,%.2f,%.2f]"), E.Rect.Min.X, E.Rect.Min.Y, Size.X, Size.Y);
		const TCHAR* ColourKey = E.Kind == TEXT("image") ? TEXT("tint") : TEXT("color");
		J += FString::Printf(TEXT(",\"%s\":[%.3f,%.3f,%.3f,%.3f]"), ColourKey, E.Color.R, E.Color.G, E.Color.B, E.Color.A);
		if (E.Kind == TEXT("text"))
		{
			J += TEXT(",\"text\":");
			Escape(J, E.Text);
			J += FString::Printf(TEXT(",\"px\":%.2f,\"block\":%s,\"font\":"), E.Px, E.bBlock ? TEXT("true") : TEXT("false"));
			Escape(J, E.Font);
		}
		if (E.Kind == TEXT("image"))
		{
			J += TEXT(",\"tex\":");
			Escape(J, E.Tex);
			J += TEXT(",\"thumb\":");
			Escape(J, E.Thumb);
		}
		if (E.Kind == TEXT("fill"))
		{
			J += TEXT(",\"shape\":");
			Escape(J, E.Shape);
		}
		if (E.Kind == TEXT("button"))
		{
			J += FString::Printf(TEXT(",\"enabled\":%s,\"role\":"), E.bEnabled ? TEXT("true") : TEXT("false"));
			Escape(J, E.Shape);
		}
		J += TEXT(",\"src\":");
		Escape(J, E.Src);
		J += TEXT("}");
	}
	J += TEXT("\n]}\n");
	FFileHelper::SaveStringToFile(J, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	GElements.Reset();
}
