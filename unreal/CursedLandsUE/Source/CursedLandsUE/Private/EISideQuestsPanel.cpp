// The village's quest offers (ui/side_quest_panel.gd SideQuestPanel,
// game_hud.gd toggle_side_quests, game.gd's G in a "brief" zone).
#include "EISideQuestsPanel.h"

#include "Dom/JsonObject.h"
#include "EIBriefings.h"
#include "EICampaignSubsystem.h"
#include "EIDialogBox.h"
#include "EIPlayGameState.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "EISideQuests.h"
#include "EIText.h"
#include "EITutorial.h"
#include "EIUIFont.h"
#include "EIUnrealConvert.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace
{
const FLinearColor QuestPlate(FColor(0x21, 0x1b, 0x11));
const FLinearColor QuestFrame(FColor(0x82, 0x73, 0x4a));
const FLinearColor QuestHeading(FColor(0xdf, 0xc5, 0x76));
const FLinearColor QuestBody(FColor(0xff, 0xf9, 0xbb));

// The panel's layout in widget pixels (HUD units x K = height / 600): the
// remake's 560 x 540 at most, inside the view less 24, centred; its title
// (22 / 16 of the text), the list, the 32-unit buttons, 8 apart.
struct FQuestFrame
{
	float K = 1.0f, Pad = 12.0f, Gap = 8.0f, ButtonH = 32.0f, LineH = 18.0f, TitleH = 24.0f;
	int32 Px = 15, TitlePx = 20;
	FBox2f Panel, List, Close;
	float TextW = 100.0f;
};

struct FQuestRow
{
	FString Id;  // empty: the message
	TArray<FString> Lines;
};

FQuestFrame Layout(const FVector2f& Size, float ListH)
{
	FQuestFrame F;
	F.K = FMath::Max(1.0f, Size.Y / 600.0f);
	const float K = F.K;
	F.Pad *= K;
	F.Gap *= K;
	F.ButtonH *= K;
	F.Px = FMath::Max(8, FMath::RoundToInt(15.0f * K));
	F.TitlePx = FMath::Max(10, FMath::RoundToInt(20.0f * K));
	F.LineH = EIUIFont::LineHeight(F.Px);
	F.TitleH = EIUIFont::LineHeight(F.TitlePx);
	const FVector2f Avail = Size - FVector2f(24.0f * K);
	const float W = FMath::Max(1.0f, FMath::Min(560.0f * K, Avail.X));
	F.TextW = W - 2.0f * F.Pad;
	const float Chrome = 2.0f * F.Pad + F.TitleH + F.Gap + F.Gap + F.ButtonH;
	const float H = FMath::Max(Chrome, FMath::Min(Avail.Y, FMath::Min(540.0f * K, Chrome + ListH)));
	const FVector2f Min((Size.X - W) * 0.5f, (Size.Y - H) * 0.5f);
	F.Panel = FBox2f(Min, Min + FVector2f(W, H));
	const float ListTop = Min.Y + F.Pad + F.TitleH + F.Gap;
	F.Close = FBox2f(FVector2f(Min.X + F.Pad, F.Panel.Max.Y - F.Pad - F.ButtonH), FVector2f(F.Panel.Max.X - F.Pad, F.Panel.Max.Y - F.Pad));
	F.List = FBox2f(FVector2f(Min.X + F.Pad, ListTop), FVector2f(F.Panel.Max.X - F.Pad, F.Close.Min.Y - F.Gap));
	return F;
}

// The rows as wrapped for a width.
TArray<FQuestRow> Rows(const TArray<FString>& Ids, const TArray<FString>& Texts, float Width, int32 Px)
{
	TArray<FQuestRow> Out;
	for (int32 I = 0; I < Texts.Num(); ++I)
	{
		FQuestRow R;
		R.Id = Ids[I];
		TArray<FString> Parts;
		Texts[I].ParseIntoArray(Parts, TEXT("\n"), false);
		for (const FString& Part : Parts)
		{
			const TArray<FString> W = EITutorial::WrapText(Part.TrimEnd(), Width, Px);
			R.Lines.Append(W.IsEmpty() ? TArray<FString>{FString()} : W);
		}
		Out.Add(R);
	}
	return Out;
}

// The list's height: each row's lines, then its Accept button, 8 apart.
float ListHeight(const TArray<FQuestRow>& R, const FQuestFrame& F)
{
	float H = 0.0f;
	for (int32 I = 0; I < R.Num(); ++I)
	{
		H += (I > 0 ? F.Gap : 0.0f) + float(R[I].Lines.Num()) * F.LineH + (R[I].Id.IsEmpty() ? 0.0f : F.Gap + F.ButtonH);
	}
	return H;
}

TSharedPtr<SEISideQuests> GPanel;
TWeakObjectPtr<UWorld> GPanelWorld;
TWeakObjectPtr<UGameViewportClient> GPanelViewport;
// AUD-f0420a9: the panel leaves the viewport with its world (closed first: its focus goes back to the field).
void ReleasePanel()
{
	if (!GPanel.IsValid())
	{
		return;
	}
	GPanel->Close();
	if (UGameViewportClient* Viewport = GPanelViewport.Get())
	{
		Viewport->RemoveViewportWidgetContent(GPanel.ToSharedRef());
	}
	GPanel.Reset();
	GPanelWorld.Reset();
	GPanelViewport.Reset();
}
}  // namespace

