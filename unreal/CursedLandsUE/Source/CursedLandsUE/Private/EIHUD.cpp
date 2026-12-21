#include "EIHUD.h"
#include "EIGameEngine.h"
#include "EIMods.h"
#include "EIFieldLogWrap.h"
#include "EIUnitView.h"
#include "EICoopMenuDriver.h"
#include "EICoopGuest.h"
#include "EITipPaint.h"
#include "EIMessageBox.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopCommandFacade.h"
#include "EIFormats_shops.h"
#include "EIControlGuide.h"

#include "EIAudioSubsystem.h"
#include "EIFigureComponent.h"
#include "EIFormats_controls.h"
#include "EILever.h"
#include "EIWiki.h"
#include "EIMovieSubsystem.h"
#include "EIFsr.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EITravelMap.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "EIUiState.h"
#include "EIPlayGameState.h"
#include "EIFormats.h"
#include "EIUnitAI.h"
#include "EIScriptSubsystem.h"
#include "EIGameData.h"
#include "EIPortraits.h"
#include "EICameraPawn.h"
#include "EIDaylightSubsystem.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIQuestLights.h"
#include "EIUnitFog.h"
#include "EIFormats_camp.h"
#include "EIFormats_talk.h"
#include "EIFormats_spells.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "EIUnrealConvert.h"
#include "Engine/Texture2D.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "CanvasItem.h"
#include "RenderUtils.h"
#include "Engine/Font.h"
#include "EngineUtils.h"
#include "Components/CapsuleComponent.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Fonts/CompositeFont.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"
#include "Engine/GameViewportClient.h"

// The message log's text (MessageLog's RichTextLabels in their clip): the
// lines of the shown mode in pixels, clipped to the text rect as they scroll
// and slide. A viewport widget, so Slate clips glyphs the canvas cannot.
class SEILogText : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEILogText) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&) { SetVisibility(EVisibility::HitTestInvisible); }
	struct FLine
	{
		FString Text;
		FLinearColor Color;
	};
	TArray<FLine> Lines;
	FSlateFontInfo Font;
	FSlateRect Clip;          // viewport pixels
	FVector2D Origin;         // the first line's top left (viewport pixels)
	float LineHeight = 0.0f;
	bool bShown = false;
	// Which page and revision Lines copies (AUD-d318e9e: it was copied anew on every draw).
	int32 ShownMode = -1, ShownRevision = -1;
	// Lines under this (viewport pixels; negative: none) lie behind the journal's translucent panel.
	float CoverY = -1.0f;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle&, bool) const override
	{
		if (!bShown || Lines.IsEmpty() || LineHeight <= 0.0f || Clip.Right <= Clip.Left || Clip.Bottom <= Clip.Top)
		{
			return Layer;
		}
		// Viewport pixels to the widget's local space (its scale is the DPI's).
		const float Scale = G.Scale;
		const FVector2f Abs = G.GetAbsolutePosition();
		Out.PushClip(FSlateClippingZone(FSlateRect(Abs.X + Clip.Left, Abs.Y + Clip.Top, Abs.X + Clip.Right, Abs.Y + Clip.Bottom)));
		const FLinearColor Shadow(FColor(8, 8, 8));  // DialogPanel.SHADOW_COLOR, 1 px
		const float First = FMath::Max(0.0f, FMath::FloorToFloat((Clip.Top - float(Origin.Y)) / LineHeight));
		for (int32 I = int32(First); I < Lines.Num(); ++I)
		{
			const float Y = float(Origin.Y) + LineHeight * float(I);
			if (Y > Clip.Bottom)
			{
				break;
			}
			const FVector2f Size(Clip.GetSize().X, LineHeight);
			const float Through = CoverY >= 0.0f && Y + LineHeight * 0.5f > CoverY ? 1.0f - float(0xa0) / 255.0f : 1.0f;
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				const float D = Pass == 0 ? 1.0f : 0.0f;
				const FPaintGeometry At = G.ToPaintGeometry(Size, FSlateLayoutTransform(1.0f / Scale, FVector2f((float(Origin.X) + D) / Scale, (Y + D) / Scale)));
				FSlateDrawElement::MakeText(Out, Layer + Pass, At, Lines[I].Text, Font, ESlateDrawEffect::None, (Pass == 0 ? Shadow : Lines[I].Color) * FLinearColor(1.0f, 1.0f, 1.0f, Through));
			}
		}
		Out.PopClip();
		return Layer + 1;
	}
};

ei::hud::MessageLog AEIHUD::SavedLog;
ei::hud::Minimap AEIHUD::SavedMap;

namespace
{
// DialogPanel.font: Times New Roman, else Liberation Serif or DejaVu Serif
// (the remake's SystemFont names), from the system's fonts; else Roboto.
const TSharedPtr<FStandaloneCompositeFont>& LogComposite(FString* OutFile = nullptr)
{
	static FString File;
	static TSharedPtr<FStandaloneCompositeFont> Font = []
	{
		const FString Windows = FPlatformMisc::GetEnvironmentVariable(TEXT("WINDIR")) / TEXT("Fonts");
		for (const FString& Path : {Windows / TEXT("times.ttf"), FString(TEXT("/usr/share/fonts/truetype/msttcorefonts/Times_New_Roman.ttf")),
				 FString(TEXT("/System/Library/Fonts/Supplemental/Times New Roman.ttf")), FString(TEXT("/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf")),
				 FString(TEXT("/usr/share/fonts/liberation-serif/LiberationSerif-Regular.ttf")), FString(TEXT("/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf"))})
		{
			if (FPaths::FileExists(Path))
			{
				File = Path;
				return TSharedPtr<FStandaloneCompositeFont>(MakeShared<FStandaloneCompositeFont>(TEXT("EILog"), Path, EFontHinting::Default, EFontLoadingPolicy::LazyLoad));
			}
		}
		return TSharedPtr<FStandaloneCompositeFont>();
	}();
	if (OutFile)
	{
		*OutFile = File;
	}
	return Font;
}

// The engine's Roboto (a runtime-cached UFont) at 10 pt (13 px) per unit of
// scale: Slate rasterizes the glyphs at that size.
FSlateFontInfo HudFont(float Scale);

// The font file's hhea ascender and descender per em (0 when unread): the
// remake's line pitch is round(ascent) + round(descent) at the size, the
// original's GDI tmHeight; Slate's own height adds the line gap.
FVector2f LogFontMetrics()
{
	static const FVector2f Metrics = []
	{
		FString File;
		LogComposite(&File);
		TArray<uint8> B;
		if (File.IsEmpty() || !FFileHelper::LoadFileToArray(B, *File) || B.Num() < 12)
		{
			return FVector2f::ZeroVector;
		}
		auto U16 = [&B](int32 At) { return At + 1 < B.Num() ? int32(B[At]) << 8 | B[At + 1] : 0; };
		auto U32 = [&B, &U16](int32 At) { return uint32(U16(At)) << 16 | uint32(U16(At + 2)); };
		int32 Head = -1, Hhea = -1;
		for (int32 I = 0, N = U16(4); I < N; ++I)
		{
			const int32 Rec = 12 + 16 * I;
			const uint32 Tag = U32(Rec);
			Head = Tag == 0x68656164 ? int32(U32(Rec + 8)) : Head;  // 'head'
			Hhea = Tag == 0x68686561 ? int32(U32(Rec + 8)) : Hhea;  // 'hhea'
		}
		const int32 Em = Head >= 0 ? U16(Head + 18) : 0;
		if (Em <= 0 || Hhea < 0)
		{
			return FVector2f::ZeroVector;
		}
		return FVector2f(float(int16(U16(Hhea + 4))) / float(Em), -float(int16(U16(Hhea + 6))) / float(Em));
	}();
	return Metrics;
}

// The log's font at Px pixels to the em (Slate sizes are points at 96 dpi).
FSlateFontInfo LogFontInfo(int32 Px)
{
	const TSharedPtr<FStandaloneCompositeFont>& Composite = LogComposite();
	if (Composite.IsValid())
	{
		return FSlateFontInfo(Composite, float(Px) * 0.75f);
	}
	FSlateFontInfo F = HudFont(1.0f);
	F.Size = float(Px) * 0.75f;
	return F;
}

FSlateFontInfo HudFont(float Scale)
{
	static UFont* Roboto = []
	{
		UFont* F = LoadObject<UFont>(nullptr, TEXT("/Engine/EngineFonts/Roboto.Roboto"));
		if (F)
		{
			F->AddToRoot();  // kept for the session
		}
		return F;
	}();
	return FSlateFontInfo(Roboto, FMath::Max(6, FMath::RoundToInt(10.0f * Scale)));
}

FString HudBindingLabel(const FString& Action)
{
	const TArray<FKey> Keys = AEIPlayerController::OptionKeysNow(Action);
	return Keys.IsEmpty() ? FString() : Keys[0].GetDisplayName(false).ToString();
}
}  // namespace

// Text with a 1 px (scaled) shadow, readable over bright terrain.
void AEIHUD::DrawShadowText(const FString& Text, const FLinearColor& Color, float X, float Y, UFont* Font, float Scale)
{
	FCanvasTextItem Item(FVector2D(X, Y), FText::FromString(Text), HudFont(Scale), Color);
	Item.EnableShadow(FLinearColor(0, 0, 0, 0.85f), FVector2D(Scale, Scale));
	Canvas->DrawItem(Item);
	if (EIUiState::Recording())
	{
		EIUiState::CanvasText(Text, Color, X, Y, HudFont(Scale));
	}
}

void AEIHUD::DrawRect(FLinearColor Color, float X, float Y, float W, float H)
{
	Super::DrawRect(Color, X, Y, W, H);
	if (EIUiState::Recording())
	{
		EIUiState::CanvasRect(Color, X, Y, W, H);
	}
}

void AEIHUD::DrawLine(float X0, float Y0, float X1, float Y1, FLinearColor Color, float Thickness)
{
	Super::DrawLine(X0, Y0, X1, Y1, Color, Thickness);
	if (EIUiState::Recording())
	{
		EIUiState::CanvasLine(Color, X0, Y0, X1, Y1);
	}
}

void AEIHUD::DrawUiItem(FCanvasTileItem& Item)
{
	Canvas->DrawItem(Item);
	if (EIUiState::Recording())
	{
		EIUiState::CanvasTile(Item);
	}
}

void AEIHUD::DrawUiItem(FCanvasTriangleItem& Item)
{
	Canvas->DrawItem(Item);
	if (EIUiState::Recording())
	{
		EIUiState::CanvasTriangles(Item);
	}
}

FVector2D AEIHUD::Measure(const FString& Text, float Scale) const
{
	if (!FSlateApplication::IsInitialized())
	{
		return FVector2D(Text.Len() * 7.0f * Scale, 16.0f * Scale);
	}
	return FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, HudFont(Scale));
}

// FlyingHP: numbers drift (120 t, -100 t) px from over the unit's head and
// fade over 3 s; experience is cyan and starts 0.5 s late, hits are red over
// the party and green over others. Labels: "CRITICAL" for head hits, "EXP".
void AEIHUD::DrawFlyingNumbers(APlayerController* PC)
{
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		AEIUnit* U = *It;
		EIUnitView::Presentation Shown;
		if (EIUnitView::ReadPresentation(U, Shown))
			DrawFlyingNumbersAt(PC, U, U->Figure, Shown.OverHead(), U->bPlayerUnit, U->FlyingNumbers);
	}
}

void AEIHUD::DrawFlyingNumbersAt(APlayerController* PC, const AActor* Subject,
	UEIFigureComponent* Figure, FVector Head, bool bParty, TArray<FEIFlyingNumber>& Numbers)
{
	const bool bRecordGlyphs = EICoopMenuDriver::BeginCombatGlyphs(Subject);
	const double Now = GetWorld()->GetRealTimeSeconds();
	Numbers.RemoveAll([Now](const FEIFlyingNumber& F) { return Now - F.Start > 3.5; });
	if (Numbers.IsEmpty() || Subject->IsHidden() || EIOptions::Get("show_flying_hp") == 0)
	{
		return;
	}
	if (!NumbersTried)
	{
		NumbersTried = true;
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const ei::Image Picture = Data && Data->IsOpen() ? Data->Game().loadImage("numbers") : ei::Image();
		NumbersPicture = Picture.valid() ? EIUnreal::MakeTexture(Picture, true, true) : nullptr;
	}
	// AUD-e76d8fc: flying_hp.gd _anchor, for a unit and a replica alike: the centre of the drawn screen rectangle of
	// the first of the parts hd / bd / hp, else of the drawn parts' union, clipped to the screen; none, no number.
	// Before, the centre of the head's world box was projected, or a fixed point above the capsule for a headless
	// model, so a number drifted from the figure or stood over a body off the screen. Only a figure without its
	// model yet keeps the point above the capsule.
	FVector2D S;
	FBox PartBox(ForceInit);
	bool bModel = false;
	const bool bHasPart = Figure && Figure->FlyingAnchorPart(PartBox, bModel);
	if (bModel)
	{
		ei::controls::ScreenRect PartRect;
		const bool bPartRect = PartBox.IsValid && EIProjectBox(*PC, PartBox, PartRect);
		std::vector<ei::controls::ScreenRect> Drawn;
		if (bHasPart && !bPartRect)
		{
			for (const UStaticMeshComponent* Part : Figure->Parts())
			{
				ei::controls::ScreenRect R;
				if (Part && Part->IsVisible() && !Part->bHiddenInGame && EIProjectBox(*PC, Part->Bounds.GetBox(), R)) Drawn.push_back(R);
			}
		}
		float AX = 0.0f, AY = 0.0f;
		if (!ei::controls::flyingAnchor(bHasPart, bPartRect ? &PartRect : nullptr, Drawn, Canvas->ClipX, Canvas->ClipY, AX, AY))
		{
			++FlyingUnanchored;
			return;
		}
		S = FVector2D(AX, AY);
	}
	else if (!PC->ProjectWorldLocationToScreen(Head, S))
	{
		return;
	}
	if (!NumbersPicture)
	{
		return;
	}
	const FIntPoint PicSize = EIUnreal::AuthoredTextureSize(NumbersPicture);
	const float PicW = float(PicSize.X), PicH = float(PicSize.Y);
	size_t SameTickIndex = 0;
	double PreviousStart = -1.0;
	for (const FEIFlyingNumber& F : Numbers)
	{
		SameTickIndex = F.Start == PreviousStart ? SameTickIndex + 1 : 0;
		PreviousStart = F.Start;
		const bool bExp = (F.Flags & 8) != 0;
		const float AgeMs = float(Now - F.Start) * 1000.0f - (bExp ? 500.0f : 0.0f);
		const std::vector<ei::hud::FlyingGlyph> Glyphs = ei::hud::flyingGlyphs(float(S.X), float(S.Y), F.Number, F.Flags, AgeMs, Canvas->ClipX, Canvas->ClipY, SameTickIndex);
		FLinearColor Colour = bExp ? FLinearColor(FColor(0x40, 0xff, 0xff)) : bParty ? FLinearColor(FColor(0xff, 0x40, 0x40)) : FLinearColor(FColor(0x40, 0xff, 0x40));
		Colour.A = FMath::Clamp(1.0f - AgeMs / 3000.0f, 0.0f, 1.0f);
		if (bRecordGlyphs && !Glyphs.empty())
		{
			float Left = Glyphs.front().rect.x, Top = Glyphs.front().rect.y;
			float Right = Left, Bottom = Top;
			for (const auto& Glyph : Glyphs)
			{
				Left = FMath::Min(Left, Glyph.rect.x);
				Top = FMath::Min(Top, Glyph.rect.y);
				Right = FMath::Max(Right, Glyph.rect.x + Glyph.rect.w);
				Bottom = FMath::Max(Bottom, Glyph.rect.y + Glyph.rect.h);
			}
			EICoopMenuDriver::CombatGlyph(F.Number, F.Flags, {Left, Top, Right - Left, Bottom - Top});
		}
		for (const ei::hud::FlyingGlyph& G : Glyphs)
		{
			// Sources are in the flipped picture; this texture is as stored.
			FCanvasTileItem Tile(FVector2D(G.rect.x, G.rect.y), NumbersPicture->GetResource(), FVector2D(G.rect.w, G.rect.h),
				FVector2D(G.source.x / PicW, 1.0f - G.source.y / PicH), FVector2D((G.source.x + G.source.w) / PicW, 1.0f - (G.source.y + G.source.h) / PicH), Colour);
			Tile.BlendMode = SE_BLEND_Translucent;
			DrawUiItem(Tile);
		}
	}
	if (bRecordGlyphs) EICoopMenuDriver::EndCombatGlyphs(Subject);
}

