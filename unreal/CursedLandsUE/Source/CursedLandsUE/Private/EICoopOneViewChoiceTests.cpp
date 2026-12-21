#if WITH_DEV_AUTOMATION_TESTS
// CL-448: only a driving, enabled controller selects the shoulder camera in Auto mode.
#include "EICoopSessionPlayerController.h"
#include "EIFormats_enemybars.h"
#include "EIGamepadSubsystem.h"
#include "EIPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneViewChoiceTest, "CursedLands.Coop.Architecture.OneViewChoice",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneViewChoiceTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance(); break;}
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    if (GI) World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Pad = UEIGamepadSubsystem::Get(Host);
    if (!TestTrue(TEXT("host and guest seats and the pad"), Host && Guest && Pad)) return false;
    const ei::pad::State SavedPad = Pad->State;
    ON_SCOPE_EXIT {Pad->State = SavedPad;};
    Pad->State.config = ei::pad::Config();

    // control_mode 0 Auto, 1 classic, 2 third person, 3 first person; the view 1 tactical, 2 shoulder, 3 eyes.
    struct FSeat {const TCHAR* Name; AEICampaignViewController* Seat; ei::enemybars::InputUse* Record;};
    for (const FSeat& S : TArray<FSeat>{{TEXT("host"), Host, Host->SeatInputUse()}, {TEXT("guest"), Guest, Guest->SeatInputUse()}})
    {
        const auto Say = [&S](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), S.Name, What); };
        if (!TestNotNull(*Say(TEXT("the seat's input record")), S.Record)) return false;
        // The pad in use: it drives and the record has seen it.
        Pad->State.driving = true;
        *S.Record = ei::enemybars::InputUse{};
        S.Record->gamepad();
        TestEqual(*Say(TEXT("Auto with the pad takes the shoulder view")), S.Seat->FieldViewFor(0), 2);
        TestEqual(*Say(TEXT("classic stays tactical with the pad")), S.Seat->FieldViewFor(1), 1);
        TestEqual(*Say(TEXT("third person with the pad")), S.Seat->FieldViewFor(2), 2);
        TestEqual(*Say(TEXT("first person with the pad")), S.Seat->FieldViewFor(3), 3);
        // A disconnect at the next pad tick sends no keyboard or mouse event to clear the previous input.
        Pad->State.device = 7;
        TestFalse(*Say(TEXT("the owning pad disconnects")), Pad->State.ownerConnection(false, false));
        TestFalse(*Say(TEXT("the disconnected pad stops driving")), Pad->Driving());
        TestEqual(*Say(TEXT("Auto returns to tactical immediately on disconnect")), S.Seat->FieldViewFor(0), 1);
        TestFalse(*Say(TEXT("the HUD no longer reports a pad in use")), S.Record->pad);
        TestEqual(*Say(TEXT("an explicit shoulder view survives disconnect")), S.Seat->FieldViewFor(2), 2);
        // The keyboard and mouse: the pad idle and the record without it.
        Pad->State.driving = false;
        *S.Record = ei::enemybars::InputUse{};
        TestEqual(*Say(TEXT("Auto with the keyboard and mouse is tactical")), S.Seat->FieldViewFor(0), 1);
        TestEqual(*Say(TEXT("third person holds without the pad")), S.Seat->FieldViewFor(2), 2);
        TestEqual(*Say(TEXT("first person holds without the pad")), S.Seat->FieldViewFor(3), 3);

        // The pad observer sees this move before the HUD. A warp must preserve the drive itself.
        Pad->State.driving = true;
        Pad->State.ignoreMouseUntil = Pad->State.mouseRun = 0;
        S.Seat->PlaceCursor(240, 150);
        Pad->State.mouse(60, 0, FPlatformTime::Seconds());
        TestTrue(*Say(TEXT("a cursor warp does not hand the gamepad to the mouse")), Pad->Driving());
        Pad->State.ignoreMouseUntil = 0;
        Pad->State.mouse(60, 0, FPlatformTime::Seconds());
        TestFalse(*Say(TEXT("real movement after the warp still releases the pad")), Pad->Driving());

        // The viewport can forward a touch without Slate delivering a mouse event.
        *S.Record = {};
        S.Seat->InputTouch(FTouchId(FInputDeviceId::CreateFromInternalId(0), ETouchIndex::Touch1),
            ETouchType::Ended, FVector2D(240, 150), 0, 0);
        TestTrue(*Say(TEXT("a viewport touch is visible to the HUD")), S.Seat->FieldInputUse()->touch);
    }

    // A disabled pad stays inactive even when it was driving at the last tick.
    Pad->State.config.enabled = false;
    Pad->State.driving = true;
    TestEqual(TEXT("guest: disabling a driving pad restores tactical Auto"), Guest->FieldViewFor(0), 1);
    TestEqual(TEXT("host: disabling a driving pad restores tactical Auto"), Host->FieldViewFor(0), 1);
    TestFalse(TEXT("a disabled press is rejected"), Pad->State.button(7, "A", true, 0, ei::pad::Route::Field));
    TestFalse(TEXT("host: disabled press cannot select the pad"), Host->FieldInputUse()->pad);
    TestFalse(TEXT("guest: disabled press cannot select the pad"), Guest->FieldInputUse()->pad);
    Pad->State.config.enabled = true;
    TestTrue(TEXT("an enabled press is accepted"), Pad->State.button(7, "A", true, 1, ei::pad::Route::Field));
    TestEqual(TEXT("host: Auto with an enabled pad takes the shoulder view"), Host->FieldViewFor(0), 2);
    TestEqual(TEXT("guest: Auto with an enabled pad takes the shoulder view"), Guest->FieldViewFor(0), 2);
    return !HasAnyErrors();
}
#endif
