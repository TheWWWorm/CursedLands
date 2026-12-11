// The tutorial hint card (ui/tutorial_panel.gd TutorialPanel,
// game/tutorial_guide.gd, game/tutorial_progress.gd): the shared layout and
// Slate paint, the HUD's card and the screens' hints.
#include "EITutorial.h"

#include "EIAudioSubsystem.h"
#include "EIGuide.h"
#include "EIWiki.h"
#include "EICameraPawn.h"
#include "EICoopSessionPlayerController.h"
#include "EIFormats_spells.h"
#include "EIFormats_tutorial_cue.h"
#include "EIFormats_tutorialbook.h"
#include "EIFormats_unit_view.h"
#include "EIGameData.h"
#include "EIGamepadSubsystem.h"
#include "EITouchActions.h"
#include "EIFormats_gamepad.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIUnitAI.h"
#include "EngineUtils.h"
#include "EIHUD.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "EIUnit.h"  // EIHUD.h's inline TWeakObjectPtr<AEIUnit> uses
#include "Engine/Canvas.h"
#include "Engine/GameViewportClient.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SLeafWidget.h"

namespace
{
// TutorialProgress.FILE: the learning history beside the player's options file
// (<options name>-tutorial.cfg), local, never in a save.
FString TutorialPath()
{
	const FString Options = EIOptions::Path();
	return FPaths::Combine(FPaths::GetPath(Options), FPaths::GetBaseFilename(Options) + TEXT("-tutorial.cfg"));
}

struct FTutorialStore
{
	bool bLoaded = false;
	ei::tutorial::Progress Progress;
	std::string Saved;
};

FTutorialStore& TutorialStore()
{
	static FTutorialStore S;
	if (!S.bLoaded)
	{
		S.bLoaded = true;
		FString Text;
		if (FFileHelper::LoadFileToString(Text, *TutorialPath()))
		{
			S.Progress = ei::tutorial::parseProgress(TCHAR_TO_UTF8(*Text));
		}
		S.Saved = ei::tutorial::serializeProgress(S.Progress);
	}
	return S;
}

float TutorialWidth(const FString& S, int32 Px)
{
	const TSharedPtr<FSlateFontMeasure> M = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	return M.IsValid() ? float(M->Measure(S, EIUIFont::Info(Px)).X) : float(S.Len() * Px) * 0.5f;
}

// Label.AUTOWRAP_WORD_SMART at Width pixels.
TArray<FString> TutorialWrap(const FString& S, float Width, int32 Px)
{
	TArray<FString> Out;
	TArray<FString> Words;
	S.ParseIntoArray(Words, TEXT(" "), true);
	FString Line;
	for (const FString& W : Words)
	{
		const FString Next = Line.IsEmpty() ? W : Line + TEXT(" ") + W;
		if (!Line.IsEmpty() && TutorialWidth(Next, Px) > Width)
		{
			Out.Add(Line);
			Line = W;
		}
		else
		{
			Line = Next;
		}
	}
	if (!Line.IsEmpty())
	{
		Out.Add(Line);
	}
	return Out;
}
}  // namespace

namespace EITutorial
{
float TextWidth(const FString& S, int32 Px)
{
	return TutorialWidth(S, Px);
}

TArray<FString> WrapText(const FString& S, float Width, int32 Px)
{
	return TutorialWrap(S, Width, Px);
}

void PaintBook(FSlateWindowElementList& Out, const FGeometry& G, int32 Layer, const FBox2f& Square, bool bHover, bool bPlate)
{
	const float Scale = G.Scale;
	const float S = Square.GetSize().X / 60.0f;
	// The button's plate (211b11 e8, the 82734a frame) and the strokes:
	// M30 16 c-7-6-15-6-22-3 v34 c7-3 15-3 22 3 7-6 15-6 22-3 V13 c-7-3-15-3-22 3 v34.
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	if (bPlate)
	{
		FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(Square.GetSize(), FSlateLayoutTransform(1.0f / Scale, Square.Min / Scale)), White,
			ESlateDrawEffect::None, FLinearColor(FColor(0x21, 0x1b, 0x11)).CopyWithNewOpacity(bHover ? 1.0f : float(0xe8) / 255.0f));
	}
	auto P = [&](float X, float Y) { return FVector2f(Square.Min.X + X * S, Square.Min.Y + Y * S) / Scale; };
	auto Curve = [&](TArray<FVector2f>& Pts, FVector2f A, FVector2f B, FVector2f C2, FVector2f D)
	{
		for (int32 I = 1; I <= 12; ++I)
		{
			const float T = float(I) / 12.0f, U = 1.0f - T;
			Pts.Add(A * (U * U * U) + B * (3.0f * U * U * T) + C2 * (3.0f * U * T * T) + D * (T * T * T));
		}
	};
	TArray<FVector2f> Pts = {P(30, 16)};
	Curve(Pts, P(30, 16), P(23, 10), P(15, 10), P(8, 13));
	Pts.Add(P(8, 47));
	Curve(Pts, P(8, 47), P(15, 44), P(23, 44), P(30, 50));
	Curve(Pts, P(30, 50), P(37, 44), P(45, 44), P(52, 47));
	Pts.Add(P(52, 13));
	Curve(Pts, P(52, 13), P(45, 10), P(37, 10), P(30, 16));
	Pts.Add(P(30, 50));
	const FLinearColor Ink = bHover ? FLinearColor(FColor(0xdf, 0xc5, 0x76)) : FLinearColor(FColor(0x8a, 0x69, 0x35));
	FSlateDrawElement::MakeLines(Out, Layer + 1, G.ToPaintGeometry(), Pts, ESlateDrawEffect::None, Ink, true, 2.5f * S / Scale);
}