TArray<FString> AEIHUD::Wrap(const FString& Text, UFont* Font, float Scale, float Width) const
{
	TArray<FString> Words, Out;
	Text.ParseIntoArray(Words, TEXT(" "), true);
	FString Line;
	for (const FString& Word : Words)
	{
		const FString Try = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
		float W = 0.0f, H = 0.0f;
		{ const FVector2D M = Measure(Try, Scale); W = float(M.X); H = float(M.Y); }
		if (W > Width && !Line.IsEmpty())
		{
			Out.Add(Line);
			Line = Word;
		}
		else
		{
			Line = Try;
		}
	}
	if (!Line.IsEmpty())
	{
		Out.Add(Line);
	}
	return Out;
}

// The journal's laid-out lines, kept between draws (AUD-c8d451f).
struct FEIJournalLayout
{
	struct FLine
	{
		FString Text;
		FLinearColor Color;
		float X;
		FString Mark;
		FLinearColor MarkColor;
		float MarkX;
		bool bUnderline;
	};
	struct FQuestSpan {int32 First, End;FString Key;};
	TArray<FLine> Lines;
	TArray<FQuestSpan> Spans;
	ei::play::JournalEntries Entries;
	FString Language;
	float BodySize = -1.0f;  // FSlateFontInfo::Size, fractional at a scaled size
	float Width = -1.0f;
	const void* Script = nullptr;
	bool bValid = false;
};

// The journal as last laid out: one "mark<TAB>text" per drawn line (empty mark: none), for a test's report.
TArray<FString> EIJournalShownLines(const AEIHUD& Hud)
{
	TArray<FString> Out;
	if (Hud.JournalLayout.IsValid() && Hud.JournalLayout->bValid)
	{
		for (const FEIJournalLayout::FLine& L : Hud.JournalLayout->Lines) Out.Add(L.Mark + TEXT("\t") + L.Text);
	}
	return Out;
}

void AEIHUD::DrawJournal(UFont* Font, float Scale)
{
	++JournalDraws;
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	const float X0 = Canvas->ClipX * 0.2f, X1 = Canvas->ClipX * 0.8f, Y0 = Canvas->ClipY * 0.08f, Y1 = Canvas->ClipY * 0.8f;
	JournalPanel = FBox2D(FVector2D(X0, Y0), FVector2D(X1, Y1));
	// JournalPanel's StyleBoxFlat: Interface800.PANEL, a 3 px border, 12 px margins.
	const float Border = 3.0f, Pad = 12.0f;
	const FLinearColor Edge(FColor(0x6b, 0x5a, 0x3c));
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, float(0xa0) / 255.0f), X0 + Border, Y0 + Border, X1 - X0 - 2 * Border, Y1 - Y0 - 2 * Border);
	DrawRect(Edge, X0, Y0, X1 - X0, Border);
	DrawRect(Edge, X0, Y1 - Border, X1 - X0, Border);
	DrawRect(Edge, X0, Y0 + Border, Border, Y1 - Y0 - 2 * Border);
	DrawRect(Edge, X1 - Border, Y0 + Border, Border, Y1 - Y0 - 2 * Border);
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FSlateFontInfo TitleFont = EIUIFont::Info(22);
	const FSlateFontInfo BodyFont = EIUIFont::Info(FMath::Max(10, ei::camp::fontPx(1, Canvas->ClipX / 800.0f)));
	// Failed: the original's obj_failed colour (ShowQuest 0x64dc20 bytes ff 60 48, read as RGB).
	const FLinearColor Grey(FColor(0x88, 0x88, 0x88)), Done(FColor(0x88, 0xcc, 0x88)), Failed(FColor(0xff, 0x60, 0x48));
	const FLinearColor Text = EIUIFont::TextColor;
	float Y = Y0 + Pad;
	AddPanelText(EIText::T(TEXT("Journal")), Text, FVector2f(X0 + Pad, Y), TitleFont, 1.0f);
	// The Close button at the head's right, the theme's plain button.
	const FSlateFontInfo ButtonFont = EIUIFont::Sans(16);
	const FString CloseText = EIText::T(TEXT("Close"));
	const FVector2D CloseSize = FontMeasure->Measure(CloseText, ButtonFont);
	const float CloseW = float(CloseSize.X) + 8.0f, CloseH = float(CloseSize.Y) + 8.0f;
	const float CloseX = X1 - Pad - CloseW;
	JournalClose = FBox2D(FVector2D(CloseX, Y), FVector2D(CloseX + CloseW, Y + CloseH));
	DrawRect(FLinearColor(FColor(0x1a, 0x1a, 0x1a, 0x99)), CloseX, Y, CloseW, CloseH);
	AddPanelText(CloseText, FLinearColor(FColor(0xe0, 0xe0, 0xe0)), FVector2f(CloseX + 4.0f, Y + 4.0f), ButtonFont, 0.0f);
	Y += FMath::Max(CloseH, float(FontMeasure->Measure(TEXT("Jy"), TitleFont).Y)) + 4.0f;
	using FLine = FEIJournalLayout::FLine;
	using FQuestSpan = FEIJournalLayout::FQuestSpan;
	if (!JournalLayout.IsValid()) JournalLayout = MakeShared<FEIJournalLayout>();
	FEIJournalLayout& Layout = *JournalLayout;
	TArray<FLine>& Lines = Layout.Lines;
	// The text keeps room for the scroll bar at the right.
	const float BarW = 6.0f * Scale, BarGap = 6.0f * Scale;
	const float Width = X1 - X0 - 2 * Pad - BarW - BarGap;
	// RichTextLabel's fallback font has the tick; the interface font has not: two strokes.
	const FString Tick = FString::Chr(0x2713), Cross = FString::Chr(0x2717);
	// A RichTextLabel paragraph: the first line starts at Indent after its mark, the rest at the margin.
	auto Add = [&](const std::string& S, const FLinearColor& Color, float Indent, const FString& Mark = FString(), const FLinearColor& MarkColor = FLinearColor::White, bool bUnderline = false)
	{
		const float First = Indent + (Mark.IsEmpty() ? 0.0f : float(FontMeasure->Measure(Mark == Tick || Mark == Cross ? TEXT("M ") : *(Mark + TEXT(" ")), BodyFont).X));
		bool bFirst = true;
		TArray<FString> Words;
		FString(UTF8_TO_TCHAR(S.c_str())).ParseIntoArray(Words, TEXT(" "), true);
		FString Line;
		const auto Flush = [&]
		{
			Lines.Add({Line, Color, bFirst ? First : 0.0f, bFirst ? Mark : FString(), MarkColor, Indent, bUnderline});
			bFirst = false;
		};
		for (const FString& Word : Words)
		{
			const FString Try = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
			if (!Line.IsEmpty() && float(FontMeasure->Measure(Try, BodyFont).X) > Width - (bFirst ? First : 0.0f))
			{
				Flush();
				Line = Word;
			}
			else
			{
				Line = Try;
			}
		}
		if (!Line.IsEmpty())
		{
			Flush();
		}
	};
	// JournalPanel._quest: "  âœ“ title", "  â€¢ title", "     text"; the title underlined, all in the text colour but the tick.
	const float Sub = float(FontMeasure->Measure(TEXT("  "), BodyFont).X), SubText = float(FontMeasure->Measure(TEXT("     "), BodyFont).X);
	const ei::play::JournalEntries E = Script ? Script->Journal() : ei::play::JournalEntries();
	TArray<FQuestSpan>& QuestSpans = Layout.Spans;
	const bool bSame = Layout.bValid && Layout.Script == Script && Layout.Language == EIText::Language() && Layout.BodySize == BodyFont.Size
		&& Layout.Width == Width && Layout.Entries.active == E.active && Layout.Entries.done == E.done && Layout.Entries.failed == E.failed
		&& Layout.Entries.objectives == E.objectives;
	if (!bSame)
	{
	Lines.Reset();
	QuestSpans.Reset();
	++JournalLayouts;
	int32 Listed = 0;
	for (const std::string& Q : E.active)
	{
		const ei::play::QuestDoc& Doc = Script->QuestDoc(Q);
		if (Doc.title.empty())
		{
			continue;  // no texts.res document: nothing to show by name
		}
		++Listed;
		const int32 FirstLine = Lines.Num();
		Add(Doc.title, Text, 0.0f, FString(), FLinearColor::White, true);
		Add(Doc.text, Text, 0.0f);
		const auto Objs = E.objectives.find(Q);
		for (const auto& [N, O] : Doc.objectives)
		{
			// ShowQuest 0x64dc20: not shown while 0 or unset; completed and failed are told apart (AUD-0e223df).
			const float State = Objs != E.objectives.end() && Objs->second.count(N) ? Objs->second.at(N) : 0.0f;
			const ei::play::ObjectiveMark Mark = ei::play::objectiveMark(State);
			if (Mark == ei::play::ObjectiveMark::Hidden)
			{
				continue;
			}
			const bool bOpen = Mark == ei::play::ObjectiveMark::Open;
			Add(O.title, Text, Sub, bOpen ? FString::Chr(0x2022) : Mark == ei::play::ObjectiveMark::Completed ? Tick : Cross,
				bOpen ? Text : Mark == ei::play::ObjectiveMark::Completed ? Done : Failed);
			if (bOpen && !O.text.empty())
			{
				Add(O.text, Text, SubText);
			}
		}
		Lines.Add({FString(), Text, 0.0f, FString(), Text, 0.0f, false});
		// _quest: the whole block is its wiki page's link.
		QuestSpans.Add({FirstLine, Lines.Num(), FString(TEXT("quest/")) + UTF8_TO_TCHAR(Q.c_str())});
	}
	TArray<std::string> DoneTitles;
	for (const std::string& Q : E.done)
	{
		if (!Script->QuestDoc(Q).title.empty())
		{
			DoneTitles.Add(Script->QuestDoc(Q).title);
		}
	}
	if (!DoneTitles.IsEmpty())
	{
		Lines.Add({FString(), Text, 0.0f, FString(), Text, 0.0f, false});
		Add(TCHAR_TO_UTF8(*EIText::T(TEXT("Completed"))), Grey, 0.0f);
		int32 DoneAt = 0;
		TArray<std::string> DoneIds;
		for (const std::string& Q : E.done)
		{
			if (!Script->QuestDoc(Q).title.empty()) DoneIds.Add(Q);
		}
		for (const std::string& T : DoneTitles)
		{
			const int32 FirstLine = Lines.Num();
			Add(T, Text, 0.0f);
			QuestSpans.Add({FirstLine, Lines.Num(), FString(TEXT("quest/")) + UTF8_TO_TCHAR(DoneIds[DoneAt++].c_str())});
		}
	}
	// Failed quests, apart from the completed ones (AUD-0e223df).
	bool bAnyFailed = false;
	for (const std::string& Q : E.failed)
	{
		if (Script->QuestDoc(Q).title.empty()) continue;
		if (!bAnyFailed)
		{
			Lines.Add({FString(), Text, 0.0f, FString(), Text, 0.0f, false});
			Add(TCHAR_TO_UTF8(*EIText::T(TEXT("Failed"))), Grey, 0.0f);
			bAnyFailed = true;
		}
		const int32 FirstLine = Lines.Num();
		Add(Script->QuestDoc(Q).title, Text, 0.0f, Cross, Failed);
		QuestSpans.Add({FirstLine, Lines.Num(), FString(TEXT("quest/")) + UTF8_TO_TCHAR(Q.c_str())});
	}
	if (Listed == 0 && DoneTitles.IsEmpty() && !bAnyFailed)
	{
		Add(TCHAR_TO_UTF8(*EIText::T(TEXT("No quests yet."))), Text, 0.0f);
	}
	Layout.Entries = E;
	Layout.Language = EIText::Language();
	Layout.BodySize = BodyFont.Size;
	Layout.Width = Width;
	Layout.Script = Script;
	Layout.bValid = true;
	}
	const float LineH = float(FontMeasure->Measure(TEXT("Jy"), BodyFont).Y);
	const float TrackTop = Y, TrackH = Y1 - Pad - Y;
	JournalTotal = Lines.Num();
	JournalVisible = FMath::Max(0, FMath::FloorToInt(TrackH / LineH));
	// A held thumb: the first line where the pointer has taken it, until the button is let go.
	float PointerX = 0.0f, PointerY = 0.0f;
	if (bJournalThumbDrag && PlayerOwner && PlayerOwner->IsInputKeyDown(EKeys::LeftMouseButton) && PlayerOwner->GetMousePosition(PointerX, PointerY))
	{
		JournalFirst = ei::play::scrollFirstAt(PointerY - TrackTop - JournalThumbGrab, JournalTotal, JournalVisible, TrackH, 24.0f * Scale);
	}
	else
	{
		bJournalThumbDrag = false;
	}
	JournalFirst = ei::play::journalScroll(JournalFirst, JournalTotal, JournalVisible);
	JournalLinesDrawn = 0;
	JournalLinks.Reset();
	const float LinesTop = Y;
	for (const FQuestSpan& Span : QuestSpans)
	{
		const int32 A = FMath::Max(Span.First, JournalFirst), B = FMath::Min(Span.End, JournalFirst + JournalVisible);
		if (A < B) JournalLinks.Add({FBox2D(FVector2D(X0 + Pad, LinesTop + float(A - JournalFirst) * LineH), FVector2D(X0 + Pad + Width, LinesTop + float(B - JournalFirst) * LineH)), Span.Key});
	}
	for (int32 I = JournalFirst; I < JournalTotal && JournalLinesDrawn < JournalVisible; ++I)
	{
		if (Lines[I].Mark == Tick)
		{
			const float M = X0 + Pad + Lines[I].MarkX, W = LineH * 0.6f, Stroke = FMath::Max(2.0f, LineH / 14.0f);
			DrawLine(M, Y + LineH * 0.55f, M + W * 0.35f, Y + LineH * 0.8f, Lines[I].MarkColor, Stroke);
			DrawLine(M + W * 0.35f, Y + LineH * 0.8f, M + W, Y + LineH * 0.25f, Lines[I].MarkColor, Stroke);
		}
		else if (Lines[I].Mark == Cross)
		{
			// The interface font has no cross either: two strokes, as the tick.
			const float M = X0 + Pad + Lines[I].MarkX, W = LineH * 0.5f, Stroke = FMath::Max(2.0f, LineH / 14.0f);
			DrawLine(M, Y + LineH * 0.3f, M + W, Y + LineH * 0.8f, Lines[I].MarkColor, Stroke);
			DrawLine(M + W, Y + LineH * 0.3f, M, Y + LineH * 0.8f, Lines[I].MarkColor, Stroke);
		}
		else if (!Lines[I].Mark.IsEmpty())
		{
			AddPanelText(Lines[I].Mark, Lines[I].MarkColor, FVector2f(X0 + Pad + Lines[I].MarkX, Y), BodyFont, 1.0f);
		}
		AddPanelText(Lines[I].Text, Lines[I].Color, FVector2f(X0 + Pad + Lines[I].X, Y), BodyFont, 1.0f);
		if (Lines[I].bUnderline)
		{
			DrawRect(Lines[I].Color, X0 + Pad + Lines[I].X, Y + LineH - 3.0f, float(FontMeasure->Measure(Lines[I].Text, BodyFont).X), FMath::Max(1.0f, FMath::RoundToFloat(float(BodyFont.Size) / 16.0f)));
		}
		Y += LineH;
		++JournalLinesDrawn;
	}
	JournalLinesCut = JournalTotal - JournalLinesDrawn;
	// The scroll bar: a dark track and a thumb in the border's colour.
	const ei::play::ScrollThumb Thumb = ei::play::scrollThumb(JournalFirst, JournalTotal, JournalVisible, TrackH, 24.0f * Scale);
	JournalThumbTop = Thumb.top;
	JournalThumbHeight = Thumb.height;
	JournalTrackTop = TrackTop;
	JournalTrackHeight = TrackH;
	JournalThumbMin = 24.0f * Scale;
	JournalTrack = Thumb.height > 0.0f ? FBox2D(FVector2D(X1 - Pad - BarW - BarGap, TrackTop), FVector2D(X1, TrackTop + TrackH)) : FBox2D(ForceInit);
	if (Thumb.height > 0.0f)
	{
		const float BarX = X1 - Pad - BarW;
		DrawRect(FLinearColor(FColor(0x3a, 0x30, 0x22)), BarX, TrackTop, BarW, TrackH);
		DrawRect(FLinearColor(FColor(0x8a, 0x76, 0x50)), BarX, TrackTop + Thumb.top, BarW, Thumb.height);
	}
}

