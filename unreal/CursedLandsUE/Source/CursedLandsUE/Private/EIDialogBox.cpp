#include "EIDialogBox.h"

#include "EIAudioSubsystem.h"
#include "EIBriefings.h"
#include "EICoopFrontend.h"
#include "EIGameData.h"
#include "EIPortraits.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "EIUIFont.h"
#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace
{
// DialogPanel's colours.
const FLinearColor NameColor(FColor(0xff, 0xb3, 0x31));
const FLinearColor NolipsColor(FColor(0xa8, 0xa8, 0xa8));
const FLinearColor NoteColor = FLinearColor::White;

FSlateRect Px(const ei::talk::Frame& F, float X, float Y, float W, float H)
{
	return FSlateRect(F.x(X), F.y(Y), F.x(X) + W * F.k, F.y(Y) + H * F.k);
}
}  // namespace

void SEIDialogBox::Construct(const FArguments&)
{
	SetVisibility(EVisibility::Collapsed);
}

void SEIDialogBox::SetTextures(UTexture2D* Saveload, UTexture2D* Scroll)
{
	bSaveload = Saveload != nullptr;
	bScroll = Scroll != nullptr;
	SaveloadBrush.SetResourceObject(Saveload);
	ScrollBrush.SetResourceObject(Scroll);
}

void SEIDialogBox::ShowBriefing(const FString& VarName, const FString& BriefId, const std::vector<ei::talk::Phrase>& InPhrases, const TArray<FString>& Names)
{
	if (Owner.IsValid())
	{
		Owner->EndActorPoses();
	}
	VarId = VarName;
	Brief = BriefId;
	Phrases = InPhrases;
	Speakers = Names;
	TopicRows.Reset();
	ClearShows();
	Phrase = 0;
	Items.Reset();
	Lines.clear();
	Bar.pos = 0.0f;
	Bar.maxPos = 0.0f;
	Bar.held = 0;
	Mode = EMode::Playing;
	SetShown(true);
	if (Phrases.empty())
	{
		Finish();
		return;
	}
	Show();
}

void SEIDialogBox::ShowStaging()
{
	TopicRows.Reset();
	ClearShows();
	Phrases.clear();
	Items.Reset();
	Lines.clear();
	Mode = EMode::Staging;
	SetShown(true);
}

void SEIDialogBox::ShowTopics(const TArray<FString>& Rows)
{
	if (Mode == EMode::Playing || Mode == EMode::Last)
	{
		return;  // a conversation is running
	}
	VarId.Reset();
	Phrases.clear();
	ClearShows();
	Items.Reset();
	Lines.clear();
	TopicRows = Rows;
	TopicTop = 0;
	Hover = -1;
	TopicBar.maxPos = FMath::Max(0.0f, float(TopicRows.Num() - ei::talk::TopicRows));
	TopicBar.pos = 0.0f;
	TopicBar.held = 0;
	// GitHub #226: CBriefingScreen's click on a village person (game.exe 0x603215) plays buttons\base\click1.wav
	// before opening the topic list (0x608b20). Before, the list opened silently.
	if (Mode != EMode::Topics)
	{
		ClickSound();
		++OpenSounds;
	}
	Mode = EMode::Topics;
	SetShown(true);
}

void SEIDialogBox::Note(const FString& Text)
{
	if (Mode == EMode::Playing || Mode == EMode::Last)
	{
		Append(Text, NoteColor);
	}
}

void SEIDialogBox::Hide()
{
	if (Mode != EMode::Hidden)
	{
		Mode = EMode::Hidden;
		SetShown(false);
	}
	UEIAudioSubsystem::StopSpeech(Owner.Get());
	bVoiced = false;
	ClearShows();
	if (Owner.IsValid())
	{
		Owner->EndActorPoses();  // _end_view
	}
}

