#include "EILever.h"
#include "EICoopReplica.h"
#include "EICampGrants.h"
#include "EIQuestLights.h"
#include "EIMusicSubsystem.h"
#include "EIUnitFog.h"
#include "EIBriefings.h"
#include "EIDialogBox.h"
#include "EIPauseClaim.h"
#include "Components/CapsuleComponent.h"
#include "EIHostilitySubsystem.h"
#include "EITravelMap.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_fog.h"
#include "EIPlayerController.h"
#include "GameFramework/PlayerController.h"
#include "EIOptions.h"
#include "EIScript.h"
#include "EICampaignSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopInternal.h"
#include "EIHUD.h"
#include "EILmp.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIScriptSubsystem.h"
#include "EILoadingScreen.h"
#include "Engine/ChildConnection.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignProfileIsolationTest, "CursedLands.Campaign.Profile.Isolation",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignProfileIsolationTest::RunTest(const FString& Parameters)
{
    const FString Previous = EISaves::CampaignId();
    ON_SCOPE_EXIT { EISaves::SelectCampaign(Previous); };
    TestTrue(TEXT("known base identity"), EISaves::SelectCampaign(TEXT("cursed_lands")));
    const FString BaseDirectory = EISaves::Directory();
    TestEqual(TEXT("historical quick slot unchanged"), EISaves::StorageSlot(TEXT("quick")), FString(TEXT("quick")));
    TestFalse(TEXT("invalid namespace cannot be selected"), EISaves::SelectCampaign(TEXT("unknown")));
    TestEqual(TEXT("invalid namespace preserves current"), EISaves::Directory(), BaseDirectory);
    TestTrue(TEXT("LiA identity"), EISaves::SelectCampaign(TEXT("lost_in_astral")));
    TestEqual(TEXT("LiA quick has distinct storage"), EISaves::StorageSlot(TEXT("quick")), FString(TEXT("lost_in_astral/quick")));
    TestNotEqual(TEXT("same slot uses different directory"), EISaves::Directory(), BaseDirectory);
    UGameInstance* Instance = NewObject<UGameInstance>();
    UEICampaignSubsystem* State = NewObject<UEICampaignSubsystem>(Instance);
    UEISaveGame* Base = NewObject<UEISaveGame>();
    Base->Map = TEXT("zone1"); Base->Zone = TEXT("gz1g"); Base->CampaignRoot = TEXT("C:/base data");
    TestEqual(TEXT("old saves default to base"), Base->CampaignId, FString(TEXT("cursed_lands")));
    State->StoreZone(TEXT("gz1g"), Base);
    State->SideQuests.Add(TEXT("z1q1"), TEXT("active"));
    State->BeginTravel(TEXT("gz1g"), TEXT("bz1g"), 1, Base);
    TestTrue(TEXT("same identity preserves retained state"), State->SelectCampaign(TEXT("cursed_lands")));
    TestEqual(TEXT("base retained"), State->NumZones(), 1);
    TestFalse(TEXT("unknown identity rejected"), State->SelectCampaign(TEXT("unknown")));
    TestEqual(TEXT("unknown identity retains state"), State->NumZones(), 1);
    TestTrue(TEXT("confirmed story switch"), State->SelectCampaign(TEXT("lost_in_astral")));
    TestEqual(TEXT("same-named old zones removed"), State->NumZones(), 0);
    TestTrue(TEXT("old quest state removed"), State->SideQuests.IsEmpty());
    FString From, To; int32 Entrance = 0; UEISaveGame* Party = nullptr;
    TestFalse(TEXT("old pending travel removed"), State->TakeTravel(From, To, Entrance, Party));
    State->StoreZone(TEXT("gz1g"), Base);
    TestEqual(TEXT("cannot store base in LiA namespace"), State->NumZones(), 0);
    UEISaveGame* Astral = NewObject<UEISaveGame>();
    Astral->CampaignId = TEXT("lost_in_astral"); Astral->CampaignRoot = TEXT("D:/moved German edition");
    Astral->Map = TEXT("zonezero"); Astral->Zone = TEXT("gz1g");
    State->StoreZone(TEXT("gz1g"), Astral);
    const UEISaveGame* Restored = State->StoredZone(TEXT("gz1g"));
    if (!TestNotNull(TEXT("actual SaveGame memory round trip"), Restored)) return false;
    TestEqual(TEXT("story identity saved"), Restored->CampaignId, Astral->CampaignId);
    TestEqual(TEXT("root is preserved as provenance"), Restored->CampaignRoot, Astral->CampaignRoot);
    TestEqual(TEXT("LiA zone with same logical id stays distinct"), Restored->Map, FString(TEXT("zonezero")));
    TArray<FEISavedZone> Mixed;
    FEISavedZone& Good = Mixed.AddDefaulted_GetRef(); Good.Id = TEXT("gz1g");
    UGameplayStatics::SaveGameToMemory(Astral, Good.Bytes);
    FEISavedZone& Wrong = Mixed.AddDefaulted_GetRef(); Wrong.Id = TEXT("gz2g");
    UGameplayStatics::SaveGameToMemory(Base, Wrong.Bytes);
    State->RestoreZones(Mixed);
    TestEqual(TEXT("embedded foreign zone rejected"), State->NumZones(), 1);
    TestNull(TEXT("foreign same campaign-state container never restored"), State->StoredZone(TEXT("gz2g")));
    State->BeginTravel(TEXT("gz1g"), TEXT("bz1g"), 1, Base);
    TestFalse(TEXT("foreign trip snapshot rejected"), State->TakeTravel(From, To, Entrance, Party));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignNewGameResetTest, "CursedLands.Campaign.Profile.NewGameReset",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICampaignNewGameResetTest::RunTest(const FString& Parameters)
{
    const FString SaveNamespace = EISaves::CampaignId();
    UGameInstance* Instance = NewObject<UGameInstance>();
    for (const FString& Id : {FString(TEXT("cursed_lands")), FString(TEXT("lost_in_astral"))})
    {
        UEICampaignSubsystem* State = NewObject<UEICampaignSubsystem>(Instance);
        UEICampaignSubsystem* Fresh = NewObject<UEICampaignSubsystem>(Instance);
        TestTrue(TEXT("known identity selected"), State->SelectCampaign(Id));
        TestTrue(TEXT("fresh control identity selected"), Fresh->SelectCampaign(Id));
        State->LocalViewMode = Fresh->LocalViewMode = 2;
        UEISaveGame* Snapshot = NewObject<UEISaveGame>();
        Snapshot->CampaignId = Id; Snapshot->Zone = TEXT("gz1g");
        Snapshot->Map = Id == TEXT("lost_in_astral") ? TEXT("zonezero") : TEXT("zone1");
        State->StoreZone(TEXT("gz1g"), Snapshot);
        TestEqual(TEXT("real memory snapshot seeded"), State->NumZones(), 1);
        State->SideQuests.Add(TEXT("retained-quest"), TEXT("done"));
        FEIIslandReturn Resume; Resume.Allod = TEXT("gipat"); Resume.Zone = TEXT("gz3g"); Resume.Entrance = 2;
        State->IslandReturns.Add(Resume.Allod, Resume);
        State->PendingResume = State->ArrivalResume = Resume;
        State->bPendingResume = State->bArrivalResume = true;
        State->BeginTravel(TEXT("gz1g"), TEXT("bz1g"), 3, Snapshot);
        State->SmokeLegs = 4; State->TravelMapLog = TEXT("old choice");
        State->IslandTrips = 2; State->IslandLog = TEXT("old island trip");
        const FString Retained = State->StateFingerprint();
        TestTrue(TEXT("ordinary same-identity reentry is accepted"), State->SelectCampaign(Id));
        TestEqual(TEXT("ordinary reentry preserves every story and pending field"), State->StateFingerprint(), Retained);
        TestFalse(TEXT("invalid new campaign is rejected"), State->BeginNewCampaign(TEXT("unknown")));
        TestEqual(TEXT("invalid new campaign preserves every field"), State->StateFingerprint(), Retained);
        TestTrue(TEXT("explicit same-identity new campaign is accepted"), State->BeginNewCampaign(Id));
        TestEqual(TEXT("new campaign equals a fresh state including private trip bytes and resume fields"), State->StateFingerprint(), Fresh->StateFingerprint());
        TestEqual(TEXT("local camera preference preserved"), State->LocalViewMode, 2);
        FString From, To; int32 Entrance = 0; UEISaveGame* Party = nullptr;
        TestFalse(TEXT("stale trip cannot override new campaign entry"), State->TakeTravel(From, To, Entrance, Party));
        TestNull(TEXT("previous first-zone memory snapshot discarded"), State->StoredZone(TEXT("gz1g")));
        TestEqual(TEXT("external save object identity unchanged"), Snapshot->CampaignId, Id);
        TestEqual(TEXT("external save object zone unchanged"), Snapshot->Zone, FString(TEXT("gz1g")));
        const FString Empty = State->StateFingerprint();
        TestTrue(TEXT("explicit reset is idempotent"), State->BeginNewCampaign(Id));
        TestEqual(TEXT("repeated reset stays empty"), State->StateFingerprint(), Empty);
    }
    TestEqual(TEXT("reset never changes disk save namespace"), EISaves::CampaignId(), SaveNamespace);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignTravelTransactionTest, "CursedLands.Development.Travel.HandoffTransaction",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEICampaignTravelTransactionTest::RunTest(const FString& Parameters)
{
    UEICampaignSubsystem* State = NewObject<UEICampaignSubsystem>(NewObject<UGameInstance>());
    UEISaveGame* Old = NewObject<UEISaveGame>();
    Old->Map = TEXT("zone1"); Old->Zone = TEXT("gz1g"); Old->Money = 11;
    State->StoreZone(Old->Zone, Old);
    const FString Before = State->StateFingerprint();
    TestFalse(TEXT("a missing snapshot is refused"), State->BeginTravel(TEXT("gz1g"), TEXT("gz2g"), 1, nullptr));
    TestEqual(TEXT("a missing snapshot leaves the full campaign state"), State->StateFingerprint(), Before);
    UEISaveGame* Next = NewObject<UEISaveGame>();
    Next->Map = TEXT("zone1"); Next->Zone = TEXT("gz1g"); Next->Money = 29;
    int32 Dispatches = 0;
    State->bFailTravelSerialization = true;
    TestFalse(TEXT("injected serialization failure is refused"), State->BeginTravel(Next->Zone, TEXT("gz2g"), 1, Next, [&] { ++Dispatches; return true; }));
    State->bFailTravelSerialization = false;
    TestEqual(TEXT("serialization failure never queues travel"), Dispatches, 0);
    TestEqual(TEXT("serialization failure leaves the full campaign state"), State->StateFingerprint(), Before);
    TestFalse(TEXT("a refused dispatch is reported"), State->BeginTravel(Next->Zone, TEXT("gz2g"), 1, Next, [&]
    {
        ++Dispatches;
        const UEISaveGame* Source = State->StoredZone(Next->Zone);
        TestTrue(TEXT("dispatch sees the staged departure"), Source && Source->Money == 29);
        return false;
    }));
    TestEqual(TEXT("queue refusal restores the old zone and handoff"), State->StateFingerprint(), Before);
    TestTrue(TEXT("the same journey can be retried"), State->BeginTravel(Next->Zone, TEXT("gz2g"), 1, Next));
    TestEqual(TEXT("only an accepted journey is counted"), State->Travels, 1);
    TestFalse(TEXT("an existing handoff is preserved"), State->BeginTravel(Next->Zone, TEXT("gz3g"), 2, Old));
    FString From, To; int32 Entrance = 0; UEISaveGame* Party = nullptr;
    TestTrue(TEXT("the retry publishes a readable handoff"), State->TakeTravel(From, To, Entrance, Party));
    TestEqual(TEXT("the original destination is retained"), To, FString(TEXT("gz2g")));
    TestTrue(TEXT("the handoff carries the departure state"), Party && Party->Money == 29);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignTravelPreflightTest, "CursedLands.Development.Travel.SourcePreserved",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICampaignTravelPreflightTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
        {
            Game = Context.World()->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance with reference data"), Game)) return false;
    UEICampaignSubsystem* Campaign = Game->GetSubsystem<UEICampaignSubsystem>();
    if (!TestNotNull(TEXT("campaign subsystem"), Campaign)) return false;
    TGuardValue<TMap<FString, TArray<uint8>>> KeepZones(Campaign->Zones, {});
    TGuardValue<bool> KeepTrip(Campaign->bTrip, false);
    TGuardValue<FString> KeepFrom(Campaign->TripFrom, FString());
    TGuardValue<FString> KeepTo(Campaign->TripTo, FString());
    TGuardValue<int32> KeepEntrance(Campaign->TripEntrance, 0);
    TGuardValue<TArray<uint8>> KeepParty(Campaign->TripParty, {});
    TGuardValue<int32> KeepCount(Campaign->Travels, 0);
    TGuardValue<TArray<FString>> KeepLog(Campaign->TravelLog, {});
    TGuardValue<FString> KeepMapLog(Campaign->TravelMapLog, FString());
    TGuardValue<FString> KeepId(Campaign->ActiveCampaign, Game->GetSubsystem<UEIGameDataSubsystem>()->CampaignId());
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated source world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        if (auto* Loading = Game->GetSubsystem<UEILoadingScreen>()) Loading->End();
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    AEIPlayGameState* State = World->SpawnActor<AEIPlayGameState>();
    if (!Mode || !State) return false;
    World->SetGameState(State);
    Mode->Map = World->SpawnActor<AEIMapActor>();
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = TEXT("zone1");
    Mode->CurrentMob = TEXT("zone1");
    AEIUnit* Hero = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("living source hero"), Hero)) return false;
    Hero->bPlayerUnit = true;
    Mode->Party.Add(Hero);
    UEIScriptSubsystem* Clock = World->GetSubsystem<UEIScriptSubsystem>();
    Clock->GameHours = 17.125;
    Clock->WorldHour = 23.75f;
    State->Money = 37;
    State->Bag.Add(TEXT("ordinary-item"), 2);
    int32 Dispatches = 0;
    Mode->TravelDispatchForTest = [&Dispatches](const FString&) { ++Dispatches; return false; };
    const FString Before = Campaign->StateFingerprint();
    Mode->TravelMapOverrideForTest = TEXT("missing-audit-terrain");
    Mode->LeaveToZone(TEXT("gz2g"), 1);
    Mode->TravelNow();
    TestEqual(TEXT("scripted exit with missing terrain keeps the source world"), Dispatches, 0);
    TestFalse(TEXT("a configured zone with missing terrain is refused"), Mode->TravelPicked(TEXT("gz2g"), 1, 3.0f));
    TestEqual(TEXT("missing terrain does not dispatch"), Dispatches, 0);
    Mode->TravelMapOverrideForTest.Empty();
    Campaign->bFailTravelSerialization = true;
    TestFalse(TEXT("the live travel entry refuses a failed handoff"), Mode->TravelPicked(TEXT("gz2g"), 1, 3.0f));
    Campaign->bFailTravelSerialization = false;
    TestEqual(TEXT("failed serialization does not dispatch"), Dispatches, 0);
    World->NextURL = TEXT("already-pending");
    TestFalse(TEXT("pending world change is refused"), Mode->TravelPicked(TEXT("gz2g"), 1, 3.0f));
    World->NextURL.Empty();
    TestFalse(TEXT("an actual queue refusal is reported"), Mode->TravelPicked(TEXT("gz2g"), 1, 3.0f));
    TestEqual(TEXT("one refused queue attempt"), Dispatches, 1);
    TestEqual(TEXT("refusal leaves elapsed time exact"), Clock->GameHours, 17.125);
    TestEqual(TEXT("refusal leaves scene time exact"), Clock->WorldHour, 23.75f);
    TestEqual(TEXT("refusal preserves every campaign handoff field"), Campaign->StateFingerprint(), Before);
    TestEqual(TEXT("refusal preserves money"), State->Money, 37);
    TestEqual(TEXT("refusal preserves bag"), State->Bag.FindRef(TEXT("ordinary-item")), 2);
    TestEqual(TEXT("refusal does not collect quest bags"), Mode->QuestCollections, 0);
    // CL-155: a scene's buff is saved with the zone but does not travel with the hero.
    ei::spells::Buff Sight;
    Sight.ticks = 363000;
    Sight.detect = 1;
    Hero->Buffs["detect_life"] = Sight;
    {
        const UEISaveGame* Saved = Mode->MakeSnapshot(false, false);
        TestTrue(TEXT("a save keeps the hero's effect"), Saved && Saved->Party.Num() == 1 && Saved->Party[0].Effects.Num() == 1);
    }
    Mode->TravelDispatchForTest = [&Dispatches](const FString&) { ++Dispatches; return true; };
    TestTrue(TEXT("the same journey can succeed after refusal"), Mode->TravelPicked(TEXT("gz2g"), 1, 3.0f));
    TestEqual(TEXT("retry charges elapsed hours once"), Clock->GameHours, 20.125);
    TestEqual(TEXT("retry wraps scene hours once"), Clock->WorldHour, 2.75f);
    TestEqual(TEXT("successful retry collects quest bags once"), Mode->QuestCollections, 1);
    FString From, To; int32 Entrance = 0; UEISaveGame* Party = nullptr;
    TestTrue(TEXT("retry handoff is readable"), Campaign->TakeTravel(From, To, Entrance, Party));
    TestTrue(TEXT("handoff and live clocks agree"), Party && Party->GameHours == Clock->GameHours && Party->WorldHour == Clock->WorldHour);
    TestTrue(TEXT("the hero arrives without the left zone's effects"), Party && Party->Party.Num() == 1 && Party->Party[0].Effects.IsEmpty());
    Hero->Buffs.clear();
    const UEISaveGame* Source = Campaign->StoredZone(Mode->CurrentZone);
    TestTrue(TEXT("source checkpoint and handoff agree"), Source && Source->GameHours == Clock->GameHours);

    auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
    if (!TestTrue(TEXT("isolated campaign travel starts without another live session"), Session && !Session->Authority)) return false;
    const bool WasMenuSession = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT
    {
        Session->Authority.Reset();
        EICoopSessionIdentity::SetMenuSession(WasMenuSession);
    };
    FEICoopManifest Manifest;
    Manifest.Protocol = 4;
    Manifest.Campaign = Campaign->CampaignId();
    Manifest.Content = TEXT("fallen-host-travel-fixture");
    Manifest.Rules = TEXT("fallen-host-travel-fixture");
    ei::cooprost::Document Roster;
    Roster.characters.push_back({ei::cooprost::Host, {"Host", "host", "host"}, "Hero", true});
    Roster.characters.push_back({ei::cooprost::Owner{1}, {"Guest", "guest", "guest"}, "Hero", true});
    FString Error;
    if (!TestTrue(TEXT("co-op world authority configures"), Session->ConfigureServer(World, Manifest, Roster, 6, Error))) return false;
    auto& A = *Session->Authority;
    const uint64 WorldKey = EICoopWorldKey(World);
    if (!TestTrue(TEXT("co-op world lease is loaded"),
        A.WorldLease.begin(WorldKey + 1, 1) && A.WorldLease.adopt(1, WorldKey + 1, WorldKey)
        && A.WorldLease.complete(WorldKey))) return false;
    A.Started = true;
    A.Gameplay = MakeShared<FEICoopSessionGameplayState>();
    auto& Gameplay = *A.Gameplay;
    Gameplay.Mode = Mode;
    Gameplay.Ready = true;
    const auto CoreManifest = EICoopBridge::Portable(Manifest);
    Gameplay.Core = MakeUnique<ei::coop::Authority>(CoreManifest);
    if (!TestTrue(TEXT("native gameplay authority starts"),
        Gameplay.Core->begin_world(A.Epoch, "gz1g", {0, 0, 100, 100}))) return false;
    auto* HostController = World->SpawnActor<APlayerController>();
    auto* GuestController = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* Guest = World->SpawnActor<AEIUnit>();
    if (!TestTrue(TEXT("actual host and guest endpoints and living guest"), HostController && GuestController && Guest)) return false;
    A.Host = HostController;
    auto* Transport = NewObject<UChildConnection>();
    GuestController->SetPlayer(Transport);
    ON_SCOPE_EXIT
    {
        GuestController->Player = nullptr;
        Transport->PlayerController = nullptr;
        Transport->OwningActor = nullptr;
    };
    constexpr uint64 Handle = 5;
    const auto Joined = A.Roster->admit(ei::cooprost::Connection{Handle}, A.Roster->plan({"Guest", "guest", "guest"}));
    if (!TestTrue(TEXT("living guest is attached to the gameplay core"),
        Joined.status == ei::cooprost::Admission::Accepted && Joined.owner.value == 1
        && Gameplay.Core->admit(Handle, 1, CoreManifest))) return false;
    auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
    Peer->Handle = ei::cooprost::Connection{Handle};
    Peer->Owner = Joined.owner;
    Peer->Controller = GuestController;
    Peer->Transport = Transport;
    Peer->Admitted = true;
    Peer->Delivery = MakeUnique<ei::coopv4::PeerFence>(Peer->Handle);
    A.Peers.Add(MoveTemp(Peer));
    Gameplay.CoreAdmitted.Add(Handle);
    Gameplay.Peers.Add(Handle);
    Gameplay.Host = 1;
    Gameplay.NextEntity = 3;
    Gameplay.OwnerEntity = {{0, 1}, {1, 2}};
    Gameplay.Entities.Add(1, Hero);
    Gameplay.Entities.Add(2, Guest);
    Gameplay.EntityForUnit.Add(Hero, 1);
    Gameplay.EntityForUnit.Add(Guest, 2);
    Gameplay.EntityIds = {1, 2};
    Gameplay.Core->grant(1, 0);
    Gameplay.Core->grant(2, 1);
    Guest->bPlayerUnit = true;
    Guest->HP = Guest->Stats.MaxHP = 83.0f;
    Guest->SetActorLocation(FVector(1200.0, 0.0, 200.0));
    auto& GuestPurse = A.Guests.Add(1);
    GuestPurse.bOwnPurse = true;
    GuestPurse.Money = 2000;
    State->Money = 1000;
    Hero->TotalExperience = 500.0f;
    Hero->ExperienceDebt = 11.0f;
    Hero->Stats.MaxHP = 100.0f;
    Hero->Stats.MaxMana = 40.0f;
    Hero->Mana = 0.0f;
    Hero->SpawnIndex = 0;
    Mode->Map->UnitSpawns.AddDefaulted();
    Mode->Units.Add(Hero);
    Hero->Kill();
    if (!TestTrue(TEXT("the pending exit starts with a fallen host and a living guest"),
        !Hero->IsAlive() && Guest->IsAlive() && !Mode->IsGameOver())) return false;

    auto* Data = UEIGameDataSubsystem::Get(World);
    const auto Toll = ei::coopguest::respawnToll(1000, Hero->TotalExperience,
        Data->Game().aiValue("LMP", "Lost Money", 0.05f), Data->Game().aiValue("LMP", "Lost XP", 0.05f));
    const auto FullHostRow = [&](const FEISavedUnit& Row)
    {
        return !Row.bDead && Row.HP == 100.0f && Row.Mana == 40.0f
            && FMath::IsNearlyEqual(Row.ExperienceDebt, 11.0f + Toll.debt);
    };
    int32 HostExitQueues = 0;
    bool bAcceptHostExit = false;
    Mode->TravelDispatchForTest = [&](const FString&)
    {
        ++HostExitQueues;
        TestTrue(TEXT("dispatch is asked before charging or reviving the live host"),
            !Hero->IsAlive() && State->Money == 1000 && Hero->ExperienceDebt == 11.0f);
        const UEISaveGame* Planned = Campaign->StoredZone(Mode->CurrentZone);
        TestTrue(TEXT("before dispatch the serialized source projects the host respawn and toll"),
            Planned && Planned->Money == 1000 - Toll.money && Planned->Party.IsValidIndex(0)
            && Planned->Units.IsValidIndex(0) && FullHostRow(Planned->Party[0]) && FullHostRow(Planned->Units[0]));
        return bAcceptHostExit;
    };
    const FString BeforeRefusal = Campaign->StateFingerprint();
    Mode->LeaveToZone(TEXT("gz2g"), 1);
    Mode->TravelNow();
    TestFalse(TEXT("falling as host with a living attached guest does not trigger defeat"), Mode->IsGameOver());
    TestEqual(TEXT("scripted exit reaches the real dispatch boundary"), HostExitQueues, 1);
    TestEqual(TEXT("refused dispatch rolls back the campaign handoff"), Campaign->StateFingerprint(), BeforeRefusal);
    TestTrue(TEXT("refused dispatch leaves the host fallen, unpaid and uncharged"),
        !Hero->IsAlive() && State->Money == 1000 && Hero->ExperienceDebt == 11.0f);

    bAcceptHostExit = true;
    Mode->bGameOver = false;
    const int32 QueuesBeforeRetry = HostExitQueues;
    Mode->LeaveToZone(TEXT("gz2g"), 1);
    Mode->TravelNow();
    TestEqual(TEXT("same pending exit is retryable after queue refusal"), HostExitQueues, QueuesBeforeRetry + 1);
    if (HostExitQueues == QueuesBeforeRetry)
    {
        // Still observe the projection on old builds whose pending-exit gate already failed.
        Mode->bGameOver = false;
        TestTrue(TEXT("direct zone picker reaches the handoff"), Mode->TravelPicked(TEXT("gz2g"), 1, 0.0f));
    }
    UEISaveGame* HostTrip = nullptr;
    if (!TestTrue(TEXT("accepted co-op trip has destination handoff bytes"),
        Campaign->TakeTravel(From, To, Entrance, HostTrip) && HostTrip)) return false;
    TestTrue(TEXT("accepted destination handoff has the revived host and exactly one toll"),
        HostTrip->Money == 1000 - Toll.money && HostTrip->Party.IsValidIndex(0) && FullHostRow(HostTrip->Party[0]));
    TestTrue(TEXT("accepted departure applies the same respawn and toll to the live host"),
        Hero->IsAlive() && Hero->HP == 100.0f && Hero->Mana == 40.0f && State->Money == 1000 - Toll.money
        && FMath::IsNearlyEqual(Hero->ExperienceDebt, 11.0f + Toll.debt));
    TestTrue(TEXT("the living guest pays none of the host's toll"), Guest->HP == 83.0f && GuestPurse.Money == 2000);

    Session->Disconnect(GuestController);
    Hero->Kill();
    Mode->bGameOver = false;
    const int32 BeforeOrphanExit = HostExitQueues;
    Mode->LeaveToZone(TEXT("gz2g"), 1);
    Mode->TravelNow();
    TestTrue(TEXT("an orphan cannot replace the last attached protagonist at departure"),
        Mode->IsGameOver() && HostExitQueues == BeforeOrphanExit && Guest->IsAlive());
    Session->Disconnect(HostController);
    EICoopSessionIdentity::SetMenuSession(false);
    Mode->bGameOver = false;
    Mode->LeaveToZone(TEXT("gz2g"), 1);
    Mode->TravelNow();
    TestTrue(TEXT("solo fallen host still reaches defeat without dispatch"),
        Mode->IsGameOver() && HostExitQueues == BeforeOrphanExit);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopDefeatReviveTest, "CursedLands.Coop.Defeat.ReviveRestoresControl",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopDefeatReviveTest::RunTest(const FString& Parameters)
{
    // CL-143 / CL-151: a menu co-op defeat set bGameOver for good. The field treated it as the modal single-player
    // box (the camera input zeroed, Esc closed) and DeathNoticeTick returned before its revival check, so a guest's
    // revive left the host frozen until a load. game_over_notice.gd hides the co-op notice once a hero lives again.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
    if (!TestTrue(TEXT("no other live session"), Session && !Session->Authority)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    const bool WasMenuSession = EICoopSessionIdentity::MenuSession();
    ON_SCOPE_EXIT
    {
        Session->Authority.Reset();
        EICoopSessionIdentity::SetMenuSession(WasMenuSession);
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    AEIPlayGameState* State = World->SpawnActor<AEIPlayGameState>();
    AEIUnit* Hero = World->SpawnActor<AEIUnit>();
    if (!Mode || !State || !Hero) return false;
    World->SetGameState(State);
    Hero->bPlayerUnit = true;
    Hero->HP = Hero->Stats.MaxHP = 60.0f;
    Mode->Party.Add(Hero);
    // Single player: the game-over box closes the field.
    EICoopSessionIdentity::SetMenuSession(false);
    Mode->bGameOver = true;
    TestTrue(TEXT("single player: the box blocks the field"), Mode->GameOverBlocksField());
    Mode->bGameOver = false;
    EICoopSessionIdentity::SetMenuSession(true);
    FEICoopManifest Manifest;
    Manifest.Protocol = 4;
    Manifest.Campaign = TEXT("defeat-fixture");
    Manifest.Content = TEXT("defeat-fixture");
    Manifest.Rules = TEXT("defeat-fixture");
    ei::cooprost::Document Roster;
    Roster.characters.push_back({ei::cooprost::Host, {"Host", "host", "host"}, "Hero", true});
    FString Error;
    if (!TestTrue(TEXT("co-op world authority configures"), Session->ConfigureServer(World, Manifest, Roster, 6, Error))) return false;
    auto& A = *Session->Authority;
    const uint64 WorldKey = EICoopWorldKey(World);
    if (!TestTrue(TEXT("co-op world lease is loaded"),
        A.WorldLease.begin(WorldKey + 1, 1) && A.WorldLease.adopt(1, WorldKey + 1, WorldKey) && A.WorldLease.complete(WorldKey))) return false;
    A.Started = true;
    A.Gameplay = MakeShared<FEICoopSessionGameplayState>();
    A.Gameplay->Mode = Mode;
    A.Gameplay->Ready = true;
    if (!TestTrue(TEXT("gameplay ready"), Session->GameplayReady())) return false;
    // CL-142: the seat's own "revived" path (FieldRevived, shared by host and guest seats).
    AEIPlayerController* PC = World->SpawnActor<AEIPlayerController>();
    if (!TestNotNull(TEXT("host seat"), PC)) return false;
    PC->Party.Add(Hero);
    Hero->Kill();
    PC->Selected.RemoveAll([](const TWeakObjectPtr<AEIUnit>& U) { return !U.IsValid() || !U->IsAlive(); });
    PC->FieldKeepRevivedFocus();
    TestEqual(TEXT("a dead hero is no revival"), PC->RevivedFocus, 0);
    Mode->GameOver(TEXT("game_over"), TEXT("game_over_msg"), false);
    TestTrue(TEXT("the party wipe is a defeat"), Mode->IsGameOver());
    TestFalse(TEXT("the co-op notice leaves the camera and Esc free"), Mode->GameOverBlocksField());
    Mode->DeathNoticeTick();
    TestTrue(TEXT("still dead: still a defeat"), Mode->IsGameOver());
    Hero->Rise(1.0f);
    if (!TestTrue(TEXT("the hero lives again"), Hero->IsAlive())) return false;
    PC->FieldKeepRevivedFocus();
    TestEqual(TEXT("the risen sole hero is taken back once"), PC->RevivedFocus, 1);
    TestTrue(TEXT("the risen hero is selected again"), PC->Selected.Num() == 1 && PC->Selected[0].Get() == Hero);
    PC->FieldKeepRevivedFocus();
    TestEqual(TEXT("only on the rising tick"), PC->RevivedFocus, 1);
    Mode->DeathNoticeTick();
    TestFalse(TEXT("a revive ends the party-wipe defeat"), Mode->IsGameOver());
    TestEqual(TEXT("lifted once"), Mode->CoopDefeatsLifted, 1);
    // A scripted failure keeps its notice until a load, but not the field.
    Mode->GameOver(TEXT("game_over"), TEXT("game_over_msg"), true);
    Mode->DeathNoticeTick();
    TestTrue(TEXT("a scripted defeat stays"), Mode->IsGameOver());
    TestFalse(TEXT("a scripted co-op defeat leaves the field free too"), Mode->GameOverBlocksField());
    return !HasAnyErrors();
}
// CL-150: Kir and Kel, killed by the Horror and revived by the co-op guest, ran straight back to attack it: the
// fallen hero's AI kept the units it had noticed. A risen unit knows again only what it sees.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRisenForgetsNoticedTest, "CursedLands.Coop.Defeat.RisenForgetsNoticed",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIRisenForgetsNoticedTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    World->InitializeActorsForPlay(FURL());
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    AEIUnit* Hero = World->SpawnActor<AEIUnit>();
    AEIUnit* Horror = World->SpawnActor<AEIUnit>(FVector(4000.0, 0.0, 0.0), FRotator::ZeroRotator);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("hero, foe and the hero's mind"), Hero && Horror && AI)) return false;
    AI->Possess(Hero);
    Hero->bPlayerUnit = true;
    Hero->HP = Hero->Stats.MaxHP = 60.0f;
    Horror->HP = Horror->Stats.MaxHP = 500.0f;
    AI->RestoreNoticed(Horror);
    if (!TestTrue(TEXT("the hero has noticed the foe"), AI->HasNoticed(Horror))) return false;
    Hero->Kill();
    if (!TestFalse(TEXT("the hero fell"), Hero->IsAlive())) return false;
    Hero->Rise(1.0f);
    if (!TestTrue(TEXT("the hero lives again"), Hero->IsAlive())) return false;
    TestFalse(TEXT("the risen hero no longer knows the foe it noticed before the fall"), AI->HasNoticed(Horror));
    TestFalse(TEXT("nor holds a target"), AI->HasNoticedHostile());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopGuestQuestItemsTest, "CursedLands.Coop.Guest.QuestItemsInOwnPurse",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopGuestQuestItemsTest::RunTest(const FString& Parameters)
{
    // CL-146: a guest with its own purse saw only that purse in its view, so the campaign's quest items (the
    // shared story's keys and letters) were missing from its belt and quest cells. Godot sends quest_items to
    // every peer and replaces only money and items with the private purse.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && UEIGameDataSubsystem::Get(Open))
            if (auto* Data = UEIGameDataSubsystem::Get(Open); Data->IsOpen() && Data->Game().db)
            {
                Game = Open->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with reference data"), Game)) return false;
    auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
    if (!TestTrue(TEXT("no other live session"), Session && !Session->Authority)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        Session->Authority.Reset();
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIPlayGameState* State = World->SpawnActor<AEIPlayGameState>();
    if (!State) return false;
    World->SetGameState(State);
    const auto* Db = UEIGameDataSubsystem::Get(World)->Game().db.get();
    if (!TestTrue(TEXT("sackofgold is a quest item"), Db && ei::play::itemKind(*Db, "sackofgold") == "quest")) return false;
    State->Money = 900;
    State->Bag.Add(TEXT("sackofgold"), 1);
    State->Bag.Add(TEXT("host ordinary item"), 2);
    Session->Authority = MakeShared<FEICoopSessionAuthority>();
    auto& A = *Session->Authority;
    A.World = World;
    A.ActivePurse = -1;
    auto& Guest = A.Guests.FindOrAdd(1);
    Guest.bOwnPurse = true;
    Guest.Money = 50;
    Guest.Bag.Add(TEXT("guest ordinary item"), 1);
    int32 Money = 0;
    TMap<FString, int32> Bag;
    Session->GuestViewPurse(1, Money, Bag);
    TestEqual(TEXT("the guest's own money"), Money, 50);
    TestEqual(TEXT("the guest's own item"), Bag.FindRef(TEXT("guest ordinary item")), 1);
    TestFalse(TEXT("not the host's ordinary item"), Bag.Contains(TEXT("host ordinary item")));
    TestEqual(TEXT("the campaign's quest item"), Bag.FindRef(TEXT("sackofgold")), 1);
    // PublishGuest projects the bag into the receiving seat's game state. Draw the actual quest
    // cells from that projection, both with the host's purse in the world and while the guest acts.
    auto* Lmp = UEILmpSubsystem::Get(World);
    auto* Hud = World->SpawnActor<AEIHUD>();
    if (!TestTrue(TEXT("the world has a mode and a belt"), Lmp && Hud)) return false;
    const FString Key = TEXT("sackofgold");
    const auto CheckBelt = [&](const FString& Label, int64 Owner, int32 Count)
    {
        int32 SeatMoney = 0;
        TMap<FString, int32> ViewBag;
        Session->GuestViewPurse(Owner, SeatMoney, ViewBag);
        TestEqual(Label + TEXT(" quest stack"), ViewBag.FindRef(Key), Count);
        TGuardValue<TMap<FString, int32>> Display(State->Bag, ViewBag);
        Hud->FillBeltItems({}, true);
        TestEqual(Label + TEXT(" quest cell"), Hud->BeltItems.Contains(Key), Count > 0);
    };
    TGuardValue<bool> Campaign(Lmp->bActive, false);
    CheckBelt(TEXT("campaign host"), 0, 1);
    CheckBelt(TEXT("campaign guest shares the story key"), 1, 1);
    {
        TGuardValue<bool> Network(Lmp->bActive, true);
        if (!TestTrue(TEXT("the same world is in LMP"), EILmp::Active(World))) return false;
        CheckBelt(TEXT("LMP host"), 0, 1);
        CheckBelt(TEXT("LMP guest has no copy of the host key"), 1, 0);
        Guest.Bag.Add(Key, 3);
        CheckBelt(TEXT("LMP guest has its own stack"), 1, 3);
        CheckBelt(TEXT("LMP host keeps its own count"), 0, 1);
        Session->SwapPurse(1);
        State->Bag.Add(Key, 2);
        CheckBelt(TEXT("LMP guest sees its live count after spending one"), 1, 2);
        CheckBelt(TEXT("LMP host while the guest acts"), 0, 1);
        Session->SwapPurse(-1);
        CheckBelt(TEXT("LMP guest after the purse is put away"), 1, 2);
        Session->SwapPurse(1);
        State->Receive({TEXT("sackofgold[4]")});
        TestEqual(TEXT("a field find goes straight into the acting player's bag"), State->Bag.FindRef(Key), 6);
        TestFalse(TEXT("an LMP spend cannot take a campaign key"), Session->TakeQuestItemFromCampaign(Key, 1));
        Session->SwapPurse(-1);
        TestEqual(TEXT("the guest keeps the found keys"), Guest.Bag.FindRef(Key), 6);
        CheckBelt(TEXT("LMP host after the find"), 0, 1);
        Guest.Bag.Remove(Key);
    }
    CheckBelt(TEXT("campaign guest again"), 1, 1);
    // A shared purse shows the campaign bag, its quest item once.
    Guest.bOwnPurse = false;
    Session->GuestViewPurse(1, Money, Bag);
    TestTrue(TEXT("shared purse: the host's purse"), Money == 900 && Bag.FindRef(TEXT("host ordinary item")) == 2 && Bag.FindRef(TEXT("sackofgold")) == 1);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopLeverKeysCampaignBagTest, "CursedLands.Coop.Guest.LeverKeysCampaignBag",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopLeverKeysCampaignBagTest::RunTest(const FString& Parameters)
{
    // CL-393: the lever keys are the campaign's quest items wherever its bag stands; EICampaignLeverQuestIds is the
    // one answer for the host's lever tests, its units and the guest view, also while a guest's purse stands in.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && UEIGameDataSubsystem::Get(Open))
            if (auto* Data = UEIGameDataSubsystem::Get(Open); Data->IsOpen() && Data->Game().db)
            {
                Game = Open->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with reference data"), Game)) return false;
    auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
    if (!TestTrue(TEXT("no other live session"), Session && !Session->Authority)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        Session->Authority.Reset();
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIPlayGameState* State = World->SpawnActor<AEIPlayGameState>();
    if (!State) return false;
    World->SetGameState(State);
    const auto* Db = UEIGameDataSubsystem::Get(World)->Game().db.get();
    FString Key;
    int Script = 0;
    if (Db)
        for (const ei::DbRow& R : Db->table("quest_items"))
            if (const int Id = int(ei::Database::number(R, "script_id")); Id > 0)
            {
                Key = UTF8_TO_TCHAR(ei::Database::text(R, "name").c_str());
                Script = Id;
                break;
            }
    if (!TestTrue(TEXT("a quest item that opens a lever"), Script > 0)) return false;
    const std::vector<int> Keys{Script};
    State->Bag.Add(Key, 1);
    TestTrue(TEXT("no session: the game state's bag"), EICampaignLeverQuestIds(World) == Keys);
    Session->Authority = MakeShared<FEICoopSessionAuthority>();
    auto& A = *Session->Authority;
    A.World = World;
    A.ActivePurse = -1;
    auto& Guest = A.Guests.FindOrAdd(1);
    Guest.bOwnPurse = true;
    Guest.Bag.Add(TEXT("guest ordinary item"), 1);
    TestTrue(TEXT("the host's purse stands: the game state's bag"), EICampaignLeverQuestIds(World) == Keys);
    Session->SwapPurse(1);
    TestFalse(TEXT("the guest's purse stands in the game state"), State->Bag.Contains(Key));
    TestTrue(TEXT("a guest's purse stands in: still the campaign's keys"), EICampaignLeverQuestIds(World) == Keys);
    Session->SwapPurse(-1);
    TestTrue(TEXT("back: the game state's bag"), State->Bag.Contains(Key) && EICampaignLeverQuestIds(World) == Keys);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampGrantsUnhiredKelTest, "CursedLands.Campaign.Grants.UnhiredKel",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICampGrantsUnhiredKelTest::RunTest(const FString& Parameters)
{
    // CL-182: LiA's clerk (bz1h VCheck#0#2..7) trains Kel while he is still the camp's NPC. The grant path required
    // MercNumber 2 and a character, so Kel kept his bare npcs row (25/25/25, no skills). camp_grants.gd names him
    // by merc2 and makes his character first (script_character(unit, true)).
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && UEIGameDataSubsystem::Get(Open))
            if (auto* Data = UEIGameDataSubsystem::Get(Open); Data->IsOpen() && Data->Game().db)
            {
                Game = Open->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with reference data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIUnit* Kel = World->SpawnActor<AEIUnit>();
    AEIUnit* Other = World->SpawnActor<AEIUnit>();
    if (!Kel || !Other) return false;
    Kel->Prototype = Other->Prototype = TEXT("Human Hero");
    Kel->MobName = TEXT("merc2");
    Kel->MercNumber = Other->MercNumber = -1;
    TestTrue(TEXT("an unhired merc2 is the clerk's Kel"), EICampGrants::IsKel(Kel));
    TestFalse(TEXT("another NPC is not"), EICampGrants::IsKel(Other));
    Other->MobName = TEXT("guard");
    Other->ScriptId = ei::script::nameId("merc2");
    TestTrue(TEXT("Kel by his script name's hash too"), EICampGrants::IsKel(Other));
    TestFalse(TEXT("no character before the clerk"), Kel->HasTraining());
    // He stands in his spawn kit; the character keeps it (the 2.0.0-experimental.11 playtest drew him naked).
    Kel->SpawnRecord.bHasArmors = true;
    Kel->SpawnRecord.Armors = {TEXT("shirt"), TEXT("trousers")};
    TestTrue(TEXT("the npcs row gives Kel a character"), Kel->EnsureNpcCharacter() && Kel->HasTraining());
    TestTrue(TEXT("Kel keeps the kit he stands in"), Kel->Armors == TArray<FString>({TEXT("shirt"), TEXT("trousers")}));
    TestTrue(TEXT("the clerk's grant now lands on it"), Kel->ScriptGrant(TEXT("GiveStrength"), FString(), 10) && Kel->GrantStr == 10);
    TestFalse(TEXT("an NPC still stays an NPC"), Kel->bPlayerUnit);
    // AUD-4551ef5: any unrecruited NPC with an npcs row takes a script grant (its character made first); a creature
    // without one does not.
    AEIUnit* Villager = World->SpawnActor<AEIUnit>();
    AEIUnit* Creature = World->SpawnActor<AEIUnit>();
    if (!Villager || !Creature) return false;
    Villager->Prototype = TEXT("Human Hero");
    Villager->MobName = TEXT("villager");
    Creature->Prototype = TEXT("no such creature");
    TestFalse(TEXT("the villager has no character yet"), Villager->HasTraining());
    TestTrue(TEXT("an attribute grant lands on an unrecruited NPC"), Villager->ScriptGrant(TEXT("GiveStrength"), FString(), 5)
        && Villager->HasTraining() && Villager->GrantStr == 5 && !Villager->bPlayerUnit);
    TestFalse(TEXT("a creature without an npcs row takes no grant"), Creature->ScriptGrant(TEXT("GiveStrength"), FString(), 5));
    TestFalse(TEXT("and gets no character"), Creature->HasTraining());
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIQuestLightsAddedMobTest, "CursedLands.Campaign.Quest.AddedMobCarrier",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIQuestLightsAddedMobTest::RunTest(const FString& Parameters)
{
    // CL-175: quest lights read only the zone's own .mob, so a carrier that an AddMob brings later (gz1h's
    // zone1thief.mob Feiruz for 'Прийти к дому торговцев', q3h.1) never had a row and its place never showed.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
    AEIQuestLights* Lights = World->SpawnActor<AEIQuestLights>();
    if (!Map || !Lights) return false;
    Map->AddedQuestUnits.emplace_back(4100000077, "q3h.1");  // a renumbered runtime NID
    Lights->Setup(Map, TEXT("gz1h"));
    TestEqual(TEXT("no carrier before its unit exists"), Lights->Carriers(), 0);
    AEIUnit* Carrier = World->SpawnActor<AEIUnit>();
    if (!Carrier) return false;
    Carrier->ScriptId = 4100000077;
    Lights->Refresh();
    TestEqual(TEXT("the added mob's unit is a quest carrier"), Lights->Carriers(), 1);
    Lights->Refresh();
    TestEqual(TEXT("once"), Lights->Carriers(), 1);
    // A loaded save: the carrier already stands when the lights are set up.
    Lights->Setup(Map, TEXT("gz1h"));
    TestEqual(TEXT("set up again with the carrier present"), Lights->Carriers(), 1);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraRecordFollowTest, "CursedLands.Campaign.Camera.LoadFollowsRecord",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICameraRecordFollowTest::RunTest(const FString& Parameters)
{
    // CL-177: a load followed the hero whatever unit the camera had followed (camera_rig.gd keeps it as "track"),
    // and the guest's attach only followed with cam_follow on and never moved there. game.gd attach_world is one
    // flow on every seat: the first own unit is selected and followed.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    AEIPlayerController* PC = World->SpawnActor<AEIPlayerController>();
    AEIUnit* Hero = World->SpawnActor<AEIUnit>();
    AEIUnit* Merc = World->SpawnActor<AEIUnit>();
    AEIUnit* Npc = World->SpawnActor<AEIUnit>();
    if (!Mode || !PC || !Hero || !Merc || !Npc) return false;
    for (AEIUnit* Unit : {Hero, Merc, Npc}) Unit->HP = Unit->Stats.MaxHP = 40.0f;
    Hero->bPlayerUnit = Merc->bPlayerUnit = true;
    Hero->ScriptId = 11; Merc->ScriptId = 12; Npc->ScriptId = 55;
    Mode->Party = {Hero, Merc};
    Mode->Units = {Hero, Merc, Npc};
    UEISaveGame* Save = NewObject<UEISaveGame>();
    TestEqual(TEXT("an older record follows the hero"), Mode->SavedCameraFollow(*Save), Hero);
    Save->CameraFollowId = 12;
    TestEqual(TEXT("the record's followed companion"), Mode->SavedCameraFollow(*Save), Merc);
    Save->CameraFollowId = 55;
    TestEqual(TEXT("or any unit it tracked"), Mode->SavedCameraFollow(*Save), Npc);
    Npc->Kill();
    TestEqual(TEXT("a dead tracked unit: the hero"), Mode->SavedCameraFollow(*Save), Hero);
    // The shared attach: the first living own unit.
    PC->Party = {Hero, Merc};
    Hero->Kill();
    // AUD-bde9a96: the lead hero fallen, the load follows the first living member, not the body.
    TestEqual(TEXT("a dead lead hero: the first living member"), Mode->SavedCameraFollow(*Save), Merc);
    Save->CameraFollowId = 0;
    TestEqual(TEXT("an older record with the lead fallen: the first living member"), Mode->SavedCameraFollow(*Save), Merc);
    Save->CameraFollowId = 55;
    PC->FieldAttachWorld();
    TestEqual(TEXT("attached once"), PC->WorldAttaches, 1);
    TestTrue(TEXT("the first living own unit is selected"), PC->Selected.Num() == 1 && PC->Selected[0].Get() == Merc);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIShopMusicTest, "CursedLands.Campaign.Music.ShopConstructor",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIShopMusicTest::RunTest(const FString& Parameters)
{
    // CL-168: the trade / camp screen plays the Constructor music (game_sound.gd _screens -> set_constructor) and
    // its closing goes back to the zone rules; the port never switched, so the shop had no music of its own.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    UEIMusicSubsystem* Music = World->GetSubsystem<UEIMusicSubsystem>();
    if (!TestNotNull(TEXT("music subsystem"), Music)) return false;
    Music->ShopScreen(true);
    TestTrue(TEXT("the shop plays the Constructor music"), Music->Rules().mode == ei::music::Mode::Constructor);
    Music->ShopScreen(true);
    TestEqual(TEXT("once per opening"), Music->ShopSwitches, 1);
    Music->ShopScreen(false);
    TestTrue(TEXT("closing it returns to the zone rules"), Music->Rules().mode == ei::music::Mode::Zone);
    TestEqual(TEXT("two switches"), Music->ShopSwitches, 2);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITravelMapMusicTest, "CursedLands.Campaign.Music.TravelMapSilence",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEITravelMapMusicTest::RunTest(const FString& Parameters)
{
    // AUD-5f52e94: the zone music played on over the travel map. The original stops it when the map opens
    // (CGlobalMap::CreateScreen 0x62d310 -> CMusicSystem::Stop); "Stay here" restarts the zone rules.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    UEIMusicSubsystem* Music = World->GetSubsystem<UEIMusicSubsystem>();
    if (!TestNotNull(TEXT("music subsystem"), Music)) return false;
    Music->ShopScreen(true);
    Music->ShopScreen(false);
    TestTrue(TEXT("zone rules before the map"), Music->Rules().mode == ei::music::Mode::Zone);
    Music->TravelMap(true);
    Music->TravelMap(true);
    TestTrue(TEXT("the open map silences the music"), Music->Rules().mode == ei::music::Mode::None && Music->Rules().onMap());
    TestEqual(TEXT("once per opening"), Music->MapSilences, 1);
    Music->ShopScreen(true);
    Music->ShopScreen(false);
    TestTrue(TEXT("the camp over the map returns to silence"), Music->Rules().mode == ei::music::Mode::None);
    Music->TravelMap(false);
    TestTrue(TEXT("Stay here leaves the map"), !Music->Rules().onMap());
    TestEqual(TEXT("the zone music is set up again"), Music->MapReturns, 1);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFogFirstPassTest, "CursedLands.Campaign.Fog.LoadingListsParty",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIFogFirstPassTest::RunTest(const FString& Parameters)
{
    // CL-171: units start unfogged and the fog's first pass waits for the placed party, so while a zone loaded the
    // minimap (and every guest, whose subjects are FoggedForPeers) listed all its NPCs. Until that pass only the
    // party is listed.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const int32 OldFog = EIOptions::Get("unit_fog");
    EIOptions::Set("unit_fog", 1);
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        EIOptions::Set("unit_fog", OldFog);
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    UEIUnitFogSubsystem* Fog = World->GetSubsystem<UEIUnitFogSubsystem>();
    AEIUnit* Hero = World->SpawnActor<AEIUnit>();
    AEIUnit* Npc = World->SpawnActor<AEIUnit>(FVector(300.0, 0.0, 0.0), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("fog"), Fog) || !Hero || !Npc) return false;
    Hero->HP = Hero->Stats.MaxHP = Npc->HP = Npc->Stats.MaxHP = 40.0f;
    Hero->bPlayerUnit = true;
    TestFalse(TEXT("outside a zone build nothing waits"), Npc->FoggedForPeers());
    Fog->AwaitFirstPass();  // AEIPlayGameMode::StartPlay
    TestTrue(TEXT("an NPC is not listed before the first pass"), Npc->FoggedForPeers());
    TestFalse(TEXT("the party always is"), Hero->FoggedForPeers());
    TestFalse(TEXT("the fog's own verdict is untouched"), Npc->bFogged);
    EIOptions::Set("unit_fog", 0);
    TestFalse(TEXT("with the fog off the camera rule lists it"), Npc->FoggedForPeers());
    EIOptions::Set("unit_fog", 1);
    Fog->TickAuthority(1.0f);
    TestFalse(TEXT("the pass over the party settles the zone"), Fog->AwaitingPass());
    TestEqual(TEXT("then the fog's verdict alone decides"), Npc->FoggedForPeers(), Npc->bFogged);
    TestTrue(TEXT("one pass ran"), Fog->Refreshes == 1);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestSpeakerTest, "CursedLands.Coop.Talk.GuestSpeakerMouth",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIGuestSpeakerTest::RunTest(const FString& Parameters)
{
    // CL-148: PoseActors found the speaker only in the host's Names, which a guest never fills, so the guest's
    // replicas of the cast all listened and no mouth moved. The guest knows the host's cast by slot.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    UEIBriefingSubsystem* Talk = World->GetSubsystem<UEIBriefingSubsystem>();
    auto* Elder = World->SpawnActor<AEICoopReplica>();
    auto* Hero = World->SpawnActor<AEICoopReplica>();
    if (!TestTrue(TEXT("talk and replicas"), Talk && Elder && Hero)) return false;
    ei::talk::Phrase Line;
    Line.actor = "elder";
    TestNull(TEXT("nobody is named yet"), Talk->PhraseSpeaker(Line));
    Talk->Names.Add(TEXT("elder"), Elder);
    Talk->Names.Add(TEXT("hero"), Hero);
    TestTrue(TEXT("the guest speaker is the actual replica"), Talk->PhraseSpeaker(Line) == Elder);
    Line.actor = "hero";
    TestTrue(TEXT("the second name resolves its own figure"), Talk->PhraseSpeaker(Line) == Hero);
    AEIUnit* Named = World->SpawnActor<AEIUnit>();
    Talk->Names.Add(TEXT("hero"), Named);
    TestTrue(TEXT("the authority uses the same speaker lookup"), Talk->PhraseSpeaker(Line) == Named);
    // CL-512: one hero name for the host's speaker lines and the guests' broadcast: a fallen talking hero is named
    // (before: the broadcast asked ActorUnit "hero", which skips a dead one, so a guest's lines lost the name).
    Named->DisplayName = TEXT("Zak");
    Named->Kill();
    Talk->TalkingHero = Named;
    TestFalse(TEXT("the talking hero has fallen"), Named->IsAlive());
    TestNull(TEXT("ActorUnit skips a fallen hero (the old broadcast's source)"), Talk->ActorUnit(TEXT("hero")));
    TestEqual(TEXT("every seat's speaker name is the fallen hero's"), Talk->TalkHeroName(), FString(TEXT("Zak")));
    Talk->TalkingHero = nullptr;
    // ONE-81b1f04: whose walk-in a skip may cut short. With no guest session here SkipStaging is player 0's own skip.
    Talk->bStaging = true;
    Talk->bSpeakerChosen = true;
    Talk->SpeakerOwner = 7;
    const int32 Skips = Talk->StagingSkips;
    Talk->SkipStaging();
    TestEqual(TEXT("the host's skip leaves another player's walk-in alone (before: skipped)"), Talk->StagingSkips, Skips);
    TestTrue(TEXT("which goes on"), Talk->bStaging);
    Talk->SkipBy(8);
    TestEqual(TEXT("so does a third player's"), Talk->StagingSkips, Skips);
    Talk->SkipBy(7);
    TestEqual(TEXT("the speaker's own skip works"), Talk->StagingSkips, Skips + 1);
    Talk->bStaging = true;
    Talk->bSpeakerChosen = false;
    Talk->SkipStaging();
    TestEqual(TEXT("the host skips a talk nobody chose"), Talk->StagingSkips, Skips + 2);
    Talk->bStaging = false;
    Talk->SpeakerOwner = 0;
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITopicListGateTest, "CursedLands.Coop.Talk.TopicListDoesNotBlock",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEITopicListGateTest::RunTest(const FString& Parameters)
{
    // AUD-e76070a: the host's own open topic list made the shared subsystem active, so a guest's list request
    // (InteractFor) and choice (TopicFor) were dropped. As Briefings.active, only a conversation holds them back.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    UEIBriefingSubsystem* Talk = World->GetSubsystem<UEIBriefingSubsystem>();
    if (!TestNotNull(TEXT("talk"), Talk)) return false;
    Talk->Panel = SNew(SEIDialogBox);
    Talk->Panel->Mode = SEIDialogBox::EMode::Topics;
    TestTrue(TEXT("the host's list is up locally"), Talk->IsActive());
    TestFalse(TEXT("an open topic list is no conversation (before: it blocked the guests)"), Talk->InConversation());
    Talk->Panel->Mode = SEIDialogBox::EMode::Staging;
    TestTrue(TEXT("a staging conversation holds them back"), Talk->InConversation());
    Talk->Panel->Mode = SEIDialogBox::EMode::Playing;
    TestTrue(TEXT("a playing conversation holds them back"), Talk->InConversation());
    Talk->Panel->Mode = SEIDialogBox::EMode::Hidden;
    TestFalse(TEXT("nothing up"), Talk->InConversation());
    Talk->Active = TEXT("b.zone1.n1_1");
    TestTrue(TEXT("a conversation started for another player (box hidden here)"), Talk->InConversation());
    Talk->Active.Reset();

    // ONE-e4033fc: the host's own pick from its list is checked like a guest's (TopicBy): a conversation under way or a
    // topic finished since the list opened is refused. Before, the host's pick played it, whatever had happened since.
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Script = UEIScriptSubsystem::Get(World);
    auto* Elder = World->SpawnActor<AEIUnit>();
    auto* Hero = World->SpawnActor<AEIUnit>();
    if (!TestTrue(TEXT("map, script, an elder and the host's hero"), Map && Script && Elder && Hero)) return false;
    ei::Bytes Header(38, 0);
    const auto Put = [&Header](int32 At, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
    Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
    ei::Mob Mob;
    Mob.scriptText = "WorldScript()";
    Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
    Elder->MobName = TEXT("one4033elder");
    Elder->HP = Elder->Stats.MaxHP = Hero->HP = Hero->Stats.MaxHP = 100.0f;
    Hero->bPlayerUnit = true;
    if (!TestTrue(TEXT("the script runs with the hero"), Script->Start(Map, {Elder}, {Hero}) && Script->Hero() == Hero)) return false;
    const char* Told = "b.one4033elder.one4033told";
    const char* Trade = "b.one4033elder.constr_3";  // the trade row of shop 3, its title in every install
    ON_SCOPE_EXIT { Script->SetVar(Told, 0.0f); Script->SetVar(Trade, 0.0f); Talk->Panel.Reset(); };
    Script->SetVar(Trade, 1.0f);
    int32 Shop = -1;
    TestTrue(TEXT("an open row is taken (control)"), Talk->TopicBy(0, Hero, Elder, UTF8_TO_TCHAR(Trade), Shop) && Shop == 3);
    Talk->Active = TEXT("b.zone1.n1_1");
    TestFalse(TEXT("not while a conversation plays"), Talk->TopicBy(0, Hero, Elder, UTF8_TO_TCHAR(Trade), Shop));
    Talk->Active.Reset();
    Script->SetVar(Trade, 2.0f);
    TestFalse(TEXT("nor once it is finished"), Talk->TopicBy(0, Hero, Elder, UTF8_TO_TCHAR(Trade), Shop));

    // The host's click on its list: a topic another player finished meanwhile (its text is unknown, so a play of it
    // would complete on the spot).
    Script->SetVar(Told, 2.0f);
    Talk->TopicVars = {UTF8_TO_TCHAR(Told)};
    Talk->TopicUnit = Elder;
    const int32 Plays = Talk->Missing, Ends = Talk->Completed;
    Talk->OnTopic(0);
    TestTrue(TEXT("the stale pick plays nothing (before: the finished topic played again)"),
        Talk->Missing == Plays && Talk->Completed == Ends && Talk->Active.IsEmpty());
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDialogDoneOneRuleTest, "CursedLands.Coop.Talk.DialogDoneOneRule",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIDialogDoneOneRuleTest::RunTest(const FString& Parameters)
{
    // CL-392: a guest's close (Order::DialogDone) went through DoneBy's guard, "whoever closes it first ends it"
    // (var == active), while the host's own close (OnDone) called Complete directly: the host completed a conversation
    // a guest had already ended, or another one. OnDone is DoneBy(0, var) now (briefings.gd complete).
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    UEIBriefingSubsystem* Talk = World->GetSubsystem<UEIBriefingSubsystem>();
    if (!TestTrue(TEXT("talk and script"), Talk && UEIScriptSubsystem::Get(World))) return false;
    ON_SCOPE_EXIT
    {
        Talk->Active.Reset();
        Talk->Brief.Reset();
    };
    const int32 Before = Talk->Completed;
    Talk->Active = TEXT("b.cl392test.cl392one");
    Talk->OnDone(TEXT("b.cl392test.cl392other"));
    TestEqual(TEXT("the host's close of another conversation completes nothing (before: it completed it)"), Talk->Completed, Before);
    TestEqual(TEXT("the running conversation stays on"), Talk->ActiveVar(), FString(TEXT("b.cl392test.cl392one")));
    Talk->OnDone(TEXT("b.cl392test.cl392one"));
    TestEqual(TEXT("the host's close of the running conversation completes it"), Talk->Completed, Before + 1);
    TestEqual(TEXT("that conversation"), Talk->LastCompleted, FString(TEXT("b.cl392test.cl392one")));
    TestTrue(TEXT("and ends it"), Talk->ActiveVar().IsEmpty());
    Talk->OnDone(TEXT("b.cl392test.cl392one"));
    TestEqual(TEXT("a second close completes it no second time"), Talk->Completed, Before + 1);
    // A guest closes first (Order::DialogDone -> DoneBy), then the host's own box closes: one completion.
    Talk->Active = TEXT("b.cl392test.cl392two");
    Talk->DoneBy(7, TEXT("b.cl392test.cl392two"));
    TestEqual(TEXT("the guest's close completes it"), Talk->Completed, Before + 2);
    Talk->OnDone(TEXT("b.cl392test.cl392two"));
    TestEqual(TEXT("the host's later close completes it no second time (before: twice)"), Talk->Completed, Before + 2);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopTopicListOneSeatTest, "CursedLands.Coop.Talk.TopicListOneSeat",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopTopicListOneSeatTest::RunTest(const FString& Parameters)
{
    // CL-398: the host's Interact and a guest's GuestTopics each built the topic list (titles, Goodbye row, click).
    // The guest titled rows from texts.res alone and fell back to the host's title, so a Lost in Astral quest-map
    // topic (UEILmpSubsystem::BriefingTitle) showed in the host's language. One ShowTopicList now: the host's rows
    // and a guest's event rows resolve through the seat's own texts with the same fallbacks.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    UEIBriefingSubsystem* Talk = World->GetSubsystem<UEIBriefingSubsystem>();
    if (!TestNotNull(TEXT("talk"), Talk)) return false;
    ON_SCOPE_EXIT
    {
        Talk->TopicVars.Reset();
        Talk->Panel.Reset();
    };
    // This seat's install (German): texts.res has the village topic, the trader and the Goodbye row; the LMP topic's
    // title is in its quest map only.
    UEIBriefingSubsystem::FTopicText German;
    German.Line = [](const FString& Key)
    {
        if (Key == TEXT("briefing cl398talk")) return FString(TEXT("Dorfgespraech"));
        if (Key == TEXT("briefing constr")) return FString(TEXT("Handel"));
        if (Key == TEXT("briefing goodbye")) return FString(TEXT("Auf Wiedersehen"));
        return FString();
    };
    German.QuestMap = [](const FString& Id) { return Id == TEXT("cl398lmp_1") ? FString(TEXT("Wolfsjagd")) : FString(); };
    TestEqual(TEXT("texts.res first"),
        FString(UTF8_TO_TCHAR(UEIBriefingSubsystem::TopicText(German, "briefing cl398talk").c_str())), FString(TEXT("Dorfgespraech")));
    TestEqual(TEXT("the quest map's conversation where texts.res has none"),
        FString(UTF8_TO_TCHAR(UEIBriefingSubsystem::TopicText(German, "briefing cl398lmp_1").c_str())), FString(TEXT("Wolfsjagd")));
    const auto Row = [](const TCHAR* Key, const TCHAR* Title) { return TPair<FString, FString>(FString(Key), FString(Title)); };
    // The host's own rows (Topics, titled by these lookups) and a guest's topics event (the host's English titles).
    const TArray<TPair<FString, FString>> HostRows = {Row(TEXT("b.elder.cl398talk"), TEXT("Dorfgespraech")),
        Row(TEXT("b.elder.cl398lmp_1"), TEXT("Wolfsjagd")), Row(TEXT("b.trader.constr3"), TEXT("Handel")),
        Row(TEXT("b.elder.cl398gone_1"), TEXT("Lost quest"))};
    const TArray<TPair<FString, FString>> GuestRows = {Row(TEXT("b.elder.cl398talk"), TEXT("Village talk")),
        Row(TEXT("b.elder.cl398lmp_1"), TEXT("Wolf hunt")), Row(TEXT("b.trader.constr3"), TEXT("Trade")),
        Row(TEXT("b.elder.cl398gone_1"), TEXT("Lost quest"))};
    const TArray<FString> Want = {FString(TEXT("Dorfgespraech")), FString(TEXT("Wolfsjagd")), FString(TEXT("Handel")),
        FString(TEXT("Lost quest")), FString(TEXT("Auf Wiedersehen"))};
    const TArray<FString> Vars = {FString(TEXT("b.elder.cl398talk")), FString(TEXT("b.elder.cl398lmp_1")),
        FString(TEXT("b.trader.constr3")), FString(TEXT("b.elder.cl398gone_1"))};
    for (const TArray<TPair<FString, FString>>* Rows : {&HostRows, &GuestRows})
    {
        const FString Seat = Rows == &HostRows ? TEXT("host") : TEXT("guest");
        Talk->Panel = SNew(SEIDialogBox);
        TestTrue(Seat + TEXT(": the list opens"), Talk->ShowTopicList(*Rows, German));
        TestTrue(Seat + TEXT(": the box shows the topic list"), Talk->Panel->Mode == SEIDialogBox::EMode::Topics);
        TestTrue(Seat + TEXT(": this seat's titles with the quest-map fallback, the authority's title only where the install has none, then Goodbye (before: the guest showed the host's 'Wolf hunt')"),
            Talk->Panel->TopicRows == Want);
        TestTrue(Seat + TEXT(": the authority's variables in its order"), Talk->TopicVars == Vars);
        Talk->Panel.Reset();
    }
    const UEIBriefingSubsystem::FTopicText None{};
    const TArray<FString> Bare = UEIBriefingSubsystem::TopicListTitles(None, {Row(TEXT("b.elder.cl398lmp_1"), TEXT("Wolf hunt"))});
    TestTrue(TEXT("with no texts the authority's title, then the remake's Goodbye"),
        Bare.Num() == 2 && Bare[0] == TEXT("Wolf hunt") && !Bare[1].IsEmpty());
    Talk->Panel = SNew(SEIDialogBox);
    TestFalse(TEXT("no rows: the list does not open"), Talk->ShowTopicList({}, German));
    TestTrue(TEXT("and the box stays hidden"), Talk->Panel->Mode == SEIDialogBox::EMode::Hidden);
    // A guest's topics event goes through the same list with this process's own lookups.
    FEICoopGuestEvent Event;
    Event.Kind = EEICoopGuestEvent::Topics;
    Event.Entity = 398;
    Event.Names = {FString(TEXT("b.elder.cl398gone_1"))};
    Event.Values = {FString(TEXT("Lost quest"))};
    const int32 Shown = Talk->GuestTopicsShown;
    Talk->GuestTopics(Event);
    TestEqual(TEXT("the guest's list is shown"), Talk->GuestTopicsShown, Shown + 1);
    TestTrue(TEXT("with the host's variables"), Talk->TopicVars == Event.Names);
    TestEqual(TEXT("and the speaker of the guest's pick"), Talk->GuestTopicEntity, int64(398));
    TestTrue(TEXT("the host's title where this install has no text, then Goodbye"),
        Talk->Panel->TopicRows.Num() == 2 && Talk->Panel->TopicRows[0] == TEXT("Lost quest"));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPauseClaimTest, "CursedLands.Campaign.Pause.PanelReleasesOwnPause",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIPauseClaimTest::RunTest(const FString& Parameters)
{
    // AUD-97148e7 / AUD-0153238: the Esc menu and the wiki restored "running at open" on close, so a panel whose
    // pause was refused unpaused the shared pause a permitted guest took while it was up. A panel releases only
    // a pause its own request took.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    // The panel's request is refused (here: nobody to pause it for yet, as the co-op mode refuses a panel pause).
    FEIPauseClaim Panel;
    Panel.Acquire(World);
    TestFalse(TEXT("a refused request claims nothing"), Panel.bClaimed || World->IsPaused());
    // A permitted seat pauses while the panel is up.
    APlayerController* Seat = World->SpawnActor<APlayerController>();
    if (!TestNotNull(TEXT("a seat"), Seat)) return false;
    Seat->SetPause(true);
    if (!TestTrue(TEXT("the seat's shared pause holds"), World->IsPaused())) return false;
    Panel.Release(World);
    TestTrue(TEXT("closing the panel leaves the seat's pause"), World->IsPaused());
    Seat->SetPause(false);
    // A pause the panel took is its own to end.
    FEIPauseClaim Menu;
    Menu.Acquire(World);
    TestTrue(TEXT("the panel pauses a running world"), Menu.bClaimed && World->IsPaused());
    Menu.Release(World);
    TestFalse(TEXT("and its close resumes it"), World->IsPaused());
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDialogueClockTest, "CursedLands.Campaign.Pause.ConversationRunsTheClock",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIDialogueClockTest::RunTest(const FString& Parameters)
{
    // AUD-4549183: a conversation opened under the tactical pause waited for good: the briefing tick and its
    // staging walk need a running world, and the clock sync only reset the speed once the box was Playing.
    // Session.begin_dialogue_clock resets the shared clock to running at normal speed when it begins.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    UEICampaignSubsystem* Campaign = Game->GetSubsystem<UEICampaignSubsystem>();
    const int32 OldSpeed = Campaign ? Campaign->FieldSpeed : 0;
    ON_SCOPE_EXIT
    {
        if (Campaign) Campaign->FieldSpeed = OldSpeed;
        UGameplayStatics::SetGlobalTimeDilation(World, 1.0f);
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    AEIPlayerController* PC = World->SpawnActor<AEIPlayerController>();
    UEIBriefingSubsystem* Talk = World->GetSubsystem<UEIBriefingSubsystem>();
    if (!TestTrue(TEXT("campaign field, host seat and briefings"), Campaign && PC && Talk && PC->CampaignField())) return false;
    Campaign->FieldSpeed = 1;
    PC->SetPause(true);
    PC->SyncClock();
    TestTrue(TEXT("no conversation: the tactical pause holds"), World->IsPaused());
    Talk->Active = TEXT("b.zone1.test");  // a conversation begins (its staging walk first)
    PC->SyncClock();
    TestFalse(TEXT("the conversation runs the world"), World->IsPaused());
    TestEqual(TEXT("at normal speed"), Campaign->FieldSpeed, 0);
    TestEqual(TEXT("once"), PC->DialogueUnpauses, 1);
    PC->SetPause(true);
    PC->SyncClock();
    TestTrue(TEXT("only its start resets the clock"), World->IsPaused() && PC->DialogueUnpauses == 1);
    Talk->Active.Reset();
    PC->SetPause(false);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAbsenceSightTest, "CursedLands.Campaign.Absence.NightSight",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIAbsenceSightTest::RunTest(const FString& Parameters)
{
    // AUD-09baf09: a revisit's catch-up runs before the zone's first ordinary update, and the fog returned before
    // sampling the hour, so the residents simulated it with noon's sight (darkness 0) whatever the clock said.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    UEIUnitFogSubsystem* Fog = World->GetSubsystem<UEIUnitFogSubsystem>();
    UEIScriptSubsystem* Clock = World->GetSubsystem<UEIScriptSubsystem>();
    if (!TestTrue(TEXT("mode, fog and clock"), Mode && Fog && Clock)) return false;
    Clock->WorldHour = 23.0f;
    Mode->bAbsenceRunning = true;  // a revisit's catch-up step
    Fog->TickAuthority(ei::play::LogicTick);
    Mode->bAbsenceRunning = false;
    TestTrue(TEXT("the catch-up sees by the clock's night"), FMath::IsNearlyEqual(Fog->Dark, ei::fog::darkness(23.0f), 1e-4f) && Fog->Dark > 0.0f);
    TestEqual(TEXT("and clear weather without rain"), Fog->Wet, ei::fog::weatherFactor(false));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITravelStayTest, "CursedLands.Campaign.Travel.StayDropsPendingPage",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEITravelStayTest::RunTest(const FString& Parameters)
{
    // AUD-e7a3ebb: a region pick takes a frame first; Stay here could close the map before it was taken, and the
    // capture then opened the travel page anyway (its check: travel). Only the pending pick, with its map open.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("campaign mode"), Mode)) return false;
    Mode->TravelMap = World->SpawnActor<AEITravelMap>();
    Mode->ObjectivesFrame = MakeShared<FEIFrozenFrame>();
    Mode->bObjectivesPending = true;
    const FEIFrozenFrame* Pick = Mode->ObjectivesFrame.Get();
    TestFalse(TEXT("the map was closed (Stay here): no page"), Mode->TravelObjectivesWanted(Pick));
    FEIFrozenFrame Other;
    TestFalse(TEXT("a replaced pick: no page"), Mode->TravelObjectivesWanted(&Other));
    Mode->bObjectivesPending = false;
    TestFalse(TEXT("nothing pending: no page"), Mode->TravelObjectivesWanted(Pick));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIIslandIdentityTest, "CursedLands.Campaign.Travel.IslandReturnIdentities",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIIslandIdentityTest::RunTest(const FString& Parameters)
{
    // AUD-1e4d065: an island return matched its spots by display name and order, so two same-named members could
    // swap when the party's order changed, and a pet had no spot at all. A mercenary keeps its number's spot and a
    // pet its id's.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    UEICampaignSubsystem* Campaign = Game->GetSubsystem<UEICampaignSubsystem>();
    if (!TestNotNull(TEXT("campaign"), Campaign)) return false;
    const FEIIslandReturn OldResume = Campaign->ArrivalResume;
    const bool bOldResume = Campaign->bArrivalResume;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        Campaign->ArrivalResume = OldResume;
        Campaign->bArrivalResume = bOldResume;
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
    AEIUnit* Hero = World->SpawnActor<AEIUnit>();
    AEIUnit* MercA = World->SpawnActor<AEIUnit>();
    AEIUnit* MercB = World->SpawnActor<AEIUnit>();
    AEIUnit* Pet = World->SpawnActor<AEIUnit>();
    if (!Mode || !Map || !Hero || !MercA || !MercB || !Pet) return false;
    Mode->Map = Map;
    Hero->DisplayName = TEXT("Zak");
    MercA->DisplayName = MercB->DisplayName = TEXT("Guard");
    MercA->MercNumber = 3;
    MercB->MercNumber = 5;
    Pet->bPet = true;
    Pet->PetId = FGuid::NewGuid();
    FEIIslandReturn Back;
    Back.Poses.Add({TEXT("Zak"), FVector2D(10.0, 10.0), 0.0f});
    FEIIslandPose& A = Back.Poses.Add_GetRef({TEXT("Guard"), FVector2D(20.0, 20.0), 90.0f});
    A.Merc = 3;
    FEIIslandPose& B = Back.Poses.Add_GetRef({TEXT("Guard"), FVector2D(30.0, 30.0), 180.0f});
    B.Merc = 5;
    FEIIslandPose& Animal = Back.Poses.Add_GetRef({TEXT("Wolf"), FVector2D(40.0, 40.0), 45.0f});
    Animal.Pet = Pet->PetId;
    Campaign->ArrivalResume = Back;
    Campaign->bArrivalResume = true;
    Mode->Party = {Hero, MercB, MercA};  // the mercenaries' order changed during the trip
    FVector At = FVector::ZeroVector;
    FRotator Rot;
    TestTrue(TEXT("the hero's spot"), Mode->IslandSpot(0, At, Rot) && FMath::IsNearlyEqual(At.X, 1000.0, 1.0));
    TestTrue(TEXT("merc 5 keeps its own spot"), Mode->IslandSpot(1, At, Rot) && FMath::IsNearlyEqual(At.X, 3000.0, 1.0) && FMath::IsNearlyEqual(Rot.Yaw, 180.0, 0.01));
    TestTrue(TEXT("merc 3 keeps its own spot"), Mode->IslandSpot(2, At, Rot) && FMath::IsNearlyEqual(At.X, 2000.0, 1.0));
    TestTrue(TEXT("the pet returns to its spot"), Mode->IslandPetSpot(Pet, At, Rot) && FMath::IsNearlyEqual(At.X, 4000.0, 1.0) && FMath::IsNearlyEqual(Rot.Yaw, 45.0, 0.01));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHearingFeetTest, "CursedLands.Campaign.AI.HearingAtTheFeet",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIHearingFeetTest::RunTest(const FString& Parameters)
{
    // AUD-8514dd0: hearing compared capsule centres, so on one floor a short source and a tall listener were
    // apart in height; the original compares positions on the floor. A real height difference stays.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    UEIHostilitySubsystem* Net = World->GetSubsystem<UEIHostilitySubsystem>();
    AEIUnit* Rat = World->SpawnActor<AEIUnit>();
    AEIUnit* Ogre = World->SpawnActor<AEIUnit>();
    AEIUnit* Archer = World->SpawnActor<AEIUnit>();
    if (!TestTrue(TEXT("hearing service and units"), Net && Rat && Ogre && Archer)) return false;
    Rat->GetCapsuleComponent()->SetCapsuleSize(20.0f, 30.0f);
    Ogre->GetCapsuleComponent()->SetCapsuleSize(60.0f, 150.0f);
    Archer->GetCapsuleComponent()->SetCapsuleSize(40.0f, 90.0f);
    Rat->SetActorLocation(FVector(0.0, 0.0, 30.0));       // on the floor at z 0
    Ogre->SetActorLocation(FVector(300.0, 0.0, 150.0));   // on the same floor
    Archer->SetActorLocation(FVector(0.0, 300.0, 490.0)); // on a ledge 4 m up
    for (AEIUnit* U : {Rat, Ogre, Archer})
    {
        U->HP = U->Stats.MaxHP = 10.0f;
        Net->Register(U, 0.0f);
    }
    const std::vector<ei::play::Listener> L = Net->Listeners();
    if (!TestTrue(TEXT("three listeners"), L.size() == 3 && Rat->HostilityId >= 0 && Ogre->HostilityId >= 0 && Archer->HostilityId >= 0)) return false;
    const auto& R = L[size_t(Rat->HostilityId)];
    const auto& O = L[size_t(Ogre->HostilityId)];
    const auto& A = L[size_t(Archer->HostilityId)];
    TestTrue(TEXT("one floor: the same height, whatever the capsules"), FMath::IsNearlyEqual(R.pos.z, O.pos.z, 0.01f) && FMath::IsNearlyEqual(R.pos.z, 0.0f, 0.01f));
    TestTrue(TEXT("a ledge keeps its real height"), FMath::IsNearlyEqual(A.pos.z, 4.0f, 0.01f));
    return !HasAnyErrors();
}
#endif