void AEIHUD::DrawTris(const std::vector<ei::hud::Tri>& Tris, UTexture2D* Texture, float Opacity)
{
	Texture = Texture ? Texture : DialTexture.Get();
	if (!Texture || Tris.empty())
	{
		return;
	}
	TArray<FCanvasUVTri> Out;
	Out.Reserve(int32(Tris.size()));
	auto Set = [Opacity](FVector2D& Pos, FVector2D& UV, FLinearColor& Color, const ei::hud::Vertex& V)
	{
		Pos = FVector2D(V.x, V.y);
		UV = FVector2D(V.u, V.v);
		// Godot's modulate multiplies the sRGB colour: the shade is an sRGB grey.
		const uint8 G = uint8(FMath::RoundToInt(FMath::Clamp(V.shade, 0.0f, 1.0f) * 255.0f));
		Color = FLinearColor(FColor(G, G, G, 255));
		Color.A = FMath::Clamp(Opacity, 0.0f, 1.0f);
	};
	for (const ei::hud::Tri& T : Tris)
	{
		FCanvasUVTri& U = Out.AddDefaulted_GetRef();
		Set(U.V0_Pos, U.V0_UV, U.V0_Color, T.a);
		Set(U.V1_Pos, U.V1_UV, U.V1_Color, T.b);
		Set(U.V2_Pos, U.V2_UV, U.V2_Color, T.c);
	}
	FCanvasTriangleItem Item(Out, Texture->GetResource());
	Item.BlendMode = SE_BLEND_Translucent;
	DrawUiItem(Item);
	DialTris += Out.Num();
}

void AEIHUD::LoadAtlas()
{
	if (!bDialTextureTried)
	{
		bDialTextureTried = true;
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const ei::Image Atlas = Data && Data->IsOpen() ? Data->Game().loadImage("battle00") : ei::Image();
		DialTexture = Atlas.valid() ? EIUnreal::MakeTexture(Atlas, true, true) : nullptr;
		// The minimap's marker colours: four 4 x 4 swatches near the bottom
		// right (green, yellow, red, pink), sRGB as the canvas's greys.
		for (int32 I = 0; I < 4; ++I)
		{
			int PX = 0, PY = 0;
			ei::hud::minimapMarkTexel(I, Atlas.width, Atlas.height, PX, PY);
			const size_t At = (size_t(PY) * size_t(Atlas.width) + size_t(PX)) * 4;
			MapMarkColors[I] = Atlas.valid() && At + 3 < Atlas.rgba().size()
				? FLinearColor(FColor(Atlas.rgba()[At], Atlas.rgba()[At + 1], Atlas.rgba()[At + 2], Atlas.rgba()[At + 3]))
				: FLinearColor::White;
		}
	}
}

void AEIHUD::ToggleMinimap()
{
	ei::hud::toggleMinimap(MapPanel);
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\sling.wav"));
}

void AEIHUD::MinimapNorth()
{
	ei::hud::northMinimap(MapPanel);
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	const auto* Seat = Cast<AEICampaignViewController>(PlayerOwner);
	if (auto* Cam = Seat ? Seat->SeatCamera() : nullptr) Cam->TurnNorth();
}

FVector AEIHUD::MinimapCentre(const AEICameraPawn* Cam)
{
	if (!Cam) return FVector::ZeroVector;
	// Shoulder and first person follow the viewed body, which the detached tactical pawn may have left behind.
	if (const AActor* Subject = Cam->HasDirectSubject() ? Cam->DirectSubject() : nullptr) return Subject->GetActorLocation();
	return Cam->GetActorLocation();
}

bool AEIHUD::ClickMinimap(float X, float Y, float W, float H)
{
	if (!MapPicture)
	{
		return false;
	}
	ei::hud::MapLayout L;
	L.width = W;
	L.height = H;
	const float PX = L.x800(X), PY = L.y800(Y);
	if (!ei::hud::minimapHas(MapPanel, PX, PY))
	{
		return false;
	}
	// The whole panel takes the press (MOUSE_FILTER_STOP).
	++MapClicks;
	switch (ei::hud::minimapButtonAt(MapPanel, PX, PY))
	{
	case ei::hud::MapButton::Toggle:
		ToggleMinimap();
		break;
	case ei::hud::MapButton::North:
		MinimapNorth();
		break;
	case ei::hud::MapButton::In:
	case ei::hud::MapButton::Out:
		ei::hud::pressMinimap(MapPanel, PX, PY);  // held until the release
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
		break;
	default:
	{
		// _goto: the camera's look-at jumps there and stops following; no sound.
		auto* Seat = Cast<AEICampaignViewController>(PlayerOwner);
		AEICameraPawn* Cam = Seat ? Seat->SeatCamera() : nullptr;
		const FVector At = MinimapCentre(Cam);
		ei::Vec2 World;
		if (Cam && ei::hud::minimapTarget(MapPanel, PX, PY, {float(At.X / 100.0), float(-At.Y / 100.0)}, MapSize, World))
		{
			const FVector Goal(World.x * 100.0f, -World.y * 100.0f, At.Z);
			Seat->FieldLookAt(Goal);
			++MapGotos;
		}
		break;
	}
	}
	return true;
}

void AEIHUD::ReadMapUnits(AEIPlayerController* PC, const FVector& At, std::vector<ei::hud::MapUnit>& Units, std::vector<ei::Vec2>& Quest, std::vector<ei::Vec2>& Bodies)
{
	// The markers: units on the player's list, the shown quest lights, the exits.
	const UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(this);
	const bool bFog = Fog && Fog->IsActive();
	const auto* Day = UEIDaylightSubsystem::Get(this);
	const FString Zone = Day ? Day->ZoneId : FString();
	// Minimap._draw_marks: red is world.is_enemy(u, mine[0]): the unit's peace, its hate, else the diplomacy
	// between the two sides. The hate alone left every enemy by diplomacy yellow (issue 179). mine[0] and red are
	// the authority's one rule for every seat (CL-362): MinimapObserver over the host's party, as PublishGuest asks
	// it over a guest's.
	TArray<const AEIUnit*> Roster;
	for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits()) Roster.Add(U.Get());
	const AEIUnit* Mine = MinimapObserver(Roster, 0);
	// Seat primitives: the host's party, its pending fog pass and is_enemy towards its first hero.
	const int64 Player = PC->MinimapPlayer();
	MinimapFeed(*GetWorld(), At, bFog,
		[Fog](const AActor& A) { return Fog && Fog->Unsettled(Cast<AEIUnit>(&A)); },
		[Player](const AActor& A) { return MinimapPartyMember(Cast<AEIUnit>(&A), Player); },
		[Mine, &Zone](const AActor& A) { const AEIUnit* U = Cast<AEIUnit>(&A); return U && U->IsRedOnMinimap(Mine, Zone); },
		PC->MinimapPlayer(), Units, Quest, Bodies);
}

bool AEIHUD::MinimapPartyMember(const AEIUnit* Unit, int64 Player)
{
	// The seat's party list (643d80): every unit this seat's player commands, selected or not (the host's
	// Commander, as the guest's view record's party flag and owner).
	return EICoopCommand::Commands(Player, Unit);
}

const AEIUnit* AEIHUD::MinimapObserver(const TArray<const AEIUnit*>& Roster, int64 Player)
{
	// game.gd my_units()[0]: the seat's first living unit it commands, in roster order (its heroes, then its companions
	// and pets, then the units it took under control). One rule for the host's minimap and each guest's red list
	// (CL-362); the roster is the seat's, Player its commander (0 the host, a guest's owner).
	for (const AEIUnit* U : Roster)
		if (U && U->IsAlive() && MinimapPartyMember(U, Player)) return U;
	return nullptr;
}

void AEIHUD::MinimapFeed(UWorld& World, const FVector& At, bool bFog, TFunctionRef<bool(const AActor&)> Unsettled,
	TFunctionRef<bool(const AActor&)> Party, TFunctionRef<bool(const AActor&)> Red, int64 Player,
	std::vector<ei::hud::MapUnit>& Units, std::vector<ei::Vec2>& Quest, std::vector<ei::Vec2>& Bodies)
{
	EIUnitView::ForEachPresentation(World, [&](const EIUnitView::Presentation& U)
	{
		// AUD-33ac017: the seat's own bodies an LMP respawn left (the original's multiplayer list, 594a30 keeps the
		// player's entries); not the fog's: the original sends the list whole.
		if (!U.Alive && U.BodyOwner >= 0 && U.BodyOwner == Player && !U.Actor->IsHidden())
		{
			const FVector Body = U.Actor->GetActorLocation();
			Bodies.push_back({float(Body.X / 100.0), float(-Body.Y / 100.0)});
		}
		// UnitFog.listed: shown units; without the fog, the party and units within 100 m of the camera. The fog's
		// verdict at once (Visible), not the drawing's fade, which a frozen unit never finished.
		const FVector Where = U.Actor->GetActorLocation();
		const FVector Off = Where - At;
		if (!U.Alive || U.Actor->IsHidden() || !ei::hud::minimapListed(U.PlayerUnit, bFog, !U.Visible || Unsettled(*U.Actor),
			float(Off.X / 100.0), float(Off.Y / 100.0))) return;
		ei::hud::MapUnit M;
		M.pos = {float(Where.X / 100.0), float(-Where.Y / 100.0)};
		M.facing = FMath::DegreesToRadians(-float(U.Actor->GetActorRotation().Yaw));
		M.color = ei::hud::minimapColor(Party(*U.Actor), Red(*U.Actor));
		Units.push_back(M);
	});
	if (const AEIQuestLights* Lights = AEIQuestLights::Find(&World))
		for (const FVector& P : Lights->ShownPoints()) Quest.push_back({float(P.X / 100.0), float(-P.Y / 100.0)});
}

