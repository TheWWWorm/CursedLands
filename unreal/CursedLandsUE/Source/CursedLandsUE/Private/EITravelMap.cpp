// The global travel map (ui/travel_map.gd TravelMap) and its screen.
#include "EITravelMap.h"
#include "EISeatScreens.h"
#include "EIServerLaunch.h"
#include "EIPlayerController.h"  // PAR-9f7fc04: the field key bindings
#include "EITravelClouds.h"
#include "EIPadPanel.h"

#include "Components/AudioComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "EIAudioSubsystem.h"
#include "EICamp.h"
#include "EIFigureComponent.h"
#include "EIFormats_camp.h"
#include "EIFormats_hud.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EISaveScreens.h"
#include "EIPortraits.h"
#include "EIScriptSubsystem.h"
#include "EIText.h"
#include "EITipPaint.h"
#include "EIUIFont.h"
#include "EIUnrealConvert.h"
#include "EIZoneObjectives.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SLeafWidget.h"

namespace
{
constexpr double TravelStageCm = -3000000.0;  // 30 km below the world
// The astral layers: [island z, ARGB, U speed (1/s), V offset, V flipped].
struct FTravelLayer
{
	float Z;
	uint32 Argb;
	float Speed, V;
	bool bFlip;
};
const FTravelLayer TravelLayers[3] = {{-0.5f, 0x649b00e1u, 0.01f, 0.3f, true}, {0.7f, 0x6e9b007du, 1.0f / 60.0f, 0.6f, false},
	{2.0f, 0xb9690ac3u, 1.0f / 30.0f, 0.0f, false}};
constexpr int32 TravelCloudSize = 256;
const FLinearColor TravelText(FColor(0xe4, 0xd7, 0xa7));
const FLinearColor QuestLocationTint(1.0f, 0.25f, 0.60f);

UEIGameDataSubsystem* TravelData(const UObject* C)
{
	UEIGameDataSubsystem* D = C ? UEIGameDataSubsystem::Get(C) : nullptr;
	return D && D->IsOpen() ? D : nullptr;
}

TSharedPtr<FSlateFontMeasure> TravelMeasure()
{
	return FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
}

// Bilinear, wrapping sample of a 32 x 32 octave.
float TravelSample(const float* Oct, float U, float V)
{
	U = U * 32.0f - 0.5f;
	V = V * 32.0f - 0.5f;
	const int32 X0 = FMath::FloorToInt(U), Y0 = FMath::FloorToInt(V);
	const float FX = U - float(X0), FY = V - float(Y0);
	auto At = [Oct](int32 X, int32 Y) { return Oct[(Y & 31) * 32 + (X & 31)]; };
	return FMath::Lerp(FMath::Lerp(At(X0, Y0), At(X0 + 1, Y0), FX), FMath::Lerp(At(X0, Y0 + 1), At(X0 + 1, Y0 + 1), FX), FY);
}
}  // namespace

// --- the screen -------------------------------------------------------------

class SEITravelMapView : public SLeafWidget, public IEIPadPanel
{
public:
	SLATE_BEGIN_ARGS(SEITravelMapView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&) { Register(); }
	// TravelMap under the pad: the turn and camp buttons, the briefs and pieces, the extra buttons as targets;
	// the right stick turns the island (pad_targets, pad_right_stick).
	mutable FGeometry PaintGeometry;
	virtual bool PadActive() const override { const AEITravelMap* M = Map.Get(); return M && M->IsOpen() && !M->IsCovered(); }
	virtual void PadTargets(TArray<FBox2D>& Out) const override
	{
		const AEITravelMap* M = Map.Get();
		const FGeometry& G = PaintGeometry;
		if (!M || G.GetLocalSize().Y <= 0.0f) return;
		const float k = K(G);
		const FVector2f Size = G.GetLocalSize() * G.Scale;
		const auto Abs = [&](float X, float Y) { return FVector2D(G.LocalToAbsolute(FVector2f(Size.X * 0.5f + (X - 400.0f) * k, Y * k) / G.Scale)); };
		const ei::hud::Rect Buttons[3] = {{737, 537, 48, 48}, {689, 537, 48, 48}, {15, 525, 92, 60}};
		for (int32 I = 0; I < 3; ++I)
		{
			if (I == 2 && M->bNoCamp) continue;
			const ei::hud::Rect R = ei::travel::anchored(Buttons[I], M->Width800);
			Out.Add(FBox2D(Abs(R.x, R.y), Abs(R.x + R.w, R.y + R.h)));
		}
		TArray<FVector2f> Points;
		M->PadPoints(Points);
		for (const FVector2f& P : Points) Out.Add(FBox2D(Abs(P.X - 12.0f, P.Y - 12.0f), Abs(P.X + 12.0f, P.Y + 12.0f)));
		for (const FExtra& E : Extras)
			Out.Add(FBox2D(FVector2D(G.LocalToAbsolute((E.Centre - E.Size * 0.5f) / G.Scale)), FVector2D(G.LocalToAbsolute((E.Centre + E.Size * 0.5f) / G.Scale))));
	}
	virtual bool PadRightStick(float X, float Y, float Dt) override
	{
		if (AEITravelMap* M = Map.Get(); M && FMath::Abs(X) > 0.2f) M->PadTurn(Dt * X * UE_HALF_PI);
		return true;
	}
	TWeakObjectPtr<AEITravelMap> Map;
	FSlateBrush ViewBrush, SaveloadBrush, LayerBrush[3];
	mutable FSlateBrush PreviewBrush;  // the hovered section's map (CL-550), set while painting
	bool bSaveload = false;
	FVector2f Pointer = FVector2f(-1.0f, -1.0f);
	mutable EITip::FState Tip;  // the buttons' tips (TipLayer)
	bool bDrag = false;
	float DragX = 0.0f;
	// _build_extra's buttons, bottom centre (pixels): Stay here (Option -1),
	// the cross-island routes and the return trips (their option).
	struct FExtra
	{
		FVector2f Centre, Size;
		int32 Option = -1;
		FString Tip;
	};
	mutable TArray<FExtra> Extras;
	// A pointer a smoke run rested (HoverExtra): Slate's synthetic moves (the
	// real cursor, no motion) leave it; a real mouse move takes over.
	bool bPinned = false;

