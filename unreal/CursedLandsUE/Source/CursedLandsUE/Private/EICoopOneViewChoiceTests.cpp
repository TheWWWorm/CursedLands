#if WITH_DEV_AUTOMATION_TESTS
// CL-448: direct_control.gd active() is wants(control_mode, PadInput.enabled() and PadInput.active == "pad") on every
// peer (direct_control.gd:138-148): Auto (control_mode 0) takes a direct view while the pad is the input in use. The
// host chose its view from its own record (LastInputUse().pad: ApplyControlMode, TickDirectView's Auto), a guest from
// its pad's drive (TickGuestDirect's Pad->Driving()). Both seats ask FieldViewFor now, over the seat's FieldInputUse
// (CL-440). PadInput._input drops a disabled pad's events (pad_input.gd:149-152): the host's record took them, so its
// Auto view followed a disabled pad where a guest's did not.
#include "EICoopSessionPlayerController.h"
#include "EIFormats_enemybars.h"
#include "EIGamepadSubsystem.h"
#include "EIPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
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
        // The keyboard and mouse: the pad idle and the record without it.
        Pad->State.driving = false;
        *S.Record = ei::enemybars::InputUse{};
        TestEqual(*Say(TEXT("Auto with the keyboard and mouse is tactical")), S.Seat->FieldViewFor(0), 1);
        TestEqual(*Say(TEXT("third person holds without the pad")), S.Seat->FieldViewFor(2), 2);
        TestEqual(*Say(TEXT("first person holds without the pad")), S.Seat->FieldViewFor(3), 3);
    }

    // A disabled pad is never the input in use (PadInput._input): a guest's drive asks it (Driving), and the host's
    // record no longer takes the disabled pad's presses (before: its Auto view went to the shoulder).
    Pad->State.config.enabled = false;
    Pad->State.driving = true;
    *Guest->SeatInputUse() = ei::enemybars::InputUse{};
    TestEqual(TEXT("guest: Auto with a disabled pad is tactical"), Guest->FieldViewFor(0), 1);
    *Host->SeatInputUse() = ei::enemybars::InputUse{};
    Host->RecordInputDeviceKey(EKeys::Gamepad_FaceButton_Bottom, IE_Pressed, 1.0f);
    TestFalse(TEXT("host: a disabled pad's press does not make it the input in use"), Host->SeatInputUse()->pad);
    TestEqual(TEXT("host: Auto with a disabled pad is tactical (before: the shoulder view)"), Host->FieldViewFor(0), 1);
    Pad->State.config.enabled = true;
    Host->RecordInputDeviceKey(EKeys::Gamepad_FaceButton_Bottom, IE_Pressed, 1.0f);
    TestEqual(TEXT("host: Auto with an enabled pad's press takes the shoulder view"), Host->FieldViewFor(0), 2);
    TestEqual(TEXT("guest: Auto with an enabled pad driving takes the shoulder view"), Guest->FieldViewFor(0), 2);
    return !HasAnyErrors();
}
#endif