ei::tutorial::Progress& Progress()
{
	return TutorialStore().Progress;
}

void Save()
{
	FTutorialStore& S = TutorialStore();
	const std::string Now = ei::tutorial::serializeProgress(S.Progress);
	if (Now != S.Saved)
	{
		// A failed write is tried again on the next save (AUD-a5f21b5).
		if (FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(Now.c_str())), *TutorialPath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) S.Saved = Now;
	}
}

bool Available(const UObject* Context, const std::string& Id)
{
	UEIGameDataSubsystem* Data = Context ? UEIGameDataSubsystem::Get(Context) : nullptr;
	std::string Title;
	const bool bPages = Data && Data->IsOpen() && !ei::tutorial::pages(Data->Game().text("tutorial " + Id), Title).empty();
	return ei::tutorial::available(Id, bPages);
}

bool Enabled()
{
	return EIOptions::Get("show_tutorial") != 0;
}

ei::tutorial::Device DeviceFor(const UObject* Context, const FString& HealSpell)
{
	ei::tutorial::Device D;
	UWorld* World = Context ? Context->GetWorld() : nullptr;
	AEICampaignViewController* Seat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr;
	if (Seat)
	{
		if (const ei::enemybars::InputUse* Use = Seat->FieldInputUse()) D.pad = Use->pad;
		D.direct = Seat->FieldDirectView();
	}
	D.touch = SEITouchActions::Enabled();
	if (const UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(Context))
	{
		D.stickLeft = TCHAR_TO_UTF8(*Pad->ButtonLabel("LS"));
		D.stickRight = TCHAR_TO_UTF8(*Pad->ButtonLabel("RS"));
		D.dpadUp = TCHAR_TO_UTF8(*Pad->ButtonLabel("UP"));
		const auto Glyph = [Pad](const char* Action) { return std::string(TCHAR_TO_UTF8(*Pad->Glyph(Action))); };
		D.interact = Glyph("interact");
		D.system = Glyph("system");
		D.actions = Glyph("actions");
		D.gait = Glyph("gait");
		D.context = Glyph("context");
		D.items = Glyph("items");
		D.mod = Glyph("mod");
	}
	const auto Key = [](const TCHAR* Action) { const FString K = AEIPlayerController::OptionKeys(Action); return K.IsEmpty() ? FString(TEXT("?")) : K; };
	D.directKeys = TCHAR_TO_UTF8(*FString::Join(TArray<FString>{Key(TEXT("direct_forward")), Key(TEXT("direct_left")), Key(TEXT("direct_back")), Key(TEXT("direct_right"))}, TEXT(" / ")));
	if (!HealSpell.IsEmpty())
		if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context); Data && Data->IsOpen())
			D.spell = ei::spells::title(Data->Game(), TCHAR_TO_UTF8(*HealSpell));
	return D;
}

FString Say(const std::string& Key, const std::vector<std::pair<std::string, bool>>& Args)
{
	FString Out = EIText::T(UTF8_TO_TCHAR(Key.c_str()));
	int32 From = 0;
	for (const auto& [Value, bKey] : Args)
	{
		const int32 At = Out.Find(TEXT("%s"), ESearchCase::CaseSensitive, ESearchDir::FromStart, From);
		if (At == INDEX_NONE) break;
		const FString Text = bKey ? EIText::T(UTF8_TO_TCHAR(Value.c_str())) : FString(UTF8_TO_TCHAR(Value.c_str()));
		Out = Out.Left(At) + Text + Out.Mid(At + 2);
		From = At + Text.Len();
	}
	return Out;
}

FString HelpLabel(const ei::tutorial::Device& D)
{
	if (D.pad) return UTF8_TO_TCHAR(ei::tutorial::gameWheel(D).c_str()) + FString(TEXT(" \u2192 ")) + EIText::T(TEXT("Help"));
	const FString Key = AEIPlayerController::OptionKeys(TEXT("tutorial_script"));
	return Key.IsEmpty() ? FString(TEXT("?")) : Key;
}

