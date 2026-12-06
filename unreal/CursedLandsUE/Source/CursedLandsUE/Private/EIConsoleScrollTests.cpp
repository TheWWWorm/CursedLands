#if WITH_DEV_AUTOMATION_TESTS
// AUD-3ba6726: every console line rebuilt all the output rows and scrolled to the end, so a view paged up to read
// earlier output jumped back to the bottom at the next line (cursor logging prints one each 0.05 s). game_console.gd
// keeps a scrolled-up offset, and the original keeps its view anchored across new output. New output now adds its
// own rows, drops those past the line limit, and a scrolled-up view stays on the lines it shows; a view at the end
// follows. The console's panel is painted off screen at 1080p and 4K.
#include "EIConsoleSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SWindow.h"

namespace
{
void ConsoleScrollWalk(SWidget& Root, TFunctionRef<void(SWidget&)> Visit)
{
	Visit(Root);
	if (FChildren* Children = Root.GetChildren())
		for (int32 I = 0; I < Children->Num(); ++I) ConsoleScrollWalk(Children->GetChildAt(I).Get(), Visit);
}
// The absolute top of the row showing Text (none: a large value).
double ConsoleRowTop(SWidget& View, const FString& Text)
{
	double Top = 1e9;
	ConsoleScrollWalk(View, [&](SWidget& W)
	{
		if (W.GetType() == FName(TEXT("STextBlock")) && StaticCastSharedRef<STextBlock>(W.AsShared())->GetText().ToString() == Text)
			Top = W.GetCachedGeometry().LocalToAbsolute(FVector2D::ZeroVector).Y;
	});
	return Top;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIConsoleScrollTest, "CursedLands.Development.Console.ScrolledUpOutputStaysAnchored",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIConsoleScrollTest::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	UEIConsoleSubsystem* Console = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance() && (Console = W->GetGameInstance()->GetSubsystem<UEIConsoleSubsystem>())) break;
	if (!TestNotNull(TEXT("console"), Console)) return false;
	if (!TestFalse(TEXT("the console is closed"), Console->IsOpen())) return false;
	const TArray<FString> Saved = Console->Lines;
	const int32 SavedLimit = Console->LineLimit;
	const int64 SavedBase = Console->LinesBase;
	TSharedPtr<SWidget> Shown;
	ON_SCOPE_EXIT
	{
		if (Shown) Shown->SetVisibility(EVisibility::Collapsed);
		Console->Lines = Saved;
		Console->LineLimit = SavedLimit;
		Console->LinesBase = SavedBase;
		++Console->LinesGeneration;
	};
	struct FScreen {FVector2f Size; float Scale;};
	for (const FScreen& Screen : {FScreen{{1920, 1080}, 1}, FScreen{{1920, 1080}, 2}})
	{
		const FString Where = FString::Printf(TEXT("%.0fx%.0f: "), Screen.Size.X * Screen.Scale, Screen.Size.Y * Screen.Scale);
		Console->LineLimit = 100;
		Console->Lines.Reset();
		Console->LinesBase = 0;
		++Console->LinesGeneration;
		for (int32 I = 0; I < 100; ++I) Console->Lines.Add(FString::Printf(TEXT("line %d"), I));
		const TSharedRef<SWidget> View = Console->TestOpenView();
		Shown = View;
		const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2D(Screen.Size * Screen.Scale)).CreateTitleBar(false);
		const FGeometry Root = FGeometry::MakeRoot(Screen.Size, FSlateLayoutTransform(Screen.Scale));
		auto Paint = [&]
		{
			for (int32 Pass = 0; Pass < 4; ++Pass)
			{
				View->SlatePrepass(Screen.Scale);
				FHittestGrid Grid;
				FSlateWindowElementList List(Window);
				const FPaintArgs Args(nullptr, Grid, FVector2f::ZeroVector, FSlateApplication::Get().GetCurrentTime(), 0.02f);
				View->Paint(Args, Root, FSlateRect(0, 0, Screen.Size.X * Screen.Scale, Screen.Size.Y * Screen.Scale), List, 0, FWidgetStyle(), true);
			}
		};
		Paint();
		if (!TestTrue(Where + TEXT("the output is longer than its view"), Console->TestOutputEnd() > 100.0f)) continue;
		TestTrue(Where + TEXT("an opened console shows the end"), Console->TestOutputEnd() - Console->TestOutputOffset() <= 2.0f);
		// At the end: a new line adds its own row and the view follows it.
		int32 Built = Console->OutputRowsBuilt;
		Console->Append(TEXT("follow"));
		Paint();
		TestEqual(Where + TEXT("one line builds one row (before: all 100 again)"), Console->OutputRowsBuilt - Built, 1);
		TestTrue(Where + TEXT("a view at the end follows new output"), Console->TestOutputEnd() - Console->TestOutputOffset() <= 2.0f);
		// Paged up: new output (one line in, the oldest out at the limit) leaves the shown lines where they are.
		Console->TestScrollOutput(Console->TestOutputOffset() * 0.5f);
		Paint();
		const FString Shown50 = Console->Lines[50];
		const double Top = ConsoleRowTop(*View, Shown50);
		if (!TestTrue(Where + TEXT("a middle line is on screen"), Top < Screen.Size.Y * Screen.Scale)) continue;
		Built = Console->OutputRowsBuilt;
		for (int32 I = 0; I < 5; ++I)
		{
			Console->Append(FString::Printf(TEXT("cursor %d"), I));
			Paint();
		}
		TestEqual(Where + TEXT("five lines build five rows"), Console->OutputRowsBuilt - Built, 5);
		TestTrue(Where + TEXT("a paged-up view does not jump to the end (before: it did)"), Console->TestOutputEnd() - Console->TestOutputOffset() > 50.0f);
		TestTrue(Where + TEXT("the line it showed stays in place"), FMath::Abs(ConsoleRowTop(*View, Shown50) - Top) <= 1.0);
		// A filter, then clear, build the rows again.
		Built = Console->OutputRowsBuilt;
		Console->Run(TEXT("clear"));
		Console->Append(TEXT("after clear"));
		Paint();
		TestEqual(Where + TEXT("clear leaves only the new line"), Console->OutputRowsBuilt - Built, 1);
		TestTrue(Where + TEXT("the cleared rows are gone"), ConsoleRowTop(*View, Shown50) > 1e8);
	}
	return !HasAnyErrors();
}
#endif