void SEISideQuests::Open()
{
	const UObject* Context = World.Get();
	TArray<TPair<FString, FString>> Rows;
	bool bBusy = false;
	const TArray<const ei::sidequests::Quest*> O = EISideQuests::Offers(Context, bBusy);
	if (O.IsEmpty())
	{
		Rows.Add({FString(), EIText::T(bBusy ? TEXT("Finish your current task first.") : TEXT("Nobody here needs help right now."))});
	}
	for (const ei::sidequests::Quest* Q : O)
	{
		const FString Zone = EISideQuests::ZoneOf(Context, *Q);
		// The format's %s, %s, %d, %s in order (Printf cannot take a translated format).
		FString S = EIText::T(TEXT("%s  (%s, %d experience)\n%s"));
		auto Next = [&S](const TCHAR* Spec, const FString& V)
		{
			const int32 At = S.Find(Spec, ESearchCase::CaseSensitive);
			if (At != INDEX_NONE)
			{
				S = S.Left(At) + V + S.Mid(At + 2);
			}
		};
		Next(TEXT("%s"), EIUnreal::Wide(Q->title));
		Next(TEXT("%s"), EISideQuests::ZoneTitle(Context, Zone));
		Next(TEXT("%d"), FString::FromInt(Q->exp));
		Next(TEXT("%s"), EIUnreal::Wide(Q->desc));
		Rows.Add({EIUnreal::Wide(Q->id), S});
	}
	OpenRows(Rows);
}

void SEISideQuests::OpenRows(const TArray<TPair<FString, FString>>& IdText)
{
	Entries.Reset();
	Offered.Reset();
	for (const auto& [Id, Text] : IdText)
	{
		Entries.Add({Id, Text});
		if (!Id.IsEmpty()) Offered.Add(Id);
	}
	++EntriesRevision;
	ShownLines.Reset();
	bUp = true;
	++Opens;
	Scroll = 0.0f;
	SetVisibility(EVisibility::Visible);
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
	}
}

void SEISideQuests::Close()
{
	if (!bUp)
	{
		return;
	}
	bUp = false;
	SetVisibility(EVisibility::Collapsed);
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}

