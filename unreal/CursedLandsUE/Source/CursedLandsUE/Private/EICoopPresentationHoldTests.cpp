#if WITH_DEV_AUTOMATION_TESTS
// AUD-21db16f, AUD-d1dde5e: a co-op film and the ending hold the shared world. The menu-hosted session's pause policy
// refuses an ordinary pause request, so the film's and the ending's pauses took nothing and the world (combat, the
// script clock) ran on under them. They take the session hold (AEIPlayGameMode::HoldPause) and the presentation
// gates the guests' commands (PresentationHoldsWorld).
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayGameMode.h"
#include "EIMovieSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopPresentationHoldTest, "CursedLands.Coop.Session.PresentationHold",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopPresentationHoldTest::RunTest(const FString& Parameters)
{
    UGameInstance* Instance = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            Instance = Existing->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("native game instance"), Instance)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated co-op world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Instance);
    const bool WasMenuSession = EICoopSessionIdentity::MenuSession();
    ON_SCOPE_EXIT
    {
        EICoopSessionIdentity::SetMenuSession(WasMenuSession);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    EICoopSessionIdentity::SetMenuSession(true);
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EICoopSessionPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("installs the actual network game mode"), World->SetGameMode(URL))) return false;
    auto* Mode = World->GetAuthGameMode<AEICoopSessionPlayGameMode>();
    auto* Host = World->SpawnActor<APlayerController>();
    auto* Pauser = World->SpawnActor<APlayerState>();
    if (!TestTrue(TEXT("network mode, host controller and its player state"), Mode && Host && Pauser)) return false;
    Host->PlayerState = Pauser;
    // The game instance's own films (the start's logos) stand still for the test; each state is set below.
    UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(World);
    if (!TestNotNull(TEXT("the game instance's film player"), Movie)) return false;
    TGuardValue<bool> Playing(Movie->bPlaying, false), Held(Movie->bHeld, false), Waiting(Movie->bWaitingPeers, false);

    // The reported failure: the ordinary request the film and the ending made is refused in a network game.
    TestFalse(TEXT("an ordinary pause request is refused in a menu-hosted session"), Host->SetPause(true));
    TestFalse(TEXT("so the world would run on under the film"), World->IsPaused());

    // The fix: the presentation takes the session hold, and it takes.
    TestFalse(TEXT("no presentation holds the world at first"), Mode->PresentationHoldsWorld());
    TestTrue(TEXT("the film's and the ending's hold pauses the shared world"), Mode->HoldPause(Host));
    TestTrue(TEXT("the world is paused under the hold"), World->IsPaused());
    TestFalse(TEXT("the hold is the presentation's only: ordinary requests stay refused"), Mode->bSessionHold);

    // The ending holds the world (and gates the guests' commands) for its whole length.
    Mode->bEnding = true;
    TestTrue(TEXT("the ending holds the world"), Mode->PresentationHoldsWorld());
    Mode->bEnding = false;
    TestFalse(TEXT("the hold ends with the ending"), Mode->PresentationHoldsWorld());
    // A film the host finished first, held for the guests (Session._release_movie), still holds it: its travel and
    // the guests' commands wait.
    Movie->bHeld = true;
    TestTrue(TEXT("a film held for the guests holds the world"), Mode->PresentationHoldsWorld());
    Movie->bHeld = false;
    Movie->bWaitingPeers = true;
    TestTrue(TEXT("a film waiting for the peers holds the world"), Mode->PresentationHoldsWorld());
    Movie->bWaitingPeers = false;

    // The film's own release clears the pause it took.
    Host->SetPause(false);
    TestFalse(TEXT("the presentation's release unpauses"), World->IsPaused());
    return true;
}
#endif