FCard Lay(const ei::tutorial::Hints& H, const FLayout& L, const ei::tutorial::Device& D)
{
	FCard C;
	if (!H.visible || H.current.empty())
	{
		return C;
	}
	C.bShown = true;
	C.Alpha = H.alpha();
	const float K = L.K;
	C.Px = FMath::Max(8, FMath::RoundToInt(16.0f * K));
	C.ButtonPx = FMath::Max(8, FMath::RoundToInt(14.0f * K));
	C.LineH = EIUIFont::LineHeight(C.Px);
	const ei::tutorial::Topic* Topic = ei::tutorial::topic(H.current);
	const FString Title = Topic ? EIText::T(UTF8_TO_TCHAR(Topic->title)) : EIText::T(TEXT("Archived hint"));
	// Resolved now, for the device and bindings in use (TutorialGuide.prompt, AUD-69bc865).
	const ei::tutorial::Line Line = ei::tutorial::prompt(H.current, D);
	const FString Prompt = Say(Line.key, Line.args);
	// The content (margins 10 / 8 / 6 / 8, a 3 px left border; the buttons 28 x 24 at the heading's right).
	const float W = L.Width * K;
	const float Inner = W - (10.0f + 8.0f) * K;
	const float ButtonW = 28.0f * K, ButtonH = 24.0f * K, Gap = 5.0f * K;
	C.Head = TutorialWrap(Title, Inner - 2.0f * (ButtonW + Gap), C.Px);
	C.Body = TutorialWrap(Prompt, Inner, C.Px);
	if (H.expanded)
	{
		for (const ei::tutorial::Line& T : ei::tutorial::tips(H.current, D))
		{
			C.Tips.Append(TutorialWrap(TEXT("• ") + Say(T.key, T.args), Inner, C.Px));
		}
	}
	const float HeadH = FMath::Max(ButtonH, C.LineH * float(C.Head.Num()));
	C.GuideLabel = EIText::T(TEXT("Guide"));
	const float GuideH = H.expanded ? 6.0f * K + ButtonH : 0.0f;
	const float ContentH = HeadH + 3.0f * K + C.LineH * float(C.Body.Num()) + (C.Tips.IsEmpty() ? 0.0f : 3.0f * K + C.LineH * float(C.Tips.Num())) + GuideH;
	const float CardH = ContentH + (6.0f + 8.0f) * K;
	const float Y = FMath::Max(8.0f, L.Bottom - CardH);
	C.Card = FBox2f(FVector2f(L.X, Y), FVector2f(L.X + W, Y + CardH));
	const float By = Y + 6.0f * K;
	const float Bx1 = L.X + W - 8.0f * K - ButtonW, Bx0 = Bx1 - Gap - ButtonW;
	C.Help = FBox2f(FVector2f(Bx0, By), FVector2f(Bx0 + ButtonW, By + ButtonH));
	C.Close = FBox2f(FVector2f(Bx1, By), FVector2f(Bx1 + ButtonW, By + ButtonH));
	if (H.expanded)
	{
		const float GuideW = FMath::Max(ButtonW, TutorialWidth(C.GuideLabel, C.ButtonPx) + 16.0f * K);
		const float Gy = Y + CardH - 8.0f * K - ButtonH;
		C.Guide = FBox2f(FVector2f(L.X + 10.0f * K, Gy), FVector2f(L.X + 10.0f * K + GuideW, Gy + ButtonH));
	}
	C.HelpLabel = HelpLabel(D);
	return C;
}

int32 Paint(FSlateWindowElementList& Out, const FGeometry& G, int32 Layer, const FCard& C)
{
	if (!C.bShown)
	{
		return Layer;
	}
	const float Scale = G.Scale;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	const float A = C.Alpha;
	auto Box = [&](const FBox2f& B, const FLinearColor& Col, int32 Lr)
	{
		const FVector2f S = B.GetSize();
		FSlateDrawElement::MakeBox(Out, Lr, G.ToPaintGeometry(S, FSlateLayoutTransform(1.0f / Scale, B.Min / Scale)), White, ESlateDrawEffect::None, Col);
	};
	auto Text = [&](const FString& S, float X, float Y, int32 Px, const FLinearColor& Col, int32 Lr)
	{
		const FSlateFontInfo Font = EIUIFont::Info(Px);
		const FVector2f Size(TutorialWidth(S, Px) + 8.0f, EIUIFont::LineHeight(Px) * 2.0f);
		FSlateDrawElement::MakeText(Out, Lr, G.ToPaintGeometry(Size, FSlateLayoutTransform(1.0f / Scale, FVector2f(X + 1.0f, Y + 1.0f) / Scale)), S, Font,
			ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.6f * A));
		FSlateDrawElement::MakeText(Out, Lr + 1, G.ToPaintGeometry(Size, FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale)), S, Font,
			ESlateDrawEffect::None, Col.CopyWithNewOpacity(Col.A * A));
	};
	// The plate: 211b11 at f5, an 82734a frame (1 px, the left 3 px).
	const FBox2f& R = C.Card;
	const float K = float(C.Px) / 16.0f;
	Box(R, FLinearColor(FColor(0x21, 0x1b, 0x11)).CopyWithNewOpacity(float(0xf5) / 255.0f * A), Layer);
	const FLinearColor Frame = FLinearColor(FColor(0x82, 0x73, 0x4a)).CopyWithNewOpacity(A);
	Box(FBox2f(R.Min, FVector2f(R.Max.X, R.Min.Y + 1.0f)), Frame, Layer + 1);
	Box(FBox2f(FVector2f(R.Min.X, R.Max.Y - 1.0f), R.Max), Frame, Layer + 1);
	Box(FBox2f(FVector2f(R.Max.X - 1.0f, R.Min.Y), R.Max), Frame, Layer + 1);
	Box(FBox2f(R.Min, FVector2f(R.Min.X + 3.0f, R.Max.Y)), Frame, Layer + 1);
	const FLinearColor Heading(FColor(0xdf, 0xc5, 0x76)), Body(FColor(0xff, 0xf9, 0xbb));
	const float TX = R.Min.X + 10.0f * K;
	float TY = R.Min.Y + 6.0f * K;
	// The row's book icon, then the heading (TutorialPanel: 16 px with 5 between).
	const float HeadScale = float(C.Px) / 16.0f;
	EITutorial::PaintBook(Out, G, Layer + 2, FBox2f(FVector2f(TX, TY), FVector2f(TX + 16.0f * HeadScale, TY + 16.0f * HeadScale)), false, false);
	for (int32 I = 0; I < C.Head.Num(); ++I)
	{
		Text(C.Head[I], TX + 21.0f * HeadScale, TY + C.LineH * float(I), C.Px, Heading, Layer + 2);
	}
	// The tutorial key's name ("?") and "x" (211b11e8 buttons, dfc576 text).
	for (const TPair<const FBox2f*, FString>& B : {TPair<const FBox2f*, FString>(&C.Help, C.HelpLabel), TPair<const FBox2f*, FString>(&C.Close, FString(TEXT("×"))),
			TPair<const FBox2f*, FString>(&C.Guide, C.GuideLabel)})
	{
		if (!B.Key->bIsValid)
		{
			continue;
		}
		Box(*B.Key, FLinearColor(FColor(0x21, 0x1b, 0x11)).CopyWithNewOpacity(float(0xe8) / 255.0f * A), Layer + 1);
		const float Tw = TutorialWidth(B.Value, C.ButtonPx);
		Text(B.Value, B.Key->Min.X + (B.Key->GetSize().X - Tw) * 0.5f, B.Key->Min.Y + (B.Key->GetSize().Y - EIUIFont::LineHeight(C.ButtonPx)) * 0.5f, C.ButtonPx, Heading, Layer + 2);
	}
	TY += FMath::Max(C.Help.GetSize().Y, C.LineH * float(C.Head.Num())) + 3.0f * K;
	for (const FString& L : C.Body)
	{
		Text(L, TX, TY, C.Px, Body, Layer + 2);
		TY += C.LineH;
	}
	if (!C.Tips.IsEmpty())
	{
		TY += 3.0f * K;
		for (const FString& L : C.Tips)
		{
			Text(L, TX, TY, C.Px, Body, Layer + 2);
			TY += C.LineH;
		}
	}
	return Layer + 3;
}
}  // namespace EITutorial

