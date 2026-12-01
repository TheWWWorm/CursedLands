#include "EIMessageBox.h"

#include "EIAudioSubsystem.h"
#include "EIGameData.h"
#include "EIFormats_camp.h"
#include "EIFormats_talk.h"
#include "EISaveScreens.h"
#include "EIUIFont.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace
{
// Interface800.PANEL and the message box's title COLORREF 0x31b3ff.
const FLinearColor MessagePanel(0.0f, 0.0f, 0.0f, float(0xa0) / 255.0f);
const FLinearColor MessageTitle(FColor(0xff, 0xb3, 0x31));
// UiScale.font_px(k, 2): rounded (35 px at 1080 lines).
int32 MessagePx(float K) { return FMath::Max(6, FMath::RoundToInt(800.0f * K * 0.024f)); }

// Interface800._wrap (DT_WORDBREAK): words to lines no wider than Width points at scale K.
TArray<FString> MessageWrap(const FString& S, float Width, float K)
{
	const TSharedPtr<FSlateFontMeasure> Measure =
		FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	const FSlateFontInfo Font = EIUIFont::Info(MessagePx(K));
	TArray<FString> Out, Paras;
	S.Replace(TEXT("\r"), TEXT("")).ParseIntoArray(Paras, TEXT("\n"), false);
	for (const FString& Para : Paras)
	{
		TArray<FString> Words;
		Para.ParseIntoArray(Words, TEXT(" "), true);
		FString Line;
		for (const FString& Word : Words)
		{
			const FString T = Line.IsEmpty() ? Word : Line + TEXT(" ") + Word;
			if (Line.IsEmpty() || !Measure.IsValid() || float(Measure->Measure(T, Font).X) <= Width * K)
			{
				Line = T;
			}
			else
			{
				Out.Add(Line);
				Line = Word;
			}
		}
		Out.Add(Line);
	}
	return Out;
}

// Interface800.line_h(2) in points.
float MessageLineH(float K)
{
	const TSharedPtr<FSlateFontMeasure> Measure =
		FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	const int32 FontPx = MessagePx(K);
	return (Measure.IsValid() ? float(Measure->GetMaxCharacterHeight(EIUIFont::Info(FontPx))) : float(FontPx) * 1.2f) / K;
}
}  // namespace

void SEIMessageBox::Construct(const FArguments&)
{
	Register();
	SetVisibility(EVisibility::Collapsed);
}

void SEIMessageBox::SetTexture(UTexture2D* Saveload)
{
	bSaveload = Saveload != nullptr;
	SaveloadHeld.Reset(Saveload);
	SaveloadBrush.SetResourceObject(Saveload);
}

void SEIMessageBox::Ask(const FString& InTitle, const FString& InMessage, bool bOkAlone, TFunction<void(bool)> InAnswered)
{
	Register();  // shown last: on top for the pad
	Title = InTitle.TrimStartAndEnd();
	Message = InMessage.TrimStartAndEnd();
	bOkOnly = bOkAlone;
	Answered = MoveTemp(InAnswered);
	bEscCloses = false;
	Dismissed = nullptr;
	bUp = true;
	FrameK = 0.0f;
	EITip::Press(Tip);
	SetVisibility(EVisibility::Visible);
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetAllUserFocus(SharedThis(this), EFocusCause::SetDirectly);
	}
}

void SEIMessageBox::AskEscCloses(const FString& InTitle, const FString& InMessage, bool bOkAlone,
	TFunction<void(bool)> InAnswered, TFunction<void()> InDismissed)
{
	Ask(InTitle, InMessage, bOkAlone, MoveTemp(InAnswered));
	bEscCloses = true;
	Dismissed = MoveTemp(InDismissed);
}

void SEIMessageBox::Dismiss()
{
	if (!bUp)
	{
		return;
	}
	bUp = false;
	++Dismissals;
	SetVisibility(EVisibility::Collapsed);
	if (UWorld* World = GEngine ? GEngine->GetCurrentPlayWorld() : nullptr)
	{
		UEIAudioSubsystem::Ui(World, TEXT("buttons\\messbox\\cancel.wav"));
	}
	Answered = nullptr;
	TFunction<void()> Done = MoveTemp(Dismissed);
	Dismissed = nullptr;
	if (Done)
	{
		Done();
	}
}

void SEIMessageBox::Answer(bool bYes)
{
	if (!bUp)
	{
		return;
	}
	// MessageBox._answer: buttons\messbox\ok.wav / cancel.wav.
	bUp = false;
	++Answers;
	SetVisibility(EVisibility::Collapsed);
	if (UWorld* World = GEngine ? GEngine->GetCurrentPlayWorld() : nullptr)
	{
		UEIAudioSubsystem::Ui(World, bYes ? TEXT("buttons\\messbox\\ok.wav") : TEXT("buttons\\messbox\\cancel.wav"));
	}
	TFunction<void(bool)> Done = MoveTemp(Answered);
	if (Done)
	{
		Done(bYes);
	}
}