void SEIDialogBox::Show(bool bQuick)
{
	const ei::talk::Phrase& P = Phrases[Phrase];
	if (!bQuick && Owner.IsValid())
	{
		Owner->AimCamera(P, Phrase == 0);
		Owner->PoseActors(P, bSkipping);
	}
	// _show_items: quest items only (a #show of an actor is its staging).
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Owner.Get());
	const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
	ei::talk::applyShows(Shows, P.shows, [Db](const std::string& Item) { return Db && Db->find("quest_items", Item); });
	const FString Who = Speakers.IsValidIndex(Phrase) ? Speakers[Phrase] : FString();
	const FString Text = UTF8_TO_TCHAR(P.text.c_str());
	AppendPhrase(Who, Text, P.nolips ? NolipsColor : EIUIFont::TextColor);
	Mode = Phrase >= PhraseCount() - 1 ? EMode::Last : EMode::Playing;
	if (Mode == EMode::Last && !bSkipping && Owner.IsValid())
	{
		for (const FString& Line : Owner->RewardLines(Brief))
		{
			Append(Line, NoteColor);
		}
	}
	// The phrase string's length (5 + name + 2 + 5 + text + 1) x 0.05 s; a
	// voiced phrase lasts until its speech.res line ends instead. Each phrase
	// stops the line before; the skip jumps past them all, the last included.
	Timer = ei::talk::phraseSeconds(Who.Len(), Text.Len(), Phrase == 0);
	bVoiced = false;
	bPhraseOver = false;
	UEIAudioSubsystem::StopSpeech(Owner.Get());
	if (!bQuick && !bSkipping)
	{
		if (const float Seconds = UEIAudioSubsystem::Speech(Owner.Get(), Brief, P.n); Seconds > 0.0f)
		{
			Timer = Seconds;
			bVoiced = true;
			++Voiced;
		}
	}
	++Advanced;
}

void SEIDialogBox::Next()
{
	if (Mode != EMode::Playing && Mode != EMode::Last)
	{
		return;
	}
	if (Phrase >= PhraseCount() - 1)
	{
		Finish();
		return;
	}
	++Phrase;
	Show();
}

void SEIDialogBox::Skip()
{
	if (Mode != EMode::Playing)
	{
		return;
	}
	// Until the last phrase; the skipped ones, the last too, get no reward lines.
	bSkipping = true;
	while (Phrase < PhraseCount() - 1)
	{
		++Phrase;
		Show(Phrase < PhraseCount() - 1);
	}
	bSkipping = false;
	++Skips;
}

void SEIDialogBox::Finish()
{
	const FString Done = VarId;
	Mode = EMode::Hidden;
	SetShown(false);
	UEIAudioSubsystem::StopSpeech(Owner.Get());
	bVoiced = false;
	ClearShows();
	if (Owner.IsValid())
	{
		Owner->EndActorPoses();
	}
	if (Owner.IsValid())
	{
		Owner->OnDone(Done);
	}
}

void SEIDialogBox::PickTopic(int32 Row)
{
	if (Mode != EMode::Topics)
	{
		return;
	}
	ClickSound();
	++Picks;
	Mode = EMode::Hidden;
	SetShown(false);
	if (Owner.IsValid())
	{
		Owner->OnTopic(Row);
	}
}

void SEIDialogBox::AppendPhrase(const FString& Who, const FString& Text, const FLinearColor& Color)
{
	const float GrowFrom = Bar.maxPos;
	if (!Who.IsEmpty())
	{
		AddWords(Who + TEXT(":"), NameColor);
		Items.Add({FString(), FLinearColor::White, 0.0f, true});
	}
	AddText(Text, Color);
	Items.Add({FString(), FLinearColor::White, 0.0f, true});
	Reflow(GrowFrom);
}

void SEIDialogBox::Append(const FString& Text, const FLinearColor& Color)
{
	const float GrowFrom = Bar.maxPos;
	AddText(Text, Color);
	Items.Add({FString(), FLinearColor::White, 0.0f, true});
	Reflow(GrowFrom);
}