void FEIScreenHint::Show(const UObject* Context, const FString& Id, bool bForced)
{
	// TutorialPanel.show_screen: another screen drops the card and its quiet.
	ei::tutorial::Progress& P = EITutorial::Progress();
	const std::string I = ei::tutorial::canonical(TCHAR_TO_UTF8(*Id.ToLower()));
	if (I != ScreenId)
	{
		Hints.close(false, P);
		Hints.quiet = 0.0f;
		Hints.pending.clear();
	}
	ScreenId = I;
	Hints.last = I;
	if (bForced)
	{
		Hints.present(I, true, P);  // the tutorial key (the remake's guide: here the expanded card)
	}
	else if (!ei::tutorial::has(P, I) && I != "options")  // seen once: not again; the options explain each row themselves
	{
		Hints.request(I, EITutorial::Available(Context, I), EITutorial::Enabled(), P);
	}
	EITutorial::Save();
}

void FEIScreenHint::Update(const UObject* Context, bool bUsable)
{
	const double Now = FPlatformTime::Seconds();
	const float Dt = Last > 0.0 ? float(FMath::Min(Now - Last, 0.25)) : 0.0f;
	Last = Now;
	const bool bWas = Hints.visible;
	if (Hints.tick(Dt, bUsable, EITutorial::Enabled(), EITutorial::Progress()))
	{
		if (Context)
		{
			UEIAudioSubsystem::Ui(Context, TEXT("buttons\\tutorial\\next.wav"));
		}
		++Cues;
	}
	if (bWas != Hints.visible)
	{
		EITutorial::Save();
	}
}

bool FEIScreenHint::Click(const UObject* Context, const FVector2f& P)
{
	if (!Card.bShown)
	{
		return false;
	}
	if (Card.Guide.bIsValid && Card.Guide.IsInside(P))
	{
		// TutorialPanel.open_guide: the topic read, the card closed, its guide article opened.
		const std::string Id = !Hints.current.empty() ? Hints.current : Hints.last;
		if (!Id.empty())
		{
			ei::tutorial::record(EITutorial::Progress(), Id, "read");
		}
		Hints.close(false, EITutorial::Progress());
		Card = EITutorial::FCard();
		UWorld* World = Context ? Context->GetWorld() : nullptr;
		APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
		if (AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr)
		{
			Hud->OpenGuide(Id.empty() ? FString(TEXT("guide/recent")) : TEXT("guide/") + FString(UTF8_TO_TCHAR(Id.c_str())));
		}
		EITutorial::Save();
		return true;
	}
	if (Card.Help.IsInside(P))
	{
		Hints.showLast(EITutorial::Progress());
	}
	else if (Card.Close.IsInside(P))
	{
		Hints.close(true, EITutorial::Progress());
	}
	else
	{
		return false;
	}
	EITutorial::Save();
	return true;
}

void FEIScreenHint::Close()
{
	Hints.close(false, EITutorial::Progress());
	Hints.pending.clear();
	Card = EITutorial::FCard();
	EITutorial::Save();
}

// The HUD card over the Canvas (Slate draws the interface font).
class SEITutorialText : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEITutorialText) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&) { SetVisibility(EVisibility::HitTestInvisible); }
	EITutorial::FCard Card;
	FBox2f Book = FBox2f(ForceInit);
	bool bBookHover = false;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle&, bool) const override
	{
		if (Book.bIsValid)
		{
			EITutorial::PaintBook(Out, G, Layer, Book, bBookHover);
		}
		return EITutorial::Paint(Out, G, Layer + 2, Card);
	}
};

void AEIHUD::ReleaseTutorialText()
{
	if (TutorialText.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(TutorialText.ToSharedRef());
	}
	TutorialText.Reset();
	if (Guide.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(Guide.ToSharedRef());
	}
	Guide.Reset();
}

bool AEIHUD::IsGuideUp() const
{
	return (Guide.IsValid() && Guide->IsUp()) || EIWiki::Up(GetWorld());
}

void AEIHUD::OpenGuide(const FString& InKey)
{
	// TutorialPanel.open_guide: "guide/<current or last>" (read), else the recent hints; the card closes.
	FString Key = InKey;
	if (Key.IsEmpty())
	{
		const std::string Id = !Tutorial.current.empty() ? Tutorial.current : Tutorial.last;
		Key = Id.empty() ? FString(TEXT("guide/recent")) : TEXT("guide/") + FString(UTF8_TO_TCHAR(Id.c_str()));
		if (!Id.empty())
		{
			ei::tutorial::record(EITutorial::Progress(), Id, "read");
		}
	}
	if (Tutorial.visible)
	{
		Tutorial.close(false, EITutorial::Progress());
	}
	if (!Guide.IsValid() && GEngine && GEngine->GameViewport && FSlateApplication::IsInitialized())
	{
		Guide = SNew(SEIGuide);
		Guide->Setup(GetWorld());
		GEngine->GameViewport->AddViewportWidgetContent(Guide.ToSharedRef(), 46);
	}
	if (Guide.IsValid())
	{
		Guide->Open(Key);
		++GuideOpens;
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\messbox\\ok.wav"));
	}
	EITutorial::Save();
}