int32 SEISideQuests::OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&,
	bool) const
{
	if (!bUp)
	{
		return Layer;
	}
	const float Scale = G.Scale;
	const FVector2f Size = FVector2f(G.GetLocalSize()) * Scale;
	const_cast<SEISideQuests*>(this)->LastSize = Size;
	SEISideQuests* Self = const_cast<SEISideQuests*>(this);
	FQuestFrame F = Layout(Size, 0.0f);
	// The wrapped rows are kept while the entries, the text width and the font size stay (AUD-cabe5dd).
	if (RowCache.Revision != EntriesRevision || RowCache.Width != F.TextW || RowCache.Px != F.Px)
	{
		TArray<FString> Ids, Texts;
		for (const FEntry& E : Entries)
		{
			Ids.Add(E.Id);
			Texts.Add(E.Text);
		}
		RowCache.Lines.Reset();
		Self->ShownLines.Reset();
		for (FQuestRow& Row : Rows(Ids, Texts, F.TextW, F.Px))
		{
			Self->ShownLines.Append(Row.Lines);
			RowCache.Lines.Add(MoveTemp(Row.Lines));
		}
		RowCache.Revision = EntriesRevision;
		RowCache.Width = F.TextW;
		RowCache.Px = F.Px;
		++RowLayouts;
	}
	TArray<FQuestRow> R;
	for (int32 I = 0; I < Entries.Num() && I < RowCache.Lines.Num(); ++I)
	{
		R.Add({Entries[I].Id, RowCache.Lines[I]});
	}
	ContentH = ListHeight(R, F);
	F = Layout(Size, ContentH);
	ViewH = F.List.GetSize().Y;
	const float Sc = FMath::Clamp(Scroll, 0.0f, FMath::Max(0.0f, ContentH - ViewH));
	Self->Scroll = Sc;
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
	auto Frame = [&](const FBox2f& B, int32 Lr)
	{
		Box(FBox2f(B.Min, FVector2f(B.Max.X, B.Min.Y + 1.0f)), QuestFrame, Lr);
		Box(FBox2f(FVector2f(B.Min.X, B.Max.Y - 1.0f), B.Max), QuestFrame, Lr);
		Box(FBox2f(B.Min, FVector2f(B.Min.X + 1.0f, B.Max.Y)), QuestFrame, Lr);
		Box(FBox2f(FVector2f(B.Max.X - 1.0f, B.Min.Y), B.Max), QuestFrame, Lr);
	};
	auto Button = [&](const FBox2f& B, const FString& Label, int32 Lr)
	{
		const bool bHover = B.IsInside(Pointer);
		Box(B, bHover ? QuestFrame.CopyWithNewOpacity(0.45f) : QuestPlate.CopyWithNewOpacity(float(0xe8) / 255.0f), Lr);
		Frame(B, Lr + 1);
		Text(Label, B.Min.X + (B.GetSize().X - EITutorial::TextWidth(Label, F.Px)) * 0.5f, B.Min.Y + (B.GetSize().Y - F.LineH) * 0.5f, F.Px,
			QuestHeading, Lr + 1);
	};
	// The view dimmed, the plate with its frame, the title.
	Box(FBox2f(FVector2f::ZeroVector, Size), FLinearColor(0.0f, 0.0f, 0.0f, 0.45f), Layer);
	Box(F.Panel, QuestPlate.CopyWithNewOpacity(float(0xf5) / 255.0f), Layer + 1);
	Frame(F.Panel, Layer + 2);
	Text(EIText::T(TEXT("Village quests")), F.Panel.Min.X + F.Pad, F.Panel.Min.Y + F.Pad, F.TitlePx, QuestHeading, Layer + 3);
	// The offers and their Accept buttons, clipped to the list and scrolled.
	AcceptRects.Reset();
	const FBox2f& L = F.List;
	Out.PushClip(FSlateClippingZone(G.ToPaintGeometry(L.GetSize(), FSlateLayoutTransform(1.0f / Scale, L.Min / Scale))));
	float Y = L.Min.Y - Sc;
	for (int32 I = 0; I < R.Num(); ++I)
	{
		Y += I > 0 ? F.Gap : 0.0f;
		for (const FString& Line : R[I].Lines)
		{
			if (Y + F.LineH >= L.Min.Y && Y <= L.Max.Y)
			{
				Text(Line, L.Min.X, Y, F.Px, QuestBody, Layer + 3);
			}
			Y += F.LineH;
		}
		if (!R[I].Id.IsEmpty())
		{
			Y += F.Gap;
			const FBox2f B(FVector2f(L.Min.X, Y), FVector2f(L.Max.X, Y + F.ButtonH));
			const FBox2f Shown = VisibleButton(B, L);
			if (Shown.bIsValid)  // a button scrolled out of the list draws nothing
			{
				Button(B, EIText::T(TEXT("Accept")), Layer + 3);
				++AcceptsDrawn;
			}
			AcceptRects.Add(Shown);
			Y += F.ButtonH;
		}
	}
	Out.PopClip();
	CloseRect = F.Close;
	Button(F.Close, EIText::T(TEXT("Close")), Layer + 3);
	return Layer + 6;
}

