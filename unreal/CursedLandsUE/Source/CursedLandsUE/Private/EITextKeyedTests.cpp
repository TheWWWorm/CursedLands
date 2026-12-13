#if WITH_DEV_AUTOMATION_TESTS
// PAR-1f92ad9: the co-op notices (a player joining or leaving, the base trips, the held exits and saves, the swap and
// the frozen-base talk) went to the guests as the host's finished text, so a guest playing in German or Russian read
// them in the host's language. They travel as their key and argument, and every seat shows them through EIText::Shown.
#include "EIGameplaySettings.h"
#include "EIText.h"
#include "EITextKeyed.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITextKeyedTest, "CursedLands.Coop.Text.NoticesInEachSeatsLanguage",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FEITextKeyedTest::RunTest(const FString& Parameters)
{
    const FString Was = EIText::Language();
    ON_SCOPE_EXIT { EIText::SetLanguage(Was); };
    // The host plays in English and sends the line.
    EIText::SetLanguage(TEXT("en"));
    const FString Wire = EIText::Keyed(TEXT("%s goes back to the base."), TEXT("Mira"));
    TestEqual(TEXT("the host shows its own copy in English"), EIText::Shown(Wire), FString(TEXT("Mira goes back to the base.")));
    // A guest playing in German and one in Russian each read it in their own language (before: the host's English).
    EIText::SetLanguage(TEXT("de"));
    TestEqual(TEXT("a German guest reads German"), EIText::Shown(Wire), EIText::T(TEXT("%s goes back to the base.")).Replace(TEXT("%s"), TEXT("Mira")));
    TestNotEqual(TEXT("which is not the English line"), EIText::Shown(Wire), FString(TEXT("Mira goes back to the base.")));
    EIText::SetLanguage(TEXT("ru"));
    TestEqual(TEXT("a Russian guest reads Russian"), EIText::Shown(EIText::Keyed(TEXT("The swap was cancelled."))), EIText::T(TEXT("The swap was cancelled.")));
    TestNotEqual(TEXT("not English"), EIText::Shown(EIText::Keyed(TEXT("The swap was cancelled."))), FString(TEXT("The swap was cancelled.")));
    // Every line sent this way has its translations.
    for (const TCHAR* Key : {TEXT("%s fell at the base and was carried back to the party."), TEXT("%s goes back to the base."),
             TEXT("%s comes back to the party."), TEXT("%s goes to the quest."), TEXT("A fallen hero must be helped up before the party can leave."),
             TEXT("The party cannot leave while %s is at the base."), TEXT("The game cannot be saved while a player is away at the base."),
             TEXT("The swap was cancelled."), TEXT("Your companions wait with the party until you come back."),
             TEXT("The story waits for the whole party: only trading works at the base until you rejoin it.")})
    {
        EIText::SetLanguage(TEXT("de"));
        const FString De = EIText::Shown(EIText::Keyed(Key, TEXT("X")));
        EIText::SetLanguage(TEXT("ru"));
        const FString Ru = EIText::Shown(EIText::Keyed(Key, TEXT("X")));
        const FString En = FString(Key).Replace(TEXT("%s"), TEXT("X"));
        TestTrue(FString::Printf(TEXT("translated in both: %s"), Key), De != En && Ru != En);
    }
    // Plain text (a player's chat, a text the host already made) passes as it is.
    TestEqual(TEXT("plain text is kept"), EIText::Shown(TEXT("hello")), FString(TEXT("hello")));
    TestTrue(TEXT("empty stays empty"), EIText::Shown(FString()).IsEmpty());
    return !HasAnyErrors();
}
// ACC-7208633: the Off help no longer calls the remake's behaviour "as the original"; in each language it says the
// original ends the game at once (owner decision Q-9, 2026-11-23).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDeathNoticeHelpTest, "CursedLands.Options.DeathNoticeHelpNamesTheOriginal",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FEIDeathNoticeHelpTest::RunTest(const FString& Parameters)
{
    const FString WasLanguage = EIText::Language();
    ON_SCOPE_EXIT { EIText::SetLanguage(WasLanguage); };
    struct FCase { const TCHAR* Lang; const TCHAR* Says; const TCHAR* Off; const TCHAR* Old; };
    const FCase Cases[] = {
        {TEXT("en"), TEXT("In the original, the hero's death ends the game at once."), TEXT("Off: nothing appears until the party tries to leave the area."), TEXT("as the original")},
        {TEXT("ru"), TEXT("В оригинале гибель героя сразу завершает игру."), TEXT("Выкл.: ничего не появляется, пока отряд не попытается покинуть зону."), TEXT("как в оригинале")},
        {TEXT("de"), TEXT("Im Original beendet der Tod des Helden das Spiel sofort."), TEXT("Aus: Es erscheint nichts, bis die Gruppe das Gebiet verlassen will."), TEXT("wie im Original")}};
    for (const FCase& C : Cases)
    {
        EIText::SetLanguage(C.Lang);
        const FString Help = UEIGameplaySettings::DeathNoticeHelp();
        TestTrue(FString::Printf(TEXT("%s: the help says what the original does (before: it called Off 'as the original')"), C.Lang), Help.Contains(C.Says));
        TestFalse(FString::Printf(TEXT("%s: Off is not 'as the original'"), C.Lang), Help.Contains(C.Old, ESearchCase::IgnoreCase));
        TestTrue(FString::Printf(TEXT("%s: Off still says what the remake does"), C.Lang), Help.Contains(C.Off));
    }
    return !HasAnyErrors();
}

#endif