void AEIHUD::PaintMinimap(APlayerController* PC, const AEICameraPawn* Cam, TFunctionRef<void(const FVector&, std::vector<ei::hud::MapUnit>&, std::vector<ei::Vec2>&, std::vector<ei::Vec2>&)> Feed, bool bCursor, float MX, float MY, float Scale)
{
	LoadAtlas();
	// The HUD can outlive a zone. Invalidate the picture on every seat.
	const auto* MapDay = UEIDaylightSubsystem::Get(this);
	const FString ZoneHere = MapDay ? FString(UTF8_TO_TCHAR(MapDay->Zone.id.c_str())) : FString();
	if (MapZoneShown != ZoneHere)
	{
		MapZoneShown = ZoneHere;
		bMapPictureTried = false;
		MapPicture = nullptr;
		MapTexture.Reset();
		MapSize = {};
		MapActor = nullptr;
	}
	// The zone's picture (map.txt "#maps"), loaded once; none: no minimap.
	if (!bMapPictureTried)
	{
		bMapPictureTried = true;
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
		for (TActorIterator<AEIMapActor> It(GetWorld()); It && !MapActor.IsValid(); ++It)
		{
			MapActor = *It;
		}
		const FVector2D Size = MapActor.IsValid() ? MapActor->SizeEI() : FVector2D::ZeroVector;
		MapSize = {float(Size.X), float(Size.Y)};
		if (Data && Data->IsOpen() && Day && !Day->Zone.minimap.empty() && MapSize.x > 0.0f)
		{
			const ei::Image Image = Data->Game().loadImage(ei::lower(Day->Zone.minimap));
			MapPicture = Image.valid() ? EIUnreal::MakeTexture(Image, true, true) : nullptr;
			MapTexture = MapPicture ? FString(UTF8_TO_TCHAR(ei::lower(Day->Zone.minimap).c_str())) : FString();
		}
		MapExits = Day ? int32(ei::hud::minimapExits(Day->Zone).size()) : 0;
		// The window and the zoom as the last zone left them, the zoom in this map's range.
		MapPanel.open = SavedMap.open;
		MapPanel.slide = MapPanel.open ? 0.0f : 1.0f;
		MapPanel.zoom = FMath::Clamp(SavedMap.zoom, 1.0f, ei::hud::minimapMaxZoom(FMath::Max(MapSize.x, MapSize.y)));
	}
	const double Now = FPlatformTime::Seconds();
	const float Dt = MapClock < 0.0 ? 0.0f : float(FMath::Min(Now - MapClock, 0.25));
	MapClock = Now;
	const float MapL = FMath::Max(MapSize.x, MapSize.y);
	ei::hud::advanceMinimap(MapPanel, Dt, MapL, PC->IsInputKeyDown(EKeys::LeftMouseButton));
	SavedMap.open = MapPanel.open;
	SavedMap.zoom = MapPanel.zoom;
	MapTris = MapMarks = MapUnits = 0;
	MapTip.Reset();
	if (!MapPicture)
	{
		return;
	}
	ei::hud::MapLayout L;
	L.width = Canvas->ClipX;
	L.height = Canvas->ClipY;
	const float K = L.k(), Off = ei::hud::minimapOffset(MapPanel.slide);
	const FVector At = MinimapCentre(Cam);
	const ei::Vec2 C{float(At.X / 100.0), float(-At.Y / 100.0)};
	const int32 Before = DialTris;
	if (Off < ei::hud::MinimapSlide)
	{
		DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0x50 / 255.0f), L.x(ei::hud::MinimapView.x + Off), 0.0f, ei::hud::MinimapView.w * K, ei::hud::MinimapView.h * K);
	}
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0xb4 / 255.0f), L.x(780 + Off), 0.0f, 20 * K, 160 * K);
	DrawTris(ei::hud::minimapPictures(L, MapPanel, C, MapSize), MapPicture);
	std::vector<ei::hud::MapUnit> Units;
	std::vector<ei::Vec2> Quest, Bodies;
	// AUD-fdad8cb: a closed panel draws no markers, so it gathers none (every seat's feed; its counts read 0).
	const bool bFeeds = ei::hud::minimapFeeds(MapPanel);
	if (bFeeds)
	{
		Feed(At, Units, Quest, Bodies);
		++MapFeeds;
	}
	MapQuestLights = int32(Quest.size());
	MapBodies = int32(Bodies.size());
	MapHostile = 0;
	for (const ei::hud::MapUnit& M : Units)
	{
		MapHostile += M.color == 2 ? 1 : 0;
	}
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	const std::vector<ei::hud::MarkTri> Marks = bFeeds
		? ei::hud::minimapMarks(L, MapPanel, C, MapL, Units, Quest, Day ? ei::hud::minimapExits(Day->Zone) : std::vector<ei::Vec2>(), Bodies)
		: std::vector<ei::hud::MarkTri>();
	if (!Marks.empty())
	{
		TArray<FCanvasUVTri> Out;
		for (const ei::hud::MarkTri& M : Marks)
		{
			FCanvasUVTri& T = Out.AddDefaulted_GetRef();
			T.V0_Pos = FVector2D(M.x[0], M.y[0]);
			T.V1_Pos = FVector2D(M.x[1], M.y[1]);
			T.V2_Pos = FVector2D(M.x[2], M.y[2]);
			T.V0_Color = T.V1_Color = T.V2_Color = MapMarkColors[FMath::Clamp(M.color, 0, 3)];
		}
		FCanvasTriangleItem Item(Out, GWhiteTexture);
		Item.BlendMode = SE_BLEND_Translucent;
		DrawUiItem(Item);
	}
	MapMarks = int32(Marks.size());
	MapUnits = int32(Units.size());
	// The heading arrow: opposite the camera's view on the ring, pointing the way it looks.
	const bool bView = PC->PlayerCameraManager != nullptr;
	const FVector F = bView ? PC->PlayerCameraManager->GetCameraRotation().Vector() : FVector::ZeroVector;
	MapHeading = ei::hud::minimapHeading({float(F.X), float(-F.Y)}, bView, MapView);
	DrawTris(ei::hud::minimapParts(L, MapPanel, true, MapHeading));
	MapTris = DialTris - Before + MapMarks;
	// The buttons' tips (10300..10303; the spot and N name their keys).
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::hud::MapButton B = bCursor ? ei::hud::minimapButtonAt(MapPanel, L.x800(MX), L.y800(MY)) : ei::hud::MapButton::None;
	if (B != ei::hud::MapButton::None && Data && Data->IsOpen())
	{
		MapTip = Data->TipText(FString::Printf(TEXT("tip %d"), ei::hud::minimapTipId(B)));  // the title and its description
		// AUD-b6e415c: the bound key, none when cleared (before: always M and N).
		const TCHAR* Action = B == ei::hud::MapButton::Toggle ? TEXT("w_minimap") : B == ei::hud::MapButton::North ? TEXT("camera_norm") : nullptr;
		if (Action)
		{
			MapTip = TipWithKey(MapTip, Action);
		}
		MapTip.ParseIntoArray(TipLines, TEXT("\n"), true);
		TipX = MX;
		TipBottom = MY + 24.0f * Scale;
		bTipBelow = true;
	}
}

void AEIHUD::BeginPlay()
{
	Super::BeginPlay();
	PrimaryActorTick.bTickEvenWhenPaused = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	// The window and its mode as the last zone left them; the slide at rest.
	Log.open = SavedLog.open;
	Log.mode = SavedLog.mode;
	Log.slide = Log.open ? 0.0f : 1.0f;
	if (GEngine && GEngine->GameViewport && FSlateApplication::IsInitialized())
	{
		LogText = SNew(SEILogText);
		GEngine->GameViewport->AddViewportWidgetContent(LogText.ToSharedRef(), 10);
	}
}

bool AEIHUD::IsItemInfoUp() const { return ItemInfoBox.IsValid() && ItemInfoBox->IsUp(); }

void AEIHUD::InspectQuestItem(const FString& Item)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(GetWorld());
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Data || !Data->IsOpen() || !Viewport || !FSlateApplication::IsInitialized())
	{
		return;
	}
	if (!ItemInfoBox.IsValid())
	{
		if (!ItemInfoSheet.IsValid())
		{
			const ei::Image Frame = Data->Game().loadImage("saveload");
			ItemInfoSheet.Reset(Frame.valid() ? EIUnreal::MakeTexture(Frame, true, true) : nullptr);
		}
		ItemInfoBox = SNew(SEIMessageBox);
		ItemInfoBox->SetTexture(ItemInfoSheet.Get());
		Viewport->AddViewportWidgetContent(ItemInfoBox.ToSharedRef(), 1002);
	}
	const std::string Id = TCHAR_TO_UTF8(*Item);
	std::string Text = ei::play::itemFlavor(Data->Game(), Id);
	if (Text.empty())
	{
		Text = ei::play::itemTypeText(Data->Game(), Id);
	}
	ItemInfoItem = Item;
	ItemInfoBox->Ask(UTF8_TO_TCHAR(ei::play::itemTitle(Data->Game(), Id).c_str()), UTF8_TO_TCHAR(Text.c_str()), true, [](bool) {});
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
}

bool AEIHUD::ItemInfoUp() const
{
	return ItemInfoBox.IsValid() && ItemInfoBox->IsUp();
}

FString AEIHUD::InspectedQuestItem() const
{
	return ItemInfoUp() ? ItemInfoItem : FString();
}

void AEIHUD::EndPlay(const EEndPlayReason::Type Reason)
{
	if (ItemInfoBox.IsValid())
	{
		if (UGameViewportClient* InfoViewport = GetWorld()->GetGameViewport())
		{
			InfoViewport->RemoveViewportWidgetContent(ItemInfoBox.ToSharedRef());
		}
		ItemInfoBox.Reset();
	}
	if (LogText.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(LogText.ToSharedRef());
	}
	LogText.Reset();
	ReleasePanelText();
	ReleaseTutorialText();
	Super::EndPlay(Reason);
}

void AEIHUD::SetConversationShown(bool bOn)
{
	bShowHUD = !bOn;
	if (bOn)
	{
		ClearPanelText();  // the HUD is not drawn: its last texts would stay
	}
	if (bOn && LogText.IsValid())
	{
		LogText->bShown = false;  // DrawLog shows it again with the HUD
	}
}

void AEIHUD::RebuildListing()
{
	// The original's listing (FUN_0064a760): "string format_money" with the purse when > 0, then the items, one
	// line each with their summed count ("format_item1" / "format_item2"). The items are the zone's trophies, what
	// was taken here since entering (GitHub #194), not the whole bag; the view follows each pickup.
	Listing.Reset();
	AEIPlayGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEIPlayGameState>() : nullptr;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!GS)
	{
		return;
	}
	if (GS->Money > 0)
	{
		Listing.Add(GS->MoneyText());
	}
	for (int32 I = 0; I < GS->TrophyIds.Num() && I < GS->TrophyCounts.Num(); ++I)
	{
		const FString& Id = GS->TrophyIds[I];
		Listing.Add(Data && Data->IsOpen() ? Data->ItemLogText(Id, GS->TrophyCounts[I]) : Id);
	}
	if (ListingBuilds == 0)
	{
		Log.bars[1].setPos(0.0f);
	}
	ListingRevision = GS->TrophyRevision;
	ListingMoney = GS->Money;
	++ListingBuilds;
}

void AEIHUD::KeyLog(int32 Mode)
{
	if (ei::hud::keyLog(Log, Mode))
	{
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\sling.wav"));
	}
	SavedLog.open = Log.open;
	SavedLog.mode = Log.mode;
}

bool AEIHUD::ClickLog(float X, float Y, float W, float H)
{
	// AUD-1e10b08: the drawn layout (portrait: narrowed, under the top panels), so a tap lands where a tab is shown.
	const ei::hud::Layout L = ei::hud::logLayout(W, H);
	const float X8 = L.x800(X), Y8 = L.y800(Y);
	ei::hud::ScrollBar& Bar = Log.bars[Log.mode];
	if (Log.slide < 1.0f && Bar.maxPos > 0.0f && Bar.press(X8, Y8 - ei::hud::logOffset(Log.slide)))
	{
		return true;
	}
	const ei::hud::LogButton B = ei::hud::logButtonAt(Log, X8, Y8);
	if (B == ei::hud::LogButton::None)
	{
		return false;
	}
	if (ei::hud::clickLog(Log, B))
	{
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\sling.wav"));
	}
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\battle\\click.wav"));
	SavedLog.open = Log.open;
	SavedLog.mode = Log.mode;
	++LogClicks;
	return true;
}

void AEIHUD::HideLog()
{
	if (LogText.IsValid()) LogText->bShown = false;
}

bool AEIHUD::CanShowFieldLog(const AEICampaignViewController* PC) const
{
	return bShowHUD && PC && PC->SeatPanelsReady() && FieldWidgetsVisible();
}

bool AEIHUD::IsFieldLogShown() const
{
	return LogText.IsValid() && LogText->bShown;
}

float AEIHUD::FieldLogBottom(float ViewWidth, float ViewHeight) const
{
	const ei::hud::Layout L = ei::hud::logLayout(ViewWidth, ViewHeight);
	return IsFieldLogShown() ? L.y(FMath::Max(0.0f, 95.0f + ei::hud::logOffset(Log.slide))) : 0.0f;
}

void AEIHUD::ResetGuestLog()
{
	HideLog();
	Listing.Reset();
	ListingBuilds = 0;
	for (int32 I = 0; I < 2; ++I)
	{
		LogWrapKey[I].Reset();
		++LogWrapRevision[I];
		Log.bars[I].held = 0;
		Log.bars[I].setPos(0.0f);
	}
}