	// 800-space: the 4:3 frame's height, x from the window's centre.
	static float K(const FGeometry& G) { return FMath::Max(G.GetLocalSize().Y * G.Scale, 1.0f) / 600.0f; }
	FVector2f To800(const FGeometry& G, const FVector2f& Local) const
	{
		const FVector2f P = Local * G.Scale;
		const FVector2f Size = G.GetLocalSize() * G.Scale;
		const float k = K(G);
		return FVector2f(400.0f + (P.X - Size.X * 0.5f) / k, P.Y / k);
	}

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(800.0, 600.0); }
	virtual bool SupportsKeyboardFocus() const override { return true; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const override
	{
		PaintGeometry = IEIPadPanel::DesktopGeometry(Args, G);
		AEITravelMap* M = Map.Get();
		if (!M || !M->IsOpen())
		{
			return Layer;
		}
		const float Scale = G.Scale;
		const FVector2f Size = G.GetLocalSize() * Scale;
		const FVector2f Abs = G.GetAbsolutePosition();
		const float k = K(G);
		const float W800 = Size.X / k;
		M->Width800 = W800;
		auto Px = [&](float X, float Y, float W, float H) { return G.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale)); };
		auto X800 = [&](float X) { return Size.X * 0.5f + (X - 400.0f) * k; };
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
		// The renderer's clear colour (0, 0, 10).
		FSlateDrawElement::MakeBox(Out, Layer, Px(0.0f, 0.0f, Size.X, Size.Y), White, ESlateDrawEffect::None, FLinearColor(FColor(0, 0, 10)));
		// An astral layer: its square in the island plane as a projected grid.
		auto DrawLayer = [&](int32 L, int32 Lr)
		{
			if (!LayerBrush[L].GetResourceObject())
			{
				return;
			}
			constexpr int32 N = 12;
			const FTravelLayer& T = TravelLayers[L];
			const float Half = AEITravelMap::LayerSize() * 0.5f;
			const float Scroll = FMath::Frac(M->Clock * T.Speed);
			TArray<FSlateVertex> Verts;
			TArray<SlateIndex> Indices;
			for (int32 J = 0; J <= N; ++J)
			{
				for (int32 I = 0; I <= N; ++I)
				{
					const float U = float(I) / N, V = float(J) / N;
					const ei::Vec3 P{-Half + U * 2.0f * Half, Half - V * 2.0f * Half, T.Z};
					float SX = 400.0f, SY = 300.0f;
					ei::travel::project(ei::travel::viewPoint(P, M->Angle), SX, SY);
					const FVector2f UV = FVector2f(U + Scroll, (T.bFlip ? 1.0f - V : V) + T.V);
					Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + X800(SX), Abs.Y + SY * k), UV, FColor::White));
				}
			}
			for (int32 J = 0; J < N; ++J)
			{
				for (int32 I = 0; I < N; ++I)
				{
					const SlateIndex A = SlateIndex(J * (N + 1) + I), B = A + 1, C = A + (N + 1), D = C + 1;
					Indices.Append({A, B, D, A, D, C});
				}
			}
			const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(LayerBrush[L]);
			FSlateDrawElement::MakeCustomVerts(Out, Lr, Handle, Verts, Indices, nullptr, 0, 0, ESlateDrawEffect::None,
				ESlateBatchDrawFlag::TileU | ESlateBatchDrawFlag::TileV);
		};
		DrawLayer(0, Layer + 1);
		if (ViewBrush.GetResourceObject())
		{
			FSlateDrawElement::MakeBox(Out, Layer + 2, Px(0.0f, 0.0f, Size.X, Size.Y), &ViewBrush, AEIPortraits::SlateEffect);
		}
		DrawLayer(1, Layer + 3);
		DrawLayer(2, Layer + 4);
		// The interface: black panels in 5-point saveload frames, font 2 text with its shadow.
		const TSharedPtr<FSlateFontMeasure> Measure = TravelMeasure();
		const int32 FontPx = ei::camp::fontPx(2, k);
		const FSlateFontInfo Font = EIUIFont::Info(FontPx);
		const float Shadow = FMath::Max(1.0f, FMath::RoundToFloat(k));
		auto Anch = [&](const ei::hud::Rect& R) { return ei::travel::anchored(R, W800); };
		auto Panel = [&](const ei::hud::Rect& Bg, const ei::hud::Rect& Frame)
		{
			// _panel(bg, frame, right): the frame moves with its panel's anchoring.
			const ei::hud::Rect B = Anch(Bg);
			const ei::hud::Rect F{Frame.x + (B.x - Bg.x), Frame.y, Frame.w, Frame.h};
			FSlateDrawElement::MakeBox(Out, Layer + 5, Px(X800(B.x), B.y * k, B.w * k, B.h * k), White, ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, float(0xa0) / 255.0f));
			if (!bSaveload)
			{
				return;
			}
			const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(SaveloadBrush);
			for (const ei::talk::Quad& Q : ei::talk::frameQuads({F.x, F.y, F.w, F.h}))
			{
				TArray<FSlateVertex> V;
				for (int32 I = 0; I < 4; ++I)
				{
					V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + X800(Q.x[I]), Abs.Y + Q.y[I] * k),
						FVector2f(Q.u[I] / 256.0f, 1.0f - Q.v[I] / 256.0f), FColor::White));
				}
				FSlateDrawElement::MakeCustomVerts(Out, Layer + 6, Handle, V, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
			}
		};
		auto Text = [&](const ei::hud::Rect& R, const FString& S, bool bCentre)
		{
			const ei::hud::Rect A = Anch(R);
			const float Tw = Measure.IsValid() ? float(Measure->Measure(S, Font).X) : 0.0f;
			const float LineH = EIUIFont::LineHeight(FontPx);
			const float X = bCentre ? X800(A.x) + (A.w * k - Tw) * 0.5f : X800(A.x);
			const float Y = A.y * k + (A.h * k - LineH) * 0.5f;
			FSlateDrawElement::MakeText(Out, Layer + 7, Px(X + Shadow, Y + Shadow, Tw + 8.0f, LineH * 2.0f), S, Font, ESlateDrawEffect::None, EIUIFont::ShadowColor);
			FSlateDrawElement::MakeText(Out, Layer + 8, Px(X, Y, Tw + 8.0f, LineH * 2.0f), S, Font, ESlateDrawEffect::None, TravelText);
		};
		UEIGameDataSubsystem* Data = TravelData(M);
		auto Line = [Data](const FString& Key, const FString& Fallback)
		{
			const FString T = Data ? Data->TextLine(Key) : FString();
			return T.IsEmpty() ? Fallback : T;
		};
		// The allod and the date (top left).
		Panel({20, 20, 150, 50}, {15, 15, 160, 60});
		Text({20, 25, 150, 20}, Line(TEXT("allod ") + M->Allod, M->Allod), true);
		const UEIScriptSubsystem* Clock = UEIScriptSubsystem::Get(M);
		const FString Day = Line(TEXT("string save_day"), TEXT("Day"));
		Text({20, 45, 150, 20}, UTF8_TO_TCHAR(ei::travel::dayLine(Clock ? float(Clock->GameHours) : 0.0f, TCHAR_TO_UTF8(*Day)).c_str()), true);
		// The buttons: turn right, turn left, camp.
		if (bSaveload)
		{
			const ei::hud::Rect Rs[3] = {{737, 537, 48, 48}, {689, 537, 48, 48}, {15, 525, 92, 60}};
			const float* Uvs[3] = {ei::travel::RightUv, ei::travel::LeftUv, ei::travel::CampUv};
			for (int32 B = 0; B < 3; ++B)
			{
				if (B == 2 && M->bNoCamp)
				{
					continue;
				}
				const ei::hud::Rect R = Anch(Rs[B]);
				const float* Uv = Uvs[B];
				const float X0 = X800(R.x), Y0 = R.y * k, X1 = X800(R.x + R.w), Y1 = (R.y + R.h) * k;
				TArray<FSlateVertex> V;
				const float Xs[4] = {X0, X1, X1, X0}, Ys[4] = {Y0, Y0, Y1, Y1};
				const float Us[4] = {Uv[0], Uv[2], Uv[2], Uv[0]}, Vs[4] = {Uv[1], Uv[1], Uv[3], Uv[3]};
				for (int32 I = 0; I < 4; ++I)
				{
					V.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + Xs[I], Abs.Y + Ys[I]),
						FVector2f(Us[I] / 256.0f, 1.0f - Vs[I] / 256.0f), FColor::White));
				}
				const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(SaveloadBrush);
				FSlateDrawElement::MakeCustomVerts(Out, Layer + 6, Handle, V, {0, 1, 2, 0, 2, 3}, nullptr, 0, 0);
			}
		}
		// The hovered place (top right): its name and its quests.
		if (M->HoverIndex >= 0)
		{
			const int32 N = M->HoverQuests.Num();
			Panel({400, 20, 380, 55.0f + 20.0f * N}, {395, 15, 390, 65.0f + 20.0f * N});
			Text({410, 30, 290, 40}, M->HoverName, false);
			for (int32 I = 0; I < N; ++I)
			{
				Text({420, 60.0f + 20.0f * I, 330, 20}, M->HoverQuests[I], false);
			}
			// CL-550: the section's map under the panel, right-aligned with it, at most 200 x 200 in the 800 frame
			// (drawn from the full-size picture, so it stays sharp at 1440 and 2160 lines).
			if (UTexture2D* Pic = M->HoverPreview.Get(); Pic && Pic->GetSizeX() > 0 && Pic->GetSizeY() > 0)
			{
				const float Aspect = float(Pic->GetSizeX()) / float(Pic->GetSizeY());
				const float Pw = Aspect >= 1.0f ? 200.0f : 200.0f * Aspect, Ph = Aspect >= 1.0f ? 200.0f / Aspect : 200.0f;
				const float Top = 20.0f + 55.0f + 20.0f * N + 14.0f;
				const ei::hud::Rect Bg{780.0f - Pw - 12.0f, Top, Pw + 12.0f, Ph + 12.0f};
				Panel(Bg, {Bg.x - 5.0f, Bg.y - 5.0f, Bg.w + 10.0f, Bg.h + 10.0f});
				const ei::hud::Rect A = Anch({Bg.x + 6.0f, Bg.y + 6.0f, Pw, Ph});
				PreviewBrush.SetResourceObject(Pic);
				PreviewBrush.ImageSize = FVector2D(Pic->GetSizeX(), Pic->GetSizeY());
				FSlateDrawElement::MakeBox(Out, Layer + 7, Px(X800(A.x), A.y * k, A.w * k, A.h * k), &PreviewBrush, ESlateDrawEffect::None, FLinearColor::White);
				++M->PreviewsDrawn;
			}
		}
		// The remake's controls (_build_extra, a bottom-centred column 8 px up,
		// 4 px apart): a button per route into another allod, "Other islands"
		// over a row of return trips (8 px apart), then "Stay here".
		Extras.Reset();
		const float LineH = EIUIFont::LineHeight(FontPx), Sh = LineH + 8.0f * k;
		auto TextW = [&](const FString& S) { return Measure.IsValid() ? float(Measure->Measure(S, Font).X) : 8.0f * S.Len(); };
		auto Button = [&](const FString& S, float Cx, float Cy, int32 Option, const FString& TipText)
		{
			const float Tw = TextW(S), Bw = Tw + 24.0f * k;
			// travel_map.gd: a guest's map shows the routes disabled (b.disabled = not leader), PAR-8b25809.
			const bool bDisabled = M->bReadOnly && Option >= 0;
			const bool bHot = !bDisabled && FMath::Abs(Pointer.X - Cx) < Bw * 0.5f && FMath::Abs(Pointer.Y - Cy) < Sh * 0.5f;
			// StyleBoxFlat: the translucent fill inside its 1 px border.
			const float X0 = Cx - Bw * 0.5f, Y0 = Cy - Sh * 0.5f;
			const FLinearColor Edge = bHot ? TravelText : FLinearColor(0.43f, 0.36f, 0.2f);
			FSlateDrawElement::MakeBox(Out, Layer + 5, Px(X0 + 1.0f, Y0 + 1.0f, Bw - 2.0f, Sh - 2.0f), White, ESlateDrawEffect::None, FLinearColor(0.06f, 0.05f, 0.09f, 0.9f));
			for (const FVector4f& R : {FVector4f(X0, Y0, Bw, 1.0f), FVector4f(X0, Y0 + Sh - 1.0f, Bw, 1.0f), FVector4f(X0, Y0 + 1.0f, 1.0f, Sh - 2.0f), FVector4f(X0 + Bw - 1.0f, Y0 + 1.0f, 1.0f, Sh - 2.0f)})
			{
				FSlateDrawElement::MakeBox(Out, Layer + 6, Px(R.X, R.Y, R.Z, R.W), White, ESlateDrawEffect::None, Edge);
			}
			FSlateDrawElement::MakeText(Out, Layer + 8, Px(Cx - Tw * 0.5f, Cy - LineH * 0.5f, Tw + 8.0f, Sh * 2.0f), S, Font, ESlateDrawEffect::None,
				bDisabled ? TravelText.CopyWithNewOpacity(0.5f) : TravelText);
			Extras.Add({FVector2f(Cx, Cy), FVector2f(Bw, Sh), Option, TipText});
		};
		TArray<int32> Cross, Returns;
		for (int32 I = 0; I < M->Options.Num(); ++I)
		{
			if (!M->Options[I].ReturnAllod.IsEmpty())
			{
				Returns.Add(I);
			}
			else if (M->Options[I].bCross)
			{
				Cross.Add(I);
			}
		}
		const float Gap = 4.0f * k;
		float Bottom = Size.Y - 8.0f * k;
		if (!M->bReadOnly)
		{
			Button(EIText::T(TEXT("Stay here")), Size.X * 0.5f, Bottom - Sh * 0.5f, -1, FString());
		}
		else
		{
			// travel_map.gd: a guest reads who picks, centred with a black outline (PAR-8b25809).
			const FString Leader = EIText::T(TEXT("The party leader chooses the destination."));
			const float Lw = TextW(Leader), Lx = Size.X * 0.5f - Lw * 0.5f, Ly = Bottom - Sh * 0.5f - LineH * 0.5f;
			for (const FVector2f D : {FVector2f(-Shadow, 0.0f), FVector2f(Shadow, 0.0f), FVector2f(0.0f, -Shadow), FVector2f(0.0f, Shadow)})
			{
				FSlateDrawElement::MakeText(Out, Layer + 7, Px(Lx + D.X, Ly + D.Y, Lw + 8.0f, LineH * 2.0f), Leader, Font, ESlateDrawEffect::None, FLinearColor::Black);
			}
			FSlateDrawElement::MakeText(Out, Layer + 8, Px(Lx, Ly, Lw + 8.0f, LineH * 2.0f), Leader, Font, ESlateDrawEffect::None, TravelText);
			++M->LeaderNotes;
		}
		Bottom -= Sh + Gap;
		if (!Returns.IsEmpty())
		{
			TArray<FString> Labels;
			float RowW = 0.0f;
			for (const int32 I : Returns)
			{
				const FEITravelOption& O = M->Options[I];
				const FString Island = Line(TEXT("allod ") + O.ReturnAllod, O.ReturnAllod);
				Labels.Add(EIText::T(TEXT("Return to %s")).Replace(TEXT("%s"), *Island));
				RowW += TextW(Labels.Last()) + 24.0f * k + (Labels.Num() > 1 ? 8.0f * k : 0.0f);
			}
			float X = Size.X * 0.5f - RowW * 0.5f;
			for (int32 J = 0; J < Returns.Num(); ++J)
			{
				const float Bw = TextW(Labels[J]) + 24.0f * k;
				const FEITravelOption& O = M->Options[Returns[J]];
				Button(Labels[J], X + Bw * 0.5f, Bottom - Sh * 0.5f, Returns[J], EIText::T(TEXT("Travel to %s. Your progress is kept.")).Replace(TEXT("%s"), *O.Title));
				X += Bw + 8.0f * k;
			}
			Bottom -= Sh + Gap;
			// "Other islands", centred, with its black outline.
			const FString Head = EIText::T(TEXT("Other islands"));
			const float Hw = TextW(Head), Hx = Size.X * 0.5f - Hw * 0.5f, Hy = Bottom - LineH;
			for (const FVector2f D : {FVector2f(-Shadow, 0.0f), FVector2f(Shadow, 0.0f), FVector2f(0.0f, -Shadow), FVector2f(0.0f, Shadow)})
			{
				FSlateDrawElement::MakeText(Out, Layer + 7, Px(Hx + D.X, Hy + D.Y, Hw + 8.0f, LineH * 2.0f), Head, Font, ESlateDrawEffect::None, FLinearColor::Black);
			}
			FSlateDrawElement::MakeText(Out, Layer + 8, Px(Hx, Hy, Hw + 8.0f, LineH * 2.0f), Head, Font, ESlateDrawEffect::None, TravelText);
			Bottom -= LineH + Gap;
		}
		for (int32 J = Cross.Num() - 1; J >= 0; --J)
		{
			const FEITravelOption& O = M->Options[Cross[J]];
			Button(O.Title.IsEmpty() ? O.Zone : O.Title, Size.X * 0.5f, Bottom - Sh * 0.5f, Cross[J], FString());
			Bottom -= Sh + Gap;
		}
		M->ExtraButtons = Extras.Num();
		M->ExtraLabels.Reset();
		for (const int32 I : Returns)
		{
			M->ExtraLabels += (M->ExtraLabels.IsEmpty() ? TEXT("") : TEXT(" | ")) + EIText::T(TEXT("Return to %s")).Replace(TEXT("%s"), *Line(TEXT("allod ") + M->Options[I].ReturnAllod, M->Options[I].ReturnAllod));
		}
		// The buttons' tips.
		const FVector2f P = To800(G, Pointer / Scale);
		const int32 B = Pointer.X >= 0.0f ? ei::travel::buttonAt(P.X, P.Y, W800, M->bNoCamp) : -1;
		// TravelMap._get_tooltip: the edition's whole tip (the camp's has four
		// lines); a return trip's button: "Travel to %s. Your progress is kept.".
		const FExtra* HotExtra = ExtraAt(Pointer);
		EITip::Update(Tip, Pointer, HotExtra && !HotExtra->Tip.IsEmpty() ? HotExtra->Tip
			: B >= 0 && Data ? Data->TipText(FString::Printf(TEXT("tip %d"), B == 0 ? 90102 : B == 1 ? 90101 : 90100)) : FString());
		return FMath::Max(Layer + 10, EITip::Paint(Out, Layer + 9, Px, Size, Tip));
	}

	const FExtra* ExtraAt(const FVector2f& Px) const
	{
		for (const FExtra& E : Extras)
		{
			if (FMath::Abs(Px.X - E.Centre.X) < E.Size.X * 0.5f && FMath::Abs(Px.Y - E.Centre.Y) < E.Size.Y * 0.5f)
			{
				return &E;
			}
		}
		return nullptr;
	}

	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override
	{
		AEITravelMap* M = Map.Get();
		if (bPinned && E.GetCursorDelta().IsNearlyZero())
		{
			return FReply::Handled();
		}
		bPinned = false;
		const FVector2f Local = G.AbsoluteToLocal(E.GetScreenSpacePosition());
		Pointer = Local * G.Scale;
		if (M && bDrag)
		{
			M->DragTurn(Pointer.X - DragX);
			DragX = Pointer.X;
		}
		else if (M && !M->bPinnedHover)
		{
			const FVector2f P = To800(G, Local);
			M->Hover(P.X, P.Y);
		}
		return FReply::Handled();
	}

	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override
	{
		AEITravelMap* M = Map.Get();
		if (!M)
		{
			return FReply::Unhandled();
		}
		EITip::Press(Tip);  // TipLayer: a press hides the tip
		const FVector2f Local = G.AbsoluteToLocal(E.GetScreenSpacePosition());
		if (E.GetEffectingButton() == EKeys::RightMouseButton)
		{
			bDrag = true;
			DragX = Local.X * G.Scale;
			return FReply::Handled().CaptureMouse(SharedThis(this));
		}
		if (E.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			if (const FExtra* X = ExtraAt(Local * G.Scale))
			{
				if (X->Option < 0)
				{
					if (M->OnStay)
					{
						M->OnStay();
					}
				}
				else
				{
					M->PressExtra(X->Option);
				}
				return FReply::Handled();
			}
			const FVector2f P = To800(G, Local);
			M->Press(P.X, P.Y);
		}
		return FReply::Handled();
	}

	virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent& E) override
	{
		if (AEITravelMap* M = Map.Get())
		{
			M->Release();
		}
		if (bDrag && E.GetEffectingButton() == EKeys::RightMouseButton)
		{
			bDrag = false;
			return FReply::Handled().ReleaseMouseCapture();
		}
		return FReply::Handled();
	}

	virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent& E) override
	{
		AEITravelMap* M = Map.Get();
		if (M && E.GetKey() == EKeys::Escape && M->OnMenu)
		{
			M->OnMenu();  // Esc: the game menu
			return FReply::Handled();
		}
		if (M && !E.IsRepeat() && M->Key(E.GetKey()))
		{
			return FReply::Handled();  // H, quick save / load (PAR-9f7fc04)
		}
		return FReply::Unhandled();
	}
};

