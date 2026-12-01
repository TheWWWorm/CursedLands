#if WITH_DEV_AUTOMATION_TESTS
#include "EIGfxDetect.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"

// AUD-c5216a9: the project put r.VSync in [SystemSettings], and UGameUserSettings::ApplyNonResolutionSettings skips its
// r.VSync write when that entry exists, so the VSync option never reached the CVar. The graphics test also turned
// VSync off and back at Code priority, which outranks the option's GameSetting writes. Now the entry is gone and the
// test writes at r.VSync's own priority: after a test, the option turns VSync on and off.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVSyncPreferenceTest, "CursedLands.Options.Display.VSyncPreferenceApplies",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)
bool FEIVSyncPreferenceTest::RunTest(const FString& Parameters)
{
    IConsoleVariable* VSync = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"));
    UGameUserSettings* Settings = UGameUserSettings::GetGameUserSettings();
    if (!TestNotNull(TEXT("r.VSync"), VSync) || !TestNotNull(TEXT("game user settings"), Settings)) return false;
    const bool bWasOn = Settings->IsVSyncEnabled();
    ON_SCOPE_EXIT { Settings->SetVSyncEnabled(bWasOn); Settings->ApplyNonResolutionSettings(); };
    int32 Entry = 0;
    TestFalse(TEXT("no [SystemSettings] r.VSync blocks the option"), GConfig->GetInt(TEXT("SystemSettings"), TEXT("r.Vsync"), Entry, GEngineIni));
    // The graphics test's measurement: VSync off, then back, at the priority the CVar already had.
    const uint32 Before = uint32(VSync->GetFlags()) & ECVF_SetByMask;
    const int32 Saved = EIGfxDetect::HoldVSyncOff();
    TestEqual(TEXT("off for the measurement"), VSync->GetInt(), 0);
    EIGfxDetect::RestoreVSync(Saved);
    TestEqual(TEXT("its value back"), VSync->GetInt(), Saved);
    TestEqual(TEXT("its priority unchanged (before: Code)"), uint32(VSync->GetFlags()) & ECVF_SetByMask, Before);
    // The option after a test: on, then off (EIOptions ApplyScreen's calls).
    Settings->SetVSyncEnabled(true);
    Settings->ApplyNonResolutionSettings();
    TestEqual(TEXT("the option turns VSync on"), VSync->GetInt(), 1);
    Settings->SetVSyncEnabled(false);
    Settings->ApplyNonResolutionSettings();
    TestEqual(TEXT("and off"), VSync->GetInt(), 0);
    return true;
}
#endif
