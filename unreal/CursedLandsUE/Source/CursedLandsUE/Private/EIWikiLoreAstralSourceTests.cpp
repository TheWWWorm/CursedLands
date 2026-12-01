#if WITH_DEV_AUTOMATION_TESTS
// AUD-d668e92: the wiki's lore sections are kept only when their source texts match the reviewed hashes. Unreal hashed
// the gameplay text, which on Lost in Astral 1.02 carries the official corrections in the player's language, so the
// corrected "quest q10j" failed its hash in EN, RU and DE and the Dar-Ulgorn river crossing section vanished from
// eight pages. Godot's WikiLore.source_text hashes the archive's own text for the corrected keys. This builds the
// lore of the retained LiA 1.02 media (the accepted source) in each data language and looks for that section; an
// installation whose text differs from the reviewed one keeps it hidden.
#include "EIWikiLore.h"
#include "EIFormats.h"
#include "EIFormats_astralpatch.h"
#include "EIFormats_wiki.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiLoreAstralSourceTest, "CursedLands.Wiki.Lore.AstralCorrectionsKeepTheirHistory",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

namespace
{
// Rad's, the Baron's and the Doctor's pages with the section ("Rad leaves his troop report in a cemetery cache").
int32 RiverCrossingPages(const ei::GameData& Game)
{
	ei::wiki::Catalog Pages;
	EIWikiLore::Append(Pages, Game);
	int32 Found = 0;
	for (const char* Page : {"character/hero", "character/baron", "character/doctor"})
		Found += Pages.count(Page) && Pages[Page].body.find("cemetery cache") != std::string::npos;
	return Found;
}
}

bool FEIWikiLoreAstralSourceTest::RunTest(const FString& Parameters)
{
	// EI_LIA_ROOT: an official Lost in Astral 1.02 installation whose texts carry the official corrections.
	const FString Root = FPlatformMisc::GetEnvironmentVariable(TEXT("EI_LIA_ROOT"));
	if (!FPaths::DirectoryExists(Root / TEXT("res")))
	{
		AddWarning(FString::Printf(TEXT("no reviewed Lost in Astral 1.02 media at %s (EI_LIA_ROOT): not checked"), *Root));
		return true;
	}
	ei::GameData Game;
	std::string Why;
	if (!TestTrue(TEXT("the LiA media opens"), Game.open(TCHAR_TO_UTF8(*Root), &Why))) return false;
	if (!TestTrue(TEXT("recognized as the official Lost in Astral"), Game.officialAstral)) return false;
	TestTrue(TEXT("quest q10j has an official correction"), ei::astral::official().texts.count("quest q10j") == 1);
	const std::string Original = Game.language;
	for (const char* Language : {"en", "ru", "de"})
	{
		Game.language = Language;
		// The history follows the archive's own text, whatever the correction makes of it in this language.
		TestTrue(FString::Printf(TEXT("%hs: the source is the archive's text"), Language),
			!FString(UTF8_TO_TCHAR(ei::astral::sourceText(Game, "quest q10j").c_str())).TrimStartAndEnd().IsEmpty());
		// Before: the corrected text failed the source hash, so none of the pages had the section.
		TestEqual(FString::Printf(TEXT("%hs: the river crossing section on the three pages"), Language), RiverCrossingPages(Game), 3);
	}
	Game.language = Original;

	// A changed source (the local LiA install, another edition of the text): the section stays hidden.
	const FString Other = TEXT("C:/projects/local/runtime/reference/lia-1.02-native");
	ei::GameData Changed;
	if (FPaths::DirectoryExists(Other / TEXT("res")) && Changed.open(TCHAR_TO_UTF8(*Other), &Why)
		&& Changed.text("quest q10j") != Game.text("quest q10j"))
		TestEqual(TEXT("an unreviewed text keeps the section hidden"), RiverCrossingPages(Changed), 0);
	return !HasAnyErrors();
}
#endif
