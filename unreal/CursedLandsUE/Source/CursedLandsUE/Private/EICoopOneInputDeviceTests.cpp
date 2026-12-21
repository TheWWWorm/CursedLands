#if WITH_DEV_AUTOMATION_TESTS
// CL-440: the enemy bars, diagnostics, Auto view and control guide use one device record per seat.
#include "Dom/JsonObject.h"
#include "EICoopSessionPlayerController.h"
#include "EIFormats_enemybars.h"
#include "EIGamepadSubsystem.h"
#include "EIHUD.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneInputDeviceTest, "CursedLands.Coop.Architecture.OneInputDevice",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneInputDeviceTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance(); break;}
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    // Give the isolated world its own viewport identity so the real pad adapter accepts simulated axes.
    FWorldContext& Isolated = GEngine->CreateNewWorldContext(EWorldType::Game);
    Isolated.SetCurrentWorld(World);
    if (GI) World->SetGameInstance(GI);
    Isolated.GameViewport = NewObject<UGameViewportClient>(GEngine);
    Isolated.GameViewport->Init(Isolated, GI, false);
    const int32 PadEnabled = EIOptions::Get("pad_enabled");
    ON_SCOPE_EXIT { EIOptions::Set("pad_enabled", PadEnabled); };
    EIOptions::Set("pad_enabled", 1);
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("host and guest seats"), Host && Guest)) return false;
    FActorSpawnParameters HostOwned = Spawn, GuestOwned = Spawn;
    HostOwned.Owner = Host;
    GuestOwned.Owner = Guest;
    auto* HostHud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, HostOwned);
    auto* GuestHud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, GuestOwned);
    auto* Pad = UEIGamepadSubsystem::Get(Host);
    if (!TestTrue(TEXT("each seat's HUD and the pad"), HostHud && GuestHud && Pad)) return false;
    // The isolated world never initializes its actors, so nothing gives each HUD its seat as ClientSetHUD does.
    HostHud->PlayerOwner = Host;
    GuestHud->PlayerOwner = Guest;
    const ei::pad::State SavedPad = Pad->State;
    ON_SCOPE_EXIT {Pad->State = SavedPad;};
    Pad->State.config = ei::pad::Config();

    // The bars' diagnostics name the device UpdateEnemyBars reads.
    const auto Shown = [](const AEIHUD& Hud)
    {
        FJsonObject J;
        Hud.EnemyBarFields(J);
        FString Device;
        J.TryGetStringField(TEXT("enemy_bar_input"), Device);
        return Device;
    };
    struct FSeat {const TCHAR* Name; AEICampaignViewController* Seat; ei::enemybars::InputUse* Record; const AEIHUD* Hud;};
    for (const FSeat& S : TArray<FSeat>{{TEXT("host"), Host, Host->SeatInputUse(), HostHud},
        {TEXT("guest"), Guest, Guest->SeatInputUse(), GuestHud}})
    {
        const auto Say = [&S](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), S.Name, What); };
        if (!TestNotNull(*Say(TEXT("the seat's input record")), S.Record)) return false;
        TestTrue(*Say(TEXT("the readers read the seat's own record")), S.Seat->FieldInputUse() == S.Record);

        // The pad drives and the record has seen it: pad on every seat (before: a guest's bars and their diagnostics
        // read GuestEnemyBarDevices behind the guest lookup, and outside it its HUD named no device).
        Pad->State.driving = true;
        *S.Record = ei::enemybars::InputUse{};
        S.Record->gamepad();
        TestTrue(*Say(TEXT("the pad is in use")), S.Seat->FieldInputUse()->pad);
        TestEqual(*Say(TEXT("the bars read the pad")), Shown(*S.Hud), FString(TEXT("pad")));

        // A touch, the pad idle: touch on every seat.
        Pad->State.driving = false;
        *S.Record = ei::enemybars::InputUse{};
        S.Record->touching(FPlatformTime::Seconds());
        const ei::enemybars::InputUse* Use = S.Seat->FieldInputUse();
        TestTrue(*Say(TEXT("a touch is in use")), Use->touch && !Use->pad);
        TestEqual(*Say(TEXT("the bars read the touch")), Shown(*S.Hud), FString(TEXT("touch")));

        // The keyboard and mouse.
        *S.Record = ei::enemybars::InputUse{};
        TestEqual(*Say(TEXT("the bars read the keyboard and mouse")), Shown(*S.Hud), FString(TEXT("kbm")));

        // A write alone must not turn a cursor warp into a real input change.
        S.Record->gamepad();
        S.Seat->PlaceCursor(240, 150);
        TestTrue(*Say(TEXT("a warp preserves the last observed device")), S.Record->pad);
        TestFalse(*Say(TEXT("a read sees the pad no longer driving")), S.Seat->FieldInputUse()->pad);
        TestEqual(*Say(TEXT("the bars read the keyboard and mouse after disconnect")), Shown(*S.Hud), FString(TEXT("kbm")));
        Pad->State.driving = true;
        TestTrue(*Say(TEXT("a read sees the pad driving")), S.Seat->FieldInputUse()->pad);
        TestEqual(*Say(TEXT("the bars read the reconnected pad")), Shown(*S.Hud), FString(TEXT("pad")));

        // The HUD flushes simulated X and Y together. An earlier mouse vector must not
        // take the pad back after a newer stick movement in the same frame.
        World->AddController(S.Seat);
        ON_SCOPE_EXIT {World->RemoveController(S.Seat);};
        if (!TestTrue(*Say(TEXT("the adapter sees this seat")), World->GetFirstPlayerController() == S.Seat)) return false;
        Pad->State = ei::pad::State{};
        const auto Axis = [&](FKey Key, float Value)
        {
            return S.Seat->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Axis, Value, 1));
        };
        Axis(EKeys::MouseX, 24.0f);
        Axis(EKeys::MouseY, 32.0f);
        if (!TestTrue(*Say(TEXT("the newer stick takes over")), Axis(EKeys::Gamepad_LeftX, 1.0f) && Pad->Driving())) return false;
        S.Seat->FlushInputDeviceMouse();
        TestEqual(*Say(TEXT("Auto keeps the newer stick")), S.Seat->FieldViewFor(0), 2);
        TestEqual(*Say(TEXT("the HUD keeps the newer stick")), Shown(*S.Hud), FString(TEXT("pad")));

        // Reverse the order. This 30-pixel diagonal would cross 40 if X and Y counted separately.
        Axis(EKeys::Gamepad_LeftX, 1.0f);
        Axis(EKeys::MouseX, 24.0f);
        Axis(EKeys::MouseY, 18.0f);
        S.Seat->FlushInputDeviceMouse();
        TestTrue(*Say(TEXT("one diagonal below 40 pixels keeps the pad")), Pad->Driving());
        Axis(EKeys::MouseX, 10.0f);
        Axis(EKeys::Gamepad_LeftX, 0.0f);
        S.Seat->FlushInputDeviceMouse();
        TestEqual(*Say(TEXT("40 pixels yield to the mouse even with a neutral stick sample")), S.Seat->FieldViewFor(0), 1);
        TestEqual(*Say(TEXT("the HUD agrees on the newer mouse")), Shown(*S.Hud), FString(TEXT("kbm")));

        Axis(EKeys::MouseX, 41.0f);
        Axis(EKeys::Gamepad_RightTriggerAxis, .8f);
        S.Seat->FlushInputDeviceMouse();
        TestTrue(*Say(TEXT("a fresh trigger press supersedes the older mouse")), Pad->Driving());
        Axis(EKeys::MouseX, 40.0f);
        Axis(EKeys::Gamepad_RightTriggerAxis, .8f);
        S.Seat->FlushInputDeviceMouse();
        TestFalse(*Say(TEXT("a held trigger is not a second press")), Pad->Driving());
        Axis(EKeys::Gamepad_RightTriggerAxis, 0.0f);
    }
    return !HasAnyErrors();
}
#endif
