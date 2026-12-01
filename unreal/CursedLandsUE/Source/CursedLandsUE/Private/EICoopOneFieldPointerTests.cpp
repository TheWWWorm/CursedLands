#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionPlayerController.h"
#include "EIPlayerController.h"
#include "EIFormats_enemybars.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/Function.h"

// CL-418: the seat's field pointer had a host copy (AEIPlayerController::CursorPosition: a placed pointer first, then
// the seat's read) and a guest copy (AEICoopPlayerController::HUDPointer: the mouse alone), and PlaceCursor was the
// host's. Godot has one pointer per peer (get_viewport().get_mouse_position(), pad_field.gd:885) that warp_mouse moves
// (pad_field.gd:899; pad_ui.gd:96 marks a warp as no mouse use). Both seats now read FieldPointerAt and place through
// the shared PlaceCursor (the rest of the shared read, mouse look's centre and the mouse, is OneMouseLookPointer's:
// CL-425). There is no viewport here, so only a placed pointer can be read (before: the guest's read never saw it).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneFieldPointerTest, "CursedLands.Coop.Architecture.OneFieldPointer",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneFieldPointerTest::RunTest(const FString& Parameters)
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
    ON_SCOPE_EXIT {Host->PlacedCursor.Reset(); Guest->PlacedCursor.Reset(); Guest->GuestDirect.Entity = 0;};
    Host->PlacedCursor.Reset();
    Guest->PlacedCursor.Reset();
    float X = 0.0f, Y = 0.0f;
    TestFalse(TEXT("host: nothing placed and no mouse here: no pointer"), Host->CursorPosition(X, Y));
    TestFalse(TEXT("guest: nothing placed and no mouse here: no pointer"), Guest->HUDPointer(X, Y));

    const auto Check = [this, &X, &Y](const TCHAR* Seat, AEICampaignViewController& PC, ei::enemybars::InputUse& Use,
        TFunctionRef<bool(float&, float&)> Field, TFunctionRef<bool(float&, float&)> Wheel)
    {
        const auto Say = [Seat](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Seat, What); };
        const auto At = [&X, &Y] { return X == 321.0f && Y == 123.0f; };
        Use = ei::enemybars::InputUse{};
        PC.PlaceCursor(321, 123);
        TestTrue(*Say(TEXT("the shared PlaceCursor keeps the point")),
            PC.PlacedCursor.IsSet() && PC.PlacedCursor->Equals(FVector2D(321.0, 123.0)));
        TestTrue(*Say(TEXT("the warp is no mouse use (pad_ui.gd ignore_mouse_until)")), Use.ignoreMouseUntil > FPlatformTime::Seconds());
        X = Y = 0.0f;
        TestTrue(*Say(TEXT("the shared read gives the placed pointer")), PC.FieldPointerAt(X, Y) && At());
        X = Y = 0.0f;
        TestTrue(*Say(TEXT("the seat's field pointer is the placed one (before: the guest's read only its mouse)")), Field(X, Y) && At());
        X = Y = 0.0f;
        TestTrue(*Say(TEXT("the aim wheel's hover reads it")), Wheel(X, Y) && At());
    };
    Check(TEXT("host"), *Host, Host->DeviceInput,
        [Host](float& PX, float& PY) { return Host->CursorPosition(PX, PY); },
        [Host](float& PX, float& PY) { return Host->SeatAimWheelPointer(PX, PY); });
    Check(TEXT("guest"), *Guest, Guest->GuestEnemyBarInput,
        [Guest](float& PX, float& PY) { return Guest->HUDPointer(PX, PY); },
        [Guest](float& PX, float& PY) { return Guest->SeatAimWheelPointer(PX, PY); });

    // A guest's direct view without its pointer: a placed pointer still comes first (as the host's mouse look); with
    // nothing placed and no screen here there is none.
    Guest->GuestDirect.Entity = 7;
    Guest->GuestDirect.Pointer = false;
    X = Y = 0.0f;
    TestTrue(TEXT("guest direct view: the placed pointer is read"), Guest->HUDPointer(X, Y) && X == 321.0f && Y == 123.0f);
    Guest->PlacedCursor.Reset();
    TestFalse(TEXT("guest direct view, nothing placed, no screen: no pointer"), Guest->HUDPointer(X, Y));
    Guest->GuestDirect.Entity = 0;
    return !HasAnyErrors();
}
#endif