void AEIHUD::DrawLog(AEICampaignViewController* PC, float Scale)
{
	if (LogText.IsValid())
	{
		LogText->CoverY = bJournal ? Canvas->ClipY * 0.08f : -1.0f;
	}
	// AUD-1e10b08: GameHUD.log_scale / log_top, the layout ClickLog reads.
	const ei::hud::Layout L = ei::hud::logLayout(Canvas->ClipX, Canvas->ClipY);
	const float K = L.k();
	// The slide and the held arrows keep real time.
	const double Now = FPlatformTime::Seconds();
	const float Dt = LogClock < 0.0 ? 0.0f : float(FMath::Min(Now - LogClock, 0.25));
	LogClock = Now;
	ei::hud::advanceLog(Log, Dt);
	AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>();
	if (GS && (ListingBuilds == 0 || ListingRevision != GS->TrophyRevision || ListingMoney != GS->Money))
	{
		RebuildListing();  // the interface is built, or a pickup or the purse changed it
	}
	const float Off = ei::hud::logOffset(Log.slide);
	LoadAtlas();
	if (Log.slide < 1.0f)
	{
		DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0x50 / 255.0f), L.x(180), L.y(20 + Off), 440 * K, 75 * K);
	}
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0xb4 / 255.0f), L.x(180), L.y(Off), 440 * K, 20 * K);
	DrawTris(ei::hud::logParts(L, Log));
	// The texts at the dialog box's size, 14 points narrower than the rect.
	LogFontPx = FMath::Max(8, FMath::RoundToInt(15.0f * K));
	const FSlateFontInfo Font = LogFontInfo(LogFontPx);
	LogComposite(&LogFont);
	const float Width = (ei::hud::LogText.w - 14.0f) * K;
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FVector2f Metrics = LogFontMetrics();
	const float LineH = Metrics.X > 0.0f ? FMath::RoundToFloat(Metrics.X * float(LogFontPx)) + FMath::RoundToFloat(Metrics.Y * float(LogFontPx))
		: float(Measure->GetMaxCharacterHeight(Font));
	LogLineHeight = LineH;
	auto WrapInto = [&](TArray<FLogLine>& Out, const FString& Text, const FLinearColor& Color)
	{
		// RichTextLabel's word wrap; the text's own line breaks kept.
		TArray<FString> Paragraphs;
		Text.ParseIntoArray(Paragraphs, TEXT("\n"), false);
		for (const FString& P : Paragraphs)
		{
			TArray<FString> Words;
			P.ParseIntoArray(Words, TEXT(" "), true);
			FString Line;
			for (const FString& Word : Words)
			{
				const FString Try = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
				if (!Line.IsEmpty() && float(Measure->Measure(Try, Font).X) > Width)
				{
					Out.Add({Line, Color});
					Line = Word;
				}
				else
				{
					Line = Try;
				}
			}
			Out.Add({Line, Color});
		}
	};
	for (int32 I = 0; I < 2; ++I)
	{
		// The messages' key is the style alone: their lines follow MessagesAdded by appending (AUD-d318e9e).
		const FString Key = FString::Printf(TEXT("%d|%d|%d"), I == 0 ? 0 : ListingBuilds, LogFontPx, FMath::RoundToInt(Width));
		const bool bRestyle = Key != LogWrapKey[I];
		if (I == 0)
		{
			static const TArray<FEIMessage> None;
			const int32 Added = GS ? GS->MessagesAdded : 0;
			if (!bRestyle && Added == LogWrappedAdded)
			{
				continue;
			}
			EIFieldLogWrap::Update(LogWrapped[0], LogMessageLines, LogWrappedAdded, GS ? GS->Messages : None, Added, bRestyle,
				[&](TArray<FLogLine>& Out, const FEIMessage& M) { WrapInto(Out, M.Text, M.Color); });
		}
		else if (!bRestyle)
		{
			continue;
		}
		LogWrapKey[I] = Key;
		++LogWrapRevision[I];
		if (I == 1)
		{
			LogWrapped[I].Reset();
			for (const FString& S : Listing)
			{
				WrapInto(LogWrapped[1], S, EIUIFont::TextColor);
			}
		}
		// A new message keeps an at-end view at the end.
		ei::hud::ScrollBar& Bar = Log.bars[I];
		const bool bAtEnd = Bar.pos >= Bar.maxPos;
		Bar.maxPos = FMath::Max(0.0f, LineH * float(LogWrapped[I].Num()) - ei::hud::LogText.h * K);
		Bar.setPos(I == 0 && bAtEnd ? Bar.maxPos : Bar.pos);
		LogLines[I] = LogWrapped[I].Num();
	}
	ei::hud::ScrollBar& Bar = Log.bars[Log.mode];
	Bar.unit = 1.0f / K;
	// The thumb follows the held mouse; the arrows scroll while held.
	float MX = 0.0f, MY = 0.0f;
	const bool bMouse = PC->FieldPointerAt(MX, MY);
	if (Bar.held != 0 && !PC->IsInputKeyDown(EKeys::LeftMouseButton))
	{
		Bar.held = 0;
	}
	if (Bar.held == 1 && bMouse)
	{
		Bar.drag(L.y800(MY) - Off);
	}
	else if (Bar.held >= 2)
	{
		Bar.hold(Dt);
	}
	// DialogPanel's scroll bar ("Scrollbar": track, arrows, thumb).
	if (Log.slide < 1.0f && Bar.maxPos > 0.0f)
	{
		if (!bScrollTextureTried)
		{
			bScrollTextureTried = true;
			UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
			const ei::Image Image = Data && Data->IsOpen() ? Data->Game().loadImage("Scrollbar") : ei::Image();
			ScrollTexture = Image.valid() ? EIUnreal::MakeTexture(Image, true, true) : nullptr;
		}
		auto Tile = [&](const ei::hud::Rect& R, float U, float V, float UW, float VH, bool bFlip)
		{
			// Regions in the flipped 256-unit sheet; the texture is unflipped.
			const float X = L.x(R.x), Y = L.y(R.y + Off), W = R.w * K, H = R.h * K;
			if (!ScrollTexture)
			{
				DrawRect(bFlip || UW > 30 ? FLinearColor(FColor(0x90, 0x60, 0x20)) : FLinearColor(FColor(0x48, 0x33, 0x13)), X, Y, W, H);
				return;
			}
			const float V0 = 1.0f - V / 256.0f, V1 = 1.0f - (V + VH) / 256.0f;
			FCanvasTileItem Item(FVector2D(X, Y), ScrollTexture->GetResource(), FVector2D(W, H), FVector2D(U / 256.0f, bFlip ? V1 : V0),
				FVector2D((U + UW) / 256.0f, bFlip ? V0 : V1), FLinearColor::White);
			Item.BlendMode = SE_BLEND_Translucent;
			DrawUiItem(Item);
		};
		Tile(Bar.trackRect(), 8, 4, 24, 248, false);
		Tile(Bar.upRect(), 40, 128, 40, 48, true);
		Tile(Bar.downRect(), 40, 128, 40, 48, false);
		Tile(Bar.thumbRect(), 40, 8, 40, 112, false);
	}
	// The shown text, scrolled and slid, clipped to its rect (and the screen).
	if (LogText.IsValid())
	{
		SEILogText& T = *LogText;
		T.bShown = Log.slide < 1.0f;
		T.Font = Font;
		T.LineHeight = LineH;
		if (T.ShownMode != Log.mode || T.ShownRevision != LogWrapRevision[Log.mode])
		{
			T.ShownMode = Log.mode;
			T.ShownRevision = LogWrapRevision[Log.mode];
			T.Lines.Reset();
			for (const FLogLine& Line : LogWrapped[Log.mode])
			{
				T.Lines.Add({Line.Text, Line.Color});
			}
		}
		const float X0 = L.x(ei::hud::LogText.x), Y0 = L.y(ei::hud::LogText.y + Off);
		T.Origin = FVector2D(X0, Y0 - FMath::FloorToFloat(Bar.pos));
		T.Clip = FSlateRect(X0, FMath::Max(0.0f, Y0), X0 + ei::hud::LogText.w * K, Y0 + ei::hud::LogText.h * K);
	}
	// The buttons' tips (10200..10202; the tabs name their keys), under the mouse.
	LogTip.Reset();
	if (bMouse)
	{
		const ei::hud::LogButton B = ei::hud::logButtonAt(Log, L.x800(MX), L.y800(MY));
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		if (B != ei::hud::LogButton::None && Data && Data->IsOpen())
		{
			LogTip = Data->TipText(FString::Printf(TEXT("tip %d"), ei::hud::logTipId(B)));
			LogTip = LogButtonTip(B, LogTip);
			LogTip.ParseIntoArray(TipLines, TEXT("\n"), true);
			TipX = MX;
			TipBottom = MY + 24.0f * Scale;
			bTipBelow = true;
		}
	}
	SavedLog.open = Log.open;
	SavedLog.mode = Log.mode;
}

void AEIHUD::DrawDials(AEICampaignViewController* PC, bool bCursor, float MX, float MY, float Scale)
{
	const FEISeatModes Modes = PC->FieldSelectedModes();
	LoadAtlas();
	// The phase and the hands run on real time (the paused clock keeps blinking).
	const double Now = FPlatformTime::Seconds();
	const float Dt = DialClock < 0.0 ? 0.0f : float(FMath::Min(Now - DialClock, 0.25));
	DialClock = Now;
	MoveDial.kind = ei::hud::DialKind::Move;
	ClockDial.kind = ei::hud::DialKind::Clock;
	MoveDial.selected = ei::hud::common(Modes.Gaits);
	MoveDial.aggression = Modes.Aggression;
	ClockDial.selected = PC->SeatClockDial();
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	ClockDial.ringAngle = ei::hud::ringAngle(Script ? Script->WorldHour : 12.0f);
	// _quest_note: a shown quest line sets the pulse.
	if (Script && Script->JournalNotes > SeenQuestNotes)
	{
		ClockDial.pulse = true;
	}
	SeenQuestNotes = Script ? Script->JournalNotes : 0;
	ei::hud::advance(MoveDial, Dt);
	ei::hud::advance(ClockDial, Dt);
	DialSize = ei::hud::dialSize(Canvas->ClipY);
	const float S = DialSize / ei::hud::DialR;
	DialTris = 0;
	DrawTris(ei::hud::dialFace(MoveDial, 0.0f, Canvas->ClipY, S));
	DrawTris(ei::hud::dialMarks(MoveDial, 0.0f, Canvas->ClipY, S));
	DrawTris(ei::hud::dialFace(ClockDial, Canvas->ClipX, Canvas->ClipY, S));
	DrawTris(ei::hud::dialMarks(ClockDial, Canvas->ClipX, Canvas->ClipY, S));
	// The hovered part's tip over the dial.
	DialTip.Reset();
	if (bCursor)
	{
		const bool bLeft = MX < Canvas->ClipX * 0.5f;
		const ei::hud::DialKind Kind = bLeft ? ei::hud::DialKind::Move : ei::hud::DialKind::Clock;
		const int32 Tip = ei::hud::tipId(Kind, ei::hud::dialHit(Kind, MX - (bLeft ? 0.0f : Canvas->ClipX), MY - Canvas->ClipY, S));
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		if (Tip >= 0 && Data && Data->IsOpen())
		{
			DialTip = Data->TipText(FString::Printf(TEXT("tip %d"), Tip));
			// HudDial._tip: swarm on the inner disc, crawl .. run on the sectors, the clock's keys.
			static const TMap<int32, const TCHAR*> DialKeys = {{10500, TEXT("swarm")}, {10501, TEXT("crawl")}, {10502, TEXT("sneak")}, {10503, TEXT("walk")}, {10504, TEXT("run")},
				{10400, TEXT("pause")}, {10401, TEXT("obj")}, {10402, TEXT("decel")}, {10403, TEXT("accel")}};
			if (const TCHAR* const* Action = DialKeys.Find(Tip))
			{
				DialTip = TipWithKey(DialTip, *Action);
			}
			DialTip.ParseIntoArray(TipLines, TEXT("\n"), true);
			TipX = MX;
			TipBottom = Canvas->ClipY - DialSize - 6.0f * Scale;
		}
	}
}

ei::hud::Rect AEIHUD::FaceCellAt(int32 I) const
{
	return I >= 0 && size_t(I) < DrawnFaces.Cells.size() ? DrawnFaces.Cells[size_t(I)] : ei::hud::faceCell(I, FacesDrawn);
}

int32 AEIHUD::FPartyStrip::At(float W, float H, float X, float Y) const
{
	ei::hud::Layout L;
	L.width = W;
	L.height = H;
	const int32 Face = ei::hud::faceStripAt(L, Cells, X, Y);
	return Faces.IsValidIndex(Face) ? Face : INDEX_NONE;
}

int32 AEIHUD::DrawnFaceAt(float W, float H, float X, float Y) const
{
	return DrawnFaces.At(W, H, X, Y);
}

AEIHUD::FPartyFace AEIHUD::FieldFaceAt(AEICampaignViewController& Seat, float X, float Y, float W, float H) const
{
	if (!FieldWidgetsVisible(&Seat)) return {};
	// Until the first paint, use the same rows the renderer will use. Once visible, pick exactly what we drew.
	if (DrawnFaces.Faces.IsEmpty())
	{
		const FPartyStrip Strip = PartyStrip(Seat, W, H);
		const int32 Index = Strip.At(W, H, X, Y);
		return Index >= 0 ? Strip.Faces[Index] : FPartyFace{};
	}
	const int32 Index = DrawnFaceAt(W, H, X, Y);
	return Index >= 0 ? DrawnFaces.Faces[Index] : FPartyFace{};
}