void SEIDialogBox::AddText(const FString& Text, const FLinearColor& Color)
{
	TArray<FString> Paragraphs;
	Text.ParseIntoArray(Paragraphs, TEXT("\n"), false);
	for (int32 J = 0; J < Paragraphs.Num(); ++J)
	{
		if (J > 0)
		{
			Items.Add({FString(), FLinearColor::White, 0.0f, true});
		}
		AddWords(Paragraphs[J], Color);
	}
}

void SEIDialogBox::AddWords(const FString& Text, const FLinearColor& Color)
{
	TArray<FString> Words;
	Text.Replace(TEXT("\t"), TEXT(" ")).ParseIntoArray(Words, TEXT(" "), true);
	for (const FString& W : Words)
	{
		Items.Add({W, Color, 0.0f, false});
	}
}

void SEIDialogBox::Reflow(float GrowFrom)
{
	Layout();
	Bar.setPos(Bar.pos + Bar.maxPos - GrowFrom);
}

void SEIDialogBox::Layout()
{
	if (Frame.k <= 0.0f)
	{
		return;
	}
	LaidPx = ei::talk::fontPx(Frame.k);
	const FSlateFontInfo Font = EIUIFont::Info(LaidPx);
	LineHeight = EIUIFont::LineHeight(LaidPx);
	Space = FMath::FloorToFloat(FMath::RoundToFloat(LineHeight) / 3.0f);  // _line_h / 3 (integers)
	const TSharedPtr<FSlateFontMeasure> Measure =
		FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	std::vector<ei::talk::Item> Laid;
	Laid.reserve(Items.Num());
	for (FItem& It : Items)
	{
		if (!It.bNewline)
		{
			It.Width = Measure.IsValid() ? float(Measure->Measure(It.Text, Font).X) : float(It.Text.Len() * LaidPx) * 0.5f;
		}
		Laid.push_back({std::string(), It.Width, It.bNewline});
	}
	Lines = ei::talk::layout(Laid, ei::talk::PhraseTextWidth * Frame.k, Space);
	Bar.maxPos = FMath::Max(0.0f, float(Lines.size()) * LineHeight - ei::talk::PhraseText.h * Frame.k);
	Bar.unit = 1.0f / Frame.k;  // pixels <-> 800-space units for the speed and thumb
	Bar.setPos(Bar.pos);
}

void SEIDialogBox::TickPanel(float Dt, const FVector2D& ViewportSize)
{
	if (Mode == EMode::Hidden || ViewportSize.X <= 0.0 || ViewportSize.Y <= 0.0)
	{
		ClearShows();
		return;
	}
	const ei::talk::Frame F = ei::talk::fitFrame(float(ViewportSize.X), float(ViewportSize.Y));
	if (F.k != Frame.k || F.ox != Frame.ox || F.oy != Frame.oy)
	{
		// _relayout: a view at the end stays there, else at its fraction.
		Frame = F;
		const bool bAtEnd = Bar.pos >= Bar.maxPos;
		const float Fraction = Bar.pos / FMath::Max(1.0f, Bar.maxPos);
		Layout();
		Bar.setPos(bAtEnd ? Bar.maxPos : Fraction * Bar.maxPos);
	}
	TickShows();
	ei::hud::ScrollBar& B = ActiveBar();
	if (B.held >= 2 && B.hold(Dt))
	{
		AfterScroll();
	}
	if (Mode == EMode::Playing || Mode == EMode::Last)
	{
		// The last phrase's time (or voice) up: its speaker's lips stop (_end_actor_speech). A voiced phrase follows
		// its playback when there is one to follow (AUD-7f21755: before, the line's predicted length).
		const bool bFollow = bVoiced && UEIAudioSubsystem::FollowsSpeech(Owner.Get());
		const bool bHeld = bFollow && UEIAudioSubsystem::SpeechHeld(Owner.Get());
		const bool bWasRunning = !bPhraseOver;
		Timer -= Dt;
		bPhraseOver = ei::talk::phraseOver(bVoiced, bFollow, bHeld, Timer);
		if (bPhraseOver && Mode == EMode::Playing)
		{
			Next();
		}
		else if (bPhraseOver && bWasRunning && Owner.IsValid())
		{
			Owner->EndActorSpeech();
		}
	}
}

