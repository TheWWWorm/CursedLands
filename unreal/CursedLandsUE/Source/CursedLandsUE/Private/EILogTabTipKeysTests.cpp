#if WITH_DEV_AUTOMATION_TESTS
// AUD-1beaee0: the message window's Messages and Collected items tips named L and K, the original defaults, also
// after the player rebound w_text1 / w_text2 in Options. As message_log.gd, the tip names the bound key; an unbound
// action names none.
#include "EIHUD.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILogTabTipKeysTest, "CursedLands.Campaign.Hud.LogTabTipsNameBoundKeys",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILogTabTipKeysTest::RunTest(const FString& Parameters)
{
	const AEIHUD* Hud = GetDefault<AEIHUD>();
	const ei::options::KeyMap Before = EIOptions::Keys();
	ON_SCOPE_EXIT {EIOptions::Commit(EIOptions::Values(), &Before);};
	const auto Bind = [&](const char* Action, std::vector<std::string> Keys)
	{
		ei::options::KeyMap Map = EIOptions::Keys();
		Map[ei::options::layoutAction(Action, AEIPlayerController::ClassicKeyLayout())] = std::move(Keys);
		return EIOptions::Commit(EIOptions::Values(), &Map);
	};
	const FString Tip = TEXT("Messages\nThe field log.");
	if (!TestTrue(TEXT("rebind Messages"), Bind("w_text1", {"M"}))) return false;
	if (!TestTrue(TEXT("rebind Collected items"), Bind("w_text2", {"J"}))) return false;
	TestEqual(TEXT("Messages names its key (before: L)"), Hud->LogButtonTip(ei::hud::LogButton::Messages, Tip), FString(TEXT("Messages  ( M )\nThe field log.")));
	TestEqual(TEXT("Collected items names its key (before: K)"), Hud->LogButtonTip(ei::hud::LogButton::Items, TEXT("Items")), FString(TEXT("Items  ( J )")));
	if (!TestTrue(TEXT("unbind Messages"), Bind("w_text1", {}))) return false;
	TestEqual(TEXT("an unbound tab names no key"), Hud->LogButtonTip(ei::hud::LogButton::Messages, Tip), Tip);
	TestEqual(TEXT("another button keeps its plain tip"), Hud->LogButtonTip(ei::hud::LogButton::None, TEXT("Close")), FString(TEXT("Close")));
	return !HasAnyErrors();
}
#endif