void AEIHUD::DrawPartyFaceCell(const AEICampaignViewController& Seat, AEIPortraits* Stage, AActor* Subject,
	const ei::unitview::Record& View, const ei::hud::Layout& L, const ei::hud::Rect& Cell,
	bool bOwn, bool bSelected, bool bFollowed, std::vector<ei::hud::Tri>& Parts)
{
	const float Dt = Seat.SeatFieldPaused() ? 0.0f : UEIGameEngine::ShownFrameSeconds();
	DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.35f), L.x(Cell.x), L.y(Cell.y), Cell.w * L.k(), Cell.h * L.k());
	const ei::hud::Rect Face = ei::hud::faceRect(Cell);
	// The figure and its centre scale with a fitted cell.
	const float Fit = Cell.h / (bOwn ? 90.0f : 78.0f);
	if (UMaterialInstanceDynamic* M = Stage ? Stage->FaceView(Subject, View, Face, L.k(), (bOwn ? 0.3f : 0.2f) * Fit, 600.0f - (600.0f - (bOwn ? 548.0f : 557.0f)) * Fit) : nullptr)
	{
		FCanvasTileItem Tile(FVector2D(L.x(Face.x), L.y(Face.y)), M->GetRenderProxy(), FVector2D(Face.w * L.k(), Face.h * L.k()));
		Tile.SetColor(bOwn ? FLinearColor::White : FLinearColor(FColor(128, 128, 128, 255)));
		DrawUiItem(Tile);
		++FaceTiles;
		// The red flash after a hit over the face's viewport.
		if (const float Flash = Stage->AnimateView(Subject, View, bSelected, Dt); Flash > 0.0f)
		{
			DrawRect(FLinearColor(1.0f, 0.0f, 0.0f, Flash), L.x(Face.x), L.y(Face.y), Face.w * L.k(), Face.h * L.k());
		}
	}
#if !UE_BUILD_SHIPPING
	if (bOwn)
	{
		FaceHealthLimit = View.maxHealth;
		FaceManaLimit = View.maxStamina;
	}
#endif
	const auto T = ei::hud::faceCellParts(L, Cell, ei::unitview::fraction(View.health, View.maxHealth),
		ei::unitview::fraction(View.stamina, View.maxStamina), bSelected, bFollowed);
	Parts.insert(Parts.end(), T.begin(), T.end());
	++FacesDrawn;
}

AEIHUD::FPartyStrip AEIHUD::PartyStrip(AEICampaignViewController& Seat, float W, float H) const
{
	// PartyFaces._units starts with Game.my_units. These are precisely the keys of select1..3,
	// in party order, even when a hire's network id comes before its player's hero (GH-351).
	auto* Peer = Cast<AEICoopPlayerController>(&Seat);
	const auto Player = Peer ? Peer->HUDContext().player : ei::unitview::HumanOwner(Seat.FieldLocalPlayer());
	TArray<FPartyFace> Rows;
	std::vector<ei::coophud::StripMember> Members;
	const auto Add = [&](uint64 Id, AActor* Actor, ei::unitview::HumanOwner FaceOwner, bool bParty, bool bAlive, bool bShown, bool bPresent)
	{
		const int32 N = Rows.Num();
		Rows.Add({Id, Actor, FaceOwner == Player});
		Members.push_back({uint64(N), FaceOwner, bParty, bAlive, bShown, bPresent, N});
	};
	TArray<uint64> Own;
	Seat.SeatOwnLivingUnits(Own);
	for (uint64 Id : Own) Add(Id, Seat.SeatOwnBody(Id), Player, true, true, false, true);

	// Read-only faces come from the other players' bodies on the authority, or from the available view rows.
	if (Peer)
	{
		const auto Context = Peer->HUDContext();
		if (!ei::coophud::valid(Context)) return {};
		for (const int64 Id : Peer->HUDParty())
		{
			const auto* View = Peer->HUDView(Id);
			if (!View || View->identity.owner == Player || !ei::unitview::valid(*View) || View->identity.epoch != Context.epoch) continue;
			Add(uint64(Id), Peer->HUDSubject(Id), View->identity.owner, View->party, View->alive, Peer->HUDShownFace(Id), true);
		}
	}
	else if (const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
	{
		for (AEIUnit* Hero : Session->GuestHeroes())
			if (Hero) Add(AEIPlayerController::KeyOf(Hero), Hero, ei::unitview::HumanOwner(Session->GuestOwnerOf(Hero)),
			              true, Hero->IsAlive(), true, !Hero->IsHidden());
	}
	FPartyStrip Strip;
	for (const auto& Face : ei::coophud::layoutFaces(MoveTemp(Members), Player, CoopFaceRoom(W, H)))
	{
		Strip.Faces.Add(Rows[int32(Face.entity)]);
		Strip.Cells.push_back({Face.cell.x, Face.cell.y, Face.cell.w, Face.cell.h});
	}
	return Strip;
}

std::vector<ei::coophud::Face> AEIHUD::DrawnPartyFaces(const APlayerController& Controller)
{
	std::vector<ei::coophud::Face> Faces;
	if (const AEIHUD* HUD = Cast<AEIHUD>(Controller.GetHUD()))
	{
		const FPartyStrip& Strip = HUD->DrawnFaces;
		for (int32 I = 0; I < Strip.Faces.Num(); ++I)
		{
			const auto& Cell = Strip.Cells[size_t(I)];
			const auto& Face = Strip.Faces[I];
			Faces.push_back({Face.Unit, Face.bOwn, {Cell.x, Cell.y, Cell.w, Cell.h}});
		}
	}
	return Faces;
}

void AEIHUD::DrawFaces(AEICampaignViewController* PC)
{
	ei::hud::Layout L;
	L.width = Canvas->ClipX;
	L.height = Canvas->ClipY;
	DrawnFaces = PartyStrip(*PC, L.width, L.height);
	CoopTutorialFaceCue = FBox2D(ForceInit);
	AEIPortraits* Stage = AEIPortraits::Get(GetWorld());
	const AActor* Followed = PC->CameraFollowed();
	TArray<uint64> Selected;
	PC->SeatOwnSelectedLiving(Selected);
	TSet<const AActor*> Shown;
	FacesDrawn = FaceTiles = FaceOwn = 0;
	std::vector<ei::hud::Tri> Parts;
	auto* Peer = Cast<AEICoopPlayerController>(PC);
	for (int32 I = 0; I < DrawnFaces.Faces.Num(); ++I)
	{
		const FPartyFace& Face = DrawnFaces.Faces[I];
		AActor* Actor = Face.Body.Get();
		if (!Actor) continue;
		ei::unitview::Record Local;
		const ei::unitview::Record* View = nullptr;
		AEIPortraits* Figure = Stage;
		if (Peer) View = Peer->HUDView(int64(Face.Unit));
		else if (const AEIUnit* U = Cast<AEIUnit>(Actor))
		{
			Local = EIUnitView::ReadLocalPortrait(*U);
			View = &Local;
			if (!U->Figure) Figure = nullptr;
		}
		if (!View) continue;
		const ei::hud::Rect Cell = DrawnFaces.Cells[size_t(I)];
		CoopTutorialFaceCue += FVector2D(L.x(Cell.x), L.y(Cell.y));
		CoopTutorialFaceCue += FVector2D(L.x(Cell.x + Cell.w), L.y(Cell.y + Cell.h));
		if (Face.bOwn) ++FaceOwn;
		DrawPartyFaceCell(*PC, Figure, Actor, *View, L, Cell, Face.bOwn, Selected.Contains(Face.Unit), Actor == Followed, Parts);
		Shown.Add(Actor);
	}
	DrawTris(Parts);
	if (Stage) Stage->RetainViews(Shown);
}

unsigned AEIHUD::BeltMask() const
{
	unsigned Mask = 0;
	for (int32 I = 0; I < BeltItems.Num(); ++I)
	{
		Mask |= BeltItems[I].IsEmpty() ? 0u : 1u << I;
	}
	return Mask;
}

void AEIHUD::WeaponTipAt(int32 Hover, float MX, float Scale)
{
	// _get_tooltip: the name, Damage min-max, Actions and Range (texts.res "string infoitem_15 / 20 / 10").
	WeaponTip.Reset();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (Hover < 0 || Hover >= WeaponItems.Num() || !Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	const std::string Id = TCHAR_TO_UTF8(*WeaponItems[Hover]);
	const ei::hud::WeaponInfo Info = ei::hud::weaponInfo(*Data->Game().db, Id);
	auto Txt = [Data](int32 N) { return Data->TextLine(FString::Printf(TEXT("string infoitem_%d"), N)).TrimStartAndEnd(); };
	TArray<FString> Lines = {UTF8_TO_TCHAR(ei::play::itemTitle(Data->Game(), Id).c_str()),
		FString::Printf(TEXT("%s %d-%d"), *Txt(15), int32(Info.damageMin), int32(Info.damageMax))};
	if (Info.actions >= 0.0f)
	{
		Lines.Add(FString::Printf(TEXT("%s %d"), *Txt(20), FMath::RoundToInt(Info.actions)));
	}
	if (Info.range > 0.0f)
	{
		Lines.Add(FString::Printf(TEXT("%s %.1f"), *Txt(10), Info.range));
	}
	WeaponTip = FString::Join(Lines, TEXT("\n"));
	// Over the raised active weapon (a quarter cell above the bar).
	TipLines = Lines;
	TipX = MX;
	TipBottom = Canvas->ClipY - DialSize * 1.5f - 6.0f * Scale;
}

void AEIHUD::FillBeltItems(const TArray<FString>& Quick, bool bOwnHero)
{
	BeltItems.Init(FString(), ei::hud::BeltSlotCount);
	for (int32 I = 0; I < FMath::Min(Quick.Num(), 4); ++I)
	{
		BeltItems[I] = Quick[I];
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>();
	if (!GS || !Data || !Data->IsOpen() || !Data->Game().db) return;
	// The bag in the order received (a TMap keeps its insertion order until an item is removed).
	std::vector<std::string> Quest;
	for (const TPair<FString, int32>& Item : GS->Bag)
		if (Item.Value > 0 && ei::play::itemKind(*Data->Game().db, TCHAR_TO_UTF8(*Item.Key)) == "quest")
			Quest.push_back(TCHAR_TO_UTF8(*Item.Key));
	const auto Row = ei::hud::beltQuestItems(Quest, bOwnHero);
	for (int32 I = 0; I < int32(Row.size()); ++I)
		BeltItems[4 + I] = UTF8_TO_TCHAR(Row[I].c_str());
}

void AEIHUD::BeltTipAt(int32 Hover, float MX, float Scale)
{
	// _get_tooltip: a potion's or a spell item's rows with its bound key (a wand's charge), a quest item's
	// name and "Inspect".
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (Hover < 0 || Hover >= BeltItems.Num() || !Data || !Data->IsOpen() || !Data->Game().db) return;
	const std::string Item = TCHAR_TO_UTF8(*BeltItems[Hover]);
	const std::string Title = ei::play::itemTitle(Data->Game(), Item);
	if (Hover >= 4)
	{
		BeltTip = UTF8_TO_TCHAR(Title.c_str()) + FString(TEXT("\n")) + EIText::T(TEXT("Inspect"));
	}
	else
	{
		const ei::GameData& G = Data->Game();
		const ei::shops::TextFn Text = [&G](const std::string& Key) { return G.text(Key); };
		BeltTip = TipWithKey(UTF8_TO_TCHAR(ei::shops::beltTooltip(*G.db, Text, Title, Item).c_str()),
			*FString::Printf(TEXT("item%d"), Hover + 1));
	}
	BeltTip.ParseIntoArray(TipLines, TEXT("\n"), false);
	TipX = MX;
	TipBottom = Canvas->ClipY - DialSize * 1.25f - 6.0f * Scale;
}


int32 AEIHUD::SpellTexture(UEIGameDataSubsystem& Data, const FString& Spell)
{
	const ei::Database* Db = Data.Game().db.get();
	if (!Db) return -1;
	const uint64 Mods = EIMods::MountRevision();
	const FString Campaign = Data.CampaignId();
	if (SpellTexturesDb != Db || SpellTexturesMods != Mods || SpellTexturesCampaign != Campaign)
	{
		SpellTextures.Reset();
		SpellTexturesDb = Db;
		SpellTexturesMods = Mods;
		SpellTexturesCampaign = Campaign;
	}
	if (const int32* Known = SpellTextures.Find(Spell)) return *Known;
	++SpellTextureParses;
	const ei::spells::Spell P = ei::spells::parse(*Db, TCHAR_TO_UTF8(*Spell));
	return SpellTextures.Add(Spell, P.proto ? int32(ei::Database::number(*P.proto, "texture_type", -1.0f)) : -1);
}

UTexture2D* AEIHUD::SpellIcon(int32 Texture, bool bGlow)
{
	TMap<int32, TObjectPtr<UTexture2D>>& Cache = bGlow ? SpellGlowIcons : SpellIcons;
	if (const TObjectPtr<UTexture2D>* Found = Cache.Find(Texture))
	{
		return Found->Get();
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	ei::Image Image = Data && Data->IsOpen() && Texture >= 0 ? Data->Game().loadImage(TCHAR_TO_UTF8(*FString::Printf(TEXT("spell%04d"), Texture))) : ei::Image();
	if (bGlow)
	{
		// The glow pass: 0x40 x the picture's alpha, added (an sRGB value, as
		// the canvas blends display values).
		for (std::vector<uint8_t>& Mip : Image.mips)
		{
			for (size_t I = 0; I + 3 < Mip.size(); I += 4)
			{
				const uint8_t V = uint8_t((64 * int(Mip[I + 3]) + 127) / 255);
				Mip[I] = Mip[I + 1] = Mip[I + 2] = V;
				Mip[I + 3] = 255;
			}
		}
	}
	UTexture2D* Made = Image.valid() ? EIUnreal::MakeTexture(Image, true, true) : nullptr;
	Cache.Add(Texture, Made);
	return Made;
}

UTexture2D* AEIHUD::RuneIcon(int32 Index, FVector2D& UV0, FVector2D& UV1)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!bRuneAtlasTried && Data && Data->IsOpen())
	{
		bRuneAtlasTried = true;
		const ei::Image Atlas = Data->Game().loadImage("modifiers2");
		RuneAtlas = Atlas.valid() ? EIUnreal::MakeTexture(Atlas, true, true) : nullptr;
		RuneAtlasSize = FVector2D(Atlas.width, Atlas.height);
	}
	// The atlas's rows top down as the remake's flipped icon shows them.
	const ei::hud::Rect G = ei::hud::runeGlyph(Index, float(RuneAtlasSize.X));
	if (RuneAtlas && G.w > 0.0f)
	{
		UV0 = FVector2D(G.x / RuneAtlasSize.X, 1.0 - G.y / RuneAtlasSize.Y);
		UV1 = FVector2D((G.x + G.w) / RuneAtlasSize.X, 1.0 - (G.y + G.h) / RuneAtlasSize.Y);
		return RuneAtlas;
	}
	UV0 = FVector2D(0.0f, 1.0f);
	UV1 = FVector2D(1.0f, 0.0f);
	if (Index < 0)
	{
		return nullptr;
	}
	if (const TObjectPtr<UTexture2D>* Found = RuneIcons.Find(Index))
	{
		return Found->Get();
	}
	const ei::Image Image = Data && Data->IsOpen() ? Data->Game().loadImage(TCHAR_TO_UTF8(*FString::Printf(TEXT("modifier%04d"), Index))) : ei::Image();
	UTexture2D* Made = Image.valid() ? EIUnreal::MakeTexture(Image, true, true) : nullptr;
	RuneIcons.Add(Index, Made);
	return Made;
}

bool AEIHUD::SpellCellPicked(const AEICampaignViewController* Seat, const FString& Spell)
{
	// spell_slots.gd: a cell is picked when game.pending_spell == code, and a picked belt item's key ("belt<uid>:...")
	// equals no spell code. The seat's SeatArmedSpell is that rule on both seats (PAR-390fbb4: the host had read its
	// raw PendingSpell, which an armed wand or potion also sets, so the hero's cell of the same spell lit up).
	return Seat && !Spell.IsEmpty() && Seat->SeatArmedSpell() == Spell;
}

void AEIHUD::DrawSpells(APlayerController* Controller, float Scale)
{
	SpellCells.Reset();
	SpellShortcutLabels.Reset();
	SpellTiles = SpellGlows = SpellDimmed = SpellRunes = 0;
	SpellTip.Reset();
	const auto* Seat = Cast<AEICampaignViewController>(Controller);
	auto* Data = UEIGameDataSubsystem::Get(this);
	if (!Seat || !Data || !Data->IsOpen() || !Data->Game().db) return;
	// The same leader and slots as a spell key, including on the local co-op seat.
	const auto Slots = Seat->FieldSpells(Seat->FieldDirectLeader());
	const int32 N = Slots.Num();
	if (!N) return;
	const bool bShowShortcuts = Seat->FieldDirectView() && FSlateApplication::IsInitialized();
	if (bShowShortcuts)
	{
		SpellShortcutLabels.SetNum(N);
	}
	for (int32 I = 0; I < N; ++I)
	{
		const FString& Spell = SpellCells.Add_GetRef(Slots.Code(I));
		const bool bUsable = Slots.Usable(I);
		const bool bPicked = SpellCellPicked(Seat, Spell);
		const int32 Texture = SpellTexture(*Data, Spell);
		const ei::hud::Rect R = ei::hud::spellCell(I, N, Canvas->ClipX, Canvas->ClipY, bPicked);
		UTexture2D* Icon = SpellIcon(Texture, false);
		if (!Icon)
		{
			continue;
		}
		// Godot's modulate multiplies the sRGB colour: 0.4 is an sRGB grey.
		const FLinearColor Tint = bUsable ? FLinearColor::White : FLinearColor(FColor(102, 102, 102, 255));
		FCanvasTileItem Tile(FVector2D(R.x, R.y), Icon->GetResource(), FVector2D(R.w, R.h), FVector2D(0.0f, 1.0f), FVector2D(1.0f, 0.0f), Tint);
		Tile.BlendMode = SE_BLEND_Translucent;
		DrawUiItem(Tile);
		++SpellTiles;
		SpellDimmed += bUsable ? 0 : 1;
		// GitHub #239: the original's spell column draws no runes; only its camp slots do (ei::hud::campRuneRects).
		if (bPicked && bUsable)
		{
			if (UTexture2D* Glow = SpellIcon(Texture, true))
			{
				FCanvasTileItem Add(FVector2D(R.x, R.y), Glow->GetResource(), FVector2D(R.w, R.h), FVector2D(0.0f, 1.0f), FVector2D(1.0f, 0.0f), FLinearColor::White);
				Add.BlendMode = SE_BLEND_Additive;
				DrawUiItem(Add);
				++SpellGlows;
			}
		}
		if (bShowShortcuts)
		{
			const FString Label = HudBindingLabel(FString::Printf(TEXT("spell%d"), I + 1));
			if (!Label.IsEmpty())
			{
				// Keep the label beside the cell so both rune layouts remain visible.
				const FSlateFontInfo Font = EIUIFont::Info(FMath::Max(9, FMath::RoundToInt(R.h * 0.30f)));
				const FVector2D Size = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Label, Font);
				const float Pad = FMath::Max(2.0f, R.h * 0.05f);
				const float Width = float(Size.X) + 2.0f * Pad;
				const float X = R.x - Pad - Width;
				DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f), X, R.y, Width, float(Size.Y) + 2.0f * Pad);
				AddPanelText(Label, EIUIFont::TextColor, FVector2f(X + Pad, R.y + Pad), Font, 0.0f);
				SpellShortcutLabels[I] = Label;
			}
		}
	}
	// _get_tooltip: the spell's title, and for one the hero cannot use why not.
	float MX, MY;
	const bool bPointer = Seat->FieldPointerAt(MX, MY);
	const int32 Hover = bPointer ? ei::hud::spellCellAt(MX, MY, N, Canvas->ClipX, Canvas->ClipY) : -1;
	if (Hover >= 0)
	{
		// The spell's rows with its key (BeltStrip.spell_rows, GameData.tip_key).
		const ei::GameData& G = Data->Game();
		const ei::shops::TextFn Text = [&G](const std::string& Key) { return G.text(Key); };
		const std::string Spell = TCHAR_TO_UTF8(*SpellCells[Hover]);
		SpellTip = TipWithKey(UTF8_TO_TCHAR(ei::shops::spellRows(*G.db, Text, ei::spells::title(G, Spell), Spell).c_str()),
			*FString::Printf(TEXT("spell%d"), Hover + 1));
		SpellTip.ParseIntoArray(TipLines, TEXT("\n"), false);
		if (!Slots.Usable(Hover))
		{
			TipLines.Add(EIText::T(TEXT("Spell requirements are not met.")));
			SpellTip += TEXT("\n") + TipLines.Last();
		}
		TipX = MX;
		TipBottom = ei::hud::spellCell(Hover, N, Canvas->ClipX, Canvas->ClipY).y - 4.0f * Scale;
	}
}