void AEIHUD::RequestTutorial(const FString& Id)
{
	// TutorialPanel.show_tutorial (the script's "tutorial <id>").
	++TutorialRequests;
	const std::string I = ei::tutorial::canonical(TCHAR_TO_UTF8(*Id.ToLower()));
	Tutorial.request(I, EITutorial::Available(this, I), EITutorial::Enabled(), EITutorial::Progress());
	EITutorial::Save();
}

void AEIHUD::ShowHelp(const FString& Id)
{
	Tutorial.last = ei::tutorial::canonical(TCHAR_TO_UTF8(*Id));
	OpenGuide();  // guide/<last>, recorded as read
}

void AEIHUD::ShowLastTutorial()
{
	Tutorial.showLast(EITutorial::Progress());
	EITutorial::Save();
}

bool EITutorial::Opponents(const AEIUnit& Unit, const AEIUnit& Target, const AEIMapActor* Map, const UEIHostilitySubsystem* Net)
{
	return (Map && Map->Relation(Unit.Side, Target.Side) == 2)
		|| (Net && (Net->Hates(&Unit, Target.Side) || Net->Hates(&Target, Unit.Side)));
}

FString EITutorial::ReadyHeal(const AEIUnit& Unit, const ei::Database* Db)
{
	if (!Db || !Unit.IsAlive() || Unit.CannotCast() || !AEIPlayerController::Obeys(&Unit, "cast")) return FString();
	for (const FString& Code : Unit.Spells)
	{
		if (Code.IsEmpty()) continue;
		const auto Spell = ei::spells::parse(*Db, TCHAR_TO_UTF8(*Code));
		if (Spell.code == "healing" && Unit.Mana >= ei::spells::castCost(Spell.mana, Unit.Stats.Intel, Unit.bPlayerUnit)
			&& Unit.CanUseSpell(Code))
		{
			return Code;
		}
	}
	return FString();
}

namespace
{
void SampleTutorialCamera(ei::tutorial::Sample& S, const AEICameraPawn* Cam)
{
	if (!Cam) return;
	FVector At;
	float Yaw, Distance, Tilt;
	Cam->GetPose(At, Yaw, Distance, Tilt);
	S.yaw = FMath::DegreesToRadians(Yaw);
	S.pitch = FMath::DegreesToRadians(Tilt);
	S.distance = Distance / 100.0f;
}
}

EITutorial::FBody EITutorial::BodyOf(const AEIUnit* Unit)
{
	FBody B;
	if (!Unit) return B;
	B.bKnown = true;
	B.bAlive = Unit->IsAlive();
	B.FeetCm = Unit->GetActorLocation();
	B.HP = Unit->HP;
	B.MaxHP = Unit->Stats.MaxHP;
	B.Gait = Unit->Gait();
	B.bAggressive = Unit->bAggressive;
	return B;
}

EITutorial::FBody EITutorial::BodyOf(const ei::unitview::Record* View)
{
	FBody B;
	if (!View) return B;
	B.bKnown = true;
	B.bAlive = View->alive;
	B.FeetCm = FVector(View->feet[0], View->feet[1], View->feet[2]);
	B.HP = View->health;
	B.MaxHP = View->maxHealth;
	B.Gait = ei::unitview::gait(*View);
	B.bAggressive = View->aggressive;
	return B;
}

ei::tutorial::HeroSample EITutorial::HeroAt(int64 Uid, const FBody& Body)
{
	ei::tutorial::HeroSample H;
	H.uid = Uid;
	H.x = float(Body.FeetCm.X / 100.0);
	H.y = float(-Body.FeetCm.Y / 100.0);
	H.hp = Body.HP;
	H.maxHp = Body.MaxHP;
	H.gait = Body.Gait;
	H.aggressive = Body.bAggressive;
	return H;
}

ei::tutorial::HeroSample EITutorial::HeroRow(const AEIUnit& U, const ei::Database* Db, bool bFirstSelected)
{
	ei::tutorial::HeroSample H = HeroAt(int64(U.GetUniqueID()), BodyOf(&U));
	if (const AEIUnitAI* AI = Cast<AEIUnitAI>(U.GetController())) H.actions = AI->Strikes + AI->Shots;  // the attacks begun
	if (bFirstSelected) H.healSpell = TCHAR_TO_UTF8(*ReadyHeal(U, Db));
	return H;
}

void EITutorial::Fights(UWorld& World, const TSet<const AEIUnit*>& Mine, const AEIMapActor* Map, const UEIHostilitySubsystem* Net,
	TFunctionRef<void(const AEIUnit& Opponent)> Opponent)
{
	// A unit fighting an enemy: one of the player's, or an enemy's at one of them.
	for (TActorIterator<AEIUnit> It(&World); It; ++It)
	{
		const AEIUnit* U = *It;
		const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
		const AEIUnit* T = AI && U->IsAlive() ? AI->CurrentTarget() : nullptr;
		if (!T || !(Mine.Contains(U) || Mine.Contains(T))) continue;
		// world.is_enemy: the sides' relation (2), or the hostility a fight marked.
		if (!Opponents(*U, *T, Map, Net)) continue;
		Opponent(Mine.Contains(U) ? *T : *U);
	}
}

