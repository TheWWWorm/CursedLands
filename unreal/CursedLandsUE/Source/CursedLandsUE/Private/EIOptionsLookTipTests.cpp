#if WITH_DEV_AUTOMATION_TESTS
// AUD-81d4ded: the Original look row on the graphics pages looked up the "(Remake option.)" suffix alone, which the
// catalog holds only inside the complete "%s\n%s\n(Remake option.)" format, so Russian and German showed the English
// suffix there. Every row's tip on every graphics page, in RU and DE, now carries the translated suffix.
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIText.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsLookTipTest, "CursedLands.Options.GraphicsTipsTranslated",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOptionsLookTipTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the options screen is not built"));
		return true;
	}
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr;
	UWorld* World = Viewport ? Viewport->GetWorld() : nullptr;
	if (!TestNotNull(TEXT("the game's viewport world"), World)) return false;
	const FString Was = EIText::Language();
	const ei::options::Values Before = EIOptions::Values();
	ON_SCOPE_EXIT {EIText::SetLanguage(Was); EIOptions::Commit(Before);};

	const TPair<const TCHAR*, const TCHAR*> Suffixes[] = {{TEXT("ru"), TEXT("(Настройка ремейка.)")}, {TEXT("de"), TEXT("(Remake-Option.)")}};
	const int Pages[] = {ei::options::WorldGroup, ei::options::TerrainGroup, ei::options::LightingGroup, ei::options::WaterGroup, ei::options::EffectsGroup};
	for (const auto& [Lang, Suffix] : Suffixes)
	{
		EIText::SetLanguage(Lang);
		TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
		TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
		Viewport->AddViewportWidgetContent(Panel, 1005);
		ON_SCOPE_EXIT {Panel->Close(); Viewport->RemoveViewportWidgetContent(Panel);};
		Panel->Setup(World, nullptr, nullptr, Box);
		Panel->Open(nullptr, false);
		for (const int Page : Pages)
		{
			Panel->ShowGroup(Page);
			bool bLook = false;
			for (const auto& [Index, Row] : Panel->Rows)
			{
				TestFalse(FString::Printf(TEXT("%s page %d row %s: no English suffix"), Lang, Page, *Row.Name), Row.Tip.Contains(TEXT("(Remake option.)")));
				if (Row.Name != TEXT("original_look")) continue;
				bLook = true;
				TestTrue(FString::Printf(TEXT("%s page %d: the Original look tip ends with %s (before: the English suffix)"), Lang, Page, Suffix), Row.Tip.EndsWith(Suffix));
			}
			TestTrue(FString::Printf(TEXT("%s page %d has the Original look row"), Lang, Page), bLook);
		}
	}
	return !HasAnyErrors();
}
#endif
