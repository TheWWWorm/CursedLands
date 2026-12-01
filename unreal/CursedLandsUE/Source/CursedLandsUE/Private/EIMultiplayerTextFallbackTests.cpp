#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-3b90e99: the original keeps the multiplayer game's texts in textslmp.res, and hundreds of unit titles
// the campaign's units use exist only there (lmp_banshee_gipath_fighter_2: "Weak banshee" in English). Unreal read that
// archive only while LMP was active, so in the campaign those units had no title. GameData::text now falls back to it
// in every mode, as game_data.gd archive_text.
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMultiplayerTextFallbackTest, "CursedLands.Campaign.Text.MultiplayerTextFallback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMultiplayerTextFallbackTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen())) return false;
    const ei::GameData& Game = Data->Game();
    if (!Game.textLmpArchive())
    {
        AddInfo(TEXT("this install has no textslmp.res: skipped"));
        return true;
    }
    // A multiplayer-only title: absent or empty in texts.res, present in textslmp.res.
    const std::string Key = "unit lmp_banshee_gipath_fighter_2";
    const ei::ResArchive* Primary = Game.textArchive();
    const bool bPrimaryEmpty = !Primary || Primary->read(Key).empty();
    const bool bLmpHas = !Game.textLmpArchive()->read(Key).empty();
    if (!bPrimaryEmpty || !bLmpHas)
    {
        AddInfo(TEXT("this install's archives do not split that title: only the shared rule runs"));
    }
    else
    {
        TestFalse(TEXT("the campaign reads the multiplayer-only title (before: empty outside LMP)"), Game.text(Key).empty());
    }
    return !HasAnyErrors();
}
#endif
