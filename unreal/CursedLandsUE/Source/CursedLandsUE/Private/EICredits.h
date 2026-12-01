#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectPtr.h"
#include "EIFormats_hud.h"
#include "EIUIFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "UnrealClient.h"
#include "Widgets/SLeafWidget.h"

class UAudioComponent;

// CreditsPanel's text: the 800 x 600 box (10,150)-(790,450) stretched with each
// window axis, the lines centred in it and clipped to it, scrolled up by the
// offset in twips (15 a point of the 800 x 600 frame). The remake keeps the
// RTF sizes in screen pixels; the port scales them with the window height, so
// the text and its speed look as the original's 800 x 600 at every size.
class SEICredits : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEICredits) {}
	SLATE_END_ARGS()

	struct FLine
	{
		FString Text;
		bool bBold = false;
		int32 Fs = 24;
		FLinearColor Color;
	};
	TArray<FLine> Lines;
	float Speed = 25.0f;
	int32 OffTwips = 0;
	bool bOpen = false, bStarted = false;
	TFunction<void(bool)> OnClose;
	// Smoke: seconds shown, a screenshot then (once) and Esc then.
	double ShownFor = 0.0;
	float ShotAt = -1.0f, CloseAt = -1.0f;
	FString ShotPath;
	bool bShot = false, bCloseSent = false;
	mutable float TextH = 0.0f;  // the text's height in frame points (last paint)
	mutable float LastY = 0.0f;

	void Construct(const FArguments&) { SetVisibility(EVisibility::Collapsed); }

	void Open()
	{
		bOpen = true;
		bStarted = false;
		ShownFor = 0.0;
		RowsLines = -1;  // the lines are filled anew for each showing
		SetVisibility(EVisibility::Visible);
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().SetKeyboardFocus(SharedThis(this));
		}
	}

	void Close(bool bByUser)
	{
		if (!bOpen)
		{
			return;
		}
		bOpen = false;
		SetVisibility(EVisibility::Collapsed);
		if (FSlateApplication::IsInitialized() && HasAnyUserFocus().IsSet())
		{
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
		}
		if (TFunction<void(bool)> Done = MoveTemp(OnClose))
		{
			Done(bByUser);
		}
	}

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }

	virtual void Tick(const FGeometry& G, const double Now, const float Dt) override
	{
		if (!bOpen)
		{
			return;
		}
		ShownFor += Dt;
		if (!ShotPath.IsEmpty() && !bShot && ShotAt >= 0.0f && ShownFor >= ShotAt)
		{
			bShot = true;
			FScreenshotRequest::RequestScreenshot(ShotPath, true, false);
		}
		if (CloseAt >= 0.0f && !bCloseSent && ShownFor >= CloseAt && FSlateApplication::IsInitialized())
		{
			bCloseSent = true;
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
			return;
		}
		if (Lines.IsEmpty())
		{
			// AUD-2b6da5d: no archive entry and no attribution give no lines, whose height never becomes positive:
			// the credits waited for a layout that never came, open until dismissed. Nothing to roll is finished.
			Close(false);
			return;
		}
		if (TextH <= 0.0f)
		{
			return;  // wait for the layout
		}
		if (!bStarted)
		{
			bStarted = true;
			OffTwips = -int32(300.0f * 15.0f);  // offset -(box height): the text starts below the box
		}
		OffTwips = ei::credits::advance(OffTwips, Dt, Speed);
		LastY = -float(OffTwips) / 15.0f;
		if (ei::credits::finished(LastY, TextH, 300.0f))
		{
			Close(false);
		}
	}

	// One shown row: a line's words that fit the box (Line: its FLine), its pixel size, width and height in frame points.
	struct FRow
	{
		FString Text;
		int32 Line = 0, Px = 1;
		float W = 0.0f, H = 0.0f;
	};
	mutable TArray<FRow> Rows;
	mutable FVector2f RowsFor = FVector2f::ZeroVector;
	mutable int32 RowsLines = -1;
	// The rows for a window of Size pixels and TextH, their height (AUD-5e0cef6: each RTF paragraph was one row, centred
	// and clipped to the box, so 38 Lost in Astral rows lost both ends at 360 x 800; Godot's RichTextLabel wraps them to
	// the box's width). A word wider than the box keeps a row of its own.
	void Layout(const FVector2f& Size) const
	{
		if (Size == RowsFor && RowsLines == Lines.Num())
		{
			return;
		}
		RowsFor = Size;
		RowsLines = Lines.Num();
		Rows.Reset();
		const float KX = Size.X / 800.0f, KY = FMath::Max(Size.Y / 600.0f, 1e-3f);
		const float MaxW = 780.0f * KX - 8.0f * KX;  // the box less a margin each side
		const TSharedPtr<FSlateFontMeasure> Measure =
			FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
		float Total = 0.0f;
		for (int32 I = 0; I < Lines.Num(); ++I)
		{
			const FLine& L = Lines[I];
			const int32 Px = FMath::Max(1, FMath::RoundToInt(float(ei::credits::fontPx(L.Fs)) * KY));
			const FSlateFontInfo Font = EIUIFont::Info(Px);
			const float H = (Measure.IsValid() ? float(Measure->GetMaxCharacterHeight(Font)) : float(Px) * 1.2f) / KY;
			auto Width = [&](const FString& S) { return Measure.IsValid() ? float(Measure->Measure(S, Font).X) : float(S.Len() * Px) * 0.5f; };
			auto Add = [&](const FString& S) { Rows.Add({S, I, Px, Width(S), H}); Total += H; };
			TArray<FString> Words;
			L.Text.ParseIntoArray(Words, TEXT(" "), true);
			if (Words.IsEmpty())
			{
				Add(L.Text);  // an empty line keeps its height
				continue;
			}
			FString Row;
			for (const FString& W : Words)
			{
				const FString Next = Row.IsEmpty() ? W : Row + TEXT(" ") + W;
				if (!Row.IsEmpty() && Width(Next) > MaxW)
				{
					Add(Row);
					Row = W;
				}
				else
				{
					Row = Next;
				}
			}
			Add(Row);
		}
		TextH = Total;
	}

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle&, bool) const override
	{
		if (!bOpen)
		{
			return Layer;
		}
		const float Scale = G.Scale;
		const FVector2f Size = G.GetLocalSize() * Scale;
		const float KX = Size.X / 800.0f, KY = Size.Y / 600.0f;
		const FVector2f BoxAt(10.0f * KX, 150.0f * KY), BoxSize(780.0f * KX, 300.0f * KY);
		const FPaintGeometry BoxGeo = G.ToPaintGeometry(BoxSize, FSlateLayoutTransform(1.0f / Scale, BoxAt / Scale));
		Layout(Size);
		// The box clips the text (sizes in pixels: the transform's 1 / Scale undoes the DPI scale).
		Out.PushClip(FSlateClippingZone(BoxGeo));
		float Y = LastY;  // frame points from the box's top
		for (const FRow& R : Rows)
		{
			if (!R.Text.IsEmpty() && Y + R.H > -10.0f && Y < 310.0f)
			{
				const FLine& L = Lines[R.Line];
				const FSlateFontInfo Font = EIUIFont::Info(R.Px);
				const FVector2f At(BoxAt.X + (BoxSize.X - R.W) * 0.5f, BoxAt.Y + Y * KY);
				for (int32 Pass = 0; Pass < (L.bBold ? 2 : 1); ++Pass)
				{
					// No bold face in the UI font: a bold line is drawn twice, a pixel apart.
					FSlateDrawElement::MakeText(Out, Layer + 1, G.ToPaintGeometry(FVector2f(R.W + 8.0f, R.H * KY * 2.0f),
						FSlateLayoutTransform(1.0f / Scale, (At + FVector2f(float(Pass), 0.0f)) / Scale)), R.Text, Font, ESlateDrawEffect::None, L.Color);
				}
			}
			Y += R.H;
		}
		Out.PopClip();
		return Layer + 1;
	}

	virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override
	{
		Close(true);  // any key closes
		return FReply::Handled();
	}

	virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override
	{
		Close(true);
		return FReply::Handled();
	}
};