// --- the map ------------------------------------------------------------------

AEITravelMap::AEITravelMap()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Rng.Initialize(int32(FPlatformTime::Cycles()));
}

bool AEITravelMap::PressExtra(int32 Option)
{
	// A guest's map is read-only: its route buttons are shown disabled and pick nothing (PAR-8b25809).
	if (bReadOnly || !Options.IsValidIndex(Option))
	{
		return false;
	}
	Sound(TEXT("ok"));
	Picked = Options[Option].Zone;
	++Picks;
	if (OnPicked)
	{
		const FOption O = Options[Option];  // the callback closes the map
		OnPicked(O);
	}
	return true;
}

bool AEITravelMap::HoverExtra(int32 Option)
{
	if (!View.IsValid())
	{
		return false;
	}
	for (const SEITravelMapView::FExtra& E : View->Extras)
	{
		if (E.Option == Option)
		{
			View->Pointer = E.Centre;
			View->bPinned = true;
			return true;
		}
	}
	return false;
}

float AEITravelMap::LayerSize()
{
	return 600.0f * 0.0025f * ei::hud::InterfaceK * 25.0f;
}

float AEITravelMap::LayerZ(int32 I) const
{
	return TravelLayers[FMath::Clamp(I, 0, 2)].Z;
}

UTexture2D* AEITravelMap::LayerTexture(int32 I) const
{
	return AstralLayers.IsValidIndex(I) ? AstralLayers[I].Get() : nullptr;
}

