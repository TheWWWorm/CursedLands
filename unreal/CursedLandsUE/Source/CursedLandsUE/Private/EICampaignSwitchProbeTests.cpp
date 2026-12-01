#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-9e42c0c (DataSwitch.switch_to): the campaign button remembered a registered folder that merely existed
// and reloaded the menu on it; an incomplete folder or another edition was found only after the saved choice had
// changed. UEIGameDataSubsystem::ProbeRoot now opens the folder as a whole game and checks its campaign first.
#include "EIGameData.h"
#include "EIFormats.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSwitchProbeTest, "CursedLands.Menu.CampaignSwitchProbe",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignSwitchProbeTest::RunTest(const FString& Parameters)
{
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen()) { Data = Open; break; }
    if (!TestNotNull(TEXT("an open game"), Data)) return false;
    const FString Root = Data->CampaignRoot();
    const FString Campaign = Data->CampaignId();
    FString Error;
    TestTrue(TEXT("the open game's folder passes"), UEIGameDataSubsystem::ProbeRoot(Root, FString(), Error));
    TestTrue(TEXT("and is the campaign it was opened as"), UEIGameDataSubsystem::ProbeRoot(Root, Campaign, Error));
    const FString Other = Campaign == TEXT("lost_in_astral") ? TEXT("original") : TEXT("lost_in_astral");
    TestFalse(TEXT("a folder of another campaign is refused for this one's button"), UEIGameDataSubsystem::ProbeRoot(Root, Other, Error));
    TestTrue(TEXT("the refusal names the campaign found"), Error.Contains(Campaign));
    const FString Empty = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Tests"), TEXT("SwitchProbe-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    if (!TestTrue(TEXT("an empty folder"), IFileManager::Get().MakeDirectory(*Empty, true))) return false;
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Empty, false, true); };
    TestFalse(TEXT("an existing folder without the game's archives is refused"), UEIGameDataSubsystem::ProbeRoot(Empty, Campaign, Error));
    TestFalse(TEXT("an empty path is refused"), UEIGameDataSubsystem::ProbeRoot(FString(), FString(), Error));
    TestTrue(TEXT("the probe left the session's game open"), Data->IsOpen() && Data->CampaignRoot() == Root);
    // The probe opens a second game, whose ai.reg would replace the process's tuning (AUD-8046d1d): it keeps it.
    const ei::play::Tuning Before = ei::play::tuning();
    ON_SCOPE_EXIT { ei::play::setTuning(Before); };
    ei::play::Tuning Sentinel = Before;
    Sentinel.followMinDist = 123.25f;
    ei::play::setTuning(Sentinel);
    UEIGameDataSubsystem::ProbeRoot(Root, Campaign, Error);
    TestEqual(TEXT("the probe leaves the process's AI tuning as it was"), ei::play::tuning().followMinDist, 123.25f);
    return !HasAnyErrors();
}
#endif
