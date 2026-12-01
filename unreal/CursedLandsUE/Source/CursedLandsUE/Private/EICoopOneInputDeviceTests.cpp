#if WITH_DEV_AUTOMATION_TESTS
// CL-440: the enemy bars asked the input in use twice, the host's HUD PC->LastInputUse() and a guest's
// Guest->GuestEnemyBarDevices(), for one fact: enemy_bars.gd shows() reads PadInput.active == "pad" and
// TouchInput.enabled on every peer (enemy_bars.gd:67-74). Every reader (the bars, their diagnostics and the guide
// frame) asks FieldInputUse now: the seat's record (SeatInputUse) with the seat's own feed read in first
// (SeatRefreshInputUse: a guest's pad drive; the host's record is fed by its input observer as the input comes). A
// write through SeatInputUse (the aim wheel's warp grace, CL-383) reads nothing in.
#include "Dom/JsonObject.h"
#include "EICoopSessionPlayerController.h"
#include "EIFormats_enemybars.h"
#include "EIGamepadSubsystem.h"
#include "EIHUD.h"
#include "EIPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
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
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    if (GI) World->SetGameInstance(GI);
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
    }

    // The guest's own feed, its pad drive, comes in on a read and never through a write (CL-383: the aim wheel's warp
    // grace wrote through SeatInputUse and must keep a pad the record holds).
    ei::enemybars::InputUse* GuestRecord = Guest->SeatInputUse();
    Pad->State.driving = false;
    *GuestRecord = ei::enemybars::InputUse{};
    GuestRecord->gamepad();
    Guest->SeatInputUse()->ignoreMouseUntil = FPlatformTime::Seconds() + 0.2;
    TestTrue(TEXT("guest: a write through its record keeps the pad it holds"), GuestRecord->pad);
    TestFalse(TEXT("guest: a read sees the pad no longer driving"), Guest->FieldInputUse()->pad);
    TestEqual(TEXT("guest: the bars read the keyboard and mouse"), Shown(*GuestHud), FString(TEXT("kbm")));
    Pad->State.driving = true;
    *GuestRecord = ei::enemybars::InputUse{};
    TestTrue(TEXT("guest: a read sees the pad driving"), Guest->FieldInputUse()->pad);
    TestEqual(TEXT("guest: the bars read the pad"), Shown(*GuestHud), FString(TEXT("pad")));
    return !HasAnyErrors();
}
#endif