FVector AEITravelMap::ToStage(const ei::Vec3& V) const
{
	// The interface camera (x right, y down, z forward, metres) on the stage: forward +X.
	return GetActorLocation() + FVector(V.z, V.x, -V.y) * 100.0;
}

void AEITravelMap::Sound(const TCHAR* Name) const
{
	UEIAudioSubsystem::Ui(this, FString::Printf(TEXT("buttons\\globalmap\\%s.wav"), Name));
}

AEITravelMap::FFigure* AEITravelMap::AddFigure(TArray<FFigure>& Into, const FString& Model, const FString& Texture, const ei::Vec3& At, float Scale, const FString& Id)
{
	UEIGameDataSubsystem* Data = TravelData(this);
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIFigureUnlit.M_EIFigureUnlit"));
	if (!Data || !Base || Model.IsEmpty())
	{
		return nullptr;
	}
	UEIFigureComponent* F = NewObject<UEIFigureComponent>(this);
	F->SetupAttachment(RootComponent);
	F->RegisterComponent();
	F->SetTickableWhenPaused(true);
	if (!F->Setup(Model, Texture, FVector(0.5), TArray<FString>()))
	{
		F->DestroyComponent();
		return nullptr;
	}
	FFigure& Out = Into.AddDefaulted_GetRef();
	Out.Id = Id;
	Out.Figure = F;
	Out.At = At;
	Out.Scale = Scale;
	// CI3DFigure: one unshaded material, tinted per state.
	UMaterialInterface* Lit = Data->FigureMaterial(Texture);
	UTexture* Tex = nullptr;
	if (Lit)
	{
		Lit->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Tex")), Tex);
	}
	UMaterialInstanceDynamic* Mat = UMaterialInstanceDynamic::Create(Base, this);
	if (Tex)
	{
		Mat->SetTextureParameterValue(TEXT("Tex"), Tex);
	}
	Out.Mats.Add(Mat);
	Keep.Append({F, Mat});
	TArray<USceneComponent*> Meshes;
	F->GetChildrenComponents(true, Meshes);
	for (USceneComponent* P : Meshes)
	{
		if (UStaticMeshComponent* M = Cast<UStaticMeshComponent>(P))
		{
			for (int32 Slot = 0; Slot < M->GetNumMaterials(); ++Slot)
			{
				M->SetMaterial(Slot, Mat);
			}
			M->SetCastShadow(false);
			M->SetVisibleInSceneCaptureOnly(true);
			if (Capture)
			{
				Capture->ShowOnlyComponents.Add(M);
			}
		}
	}
	// Its triangles for picking (island space).
	if (const ei::FigModel* Fm = Data->Model(Model))
	{
		Out.Tris = ei::travel::figureTriangles(*Fm, {0.5f, 0.5f, 0.5f}, At, Scale);
	}
	return &Out;
}

void AEITravelMap::Place(FFigure& F)
{
	if (!F.Figure)
	{
		return;
	}
	// The island's turn: RotZ(angle), then RotX(144 degrees), in view space;
	// the EI local axes (Unreal x, -y, z) onto the stage.
	const float Cz = FMath::Cos(Angle), Sz = FMath::Sin(Angle), Cx = FMath::Cos(ei::travel::Tilt), Sx = FMath::Sin(ei::travel::Tilt);
	auto Axis = [&](float X, float Y, float Z)
	{
		const float X1 = X * Cz - Y * Sz, Y1 = X * Sz + Y * Cz;
		const float Y2 = Y1 * Cx - Z * Sx, Z2 = Y1 * Sx + Z * Cx;
		return FVector(Z2, X1, -Y2);
	};
	const FMatrix Basis(Axis(1, 0, 0), Axis(0, -1, 0), Axis(0, 0, 1), FVector::ZeroVector);
	F.Figure->SetWorldTransform(FTransform(FQuat(Basis), ToStage(ei::travel::viewPoint(F.At, Angle)), FVector(F.Scale)));
}

void AEITravelMap::PlaceAll()
{
	for (TArray<FFigure>* L : {&PieceFigs, &BriefFigs, &Others})
	{
		for (FFigure& F : *L)
		{
			Place(F);
		}
	}
}

