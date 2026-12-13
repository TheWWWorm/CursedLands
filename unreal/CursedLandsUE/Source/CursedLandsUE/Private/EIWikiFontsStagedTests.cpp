#if WITH_DEV_AUTOMATION_TESTS
// AUD-e8fd552: a package took the fallback faces for the wiki's bold and serif because their files were not staged.
#include "EIUIFont.h"
#include "Fonts/SlateFontInfo.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiFontsStagedTest, "CursedLands.Wiki.PackagedFontsAreStaged",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWikiFontsStagedTest::RunTest(const FString& Parameters)
{
	for (const TCHAR* File : {TEXT("LiberationSans-Regular.ttf"), TEXT("LiberationSans-Bold.ttf"), TEXT("LiberationSerif-Regular.ttf"),
		TEXT("LiberationMono-Regular.ttf"), TEXT("LICENSE.txt")})
		TestTrue(FString::Printf(TEXT("%s is in the build's Resources/WikiFonts"), File),
			FPaths::FileExists(FPaths::ProjectDir() / TEXT("Resources/WikiFonts") / File));
	const FSlateFontInfo Sans = EIUIFont::WikiSans(20), Bold = EIUIFont::WikiBold(20), Serif = EIUIFont::WikiSerif(20), Mono = EIUIFont::ConsoleMono(20);
	TestTrue(TEXT("the regular face is the wiki's own, not Roboto"), Sans.GetCompositeFont() != EIUIFont::Sans(20).GetCompositeFont());
	TestTrue(TEXT("bold is its own face (before in a package: the regular one)"), Bold.GetCompositeFont() != Sans.GetCompositeFont());
	TestTrue(TEXT("serif is its own face (before in a package: the dialog font)"), Serif.GetCompositeFont() != EIUIFont::Info(20).GetCompositeFont());
	TestTrue(TEXT("the console mono face is its own"), Mono.GetCompositeFont() != EIUIFont::Sans(20).GetCompositeFont());
	return !HasAnyErrors();
}
#endif
