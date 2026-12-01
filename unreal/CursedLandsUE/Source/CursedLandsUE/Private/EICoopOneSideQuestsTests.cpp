#if WITH_DEV_AUTOMATION_TESTS
#include "EICameraPawn.h"
#include "EICoopSessionPlayerController.h"
#include "EIDaylightSubsystem.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EISideQuestsPanel.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-522: G (side_quests) had a host copy (SeatToggleSideQuests -> TogglePanel, which closes an open panel and opens
// only in a village) and a guest copy (GuestToggleSideQuests) that asked its village flag before the toggle, so an
// open panel stayed up once the guest's village flag was gone. Both seats now run FieldToggleSideQuests: one toggle
// over the seat's SeatVillage.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneSideQuestsTest, "CursedLands.Coop.Architecture.OneSideQuestsToggle",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneSideQuestsTest::RunTest(const FString& Parameters)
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

    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>();
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
    if (!TestTrue(TEXT("both seats and the zone"), Host && Guest && Day)) return false;
    SEISideQuests* Panel = EISideQuests::Panel(World);
    if (!TestNotNull(TEXT("the village offers' panel (a game viewport)"), Panel)) return false;
    const auto Zone = Day->Zone;
    ON_SCOPE_EXIT {Panel->Close();Day->Zone = Zone;};

    for (AEICampaignViewController* Seat : TArray<AEICampaignViewController*>{Host, Guest})
    {
        const TCHAR* Name = Seat == Host ? TEXT("host") : TEXT("guest");
        Day->Zone = Zone;
        Day->Zone.type = "brief";
        Guest->GuestState.bVillage = true;
        TestTrue(*FString::Printf(TEXT("%s is in the village"), Name), (Seat == Host ? Host->SeatVillage() : Guest->SeatVillage()));
        TestTrue(*FString::Printf(TEXT("%s: G opens the offers in the village"), Name), Seat->FieldToggleSideQuests());
        TestTrue(*FString::Printf(TEXT("%s: the panel is up"), Name), Panel->IsUp());
        // The village is left (travel, a guest's view saying so) with the panel still up: G closes it.
        Day->Zone = Zone;
        Day->Zone.type = "";
        Guest->GuestState.bVillage = false;
        TestFalse(*FString::Printf(TEXT("%s is out of the village"), Name), (Seat == Host ? Host->SeatVillage() : Guest->SeatVillage()));
        TestFalse(*FString::Printf(TEXT("%s: G closes the open panel out of a village (before, the guest's did nothing)"), Name),
            Seat->FieldToggleSideQuests());
        TestFalse(*FString::Printf(TEXT("%s: the panel is down"), Name), Panel->IsUp());
        TestFalse(*FString::Printf(TEXT("%s: G opens nothing out of a village"), Name), Seat->FieldToggleSideQuests());
        TestFalse(*FString::Printf(TEXT("%s: still down"), Name), Panel->IsUp());
    }
    return !HasAnyErrors();
}
#endif