void AEITravelMap::ClearFigures()
{
	for (TArray<FFigure>* L : {&PieceFigs, &BriefFigs, &Others})
	{
		for (FFigure& F : *L)
		{
			if (F.Figure)
			{
				TArray<USceneComponent*> Meshes;
				F.Figure->GetChildrenComponents(true, Meshes);
				for (USceneComponent* C : Meshes)
				{
					C->DestroyComponent();
				}
				F.Figure->DestroyComponent();
			}
		}
		L->Reset();
	}
	Keep.Reset();
	ArrowIndex = -1;
	if (Capture)
	{
		Capture->ShowOnlyComponents.Reset();
	}
}

bool AEITravelMap::SeparateBrief(int32 Piece) const
{
	// The healer's cave and the starting areas are their own destinations.
	return PieceFigs.IsValidIndex(Piece) && (PieceFigs[Piece].Id == TEXT("gz2g") || StartZones.Contains(PieceFigs[Piece].Id));
}

const AEITravelMap::FOption* AEITravelMap::Offer(const FString& Zone) const
{
	// _offer: the quickest offered route to the zone.
	const FOption* Best = nullptr;
	for (const FOption& O : Options)
	{
		if (O.Zone == Zone && (!Best || O.Hours < Best->Hours))
		{
			Best = &O;
		}
	}
	return Best;
}

// Both seats resolve a pressed piece or button to an offered route. Only
// the authority applies that row, including its revisit and return rules.
AEITravelMap* AEICampaignViewController::FieldTravelMap() const
{
	const auto S = FieldScreens();
	return S.Map ? S.Map->Get() : nullptr;
}

bool FEISeatScreens::MapVisible() const
{
	const auto* Screen = Map ? Map->Get() : nullptr;
	return Screen && Screen->IsOpen();
}

bool AEICampaignViewController::SeatMapUp() const
{
	return FieldScreens().MapVisible();
}

bool AEITravelMap::OpenForSeat(APlayerController& Player, TObjectPtr<AEITravelMap>& Slot, const FString& Edge,
	const TArray<FOption>& Routes, const TArray<FString>& Starts, bool bLeader, FChoice Respond, int64 Offer)
{
	if (!Slot)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Slot = Player.GetWorld()->SpawnActor<AEITravelMap>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!Slot) return false;
		const TWeakObjectPtr<AEICampaignViewController> Seat(Cast<AEICampaignViewController>(&Player));
		Slot->BindSeat([Seat](const FString& Zone)
		{
			if (auto* PC = Seat.Get()) PC->FieldTravelObjectives(Zone);
		}, [Seat]
		{
			if (auto* PC = Seat.Get()) PC->FieldOpenEscMenu();
		});
	}
	// The same offer can arrive with a new leader. Keep its page and update who may confirm.
	const bool bSame = Slot->IsOpen() && Offer && Offer == Slot->OpenOffer;
	if (Slot->IsOpen() && !bSame) Slot->Close();
	Slot->BindChoices(bLeader, MoveTemp(Respond));
	if (!bSame)
	{
		Slot->OpenOffer = Offer;
		Slot->Open(Edge, Routes, Starts);
	}
	if (!Slot->IsOpen()) return false;
	Player.SetShowMouseCursor(true);
	return true;
}

void AEITravelMap::BindChoices(bool bLeader, FChoice Respond)
{
	bReadOnly = !bLeader;
	if (const auto Page = CoverPage.Pin(); Page && Page->Mode == SEIZoneObjectives::EMode::Travel)
		Page->bMayConfirm = bLeader;
	OnPicked = [this, Respond](const FOption& Selected)
	{
		if (!bOpen || bReadOnly) return;
		const int32 Index = Options.IndexOfByPredicate([&](const FOption& O)
		{
			return O.Zone == Selected.Zone && O.Entrance == Selected.Entrance && O.Hours == Selected.Hours
				&& O.ReturnAllod == Selected.ReturnAllod && O.bRevisit == Selected.bRevisit && O.bCross == Selected.bCross;
		});
		if (Index != INDEX_NONE) Respond.ExecuteIfBound(Index);
	};
	OnStay = [this, Respond] { if (bOpen && !bReadOnly) Respond.ExecuteIfBound(INDEX_NONE); };
}