void SEIDialogBox::TickShows()
{
	// _layout_shows: each item's figure at its slot, k pixels a point.
	AEIPortraits* Stage = Shows.empty() || !Owner.IsValid() ? nullptr : AEIPortraits::Get(Owner->GetWorld());
	if (!Stage)
	{
		ClearShows();
		return;
	}
	TSet<int32> Cells;
	ShowViews.Reset();
	for (int32 I = 0; I < int32(Shows.size()); ++I)
	{
		const ei::talk::ItemShow& S = Shows[I];
		const ei::hud::ItemPlace P = ei::talk::showPlace(S.slot, Frame);
		Cells.Add(ShowSlotBase + I);
		if (UMaterialInstanceDynamic* M = Stage->ItemView(ShowSlotBase + I, UTF8_TO_TCHAR(S.item.c_str()), P, Frame.k))
		{
			FShowView& V = ShowViews.AddDefaulted_GetRef();
			V.Slot = S.slot;
			V.Pixels = P.pixels;
			V.Brush.SetResourceObject(M);
			V.Brush.ImageSize = FVector2D(P.pixels.w, P.pixels.h);
			V.Brush.DrawAs = ESlateBrushDrawType::Image;
		}
	}
	Stage->RetainItems(ShowSlotBase, ShowSlotBase + 64, Cells);
	bShowCells = true;
	ShowFigures = FMath::Max(ShowFigures, ShowViews.Num());
}

void SEIDialogBox::ClearShows()
{
	Shows.clear();
	ShowViews.Reset();
	if (bShowCells)
	{
		bShowCells = false;
		if (AEIPortraits* Stage = Owner.IsValid() ? AEIPortraits::Find(Owner->GetWorld()) : nullptr)
		{
			Stage->RetainItems(ShowSlotBase, ShowSlotBase + 64, {});
		}
	}
}

TArray<FString> SEIDialogBox::LineTexts() const
{
	TArray<FString> Out;
	for (const ei::talk::Line& L : Lines)
	{
		FString S;
		for (int32 I = L.from; I < L.to && I < Items.Num(); ++I)
		{
			if (!Items[I].bNewline)
			{
				S += (S.IsEmpty() ? TEXT("") : TEXT(" ")) + Items[I].Text;
			}
		}
		Out.Add(S);
	}
	return Out;
}

void SEIDialogBox::SetShown(bool bOn)
{
	SetVisibility(bOn ? EVisibility::Visible : EVisibility::Collapsed);
	if (FSlateApplication::IsInitialized())
	{
		if (bOn)
		{
			FSlateApplication::Get().SetKeyboardFocus(SharedThis(this));
		}
		else if (HasAnyUserFocus().IsSet() || HasMouseCapture())
		{
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
		}
	}
	if (Owner.IsValid())
	{
		Owner->OnShown(bOn);
	}
}

FVector2f SEIDialogBox::To800(const FGeometry& G, const FPointerEvent& E) const
{
	const FVector2f Local = G.AbsoluteToLocal(E.GetScreenSpacePosition()) * G.Scale;
	const FVector2f Size = G.GetLocalSize() * G.Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	return FVector2f(F.toX(Local.X), F.toY(Local.Y));
}

void SEIDialogBox::AfterScroll()
{
	if (Mode == EMode::Topics)
	{
		TopicTop = FMath::Clamp(FMath::RoundToInt(TopicBar.pos), 0, FMath::Max(0, TopicRows.Num() - ei::talk::TopicRows));
	}
}

