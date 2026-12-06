// The guide's "Getting started" section (ui/wiki_panel.gd, game/wiki_catalog.gd
// refresh_guides / _recent_hints, game/tutorial_guide.gd article).
#include "EIGuide.h"

#include "EIAudioSubsystem.h"
#include "EIFormats_tutorial.h"
#include "EIGameData.h"
#include "EIPlayerController.h"
#include "EIText.h"
#include "EITutorial.h"
#include "EIUIFont.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace
{
const FLinearColor GuidePlate(FColor(0x21, 0x1b, 0x11));
const FLinearColor GuideFrameColor(FColor(0x82, 0x73, 0x4a));
const FLinearColor GuideHeading(FColor(0xdf, 0xc5, 0x76));
const FLinearColor GuideBody(FColor(0xff, 0xf9, 0xbb));

// TutorialGuide.pages through GameData.text("tutor " + key).
std::vector<ei::tutorial::ResolvedPage> GuidePages(const UObject* Context, const std::string& Id)
{
	std::vector<ei::tutorial::ResolvedPage> Out;
	UEIGameDataSubsystem* Data = Context ? UEIGameDataSubsystem::Get(Context) : nullptr;
	if (!Data || !Data->IsOpen())
	{
		return Out;
	}
	std::string TitleKey;
	for (const ei::tutorial::Page& P : ei::tutorial::pages(Data->Game().text("tutorial " + Id), TitleKey))
	{
		std::string Head = Data->Game().text("tutor " + P.headKey), Text = Data->Game().text("tutor " + P.textKey);
		Head.erase(Head.find_last_not_of(" \t\r\n") + 1);
		Out.push_back({Head, Text});
	}
	return Out;
}
}  // namespace

void SEIGuide::Construct(const FArguments&)
{
	SetVisibility(EVisibility::Collapsed);
}

FString SEIGuide::EntryTitle(const FString& Id) const
{
	if (Id == TEXT("recent"))
	{
		return EIText::T(TEXT("Recent hints"));
	}
	const ei::tutorial::Topic* T = ei::tutorial::topic(TCHAR_TO_UTF8(*Id));
	return T ? EIText::T(UTF8_TO_TCHAR(T->title)) : EIText::T(TEXT("Archived hint"));
}

void SEIGuide::Open(const FString& Key)
{
	const UObject* Context = World.Get();
	ei::tutorial::Progress& P = EITutorial::Progress();
	Entries.Reset();
	for (const std::string& Id : ei::tutorial::guideEntries(P, [Context](const std::string& I) { return EITutorial::Available(Context, I); }))
	{
		Entries.Add(UTF8_TO_TCHAR(Id.c_str()));
	}
	FString Id = Key;
	Id.RemoveFromStart(TEXT("guide/"));
	if (!bUp)
	{
		Pause.Acquire(World.Get());
	}
	bUp = true;
	++Opens;
	ListScroll = 0.0f;
	SetVisibility(EVisibility::Visible);
	Select(Entries.Contains(Id) ? Id : FString(TEXT("recent")));
	RevealCurrent();  // AUD-ee99d5e: a late topic opened directly is in view
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
	}
}

void SEIGuide::Close()
{
	if (!bUp)
	{
		return;
	}
	bUp = false;
	SetVisibility(EVisibility::Collapsed);
	Pause.Release(World.Get());
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
	UEIAudioSubsystem::Ui(World.Get(), TEXT("buttons\\messbox\\cancel.wav"));
}

void SEIGuide::Select(const FString& Id)
{
	Current = Id;
	ArticleScroll = 0.0f;
	LinesFor.Reset();
	++Selections;
	// WikiPanel.navigate: a guide topic read.
	if (Id != TEXT("recent"))
	{
		ei::tutorial::record(EITutorial::Progress(), TCHAR_TO_UTF8(*Id), "read");
		EITutorial::Save();
	}
}