void AEITravelMap::Open(const FString& Edge, const TArray<FOption>& InOptions, const TArray<FString>& InStartZones)
{
	UEIGameDataSubsystem* Data = TravelData(this);
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	if (!Data || !Data->Game().texts)
	{
		return;
	}
	ClearFigures();
	Options = InOptions;
	StartZones = InStartZones;
	Here = Edge.ToLower();
	// A headless game needs only the choices and callbacks. The clients
	// build the interactive projection from these same options.
	if (EIServer::Requested()) {bOpen = true; return;}
	const ei::GameData& Game = Data->Game();
	const ei::daylight::Campaign C = ei::daylight::parseCampaign(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage));
	auto Var = [Script](const FString& Key) { return Script ? Script->Var(TCHAR_TO_UTF8(*Key)) : 0.0f; };
	const ei::daylight::Zone* Hz = C.zone(TCHAR_TO_UTF8(*Here));
	Allod = Hz ? FString(UTF8_TO_TCHAR(Hz->allod.c_str())).ToLower() : FString();
	if (Allod.IsEmpty() && !Options.IsEmpty())
	{
		const ei::daylight::Zone* Oz = C.zone(TCHAR_TO_UTF8(*Options[0].Zone));
		Allod = Oz ? FString(UTF8_TO_TCHAR(Oz->allod.c_str())).ToLower() : FString(TEXT("gipat"));
	}
	Highlight = Allod == TEXT("ingos") ? FLinearColor(0.37109375f, 0.5078125f, 0.625f)
		: Allod == TEXT("suslanger") ? FLinearColor(0.390625f, 0.1953125f, 0.0859375f) : FLinearColor(0.0f, 1.0f, 0.0f);
	bLink = Allod == TEXT("gipat");
	bNoCamp = FMath::IsNearlyEqual(Var(TEXT("i.nocamp")), 1.0f);
	SetActorLocation(FVector(0.0, 0.0, TravelStageCm));
	if (!Capture)
	{
		Target = NewObject<UTextureRenderTarget2D>(this);
		Target->RenderTargetFormat = RTF_RGBA16f;
		Target->ClearColor = FLinearColor(0.0f, 0.0f, 0.0f, 1.0f);
		Capture = NewObject<USceneCaptureComponent2D>(this);
		Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
		Capture->bCaptureEveryFrame = false;
		Capture->bCaptureOnMovement = false;
		Capture->bRenderInMainRenderer = true;
		Capture->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
		Capture->bExcludeFromSceneTextureExtents = true;
		Capture->ShowFlags.SetLighting(false);
		Capture->ShowFlags.SetPostProcessing(false);
		Capture->ShowFlags.SetFog(false);
		Capture->ShowFlags.SetAtmosphere(false);
		Capture->TextureTarget = Target;
		Capture->SetupAttachment(RootComponent);
		Capture->RegisterComponent();
		if (UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIPortrait.M_EIPortrait")))
		{
			ViewMat = UMaterialInstanceDynamic::Create(Base, this);
			ViewMat->SetTextureParameterValue(TEXT("Tex"), Target);
		}
	}
	// TravelMap._build_scene: the island, the pieces, the villages, the markers, here.
	static const std::vector<std::string> NoFigs;
	const auto It = C.allods.find(TCHAR_TO_UTF8(*Allod));
	const std::vector<std::string>& Figs = It != C.allods.end() ? It->second : NoFigs;
	auto Fig = [&Figs](size_t I) { return I < Figs.size() ? FString(UTF8_TO_TCHAR(Figs[I].c_str())) : FString(); };
	const FString MapTex = Allod + TEXT("map"), GreyTex = Allod + TEXT("mapg"), Sys = Allod + TEXT("sys");
	AddFigure(Others, Fig(3), GreyTex, {0, 0, 0}, 1.0f, FString());
	const std::vector<std::pair<std::string, float>> Vars = Script ? Script->VarList() : std::vector<std::pair<std::string, float>>();
	for (const ei::daylight::Zone& Z : C.zones)
	{
		if (FString(UTF8_TO_TCHAR(Z.allod.c_str())).ToLower() != Allod || Z.type != "game" || Z.figure.empty())
		{
			continue;
		}
		const FString Id = UTF8_TO_TCHAR(Z.id.c_str());
		FFigure* P = AddFigure(PieceFigs, UTF8_TO_TCHAR(Z.figure.c_str()), MapTex, {0, 0, 0}, 1.0f, Id);
		if (!P)
		{
			continue;
		}
		P->State = FMath::RoundToInt(Var(TEXT("z.") + Id));
		// Its quests in progress: GS q.<zone>.<quest> = 1 (a marker at "#quest"'s place).
		const std::string Prefix = "q." + Z.id + ".";
		TArray<FString> Quests;
		TArray<ei::Vec3> Marks;
		for (const auto& [VarKey, VarValue] : Vars)
		{
			if (VarKey.rfind(Prefix, 0) != 0 || VarKey.find('.', Prefix.size()) != std::string::npos || !FMath::IsNearlyEqual(VarValue, 1.0f))
			{
				continue;
			}
			const std::string Q = VarKey.substr(Prefix.size());
			Quests.Add(Data->TextLine(FString(TEXT("quest ")) + UTF8_TO_TCHAR(Q.c_str())));
			for (const auto& QP : C.quests)
			{
				if (QP.first == Q)
				{
					Marks.Add(QP.second);
				}
			}
		}
		PieceFigs.Last().Quests = Quests;
		for (const ei::Vec3& At : Marks)
		{
			if (FFigure* Marker = AddFigure(Others, Fig(2), Sys, At, 0.3f, FString()))
			{
				Marker->Mats[0]->SetVectorParameterValue(TEXT("Tint"), QuestLocationTint);
				++Markers;
			}
		}
	}
	for (int32 Pi = 0; Pi < PieceFigs.Num(); ++Pi)
	{
		const ei::daylight::Zone* Z = C.zone(TCHAR_TO_UTF8(*PieceFigs[Pi].Id));
		for (const ei::daylight::ZoneExit& Ex : Z ? Z->exits : std::vector<ei::daylight::ZoneExit>())
		{
			const ei::daylight::Zone* Bz = C.zone(Ex.to);
			const FString To = UTF8_TO_TCHAR(Ex.to.c_str());
			if (!Bz || Bz->type != "brief" || Bz->figure.empty() || BriefFigs.ContainsByPredicate([&To](const FFigure& B) { return B.Id == To; }))
			{
				continue;
			}
			if (!FMath::IsNearlyEqual(Var(TEXT("z.") + To), 2.0f))
			{
				continue;
			}
			if (PieceFigs[Pi].State == 2 && !SeparateBrief(Pi))
			{
				PieceFigs[Pi].Link = BriefFigs.Num();
			}
			if (FFigure* B = AddFigure(BriefFigs, UTF8_TO_TCHAR(Bz->figure.c_str()), Sys, Bz->position, 0.3f, To))
			{
				B->Piece = Pi;
			}
		}
	}
	HerePos = Hz ? Hz->position : ei::Vec3{};
	AddFigure(Others, Fig(1), Sys, HerePos, 0.8f, FString());
	if (AddFigure(Others, Fig(0), Sys, {HerePos.x, HerePos.y, HerePos.z + 2.0f}, 1.0f, FString()))
	{
		ArrowIndex = Others.Num() - 1;
	}
	Pieces = PieceFigs.Num();
	Briefs = BriefFigs.Num();
	PieceStates.Reset();
	for (const FFigure& P : PieceFigs)
	{
		PieceStates += FString::Printf(TEXT("%s%s=%d"), PieceStates.IsEmpty() ? TEXT("") : TEXT(" "), *P.Id, P.State);
	}
	++Builds;
	Angle = 0.0f;
	Turn = 0;
	HoverIndex = -1;
	PlaceAll();
	ApplyHighlight();
	// The astral layers and their noise.
	if (AstralLayers.IsEmpty())
	{
		for (int32 L = 0; L < NumLayers; ++L)
		{
			UTexture2D* T = UTexture2D::CreateTransient(TravelCloudSize, TravelCloudSize, PF_B8G8R8A8);
			T->SRGB = true;
			T->Filter = TF_Bilinear;
			T->UpdateResource();
			AstralLayers.Add(T);
		}
	}
	NewCloudFrame(CloudA);
	NewCloudFrame(CloudB);
	Fade = 0.0f;
	Clock = 0.0f;
	UpdateClouds(0.0f);
	// The screen.
	UGameViewportClient* VP = GetWorld()->GetGameViewport();
	if (VP && FSlateApplication::IsInitialized())
	{
		if (!View.IsValid())
		{
			View = SNew(SEITravelMapView);
			View->Map = this;
			VP->AddViewportWidgetContent(View.ToSharedRef(), 38);
		}
		UTexture2D* Saveload = nullptr;
		const ei::Image Img = Game.loadImage("saveload");
		if (Img.valid())
		{
			Saveload = EIUnreal::MakeTexture(Img, true, true);
			Keep.Add(Saveload);
		}
		View->bSaveload = Saveload != nullptr;
		View->SaveloadBrush.SetResourceObject(Saveload);
		View->ViewBrush.SetResourceObject(ViewMat);
		for (int32 L = 0; L < NumLayers; ++L)
		{
			View->LayerBrush[L].SetResourceObject(AstralLayers[L]);
		}
		View->SetVisibility(EVisibility::Visible);
		FSlateApplication::Get().SetKeyboardFocus(View, EFocusCause::SetDirectly);
	}
	// wind.wav loops while the map is open.
	if (!Wind)
	{
		Wind = UEIAudioSubsystem::SpellLoop(this, TEXT("buttons\\globalmap\\wind.wav"), FVector::ZeroVector);
		if (Wind)
		{
			Wind->bIsUISound = true;
			Wind->bAllowSpatialization = false;
		}
	}
	bOpen = true;
	++Opens;
}

void AEITravelMap::Close()
{
	bOpen = false;
	bCovered = false;
	OpenOffer = 0;
	// CL-510: game_hud.gd _close_travel frees the map and its children, the objectives page (travel_map.gd
	// open_objectives adds it to the map) among them, on every seat; the camp (_inventory) is not the map's and stays.
	if (const auto Page = CoverPage.Pin(); Page && Page->Mode == SEIZoneObjectives::EMode::Travel)
	{
		if (Page->IsUp()) ++PagesClosedWithMap;
		Page->Close(true);
	}
	CoverPage.Reset();
	if (View.IsValid())
	{
		View->SetVisibility(EVisibility::Collapsed);
	}
	if (Wind)
	{
		Wind->Stop();
		Wind->DestroyComponent();
		Wind = nullptr;
	}
	ClearFigures();
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}

void AEITravelMap::BindSeat(TFunction<void(const FString& Zone)> Objectives, TFunction<void()> Menu)
{
	// map.camp -> _inventory.open(false): the camp without a trader (the dressing screen) over the map. The open map
	// makes Session.camp_available hold on every seat; each seat's camp answers it with its own state.
	const TWeakObjectPtr<AEITravelMap> Self(this);
	OnCamp = [Self]
	{
		AEITravelMap* Map = Self.Get();
		UEICampSubsystem* Camp = Map ? UEICampSubsystem::Get(Map) : nullptr;
		if (!Camp || Camp->IsOpen() || !Camp->CampAvailable()) return;
		Map->SetCovered(true);
		Camp->Open();
	};
	OnObjectives = MoveTemp(Objectives);
	OnMenu = MoveTemp(Menu);
}

void AEITravelMap::SetCovered(bool bInCovered)
{
	bCovered = bInCovered;
	if (View.IsValid())
	{
		View->SetVisibility(bOpen && !bCovered ? EVisibility::Visible : EVisibility::Collapsed);
		if (bOpen && !bCovered && FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().SetKeyboardFocus(View, EFocusCause::SetDirectly);
		}
	}
}