void SEIDialogBox::ClickSound() const
{
	if (Owner.IsValid())
	{
		UEIAudioSubsystem::Ui(Owner.Get(), TEXT("buttons\\base\\click1.wav"));
	}
}

FReply SEIDialogBox::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (Mode == EMode::Hidden)
	{
		return FReply::Unhandled();
	}
	if (E.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Handled();
	}
	const FVector2f P = To800(G, E);
	if (Mode == EMode::Topics)
	{
		// TopicList over the panel: a row picks its topic.
		const int32 Row = ei::talk::topicAt(P.X, P.Y, TopicTop, TopicRows.Num());
		if (Row >= 0)
		{
			PickTopic(Row);
			return FReply::Handled();
		}
	}
	ei::hud::ScrollBar& B = ActiveBar();
	if (B.maxPos > 0.0f && B.press(P.X, P.Y))
	{
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}
	if (Mode == EMode::Playing || Mode == EMode::Last)
	{
		ClickSound();
		++Clicks;
		Next();
	}
	return FReply::Handled();
}

FReply SEIDialogBox::OnMouseButtonUp(const FGeometry& G, const FPointerEvent& E)
{
	if (E.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		Bar.held = 0;
		TopicBar.held = 0;
	}
	FReply Reply = Mode == EMode::Hidden ? FReply::Unhandled() : FReply::Handled();
	return HasMouseCapture() ? FReply::Handled().ReleaseMouseCapture() : Reply;
}