// res/outro.res: credits.scr's speed and outro.rtf's lines (the edition's
// code page) into the widget; false without the archive (EIEnding.cpp).
bool EIFillCredits(const UObject* Context, SEICredits& Into);
// config/movie.ini's [<Section>] films (Crdtfin, Crdtfout), in order.
TArray<FString> EICreditsMovies(const UObject* Context, const char* Section);
// GameHUD._show_ending -> CreditsPanel "Crdt" on every seat (CL-371): the seat's panel (made once, z 1001 over the
// loop's view) filled from res/outro.res and opened, Movies\Crdt.bik looping silent behind it and music.reg's Credits
// track over it; OnClose gets the panel's close. Without a window, Slate or the game's archives nothing is shown and
// OnClose(false) follows at once (false). False, and nothing called, while the panel is already open. Each seat
// supplies its panel and track slots and its close (the host's CloseCredits, a guest's leave).
struct FEICreditsShown
{
	FString Track;
	float MusicSeconds = 0.0f;
	bool bLoop = false;
};
bool EIStartCredits(UObject& Seat, TSharedPtr<SEICredits>& Panel, TObjectPtr<UAudioComponent>& Music, TFunction<void(bool)> OnClose,
	FEICreditsShown* Shown = nullptr);
// CreditsPanel._close on every seat: the track and the loop stop, [Crdtfout] plays as this seat's own list (not
// broadcast), then Ended (the host's EndAfterCredits, a guest's LeaveToMenu).
void EICloseCredits(UObject& Seat, TObjectPtr<UAudioComponent>& Music, TFunction<void()> Ended);
// The package's graphics SDK credits, translated and wrapped (EIEnding.cpp).
TArray<SEICredits::FLine> EIGraphicsCreditLines();
// music.reg's "common" key (Credits, MainMenu): the stream track's name, else Fallback.
FString EIMusicTrack(const UObject* Context, const char* Key, const FString& Fallback = FString());
// stream/<track>.mp3 decoded (dr_libs) and played as a 2D UI sound, heard while
// the world is paused; null when missing. OutSeconds: its length.
UAudioComponent* EIPlayTrack(UObject* Context, const FString& Track, float Volume, float* OutSeconds = nullptr);