void SEIMessageBox::Relayout(float K) const
{
	if (FrameK == K)
	{
		return;
	}
	FrameK = K;
	TitleLines = MessageWrap(Title, ei::hud::MessageWrap, K);
	MessageLines = MessageWrap(Message, ei::hud::MessageWrap, K);
	const float H = MessageLineH(K);
	Layout = ei::hud::messageBox(H * float(TitleLines.Num()), H * float(MessageLines.Num()), bOkOnly);
}

int32 SEIMessageBox::OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle&, bool) const
{
	PaintGeometry = IEIPadPanel::DesktopGeometry(Args, G);
	if (!bUp)
	{
		return Layer;
	}
	const float Scale = G.Scale;
	const FVector2f Abs = G.GetAbsolutePosition();
	const FVector2f Size = G.GetLocalSize() * Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	Relayout(F.k);
	const ei::hud::MessageBoxLayout& L = Layout;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	if (Backdrop.IsValid() && Backdrop->Grey.IsValid())
	{
		BackdropBrush.SetResourceObject(Backdrop->Grey.Get());
		FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), &BackdropBrush);
		++Layer;
	}
	auto At = [&](float X, float Y, float W, float H)
	{
		return G.ToPaintGeometry(FVector2f(W * F.k, H * F.k), FSlateLayoutTransform(1.0f / Scale, FVector2f(F.x(X) / Scale, F.y(Y) / Scale)));
	};
	auto Quad = [&](const float* X, const float* Y, const float* U, const float* V, int32 Lr)
	{
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(SaveloadBrush);
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
		{
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + F.x(X[I]), Abs.Y + F.y(Y[I])),
				FVector2f(U[I], V[I]), FColor::White));
		}
		const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
		FSlateDrawElement::MakeCustomVerts(Out, Lr, Handle, Verts, Indices, nullptr, 0, 0);
	};
	// The frozen game behind is dimmed by nothing: the original draws the panel alone.
	FSlateDrawElement::MakeBox(Out, Layer, At(L.panel.x, L.panel.y, L.panel.w, L.panel.h), White, ESlateDrawEffect::None, MessagePanel);
	if (bSaveload)
	{
		for (const ei::talk::Quad& Q : ei::talk::frameQuads({L.frame.x, L.frame.y, L.frame.w, L.frame.h}))
		{
			float U[4], V[4];
			for (int32 I = 0; I < 4; ++I)
			{
				U[I] = Q.u[I] / 256.0f;
				V[I] = 1.0f - Q.v[I] / 256.0f;
			}
			Quad(Q.x, Q.y, U, V, Layer + 1);
		}
	}
	else
	{
		const FLinearColor C(0.55f, 0.5f, 0.4f);
		const ei::hud::Rect& R = L.frame;
		FSlateDrawElement::MakeBox(Out, Layer + 1, At(R.x, R.y, R.w, 5), White, ESlateDrawEffect::None, C);
		FSlateDrawElement::MakeBox(Out, Layer + 1, At(R.x, R.y + R.h - 5, R.w, 5), White, ESlateDrawEffect::None, C);
		FSlateDrawElement::MakeBox(Out, Layer + 1, At(R.x, R.y + 5, 5, R.h - 10), White, ESlateDrawEffect::None, C);
		FSlateDrawElement::MakeBox(Out, Layer + 1, At(R.x + R.w - 5, R.y + 5, 5, R.h - 10), White, ESlateDrawEffect::None, C);
	}
	// text_block(..., HORIZONTAL_ALIGNMENT_CENTER) with Interface800.text's 1 px shadow.
	const TSharedPtr<FSlateFontMeasure> Measure =
		FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	const int32 FontPx = MessagePx(F.k);
	const FSlateFontInfo Font = EIUIFont::Info(FontPx);
	const float LineH = MessageLineH(F.k);
	const float Shadow = FMath::Max(1.0f, FMath::RoundToFloat(F.k)) / F.k;
	auto Lines = [&](const TArray<FString>& Rows, const ei::hud::Rect& Box, const FLinearColor& Color)
	{
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			const float W = Measure.IsValid() ? float(Measure->Measure(Rows[I], Font).X) / F.k : 0.0f;
			const float X = Box.x + (Box.w - W) * 0.5f, Y = Box.y + LineH * float(I);
			FSlateDrawElement::MakeText(Out, Layer + 2, At(X + Shadow, Y + Shadow, W + 8.0f, LineH * 2.0f), Rows[I], Font, ESlateDrawEffect::None,
				EIUIFont::ShadowColor);
			FSlateDrawElement::MakeText(Out, Layer + 3, At(X, Y, W + 8.0f, LineH * 2.0f), Rows[I], Font, ESlateDrawEffect::None, Color);
		}
	};
	Lines(TitleLines, L.title, MessageTitle);
	Lines(MessageLines, L.message, EIUIFont::TextColor);
	// _action: the saveload sprites (the remake's fallback: a panel with a tick or a cross).
	auto Action = [&](const ei::hud::Rect& R, const float* Uv, bool bYes)
	{
		if (bSaveload)
		{
			const float X[4] = {R.x, R.x + R.w, R.x + R.w, R.x};
			const float Y[4] = {R.y, R.y, R.y + R.h, R.y + R.h};
			const float U[4] = {Uv[0] / 256.0f, Uv[2] / 256.0f, Uv[2] / 256.0f, Uv[0] / 256.0f};
			const float V[4] = {1.0f - Uv[1] / 256.0f, 1.0f - Uv[1] / 256.0f, 1.0f - Uv[3] / 256.0f, 1.0f - Uv[3] / 256.0f};
			Quad(X, Y, U, V, Layer + 2);
			return;
		}
		FSlateDrawElement::MakeBox(Out, Layer + 2, At(R.x, R.y, R.w, R.h), White, ESlateDrawEffect::None, MessagePanel);
		FSlateDrawElement::MakeBox(Out, Layer + 3, At(R.x + R.w * 0.3f, R.y + R.h * 0.45f, R.w * 0.4f, R.h * 0.1f), White, ESlateDrawEffect::None,
			bYes ? FLinearColor(0.65f, 0.85f, 0.5f) : FLinearColor(0.95f, 0.55f, 0.45f));
	};
	Action(L.ok, ei::hud::MessageBoxCheckUv, true);
	if (!bOkOnly)
	{
		Action(L.cancel, ei::hud::MessageBoxCrossUv, false);
	}
	// _get_tooltip: the check's tip 50100, the cross's 50101, at the pointer.
	const int32 Hit = Pointer.X < 0.0f ? -1 : ei::hud::messageBoxHit(L, bOkOnly, Pointer.X, Pointer.Y);
	UWorld* World = GEngine ? GEngine->GetCurrentPlayWorld() : nullptr;
	UEIGameDataSubsystem* Data = World ? UEIGameDataSubsystem::Get(World) : nullptr;
	const FString Under = Hit >= 0 && Data && Data->IsOpen() ? Data->TipText(Hit == 1 ? TEXT("tip 50100") : TEXT("tip 50101")) : FString();
	EITip::Update(Tip, FVector2f(F.x(Pointer.X), F.y(Pointer.Y)), Under);
	auto Px = [&](float X, float Y, float W, float H) { return G.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale)); };
	return EITip::Paint(Out, Layer + 4, Px, Size, Tip);
}