FReply SEIDialogBox::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	if (Mode == EMode::Hidden)
	{
		return FReply::Unhandled();
	}
	const FVector2f P = To800(G, E);
	if (Mode == EMode::Topics)
	{
		Hover = ei::talk::topicAt(P.X, P.Y, TopicTop, TopicRows.Num());
	}
	ei::hud::ScrollBar& B = ActiveBar();
	if (B.held == 1)
	{
		B.drag(P.Y);
		AfterScroll();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SEIDialogBox::OnMouseWheel(const FGeometry& G, const FPointerEvent& E)
{
	if (Mode == EMode::Hidden)
	{
		return FReply::Unhandled();
	}
	// 20 units a notch over the phrase box only; the topics have no wheel.
	const FVector2f P = To800(G, E);
	if (Mode != EMode::Topics && ei::talk::PhraseWheel.contains(P.X, P.Y))
	{
		const float D = E.GetWheelDelta() > 0.0f ? -1.0f : 1.0f;
		Bar.setPos(Bar.pos + D * 20.0f / Bar.unit);
	}
	return FReply::Handled();
}

FReply SEIDialogBox::OnKeyDown(const FGeometry& G, const FKeyEvent& E)
{
	if (Mode == EMode::Hidden)
	{
		return FReply::Unhandled();
	}
	const FKey Key = E.GetKey();
	// A held Space fast-forwards one phrase a repeat, stopping at the last.
	if (E.IsRepeat() && !(Key == EKeys::SpaceBar && Mode == EMode::Playing && Phrase < PhraseCount() - 1))
	{
		return FReply::Handled();
	}
	// dialog_panel.gd: in a network game Enter opens the chat line (not the next phrase) and Backspace clears it.
	if ((Key == EKeys::Enter || Key == EKeys::BackSpace) && UEICoopFrontend::ChatKey(Owner.Get(), E))
	{
		return FReply::Handled();
	}
	if (Key == EKeys::Enter || Key == EKeys::Escape)
	{
		if (Mode == EMode::Playing)
		{
			ClickSound();
			Skip();
		}
		else if (Mode == EMode::Last)
		{
			ClickSound();
			Finish();
		}
		else if (Mode == EMode::Topics && Key == EKeys::Escape)
		{
			Mode = EMode::Hidden;
			SetShown(false);
		}
		// Esc while the actors walk to their marks places them at once, as Space does (and the pad's pause): the
		// original's walk-in skip (GitHub #134). The conversation then starts at its first phrase.
		else if (Mode == EMode::Staging && Key == EKeys::Escape && Owner.IsValid())
		{
			Owner->SkipStaging();
		}
		return FReply::Handled();
	}
	if (Key == EKeys::SpaceBar)
	{
		if (Mode == EMode::Playing || Mode == EMode::Last)
		{
			ClickSound();
			++Clicks;
			Next();
		}
		else if (Mode == EMode::Staging && Owner.IsValid())
		{
			Owner->SkipStaging();
		}
		return FReply::Handled();
	}
	// GameHUD.blocks_input: while the box is up no key reaches the field.
	return FReply::Handled();
}

int32 SEIDialogBox::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
	const FWidgetStyle&, bool) const
{
	if (Mode == EMode::Hidden || Mode == EMode::Staging)
	{
		return Layer;
	}
	// Viewport pixels to the widget's local space (its scale is the DPI's).
	const float Scale = G.Scale;
	const FVector2f Abs = G.GetAbsolutePosition();
	const FVector2f Size = G.GetLocalSize() * Scale;
	const ei::talk::Frame F = ei::talk::fitFrame(Size.X, Size.Y);
	const float K = F.k;
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	auto At = [&](const FSlateRect& R)
	{
		return G.ToPaintGeometry(FVector2f(R.Right - R.Left, R.Bottom - R.Top), FSlateLayoutTransform(1.0f / Scale, FVector2f(R.Left / Scale, R.Top / Scale)));
	};
	auto Box = [&](const ei::talk::Rect& R, const FLinearColor& Color, int32 L)
	{
		FSlateDrawElement::MakeBox(Out, L, At(Px(F, R.x, R.y, R.w, R.h)), White, ESlateDrawEffect::None, Color);
	};
	// A textured quad: viewport-pixel corners and their texture coordinates.
	auto Quad = [&](const FSlateBrush& Brush, const float* X, const float* Y, const float* U, const float* V, int32 L)
	{
		const FSlateResourceHandle Handle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(Brush);
		TArray<FSlateVertex> Verts;
		for (int32 I = 0; I < 4; ++I)
		{
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(FSlateRenderTransform(), FVector2f(Abs.X + X[I], Abs.Y + Y[I]),
				FVector2f(U[I], V[I]), FColor::White));
		}
		const TArray<SlateIndex> Indices = {0, 1, 2, 0, 2, 3};
		FSlateDrawElement::MakeCustomVerts(Out, L, Handle, Verts, Indices, nullptr, 0, 0);
	};
	// _frame: four mitred "saveload" strips (the sheet's v counted in the flipped image).
	auto DrawFrame = [&](const ei::talk::Rect& R, int32 L)
	{
		if (!bSaveload)
		{
			const FLinearColor C(0.55f, 0.5f, 0.4f);
			Box({R.x, R.y, R.w, 5}, C, L);
			Box({R.x, R.y + R.h - 5, R.w, 5}, C, L);
			Box({R.x, R.y + 5, 5, R.h - 10}, C, L);
			Box({R.x + R.w - 5, R.y + 5, 5, R.h - 10}, C, L);
			return;
		}
		for (const ei::talk::Quad& Q : ei::talk::frameQuads(R))
		{
			float X[4], Y[4], U[4], V[4];
			for (int32 I = 0; I < 4; ++I)
			{
				X[I] = F.x(Q.x[I]);
				Y[I] = F.y(Q.y[I]);
				U[I] = Q.u[I] / 256.0f;
				V[I] = 1.0f - Q.v[I] / 256.0f;
			}
			Quad(SaveloadBrush, X, Y, U, V, L);
		}
	};
	// paint_bar: the "Scrollbar" track, arrows and thumb; hidden while nothing scrolls.
	auto DrawBar = [&](const ei::hud::ScrollBar& B, int32 L)
	{
		if (B.maxPos <= 0.0f)
		{
			return;
		}
		auto Tile = [&](const ei::hud::Rect& R, float U, float V, float UW, float VH, bool bFlip)
		{
			if (!bScroll)
			{
				Box({R.x, R.y, R.w, R.h}, bFlip || UW > 30 ? FLinearColor(FColor(0x90, 0x60, 0x20)) : FLinearColor(FColor(0x48, 0x33, 0x13)), L);
				return;
			}
			const float V0 = 1.0f - V / 256.0f, V1 = 1.0f - (V + VH) / 256.0f;
			const float Top = bFlip ? V1 : V0, Bottom = bFlip ? V0 : V1;
			const float X[4] = {F.x(R.x), F.x(R.x + R.w), F.x(R.x + R.w), F.x(R.x)};
			const float Y[4] = {F.y(R.y), F.y(R.y), F.y(R.y + R.h), F.y(R.y + R.h)};
			const float Us[4] = {U / 256.0f, (U + UW) / 256.0f, (U + UW) / 256.0f, U / 256.0f};
			const float Vs[4] = {Top, Top, Bottom, Bottom};
			Quad(ScrollBrush, X, Y, Us, Vs, L);
		};
		Tile(B.trackRect(), 8, 4, 24, 248, false);
		Tile(B.upRect(), 40, 128, 40, 48, true);
		Tile(B.downRect(), 40, 128, 40, 48, false);
		Tile(B.thumbRect(), 40, 8, 40, 112, false);
	};
	const int32 Px800 = ei::talk::fontPx(K);
	const FSlateFontInfo Font = EIUIFont::Info(Px800);
	const float Shadow = ei::talk::shadowPx(K);
	auto Text = [&](const FString& S, float X, float Y, const FLinearColor& Color, int32 L)
	{
		const FSlateRect R(X + Shadow, Y + Shadow, X + Shadow + 4.0f * float(Px800) * float(S.Len() + 1), Y + Shadow + 2.0f * float(Px800));
		FSlateDrawElement::MakeText(Out, L, At(R), S, Font, ESlateDrawEffect::None, EIUIFont::ShadowColor);
		const FSlateRect T(X, Y, R.Right - Shadow, R.Bottom - Shadow);
		FSlateDrawElement::MakeText(Out, L + 1, At(T), S, Font, ESlateDrawEffect::None, Color);
	};
	auto Clip = [&](const FSlateRect& R)
	{
		Out.PushClip(FSlateClippingZone(FSlateRect(Abs.X + R.Left, Abs.Y + R.Top, Abs.X + R.Right, Abs.Y + R.Bottom)));
	};
	if (Mode == EMode::Topics)
	{
		Box(ei::talk::TopicBox, FLinearColor(0.0f, 0.0f, 0.0f, 0x80 / 255.0f), Layer);
		DrawFrame(ei::talk::TopicFrame, Layer + 1);
		DrawBar(TopicBar, Layer + 1);
		// Row i's " " + title in (215, 442 + 24 i, 365 x 22), the hovered one white.
		for (int32 I = 0; I < ei::talk::TopicRows; ++I)
		{
			const int32 N = TopicTop + I;
			if (N >= TopicRows.Num())
			{
				break;
			}
			const ei::talk::Rect R = ei::talk::topicText(I);
			const FSlateRect Rr = Px(F, R.x, R.y, R.w, R.h);
			Clip(Rr);
			Text(TEXT(" ") + TopicRows[N], Rr.Left, Rr.Top, N == Hover ? FLinearColor::White : EIUIFont::TextColor, Layer + 2);
			Out.PopClip();
		}
		return Layer + 4;
	}
	// _draw_shows / the item views, under the box: slots 0..6 on a black
	// square in a saveload frame, from slot 8 on translucent.
	for (const ei::talk::ItemShow& S : Shows)
	{
		if (ei::talk::showBacked(S.slot))
		{
			Box(ei::talk::showSquare(S.slot), FLinearColor(0.0f, 0.0f, 0.0f, 0xa0 / 255.0f), Layer);
			DrawFrame(ei::talk::showFrame(S.slot), Layer + 1);
		}
	}
	for (const FShowView& V : ShowViews)
	{
		FSlateDrawElement::MakeBox(Out, Layer + 2, At(FSlateRect(V.Pixels.x, V.Pixels.y, V.Pixels.x + V.Pixels.w, V.Pixels.y + V.Pixels.h)), &V.Brush,
			AEIPortraits::SlateEffect, FLinearColor(1.0f, 1.0f, 1.0f, ei::talk::showAlpha(V.Slot)));
	}
	Layer += 3;
	Box(ei::talk::PhraseBox, FLinearColor(0.0f, 0.0f, 0.0f, 0xa0 / 255.0f), Layer);
	DrawFrame(ei::talk::PhraseFrame, Layer + 1);
	DrawBar(Bar, Layer + 1);
	if (Lines.empty() || LaidPx != Px800 || LineHeight <= 0.0f)
	{
		return Layer + 2;  // laid out at the next tick
	}
	// The words placed with the justified gap or a space, the view scrolled by the bar.
	const FSlateRect View = Px(F, ei::talk::PhraseText.x, ei::talk::PhraseText.y, ei::talk::PhraseTextWidth, ei::talk::PhraseText.h);
	Clip(View);
	float Y = View.Top - Bar.pos;
	for (const ei::talk::Line& L : Lines)
	{
		if (Y + LineHeight < View.Top)
		{
			Y += LineHeight;
			continue;
		}
		if (Y > View.Bottom)
		{
			break;
		}
		float X = View.Left;
		for (int32 I = L.from; I < L.to && I < Items.Num(); ++I)
		{
			if (!Items[I].bNewline)
			{
				Text(Items[I].Text, X, Y, Items[I].Color, Layer + 2);
				X += Items[I].Width + L.gap;
			}
		}
		Y += LineHeight;
	}
	Out.PopClip();
	return Layer + 4;
}

