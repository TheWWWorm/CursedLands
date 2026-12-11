#if WITH_DEV_AUTOMATION_TESTS
// PAR-acd7acc: a clicked zone exit was not saved. A load resumed the hero's walk into the exit (GH-251) but the exit
// was no longer armed, so with auto_exit off the party stood in it and no leave box opened. The original keeps the
// pending exit in its save (ei-rebuild ui_battle.cpp exitPending / pendingExit). The save now keeps the first
// player's armed exit and a load arms it again once that player exists.
#include "EIPlayGameMode.h"
#include "EIPlayGameModeInternal.h"
#include "EIPlayerController.h"
#include "EISaveGame.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISavedArmedExitTest, "CursedLands.Campaign.Exits.SavedArmedExit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISavedArmedExitTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    auto* Mode = World->SpawnActor<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    UEISaveGame* Save = NewObject<UEISaveGame>();
    TestEqual(TEXT("an older save has no armed exit"), Save->ExitArmed, -1);

    // A load before the first player exists keeps the exit until it does.
    Save->ExitArmed = 2;
    EIRestoreSavedExit(*Mode, *Save);
    EIApplySavedExit(*Mode);
    TestEqual(TEXT("held while there is no player"), Mode->RestoreExitArmed, 2);

    auto* PC = World->SpawnActor<AEIPlayerController>();
    if (!TestNotNull(TEXT("first player"), PC)) return false;
    // A login lists the player's controller in the world; a bare isolated world has no login.
    if (World->GetFirstPlayerController() != PC) World->AddController(PC);
    TestTrue(TEXT("it is the world's first player"), World->GetFirstPlayerController() == PC);
    TestEqual(TEXT("a fresh player has no armed exit"), PC->ArmedExit(), -1);
    EIApplySavedExit(*Mode);
    TestEqual(TEXT("the load arms the saved exit again (before: lost)"), PC->ArmedExit(), 2);
    TestEqual(TEXT("once"), Mode->RestoreExitArmed, -1);

    // The save writes the player's armed exit, and none when nothing is armed.
    Save->ExitArmed = -1;
    EIWriteSavedExit(*Mode, *Save);
    TestEqual(TEXT("the armed exit goes into the save"), Save->ExitArmed, 2);
    PC->RestoreArmedExit(-1);
    EIWriteSavedExit(*Mode, *Save);
    TestEqual(TEXT("no armed exit saves none"), Save->ExitArmed, -1);
    EIRestoreSavedExit(*Mode, *Save);
    PC->RestoreArmedExit(1);
    EIApplySavedExit(*Mode);
    TestEqual(TEXT("loading a save without one leaves the player alone"), PC->ArmedExit(), 1);
    return !HasAnyErrors();
}
#endif
