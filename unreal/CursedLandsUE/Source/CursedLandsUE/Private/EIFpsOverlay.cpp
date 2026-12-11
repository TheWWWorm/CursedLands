// GameData._show_fps: "<n> FPS" in the top right corner over everything, menus and the camp
// included, on its own canvas layer; option show_fps. Real time, also paused.
#include "Containers/Ticker.h"
#include "EIDlssFG.h"
#include "EIFsr.h"
#include "EIGameEngine.h"
#include "EIText.h"
#include "EIOptions.h"
#include "EIUIFont.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameModeBase.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/SLeafWidget.h"

// The counter's lines for a rendered rate and, while a generator runs (Generator 1 DLSS, 2 FSR), its presented rate
// (negative: no sample yet) over PresentedFrames frames a rendered one. UPS-e35ef7d: Streamline's DLSS-G rate is the
// average rendered rate times the frames presented per rendered frame (StreamlineDLSSG.cpp GetDLSSGFrameTiming), not
// a count of presents, so it is shown as an estimate ("≈"); FSR's comes from the presented frame times it measures.
TArray<FString> EIFpsOverlayLines(float RenderedFps, int32 Generator, float Presented, int32 PresentedFrames)
{
	if (Generator == 0) return {FString::Printf(TEXT("%d FPS"), FMath::RoundToInt(RenderedFps))};
	const bool bDlss = Generator == 1;
	if (bDlss && Presented > 0.0f && PresentedFrames > 1)
	{
		// Use the same sampling window as Streamline's reported presentation rate.
		RenderedFps = Presented / PresentedFrames;
	}
	const TCHAR* PresentedKey = bDlss ? TEXT("≈%d FPS presented") : TEXT("%d FPS presented");
	return {EIText::T(TEXT("%d FPS rendered")).Replace(TEXT("%d"), *FString::FromInt(FMath::RoundToInt(RenderedFps))),
		Presented >= 0 ? EIText::T(PresentedKey).Replace(TEXT("%d"), *FString::FromInt(FMath::RoundToInt(Presented))) : EIText::T(TEXT("Presented FPS: …"))};
}

namespace
{
TArray<FString> FpsLines(float RenderedFps)
{
	const bool bDlss = EIDlssFG::Generating();
	if (!bDlss && !EIFsr::Generating()) return EIFpsOverlayLines(RenderedFps, 0, -1.0f, 0);
	int32 PresentedFrames = 0;
	const float Presented = bDlss ? EIDlssFG::PresentedFps(&PresentedFrames) : EIFsr::PresentedFps();
	return EIFpsOverlayLines(RenderedFps, bDlss ? 1 : 2, Presented, PresentedFrames);
}

class SEIFpsOverlay : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIFpsOverlay) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&) { SetVisibility(EVisibility::HitTestInvisible); }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle&, bool) const override
	{
		// CL-557: the whole frame, not the last world step's slice of a split frame.
		const float Dt = FMath::Max(UEIGameEngine::ShownFrameSeconds(), 1e-4f);
		Shown = Shown <= 0.0f ? 1.0f / Dt : FMath::Lerp(Shown, 1.0f / Dt, FMath::Min(1.0f, Dt * 4.0f));
		if (EIOptions::Get("show_fps") == 0 || !FSlateApplication::IsInitialized())
		{
			return Layer;
		}
		// Label at 16 px; it follows the window on high resolutions so it stays readable there.
		const float Scale = G.Scale;
		const FVector2f View = FVector2f(G.GetLocalSize()) * Scale;
		const float HudScale = FMath::Max(1.0f, View.Y / 1080.0f);
		FSlateFontInfo Font = EIUIFont::Sans(FMath::Max(16, FMath::RoundToInt(13.0f * HudScale)));
		Font.OutlineSettings.OutlineSize = 2;
		Font.OutlineSettings.OutlineColor = FLinearColor::Black;
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		float Top = 4.0f * HudScale;
		for (const FString& Line : FpsLines(Shown))
		{
			const FVector2D Size = Measure->Measure(Line, Font);
			const FPaintGeometry At = G.ToPaintGeometry(FVector2f(Size), FSlateLayoutTransform(1.0f / Scale, FVector2f(View.X - 8.0f * HudScale - float(Size.X), Top) / Scale));
			FSlateDrawElement::MakeText(Out, Layer, At, Line, Font, ESlateDrawEffect::None, FLinearColor(FColor(0xe4, 0xd7, 0xa7)));
			Top += float(Size.Y);
		}
		return Layer + 1;
	}
	mutable float Shown = 0.0f;
};

TSharedPtr<SEIFpsOverlay> GFpsOverlay;

// The viewport drops its widgets when a level changes: put it back.
bool KeepFpsOverlay(float)
{
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport.Get() : nullptr;
	if (!Viewport || !FSlateApplication::IsInitialized())
	{
		return true;
	}
	if (!GFpsOverlay.IsValid())
	{
		GFpsOverlay = SNew(SEIFpsOverlay);
	}
	if (!GFpsOverlay->GetParentWidget().IsValid())
	{
		Viewport->AddViewportWidgetContent(GFpsOverlay.ToSharedRef(), 100000);
	}
	return true;
}

struct FFpsAutoStart
{
	FFpsAutoStart()
	{
		FCoreDelegates::OnPostEngineInit.AddLambda([]
		{
			if (!IsRunningCommandlet() && FApp::CanEverRender())
			{
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&KeepFpsOverlay), 0.25f);
			}
		});
		FCoreDelegates::OnPreExit.AddLambda([] { GFpsOverlay.Reset(); });
	}
} GFpsAutoStart;
}  // namespace