void SEIGuide::RevealCurrent()
{
	bRevealCurrent = true;
	if (LastSize.X <= 0.0f || LastSize.Y <= 0.0f)
	{
		return;  // the painter's size first
	}
	bRevealCurrent = false;
	const FFrame F = Layout(LastSize);
	ListScroll = ei::tutorial::guideListScroll(Entries.IndexOfByKey(Current), ListScroll, F.EntryH, 4.0f * F.K, F.List.GetSize().Y,
		Entries.Num());
}

void SEIGuide::Arrange(const FVector2f& Size)
{
	LastSize = Size;
	if (bRevealCurrent)
	{
		RevealCurrent();
	}
}

bool SEIGuide::EntryShown(int32 I) const
{
	const FFrame F = Layout(LastSize);
	const float Y = F.List.Min.Y + 4.0f * F.K + float(I) * F.EntryH - ListScroll;
	return Entries.IsValidIndex(I) && Y >= F.List.Min.Y - 0.01f && Y + F.EntryH <= F.List.Max.Y + 0.01f;
}

SEIGuide::FFrame SEIGuide::Layout(const FVector2f& Size) const
{
	FFrame F;
	F.K = FMath::Max(1.0f, Size.Y / 600.0f);
	const float K = F.K;
	const float W = FMath::Min(760.0f, Size.X / K - 40.0f) * K, H = FMath::Min(500.0f, Size.Y / K - 40.0f) * K;
	const FVector2f Min((Size.X - W) * 0.5f, (Size.Y - H) * 0.5f);
	F.Panel = FBox2f(Min, Min + FVector2f(W, H));
	F.Px = FMath::Max(8, FMath::RoundToInt(15.0f * K));
	F.HeadPx = FMath::Max(9, FMath::RoundToInt(18.0f * K));
	F.LineH = EIUIFont::LineHeight(F.Px);
	F.EntryH = F.LineH + 4.0f * K;
	const float Pad = 14.0f * K, Top = Min.Y + 40.0f * K;
	// The list beside the article, or above it in a narrow (portrait) window (AUD-3b9ca73: the article's width went
	// negative at 360x800).
	const ei::tutorial::GuideColumns C = ei::tutorial::guideColumns(Min.X + Pad, Top, F.Panel.Max.X - Pad, F.Panel.Max.Y - Pad,
		Pad, 210.0f * K, 280.0f * K);
	F.List = FBox2f(FVector2f(C.listX0, C.listY0), FVector2f(C.listX1, C.listY1));
	F.Article = FBox2f(FVector2f(C.articleX0, C.articleY0), FVector2f(C.articleX1, C.articleY1));
	F.Close = FBox2f(FVector2f(F.Panel.Max.X - 8.0f * K - 28.0f * K, Min.Y + 8.0f * K), FVector2f(F.Panel.Max.X - 8.0f * K, Min.Y + 32.0f * K));
	return F;
}

