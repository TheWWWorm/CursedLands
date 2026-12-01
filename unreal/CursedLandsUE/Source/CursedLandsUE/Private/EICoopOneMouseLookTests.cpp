#if WITH_DEV_AUTOMATION_TESTS
#include "EICameraPawn.h"
#include "EIControlGuide.h"
#include "EICoopSessionPlayerController.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/Function.h"

namespace
{
UGameInstance* OneMouseLookGame()
{
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) return Existing->GetGameInstance();
    return nullptr;
}

UWorld* OneMouseLookWorld(FAutomationTestBase& Test, UGameInstance* GI)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!Test.TestNotNull(TEXT("isolated two-seat world"), World)) return nullptr;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    if (GI) World->SetGameInstance(GI);
    return World;
}
}

// CL-425: the seat's own read under FieldPointerAt (SeatReadPointer) was two copies: the host's gave mouse look's
// crosshair at the screen's centre (its UnitUnderCursor, lever tip and village name picked there), a guest's no pointer
// at all in a direct view without its Tab pointer (its hover, ground and lever picks found nothing). Godot captures the
// peer's one pointer in mouse look (direct_control.gd:254, 281-284) and picks at the screen's centre
// (direct_control.gd:893), on the host and every guest alike. Both seats now read FieldPointerAt's shared rule: a placed
// pointer, mouse look's centre (FieldMouseLook, the aim wheel freeing it), else the mouse. CL-424: the village name reads
// the same FieldPointerAt (its SeatFieldPointer had been the host's shown mouse alone); the placed-pointer case below is
// the read it now asks, with the host's cursor hidden as in mouse look.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneMouseLookPointerTest, "CursedLands.Coop.Architecture.OneMouseLookPointer",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneMouseLookPointerTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = OneMouseLookGame();
    UWorld* World = OneMouseLookWorld(*this, GI);
    if (!World) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false); if (GEngine->GetWorldContextFromWorld(World)) GEngine->DestroyWorldContext(World);};
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Leader = World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("host and guest seats and the host's leader"), Host && Guest && Leader)) return false;

    // Each seat's own screen: a local player on the game's viewport (GetViewportSize, GetMousePosition).
    TArray<ULocalPlayer*> Players;
    if (UGameViewportClient* Viewport = GI ? GI->GetGameViewportClient() : nullptr)
        for (APlayerController* PC : {static_cast<APlayerController*>(Host), static_cast<APlayerController*>(Guest)})
        {
            ULocalPlayer* Player = NewObject<ULocalPlayer>(GEngine);
            Player->PlayerAdded(Viewport, INDEX_NONE);
            PC->Player = Player;
            Player->PlayerController = PC;
            Players.Add(Player);
        }
    const auto View = [&](int32 Mode, bool bDriving, bool bPointer)
    {
        Host->DirectMode = Mode;
        if (bDriving) Host->DirectUnit = Leader; else Host->DirectUnit.Reset();
        Host->bDirectPointer = bPointer;
        Guest->GuestDirect.Mode = Mode;
        Guest->GuestDirect.Entity = bDriving ? 41 : 0;
        Guest->GuestDirect.Pointer = bPointer;
    };
    ON_SCOPE_EXIT
    {
        View(1, false, false);
        Host->bAimWheelOpen = false;
        Guest->bAimWheelOpen = false;
        Host->PlacedCursor.Reset();
        Guest->PlacedCursor.Reset();
        Host->bShowMouseCursor = true;
        Host->Player = nullptr;
        Guest->Player = nullptr;
        for (ULocalPlayer* Player : Players) {Player->PlayerRemoved(); Player->PlayerController = nullptr; Player->ViewportClient = nullptr;}
    };
    Host->PlacedCursor.Reset();
    Guest->PlacedCursor.Reset();
    int32 W = 0, H = 0;
    Host->GetViewportSize(W, H);
    const bool bScreen = W > 0 && H > 0;
    if (!bScreen) AddWarning(TEXT("no game viewport here: the centre cannot be read; the shared rule's facts are checked"));
    else
    {
        int32 GW = 0, GH = 0;
        Guest->GetViewportSize(GW, GH);
        TestTrue(TEXT("both seats see the same screen"), GW == W && GH == H);
    }

    const auto Say = [](const TCHAR* Seat, const TCHAR* When, const TCHAR* What) { return FString::Printf(TEXT("%s: %s: %s"), Seat, When, What); };
    const auto Seats = [&](TFunctionRef<void(const TCHAR*, AEICampaignViewController&)> Check)
    {
        Check(TEXT("host"), *Host);
        Check(TEXT("guest"), *Guest);
    };
    // The look, alike on every seat; the host's own MouseLook is the shared one.
    const auto Looks = [&](const TCHAR* When, bool bLook)
    {
        Seats([&](const TCHAR* Seat, AEICampaignViewController& PC)
        {
            TestEqual(*Say(Seat, When, TEXT("mouse look")), PC.FieldMouseLook(), bLook);
        });
        TestEqual(*Say(TEXT("host"), When, TEXT("its MouseLook is the shared rule")), Host->MouseLook(), bLook);
    };
    // The mouse holds the pointer: the seat reads what its viewport's mouse gives.
    const auto ReadsMouse = [&](const TCHAR* When)
    {
        Seats([&](const TCHAR* Seat, AEICampaignViewController& PC)
        {
            float X = -1.0f, Y = -1.0f, MX = -2.0f, MY = -2.0f;
            const bool bMouse = PC.GetMousePosition(MX, MY);
            const bool bRead = PC.FieldPointerAt(X, Y);
            TestEqual(*Say(Seat, When, TEXT("the field pointer is the mouse")), bRead, bMouse);
            if (bRead && bMouse) TestTrue(*Say(Seat, When, TEXT("at the mouse")), X == MX && Y == MY);
        });
    };
    // Mouse look: the crosshair at the screen's centre is the pointer (before: a guest's read had none).
    const auto ReadsCentre = [&](const TCHAR* When)
    {
        Seats([&](const TCHAR* Seat, AEICampaignViewController& PC)
        {
            float X = -1.0f, Y = -1.0f;
            const bool bRead = PC.FieldPointerAt(X, Y);
            if (bScreen)
                TestTrue(*Say(Seat, When, TEXT("the screen's centre (before: none on a guest)")), bRead && X == W * 0.5f && Y == H * 0.5f);
            else
                TestFalse(*Say(Seat, When, TEXT("no screen, no centre")), bRead);
        });
    };

    View(1, false, false);
    Looks(TEXT("tactical"), false);
    ReadsMouse(TEXT("tactical"));
    View(3, true, false);
    Looks(TEXT("first person"), true);
    ReadsCentre(TEXT("first person"));
    View(2, true, false);
    Looks(TEXT("third person"), true);
    ReadsCentre(TEXT("third person"));

    // A placed pointer comes first in mouse look too (the pad's boxes, a driver); the village name reads it with the
    // host's cursor hidden (CL-424: its SeatFieldPointer had refused a hidden cursor and never read a placed one).
    Host->bShowMouseCursor = false;
    Seats([&](const TCHAR* Seat, AEICampaignViewController& PC)
    {
        PC.PlacedCursor = FVector2D(321.0, 123.0);
        float X = 0.0f, Y = 0.0f;
        TestTrue(*Say(Seat, TEXT("mouse look, a placed pointer"), TEXT("the placed pointer")), PC.FieldPointerAt(X, Y) && X == 321.0f && Y == 123.0f);
        PC.PlacedCursor.Reset();
    });
    Host->bShowMouseCursor = true;

    // The aim wheel frees the pointer (FieldOpenAimWheel): its hover reads the mouse, the view's look unchanged.
    Host->bAimWheelOpen = true;
    Guest->bAimWheelOpen = true;
    Looks(TEXT("the aim wheel up"), true);
    ReadsMouse(TEXT("the aim wheel up"));
    Host->bAimWheelOpen = false;
    Guest->bAimWheelOpen = false;

    // Tab's pointer shown: the mouse.
    View(3, true, true);
    Looks(TEXT("the pointer shown"), false);
    ReadsMouse(TEXT("the pointer shown"));
    // A direct view with no leader driven: no look, the mouse.
    View(3, false, false);
    Looks(TEXT("no leader driven"), false);
    ReadsMouse(TEXT("no leader driven"));
    return !HasAnyErrors();
}