FReply SEIMessageBox::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	const FVector2f P = G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale;
	Pointer = FVector2f(F.toX(P.X), F.toY(P.Y));
	return FReply::Handled();
}

void SEIMessageBox::OnMouseLeave(const FPointerEvent& E)
{
	SLeafWidget::OnMouseLeave(E);
	Pointer = FVector2f(-1.0f, -1.0f);
}

void SEIMessageBox::HoverButton(bool bCheck)
{
	const ei::hud::Rect& R = bCheck || bOkOnly ? Layout.ok : Layout.cancel;
	Pointer = FVector2f(R.x + R.w * 0.5f, R.y + R.h * 0.5f);
}

FReply SEIMessageBox::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	if (E.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		const FVector2f Size = G.GetLocalSize() * G.Scale;
		const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
		const FVector2f P = G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale;
		const int32 Hit = ei::hud::messageBoxHit(Layout, bOkOnly, F.toX(P.X), F.toY(P.Y));
		if (Hit >= 0)
		{
			Answer(Hit == 1);
		}
	}
	return FReply::Handled();  // the box takes every click while it is up
}

FReply SEIMessageBox::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	// Enter answers the check; Esc the cross (MessageBox._unhandled_key_input).
	if (E.GetKey() == EKeys::Enter)
	{
		Answer(true);
		return FReply::Handled();
	}
	if (E.GetKey() == EKeys::Escape)
	{
		if (bEscCloses) Dismiss(); else Answer(false);
		return FReply::Handled();
	}
	return FReply::Handled();
}

void SEIMessageBox::PadTargets(TArray<FBox2D>& Out) const
{
	if (PaintGeometry.GetLocalSize().Y <= 0.0f || FrameK <= 0.0f) return;
	const auto Add = [&](const ei::hud::Rect& R) { Out.Add(FrameRect(PaintGeometry, R.x, R.y, R.x + R.w, R.y + R.h)); };
	Add(Layout.ok);
	if (!bOkOnly) Add(Layout.cancel);
}