void EITutorial::AuthorityFacts(UWorld& World, const TSet<const AEIUnit*>& Mine, const AEIMapActor* Map, const UEIHostilitySubsystem* Net,
	const ei::Database* Db, TFunctionRef<int64(const AEIUnit&)> IdOf, TArray<FEICoopTutorialRow>& Rows, TArray<int64>& Opponents)
{
	// tutorial_context.gd sample()'s facts for one player, decided where the units live (CL-370): each unit of Mine
	// (game.my_units()) with its _action_serial and the healing spell it could cast now (the seat offers the first
	// selected one's), and each enemy in a fight with one of them (world.is_enemy).
	// Only heroes (has_meta("hero")), each with its order_failed, which keeps a failed order's movement from
	// passing the movement lesson (AUD-5db09b1: neither was filled).
	for (const AEIUnit* U : Mine)
		if (const int64 Id = U && U->IsPartyHero() ? IdOf(*U) : 0)
		{
			const ei::tutorial::HeroSample H = HeroRow(*U, Db, true);
			const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
			Rows.Add({Id, H.actions, UTF8_TO_TCHAR(H.healSpell.c_str()), AI && AI->OrderFailed()});
		}
	Fights(World, Mine, Map, Net, [&](const AEIUnit& Opponent)
	{
		if (const int64 Id = IdOf(Opponent)) Opponents.AddUnique(Id);
	});
	Opponents.Sort();
}

void EITutorial::FillSample(ei::tutorial::Sample& S, const TArray<FEICoopTutorialRow>& Rows, const TArray<int64>& Opponents,
	const std::vector<int64_t>& Tracked, int64 FirstSelected, TFunctionRef<FBody(int64)> Body)
{
	// tutorial_context.gd sample() on every seat (CL-370), from the authority's facts: the fights' enemies; each tracked
	// opponent alive (0), dead (1), or gone from this seat's world (2: no longer is_instance_valid, erased without a
	// victory); each row whose unit this seat shows alive (my_units(): not u.dead) at its shown place, the heal offered
	// by the first selected unit only (game.hud._first_selected()).
	for (const int64 Id : Opponents) S.opponents.push_back(Id);
	S.combat = !S.opponents.empty();
	for (const int64_t Id : Tracked)
	{
		const FBody B = Body(Id);
		S.opponentState[Id] = !B.bKnown ? 2 : B.bAlive ? 0 : 1;
	}
	for (const FEICoopTutorialRow& Row : Rows)
	{
		const FBody B = Body(Row.Entity);
		if (!B.bKnown || !B.bAlive) continue;
		ei::tutorial::HeroSample H = HeroAt(Row.Entity, B);
		H.actions = Row.Actions;
		H.orderFailed = Row.OrderFailed;
		if (FirstSelected && Row.Entity == FirstSelected) H.healSpell = TCHAR_TO_UTF8(*Row.ReadyHeal);
		S.heroes.push_back(MoveTemp(H));
	}
}

void AEIHUD::SampleTutorial(float Dt)
{
	TutorialSampleTime += Dt;
	if (TutorialSampleTime < 0.25f) return;
	ei::tutorial::Sample S;
	S.dt = TutorialSampleTime;
	TutorialSampleTime = 0.0f;
	auto* Controller = GetOwningPlayerController();
	// tutorial_context.gd sample() on either seat (CL-370): the authority's facts for this player (EITutorial::
	// AuthorityFacts), each id resolved to the body this seat shows, one EITutorial::FillSample.
	if (auto* Guest = Cast<AEICoopSessionPlayerController>(Controller); Guest && Guest->GetNetMode() == NM_Client)
	{
		const auto& View = Guest->GuestRecord();
		const auto Epoch = Guest->HUDContext().epoch;
		const int64 Own = Guest->GuestOwnEntity();
		// Its facts are the host's for this player's living units (game.my_units()), its fallen hero or not: before
		// (PAR-2b4b436) a downed hero stopped the guest's sampling while the host's went on. Only stale facts wait.
		if (!View.bHero || View.TutorialEpoch != int64(Epoch) || View.TutorialHero != Own) return;
		// The host's facts for this player arrive in its view; the units are the ones shown here.
		const auto& Selected = Guest->HUDSelection().selected();
		EITutorial::FillSample(S, View.TutorialRows, View.TutorialOpponents, TutorialObserver.tracked(),
			Selected.empty() ? 0 : int64(Selected.front()), [Guest](int64 Id) { return EITutorial::BodyOf(Guest->HUDView(Id)); });
		SampleTutorialCamera(S, Guest->HUDCameraPawn());
	}
	else if (auto* PC = Cast<AEIPlayerController>(Controller))
	{
		const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
		const AEIMapActor* Map = nullptr;
		for (TActorIterator<AEIMapActor> It(GetWorld()); It && !Map; ++It)
		{
			Map = *It;
		}
		// game.my_units(): the living units this player controls, not a guest's (ONE-tutorial-sample).
		TSet<const AEIUnit*> Mine;
		for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits())
		{
			if (U.IsValid() && U->IsAlive() && PC->CommandsUnit(U.Get()))
			{
				Mine.Add(U.Get());
			}
		}
		TMap<int64, const AEIUnit*> ById;
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It) ById.Add(int64(It->GetUniqueID()), *It);
		// The host decides its own facts with the call PublishGuest makes for each guest's; its bodies are its units.
		TArray<FEICoopTutorialRow> Rows;
		TArray<int64> Opponents;
		EITutorial::AuthorityFacts(*GetWorld(), Mine, Map, Net, UEIGameDataSubsystem::Db(this),
			[](const AEIUnit& U) { return int64(U.GetUniqueID()); }, Rows, Opponents);
		const AEIUnit* First = PC->Selection().IsEmpty() ? nullptr : PC->Selection()[0].Get();
		EITutorial::FillSample(S, Rows, Opponents, TutorialObserver.tracked(), First ? int64(First->GetUniqueID()) : 0,
			[&ById](int64 Id) { return EITutorial::BodyOf(ById.FindRef(Id)); });
		SampleTutorialCamera(S, Cast<AEICameraPawn>(PC->GetPawn()));
	}
	else return;
	const ei::tutorial::Observed O = TutorialObserver.sample(S);
	++TutorialSamples;
	TutorialHealSpell = UTF8_TO_TCHAR(O.spell.c_str());
	const bool bWasVisible = Tutorial.visible;
	const std::string Showing = Tutorial.current;
	Tutorial.observe(O, EITutorial::Available(this, "zt7"), EITutorial::Enabled(), EITutorial::Progress());
	TutorialCombatSamples += O.combat ? 1 : 0;
	TutorialActCloses += bWasVisible && !Tutorial.visible && std::find(O.acted.begin(), O.acted.end(), Showing) != O.acted.end() ? 1 : 0;
	for (const std::string& Id : O.acted)
	{
		++TutorialActed;
		TutorialActedLog += (TutorialActedLog.IsEmpty() ? TEXT("") : TEXT(",")) + FString(UTF8_TO_TCHAR(Id.c_str()));
	}
	if (!O.acted.empty() || bWasVisible != Tutorial.visible)
	{
		EITutorial::Save();
	}
}