// CL-426: EIControlGuide::FieldReady (the guide's usable/can_switch and a guest's pad gate) was two copies: the host's
// asked CampaignFieldAvailable and LocalUIAvailable, without the screens and panels its own SeatFieldOpen refuses
// (CL-419: the loading cover, the leave box, a talk, a film, GameHUD._panel_open) and with the aim wheel let through; a
// guest's asked its FieldTakesInput and wheel but no leader. Godot asks one can_switch on every peer
// (direct_control.gd:293-299: game.world, leader(), the window's focus, a film, hud.blocks_camera, wheel.visible) over
// pad_field.gd takes_input (pad_field.gd:105-113). Both seats now run FieldControlReady; the seat says only whether its
// field is the session's world (SeatFieldSession: the authority's always, a guest's with the host's baseline).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneFieldReadyTest, "CursedLands.Coop.Architecture.OneFieldReady",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneFieldReadyTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = OneMouseLookGame();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    UWorld* World = OneMouseLookWorld(*this, GI);
    if (!World) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false); if (GEngine->GetWorldContextFromWorld(World)) GEngine->DestroyWorldContext(World);};
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("native campaign mode installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("the host's campaign mode"), Mode)) return false;

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>();
    auto* HostCam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    auto* Leader = World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* GuestCam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("both seats, their cameras and a leader"), Host && HostCam && Leader && Guest && GuestCam)) return false;
    ON_SCOPE_EXIT {Host->bAimWheelOpen = false; Guest->bAimWheelOpen = false; Host->Selected.Reset(); Mode->bEscLoading = false;};
    Leader->bPlayerUnit = true;
    Host->SetPawn(HostCam);
    Guest->HUDCamera = GuestCam;
    Host->SetViewTarget(HostCam);
    Guest->SetViewTarget(GuestCam);
    Host->Selected.Reset();
    Host->DirectMode = 1;
    Guest->GuestDirect.Mode = 1;

    const bool bLocal = EIControlGuide::LocalUIAvailable(*Host);
    if (!bLocal) AddWarning(TEXT("the window is not active: no field takes input; only the refusals are checked"));
    TestTrue(TEXT("the host's field is the session's"), Host->SeatFieldSession());
    TestFalse(TEXT("a guest without the host's baseline is not in the session's world"), Guest->SeatFieldSession());

    // direct_control.gd can_switch: no leader, no field (as before on the host; a guest's had asked none).
    TestFalse(TEXT("host without a leader: not ready"), EIControlGuide::FieldReady(*Host));
    TestFalse(TEXT("guest without a leader or the session's world: not ready"), EIControlGuide::FieldReady(*Guest));
    Host->Selected.Add(Leader);
    TestEqual(TEXT("host with a leader: ready as its field takes input"), EIControlGuide::FieldReady(*Host), Host->FieldTakesInput());
    TestEqual(TEXT("host with a leader on an open field: ready"), EIControlGuide::FieldReady(*Host), bLocal);

    // The aim wheel up: no seat's field is ready (wheel.visible; before: the host's let it through).
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        Seat->bAimWheelOpen = true;
        TestFalse(*FString::Printf(TEXT("%s: the aim wheel up: not ready (before: the host's was)"), Seat == Host ? TEXT("host") : TEXT("guest")),
            EIControlGuide::FieldReady(*Seat));
        Seat->bAimWheelOpen = false;
    }
    Host->bAimWheelOpen = true;
    TestFalse(TEXT("host: the guide is not usable with the wheel up"), EIControlGuide::Available(*Host));
    Host->bAimWheelOpen = false;

    // The seat's field closed (the shared FieldTakesInput over SeatFieldOpen): an Esc load, the view elsewhere.
    Mode->bEscLoading = true;
    TestFalse(TEXT("host: an Esc load over the field: not ready"), EIControlGuide::FieldReady(*Host));
    Mode->bEscLoading = false;
    Host->SetViewTarget(Leader);
    TestFalse(TEXT("host: the view elsewhere: not ready"), EIControlGuide::FieldReady(*Host));
    Host->SetViewTarget(HostCam);
    TestEqual(TEXT("host: back on its field: ready again"), EIControlGuide::FieldReady(*Host), bLocal);

    // A guest outside the session's world (no baseline) is not ready, its field open or not.
    TestEqual(TEXT("the guest's field takes input alike"), Guest->FieldTakesInput(), bLocal);
    TestFalse(TEXT("guest outside the session's world: not ready"), EIControlGuide::FieldReady(*Guest));
    return !HasAnyErrors();
}
#endif
