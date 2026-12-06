#if WITH_DEV_AUTOMATION_TESTS
// AUD-c4ad3f8: the library list's name label wrapped only at word breaks, so a valid 120-character name with no
// spaces ran past the row and was clipped by the paper's border. Godot's label (wiki_library_view.gd,
// AUTOWRAP_WORD_SMART) breaks inside a word that is wider than the line; the port's labels do too now. The list is
// laid out and painted off screen at 1080p, 1440p and 4K in English, Russian and German: every name stays inside the
// paper, the unbroken ones on several lines, and the row's Remove action stays visible.
#include "EIText.h"
#include "EIWikiLibraryView.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SWindow.h"

namespace
{
void WikiLongNameWalk(SWidget& Root, TFunctionRef<void(SWidget&)> Visit)
{
	Visit(Root);
	if (FChildren* Children = Root.GetChildren())
		for (int32 I = 0; I < Children->Num(); ++I) WikiLongNameWalk(Children->GetChildAt(I).Get(), Visit);
}
FBox2D WikiLongNameRect(const SWidget& W)
{
	const FGeometry& G = W.GetCachedGeometry();
	return FBox2D(FVector2D(G.LocalToAbsolute(FVector2D::ZeroVector)), FVector2D(G.LocalToAbsolute(G.GetLocalSize())));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiLibraryLongNameTest, "CursedLands.Wiki.Library.LongNamesWrapInRow",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiLibraryLongNameTest::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	const FString Was = EIText::Language();
	ON_SCOPE_EXIT { EIText::SetLanguage(Was); };
	// The save dialog's limit is 120 code points (WikiLibraryViewLimitedName).
	const FString Unbroken[] = {FString::ChrN(120, TEXT('W')), FString::ChrN(120, TEXT('\u0416')), FString::ChrN(120, TEXT('\u00C4'))};
	const FString Prefix = TEXT("Schwert des uralten Feuers der verlorenen Insel und der vergessenen K\u00F6nige vom Nordrand der Welt, Fassung ");
	ei::wiki::library::State Records;
	int32 Id = 0;
	for (const FString& Name : {Unbroken[0], Unbroken[1], Unbroken[2], Prefix + TEXT("A"), Prefix + TEXT("B")})
	{
		ei::wiki::library::Record R;
		R.id = TCHAR_TO_UTF8(*FString::Printf(TEXT("long-%d"), ++Id));
		R.type = "item";
		R.name = TCHAR_TO_UTF8(*Name);
		R.plan.campaign = "cursed_lands";
		Records.records.push_back(R);
	}
	struct FScreen {FVector2f Size; float Scale;};
	const FScreen Screens[] = {{{1920, 1080}, 1}, {{2560, 1440}, 1}, {{3840, 2160}, 1}, {{1920, 1080}, 2}};
	for (const TCHAR* Lang : {TEXT("en"), TEXT("ru"), TEXT("de")})
	{
		EIText::SetLanguage(Lang);
		for (const FScreen& Screen : Screens)
		{
			const FString Where = FString::Printf(TEXT("%s %.0fx%.0f at %.0fx"), Lang, Screen.Size.X * Screen.Scale, Screen.Size.Y * Screen.Scale, Screen.Scale);
			const TSharedRef<SEIWikiLibraryView> View = SNew(SEIWikiLibraryView);
			View->ShowRecords(Records);
			const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(Screen.Size * Screen.Scale)).CreateTitleBar(false);
			const FGeometry Root = FGeometry::MakeRoot(Screen.Size, FSlateLayoutTransform(Screen.Scale));
			// The view sizes itself from its last geometry and labels wrap at their last painted width: paint until settled.
			for (int32 Pass = 0; Pass < 4; ++Pass)
			{
				View->SlatePrepass(Screen.Scale);
				FHittestGrid Grid;
				FSlateWindowElementList List(Window);
				const FPaintArgs Args(nullptr, Grid, FVector2f::ZeroVector, FSlateApplication::Get().GetCurrentTime(), 0.0f);
				View->Paint(Args, Root, FSlateRect(0, 0, Screen.Size.X * Screen.Scale, Screen.Size.Y * Screen.Scale), List, 0, FWidgetStyle(), true);
			}
			TSharedPtr<SWidget> Paper;
			TMap<FString, TSharedPtr<STextBlock>> Names;
			TArray<TSharedPtr<SWidget>> Removes;
			WikiLongNameWalk(*View, [&](SWidget& W)
			{
				if (!Paper && W.GetType() == FName(TEXT("SBorder")) && W.GetClipping() == EWidgetClipping::ClipToBounds) Paper = W.AsShared();
				if (W.GetType() == FName(TEXT("STextBlock")))
				{
					const auto Text = StaticCastSharedRef<STextBlock>(W.AsShared());
					for (const auto& R : Records.records) if (Text->GetText().ToString() == UTF8_TO_TCHAR(R.name.c_str())) Names.Add(Text->GetText().ToString(), Text);
				}
				if (W.GetTag().ToString().StartsWith(TEXT("WikiLibraryRemove:"))) Removes.Add(W.AsShared());
			});
			if (!TestTrue(Where + TEXT(": the paper is drawn"), Paper.IsValid()) || !TestEqual(Where + TEXT(": every name has its label"), Names.Num(), 5)) continue;
			const FBox2D PaperRect = WikiLongNameRect(*Paper);
			if (!TestTrue(Where + TEXT(": the list is laid out"), PaperRect.GetSize().X > 100)) continue;
			for (const auto& [Name, Text] : Names)
			{
				const FBox2D R = WikiLongNameRect(*Text);
				const FString What = Where + TEXT(": ") + Name.Left(12) + TEXT("...");
				// Before: the unbroken names were one line about 1.5x as wide as the paper.
				TestTrue(What + TEXT(" ends inside the paper"), R.Max.X <= PaperRect.Max.X + 1 && R.Min.X >= PaperRect.Min.X - 1);
				// The label's box is the row's width either way; the text inside it is what overflowed and was clipped.
				TestTrue(What + TEXT(" needs no more than the paper's width"), Text->GetDesiredSize().X * Screen.Scale <= PaperRect.GetSize().X + 1);
				const auto OneLine = SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont());
				OneLine->SlatePrepass(Screen.Scale);
				TestTrue(What + TEXT(" wraps onto several lines"), Text->GetCachedGeometry().GetLocalSize().Y > OneLine->GetDesiredSize().Y * 1.5f);
			}
			TestEqual(Where + TEXT(": every row has its Remove action"), Removes.Num(), 5);
			for (const auto& Remove : Removes)
			{
				const FBox2D R = WikiLongNameRect(*Remove);
				TestTrue(Where + TEXT(": a row's Remove action is inside the paper"), R.GetSize().X > 1 && R.Max.X <= PaperRect.Max.X + 1);
			}
			View->ReleaseControls();
		}
	}
	return !HasAnyErrors();
}
#endif