void AEIHUD::TickTutorial(float Dt, bool bUsable)
{
	bUsable = bUsable && !IsGuideUp() && !IsItemInfoUp();  // _usable: not while the guide or a box that blocks the camera is open
	bTutorialUsable = bUsable;
	if (bUsable)
	{
		SampleTutorial(Dt);  // TutorialPanel._process: sampled while the field shows
	}
	const bool bWas = Tutorial.visible;
	const bool bFightClose = Tutorial.visible && !Tutorial.manual && Tutorial.combat;
	if (Tutorial.tick(FMath::Min(Dt, 0.25f), bUsable, EITutorial::Enabled(), EITutorial::Progress()))
	{
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\tutorial\\next.wav"));  // CUE_SOUND
		++TutorialCues;
	}
	TutorialFightCloses += bFightClose && bUsable && !Tutorial.visible ? 1 : 0;
	if (bWas != Tutorial.visible)
	{
		EITutorial::Save();
	}
}

bool AEIHUD::ClickTutorial(float X, float Y)
{
	const FVector2D P(X, Y);
	if (bTutorialUsable && TutorialBook.bIsValid && TutorialBook.IsInside(P))
	{
		OpenGuide();  // the book: the current or last topic, else the recent hints
		return true;
	}
	if (!Tutorial.visible || !bTutorialUsable)
	{
		return false;
	}
	if (TutorialHelp.bIsValid && TutorialHelp.IsInside(P))
	{
		ShowLastTutorial();  // "?": show_last
		return true;
	}
	if (TutorialGuideButton.bIsValid && TutorialGuideButton.IsInside(P))
	{
		OpenGuide();  // the expanded card's Guide
		return true;
	}
	if (TutorialClose.bIsValid && TutorialClose.IsInside(P))
	{
		Tutorial.close(true, EITutorial::Progress());  // "x": close (dismissed)
		EITutorial::Save();
		return true;
	}
	return false;  // the card itself lets clicks through (pointer-transparent)
}

void AEIHUD::ClearTutorialPaint()
{
	TutorialCard = TutorialHelp = TutorialClose = TutorialGuideButton = TutorialBook = FBox2D(ForceInit);
	TutorialCue = FBox2D(ForceInit);
	if (TutorialText.IsValid())
	{
		TutorialText->Card = EITutorial::FCard();
		TutorialText->Book = FBox2f(ForceInit);
	}
}

void AEIHUD::ResetGuestTutorialContext()
{
	Tutorial = ei::tutorial::Hints();
	TutorialObserver.reset();
	TutorialSampleTime = 0.0f;
	TutorialHealSpell.Reset();
	bTutorialUsable = false;
	ClearTutorialPaint();
}

