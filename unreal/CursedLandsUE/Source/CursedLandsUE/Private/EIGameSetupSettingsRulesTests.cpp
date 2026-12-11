#if WITH_DEV_AUTOMATION_TESTS
// PAR-69a2583: Game setup opened from Options or the Network screen (settings mode) dropped the rules its "Mods and
// rules" applied: Apply only changed the panel's draft and Done saved the difficulty alone. Godot's mod panel applies
// the rules at once in settings mode (mod_panel.gd apply_settings). A new game still keeps them for that game.
#include "EIGameSetup.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGameSetupSettingsRulesTest, "CursedLands.Menu.Setup.SettingsKeepAppliedRules",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIGameSetupSettingsRulesTest::RunTest(const FString& Parameters)
{
	const TSharedRef<SEIGameSetup> Setup = SNew(SEIGameSetup);
	int32 Stores = 0;
	bool bRefuse = false;
	ei::ruleprofiles::Rules Stored;
	// EIRulesProfiles::StoreRules writes the options from the main menu only; this stands in for it.
	Setup->StoreRules = [&](const ei::ruleprofiles::Rules& Rules, FString& Error)
	{
		++Stores;
		if (bRefuse) { Error = TEXT("refused"); return false; }
		Stored = Rules;
		return true;
	};

	// Settings mode (Options, the Network screen).
	Setup->Open(false, 0);
	ei::ruleprofiles::Rules Draft = Setup->Draft;
	const int32 Was = Draft.at("free_run");
	Draft["free_run"] = 1 - Was;
	Draft["difficulty"] = 1;
	Setup->RulesApplied(Draft);
	TestEqual(TEXT("settings: the applied rules are stored at once (before: never)"), Stores, 1);
	TestEqual(TEXT("settings: the stored free running"), Stored.count("free_run") ? Stored.at("free_run") : -1, 1 - Was);
	TestEqual(TEXT("settings: the draft follows"), Setup->Draft.at("free_run"), 1 - Was);
	TestEqual(TEXT("settings: the level follows"), Setup->Level, 1);
	TestTrue(TEXT("settings: no error"), Setup->RulesError.IsEmpty());

	// A refused store keeps the old draft and says why.
	bRefuse = true;
	ei::ruleprofiles::Rules Back = Draft;
	Back["free_run"] = Was;
	Setup->RulesApplied(Back);
	TestEqual(TEXT("refused: the draft stays"), Setup->Draft.at("free_run"), 1 - Was);
	TestEqual(TEXT("refused: the reason is shown"), Setup->RulesError, FString(TEXT("refused")));
	bRefuse = false;

	// A new game keeps them for that game: Start game's BeginRun takes the draft.
	Setup->Open(true, 0);
	Stores = 0;
	Setup->RulesApplied(Back);
	TestEqual(TEXT("new game: nothing stored yet"), Stores, 0);
	TestEqual(TEXT("new game: the draft takes them"), Setup->Draft.at("free_run"), Was);
	Setup->Press(2);
	return true;
}
#endif