void AEIHUD::DrawTip(UFont* Font, float Scale)
{
	// GameData.TipLayer: at the pointer, in the interface font, wrapped as on every other screen.
	float MX = 0.0f, MY = 0.0f;
	if (const auto* PC = Cast<AEICampaignViewController>(PlayerOwner))
		PC->FieldPointerAt(MX, MY);
	ShowPanelTip(FString::Join(TipLines, TEXT("\n")), FVector2f(MX, MY), FVector2f(Canvas->ClipX, Canvas->ClipY));
}

bool AEIHUD::TipDelayElapsed()
{
	// TipLayer delay is measured from the last press or change of hover text.
	const double TipNow = GetWorld()->GetRealTimeSeconds();
	if (EITip::LastPressTime() > TipPressSeen)
	{
		TipPressSeen = EITip::LastPressTime();
		TipSince = TipNow;
		TipAnchored.Reset();
	}
	if (TipLines != TipShown)
	{
		TipShown = TipLines;
		TipSince = TipNow;
	}
	if (TipLines.IsEmpty()) TipAnchored.Reset();
	return !TipLines.IsEmpty() && TipNow - TipSince >= double(EIOptions::Get("tooltip_time")) * 0.25;
}

bool AEIHUD::ClickJournal(float X, float Y)
{
	if (bJournal && JournalClose.bIsValid && JournalClose.IsInside(FVector2D(X, Y)))
	{
		SetJournal(false);
		return true;
	}
	if (bJournal)
	{
		for (const FJournalLink& Link : JournalLinks)
		{
			if (Link.Box.IsInside(FVector2D(X, Y)))
			{
				if (SEIWiki* Wiki = EIWiki::Panel(GetWorld()))
				{
					Wiki->Open(Link.Key);
					return true;
				}
			}
		}
	}
	// The scroll bar: the track pages, the thumb is taken for a drag (DrawJournal follows it).
	if (bJournal && JournalTrack.bIsValid && JournalTrack.IsInside(FVector2D(X, Y)))
	{
		const float At = Y - JournalTrackTop;
		bJournalThumbDrag = At >= JournalThumbTop && At <= JournalThumbTop + JournalThumbHeight;
		JournalThumbGrab = At - JournalThumbTop;
		JournalFirst = ei::play::scrollTrackPress(At, JournalFirst, JournalTotal, JournalVisible, JournalTrackHeight, JournalThumbMin);
		return true;
	}
	// JournalPanel is a PanelContainer: a click on it goes no further; elsewhere the field plays on
	// (GameHUD.blocks_input does not list the journal). Both seats.
	return bJournal && JournalPanel.bIsValid && JournalPanel.IsInside(FVector2D(X, Y));
}

bool AEIHUD::ClickHud(float X, float Y)
{
	auto* PC = Cast<AEICampaignViewController>(PlayerOwner);
	if (!PC) return false;
	int32 W = 0, H = 0;
	PC->GetViewportSize(W, H);
	FFieldClickSeat Click;
	Click.Seat = PC;
	if (auto* Coop = Cast<AEICoopPlayerController>(PC))
	{
		Coop->RefreshHUD();
		Click.bCampaign = EICoopGuest::IsGuest(Coop);
	}
	Click.bPanelDetails = PC->HUDPanelDetailsSupported();
	return ClickFieldHud(Click, X, Y, float(W), float(H));
}

bool AEIHUD::ClickFieldHud(const FFieldClickSeat& Click, float X, float Y, float W, float H)
{
	if (!Click.Seat || W <= 0 || H <= 0) return false;
	if (Click.bCampaign && (IsGuideUp() || ClickJournal(X, Y))) return true;
	// The tutorial card's buttons, under the seat's own usable rule (tutorial_panel.gd _usable, CL-369).
	if (Click.bCampaign && Click.Seat->FieldTutorialUsable() && ClickTutorial(X, Y)) return true;
	if (!FieldWidgetsVisible()) return false;  // the village screen has no field widgets to press
	if (ClickActionStrip(X, Y, H / 600.0f)) return true;
	// The minimap (top right) takes every press on its panel.
	if (ClickMinimap(X, Y, W, H)) return true;
	// The unit panel (top left): its tabs, a detail tab only where the seat has the details, and its body.
	const ei::hud::PanelTab Tab = ei::hud::panelTabAtScreen(Panel, X, Y, W, H);
	if (Tab != ei::hud::PanelTab::None)
	{
		const bool bDetails = Tab == ei::hud::PanelTab::Attributes || Tab == ei::hud::PanelTab::Effects;
		if (!bDetails || Click.bPanelDetails) ClickPanel(X, Y, W, H);
		return true;
	}
	if (ei::hud::panelHasScreen(Panel, X, Y, W, H)) return true;
	// MessageLog._has_point: its buttons and scroll bar only; a click on the text reaches the field.
	if (Click.bCampaign && CanShowFieldLog(Click.Seat) && ClickLog(X, Y, W, H)) return true;
	// PartyFaces._gui_input (FieldFaceClick, CL-335): a face that did nothing lets the click go on.
	const FPartyFace Face = FieldFaceAt(*Click.Seat, X, Y, W, H);
	if (Face.Unit)
	{
		const uint64 Unit = Face.Unit;
		AActor* Body = Face.Body.Get();
		const bool bOwn = Face.bOwn;
		const EIFaceClick Did = Click.Seat->FieldFaceClick(Unit, Body, bOwn, Click.Seat->FieldShiftHeld());
		if (Did != EIFaceClick::None)
		{
			if (Did == EIFaceClick::Follow) ++FaceFollows;
			++FaceClicks;
			return true;
		}
	}
	// The spell column (FieldSpellCellClick, CL-335).
	const int32 SpellAt = ei::hud::spellCellAt(X, Y, SpellCells.Num(), W, H);
	if (SpellAt >= 0)
	{
		Click.Seat->FieldSpellCellClick(SpellAt);
		++SpellCellClicks;
		return true;
	}
	// The weapon bar and the belt (ONE-gear), then the dials.
	if (!Click.bCampaign) return false;
	if (ClickGearAt(Click.Seat, X, Y, W, H)) return true;
	return ClickFieldDial(X, Y, W, H);
}

bool AEIHUD::ClickFieldDial(float X, float Y, float W, float H)
{
    // GameHUD's dials on either seat: the shared field flows, each seat's primitives behind them (ONE-dial).
    auto* Seat = Cast<AEICampaignViewController>(PlayerOwner);
    if (!Seat || DialSize <= 0) return false;
    const float Scale = DialSize / ei::hud::DialR;
    const int32 Move = ei::hud::dialHit(ei::hud::DialKind::Move, X, Y - H, Scale);
    const int32 Clock = ei::hud::dialHit(ei::hud::DialKind::Clock, X - W, Y - H, Scale);
    if (Move >= -1)
    {
        Move == -1 ? Seat->FieldToggleAggression() : Seat->FieldSetGait(Move);
    }
    else if (Clock == -1)
    {
        Seat->SeatOpenQuests();
    }
    else if (Clock >= 0)
    {
        Seat->FieldClock(Clock);
    }
    else return false;
    ++DialClicks;
    return true;
}

FString AEIHUD::LogButtonTip(ei::hud::LogButton B, const FString& Tip) const
{
	// Before (AUD-1beaee0): the original defaults L and K whatever the binding. An unbound action names none.
	const TCHAR* Action = B == ei::hud::LogButton::Messages ? TEXT("w_text1") : B == ei::hud::LogButton::Items ? TEXT("w_text2") : nullptr;
	return Action ? TipWithKey(Tip, Action) : Tip;
}

FString AEIHUD::TipWithKey(const FString& Tip, const TCHAR* Action) const
{
	if (Tip.IsEmpty())
	{
		return Tip;
	}
	const FString Key = HudBindingLabel(Action);
	if (Key.IsEmpty())
	{
		return Tip;
	}
	int32 Break = INDEX_NONE;
	return Tip.FindChar(TEXT('\n'), Break) ? Tip.Left(Break) + FString::Printf(TEXT("  ( %s )"), *Key) + Tip.Mid(Break)
		: Tip + FString::Printf(TEXT("  ( %s )"), *Key);
}