void AEIHUD::DrawTutorial(float, const FBox2D* GuestFaceCue)
{
	ClearTutorialPaint();
	if (!bTutorialUsable || !Canvas)
	{
		return;
	}
	if (!TutorialText.IsValid() && GEngine && GEngine->GameViewport && FSlateApplication::IsInitialized())
	{
		TutorialText = SNew(SEITutorialText);
		GEngine->GameViewport->AddViewportWidgetContent(TutorialText.ToSharedRef(), 11);
	}
	// TutorialPanel._book ("Getting started"): under the top widgets (GameHUD.top_bottom), right of the action column,
	// at the right edge of a portrait window (below its log, CL-533), while the field shows.
	if (bTutorialUsable && Canvas)
	{
		const ei::hud::Rect Book = ei::hud::tutorialBook(float(Canvas->ClipX), float(Canvas->ClipY));
		const float Side = Book.w;
		const FVector2D BMin(Book.x, Book.y);
		TutorialBook = FBox2D(BMin, BMin + FVector2D(Side, Side));
		const float BK = FMath::Max(1.0f, Canvas->ClipY / 600.0f);  // the tip's offset under the pointer
		if (TutorialText.IsValid())
		{
			float Mx = -1.0f, My = -1.0f;
			if (const APlayerController* BPC = GetOwningPlayerController())
			{
				BPC->GetMousePosition(Mx, My);
			}
			TutorialText->Book = FBox2f(FVector2f(BMin), FVector2f(BMin) + FVector2f(Side, Side));
			TutorialText->bBookHover = TutorialBook.IsInside(FVector2D(Mx, My));
			if (TutorialText->bBookHover)
			{
				// _book.tooltip_text "Getting started".
				TipLines = {EIText::T(TEXT("Getting started"))};
				TutorialBookTip = TipLines[0];
				TipX = Mx;
				TipBottom = My + 24.0f * BK;
				bTipBelow = true;
				++TutorialBookTips;
			}
		}
	}
	if (!Tutorial.visible || !bTutorialUsable || !Canvas || Tutorial.current.empty())
	{
		return;
	}
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	// TutorialPanel._layout: HUD units scaled like the original HUD (height / 600),
	// 320 wide at most, from the action column's right edge, its bottom above the dials.
	EITutorial::FLayout L;
	L.K = FMath::Max(1.0f, H / 600.0f);
	L.Width = FMath::Min(320.0f, (W - 24.0f) / L.K);
	L.X = FMath::Clamp(46.0f * L.K, 8.0f, W - L.Width * L.K - 8.0f);
	L.Bottom = H - FMath::Max(110.0f, H * 168.0f / 600.0f);
	const EITutorial::FCard C = EITutorial::Lay(Tutorial, L, EITutorial::DeviceFor(this, TutorialHealSpell));
	if (TutorialText.IsValid())
	{
		TutorialText->Card = C;
	}
	auto Box = [](const FBox2f& B) { return FBox2D(FVector2D(B.Min), FVector2D(B.Max)); };
	TutorialCard = Box(C.Card);
	TutorialHelp = Box(C.Help);
	TutorialClose = Box(C.Close);
	TutorialGuideButton = C.Guide.bIsValid ? Box(C.Guide) : FBox2D(ForceInit);
	const float A = C.Alpha;
	// The cue: a slow breathing outline round the taught element (TutorialPanel.cue_rect / _draw).
	ei::tutorial::CueState Cs;
	Cs.width = W;
	Cs.height = H;
	Cs.dial = DialSize;
	Cs.logOpen = Log.open;
	Cs.logSlide = Log.slide;
	Cs.mapOpen = MapPanel.open;
	Cs.mapSlide = MapPanel.slide;
	Cs.panelOpen = Panel.open;
	Cs.panelSlide = Panel.slide;
	Cs.faces = FacesDrawn;
	Cs.faceCells = FaceCells;  // the drawn strip (ONE-c51fa46)
	Cs.weapons = WeaponCells;
	Cs.spells = SpellCells.Num();
	Cs.healSlot = TutorialHealSpell.IsEmpty() ? -1 : SpellCells.IndexOfByKey(TutorialHealSpell);
	const ei::hud::Rect Cue = ei::tutorial::cueRect(Tutorial.current, Cs);
	ei::hud::Rect PaintedCue = Cue;
	if (GuestFaceCue && Tutorial.current == "zt20")
	{
		const FVector2D Size = GuestFaceCue->GetSize();
		PaintedCue = GuestFaceCue->bIsValid
			? ei::hud::Rect{float(GuestFaceCue->Min.X), float(GuestFaceCue->Min.Y), float(Size.X), float(Size.Y)}
			: ei::hud::Rect{};
	}
	TutorialCue = PaintedCue.w > 0.0f
		? FBox2D(FVector2D(PaintedCue.x, PaintedCue.y), FVector2D(PaintedCue.x + PaintedCue.w, PaintedCue.y + PaintedCue.h))
		: FBox2D(ForceInit);
	if (PaintedCue.w > 0.0f && PaintedCue.h > 0.0f)
	{
		const float Breath = ei::tutorial::cueBreath(Tutorial.remaining, ei::tutorial::Dwell);
		DrawRect(FLinearColor(0.95f, 0.81f, 0.42f, 0.12f * A), PaintedCue.x - 3.0f, PaintedCue.y - 3.0f, PaintedCue.w + 6.0f, PaintedCue.h + 6.0f);
		const FLinearColor Edge(0.98f, 0.84f, 0.44f, Breath * A), Outer(0.98f, 0.84f, 0.44f, Breath * 0.35f * A);
		for (const TPair<float, FLinearColor>& R : {TPair<float, FLinearColor>(3.0f, Edge), TPair<float, FLinearColor>(6.0f, Outer)})
		{
			const float X0 = PaintedCue.x - R.Key, Y0 = PaintedCue.y - R.Key;
			const float X1 = PaintedCue.x + PaintedCue.w + R.Key, Y1 = PaintedCue.y + PaintedCue.h + R.Key;
			const float T = R.Key == 3.0f ? 2.0f : 1.0f;
			DrawLine(X0, Y0, X1, Y0, R.Value, T);
			DrawLine(X1, Y0, X1, Y1, R.Value, T);
			DrawLine(X1, Y1, X0, Y1, R.Value, T);
			DrawLine(X0, Y1, X0, Y0, R.Value, T);
		}
	}
	// The buttons' tips (Read more / Hide hint) under the pointer.
	float MX = 0.0f, MY = 0.0f;
	if (PlayerOwner && PlayerOwner->GetMousePosition(MX, MY) && TutorialCard.IsInside(FVector2D(MX, MY)))
	{
		TipX = MX;
		TipBottom = MY + 24.0f * L.K;
		bTipBelow = true;
		if (TutorialHelp.IsInside(FVector2D(MX, MY)))
		{
			TipLines = {EIText::T(TEXT("Read more"))};
		}
		else if (TutorialClose.IsInside(FVector2D(MX, MY)))
		{
			TipLines = {EIText::T(TEXT("Hide hint"))};
		}
	}
}

void AEIHUD::HideTutorialHint()
{
	if (!TutorialCard.bIsValid) return;
	Tutorial.close(true, EITutorial::Progress());  // as the card's "x"
	EITutorial::Save();
}