bool SEIDialogBox::PadPress(const FString& Action, bool bDown, bool bRepeat)
{
	if (Mode == EMode::Hidden)
	{
		return false;
	}
	if (Mode == EMode::Topics)
	{
		const int32 N = TopicRows.Num();
		if ((Action == TEXT("up") || Action == TEXT("down")) && (bDown || bRepeat) && N > 0)
		{
			Hover = Hover < 0 ? 0 : FMath::Clamp(Hover + (Action == TEXT("down") ? 1 : -1), 0, N - 1);
			if (Hover < TopicTop) TopicTop = Hover;
			else if (Hover >= TopicTop + ei::talk::TopicRows) TopicTop = Hover - ei::talk::TopicRows + 1;
			TopicBar.pos = float(TopicTop);
			return true;
		}
		if (Action == TEXT("interact"))
		{
			if (bDown && Hover >= 0) PickTopic(Hover);
			else if (bDown) Hover = 0;
			return true;
		}
		return false;
	}
	if (Action == TEXT("interact") && (Mode == EMode::Playing || Mode == EMode::Last))
	{
		if (bDown)
		{
			ClickSound();
			++Clicks;
			Next();
		}
		return true;
	}
	if (Action == TEXT("pause") && bDown)
	{
		if (Mode == EMode::Staging && Owner.IsValid()) Owner->SkipStaging();
		else if (Mode == EMode::Playing) { ClickSound(); Skip(); }
		else if (Mode == EMode::Last) { ClickSound(); Finish(); }
		return true;
	}
	return false;
}

void SEIDialogBox::PadRightStick(float Y, float Dt)
{
	if (Mode == EMode::Hidden || Mode == EMode::Topics || FMath::Abs(Y) < 0.3f)
	{
		return;
	}
	Bar.setPos(Bar.pos + Y * 300.0f * Dt / Bar.unit);
}