void AEITravelMap::ApplyHighlight()
{
	// Unexplored pieces use MapG. Active quest locations stay pink on hover.
	// Other explored pieces use the allod hover tint and dim when completed.
	int32 Hz = -1, Hb = -1;
	if (HoverIndex >= 0)
	{
		if (bHoverBrief)
		{
			Hb = HoverIndex;
			if (bLink && BriefFigs.IsValidIndex(HoverIndex) && !SeparateBrief(BriefFigs[HoverIndex].Piece))
			{
				Hz = BriefFigs[HoverIndex].Piece;
			}
		}
		else
		{
			Hz = HoverIndex;
			if (bLink && !SeparateBrief(HoverIndex))
			{
				Hb = PieceFigs[HoverIndex].Link;
			}
		}
	}
	UEIGameDataSubsystem* Data = TravelData(this);
	UTexture* Map = nullptr;
	UTexture* Grey = nullptr;
	if (Data)
	{
		if (UMaterialInterface* M = Data->FigureMaterial(Allod + TEXT("map")))
		{
			M->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Tex")), Map);
		}
		if (UMaterialInterface* M = Data->FigureMaterial(Allod + TEXT("mapg")))
		{
			M->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Tex")), Grey);
		}
	}
	for (int32 I = 0; I < PieceFigs.Num(); ++I)
	{
		FFigure& P = PieceFigs[I];
		if (P.Mats.IsEmpty())
		{
			continue;
		}
		if (P.State == 0)
		{
			if (Grey)
			{
				P.Mats[0]->SetTextureParameterValue(TEXT("Tex"), Grey);
			}
			P.Mats[0]->SetVectorParameterValue(TEXT("Tint"), FLinearColor::White);
			continue;
		}
		if (Map)
		{
			P.Mats[0]->SetTextureParameterValue(TEXT("Tex"), Map);
		}
		const bool bQuest = !P.Quests.IsEmpty();
		FLinearColor C = bQuest ? QuestLocationTint : (I == Hz ? Highlight : FLinearColor::White);
		if (!bQuest && P.State == 2 && !StartZones.Contains(P.Id))
		{
			C = FLinearColor(C.R * 0.5f, C.G * 0.5f, C.B * 0.5f);
		}
		P.Mats[0]->SetVectorParameterValue(TEXT("Tint"), C);
	}
	for (int32 I = 0; I < BriefFigs.Num(); ++I)
	{
		if (!BriefFigs[I].Mats.IsEmpty())
		{
			BriefFigs[I].Mats[0]->SetVectorParameterValue(TEXT("Tint"), I == Hb ? Highlight : FLinearColor::White);
		}
	}
}

int32 AEITravelMap::PieceAt(float X800, float Y800) const
{
	std::vector<std::vector<ei::Vec3>> Tris;
	for (const FFigure& P : PieceFigs)
	{
		Tris.push_back(P.Tris);
	}
	return ei::travel::pickPiece(Tris, Angle, X800, Y800);
}

int32 AEITravelMap::BriefAt(float X800, float Y800) const
{
	std::vector<std::vector<ei::Vec3>> Tris;
	for (const FFigure& B : BriefFigs)
	{
		Tris.push_back(B.Tris);
	}
	return ei::travel::pickPiece(Tris, Angle, X800, Y800);
}

bool AEITravelMap::PlaceCentre(const FString& Zone, float& X800, float& Y800) const
{
	for (const TArray<FFigure>* L : {&BriefFigs, &PieceFigs})
	{
		for (int32 Index = 0; Index < L->Num(); ++Index)
		{
			const FFigure& F = (*L)[Index];
			if (F.Id != Zone || F.Tris.empty())
			{
				continue;
			}
			// The screen centre of its first triangle that projects and picks this figure itself (CL-550: before, any
			// piece's hit was taken, so a centre over a neighbouring piece pointed at that one).
			for (size_t K = 0; K + 2 < F.Tris.size(); K += 3)
			{
				float Sx = 0, Sy = 0, Ax = 0, Ay = 0;
				bool bOk = true;
				for (int32 J = 0; J < 3 && bOk; ++J)
				{
					bOk = ei::travel::project(ei::travel::viewPoint(F.Tris[K + size_t(J)], Angle), Sx, Sy);
					Ax += Sx / 3.0f;
					Ay += Sy / 3.0f;
				}
				if (bOk && (L == &BriefFigs ? BriefAt(Ax, Ay) : PieceAt(Ax, Ay)) == Index)
				{
					X800 = Ax;
					Y800 = Ay;
					return true;
				}
			}
		}
	}
	return false;
}

void AEITravelMap::Hover(float X, float Y)
{
	int32 H = -1;
	bool bBrief = false;
	if (Turn == 0 && ei::travel::buttonAt(X, Y, Width800, bNoCamp) < 0)
	{
		H = BriefAt(X, Y);
		bBrief = H >= 0;
		if (!bBrief)
		{
			H = PieceAt(X, Y);
			if (bLink && H >= 0 && PieceFigs[H].Link >= 0)
			{
				H = PieceFigs[H].Link;
				bBrief = true;
			}
		}
	}
	if (H >= 0 && !bBrief && PieceFigs[H].State == 0)
	{
		H = -1;  // an unexplored piece shows nothing
	}
	if (H != HoverIndex || bBrief != bHoverBrief)
	{
		HoverIndex = H;
		bHoverBrief = bBrief;
		ApplyHighlight();
	}
	if (H < 0)
	{
		HoverName.Reset();
		HoverQuests.Reset();
		HoverPreview = nullptr;
		return;
	}
	const FFigure& F = bBrief ? BriefFigs[H] : PieceFigs[H];
	UEIGameDataSubsystem* Data = TravelData(this);
	const FString Title = Data ? Data->TextLine(TEXT("zone ") + F.Id) : FString();
	const FString Name = Title.IsEmpty() ? F.Id : Title;
	if (Name != HoverName)
	{
		Sound(TEXT("zone"));
	}
	HoverName = Name;
	HoverQuests = bBrief ? TArray<FString>() : F.Quests;
	HoverPreview = !bBrief && EIOptions::Get("travel_previews") > 0 ? EISaves::ZonePicture(this, F.Id) : nullptr;
}

void AEITravelMap::SmokePressFirst()
{
	for (const auto& Piece : PieceFigs)
	{
		if (Piece.State != 0 && !bReadOnly)
		{
			if (const FOption* O = Offer(Piece.Id))
			{
				++Picks;
				Picked = O->Zone;
				if (OnPicked)
				{
					const FOption Choice = *O;
					OnPicked(Choice);
				}
				return;
			}
		}
	}
	// A guest's click lands where any player's does: the press itself refuses it.
	Press(Width800 * 0.5f, 300.0f);
}

void AEITravelMap::Press(float X, float Y)
{
	switch (ei::travel::buttonAt(X, Y, Width800, bNoCamp))
	{
	case 0:
		Turn = -1;
		Sound(TEXT("move"));
		return;
	case 1:
		Turn = 1;
		Sound(TEXT("move"));
		return;
	case 2:
		Sound(TEXT("transit"));
		if (OnCamp)
		{
			OnCamp();
		}
		return;
	default:
		break;
	}
	FString Id;
	const int32 B = BriefAt(X, Y);
	if (B >= 0)
	{
		Id = BriefFigs[B].Id;
	}
	else
	{
		const int32 I = PieceAt(X, Y);
		if (I < 0 || PieceFigs[I].State == 0)
		{
			return;
		}
		// A piece: its zone's objectives screen, or on Gipat its village.
		if ((SeparateBrief(I) || !(bLink && PieceFigs[I].Link >= 0)) && OnObjectives)
		{
			Sound(TEXT("ok"));
			Hover(-1.0f, -1.0f);
			Picked = TEXT("objectives ") + PieceFigs[I].Id;
			const FString Zone = PieceFigs[I].Id;
			OnObjectives(Zone);
			return;
		}
		Id = bLink && PieceFigs[I].Link >= 0 && !SeparateBrief(I) ? BriefFigs[PieceFigs[I].Link].Id : PieceFigs[I].Id;
	}
	Sound(TEXT("ok"));
	// travel_map.gd _on_press: anyone may open an explored region's objectives; only the leader travels.
	if (bReadOnly)
	{
		return;
	}
	const FOption* O = Offer(Id);
	if (!O)
	{
		Picked = TEXT("no route ") + Id;
		return;
	}
	++Picks;
	Picked = FString::Printf(TEXT("%s %d %.1f"), *O->Zone, O->Entrance, O->Hours);
	if (OnPicked)
	{
		const FOption Choice = *O;
		OnPicked(Choice);
	}
}

void AEITravelMap::Release()
{
	Turn = 0;
}

void AEITravelMap::DragTurn(float Pixels)
{
	// A right drag turns the island 1/300 rad a pixel.
	Angle = FMath::Fmod(Angle + Pixels / 300.0f + UE_TWO_PI, UE_TWO_PI);
	PlaceAll();
}