FBox2f SEISideQuests::VisibleButton(const FBox2f& Button, const FBox2f& List)
{
	const FBox2f Part(FVector2f(FMath::Max(Button.Min.X, List.Min.X), FMath::Max(Button.Min.Y, List.Min.Y)),
		FVector2f(FMath::Min(Button.Max.X, List.Max.X), FMath::Min(Button.Max.Y, List.Max.Y)));
	return Part.Min.X < Part.Max.X && Part.Min.Y < Part.Max.Y ? Part : FBox2f(ForceInit);
}

void SEISideQuests::ClickAt(const FVector2f& P)
{
	if (CloseRect.IsInside(P))
	{
		Close();
		return;
	}
	int32 Row = 0;
	for (int32 I = 0; I < Entries.Num(); ++I)
	{
		if (Entries[I].Id.IsEmpty())
		{
			continue;
		}
		if (AcceptRects.IsValidIndex(Row) && AcceptRects[Row].bIsValid && AcceptRects[Row].IsInside(P))
		{
			// The Accept button: the panel hides and the quest starts.
			const FString Id = Entries[I].Id;
			Close();
			++Accepts;
			EISideQuests::Accept(World.Get(), Id);
			return;
		}
		++Row;
	}
}

FReply SEISideQuests::OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	ClickAt(FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition())) * G.Scale);
	return FReply::Handled();
}

FReply SEISideQuests::OnMouseMove(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	Pointer = FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition())) * G.Scale;
	return FReply::Handled();
}

FReply SEISideQuests::OnMouseWheel(const FGeometry& G, const FPointerEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	const float LineH = EIUIFont::LineHeight(FMath::Max(8, FMath::RoundToInt(15.0f * FMath::Max(1.0f, LastSize.Y / 600.0f))));
	Scroll = FMath::Clamp(Scroll - E.GetWheelDelta() * LineH * 3.0f, 0.0f, FMath::Max(0.0f, ContentH - ViewH));
	return FReply::Handled();
}

FReply SEISideQuests::OnKeyDown(const FGeometry&, const FKeyEvent& E)
{
	if (!bUp)
	{
		return FReply::Unhandled();
	}
	if (E.GetKey() == EKeys::Escape || E.GetKey() == EKeys::G)
	{
		Close();  // Esc hides the open panel (GameHUD's cancel); G toggles it
	}
	return FReply::Handled();
}

namespace EISideQuests
{
SEISideQuests* Find(UWorld* World)
{
	return World && GPanel.IsValid() && GPanelWorld.Get() == World ? GPanel.Get() : nullptr;
}

SEISideQuests* Panel(UWorld* World)
{
	if (SEISideQuests* Here = Find(World))
	{
		return Here;
	}
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr;
	if (!World || !Viewport)
	{
		return nullptr;
	}
	ReleasePanel();  // another world's
	static const FDelegateHandle Cleanup = FWorldDelegates::OnWorldCleanup.AddLambda([](UWorld* Gone, bool, bool)
	{
		if (GPanel.IsValid() && (GPanelWorld.Get() == Gone || !GPanelWorld.IsValid())) ReleasePanel();
	});
	(void)Cleanup;
	GPanel = SNew(SEISideQuests);
	GPanel->Setup(World);
	GPanel->SetVisibility(EVisibility::Collapsed);
	Viewport->AddViewportWidgetContent(GPanel.ToSharedRef(), 40);
	GPanelWorld = World;
	GPanelViewport = Viewport;
	return GPanel.Get();
}

bool TogglePanel(UWorld* World, bool bVillage)
{
	SEISideQuests* P = Panel(World);
	if (!P)
	{
		return false;
	}
	if (P->IsUp())
	{
		P->Close();
	}
	else if (bVillage)
	{
		P->Open();
	}
	return P->IsUp();
}
}  // namespace EISideQuests

