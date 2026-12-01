#if WITH_DEV_AUTOMATION_TESTS
#include "EICampaignSubsystem.h"
#include "EICoopCommandFacade.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Navigation/PathFollowingComponent.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/UnrealType.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignFollowVillageCircleTest, "CursedLands.Campaign.Navigation.SavedFollowVillageCircle",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignFollowVillageCircleTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with an open campaign"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated native campaign world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("actual campaign authority installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Grid = UEIGridNav::Get(World);
    auto* Campaign = UEICampaignSubsystem::Get(World);
    if (!TestTrue(TEXT("actual mode, map, Grid and campaign state"),
        Mode && Map && Grid && Grid->Applies() && Campaign)) return false;
    TGuardValue<bool> Resume(Campaign->bArrivalResume, false);
    Mode->Map = Map;
    Mode->CurrentZone = TEXT("bz1g");
    Mode->CurrentMap = TEXT("basegipat");
    Mode->CurrentMob = TEXT("basecam");

    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value)
    {
        for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2);
    Put(12, 2);
    Put(16, 2);
    Put(20, 256);
    Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("flat terrain for the exact restriction test"), Terrain != nullptr)) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});
    if (!TestTrue(TEXT("campaign Grid built"), Grid->EnsureReady())) return false;

    const auto Hero = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"), true);
    if (!TestTrue(TEXT("stock unit appearance"), Hero.bFound && !Hero.Figure.IsEmpty())) return false;
    const ei::controls::Circle Circle{25.375f, 23.625f, 6.375f};
    const FVector Outside(3190, -2362.5, 0);
    const auto Spec = [&](const TCHAR* Name, const FVector& Location, int32 Side)
    {
        FEIUnitSpawn S;
        S.Name = Name;
        S.Prototype = TEXT("Human Hero");
        S.Template = Hero.Figure;
        S.Complexion = Hero.Complexion;
        S.Location = Location;
        S.Side = Side;
        return S;
    };
    FEIUnitSpawn Guide = Spec(TEXT("village guide"), FVector(4400, -2362.5, 0), 2);
    Guide.Nid = 6724;
    Map->UnitSpawns.Add(Guide);
    const auto SpawnActors = [&](AEIUnit*& Follower, AEIUnit*& PartyLeader, AEIUnit*& Npc)
    {
        Follower = Mode->SpawnUnit(Spec(TEXT("Zak"), Outside, 0), true);
        PartyLeader = Mode->SpawnUnit(Spec(TEXT("Reni"), FVector(3975, -2362.5, 0), 0), true);
        Npc = Mode->SpawnUnit(Guide, false);
        if (!Follower || !PartyLeader || !Npc) return false;
        Mode->Party.Add(Follower);
        Mode->Party.Add(PartyLeader);
        Mode->Units.AddUnique(Npc);
        Npc->SpawnIndex = 0;
        Follower->bAggressive = false;
        return Cast<AEIUnitAI>(Follower->GetController()) != nullptr;
    };
    AEIUnit* Follower = nullptr;
    AEIUnit* PartyLeader = nullptr;
    AEIUnit* Npc = nullptr;
    if (!TestTrue(TEXT("live party and authored NPC leader"), SpawnActors(Follower, PartyLeader, Npc))) return false;

    const auto Archive = [&]() -> UEISaveGame*
    {
        auto* Save = Mode->MakeSaveGame(false);
        TArray<uint8> Bytes;
        if (!Save || !UGameplayStatics::SaveGameToMemory(Save, Bytes)) return nullptr;
        return Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    };
    const auto CheckEncoded = [&](const FEISavedUnit& Unit, const FVector& Expected)
    {
        // The red fixture compiles against the old schema. Gameplay checks
        // below reproduce the failure even when the new field is absent.
        const auto* Field = FindFProperty<FStructProperty>(FEISavedUnit::StaticStruct(), TEXT("FollowVillageCircle"));
        if (Field)
        {
            TestEqual(TEXT("native archive preserves the three exact circle values"),
                *Field->ContainerPtrToValuePtr<FVector>(&Unit), Expected);
        }
    };
    const auto Probe = [&](const TCHAR* Name, AEIUnit* ExpectedLeader, bool bRestricted)
    {
        const FString Label(Name);
        auto* AI = Cast<AEIUnitAI>(Follower->GetController());
        if (!TestTrue(Label + TEXT(" keeps the intended leader"), AI && AI->PartyLeaderUnit() == ExpectedLeader)) return;
        Follower->SetActorLocation(FVector(Outside.X, Outside.Y, Follower->GetActorLocation().Z),
            false, nullptr, ETeleportType::TeleportPhysics);
        Follower->HoldActionAtMost(0.0f);
        static_cast<AActor*>(AI)->Tick(0.0f);
        const FAIRequestID Route = AI->GetCurrentMoveRequestID();
        if (!TestTrue(Label + TEXT(" starts a real native Follow route"),
            Route.IsValid() && AI->GetMoveStatus() == EPathFollowingStatus::Moving)) return;
        const int32 Stops = AI->VillageFollowStops;
        auto* Move = Follower->GetCharacterMovement();
        Move->Velocity = FVector(-100, 0, 0);
        static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
        TestTrue(Label + TEXT(" permits an inward step from outside the boundary"),
            AI->VillageFollowStops == Stops && AI->PartyLeaderUnit() == ExpectedLeader
            && AI->GetCurrentMoveRequestID() == Route);
        Move->Velocity = FVector(100, 0, 0);
        static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
        TestEqual(Label + TEXT(" rejects further outward movement only when restricted"),
            AI->VillageFollowStops, Stops + (bRestricted ? 1 : 0));
        TestEqual(Label + TEXT(" cancels only the restricted outward order"),
            AI->PartyLeaderUnit(), bRestricted ? nullptr : ExpectedLeader);
        TestEqual(Label + TEXT(" stops only the restricted outward route"),
            AI->GetCurrentMoveRequestID().IsValid(), !bRestricted);
    };

    auto* AI = Cast<AEIUnitAI>(Follower->GetController());
    {
        auto* Day = UEIDaylightSubsystem::Get(World);
        if (!TestNotNull(TEXT("native authority village metadata"), Day)) return false;
        TGuardValue<ei::daylight::Zone> RestoreZone(Day->Zone, ei::daylight::Zone{});
        Day->Zone.type = "brief";
        Day->Zone.hasRestrict = true;
        Day->Zone.restrict[0] = Circle.x;
        Day->Zone.restrict[1] = Circle.y;
        Day->Zone.restrict[2] = Circle.r;
        ei::coop::Command Follow;
        Follow.action = ei::coop::Action::Follow;
        if (!TestTrue(TEXT("guest's Follow admitted without a campaign player controller"),
            EICoopCommand::CanExecute(*Mode, Follower, Npc, Follow))) return false;
        EICoopCommand::Execute(*Mode, *Follower, Npc, Follow, false);
        Probe(TEXT("native co-op Follow in a restricted village"), Npc, true);
    }
    AI->OrderFollow(Npc, Circle);
    auto* Restricted = Archive();
    if (!TestTrue(TEXT("full native save round-trip keeps the authored NPC locator"),
        Restricted && EIRulesProfiles::Compatible(*Restricted) && Restricted->Party.Num() == 2
        && Restricted->Party[0].FollowSpawn == 0 && Restricted->Party[0].FollowParty == -1)) return false;
    CheckEncoded(Restricted->Party[0], FVector(Circle.x, Circle.y, Circle.r));
    Probe(TEXT("fresh bounded Follow"), Npc, true);

    for (AEIUnit* U : {Follower, PartyLeader, Npc}) Mode->RemoveUnit(U);
    if (!TestTrue(TEXT("save replays over freshly spawned actor identities"), SpawnActors(Follower, PartyLeader, Npc))) return false;
    Mode->RestoreSnapshot(*Restricted, {});
    if (!TestFalse(TEXT("ordinary archive restore admits native identities"), Mode->bScriptIdentityRestoreFailed)) return false;
    Probe(TEXT("same-zone bounded Follow after reload"), Npc, true);

    AI = Cast<AEIUnitAI>(Follower->GetController());
    AI->OrderFollow(PartyLeader);
    auto* LegacyDefault = Archive();
    if (!TestTrue(TEXT("unrestricted or legacy-equivalent record keeps the party locator"),
        LegacyDefault && LegacyDefault->Party.Num() == 2 && LegacyDefault->Party[0].FollowParty == 1
        && LegacyDefault->Party[0].FollowSpawn == -1)) return false;
    CheckEncoded(LegacyDefault->Party[0], FVector::ZeroVector);
    Mode->RestoreSnapshot(*LegacyDefault, {});
    Probe(TEXT("unrestricted or legacy-default Follow after reload"), PartyLeader, false);

    AI->OrderFollow(PartyLeader, Circle);
    auto* Trip = Archive();
    if (!TestTrue(TEXT("native bounded party Follow is available for the travel controls"),
        Trip && Trip->Party.Num() == 2 && Trip->Party[0].FollowParty == 1)) return false;
    CheckEncoded(Trip->Party[0], FVector(Circle.x, Circle.y, Circle.r));
    {
        TGuardValue<bool> Arrival(Mode->bArrival, true);
        Mode->RestoreSnapshot(*Trip, {});
        Probe(TEXT("arrival still restores a party Follow without source-zone restriction"), PartyLeader, false);
    }
    Trip->bRedeploy = true;
    Mode->RestoreSnapshot(*Trip, {});
    Probe(TEXT("redeployment still restores a party Follow without the previous restriction"), PartyLeader, false);

    // Enter the village from a field with both an active Follow and low postures.
    auto* Daylight = UEIDaylightSubsystem::Get(World);
    if (!TestNotNull(TEXT("destination's native zone metadata"), Daylight)) return false;
    Trip->bRedeploy = false;
    Trip->Party[0].Gait = 1;
    Trip->Party[1].Gait = 0;
    TGuardValue<std::string> Village(Daylight->Zone.type, "brief");
    {
        TGuardValue<bool> Arrival(Mode->bArrival, true);
        Mode->RestoreSnapshot(*Trip, {});
        TestEqual(TEXT("arriving follower stands and walks in the village"), Follower->Gait(), 2);
        TestEqual(TEXT("arriving leader stands and walks in the village"), PartyLeader->Gait(), 2);
        auto* FollowerAI = Cast<AEIUnitAI>(Follower->GetController());
        TestFalse(TEXT("field Follow does not move the ally on village entry"), FollowerAI->FollowsPartyLeader());
    }
    Mode->RestoreSnapshot(*Trip, {});
    TestEqual(TEXT("reloading an explicit village save restores its follower's pose"), Follower->Gait(), 1);
    TestTrue(TEXT("reloading an explicit village save restores its Follow"),
        Cast<AEIUnitAI>(Follower->GetController())->FollowsPartyLeader());

    // Port audit AUD-bcd3e7f: a village leaves the party records' Follow as it came (store_follow runs for a game
    // zone's departure only). Arrive with the field Follow, follow the village guide instead, save and reload there,
    // then leave: the field Follow, not the village's order, comes back in the next game zone.
    {
        TGuardValue<bool> Arrival(Mode->bArrival, true);
        Mode->RestoreSnapshot(*Trip, {});
    }
    AI = Cast<AEIUnitAI>(Follower->GetController());
    AI->OrderFollow(Npc);
    if (!TestEqual(TEXT("the village order follows the guide"), AI->PartyLeaderUnit(), Npc)) return false;
    auto* VillageSave = Archive();
    if (!TestTrue(TEXT("a village save keeps the live order and the field Follow apart"),
        VillageSave && VillageSave->bFieldFollowKept && VillageSave->Party.Num() == 2
        && VillageSave->Party[0].FollowSpawn == 0 && VillageSave->Party[0].FieldFollowRow == 1
        && VillageSave->Party[1].FieldFollowRow == -1)) return false;
    Mode->FieldFollow.Reset();  // the reload must bring the field Follow back from the save itself
    Mode->RestoreSnapshot(*VillageSave, {});
    if (!TestFalse(TEXT("the village save restores"), Mode->bScriptIdentityRestoreFailed)) return false;
    TestEqual(TEXT("the village reload restores the live order"),
        Cast<AEIUnitAI>(Follower->GetController())->PartyLeaderUnit(), Npc);
    TMap<const AEIUnit*, int32> Rows;
    auto* Departure = Mode->MakeSnapshot(false, false, &Rows);
    if (!TestTrue(TEXT("departure snapshot"), Departure && Departure->Party.Num() == 2)) return false;
    Mode->WriteFieldFollow(*Departure, Rows);
    TestTrue(TEXT("leaving the village writes the field Follow, not the village's order"),
        Departure->Party[0].FollowParty == 1 && Departure->Party[0].FollowRow == 1 && Departure->Party[0].FollowSpawn == -1);
    TestTrue(TEXT("and no Follow for a member that had none"), Departure->Party[1].FollowRow == -1 && Departure->Party[1].FollowParty == -1);
    {
        TGuardValue<std::string> Field(Daylight->Zone.type, "game");
        TGuardValue<bool> Arrival(Mode->bArrival, true);
        // An arrival: the destination's own record with the trip's party rows (as BeginPlay builds it).
        auto* Arrive = Archive();
        if (!TestNotNull(TEXT("destination record"), Arrive)) return false;
        Arrive->Party = Departure->Party;
        Arrive->bRedeploy = false;
        for (FEISavedUnit& P : Arrive->Party) Mode->ArrivalPartyRecord(P);
        Mode->RestoreSnapshot(*Arrive, {});
        TestFalse(TEXT("the field arrival restores"), Mode->bScriptIdentityRestoreFailed);
        TestEqual(TEXT("the next game zone gives the field Follow back"),
            Cast<AEIUnitAI>(Follower->GetController())->PartyLeaderUnit(), PartyLeader);
    }
    return !HasAnyErrors();
}
#endif
