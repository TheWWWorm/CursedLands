#if WITH_DEV_AUTOMATION_TESTS
// AUD-0252355: the press only starts the right gesture; a release that never dragged 3 px clears the selection.
#include "EIArenaGameMode.h"
#include "EIArenaState.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaRightGestureTest, "CursedLands.Arena.RightDragKeepsTheSelection",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaRightGestureTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance()) {Game = W->GetGameInstance(); break;}
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    FURL URL;
    URL.AddOption(TEXT("game=/Script/CursedLandsUE.EIArenaGameMode"));
    if (!TestTrue(TEXT("isolated arena game mode"), World->SetGameMode(URL))) return false;
    AEIArenaGameMode* Mode = World->GetAuthGameMode<AEIArenaGameMode>();
    if (!TestNotNull(TEXT("arena mode"), Mode)) return false;
    ON_SCOPE_EXIT {if (Mode->Arena) Mode->Arena.Reset();};
    Mode->Arena.Reset(new FEIArenaState());
    AEIArenaController* PC = World->SpawnActor<AEIArenaController>();
    if (!TestNotNull(TEXT("arena controller"), PC)) return false;
    const auto Hold = [&] {Mode->Arena->Selected = 5; Mode->Arena->PickedItem = 2;};

    // A right drag (the tick's motion feed passes 3 px): the selection and the held item survive press and release.
    Hold();
    PC->RightPressed();
    TestEqual(TEXT("the press alone keeps the selection (before: it cleared it)"), Mode->Arena->Selected, 5);
    TestTrue(TEXT("the tick's pointer motion turns the view"), PC->RightButton.move(2, 0) == false && PC->RightButton.move(3, 1) == true);
    PC->RightReleased();
    TestEqual(TEXT("after a drag the selection stays"), Mode->Arena->Selected, 5);
    TestEqual(TEXT("and so does the held item"), Mode->Arena->PickedItem, 2);
    // A stationary click: the release clears them.
    Hold();
    PC->RightPressed();
    PC->RightButton.move(1, 1);
    PC->RightReleased();
    TestEqual(TEXT("a click clears the selection"), Mode->Arena->Selected, 0);
    TestEqual(TEXT("and the held item"), Mode->Arena->PickedItem, 0);
    return !HasAnyErrors();
}
#endif