void AEITravelMap::NewCloudFrame(TArray<float>& Out)
{
	// _noise_frame: four 32 x 32 octaves of smoothed noise.
	float Octaves[4 * 1024];
	for (int32 O = 0; O < 4; ++O)
	{
		float Raw[1024];
		for (float& V : Raw)
		{
			V = Rng.FRand();
		}
		for (int32 I = 0; I < 1024; ++I)
		{
			const float Side = Raw[(I - 32) & 1023] + Raw[(I - 1) & 1023] + Raw[(I + 1) & 1023] + Raw[(I + 32) & 1023];
			const float Corner = Raw[(I - 33) & 1023] + Raw[(I - 31) & 1023] + Raw[(I + 31) & 1023] + Raw[(I + 33) & 1023];
			Octaves[O * 1024 + I] = Raw[I] / 4.0f + Side / 8.0f + Corner / 16.0f;
		}
	}
	// The octave samples are constant for this noise frame.
	Out.SetNumUninitialized(TravelCloudSize * TravelCloudSize);
	for (int32 Y = 0; Y < TravelCloudSize; ++Y)
	{
		for (int32 X = 0; X < TravelCloudSize; ++X)
		{
			const float V = TravelSample(Octaves, (X / 8.0f + 0.5f) / 32.0f, (Y / 8.0f + 0.5f) / 32.0f)
				+ TravelSample(Octaves + 1024, (X / 4.0f + 0.5f) / 32.0f, (Y / 4.0f + 0.5f) / 32.0f) * 0.5f
				+ TravelSample(Octaves + 2048, (X / 2.0f + 0.5f) / 32.0f, (Y / 2.0f + 0.5f) / 32.0f) * 0.25f
				+ TravelSample(Octaves + 3072, (X + 0.5f) / 32.0f, (Y + 0.5f) / 32.0f) * 0.125f;
			Out[Y * TravelCloudSize + X] = FMath::Clamp(V * 255.0f - 112.0f, 0.0f, 255.0f);
		}
	}
}

void AEITravelMap::UpdateClouds(float Dt)
{
	// A new frame every 8 s, cross-faded. Slate scrolls and wraps the UVs continuously.
	Fade += Dt / 8.0f;
	if (Fade >= 1.0f)
	{
		Fade -= 1.0f;
		CloudA = MoveTemp(CloudB);
		NewCloudFrame(CloudB);
	}
	constexpr int32 Texels = TravelCloudSize * TravelCloudSize;
	if (CloudA.Num() != Texels || CloudB.Num() != Texels)
	{
		return;
	}
	TArray<float> Opacity;
	Opacity.SetNumUninitialized(Texels);
	for (int32 I = 0; I < Texels; ++I)
	{
		const float V = FMath::Lerp(CloudA[I], CloudB[I], Fade);
		// (119, 248, 2): alpha = 255 - 255 (248 / 255)^max(0, v - 119), from a table (AUD-cc46079: a pow per texel per tick).
		Opacity[I] = EITravelClouds::Opacity(V);
	}
	for (int32 L = 0; L < NumLayers && L < AstralLayers.Num(); ++L)
	{
		const FTravelLayer& T = TravelLayers[L];
		const FColor Tint(uint8(T.Argb >> 16), uint8(T.Argb >> 8), uint8(T.Argb), uint8(T.Argb >> 24));
		FColor* Px = new FColor[Texels];
		for (int32 I = 0; I < Texels; ++I)
		{
			Px[I] = FColor(Tint.R, Tint.G, Tint.B, uint8(Opacity[I] * Tint.A));
		}
		FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, TravelCloudSize, TravelCloudSize);
		AstralLayers[L]->UpdateTextureRegions(0, 1, Region, TravelCloudSize * sizeof(FColor), sizeof(FColor), reinterpret_cast<uint8*>(Px),
			[](uint8* Data, const FUpdateTextureRegion2D* R)
			{
				delete[] reinterpret_cast<FColor*>(Data);
				delete R;
			});
	}
}

void AEITravelMap::Aim()
{
	if (!Capture || !Target)
	{
		return;
	}
	int32 W = 0, H = 0;
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->GetViewportSize(W, H);
	}
	W = FMath::Max(W, 8);
	H = FMath::Max(H, 8);
	// The whole window: 600 points high, its width from the centre (KEEP_HEIGHT).
	const float W800 = 600.0f * float(W) / float(H);
	const ei::hud::Frustum F = ei::hud::frustum({400.0f - W800 * 0.5f, 0.0f, W800, 600.0f});
	const FMatrix M(FPlane(F.sx, 0.0f, 0.0f, 0.0f), FPlane(0.0f, F.sy, 0.0f, 0.0f), FPlane(-F.ox, F.oy, 0.0f, 1.0f), FPlane(0.0f, 0.0f, 10.0f, 0.0f));
	Capture->SetWorldLocationAndRotation(GetActorLocation(), FRotator::ZeroRotator);
	Capture->bUseCustomProjectionMatrix = true;
	Capture->CustomProjectionMatrix = M;
	if (Target->SizeX != W || Target->SizeY != H)
	{
		Target->InitAutoFormat(W, H);
		Target->UpdateResourceImmediate(true);
	}
}

void AEITravelMap::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bOpen || EIServer::Requested())
	{
		return;
	}
	const float Dt = FApp::GetDeltaTime();  // real time: the game is paused
	if (bCovered)
	{
		// Every seat's cover ends once nothing is over the map (CL-367): the camp opened from it closed and its
		// objectives page is down (the page's back uncovers it as well; a page gone without one leaves no cover).
		const UEICampSubsystem* Camp = UEICampSubsystem::Get(this);
		const TSharedPtr<SEIZoneObjectives> Page = CoverPage.Pin();
		if ((!Camp || !Camp->IsOpen()) && !(Page && Page->IsUp()))
		{
			SetCovered(false);  // back to the map
		}
		return;
	}
	if (Turn != 0)
	{
		Angle = FMath::Fmod(Angle + Dt * float(Turn) * UE_PI * 0.25f + UE_TWO_PI, UE_TWO_PI);
		PlaceAll();
	}
	Clock += Dt;
	if (Others.IsValidIndex(ArrowIndex))
	{
		Others[ArrowIndex].At = {HerePos.x, HerePos.y, HerePos.z + ei::travel::arrowLift(Clock)};
		Place(Others[ArrowIndex]);
	}
	UpdateClouds(Dt);
	if (View.IsValid())
	{
		View->Invalidate(EInvalidateWidgetReason::Paint);
	}
	Aim();
	if (Capture)
	{
		Capture->CaptureSceneDeferred();
	}
}

void AEITravelMap::PadPoints(TArray<FVector2f>& Out800) const
{
	for (const FFigure& B : BriefFigs)
	{
		float X = 0, Y = 0;
		if (PlaceCentre(B.Id, X, Y) && BriefAt(X, Y) >= 0) Out800.Add(FVector2f(X, Y));
	}
	for (int32 I = 0; I < PieceFigs.Num(); ++I)
	{
		float X = 0, Y = 0;
		if (PieceFigs[I].State == 0 || !PlaceCentre(PieceFigs[I].Id, X, Y)) continue;
		if (PieceAt(X, Y) == I && ei::travel::buttonAt(X, Y, Width800, bNoCamp) < 0) Out800.Add(FVector2f(X, Y));
	}
}

void AEITravelMap::PadTurn(float Radians)
{
	Angle = FMath::Fmod(Angle + Radians + UE_TWO_PI, UE_TWO_PI);
	PlaceAll();
}

FString AEITravelMap::KeyAction(const FKey& InKey)
{
	for (const TCHAR* Name : {TEXT("tutorial_script"), TEXT("quicksave"), TEXT("quickload")})
	{
		TArray<FKey> Keys = AEIPlayerController::OptionKeysNow(Name);
		if (Keys.IsEmpty()) Keys = AEICampaignViewController::FieldFixedKeys(Name);
		if (Keys.Contains(InKey)) return Name;
	}
	return FString();
}

bool AEITravelMap::Key(const FKey& InKey)
{
	const FString Action = KeyAction(InKey);
	UWorld* W = GetWorld();
	// The seat is this process's own controller, host or guest (both show their map as this actor).
	auto* Seat = W ? Cast<AEICampaignViewController>(W->GetFirstPlayerController()) : nullptr;
	return !Action.IsEmpty() && Seat && Seat->FieldTravelKey(Action, bNoCamp);
}
