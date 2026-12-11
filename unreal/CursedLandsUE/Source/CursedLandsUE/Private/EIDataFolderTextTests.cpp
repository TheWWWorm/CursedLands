#if WITH_DEV_AUTOMATION_TESTS
// PAR-92ffecb: the game-folder screen (EIDataFolder.cpp) mixed Russian or German labels with six English-only texts:
// the hint line, both Browse buttons, "- or -", the installer path hint and both import buttons. Every text the
// screen shows is read through EIText::T, which returns the English key when no row has it. Here: each of the screen's
// keys reads as its own text in Russian and German.
#include "EIText.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDataFolderTextTest, "CursedLands.Localization.DataFolderScreen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDataFolderTextTest::RunTest(const FString& Parameters)
{
	// Every key EIDataFolder.cpp passes to Label, TextButton or EIText::T, in the screen's order.
	static const TCHAR* const Keys[] = {
		TEXT("Locate the game files"),
		TEXT("Main game — Evil Islands"),
		TEXT("Expansion — Lost in Astral"),
		TEXT("Check the folder supplied with -EIRoot and launch the game again."),
		TEXT("Install either game or both. Choose a game above, then its installed folder, GOG installer or private .eipack. Each game keeps its own saves."),
		TEXT("Current game files: %s"),
		TEXT("/path/to/Evil Islands"),
		TEXT("Browse..."),
		TEXT("Use this folder"),
		TEXT("Back"),
		TEXT("Quit game"),
		TEXT("- or -"),
		TEXT("/path/to/setup_evil_islands_2.0.0.5.exe or .eipack"),
		TEXT("Evil Islands installer or data pack"),
		TEXT("Import from installer or data pack"),
		TEXT("For the expansion CDs, select both ISO images together. Disc order does not matter."),
		TEXT("Import Lost in Astral ISO images…"),
		TEXT("Lost in Astral disc images"),
		TEXT("Cancel import"),
		TEXT("The selected document could not be opened."),
	};
	const FString Was = EIText::Language();
	ON_SCOPE_EXIT { EIText::SetLanguage(Was); };
	for (const TCHAR* Lang : {TEXT("ru"), TEXT("de")})
	{
		EIText::SetLanguage(Lang);
		for (const TCHAR* Key : Keys)
		{
			const FString Shown = EIText::T(Key);
			// Before: six of them came back as the English key.
			TestTrue(FString::Printf(TEXT("%s: \"%s\" is translated"), Lang, Key), !Shown.IsEmpty() && !Shown.Equals(Key));
			// A format key keeps its placeholder.
			if (FCString::Strstr(Key, TEXT("%s"))) TestTrue(FString::Printf(TEXT("%s: \"%s\" keeps %%s"), Lang, Key), Shown.Contains(TEXT("%s")));
		}
	}
	return !HasAnyErrors();
}
#endif
