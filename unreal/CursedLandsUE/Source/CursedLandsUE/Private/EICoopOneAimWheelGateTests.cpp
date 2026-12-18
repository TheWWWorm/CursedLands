#if WITH_DEV_AUTOMATION_TESTS
#include "EIAimWheel.h"
#include "EICameraPawn.h"
#include "EIControlGuide.h"
#include "EICoopSessionPlayerController.h"
#include "EIDaylightSubsystem.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-378: the aimed-strike wheel's gate had a host copy (AimWheelMayShow / SeatAimWheelMayShow / SeatAimWheelMayOpen)
// and a guest copy (GuestAimWheelMayShow, used for both). The guest's applied the village's attack rule to a shown
// wheel (closing it) and never asked for the view. pad_field.gd closes the wheel in _process without a world, a leader,
// under a film, a direct view's change, hud.blocks_camera or without focus (pad_field.gd:145-147), and asks
// command_allowed attack only to open it (pad_field.gd:862-867). Both seats now gate through FieldAimWheelMayShow /
// FieldAimWheelMayOpen and supply only their field (SeatFieldOpen, CL-419). CL-417: the hover and the pick read were overridden per
// seat with the same body; FieldHoverAimWheel / FieldAimWheelPart are one function over the seat's pointer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneAimWheelGateTest, "CursedLands.Coop.Architecture.OneAimWheelGate",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneAimWheelGateTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("native campaign mode installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    if (!TestNotNull(TEXT("the host's campaign mode"), World->GetAuthGameMode<AEIPlayGameMode>())) return false;

    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>();
    auto* HostCam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    auto* Leader = World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* GuestCam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
    if (!TestTrue(TEXT("both seats, their cameras, a leader and the zone"), Host && HostCam && Leader && Guest && GuestCam && Day)) return false;
    ON_SCOPE_EXIT {Host->RemoveAimWheel();Guest->FieldRemoveAimWheel();};
    const auto Zone = Day->Zone;
    ON_SCOPE_EXIT {Day->Zone = Zone;};
    Host->SetPawn(HostCam);
    Guest->HUDCamera = GuestCam;
    Host->SetViewTarget(HostCam);
    Guest->SetViewTarget(GuestCam);
    Host->PlacedCursor.Reset();Guest->PlacedCursor.Reset();

    // The local overlays and the focus are one rule on both seats; an editor window without focus refuses both.
    const bool bLocal = EIControlGuide::LocalUIAvailable(*Host);
    TestEqual(TEXT("both seats' local UI answers alike"), EIControlGuide::LocalUIAvailable(*Guest), bLocal);
    if (!bLocal) AddWarning(TEXT("the window is not active: the wheel may not show; only the seats' agreement is checked"));

    // No leader on either seat (the guest has no session world here): neither may show or open, and the shared tick
    // closes a shown wheel on both (pad_field.gd _process: leader() == null).
    Host->Selected.Reset();
    for (AEICampaignViewController* Seat : TArray<AEICampaignViewController*>{Host, Guest})
    {
        const TCHAR* Name = Seat == Host ? TEXT("host") : TEXT("guest");
        TestFalse(*FString::Printf(TEXT("%s, no leader: no wheel"), Name), Seat->FieldAimWheelMayShow() || Seat->FieldAimWheelMayOpen());
        Seat->FieldOpenAimWheel(false);
        TestTrue(*FString::Printf(TEXT("%s: the wheel opened"), Name), Seat->bAimWheelOpen);
        Seat->FieldAimWheelTick();
        TestFalse(*FString::Printf(TEXT("%s, no leader: the shared tick closes it"), Name), Seat->bAimWheelOpen);
    }

    // The host's living leader on its field: the wheel may show and open.
    Leader->bPlayerUnit = true;  // the party's own unit: the seats' one leader (FieldDirectLeader, CL-438)
    Host->Selected.Add(Leader);
    TestTrue(TEXT("the host's field is open for the wheel"), Host->SeatFieldOpen());
    TestEqual(TEXT("a living leader: the wheel may show"), Host->FieldAimWheelMayShow(), bLocal);
    TestEqual(TEXT("a living leader: the wheel may open"), Host->FieldAimWheelMayOpen(), bLocal);

    // A village: Alt opens no wheel (command_allowed attack), but a wheel already shown stays (before: the guest's
    // copy closed it, its show rule asked HUDVillage). Both seats read the village from their own primitive.
    Day->Zone.type = "brief";
    Guest->GuestState.bVillage = true;
    TestTrue(TEXT("both seats are in the village"), Host->SeatVillage() && Guest->SeatVillage());
    TestFalse(TEXT("a village: the host's Alt opens no wheel"), Host->FieldAimWheelMayOpen());
    TestFalse(TEXT("a village: the guest's Alt opens no wheel"), Guest->FieldAimWheelMayOpen());
    TestEqual(TEXT("a village: a shown wheel may stay"), Host->FieldAimWheelMayShow(), bLocal);
    Host->FieldOpenAimWheel(false);
    Host->FieldAimWheelTick();
    TestEqual(TEXT("a village: the shared tick keeps the shown wheel"), Host->bAimWheelOpen, bLocal);
    Host->FieldCloseAimWheel();
    Day->Zone = Zone;
    Guest->GuestState.bVillage = false;

    // The view away from the field's camera (a shot or film) closes the wheel (before: the guest's copy never asked).
    Host->SetViewTarget(Leader);
    TestFalse(TEXT("the view elsewhere: the host's field is not open for the wheel"), Host->SeatFieldOpen());
    TestFalse(TEXT("the view elsewhere: no wheel"), Host->FieldAimWheelMayShow());
    Host->SetViewTarget(HostCam);
    Guest->SetViewTarget(Leader);
    TestFalse(TEXT("the view elsewhere: the guest's field is not open for the wheel"), Guest->SeatFieldOpen());
    Guest->SetViewTarget(GuestCam);

    // CL-417: one pick read and one hover on both seats. The pick the wheel holds is the part the finish spends.
    for (AEICampaignViewController* Seat : TArray<AEICampaignViewController*>{Host, Guest})
    {
        const TCHAR* Name = Seat == Host ? TEXT("host") : TEXT("guest");
        for (const int32 Part : {3, -1})
        {
            Seat->FieldOpenAimWheel(false);
            if (!TestTrue(*FString::Printf(TEXT("%s: the wheel is made"), Name), Seat->AimWheel.IsValid())) return false;
            Seat->AimWheel->Selected = Part;
            TestEqual(*FString::Printf(TEXT("%s: the pick is read from the wheel"), Name), Seat->FieldAimWheelPart(), Part);
            Seat->WheelAim = 5;
            // AUD-f3664dc: a touch Force armed before the wheel would send the click as a forced move or attack.
            Seat->TouchForce = Part < 0 ? 2 : 1;
            Seat->FieldFinishAimWheel();
            TestEqual(*FString::Printf(TEXT("%s: the finish drops the touch force (before: the click stayed forced)"), Name), Seat->TouchForce, 0);
            TestEqual(*FString::Printf(TEXT("%s: the finish spends the pick (-1: Default)"), Name), Seat->WheelAim, Part);
            TestFalse(*FString::Printf(TEXT("%s: the finish closes the wheel"), Name), Seat->bAimWheelOpen);
        }
        Seat->WheelAim = -1;
    }
    // The hover follows the seat's pointer: the host's placed pointer over the leg's cell picks it.
    Host->FieldOpenAimWheel(false);
    Host->AimWheel->Open(1920, 1080, true, 960.0f, 540.0f, nullptr);
    Host->PlacedCursor = Host->AimWheel->CellCentre(4);
    Host->FieldHoverAimWheel();
    TestEqual(TEXT("host: the hover picks the part under its pointer"), Host->FieldAimWheelPart(), 4);
    Host->FieldCloseAimWheel();
    Host->PlacedCursor.Reset();
    // A seat whose pointer cannot be read keeps the pick (the guest has no viewport mouse here).
    Guest->FieldOpenAimWheel(false);
    Guest->AimWheel->Selected = 2;
    float X = 0.0f, Y = 0.0f;
    if (!Guest->SeatAimWheelPointer(X, Y))
    {
        Guest->FieldHoverAimWheel();
        TestEqual(TEXT("guest: no pointer, the pick stays"), Guest->FieldAimWheelPart(), 2);
    }
    Guest->FieldCloseAimWheel();
    return !HasAnyErrors();
}
#endif