void SEIGuide::Build(const FFrame& F) const
{
	const float Width = F.Article.GetSize().X - 16.0f * F.K;  // the text's 8 units each side
	if (LinesFor == Current && LinesWidth == Width && LinesPx == F.Px)
	{
		return;
	}
	LinesFor = Current;
	LinesWidth = Width;
	LinesPx = F.Px;
	Lines.Reset();
	auto Add = [this, Width](const FString& S, int32 Px, bool bHeading, const FString& Link = FString())
	{
		TArray<FString> Parts;
		S.ParseIntoArray(Parts, TEXT("\n"), false);
		for (const FString& Part : Parts)
		{
			for (const FString& L : EITutorial::WrapText(Part.TrimEnd(), Width, Px))
			{
				FLine Line;
				Line.Text = L;
				Line.bHeading = bHeading;
				Line.Link = Link;
				Lines.Add(Line);
			}
		}
	};
	auto Gap = [this] { Lines.AddDefaulted(); };
	FLine Title;
	Title.Text = EntryTitle(Current);
	Title.bTitle = true;
	Lines.Add(Title);
	Gap();
	if (Current == TEXT("recent"))
	{
		// _recent_hints: the met topics as links, the latest first.
		bool bAny = false;
		for (const std::string& Id : ei::tutorial::recent(EITutorial::Progress()))
		{
			const FString I = UTF8_TO_TCHAR(Id.c_str());
			if (Entries.Contains(I))
			{
				Add(EntryTitle(I), F.Px, true, I);
				bAny = true;
			}
		}
		if (!bAny)
		{
			Add(EIText::T(TEXT("No hints yet. Browse Getting started to learn at your own pace.")), F.Px, false);
		}
	}
	else
	{
		const std::string Id = TCHAR_TO_UTF8(*Current);
		const FString Key = AEIPlayerController::OptionKeys(TEXT("tutorial_script"));
		// TutorialGuide.article for the device and bindings in use (AUD-69bc865).
		for (const ei::tutorial::Block& B : ei::tutorial::article(Id, GuidePages(World.Get(), Id), EITutorial::DeviceFor(World.Get())))
		{
			const FString Text = UTF8_TO_TCHAR(B.text.c_str());
			switch (B.kind)
			{
			case ei::tutorial::Block::Text:
				Add(EITutorial::Say(B.text, B.args), F.Px, false);
				break;
			case ei::tutorial::Block::Help:
				Add(EIText::T(*Text).Replace(TEXT("%s"), *(Key.IsEmpty() ? FString(TEXT("?")) : Key)), F.Px, false);
				break;
			case ei::tutorial::Block::Heading:
				Gap();
				Add(EIText::T(*Text), F.Px, true);
				break;
			case ei::tutorial::Block::PageHeading:
				if (!Text.IsEmpty())
				{
					Gap();
					Add(Text, F.Px, true);
				}
				break;
			case ei::tutorial::Block::PageText:
				Add(Text, F.Px, false);
				break;
			}
			if (B.kind == ei::tutorial::Block::Text || B.kind == ei::tutorial::Block::PageText)
			{
				Gap();
			}
		}
	}
	SEIGuide* Self = const_cast<SEIGuide*>(this);
	Self->ArticleLines.Reset();
	for (const FLine& L : Lines)
	{
		if (!L.Text.IsEmpty())
		{
			Self->ArticleLines.Add(L.Text);
		}
	}
}

