// Port audit AUD-62cb36b (combat.gd difficulty: "A network game always plays at 0"): a co-op host who loads a Novice
// save fought at Novice. A network game now answers Normal from EIDifficultyLevel, the value every combat rule reads,
// while the campaign keeps its own setting for its saves and the options screen.
#include "EIGameMode.h"
#include "EIGameData.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINetworkDifficultyTest, "CursedLands.Coop.Session.NetworkDifficulty",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEINetworkDifficultyTest::RunTest(const FString& Parameters)
{
    // The running game's rules profile pins the difficulty; the check runs without it and puts it back.
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen()) { Data = Open; break; }
    const FString PriorRun = EIRulesProfiles::Capture();
    EIRulesProfiles::EndRun();
    ON_SCOPE_EXIT
    {
        EISetNetworkDifficulty(false);
        EISetDifficultyLevel(-1);
        if (!PriorRun.IsEmpty() && Data)
        {
            auto* Old = NewObject<UEISaveGame>();
            Old->RulesSnapshot = PriorRun;
            Old->CampaignId = Data->CampaignId();
            FString Error;
            EIRulesProfiles::Restore(*Old, Error);
        }
    };
    EISetDifficultyLevel(1);  // a Novice save
    EISetNetworkDifficulty(false);
    TestEqual(TEXT("a single-player game plays the save's Novice"), EIDifficultyLevel(), 1);
    EISetNetworkDifficulty(true);
    TestEqual(TEXT("a network game plays at Normal"), EIDifficultyLevel(), 0);
    TestEqual(TEXT("the campaign keeps its Novice for its saves"), EICampaignDifficultyLevel(), 1);
    EISetNetworkDifficulty(false);
    TestEqual(TEXT("back in a single-player game the save's setting applies again"), EIDifficultyLevel(), 1);
    return !HasAnyErrors();
}
#endif
