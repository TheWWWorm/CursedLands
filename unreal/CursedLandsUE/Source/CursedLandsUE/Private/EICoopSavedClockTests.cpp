#if WITH_DEV_AUTOMATION_TESTS
// AUD-8fe6f65: only a standalone world wrote the field speed and the tactical pause into a save and read them back: a
// co-op save kept the defaults and a co-op load ignored a save's clock (and kept the current run's speed). As
// Godot's saved_play_clock / restore_play_clock, both now follow the shared clock: the players' speed and pause when
// it is on (single player always), normal speed and running when a co-op game has it off.
#include "EICampaignSubsystem.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayGameMode.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameModeInternal.h"
#include "EISaveGame.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopSavedClockTest, "CursedLands.Coop.Session.SavedClock",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopSavedClockTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    UEICampaignSubsystem* Campaign = Game->GetSubsystem<UEICampaignSubsystem>();
    if (!TestNotNull(TEXT("campaign"), Campaign)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    const bool WasMenuSession = EICoopSessionIdentity::MenuSession();
    const int32 WasClock = EIOptions::Preference("coop_clock");
    const int32 WasSpeed = Campaign->FieldSpeed;
    ON_SCOPE_EXIT
    {
        EICoopSessionIdentity::SetMenuSession(WasMenuSession);
        EIOptions::Set("coop_clock", WasClock);
        Campaign->FieldSpeed = WasSpeed;
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    auto* Mode = World->SpawnActor<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    UEISaveGame* Save = NewObject<UEISaveGame>();

    // Single player: the speed goes in and comes back.
    EICoopSessionIdentity::SetMenuSession(false);
    Campaign->FieldSpeed = 1;
    EIWriteSavedClock(*Mode, *Campaign, *Save);
    TestEqual(TEXT("single player saves fast speed"), Save->FieldSpeed, 1);

    // Co-op with the shared clock on: the same (before: a co-op save kept normal speed).
    EICoopSessionIdentity::SetMenuSession(true);
    EIOptions::Set("coop_clock", 1);
    Save->FieldSpeed = 0;
    EIWriteSavedClock(*Mode, *Campaign, *Save);
    TestEqual(TEXT("a co-op save with the shared clock keeps fast speed"), Save->FieldSpeed, 1);
    Save->bClockPaused = true;
    Campaign->FieldSpeed = 0;
    Mode->bRestorePausedClock = false;
    EIRestoreSavedClock(*Mode, *Campaign, *Save);
    TestEqual(TEXT("and its load restores it (before: ignored)"), Campaign->FieldSpeed, 1);
    TestTrue(TEXT("with the tactical pause"), Mode->bRestorePausedClock);

    // Co-op with the shared clock off: normal speed, running, whatever the save or the current run holds.
    EIOptions::Set("coop_clock", 0);
    Campaign->FieldSpeed = 1;
    EIWriteSavedClock(*Mode, *Campaign, *Save);
    TestEqual(TEXT("without the shared clock a co-op save holds normal speed"), Save->FieldSpeed, 0);
    TestFalse(TEXT("and running"), Save->bClockPaused);
    Save->FieldSpeed = 1;
    Save->bClockPaused = true;
    Mode->bRestorePausedClock = false;
    EIRestoreSavedClock(*Mode, *Campaign, *Save);
    TestEqual(TEXT("its load runs at normal speed (before: the current run's fast speed stayed)"), Campaign->FieldSpeed, 0);
    TestFalse(TEXT("unpaused"), Mode->bRestorePausedClock);
    return !HasAnyErrors();
}
#endif