int32 SEIGuide::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&,
	bool) const
{
	if (!bUp)
	{
		return Layer;
	}
	const float Scale = G.Scale;
	const FVector2f Size = FVector2f(G.GetLocalSize()) * Scale;
	const_cast<SEIGuide*>(this)->Arrange(Size);
	const FFrame F = Layout(Size);
	Build(F);
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
	auto Box = [&](const FBox2f& B, const FLinearColor& Col, int32 Lr)
	{
		FSlateDrawElement::MakeBox(Out, Lr, G.ToPaintGeometry(B.GetSize(), FSlateLayoutTransform(1.0f / Scale, B.Min / Scale)), White, ESlateDrawEffect::None, Col);
	};
	auto Text = [&](const FString& S, float X, float Y, int32 Px, const FLinearColor& Col, int32 Lr)
	{
		const FSlateFontInfo Font = EIUIFont::Info(Px);
		const FVector2f Sz(EITutorial::TextWidth(S, Px) + 8.0f, EIUIFont::LineHeight(Px) * 2.0f);
		FSlateDrawElement::MakeText(Out, Lr, G.ToPaintGeometry(Sz, FSlateLayoutTransform(1.0f / Scale, FVector2f(X + 1.0f, Y + 1.0f) / Scale)), S, Font,
			ESlateDrawEffect::None, FLinearColor(0.0f, 0.0f, 0.0f, 0.6f));
		FSlateDrawElement::MakeText(Out, Lr + 1, G.ToPaintGeometry(Sz, FSlateLayoutTransform(1.0f / Scale, FVector2f(X, Y) / Scale)), S, Font,
			ESlateDrawEffect::None, Col);
	};
	auto Frame = [&](const FBox2f& R, int32 Lr)
	{
		Box(FBox2f(R.Min, FVector2f(R.Max.X, R.Min.Y + 1.0f)), GuideFrameColor, Lr);
		Box(FBox2f(FVector2f(R.Min.X, R.Max.Y - 1.0f), R.Max), GuideFrameColor, Lr);
		Box(FBox2f(R.Min, FVector2f(R.Min.X + 1.0f, R.Max.Y)), GuideFrameColor, Lr);
		Box(FBox2f(FVector2f(R.Max.X - 1.0f, R.Min.Y), R.Max), GuideFrameColor, Lr);
	};
	// The whole view dimmed; the plate with its frame (the left 3 px), the title and x.
	Box(FBox2f(FVector2f::ZeroVector, Size), FLinearColor(0.0f, 0.0f, 0.0f, 0.45f), Layer);
	Box(F.Panel, GuidePlate.CopyWithNewOpacity(float(0xf5) / 255.0f), Layer + 1);
	Frame(F.Panel, Layer + 2);
	Box(FBox2f(F.Panel.Min, FVector2f(F.Panel.Min.X + 3.0f, F.Panel.Max.Y)), GuideFrameColor, Layer + 2);
	const float K = F.K;
	Text(EIText::T(TEXT("Getting started")), F.Panel.Min.X + 14.0f * K, F.Panel.Min.Y + 8.0f * K, F.HeadPx, GuideHeading, Layer + 3);
	Box(F.Close, GuidePlate.CopyWithNewOpacity(float(0xe8) / 255.0f), Layer + 2);
	Frame(F.Close, Layer + 3);
	const FString X = TEXT("×");
	Text(X, F.Close.Min.X + (F.Close.GetSize().X - EITutorial::TextWidth(X, F.Px)) * 0.5f, F.Close.Min.Y + (F.Close.GetSize().Y - F.LineH) * 0.5f, F.Px,
		GuideHeading, Layer + 3);
	Frame(F.List, Layer + 2);
	Frame(F.Article, Layer + 2);
	// The entries (the chosen one lit, the hovered one faintly), clipped to the list.
	auto Clip = [&](const FBox2f& B) { return FSlateClippingZone(G.ToPaintGeometry(B.GetSize(), FSlateLayoutTransform(1.0f / Scale, B.Min / Scale))); };
	Out.PushClip(Clip(F.List));
	for (int32 I = 0; I < Entries.Num(); ++I)
	{
		const float Y = F.List.Min.Y + 4.0f * K + float(I) * F.EntryH - ListScroll;
		if (Y + F.EntryH < F.List.Min.Y || Y > F.List.Max.Y)
		{
			continue;
		}
		const FBox2f Row(FVector2f(F.List.Min.X + 2.0f, Y), FVector2f(F.List.Max.X - 2.0f, Y + F.EntryH));
		if (Entries[I] == Current || I == Hover)
		{
			Box(Row, GuideFrameColor.CopyWithNewOpacity(Entries[I] == Current ? 0.45f : 0.2f), Layer + 3);
		}
		const TArray<FString> Fit = EITutorial::WrapText(EntryTitle(Entries[I]), F.List.GetSize().X - 16.0f * K, F.Px);
		Text(Fit.IsEmpty() ? FString() : Fit[0], Row.Min.X + 6.0f * K, Y + 2.0f * K, F.Px, Entries[I] == Current ? GuideHeading : GuideBody, Layer + 4);
	}
	Out.PopClip();
	// The article, clipped and scrolled.
	Out.PushClip(Clip(F.Article));
	float Y = F.Article.Min.Y + 6.0f * K - ArticleScroll;
	for (const FLine& L : Lines)
	{
		const int32 Px = L.bTitle ? F.HeadPx : F.Px;
		const float H = L.Text.IsEmpty() ? F.LineH * 0.5f : EIUIFont::LineHeight(Px);
		if (!L.Text.IsEmpty() && Y + H >= F.Article.Min.Y && Y <= F.Article.Max.Y)
		{
			Text(L.Text, F.Article.Min.X + 8.0f * K, Y, Px, L.bTitle || L.bHeading ? GuideHeading : GuideBody, Layer + 3);
		}
		Y += H;
	}
	Out.PopClip();
	return Layer + 6;
}

