#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionPlayerController.h"
#include "EIPlayerController.h"
#include "EIGamepadSubsystem.h"
#include "EIFormats_enemybars.h"
#include "EIOptions.h"
#include "EICoopTestSeat.h"
#include "EIFormats_options.h"
#include "GameFramework/PlayerInput.h"
#include "InputKeyEventArgs.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/Function.h"

// CL-383: the aimed-strike wheel's open and close had a host copy (AEIPlayerController::OpenAimWheel) and a guest copy
// (OpenGuestAimWheel). The guest's kept a direct view's mouse look captured under the wheel, warped a pointer the pad
// had placed, and let that warp count as mouse use (the pad lost the device). Both seats now open through
// FieldOpenAimWheel (pad_field.gd open_keyboard_aim, one function on every peer). Each seat here opens its wheel through
// the shared opening that FieldAimWheelTick calls on Alt, with mouse look held and the pad
// owning the device: mouse look lets go, the warp is no mouse use, and a placed pointer is not warped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneAimWheelTest, "CursedLands.Coop.Architecture.OneAimWheel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneAimWheelTest::RunTest(const FString& Parameters)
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
    if (!TestTrue(TEXT("host and guest seats"), Host && Guest)) return false;
    auto* Pad = UEIGamepadSubsystem::Get(Host);
    if (!TestNotNull(TEXT("gamepad adapter"), Pad)) return false;
    const auto SavedPad = Pad->State;
    ON_SCOPE_EXIT {Pad->State = SavedPad;};
    Pad->State.config.enabled = true;
    ON_SCOPE_EXIT {Host->FieldRemoveAimWheel(); Guest->FieldRemoveAimWheel();};

    const auto Check = [this, Pad](const TCHAR* Seat, AEICampaignViewController& PC, TFunctionRef<void()> Open,
        TFunctionRef<void()> Close, bool& bLookCaptured)
    {
        const auto Say = [Seat](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Seat, What); };
        // Alt in a fight: a direct view's mouse look holds the pointer and the pad owns the device.
        PC.PlacedCursor.Reset();
        bLookCaptured = true;
        Pad->State.ignoreMouseUntil = 0;
        Pad->State.active();
        const int32 Opens = PC.AimWheelOpens, Warps = PC.AimWheelWarps;
        Open();
        TestTrue(*Say(TEXT("the wheel is open")), PC.bAimWheelOpen);
        TestEqual(*Say(TEXT("one open")), PC.AimWheelOpens - Opens, 1);
        TestTrue(*Say(TEXT("the pointer is shown")), PC.bShowMouseCursor);
        TestFalse(*Say(TEXT("mouse look lets the pointer go (before: the guest kept it captured)")), bLookCaptured);
        TestEqual(*Say(TEXT("the pointer goes to the wheel's centre")), PC.AimWheelWarps - Warps, 1);
        PC.RecordInputDeviceMouse(FVector2D(60.0, 0.0));
        TestTrue(*Say(TEXT("that warp is no mouse use: the pad keeps the device (before: the guest's warp took it)")), Pad->Driving() && PC.FieldInputUse()->pad);
        Close();
        TestFalse(*Say(TEXT("the wheel is closed")), PC.bAimWheelOpen);

        // A pointer the pad placed stays where it is: no warp, no warp grace, the device unchanged.
        PC.PlacedCursor = FVector2D(321.0, 123.0);
        Pad->State.ignoreMouseUntil = 0;
        Pad->State.active();
        const int32 Placed = PC.AimWheelWarps;
        Open();
        TestEqual(*Say(TEXT("a placed pointer is not warped (before: the guest warped it)")), PC.AimWheelWarps - Placed, 0);
        TestTrue(*Say(TEXT("no warp grace without a warp")), Pad->State.ignoreMouseUntil == 0.0);
        TestTrue(*Say(TEXT("the pad still owns the device")), Pad->Driving() && PC.FieldInputUse()->pad);
        Close();
        PC.PlacedCursor.Reset();
    };
    Check(TEXT("host"), *Host, [Host] { Host->FieldOpenAimWheel(false); }, [Host] { Host->FieldCloseAimWheel(); },
        Host->bDirectCaptured);
    EICoopTestSeat::Set(World, NM_Client);
    Check(TEXT("guest"), *Guest, [Guest] { Guest->FieldOpenAimWheel(false); }, [Guest] { Guest->FieldCloseAimWheel(); },
        Guest->bDirectCaptured);
    // A network game never pauses for the wheel: the guest seat holds no pause.
    TestFalse(TEXT("the guest's wheel holds no pause"), Guest->GetWorld()->IsPaused());
    EICoopTestSeat::Set(World, NM_Standalone);
    // A changed aim key must also reach a controller that did not receive the options screen's callback.
    const auto Before = EIOptions::Keys();
    const int32 Once = EIOptions::Get("aim_press_once");
    ON_SCOPE_EXIT {EIOptions::Keep("aim_press_once", Once); EIOptions::Commit(EIOptions::Values(), &Before);};
    EIOptions::Keep("aim_press_once", 0);
    TestEqual(TEXT("the host starts with no held part"), Host->FieldHeldAim(), -1);
    TestEqual(TEXT("the guest starts with no held part"), Guest->FieldHeldAim(), -1);
    auto Map = Before;
    Map[ei::options::layoutAction("cs_head", AEIPlayerController::ClassicKeyLayout())] = {"F9"};
    if (!TestTrue(TEXT("save a new head key"), EIOptions::Commit(EIOptions::Values(), &Map))) return false;
    if (!TestTrue(TEXT("F9 is now the selected head binding"), AEIPlayerController::OptionKeysNow(TEXT("cs_head")).Contains(EKeys::F9))) return false;
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        if (!Seat->PlayerInput) Seat->PlayerInput = NewObject<UPlayerInput>(Seat);
        Seat->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::F9, IE_Pressed, 1.0f));
        Seat->PlayerInput->ProcessInputStack({}, 0.0f, false);
        TestTrue(TEXT("the remapped key is physically down"), Seat->IsInputKeyDown(EKeys::F9));
        TestEqual(Seat == Host ? TEXT("host aims at the head") : TEXT("guest aims at the head"), Seat->FieldHeldAim(), 0);
        Seat->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::F9, IE_Released, 0.0f));
        Seat->PlayerInput->ProcessInputStack({}, 0.0f, false);
        TestEqual(TEXT("release removes the aim"), Seat->FieldHeldAim(), -1);
    }
    // CL-949. A direct view remains chosen while its driven body changes. A remap belongs to the view.
    Host->DirectMode = 2;
    Guest->DirectMode = 2;
    Guest->GuestDirect.Entity = 0;
    Host->DirectKeys.Add(TEXT("direct_aim"), {EKeys::G});
    Guest->DirectKeys.Add(TEXT("direct_aim"), {EKeys::G});
    TArray<FKey> HostKeys, GuestKeys;
    TestTrue(TEXT("host reads the direct binding without a driven body"), Host->FieldDirectAimKeys(HostKeys));
    TestTrue(TEXT("guest reads the direct binding without a driven body"), Guest->FieldDirectAimKeys(GuestKeys));
    TestTrue(TEXT("both seats read the remap"), HostKeys == TArray<FKey>{EKeys::G} && GuestKeys == HostKeys);
    for (bool bPointer : {false, true})
    {
        Host->bDirectPointer = Guest->bDirectPointer = bPointer;
        for (AEICampaignViewController* Seat : TArray<AEICampaignViewController*>{Host, Guest})
        {
            Seat->FieldOpenAimWheel(true);
            TestEqual(TEXT("only the direct view without a pointer centres the wheel"), Seat->bAimWheelDirect, !bPointer);
            Seat->FieldCloseAimWheel();
        }
    }
    return true;
}
#endif