FString AEIHUD::PanelTabTip(ei::hud::PanelTab Tab) const
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (Tab == ei::hud::PanelTab::None || !Data || !Data->IsOpen()) return FString();
	static const TCHAR* Keys[5] = {nullptr, TEXT("w_info1"), TEXT("w_info2"), TEXT("w_info3"), TEXT("w_info4")};
	const FString Tip = Data->TipText(FString::Printf(TEXT("tip %d"), ei::hud::panelTipId(Tab)));
	const TCHAR* Key = Keys[int32(Tab)];
	return Key ? TipWithKey(Tip, Key) : Tip;
}

void AEIHUD::DrawTargetingLine(APlayerController* Controller)
{
	// GameHUD._target_label: while a spell, a belt item, Follow or Use/Steal waits for its target.
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	TargetingLine.Reset();
	if (!Data || !Data->IsOpen() || !FSlateApplication::IsInitialized())
	{
		return;
	}
	const auto* Field = Cast<AEICampaignViewController>(Controller);
	if (!Field) return;
	const FString Belt = Field->SeatBeltChoice().Item;
	const FString Spell = Field->SeatArmedSpell();
	FString Title;
	if (Field->StripFollowOn())
	{
		Title = Data->TipText(TEXT("tip 10510")).TrimStartAndEnd();
	}
	else if (Field->StripScienceOn())
	{
		FString Rest;
		Data->TextLine(TEXT("perk science")).Split(TEXT("\n"), &Title, &Rest);
		Title = Title.IsEmpty() ? Data->TextLine(TEXT("perk science")) : Title;
		Title.TrimStartAndEndInline();
	}
	else if (!Belt.IsEmpty())
	{
		// Game.begin_belt names the item; a picked item's spell waits in PendingSpell too.
		Title = UTF8_TO_TCHAR(ei::play::itemTitle(Data->Game(), TCHAR_TO_UTF8(*Belt)).c_str());
	}
	else if (!Spell.IsEmpty())
	{
		Title = UTF8_TO_TCHAR(ei::spells::title(Data->Game(), TCHAR_TO_UTF8(*Spell)).c_str());
	}
	if (Title.IsEmpty())
	{
		return;
	}
	TargetingLine = EIText::T(TEXT("Cast %s: click a target (right click cancels)")).Replace(TEXT("%s"), *Title);
	// The theme's plain sans at its fixed size with a black outline, centred under the top bars.
	FSlateFontInfo Line = HudFont(1.0f);
	Line.Size = 12.0f;  // 16 px
	Line.OutlineSettings.OutlineSize = 2;
	Line.OutlineSettings.OutlineColor = FLinearColor::Black;
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	TArray<FString> Lines;
	TargetingLine.ParseIntoArray(Lines, TEXT("\n"), false);
	float Y = DialSize * 104.0f / 80.0f;
	const FLinearColor Colour = FLinearColor::White;
	for (const FString& L : Lines)
	{
		const FVector2D Size = Measure->Measure(L, Line);
		AddPanelText(L, Colour, FVector2f((Canvas->ClipX - float(Size.X)) * 0.5f, Y), Line, 0.0f);
		Y += float(Size.Y);
	}
}

// NotifyLine HOLD and FADE: seconds the save notice stands, then fades.
static constexpr double NotifyHold = 1.2, NotifyFade = 0.4;

void AEIHUD::NotifyLine(const APlayerController* PC, const TCHAR* Key, const TCHAR* Fallback)
{
	AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	if (!Hud) return;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(PC);
	const FString Line = Data && Data->IsOpen() ? Data->TextLine(Key) : FString();
	if (!Line.IsEmpty()) Hud->Notify(Line);
	else if (Fallback) Hud->Notify(EIText::T(Fallback));
}

void AEIHUD::Notify(const FString& Text)
{
	NotifyText = Text.TrimStartAndEnd();
	NotifyAt = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	++Notifies;
}

void AEIHUD::DrawNotify()
{
	if (NotifyText.IsEmpty() || NotifyAt < 0.0 || !Canvas || !FSlateApplication::IsInitialized())
	{
		return;
	}
	const double Left = NotifyHold + NotifyFade - (GetWorld()->GetRealTimeSeconds() - NotifyAt);
	if (Left <= 0.0)
	{
		return;
	}
	const ei::talk::Frame F = ei::talk::fitFrame(Canvas->ClipX, Canvas->ClipY);
	const FSlateFontInfo Font = EIUIFont::Info(ei::camp::fontPx(2, F.k));
	const FVector2D Size = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(NotifyText, Font);
	const FLinearColor Green(FColor(0x00, 0xff, 0x00, uint8(255.0 * FMath::Clamp(Left / NotifyFade, 0.0, 1.0))));
	AddPanelText(NotifyText, Green, FVector2f(F.x(400.0f) - float(Size.X) * 0.5f, F.y(300.0f) - float(Size.Y) * 0.5f), Font, 0.0f);
	++NotifyFrames;
}

uint64 AEIHUD::FieldFaceKeyAt(AEICampaignViewController& Seat, float X, float Y, float W, float H) const
{
	return FieldFaceAt(Seat, X, Y, W, H).Unit;
}

AEIUnit* AEIHUD::FaceUnitAt(float X, float Y) const
{
	const APlayerController* PC = PlayerOwner;
	int32 W = 0, H = 0;
	if (PC)
	{
		PC->GetViewportSize(W, H);
	}
	return FaceUnitAt(X, Y, float(W), float(H));
}

AEIUnit* AEIHUD::FaceUnitAt(float X, float Y, float W, float H) const
{
	auto* Seat = Cast<AEICampaignViewController>(PlayerOwner);
	return Seat ? Cast<AEIUnit>(FieldFaceAt(*Seat, X, Y, W, H).Body.Get()) : nullptr;
}

void AEIHUD::WheelJournal(int32 Clicks)
{
	ScrollJournal(-Clicks * ei::play::JournalWheelLines);
}

void AEIHUD::ScrollJournal(int32 Lines)
{
	JournalFirst = ei::play::journalScroll(JournalFirst + Lines, JournalTotal, JournalVisible);
}

bool AEIHUD::FieldWidgetsVisible(const AEICampaignViewController* Requester) const
{
	// Before the first paint, the caller already knows the party whose faces
	// it needs. Never reuse a strip attached to another local player.
	if (Requester && PlayerOwner && PlayerOwner != Requester) return false;
	const auto* Seat = Requester ? Requester : Cast<AEICampaignViewController>(PlayerOwner);
	return Seat && !Seat->SeatVillage();
}

void AEIHUD::DrawHUD()
{
	Super::DrawHUD();
	if (auto Coop = Cast<AEICoopPlayerController>(PlayerOwner); Coop && Canvas) { DrawCoopHUD(Coop); return; }
	AEIPlayerController* PC = Cast<AEIPlayerController>(PlayerOwner);
	if (!PC || !Canvas)
	{
		return;
	}
	FFieldFrameSeat Frame;
	Frame.Seat = PC;
	Frame.Numbers = [this, PC] { DrawFlyingNumbers(PC); };
	Frame.MapFeed = [this, PC](const FVector& At, std::vector<ei::hud::MapUnit>& Units, std::vector<ei::Vec2>& Quest, std::vector<ei::Vec2>& Bodies)
	{
		ReadMapUnits(PC, At, Units, Quest, Bodies);
	};
	DrawFieldFrame(Frame);
}

void AEIHUD::DrawFieldFrame(const FFieldFrameSeat& Frame)
{
	AEICampaignViewController* PC = Frame.Seat;
	LoadAtlas();
	float MX = 0.0f, MY = 0.0f;
	const bool bPointer = PC->FieldPointerAt(MX, MY);
	const float Scale = FMath::Max(1.0f, Canvas->ClipY / 1080.0f);
	UFont* Font = GEngine ? GEngine->GetMediumFont() : nullptr;
	// Reticle._draw: a direct view, usable, no pointer, by the seats' one guide frame (CL-430).
	const FEIControlGuideFrame& GuideFrame = PC->FieldControlGuide();
	bControlReticleDrawn = Frame.bCampaign && ei::controlguide::presentation(GuideFrame.Context).reticle;  // drawn after the panel text begins
	TipLines.Reset();
	bTipBelow = false;
	FVector2D BoxA, BoxB;
	if (PC->SelectionBox(BoxA, BoxB)) DrawSelectionFrame(BoxA, BoxB);
	if (Frame.bCampaign) DrawEnemyBars(PC);
	if (Frame.Numbers) Frame.Numbers();
	// GameHUD._field: the village ("brief" zone) screen builds none of the field screen's widgets. The unit panel
	// (top left) replaces the selection's text line; its tab tip is its own (DrawPanel, CL-514).
	const bool bFieldScreen = FieldWidgetsVisible();
	if (bFieldScreen)
	{
		DrawUnitPanel(PC);
	}
	else
	{
		PanelTip.Reset();
		BeginPanelText();
	}
	DrawReviveOverlay(PC);
	DrawPadMarker(PC);
	DrawPadWorldLabels(PC);
	if (bControlReticleDrawn)
	{
		DrawDirectReticle(GuideFrame);  // its status line is panel text, which BeginPanelText clears
	}
	if (bFieldScreen)
	{
		DrawFaces(PC);
		if (Frame.bCampaign)
		{
			DrawDials(PC, bPointer, MX, MY, Scale);
			if (CanShowFieldLog(PC)) DrawLog(PC, Scale);
			else HideLog();
			if (Frame.MapFeed) PaintMinimap(PC, PC->SeatCamera(), Frame.MapFeed, bPointer, MX, MY, Scale);
		}
		DrawGear(*PC, bPointer, MX, MY, Scale);
		DrawSpells(PC, Scale);
	}
	else
	{
		if (LogText.IsValid()) LogText->bShown = false;
		StripShown = 0;
		if (AEIPortraits* Stage = AEIPortraits::Find(GetWorld()))
		{
			Stage->RetainViews({});
			Stage->ReleasePanelFigure();
		}
	}
	if (Frame.bCampaign)
	{
		if (bJournal)
		{
			DrawJournal(Font, Scale);
		}
		// Paused shows no text line: the clock dial's pause pointer blinks (Game.set_speed, HudDial).
		DrawControlGuide(GuideFrame);
		// The strip, the village name, the targeting line and the strip's tip: the menus' one rule (CL-368).
		DrawUnderMenus(PC, bFieldScreen, Scale);
		// The tutorial card: tutorial_panel.gd _usable, the one rule of every seat (ONE-d00bcce, CL-369): own living
		// units, not a village, no aim wheel, nothing over the field and none of the seat's covering screens.
		TickTutorial(UEIGameEngine::ShownFrameSeconds(), PC->FieldTutorialUsable());
		DrawTutorial(Scale, Frame.TutorialFaceCue);
		DrawNotify();
	}
	// Every tip waits for the delay; the lever's sits below the pointer.
	DrawFieldTip(Font, Scale, MX, MY, [&](TArray<FString>& Lines)
		{ return Frame.bCampaign && bPointer && PC->FieldLeverTip(MX, MY, Lines); });
}

void AEIHUD::DrawUnderMenus(AEICampaignViewController* PC, bool bField, float Scale)
{
	// Not under the menus' frozen frames (the Esc menu and its screens, the objectives screen, the travel map): their
	// captured frame keeps the field as it was. GameHUD._open_menu takes that frame on every peer, and the route map
	// hides the HUD under its objectives on every peer (travel_map.gd open_objectives), so this is every seat's rule
	// (CL-368); a seat says only which of its screens are up (SeatMenusOver).
	if (!PC || PC->SeatMenusOver())
	{
		StripShown = 0;
		TargetingLine.Reset();
		VillageNameShown.Reset();
		return;
	}
	if (bField)
	{
		DrawActionStrip(PC, Scale);
	}
	DrawVillageName(PC);
	DrawTargetingLine(PC);
	if (bField && TipLines.IsEmpty())
	{
		ActionStripTip(PC);
	}
}

void AEIHUD::DrawFieldTip(UFont* Font, float Scale, float MX, float MY, TFunctionRef<bool(TArray<FString>&)> LeverTip)
{
	if (TipLines.IsEmpty() && LeverTip(TipLines))
	{
		TipX = MX;
		TipBottom = MY + 24.0f * Scale;
		bTipBelow = true;
	}
	if (TipDelayElapsed()) DrawTip(Font, Scale);
}

void AEIHUD::ExamineUnit(AEIUnit* Unit)
{
	if (auto* Seat = Cast<AEICampaignViewController>(PlayerOwner))
	{
		if (Unit) Seat->InspectHUD(int64(AEIPlayerController::KeyOf(Unit)));
		else Seat->ClearInspectHUD();
	}
}

AEIUnit* AEIHUD::ExaminedUnit() const
{
	auto* Seat = Cast<AEICampaignViewController>(PlayerOwner);
	return Seat && Seat->FieldExaminingUnit() ? Cast<AEIUnit>(Seat->ExaminedBody.Get()) : nullptr;
}

void AEIHUD::DrawSelectionFrame(const FVector2D& A,const FVector2D& B)
{
    const float Scale=FMath::Max(1.f,Canvas->ClipY/1080.f);
		const FVector2D Min(FMath::Min(A.X, B.X), FMath::Min(A.Y, B.Y)), Max(FMath::Max(A.X, B.X), FMath::Max(A.Y, B.Y));
		DrawRect(FLinearColor(0.9f, 0.8f, 0.3f, 0.15f), Min.X, Min.Y, Max.X - Min.X, Max.Y - Min.Y);
		const FLinearColor Edge(0.95f, 0.85f, 0.35f, 0.9f);
		DrawLine(Min.X, Min.Y, Max.X, Min.Y, Edge, Scale);
		DrawLine(Max.X, Min.Y, Max.X, Max.Y, Edge, Scale);
		DrawLine(Max.X, Max.Y, Min.X, Max.Y, Edge, Scale);
		DrawLine(Min.X, Max.Y, Min.X, Min.Y, Edge, Scale);
}