void SEIGuide::ClickAt(const FVector2f& P)
{
	const FFrame F = Layout(LastSize);
	if (F.Close.IsInside(P))
	{
		Close();
		return;
	}
	if (F.List.IsInside(P))
	{
		const int32 I = FMath::FloorToInt((P.Y - F.List.Min.Y - 4.0f * F.K + ListScroll) / F.EntryH);
		if (Entries.IsValidIndex(I) && Entries[I] != Current)
		{
			UEIAudioSubsystem::Ui(World.Get(), TEXT("buttons\\save\\select.wav"));
			Select(Entries[I]);
		}
		return;
	}
	if (F.Article.IsInside(P))
	{
		// A recent hint's link.
		float Y = F.Article.Min.Y + 6.0f * F.K - ArticleScroll;
		for (const FLine& L : Lines)
		{
			const float H = L.Text.IsEmpty() ? F.LineH * 0.5f : EIUIFont::LineHeight(L.bTitle ? F.HeadPx : F.Px);
			if (P.Y >= Y && P.Y < Y + H && !L.Link.IsEmpty())
			{
				Select(L.Link);
				return;
			}
			Y += H;
		}
	}
}

FReply SEIGuide::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	ClickAt(FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition())) * G.Scale);
	return FReply::Handled();
}

FReply SEIGuide::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	const FVector2f P = FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition())) * G.Scale;
	const FFrame F = Layout(LastSize);
	Hover = F.List.IsInside(P) ? FMath::FloorToInt((P.Y - F.List.Min.Y - 4.0f * F.K + ListScroll) / F.EntryH) : -1;
	return FReply::Handled();
}

FReply SEIGuide::OnMouseWheel(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	const FVector2f P = FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition())) * G.Scale;
	const FFrame F = Layout(LastSize);
	const float Step = -E.GetWheelDelta() * F.LineH * 3.0f;
	if (F.List.IsInside(P))
	{
		const float Max = FMath::Max(0.0f, float(Entries.Num()) * F.EntryH + 8.0f * F.K - F.List.GetSize().Y);
		ListScroll = FMath::Clamp(ListScroll + Step, 0.0f, Max);
	}
	else
	{
		float Total = 12.0f * F.K;
		for (const FLine& L : Lines)
		{
			Total += L.Text.IsEmpty() ? F.LineH * 0.5f : EIUIFont::LineHeight(L.bTitle ? F.HeadPx : F.Px);
		}
		ArticleScroll = FMath::Clamp(ArticleScroll + Step, 0.0f, FMath::Max(0.0f, Total - F.Article.GetSize().Y));
	}
	return FReply::Handled();
}

FReply SEIGuide::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	const FKey Key = E.GetKey();
	if (Key == EKeys::Escape)
	{
		Close();
	}
	else if (Key == EKeys::Up || Key == EKeys::Down)
	{
		const int32 I = Entries.IndexOfByKey(Current) + (Key == EKeys::Up ? -1 : 1);
		if (Entries.IsValidIndex(I))
		{
			Select(Entries[I]);
			RevealCurrent();  // AUD-ee99d5e: the chosen row stays in view
		}
	}
	return FReply::Handled();  // the field's keys wait while the guide is up
}
