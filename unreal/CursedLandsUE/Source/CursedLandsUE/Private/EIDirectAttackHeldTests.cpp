#if WITH_DEV_AUTOMATION_TESTS
// AUD-bfb89ec: the aimed enemy bar of the direct view asked for the left mouse button only, while the strike reads the
// keys bound to "direct_attack" as well: with the attack rebound, holding the new key struck but showed no bar.
// Both now read EIDirectInput::AttackHeld (the bound keys, or the left button when the press is the field's).
#include "EIDirectInput.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDirectAttackHeldTest, "CursedLands.Direct.AttackHeldFollowsBinding",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDirectAttackHeldTest::RunTest(const FString& Parameters)
{
    EIDirectInput::FBindings Keys;
    Keys.Add(TEXT("direct_attack"), {EKeys::F});
    TSet<FKey> Down;
    const auto Held = [&](bool bMouse) { return EIDirectInput::AttackHeld([&Down](const FKey& K) { return Down.Contains(K); }, Keys, bMouse); };
    TestFalse(TEXT("nothing held"), Held(true));
    Down = {EKeys::F};
    TestTrue(TEXT("the rebound attack key holds the attack (before: the bar saw only the left button)"), Held(true));
    TestTrue(TEXT("whether or not the button is the field's"), Held(false));
    Down = {EKeys::LeftMouseButton};
    TestTrue(TEXT("the field's left button holds it, as the strike reads it"), Held(true));
    TestFalse(TEXT("not a click the aim wheel or the page took"), Held(false));
    Down = {EKeys::G};
    TestFalse(TEXT("another key does not"), Held(true));

    // The strike and the bar ask the same question.
    const FString Dir = FPaths::Combine(FPaths::GameSourceDir(), TEXT("CursedLandsUE/Private"));
    FString Strike, Bars;
    if (FFileHelper::LoadFileToString(Strike, *FPaths::Combine(Dir, TEXT("EIDirectControl.cpp")))
        && FFileHelper::LoadFileToString(Bars, *FPaths::Combine(Dir, TEXT("EIEnemyBars.cpp"))))
    {
        TestTrue(TEXT("the strike reads AttackHeld"), Strike.Contains(TEXT("EIDirectInput::AttackHeld(*this, Keys, bMouse)")));
        TestTrue(TEXT("the bar reads AttackHeld"), Bars.Contains(TEXT("EIDirectInput::AttackHeld(*this, DirectKeys,")));
        TestFalse(TEXT("not the left button alone"), Bars.Contains(TEXT("IsInputKeyDown(EKeys::LeftMouseButton), AI")));
    }
    return !HasAnyErrors();
}
#endif
