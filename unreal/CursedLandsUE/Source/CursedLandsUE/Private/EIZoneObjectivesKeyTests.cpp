#if WITH_DEV_AUTOMATION_TESTS
// AUD-e3165cb: the objectives page closed on Tab, and on Q in a direct view, whatever the player had bound to the
// quests actions: after binding them elsewhere the page stayed open on the new key and closed on the old one. It now
// closes on the keys bound to "obj" and, in a direct view, "direct_quests" (SEIZoneObjectives::QuestsKeyCloses, which
// OnKeyDown calls with AEIPlayerController::OptionKeysNow).
#include "EIZoneObjectives.h"
#include "EIPlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIZoneObjectivesKeyTest, "CursedLands.UI.ObjectivesCloseOnBoundKey",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIZoneObjectivesKeyTest::RunTest(const FString& Parameters)
{
    // The defaults: Tab, and Q in a direct view.
    const TArray<FKey> Obj = AEIPlayerController::DefaultOptionKeysIn(TEXT("obj"), false);
    const TArray<FKey> Direct = AEIPlayerController::DefaultOptionKeysIn(TEXT("direct_quests"), false);
    TestTrue(TEXT("Tab closes by default"), SEIZoneObjectives::QuestsKeyCloses(EKeys::Tab, false, Obj, Direct));
    TestTrue(TEXT("Q closes in a direct view by default"), SEIZoneObjectives::QuestsKeyCloses(EKeys::Q, true, Obj, Direct));
    TestFalse(TEXT("Q does not outside one"), SEIZoneObjectives::QuestsKeyCloses(EKeys::Q, false, Obj, Direct));

    // Rebound: quests on F8, the direct quests on J. The page follows them (before: Tab and Q, always).
    const TArray<FKey> ObjBound = {EKeys::F8};
    const TArray<FKey> DirectBound = {EKeys::J};
    TestTrue(TEXT("the bound quests key closes"), SEIZoneObjectives::QuestsKeyCloses(EKeys::F8, false, ObjBound, DirectBound));
    TestFalse(TEXT("Tab no longer does"), SEIZoneObjectives::QuestsKeyCloses(EKeys::Tab, false, ObjBound, DirectBound));
    TestTrue(TEXT("the bound direct quests key closes in a direct view"), SEIZoneObjectives::QuestsKeyCloses(EKeys::J, true, ObjBound, DirectBound));
    TestFalse(TEXT("Q no longer does"), SEIZoneObjectives::QuestsKeyCloses(EKeys::Q, true, ObjBound, DirectBound));
    TestTrue(TEXT("the quests key also closes in a direct view"), SEIZoneObjectives::QuestsKeyCloses(EKeys::F8, true, ObjBound, DirectBound));

    // The page asks the player's bindings, not fixed keys.
    FString Source;
    const FString Path = FPaths::Combine(FPaths::GameSourceDir(), TEXT("CursedLandsUE/Private/EIZoneObjectives.cpp"));
    if (FFileHelper::LoadFileToString(Source, *Path))
    {
        TestTrue(TEXT("OnKeyDown passes the bound keys"), Source.Contains(TEXT("OptionKeysNow(TEXT(\"obj\"))")));
        TestFalse(TEXT("and no fixed Tab"), Source.Contains(TEXT("Key == EKeys::Tab ||")));
    }
    return !HasAnyErrors();
}
#endif
