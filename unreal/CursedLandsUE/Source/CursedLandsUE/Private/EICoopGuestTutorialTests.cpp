#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopBroadcast.h"
#include "EICoopSessionPlayerController.h"
#include "EIHUD.h"
#include "EIPlayerController.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopGuestTutorialTest, "CursedLands.Coop.Session.AuthoredTutorial",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopGuestTutorialTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated guest world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* PC = World->SpawnActor<AEICoopSessionPlayerController>();
    if (!TestNotNull(TEXT("guest controller"), PC)) return false;
    TestNull(TEXT("HUD not installed before activation"), PC->GetHUD());
    PC->PendingGameplay.Epoch = 3;
    FEICoopGuestEvent Event;
    Event.Kind = EEICoopGuestEvent::Tutorial;
    Event.Entity = 4;
    Event.A = TEXT("zt2");
    EICoopBroadcast::ReadEvent(*PC, Event);
    TestTrue(TEXT("the authored lesson survives receipt before its HUD and baseline"),
        PC->TakeGuestTutorials(3, FPlatformTime::Seconds()).IsEmpty());
    const auto Queued = PC->TakeGuestTutorials(4, FPlatformTime::Seconds());
    if (!TestEqual(TEXT("the lesson is queued for the correct world"), Queued.Num(), 1)) return false;
    TestEqual(TEXT("the original lesson ID is preserved"), Queued[0], Event.A);
    TestTrue(TEXT("a rebaseline cannot redeliver a consumed request"),
        PC->TakeGuestTutorials(4, FPlatformTime::Seconds()).IsEmpty());

    PC->PendingGameplay.Epoch = 4;
    PC->StageGuestTutorial(TEXT("zt1"), 3, 5.0);
    PC->StageGuestTutorial(TEXT("zt4"), 4, 5.0);
    PC->StageGuestTutorial(TEXT("zt11"), 4, 29.5);
    const auto Fresh = PC->TakeGuestTutorials(4, 30.0);
    if (!TestEqual(TEXT("old-world and expired lessons stay out of the active world"), Fresh.Num(), 1)) return false;
    TestEqual(TEXT("fresh lesson still reaches the HUD"), Fresh[0], FString(TEXT("zt11")));

    auto* Hud = World->SpawnActor<AEIHUD>();
    if (!TestNotNull(TEXT("shared tutorial HUD"), Hud)) return false;
    ON_SCOPE_EXIT { Hud->ReleaseTutorialText(); };
    auto* Canvas = NewObject<UCanvas>(Hud);
    Canvas->ClipX = 2560.0f;
    Canvas->ClipY = 1440.0f;
    Hud->SetCanvas(Canvas, nullptr);
    ei::tutorial::Progress Progress;
    Hud->Tutorial.present(TCHAR_TO_UTF8(*Queued[0]), false, Progress);
    Hud->bTutorialUsable = true;
    Hud->DrawTutorial(1.0f);
    TestTrue(TEXT("a usable shared HUD paints the authored card and book"), Hud->TutorialCard.bIsValid && Hud->TutorialBook.bIsValid);
    Hud->bTutorialUsable = false;
    Hud->DrawTutorial(1.0f);
    TestTrue(TEXT("a blocked field removes card and book hit targets"),
        !Hud->TutorialCard.bIsValid && !Hud->TutorialBook.bIsValid);
    TestTrue(TEXT("the same-world card survives a modal"), Hud->Tutorial.visible);
    Hud->ResetGuestTutorialContext();
    TestTrue(TEXT("the next world starts without a pending or visible lesson"),
        !Hud->Tutorial.visible && Hud->Tutorial.pending.empty() && Hud->Tutorial.last.empty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHostTutorialUsableTest, "CursedLands.Campaign.Tutorial.HostUsesSeatRule",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIHostTutorialUsableTest::RunTest(const FString& Parameters)
{
    // CL-369: tutorial_panel.gd _usable is FieldTutorialUsable on every seat. The host's ClickHud pressed the card's
    // buttons by its last frame's own inline rule (no own living unit, aim wheel, journal or camp in it).
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated host world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* PC = World->SpawnActor<AEIPlayerController>();
    auto* Hud = World->SpawnActor<AEIHUD>();
    if (!TestTrue(TEXT("host controller and HUD"), PC && Hud)) return false;
    ON_SCOPE_EXIT { Hud->ReleaseTutorialText(); };
    Hud->PlayerOwner = PC;
    Hud->DialSize = 64.0f;
    ei::tutorial::Progress Progress;
    Hud->Tutorial.present("zt2", false, Progress);
    if (!TestTrue(TEXT("the lesson's card shows"), Hud->Tutorial.visible)) return false;
    // What the previous frame left: a usable card with its close button painted.
    Hud->bTutorialUsable = true;
    Hud->TutorialClose = FBox2D(FVector2D(1000.0, 1000.0), FVector2D(1020.0, 1020.0));
    TestFalse(TEXT("the seat rule: a host with no living own unit has no usable card"), PC->FieldTutorialUsable());
    Hud->ClickHud(1010.0f, 1010.0f);
    TestTrue(TEXT("the host's click asks the seat rule: the card's close is not pressed"), Hud->Tutorial.visible);
    return true;
}
#endif
