#if WITH_DEV_AUTOMATION_TESTS
// AUD-b379c93: in a direct view the wiki key gave way only to a fixed list of default keys (E, Q, Tab, F6, Shift) and
// the camera keys, so Wiki and Direct Interact on one rebound key opened the wiki; a default key moved off its direct
// action stayed reserved. DirectViewKeepsKey asks the current direct layout, as GameHUD._unhandled_key_input does.
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "EIWiki.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiDirectKeyTest, "CursedLands.Campaign.Wiki.DirectBindingKeepsItsKey",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiDirectKeyTest::RunTest(const FString& Parameters)
{
	const ei::options::KeyMap Before = EIOptions::Keys();
	ON_SCOPE_EXIT { EIOptions::Commit(EIOptions::Values(), &Before); };
	const FKey Old = AEIPlayerController::DirectBinding(TEXT("direct_interact")).IsEmpty() ? EKeys::Invalid
		: AEIPlayerController::DirectBinding(TEXT("direct_interact"))[0];
	ei::options::KeyMap Keys = Before;
	Keys[ei::options::layoutAction("wiki_context", AEIPlayerController::ClassicKeyLayout())] = {"F9"};
	Keys["direct_interact"] = {"F9"};
	if (!TestTrue(TEXT("Wiki and Direct Interact share F9"), EIOptions::Commit(EIOptions::Values(), &Keys))) return false;
	if (!TestTrue(TEXT("bound"), AEIPlayerController::DirectBinding(TEXT("direct_interact")).Contains(EKeys::F9)
		&& AEIPlayerController::OptionKeysNow(TEXT("wiki_context")).Contains(EKeys::F9))) return false;
	TestTrue(TEXT("the direct view keeps F9 for Interact (before: the wiki took it)"), EIWiki::DirectViewKeepsKey(EKeys::F9));
	if (Old.IsValid() && Old != EKeys::F9 && !AEIPlayerController::OptionKeysNow(TEXT("camera_up")).Contains(Old)
		&& !AEIPlayerController::OptionKeysNow(TEXT("camera_down")).Contains(Old) && !AEIPlayerController::OptionKeysNow(TEXT("camera_left")).Contains(Old)
		&& !AEIPlayerController::OptionKeysNow(TEXT("camera_right")).Contains(Old))
	{
		bool bOtherDirect = false;
		for (const ei::options::Action& A : ei::options::actions())
			if (A.group == ei::options::DirectKeysGroup && AEIPlayerController::DirectBinding(UTF8_TO_TCHAR(A.name)).Contains(Old)) bOtherDirect = true;
		if (!bOtherDirect)
			TestFalse(FString::Printf(TEXT("the moved default %s is free again (before: always reserved)"), *Old.ToString()), EIWiki::DirectViewKeepsKey(Old));
	}
	TestTrue(TEXT("the camera keys stay the direct view's"), EIWiki::DirectViewKeepsKey(AEIPlayerController::OptionKeysNow(TEXT("camera_up"))[0]));
	TestFalse(TEXT("an unbound key is the wiki's"), EIWiki::DirectViewKeepsKey(EKeys::F11));
	return !HasAnyErrors();
}
#endif