// -EIPlaySideQuests[=<id>] (smoke): at 40 % of the run in a village (after
// -EIPlayTravel legs to it) G (the panel, its
// offers and lines; -sidequests.png at +1 s), at +2 s a click on that offer's
// Accept (or on Close without an id), at +3.5 s -sidequests-after.png; a side
// quest's conversation (its offer, or a done quest's reward that a village
// starts by itself) is finished 1.5 s after it starts. Its log, the states,
// the money and the hero's experience go to the smoke's fields.
namespace
{
struct FSmoke
{
	int32 Step = 0;
	float Clock = 0.0f, TalkClock = 0.0f;
	FString Log, Offers, Talk;
	int32 Finished = 0;
};
FSmoke GSmoke;

FString StatesText(const UObject* Context)
{
	TArray<FString> Out;
	if (const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(Context))
	{
		for (const TPair<FString, FString>& S : Campaign->SideQuests)
		{
			Out.Add(S.Key + TEXT(":") + S.Value);
		}
	}
	Out.Sort();
	return FString::Join(Out, TEXT(","));
}

FVector2f Centre(const FBox2f& B)
{
	return (B.Min + B.Max) * 0.5f;
}
}  // namespace

namespace EISideQuests
{
void SmokeTick(UWorld* World, float Elapsed, float PlaySeconds, const FString& PlayLog)
{
	static FString Want;
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlaySideQuests")) ||
		FParse::Value(FCommandLine::Get(), TEXT("EIPlaySideQuests="), Want);
	if (!bOn || !World)
	{
		return;
	}
	const float Dt = FApp::GetDeltaTime();
	UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(World);
	AEIPlayGameState* GS = World->GetGameState<AEIPlayGameState>();
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
	auto Money = [GS] { return GS ? GS->Money : -1; };
	auto Exp = [Script] { const AEIUnit* H = Script ? Script->Hero() : nullptr; return H ? H->TotalExperience : -1.0f; };
	// A side quest's conversation, finished after 1.5 s.
	SEIDialogBox* Box = Briefings ? Briefings->Box() : nullptr;
	if (Briefings && Briefings->IsActive() && Briefings->LastStarted.StartsWith(TEXT("sq."), ESearchCase::IgnoreCase) && Box)
	{
		if (GSmoke.Talk != Briefings->LastStarted)
		{
			GSmoke.Talk = Briefings->LastStarted;
			GSmoke.TalkClock = 0.0f;
			GSmoke.Log += FString::Printf(TEXT(" @%.1f talk %s: money %d exp %.0f states [%s] lines [%s];"), Elapsed, *GSmoke.Talk, Money(), Exp(), *StatesText(World),
				*FString::Join(Box->LineTexts(), TEXT(" | ")).Left(200));
		}
		GSmoke.TalkClock += Dt;
		// Its staging skipped (the cast placed), then the phrases skipped and
		// the box closed as the player's Esc / Enter would (a box finished while
		// staging has no var yet and completes nothing).
		if (GSmoke.TalkClock >= 1.5f && Box->Mode == SEIDialogBox::EMode::Staging)
		{
			Briefings->SkipStaging();
		}
		else if (GSmoke.TalkClock >= 1.5f && Briefings->IsTalking())
		{
			Box->Skip();
			Box->Finish();
		}
	}
	else if (!GSmoke.Talk.IsEmpty())
	{
		++GSmoke.Finished;
		// The quest's vars as the remake probe prints them (its given quests, q.<q>.<q>).
		TArray<FString> Parts, Vars;
		GSmoke.Talk.ParseIntoArray(Parts, TEXT("."), false);
		const ei::sidequests::Quest* Q = Parts.Num() >= 3 ? Find(World, Parts[1]) : nullptr;
		if (Q && Script)
		{
			std::vector<std::string> Keys = Q->receiveQuests;
			Keys.push_back("q." + Q->id + "." + Q->id);
			for (const std::string& K : Keys)
			{
				Vars.Add(FString::Printf(TEXT("%s=%.1f"), *EIUnreal::Wide(K), Script->Var(K)));
			}
		}
		GSmoke.Log += FString::Printf(TEXT(" @%.1f done %s: money %d exp %.0f states [%s] vars [%s];"), Elapsed, *GSmoke.Talk, Money(), Exp(),
			*StatesText(World), *FString::Join(Vars, TEXT(" ")));
		GSmoke.Talk.Reset();
	}
	if (GSmoke.Step >= 4 || Elapsed < PlaySeconds * 0.4f || (GSmoke.Step == 0 && !UEIBriefingSubsystem::IsVillage(World)))
	{
		return;
	}
	const FString Base = FPaths::GetBaseFilename(PlayLog, false);
	SEISideQuests* P = Panel(World);
	if (!P)
	{
		return;
	}
	GSmoke.Clock += GSmoke.Step == 0 ? 0.0f : Dt;
	auto State = [P, World] { return FString::Printf(TEXT("up %d offers [%s] lines [%s] states [%s]"), P->IsUp() ? 1 : 0,
		*FString::Join(P->Offered, TEXT(",")), *FString::Join(P->ShownLines, TEXT(" | ")), *StatesText(World)); };
	switch (GSmoke.Step)
	{
	case 0:
		TogglePanel(World, UEIBriefingSubsystem::IsVillage(World));
		GSmoke.Offers = FString::Join(P->Offered, TEXT(","));
		GSmoke.Log += FString::Printf(TEXT(" @%.1f open: village %d up %d offers [%s] money %d;"), Elapsed, UEIBriefingSubsystem::IsVillage(World) ? 1 : 0,
			P->IsUp() ? 1 : 0, *GSmoke.Offers, Money());
		++GSmoke.Step;
		break;
	case 1:
		if (GSmoke.Clock >= 1.0f)
		{
			FScreenshotRequest::RequestScreenshot(Base + TEXT("-sidequests.png"), true, false);
			GSmoke.Log += TEXT(" shown: ") + State() + TEXT(";");
			++GSmoke.Step;
		}
		break;
	case 2:
		if (GSmoke.Clock >= 2.0f)
		{
			const int32 I = P->Offered.IndexOfByKey(Want.ToLower());
			const bool bAccept = !Want.IsEmpty() && P->AcceptRects.IsValidIndex(I) && P->AcceptRects[I].bIsValid;
			P->ClickAt(Centre(bAccept ? P->AcceptRects[I] : P->CloseRect));
			GSmoke.Log += FString::Printf(TEXT(" click %s: up %d accepts %d states [%s] talk '%s';"), bAccept ? *Want : TEXT("close"), P->IsUp() ? 1 : 0,
				P->Accepts, *StatesText(World), Briefings ? *Briefings->LastStarted : TEXT(""));
			++GSmoke.Step;
		}
		break;
	case 3:
		if (GSmoke.Clock >= 3.5f)
		{
			FScreenshotRequest::RequestScreenshot(Base + TEXT("-sidequests-after.png"), true, false);
			++GSmoke.Step;
		}
		break;
	}
}

void SmokeFields(UWorld* World, FJsonObject& J)
{
	J.SetStringField(TEXT("side_quests_log"), GSmoke.Log);
	J.SetStringField(TEXT("side_quest_states"), StatesText(World));
	J.SetStringField(TEXT("side_quest_offers"), GSmoke.Offers);
	J.SetNumberField(TEXT("side_quest_talks_finished"), GSmoke.Finished);
	const UEIBriefingSubsystem* Briefings = World ? UEIBriefingSubsystem::Get(World) : nullptr;
	J.SetNumberField(TEXT("side_quest_rewards_started"), Briefings ? Briefings->SideQuestRewards : -1);
	J.SetNumberField(TEXT("side_quest_count"), int32(All(World).size()));
}
}  // namespace EISideQuests
