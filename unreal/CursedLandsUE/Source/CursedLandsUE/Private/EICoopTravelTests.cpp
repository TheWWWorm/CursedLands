#if WITH_DEV_AUTOMATION_TESTS
#include "EICamp.h"
#include "EICoopBroadcast.h"
#include "EIPlayerSwap.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionCharacter.h"
#include "EICoopViewWire.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayGameMode.h"
#include "EICoopSessionState.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionGameplayWire.h"
#include "EICoopTestSeat.h"
#include "EICoopInternal.h"
#include "EICoopGuest.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_netstatus.h"
#include "EIGameData.h"
#include "EIFormats_arena_terrain.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIGameplaySettings.h"
#include "EILmp.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIScriptSubsystem.h"
#include "EIScript.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/ChildConnection.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

bool EICoopTestSeat::ActivateGuest(UEICoopSessionSubsystem& Session, FEICoopSessionAuthority& A,
    AEICoopSessionPlayerController* Guest)
{
    auto& Game = *A.Gameplay;
    const auto* Mode = Game.Mode.Get();
    for (auto& Peer : A.Peers)
    {
        if (Peer->Controller.Get() != Guest) continue;
        if (!Session.IsRosterAcknowledged(Guest) &&
            (!Peer->Delivery->target(A.Epoch, A.Revision) || !Session.Acknowledge(Guest, A.Epoch, A.Revision))) return false;
        const uint64 Handle = Peer->Handle.value;
        auto& Delivery = Game.Peers.FindChecked(Handle);
        auto& H = Delivery.Header;
        H.Epoch = int64(A.Epoch);
        H.Roster = int64(A.Revision);
        H.Baseline = A.NextBaseline++;
        H.Serial = Game.Serial;
        H.LocalOwner = Peer->Owner.value;
        H.Owned = Game.OwnerEntity.FindRef(H.LocalOwner);
        H.Host = Game.Host;
        H.Count = Game.EntityIds.Num();
        H.Zone = H.Map = H.Mob = Mode->CurrentZone;
        Delivery.Stage = 3;
        if (!Delivery.Permit.target(EICoopSessionWire::Header(H))
            || !Session.GameplayAcknowledge(Guest, H.Epoch, H.Baseline, H.Roster, H.Serial)
            || !Delivery.Activation.flush([] { return true; }, [] {})
            || !Game.Core->baseline_ready(Handle, A.Epoch)) return false;
        Delivery.Ready = true;
        return true;
    }
    return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopTravelRefusalTest, "CursedLands.Coop.Session.TravelRefusal",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopTravelRefusalTest::RunTest(const FString& Parameters)
{
    UGameInstance* Instance = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            Instance = Existing->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("actual native game instance"), Instance)) return false;
    auto* Session = Instance->GetSubsystem<UEICoopSessionSubsystem>();
    if (!TestTrue(TEXT("unrelated normal game has no active session"), Session && !Session->Authority)) return false;
    UWorld* OriginalWorld = Instance->GetWorld();
    UPackage* Package = OriginalWorld->GetOutermost();
    if (!TestTrue(TEXT("fixture uses an existing persistent map package"), FPackageName::DoesPackageExist(Package->GetName()))) return false;
    const bool PackageWasDirty = Package->IsDirty();
    const bool MenuWasActive = EICoopSessionIdentity::MenuSession();
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    const FName Name(*(TEXT("TravelRefusal_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, Name, Package, true, ERHIFeatureLevel::Num, &Init);
    Package->SetDirtyFlag(PackageWasDirty);
    if (!TestNotNull(TEXT("separate source world object"), World)) return false;
    ON_SCOPE_EXIT
    {
        Session->WorldTravelOverride = {};
        Session->Authority.Reset();
        EICoopSessionIdentity::SetMenuSession(MenuWasActive);
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        if (GEngine->GetWorldContextFromWorld(World)) GEngine->DestroyWorldContext(World);
        Package->SetDirtyFlag(PackageWasDirty);
        TestTrue(TEXT("actual owning game instance world preserved"), Instance->GetWorld() == OriginalWorld);
    };
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Instance);
    FURL URL(nullptr, TEXT("/Game/Maps/EIProto?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("native source GameMode installs through the world API"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Host = World->SpawnActor<APlayerController>();
    auto* Hero = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!TestTrue(TEXT("actual source game mode, host and guest actor"), Mode && Host && Hero)) return false;
    Hero->AutoPossessAI = EAutoPossessAI::Disabled;
    Hero->FinishSpawning(FTransform::Identity);
    Hero->bPlayerUnit = true;
    Hero->Stats.MaxHP = Hero->HP = 30.0f;
    Hero->TotalExperience = 500.0f;
    Hero->ExperienceDebt = 11.0f;
    Hero->Kill();
    if (!TestFalse(TEXT("guest enters the rejected departure dead"), Hero->IsAlive())) return false;

    EICoopSessionIdentity::SetMenuSession(true);
    auto State = MakeShared<FEICoopSessionAuthority>();
    Session->Authority = State;
    State->World = World;
    State->Host = Host;
    State->Started = true;
    const uint64 SourceId = EICoopWorldKey(World);
    if (!TestTrue(TEXT("loaded native source lease"), State->WorldLease.begin(SourceId + 1000, 1) &&
        State->WorldLease.adopt(1, SourceId + 1000, SourceId) && State->WorldLease.complete(SourceId))) return false;
    State->SourceWorldId = 71;
    State->WorldTransaction = 72;
    State->TargetPackage = TEXT("previous-package");
    State->WorldToken = TEXT("previous-token");
    State->WorldError = TEXT("previous-error");
    State->WorldStartDeadline = 73.0;
    State->SourceSeamlessTravel = false;
    State->bNewCampaignWorld = true;
    Mode->bUseSeamlessTravel = true;
    auto Gameplay = MakeShared<FEICoopSessionGameplayState>();
    State->Gameplay = Gameplay;
    Gameplay->Mode = Mode;
    Gameplay->Ready = true;
    Gameplay->OwnerEntity.Add(1, 2);
    Gameplay->Entities.Add(2, Hero);
    Gameplay->EntityForUnit.Add(Hero, 2);
    State->CarriedHeroes.Add(77).DisplayName = TEXT("retained character");
    State->Guests.Add(2); // an offer from another owner sharing the host purse
    auto& Guest = State->Guests.Add(1);
    Guest.bOwnPurse = true;
    Guest.Money = 201;
    Guest.Bag.Add(TEXT("guest_item"), 2);
    Guest.OpenShop = 19;
    Guest.Sequence = 8;
    State->Respawns.Add({Hero, 12.0});
    {
        auto* GS = Mode->GetGameState<AEIPlayGameState>();
        auto* Daylight = UEIDaylightSubsystem::Get(Mode);
        if (!TestTrue(TEXT("native campaign purses and camp policy"), GS && Daylight)) return false;
        TGuardValue<std::string> Village(Daylight->Zone.type, "brief");
        TGuardValue<TMap<int64, uint8>> RestoreStates(Session->PlayerStates, {});
        TGuardValue<TMap<int64, int64>> RestoreKeys(Session->SwapKeys, {});
        TGuardValue<TMap<int64, int64>> RestoreHeroes(Session->HeroEntities, {});
        TGuardValue<TArray<FEISavedParty>> RestoreParties(Mode->StoredParties, {});
        TGuardValue<FString> RestoreParty(Mode->CurrentParty, FString());
        TGuardValue<bool> RestoreSwapFlag(Mode->bPartySwapped, false);
        TGuardValue<TArray<FEISavedUnit>> RestoreRecords(Mode->SwappedRecords, {});
        TGuardValue<TMap<FString, int32>> RestoreCampaignBag(GS->Bag, {{TEXT("campaign escrow"), 2}});
        TGuardValue<int32> RestoreCampaignMoney(GS->Money, 500);
        const auto OriginalGuest = Guest;
        const auto OriginalSharedGuest = State->Guests.FindChecked(2);
        const int32 CommitsBefore = Session->SwapCommits;
        TGuardValue<int32> RestoreCommitCount(Session->SwapCommits, CommitsBefore);
        ON_SCOPE_EXIT
        {
            Guest = OriginalGuest;
            State->Guests.FindChecked(2) = OriginalSharedGuest;
            State->SwapOffers.clear();
        };
        Guest.Bag = {{TEXT("guest escrow"), 1}};
        const auto Command = [&](int64 Owner, int32 Sub, int64 Arg, const TArray<FString>& Items, int32 Money)
        {
            // No transports are required for this host-authority fixture.
            Session->PlayerStates.Add(1, uint8(ei::netstatus::State::Base));
            Session->PlayerStates.Add(2, uint8(ei::netstatus::State::Base));
            Session->SwapCommand(Owner, Sub, Arg, Items, Money);
        };
        const auto Offer = [&](const TCHAR* CampaignItem, const TCHAR* GuestItem)
        {
            Command(0, 0, 1, {}, 0);
            Command(1, 0, 0, {}, 0);
            Command(0, 2, 0, {CampaignItem}, 70);
            Command(1, 2, 0, {GuestItem}, 31);
            return ei::swap::partner(State->SwapOffers, 0) == 1
                && !GS->Bag.Contains(CampaignItem) && !Guest.Bag.Contains(GuestItem);
        };
        Command(0, 0, 1, {}, 0);
        Command(1, 0, 0, {}, 0);
        Command(0, 2, 0, {TEXT("campaign escrow"), TEXT("campaign escrow")}, 70);
        Command(1, 2, 0, {TEXT("guest escrow")}, 31);
        if (!TestTrue(TEXT("real swap commands escrow two campaign copies and a guest item"),
            ei::swap::partner(State->SwapOffers, 0) == 1
            && !GS->Bag.Contains(TEXT("campaign escrow")) && !Guest.Bag.Contains(TEXT("guest escrow")))) return false;
        auto& Alternate = Mode->StoredParties.AddDefaulted_GetRef();
        Alternate.Name = TEXT("alternate");
        Alternate.Members.AddDefaulted();
        Alternate.Money = 25;
        Alternate.Bag.Add(TEXT("replacement party item"), 1);
        if (!TestTrue(TEXT("actual script party operation switches the campaign purse"),
            Mode->SetCurrentParty(TEXT("alternate")))) return false;
        Command(0, 1, 0, {}, 0);
        const auto* Parked = Mode->StoredParties.FindByPredicate([](const FEISavedParty& Row) {return Row.Name.IsEmpty();});
        TestTrue(TEXT("withdrawal after campaign party change restores only the old party and partner"),
            State->SwapOffers.empty() && Parked && Parked->Bag.FindRef(TEXT("campaign escrow")) == 2
            && Parked->Money == 500 && !GS->Bag.Contains(TEXT("campaign escrow"))
            && GS->Bag.FindRef(TEXT("replacement party item")) == 1 && GS->Money == 25
            && Guest.Bag.FindRef(TEXT("guest escrow")) == 1 && Guest.Money == 201);

        Guest.RoleParty = TEXT("role_one");
        Guest.Bag = {{TEXT("first role item"), 1}};
        Guest.Money = 201;
        GS->Money = 500;
        if (!TestTrue(TEXT("same numeric owner makes an offer from its first role"),
            Offer(TEXT("replacement party item"), TEXT("first role item")))) return false;
        const int32 OtherRev = State->SwapOffers.at(1).rev;
        const int32 HostRev = State->SwapOffers.at(0).rev;
        Command(0, 3, OtherRev, {}, 0);
        // Preserve the parked purse exactly as SyncGuestRoles does, while
        // leaving the pair outstanding to exercise the origin resolver.
        Guest.RoleBags.Add(Guest.RoleParty, Guest.Bag);
        Guest.RoleMoney.Add(Guest.RoleParty, Guest.Money);
        Guest.RoleParty = TEXT("role_two");
        Guest.Bag = {{TEXT("new role item"), 1}};
        Guest.Money = 300;
        auto ProjectedRole = Guest.Bag;
        Session->AddSwapReturnsToBag(1, ProjectedRole);
        TestTrue(TEXT("save projection excludes a different role's escrow"), ProjectedRole.OrderIndependentCompareEqual(Guest.Bag));
        Command(1, 3, HostRev, {}, 0);
        TestTrue(TEXT("late agreement cannot transfer items or money from the replacement role"),
            State->SwapOffers.empty() && Session->SwapCommits == CommitsBefore && GS->Money == 500
            && GS->Bag.FindRef(TEXT("replacement party item")) == 1 && Guest.Money == 300
            && Guest.Bag.Num() == 1 && Guest.Bag.FindRef(TEXT("new role item")) == 1
            && Guest.RoleBags.FindRef(TEXT("role_one")).FindRef(TEXT("first role item")) == 1);

        GS->Bag.Add(TEXT("shared guest escrow"), 1);
        Command(2, 0, 1, {}, 0);
        Command(1, 0, 2, {}, 0);
        Command(2, 2, 0, {TEXT("shared guest escrow")}, 90);
        Command(1, 2, 0, {TEXT("new role item")}, 31);
        if (!TestTrue(TEXT("class-only player opens a real offer from the shared campaign purse"),
            ei::swap::partner(State->SwapOffers, 2) == 1
            && !GS->Bag.Contains(TEXT("shared guest escrow")) && !Guest.Bag.Contains(TEXT("new role item"))))
            return false;
        auto& Changed = State->Guests.FindChecked(2);
        Changed.bOwnPurse = true;
        Changed.Bag.Add(TEXT("private guest item"), 1);
        Changed.Money = 700;
        Command(2, 1, 0, {}, 0);
        TestTrue(TEXT("shared escrow returns to the campaign even after its owner acquires a private purse"),
            State->SwapOffers.empty() && GS->Bag.FindRef(TEXT("shared guest escrow")) == 1 && GS->Money == 500
            && Changed.Bag.Num() == 1 && Changed.Bag.FindRef(TEXT("private guest item")) == 1 && Changed.Money == 700
            && Guest.Bag.FindRef(TEXT("new role item")) == 1 && Guest.Money == 300);
        Command(1, 0, 2, {}, 0);
        Command(2, 0, 1, {}, 0);
        Command(1, 2, 0, {TEXT("new role item")}, 31);
        Command(2, 2, 0, {TEXT("private guest item")}, 91);
        if (!TestTrue(TEXT("two private guests have a live pair and exact escrow"),
            ei::swap::partner(State->SwapOffers, 1) == 2
            && !Guest.Bag.Contains(TEXT("new role item")) && !Changed.Bag.Contains(TEXT("private guest item"))))
            return false;
        Command(1, 3, State->SwapOffers.at(2).rev, {}, 0);
        const auto PrivatePair = State->SwapOffers;
        if (!TestTrue(TEXT("one private guest's agreement is recorded"), PrivatePair.at(1).agreed)) return false;
        if (!TestTrue(TEXT("real campaign party swap with the unrelated private pair outstanding"),
            Mode->SetCurrentParty(FString()))) return false;
        TestTrue(TEXT("private pair, agreement, revisions, escrow and money survive a campaign purse change"),
            State->SwapOffers == PrivatePair && Guest.Bag.IsEmpty() && Changed.Bag.IsEmpty()
            && Guest.Money == 300 && Changed.Money == 700);
        Command(2, 1, 0, {}, 0);
        TestTrue(TEXT("later private withdrawal returns each exact item once"),
            State->SwapOffers.empty() && Guest.Bag.FindRef(TEXT("new role item")) == 1
            && Changed.Bag.FindRef(TEXT("private guest item")) == 1);

        // AUD-b558b52: a guest offers a stack of 65 copies (refused at 64 before), sent as the guest sends it: its
        // stacks, unpacked as the host's GuestOrder does.
        Guest.Bag = {{TEXT("iron ore"), 70}};
        Command(1, 0, 2, {}, 0);
        Command(2, 0, 1, {}, 0);
        TArray<FString> Ore, Unpacked;
        for (int32 I = 0; I < 65; ++I) Ore.Add(TEXT("iron ore"));
        const TArray<FString> Wire = EIPlayerSwap::PackItems(Ore);
        TestEqual(TEXT("65 copies travel as one stack"), Wire.Num(), 1);
        if (TestTrue(TEXT("the host unpacks the stack"), EIPlayerSwap::UnpackItems(Wire, Unpacked)))
            Command(1, 2, 0, Unpacked, 0);
        TestTrue(TEXT("a 65-copy stack goes into the offer and its escrow"),
            ei::swap::partner(State->SwapOffers, 1) == 2 && State->SwapOffers.at(1).items.size() == 65
            && Guest.Bag.FindRef(TEXT("iron ore")) == 5);
        Command(1, 1, 0, {}, 0);
        TestTrue(TEXT("and every copy comes back on withdrawal"), Guest.Bag.FindRef(TEXT("iron ore")) == 70);
    }
    State->SwapOffers[0].items = {"host_item", "host_item"};
    State->SwapOffers[0].money = 100;
    State->SwapOffers[1].items = {"guest_item"};
    State->SwapOffers[2].items = {"shared_item"};
    const auto Offers = State->SwapOffers;
    UEISaveGame* Projected = NewObject<UEISaveGame>();
    Projected->Money = 301;
    Projected->Bag.Add(TEXT("host_item"), 3);
    Session->AddSwapReturnsToSave(*Projected);
    TestEqual(TEXT("host escrow projection keeps duplicate exact items"), Projected->Bag.FindRef(TEXT("host_item")), 5);
    TestEqual(TEXT("same-purse owner escrow also returns to the host"), Projected->Bag.FindRef(TEXT("shared_item")), 1);
    TestFalse(TEXT("guest's own escrow stays out of host projection"), Projected->Bag.Contains(TEXT("guest_item")));
    TestEqual(TEXT("offered money was never escrowed"), Projected->Money, 301);
    TMap<FString, int32> GuestProjected = Guest.Bag;
    Session->AddSwapReturnsToBag(1, GuestProjected);
    TestEqual(TEXT("guest projection receives only its exact escrow"), GuestProjected.FindRef(TEXT("guest_item")), 3);
    TestTrue(TEXT("projections leave the live offers intact"), State->SwapOffers == Offers);

    int32 AcceptedCalls = 0, QueueCalls = 0;
    Session->WorldTravelOverride = [&](UWorld* Source, const FString& TravelURL)
    {
        ++QueueCalls;
        TestTrue(TEXT("queue sees the same source and still-live gameplay"), Source == World && State->Gameplay == Gameplay);
        TestFalse(TEXT("queue is asked before a guest respawn"), Hero->IsAlive());
        TestEqual(TEXT("queue is asked before a guest purse change"), Guest.Money, 201);
        return false;
    };
    auto Unchanged = [&]
    {
        TestTrue(TEXT("source gameplay object and ready flag preserved"), State->Gameplay == Gameplay && Gameplay->Ready);
        TestFalse(TEXT("rejected travel leaves guest dead"), Hero->IsAlive());
        TestEqual(TEXT("rejected travel preserves guest debt"), Hero->ExperienceDebt, 11.0f);
        TestEqual(TEXT("rejected travel preserves guest money"), Guest.Money, 201);
        TestEqual(TEXT("rejected travel preserves guest items"), Guest.Bag.FindRef(TEXT("guest_item")), 2);
        TestEqual(TEXT("rejected travel preserves guest shop"), Guest.OpenShop, 19);
        TestEqual(TEXT("rejected travel preserves progress sequence"), Guest.Sequence, int64(8));
        TestTrue(TEXT("rejected travel preserves carry records"), State->CarriedHeroes.Num() == 1 && State->CarriedHeroes[77].DisplayName == TEXT("retained character"));
        TestTrue(TEXT("rejected travel preserves respawn queue"), State->Respawns.Num() == 1 && State->Respawns[0].Key.Get() == Hero && State->Respawns[0].Value == 12.0);
        TestEqual(TEXT("rejected travel sends no new progress package"), State->PackagesSent, 0);
        TestEqual(TEXT("rejected travel applies no respawn"), State->Respawned, 0);
        TestTrue(TEXT("rejected travel preserves escrow offers"), State->SwapOffers == Offers);
        TestEqual(TEXT("rejected travel invokes no accepted callback"), AcceptedCalls, 0);
    };
    FString Error;
    TestTrue(TEXT("source preflight accepts an ordinary retryable request"), Session->CanTravelWorld(Mode, Error));
    World->NextURL = TEXT("another transition");
    TestFalse(TEXT("pending NextURL is refused before the queue"), Session->TravelWorld(Mode, TEXT("EITravel=1"), Error, [&] { ++AcceptedCalls; }));
    Unchanged();
    TestEqual(TEXT("pending transition never invokes ServerTravel"), QueueCalls, 0);
    World->NextURL.Reset();
    auto* Context = GEngine->GetWorldContextFromWorld(World);
    Context->TravelURL = TEXT("another queued OpenLevel");
    TestFalse(TEXT("queued OpenLevel is refused before the queue"), Session->TravelWorld(Mode, TEXT("EITravel=1"), Error));
    Unchanged();
    Context->TravelURL.Reset();
    const auto LoadedLease = State->WorldLease;
    State->WorldLease.beginTravel(SourceId, 88);
    TestFalse(TEXT("already-loading lease is refused"), Session->CanTravelWorld(Mode, Error));
    State->WorldLease = LoadedLease;
    AddExpectedError(TEXT("Contains illegal character"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("native CanServerTravel refusal precedes mutation"), Session->TravelWorld(Mode, TEXT("invalid=%"), Error, [&] { ++AcceptedCalls; }));
    Unchanged();
    TestEqual(TEXT("URL refusal never reaches ServerTravel"), QueueCalls, 0);
    UWorld* MissingPackage = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("source without a persistent package"), MissingPackage)) return false;
    ON_SCOPE_EXIT
    {
        if (GEngine->GetWorldContextFromWorld(MissingPackage)) GEngine->DestroyWorldContext(MissingPackage);
        MissingPackage->DestroyWorld(false);
    };
    MissingPackage->SetGameInstance(Instance);
    auto* MissingMode = MissingPackage->SpawnActor<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("mode in the unregistered world"), MissingMode)) return false;
    State->World = MissingPackage;
    TestFalse(TEXT("an unregistered world is refused without querying seamless travel"), Session->TravelWorld(MissingMode, TEXT("EITravel=1"), Error));
    TestTrue(TEXT("missing world context reports the unavailable source"), Error.Contains(TEXT("lease is unavailable")));
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(MissingPackage);
    TestFalse(TEXT("missing persistent package is refused before the queue"), Session->TravelWorld(MissingMode, TEXT("EITravel=1"), Error));
    TestTrue(TEXT("package failure identifies the unusable source package"), Error.Contains(TEXT("persistent UE map package")));
    State->World = World;
    Unchanged();
    TestFalse(TEXT("injected final queue refusal is reported"), Session->TravelWorld(Mode, TEXT("EITravel=1"), Error, [&] { ++AcceptedCalls; }));
    Unchanged();
    TestEqual(TEXT("queue boundary exercised once"), QueueCalls, 1);
    TestTrue(TEXT("failed queue restores the loaded source lease"), State->WorldLease.phase() == ei::coopworld::Phase::Loaded && State->Started);
    TestTrue(TEXT("failed queue restores native seamless preference"), Mode->bUseSeamlessTravel);
    TestTrue(TEXT("failed queue restores source transaction metadata"), State->SourceWorldId == 71 && State->WorldTransaction == 72 &&
        State->TargetPackage == TEXT("previous-package") && State->WorldToken == TEXT("previous-token") &&
        State->WorldError == TEXT("previous-error") && State->WorldStartDeadline == 73.0 &&
        !State->SourceSeamlessTravel && State->bNewCampaignWorld);
    TestTrue(TEXT("failed queue can be retried without restarting the session"), Session->CanTravelWorld(Mode, Error));

    auto* GS = Mode->GetGameState<AEIPlayGameState>();
    auto* Daylight = UEIDaylightSubsystem::Get(Mode);
    if (!TestTrue(TEXT("lifecycle fixture has a campaign purse and zone"), GS && Daylight)) return false;
    TGuardValue<std::string> ZoneType(Daylight->Zone.type, "brief");
    TGuardValue<TMap<int64, uint8>> RestoreStates(Session->PlayerStates, {});
    TGuardValue<TMap<int64, int64>> RestoreKeys(Session->SwapKeys, {});
    TGuardValue<TMap<int64, int64>> RestoreHeroes(Session->HeroEntities, {});
    TGuardValue<double> RestoreStatusTime(Session->NextStatus, 0.0);
    FEICoopManifest Manifest;
    Manifest.Protocol = 4;
    Manifest.Campaign = TEXT("cursed_lands");
    Manifest.Content = TEXT("swap-lifecycle-fixture");
    Manifest.Rules = TEXT("swap-lifecycle-fixture");
    ei::cooprost::Document Roster;
    Roster.characters.push_back({ei::cooprost::Host, {"Host", "host", "host"}, "Hero", true});
    for (int64 Owner = 1; Owner <= 4; ++Owner)
    {
        const auto TraderName = "trader" + std::to_string(Owner);
        Roster.characters.push_back({ei::cooprost::Owner{Owner}, {TraderName, TraderName, TraderName}, "Mercenary", true});
    }
    const auto Admit = [&](FEICoopSessionAuthority& A, int64 Owner, uint64 Handle, AEICoopSessionPlayerController* Controller)
    {
        const auto TraderName = "trader" + std::to_string(Owner);
        const auto Joined = A.Roster->admit(ei::cooprost::Connection{Handle}, A.Roster->plan({TraderName, TraderName, TraderName}));
        if (Joined.status != ei::cooprost::Admission::Accepted || Joined.owner.value != Owner) return false;
        auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
        Peer->Handle = ei::cooprost::Connection{Handle};
        Peer->Owner = Joined.owner;
        Peer->Controller = Controller;
        Peer->Admitted = true;
        Peer->Delivery = MakeUnique<ei::coopv4::PeerFence>(Peer->Handle);
        A.Peers.Add(MoveTemp(Peer));
        return true;
    };
    const auto StartSession = [&]()
    {
        if (!Session->ConfigureServer(World, Manifest, Roster, 6, Error)) return false;
        auto& A = *Session->Authority;
        A.Host = Host;
        A.Gameplay = MakeShared<FEICoopSessionGameplayState>();
        A.Gameplay->Mode = Mode;
        A.Gameplay->Ready = true;
        A.Gameplay->Core = MakeUnique<ei::coop::Authority>(EICoopBridge::Portable(Manifest));
        return A.WorldLease.begin(SourceId + 1000, 1) && A.WorldLease.adopt(1, SourceId + 1000, SourceId)
            && A.WorldLease.complete(SourceId)
            && A.Gameplay->Core->begin_world(A.Epoch, "fixture", {0, 0, 100, 100});
    };
    const auto FillPurses = [&](FEICoopSessionAuthority& A)
    {
        GS->Bag = {{TEXT("host trade item"), 2}};
        GS->Money = 600;
        for (int64 Owner = 1; Owner <= 4; ++Owner)
        {
            auto& Purse = A.Guests.Add(Owner);
            Purse.bOwnPurse = true;
            Purse.Money = 100 + int32(Owner);
            Purse.Bag.Add(FString::Printf(TEXT("guest trade item %lld"), Owner), 1);
        }
    };
    const auto Swap = [&](int64 Owner, int32 Sub, int64 Arg, const TArray<FString>& Items, int32 Money)
    {
        for (int64 Seat = 1; Seat <= 4; ++Seat) Session->PlayerStates.Add(Seat, uint8(ei::netstatus::State::Base));
        Session->SwapCommand(Owner, Sub, Arg, Items, Money);
    };
    const auto OpenPair = [&](int64 First, int64 Second, const TCHAR* FirstItem, const TCHAR* SecondItem)
    {
        Swap(First, 0, Second, {}, 0);
        Swap(Second, 0, First, {}, 0);
        Swap(First, 2, 0, {FirstItem}, 21);
        Swap(Second, 2, 0, {SecondItem}, 12);
        return ei::swap::partner(Session->Authority->SwapOffers, First) == Second
            && Session->Authority->SwapOffers.at(First).items.size() == 1 && Session->Authority->SwapOffers.at(Second).items.size() == 1;
    };
    Session->Authority.Reset();
    enum class EPeerExit { Logout, Expiry, FailedTransfer };
    for (const auto Exit : {EPeerExit::Logout, EPeerExit::Expiry, EPeerExit::FailedTransfer})
    {
        if (!TestTrue(TEXT("native lifecycle host authority configures"), StartSession())) return false;
        auto& A = *Session->Authority;
        auto* Departing = World->SpawnActor<AEICoopSessionPlayerController>();
        auto* Returning = World->SpawnActor<AEICoopSessionPlayerController>();
        if (!TestTrue(TEXT("reserved owner joins on a native roster connection"), Departing && Returning
            && Admit(A, 1, 10, Exit == EPeerExit::Logout ? Departing : nullptr))) return false;
        auto& Game = *A.Gameplay;
        const auto CoreManifest = EICoopBridge::Portable(Manifest);
        if (!TestTrue(TEXT("departing owner also occupies a native gameplay slot"), Game.Core->admit(10, 1, CoreManifest))) return false;
        Game.Peers.Add(10);
        Game.PendingReceipts.Add(10);
        Game.CoreAdmitted.Add(10);
        Game.OwnerEntity.Add(1, 2);
        Game.Entities.Add(2, Hero);
        FillPurses(A);
        Session->SetTrading(1, true);  // PAR-62a3932: the departing guest has a trader open
        if (!TestTrue(TEXT("native swap commands reserve both sides and the unrelated pair"),
            OpenPair(0, 1, TEXT("host trade item"), TEXT("guest trade item 1"))
            && OpenPair(2, 3, TEXT("guest trade item 2"), TEXT("guest trade item 3")))) return false;
        Swap(4, 0, 1, {}, 0);
        const auto UnrelatedLeft = A.SwapOffers.at(2);
        const auto UnrelatedRight = A.SwapOffers.at(3);
        A.Gameplay->Ready = false;
        if (Exit == EPeerExit::Logout) Session->Disconnect(Departing);
        else if (Exit == EPeerExit::Expiry) Session->ServiceLobby(World);
        else
        {
            auto* Transport = NewObject<UChildConnection>();
            A.Peers[0]->Transport = Transport;
            auto& Transfer = A.Transfers.Add(17);
            Transfer.Connection = 10;
            Transfer.Epoch = A.Epoch;
            Transfer.Transport = Transport;
            Session->ServiceLobby(World);
            TestTrue(TEXT("controller sweep preserves a matching live handover ticket and its offers"),
                A.Peers.Num() == 1 && ei::swap::partner(A.SwapOffers, 0) == 1);
            if (!A.Peers.IsEmpty()) A.Peers[0]->Transport.Reset();
            TestFalse(TEXT("replacement without the captured transport fails"), Session->RestoreTravelController(17, Returning));
        }
        TestEqual(TEXT("disconnect removes the old roster peer"), A.Peers.Num(), 0);
        TestFalse(TEXT("PAR-62a3932: the departed guest no longer counts as trading (before: at camp until it traded again)"),
            A.Guests.FindChecked(1).bTrading);
        TestFalse(TEXT("AUD-bf4c5be: the departed guest is credited no more story (before: still active)"), A.Guests.FindChecked(1).Joiner.active);
        TestTrue(TEXT("departure retires the old gameplay connection and keeps its fallen hero as the only record"),
            !Game.Peers.Contains(10) && !Game.PendingReceipts.Contains(10) && !Game.CoreAdmitted.Contains(10)
            && !A.CarriedHeroes.Contains(1) && Game.Entities.FindRef(Game.OwnerEntity.FindRef(1)).Get() == Hero);
        if (!TestTrue(TEXT("same owner rejoins on a new roster and gameplay handle before status polls"),
            Admit(A, 1, 11, Returning) && Game.Core->admit(11, 1, CoreManifest))) return false;
        TestTrue(TEXT("peer loss refunds both directions despite quick readmission"),
            !A.SwapOffers.contains(0) && !A.SwapOffers.contains(1) && !A.SwapOffers.contains(4)
            && GS->Bag.FindRef(TEXT("host trade item")) == 2 && A.Guests[1].Bag.FindRef(TEXT("guest trade item 1")) == 1
            && GS->Money == 600 && A.Guests[1].Money == 101);
        TestTrue(TEXT("departing owner's trade cleanup leaves the other pair intact"),
            ei::swap::find(A.SwapOffers, 2) && A.SwapOffers.at(2) == UnrelatedLeft
            && ei::swap::find(A.SwapOffers, 3) && A.SwapOffers.at(3) == UnrelatedRight
            && A.Guests[2].Bag.IsEmpty() && A.Guests[3].Bag.IsEmpty());
        A.Gameplay->Ready = true;
        Session->CancelSwaps();
        Session->Disconnect(Host);
    }

    for (const bool bReleaseWorld : {false, true})
    {
        if (!TestTrue(TEXT("new fixture session starts for teardown"), StartSession())) return false;
        const auto Old = Session->Authority;
        FillPurses(*Old);
        if (!TestTrue(TEXT("old authority escrows both sides"),
            OpenPair(0, 1, TEXT("host trade item"), TEXT("guest trade item 1"))
            && OpenPair(2, 3, TEXT("guest trade item 2"), TEXT("guest trade item 3")))) return false;
        const auto OpenOffers = Old->SwapOffers;
        if (!TestTrue(TEXT("accepted source lease enters its handover"), Old->WorldLease.beginTravel(SourceId, 2))) return false;
        Session->ReleaseWorld(World);
        TestTrue(TEXT("source release during accepted handover preserves authority and offers"),
            Session->Authority == Old && Old->SwapOffers == OpenOffers && GS->Bag.FindRef(TEXT("host trade item")) == 1);
        if (!TestTrue(TEXT("source can return to its loaded lease"), Old->WorldLease.abort(true))) return false;
        // The release branch also has an offer whose source has disappeared.
        if (bReleaseWorld) Old->Guests.Remove(2);
        Old->Gameplay->Ready = false;
        if (bReleaseWorld) Session->ReleaseWorld(World);
        else Session->Disconnect(Host);
        Session->ReleaseWorld(World);
        Session->Disconnect(Host);
        TestTrue(TEXT("teardown retires old offers once"), !Session->Authority && !Session->HostSwapOffers() && Old->SwapOffers.empty());
        TestTrue(TEXT("teardown refunds exact items to each resolvable old pair without waiting for gameplay"),
            GS->Bag.FindRef(TEXT("host trade item")) == 2 && Old->Guests[1].Bag.FindRef(TEXT("guest trade item 1")) == 1
            && GS->Money == 600 && Old->Guests[1].Money == 101);
        if (!bReleaseWorld)
            TestTrue(TEXT("second pair is also refunded exactly once on host logout"),
                Old->Guests[2].Bag.FindRef(TEXT("guest trade item 2")) == 1 && Old->Guests[3].Bag.FindRef(TEXT("guest trade item 3")) == 1);
        else
            TestEqual(TEXT("one missing source does not strand the surviving partner's item"),
                Old->Guests[3].Bag.FindRef(TEXT("guest trade item 3")), 1);
        TestEqual(TEXT("only unavailable source escrow stays with the retired authority"), Old->SwapRefunds.Num(), bReleaseWorld ? 1 : 0);

        if (!TestTrue(TEXT("new authority configures in the same game instance"), StartSession())) return false;
        auto& Next = *Session->Authority;
        FillPurses(Next);
        GS->Bag = {{TEXT("replacement host item"), 1}};
        GS->Money = 99;
        auto& NextGuest = Next.Guests.FindChecked(1);
        NextGuest.Bag = {{TEXT("replacement guest item"), 1}};
        NextGuest.Money = 50;
        auto* Save = NewObject<UEISaveGame>();
        Save->CurrentParty = Mode->CurrentParty;
        Save->Bag = GS->Bag;
        auto GuestBag = NextGuest.Bag;
        Session->AddSwapReturnsToSave(*Save);
        Session->AddSwapReturnsToBag(1, GuestBag);
        TestTrue(TEXT("fresh authority cannot project a prior session's escrow into matching numeric owners"),
            Next.SwapOffers.empty() && Next.SwapRefunds.IsEmpty() && Save->Bag.OrderIndependentCompareEqual(GS->Bag)
            && GuestBag.OrderIndependentCompareEqual(NextGuest.Bag));
        Session->CancelSwaps();
        TestTrue(TEXT("fresh authority cannot refund prior session items into its live purses"),
            GS->Bag.Num() == 1 && GS->Bag.FindRef(TEXT("replacement host item")) == 1 && GS->Money == 99
            && NextGuest.Bag.Num() == 1 && NextGuest.Bag.FindRef(TEXT("replacement guest item")) == 1 && NextGuest.Money == 50);
        Session->Disconnect(Host);
    }

    if (!TestTrue(TEXT("native missing game-state refund fixture starts"), StartSession())) return false;
    const auto MissingState = Session->Authority;
    FillPurses(*MissingState);
    if (!TestTrue(TEXT("real swap holds a campaign item before game-state loss"),
        OpenPair(0, 1, TEXT("host trade item"), TEXT("guest trade item 1")))) return false;
    TestNull(TEXT("fixture mode has no active game state"), MissingMode->GetGameState<AEIPlayGameState>());
    MissingState->Gameplay->Mode = MissingMode;
    MissingState->Gameplay->Ready = false;
    Session->PrepareHostLeave(World);
    TestTrue(TEXT("missing active game state quarantines the campaign refund and returns the guest item"),
        MissingState->SwapOffers.empty() && MissingState->SwapRefunds.Num() == 1 && MissingState->CampaignBag.IsEmpty()
        && MissingState->Guests[1].Bag.FindRef(TEXT("guest trade item 1")) == 1);
    MissingState->Gameplay->Mode = Mode;
    Session->PrepareHostLeave(World);
    Session->PrepareHostLeave(World);
    TestTrue(TEXT("restored game state receives the original item exactly once"),
        GS->Bag.FindRef(TEXT("host trade item")) == 2 && MissingState->SwapRefunds.IsEmpty());
    Session->Disconnect(Host);

    Daylight->Zone.type = "zone";
    TGuardValue<FString> RejoinZone(Mode->CurrentZone, TEXT("gz1g"));
    TGuardValue<FString> RejoinParty(Mode->CurrentParty, FString());
    TGuardValue<TArray<TObjectPtr<AEIUnit>>> RejoinRoster(Mode->Party, {});
    const auto SpawnHero = [&](const FVector& At)
    {
        const FTransform Pose(FRotator(0.0, 45.0, 0.0), At);
        auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Pose, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (Unit)
        {
            Unit->AutoPossessAI = EAutoPossessAI::Disabled;
            Unit->bPlayerUnit = true;
            Unit->Prototype = TEXT("Human Hero");
            Unit->Stats.MaxHP = Unit->HP = 100.0f;
            Unit->FinishSpawning(Pose);
        }
        return Unit;
    };
    AEIUnit* Leader = SpawnHero(FVector(0.0, 0.0, 200.0));
    auto* LeaderAI = World->SpawnActor<AEIUnitAI>();
    auto* Spells = UEISpellSubsystem::Get(World);
    auto* Data = UEIGameDataSubsystem::Get(World);
    const auto* Db = UEIGameDataSubsystem::Db(World);
    if (!TestTrue(TEXT("native rejoin has a living campaign leader and spell subsystem"), Leader && LeaderAI && Spells)) return false;
    LeaderAI->Possess(Leader);
    Mode->Party.Add(Leader);
    const bool bStock = Db && ei::spells::parse(*Db, "arrow").proto;
    if (!bStock) AddWarning(TEXT("Stock game data is needed for the in-flight spell and role replacement checks (-EIRoot)."));

    enum class ERejoinCase { Living, Fallen, RoleRefusal };
    double RejoinLane = 10000.0;
    for (const auto Case : {ERejoinCase::Living, ERejoinCase::Fallen, ERejoinCase::RoleRefusal})
    {
        if (Case == ERejoinCase::RoleRefusal && !bStock) continue;
        const bool bFallen = Case == ERejoinCase::Fallen;
        AEIUnit* Retained = SpawnHero(FVector(1200.0, RejoinLane, 200.0));
        RejoinLane += 10000.0;
        auto* Departing = World->SpawnActor<AEICoopSessionPlayerController>();
        auto* Returning = World->SpawnActor<AEICoopSessionPlayerController>();
        if (!TestTrue(TEXT("same-zone fixture actors"), Retained && Departing && Returning)) return false;
        auto* RetainedAI = World->SpawnActor<AEIUnitAI>();
        if (!TestNotNull(TEXT("retained guest has a native movement controller"), RetainedAI)) return false;
        RetainedAI->Possess(Retained);
        FEISavedUnit LastAlive;
        EICoopSessionCharacter::Snapshot(*Retained, LastAlive);
        // Progress made after its deployment record: the actor alone holds it (CL-36).
        Retained->TotalExperience = LastAlive.TotalExperience + 250.0f;
        Retained->Experience = LastAlive.Experience + 250.0f;
        if (bFallen) Retained->Kill();
        if (!TestTrue(TEXT("same-zone rejoin begins in the existing loaded world"), StartSession())) return false;
        auto& A = *Session->Authority;
        auto& Game = *A.Gameplay;
        A.ZoneNow = Mode->CurrentZone;
        const auto CoreManifest = EICoopBridge::Portable(Manifest);
        if (!TestTrue(TEXT("old connection owns a registered campaign guest"),
            Admit(A, 1, 10, Departing) && Game.Core->admit(10, 1, CoreManifest))) return false;
        Game.CoreAdmitted.Add(10);
        Game.Peers.Add(10);
        Game.Host = 1;
        Game.NextEntity = 3;
        Game.OwnerEntity.Add(0, 1);
        Game.OwnerEntity.Add(1, 2);
        Game.Entities.Add(1, Leader);
        Game.Entities.Add(2, Retained);
        Game.EntityForUnit.Add(Leader, 1);
        Game.EntityForUnit.Add(Retained, 2);
        Game.EntityIds = {1, 2};
        Game.Core->grant(1, 0);
        Game.Core->grant(2, 1);
        Game.CreatedOwners.Add(1);
        auto& Purse = A.Guests.Add(1);
        Purse.Name = TEXT("rejoiner");
        Purse.bOwnPurse = true;
        Purse.Money = 321;
        Purse.Bag.Add(TEXT("retained guest item"), 2);
        const double RiseAt = FPlatformTime::Seconds() + 30.0;
        if (bFallen) A.Respawns.Add({Retained, RiseAt});

        if (!bFallen)
        {
            RetainedAI->SetDirectControlled(true);
            Retained->DirectSteer = FVector2D(1.0f, 0.0f);
            Retained->DirectSteerUntil = World->GetRealTimeSeconds() + 0.5;
        }
        Session->Disconnect(Departing);
        if (!TestTrue(TEXT("disconnect releases the old handle and keeps the orphan as the hero's only record"),
            !Game.CoreAdmitted.Contains(10) && !Game.Peers.Contains(10) && !A.CarriedHeroes.Contains(1)
            && Game.Entities.FindRef(2).Get() == Retained)) return false;
        if (!bFallen)
            TestTrue(TEXT("an orphan stops using its departed player's steering"),
                !RetainedAI->bDirectControlled && Retained->DirectSteer.IsNearlyZero() && Retained->DirectSteerUntil < 0.0);
        FEISavedUnit AtDisconnect;
        EICoopSessionCharacter::Snapshot(*Retained, AtDisconnect);
        {
            // The absent player's save row is its orphan, fallen or not, with what it gained since deploying.
            auto* Save = NewObject<UEISaveGame>();
            ei::spells::Buff Magic;
            Magic.ticks = 500;
            if (!bFallen) Retained->Buffs["strength"] = Magic;
            Session->SaveGuestCheckpoints(*Save);
            Retained->Buffs.erase("strength");
            const auto* Row = Save->CoopGuests.FindByPredicate([](const FEISavedCoopGuest& R) {return R.Name == TEXT("rejoiner");});
            if (!bFallen) TestTrue(TEXT("a save keeps the magic on a guest's hero as on the host's (CL-973)"), Row && Row->Hero.Effects.Num() == 1);
            TestTrue(TEXT("the absent player's save row comes from its orphan actor"),
                Row && Row->bHero && Row->Hero.bDead == bFallen && Row->Hero.TotalExperience == AtDisconnect.TotalExperience
                && Row->Hero.TotalExperience > LastAlive.TotalExperience);
        }
        const FTransform BeforeRejoin = Retained->GetActorTransform();
        if (!bFallen)
        {
            Retained->HP = 61.0f;
            Retained->GrantStr = 6;
        }
        const int32 BeforeMissiles = Spells->MissilesInFlight();
        const int32 BeforeHits = Spells->MissileHits;
        const bool bSpell = Case == ERejoinCase::Living && bStock;
        if (bSpell)
        {
            const FVector At = Retained->LogicLocation();
            Spells->CastFrom(TEXT("arrow"), At - FVector(400.0, 0.0, 0.0), Retained, At);
            if (!TestEqual(TEXT("an actual homing spell is in flight toward the orphan before rejoin"),
                Spells->MissilesInFlight(), BeforeMissiles + 1)) return false;
        }

        auto* Transport = NewObject<UChildConnection>();
        Returning->SetPlayer(Transport);
        ON_SCOPE_EXIT
        {
            Returning->Player = nullptr;
            Transport->PlayerController = nullptr;
            Transport->OwningActor = nullptr;
            Session->Disconnect(Host);
        };
        if (!TestTrue(TEXT("same owner rejoins on an authenticated new handle"),
            Returning->GetNetConnection() == Transport && Admit(A, 1, 11, Returning))) return false;
        auto& NewPeer = *A.Peers.Last();
        NewPeer.Transport = Transport;
        NewPeer.CharacterPrototype = TEXT("Human Hero");
        if (!TestTrue(TEXT("real roster fence opens gameplay admission"),
            NewPeer.Delivery->target(A.Epoch, A.Revision) && Session->Acknowledge(Returning, A.Epoch, A.Revision)
            && Session->IsRosterAcknowledged(Returning))) return false;
        const auto KeepsActor = [&]
        {
            return IsValid(Retained) && !Retained->IsActorBeingDestroyed() && Game.OwnerEntity.FindRef(1) == 2
                && Game.Entities.FindRef(2).Get() == Retained && Game.EntityForUnit.FindRef(Retained) == 2
                && Game.EntityIds.Num() == 2 && Game.EntityIds.Contains(2) && Game.NextEntity == 3
                && Retained->GetActorTransform().Equals(BeforeRejoin);
        };
        if (Case == ERejoinCase::RoleRefusal)
        {
            const FString Role = Data->CampaignId() == TEXT("lost_in_astral") ? TEXT("Shaina") : TEXT("HeroAlone");
            Mode->CurrentParty = Role;
            Session->SyncGuestRoles(*Mode);
            FString RoleError;
            TestFalse(TEXT("a mismatched role cannot attach before its replacement can deploy"),
                Session->PrepareGameplayPeer(Returning, RoleError));
            TestTrue(TEXT("failed role replacement preserves the old actor, the hero's one record"),
                KeepsActor() && !A.CarriedHeroes.Contains(1)
                && Retained->TotalExperience == AtDisconnect.TotalExperience && Retained->HP == 61.0f);
            const auto& KeptPurse = A.Guests.FindChecked(1);
            TestTrue(TEXT("failed role replacement leaves its campaign purse and role intact"),
                KeptPurse.RoleParty.IsEmpty() && KeptPurse.bOwnPurse && KeptPurse.Money == 321
                && KeptPurse.Bag.FindRef(TEXT("retained guest item")) == 2);
            Mode->CurrentParty.Reset();
        }
        FString RejoinError;
        TestTrue(TEXT("same-world rejoin attaches without requiring a fresh navigation placement"),
            Session->PrepareGameplayPeer(Returning, RejoinError));
        TestTrue(TEXT("reattachment keeps the entity ID, actor and field pose"), KeepsActor());
        TestTrue(TEXT("returning connection gets a new gameplay delivery"),
            Game.Peers.Contains(11) && Game.CoreAdmitted.Contains(11) && !Game.CoreAdmitted.Contains(10)
            && Game.Core->currentPeer(11, 1) && !Game.Core->currentPeer(10, 1));
        if (bFallen)
            TestTrue(TEXT("rejoin keeps the same fallen actor and its scheduled respawn"),
                KeepsActor() && !Retained->IsAlive() && A.Respawns.Num() == 1
                && A.Respawns[0].Key.Get() == Retained && A.Respawns[0].Value == RiseAt);
        else
            TestTrue(TEXT("reattachment keeps the live health and grant updated after disconnect"),
                KeepsActor() && Retained->HP == 61.0f && Retained->GrantStr == 6);
        if (bSpell)
        {
            for (int32 Tick = 0; Tick < 12; ++Tick) Spells->Tick(ei::play::LogicTick);
            TestEqual(TEXT("the existing homing spell lands on its original target"), Spells->MissileHits, BeforeHits + 1);
            TestTrue(TEXT("the reclaimed hero takes damage from the incoming spell"), KeepsActor() && Retained->HP < 61.0f);
        }
    }
    {
        // CL-36 (session.gd _enter_zone, controller >= 0): at an accepted trip only a connected player's fallen hero
        // is raised and pays its toll. An orphan, whose player is away, pays nothing and travels as it lies.
        TGuardValue<bool> TripGameOver(Mode->bGameOver, false);
        AEIUnit* Present = SpawnHero(FVector(1200.0, RejoinLane, 200.0));
        AEIUnit* Away = SpawnHero(FVector(1400.0, RejoinLane, 200.0));
        RejoinLane += 10000.0;
        auto* Endpoint = World->SpawnActor<AEICoopSessionPlayerController>();
        if (!TestTrue(TEXT("trip fixture actors and session"), Present && Away && Endpoint && StartSession())) return false;
        ON_SCOPE_EXIT
        {
            Session->Disconnect(Host);
            Present->Destroy();
            Away->Destroy();
        };
        auto& A = *Session->Authority;
        auto& Game = *A.Gameplay;
        if (!TestTrue(TEXT("the present player is admitted"), Admit(A, 1, 10, Endpoint))) return false;
        Game.OwnerEntity.Add(0, 1);
        Game.Entities.Add(1, Leader);
        Game.EntityForUnit.Add(Leader, 1);
        Game.OwnerEntity.Add(1, 2);
        Game.Entities.Add(2, Present);
        Game.EntityForUnit.Add(Present, 2);
        Game.OwnerEntity.Add(2, 3);
        Game.Entities.Add(3, Away);
        Game.EntityForUnit.Add(Away, 3);
        for (const int64 Owner : {int64(1), int64(2)})
        {
            auto& Purse = A.Guests.Add(Owner);
            Purse.bOwnPurse = true;
            Purse.Money = 1000;
        }
        // A fallen hero of the host's own party, beside them: one rule decides who rises, for host and guests.
        AEIUnit* HostFallen = SpawnHero(FVector(1600.0, RejoinLane, 200.0));
        if (!TestNotNull(TEXT("the host's fallen hero"), HostFallen)) return false;
        ON_SCOPE_EXIT { HostFallen->Destroy(); };
        for (AEIUnit* U : {Present, Away, HostFallen})
        {
            U->TotalExperience = 400.0f;
            U->ExperienceDebt = 0.0f;
            U->Kill();
        }
        TestTrue(TEXT("the host's fallen hero rises for a trip"), Session->RisesForTrip(*HostFallen));
        TestTrue(TEXT("a connected guest's fallen hero rises for a trip"), Session->RisesForTrip(*Present));
        TestFalse(TEXT("an orphan does not rise for a trip"), Session->RisesForTrip(*Away));
        HostFallen->MercNumber = 0;
        TestFalse(TEXT("a fallen mercenary does not rise for a trip"), Session->RisesForTrip(*HostFallen));
        HostFallen->MercNumber = -1;
        {
            // GH-314 (owner, Q-85): with the revive option on, an ordinary whole-party trip waits while a player's hero
            // lies fallen (one rule, FallenHoldsTrip, for the host's party and the guests'); the host's exit does not
            // lead. Before: the trip went and raised the fallen with a toll, the revival the report names.
            const FString Line = FCommandLine::Get();
            ON_SCOPE_EXIT { FCommandLine::Set(*Line); };
            ei::daylight::Zone Exits;
            Exits.exits.emplace_back();
            Exits.exits[0].to = "gz1h";
            const TArray<const AEIUnit*> HostHeroes = {Leader};
            FCommandLine::Set(*(Line + TEXT(" -EIRevive=1")));
            TestTrue(TEXT("revive on: a connected guest's fallen hero holds the trip"), Session->FallenHoldsTrip(*Mode) == Present);
            TestTrue(TEXT("revive on: the host's exit does not lead"),
                EILmp::TripHeldByFallen(*Mode, false) && !EILmp::LeaveExitAllowed(*Mode, Exits, 0, 0, HostHeroes));
            Game.OwnerEntity.Remove(1);
            TestNull(TEXT("an orphan alone does not hold the trip"), Session->FallenHoldsTrip(*Mode));
            Mode->Party.Add(HostFallen);
            TestTrue(TEXT("the host's own fallen hero holds it too"), Session->FallenHoldsTrip(*Mode) == HostFallen);
            Mode->Party.Remove(HostFallen);
            Game.OwnerEntity.Add(1, 2);
            // Off, a fallen hero rises after 5 s anyway: the trip goes and raises it, as before.
            FCommandLine::Set(*(Line + TEXT(" -EIRevive=0")));
            TestNull(TEXT("revive off: nothing holds the trip"), Session->FallenHoldsTrip(*Mode));
            TestTrue(TEXT("revive off: the host's exit leads as before"), EILmp::LeaveExitAllowed(*Mode, Exits, 0, 0, HostHeroes));
        }
        // The host's departure charges its travel snapshot (ProjectHostRespawn); a guest pays from its purse.
        auto* Departure = NewObject<UEISaveGame>();
        Departure->Money = 1000;
        Departure->Party.AddDefaulted();
        Session->ProjectHostRespawn(*HostFallen, *Departure, 0);
        // CL-155: the magic of a hero whose player is not back yet stays in the zone left, as every hero's.
        FEISavedUnit Enchanted;
        Enchanted.MaxHP = 150.0f;
        FEISavedEffect Strong;
        Strong.Name = TEXT("strength");
        Strong.Ticks = 500;
        Strong.HpMul = 1.5f;
        Enchanted.Effects.Add(Strong);
        A.SavedGuests.Add(TEXT("not back yet")).Hero = Enchanted;
        A.CheckpointBodies.Add(77, Enchanted);
        Session->CarryGuestHeroes(*Mode);
        const FEISavedUnit StillAway = A.SavedGuests.FindAndRemoveChecked(TEXT("not back yet")).Hero, Body = A.CheckpointBodies.FindAndRemoveChecked(77);
        TestTrue(TEXT("a trip drops the magic of the heroes not back yet, with its share of the maximum"),
            StillAway.Effects.IsEmpty() && Body.Effects.IsEmpty() && FMath::IsNearlyEqual(StillAway.MaxHP, 100.0f, .01f) && FMath::IsNearlyEqual(Body.MaxHP, 100.0f, .01f));
        TestEqual(TEXT("the host's and the guest's fallen heroes pay the same money"), 1000 - Departure->Money, 1000 - A.Guests[1].Money);
        TestEqual(TEXT("the host's and the guest's fallen heroes take the same experience debt"),
            Departure->Party[0].ExperienceDebt, Present->ExperienceDebt);
        TestTrue(TEXT("the host's departure record rises"), !Departure->Party[0].bDead && Departure->Party[0].HP > 0.0f);
        TestTrue(TEXT("a connected player's fallen hero rises for the trip and pays its toll"),
            Present->IsAlive() && A.Respawned == 1 && (A.Guests[1].Money < 1000 || Present->ExperienceDebt > 0.0f));
        TestTrue(TEXT("an orphan travels as it lies and pays nothing"),
            !Away->IsAlive() && A.Guests[2].Money == 1000 && Away->ExperienceDebt == 0.0f
            && A.CarriedHeroes.Contains(2) && A.CarriedHeroes[2].bDead);
        TestTrue(TEXT("the risen hero is carried from its actor"), A.CarriedHeroes.Contains(1) && !A.CarriedHeroes[1].bDead);
    }
    if (bStock && Data)
    {
        const FString CommandLine = FCommandLine::Get();
        ON_SCOPE_EXIT { FCommandLine::Set(*CommandLine); };
        TGuardValue<TObjectPtr<AEIMapActor>> RestoreMap(Mode->Map, World->SpawnActor<AEIMapActor>());
        auto* Grid = UEIGridNav::Get(World);
        ei::Bytes Header(38, 0);
        const auto Write = [&](int32 At, uint32 Value)
        {
            for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (I * 8));
        };
        Write(0, ei::Terrain::MP_MAGIC);
        Write(8, 2);
        Write(12, 2);
        Write(16, 2);
        Write(20, 256);
        Write(28, 64);
        auto Flat = ei::arena::courtyardHeader(MoveTemp(Header), false);
        if (!TestTrue(TEXT("checkpoint admission has a real Grid and figure world"), Grid && Mode->Map && Flat)) return false;
        Flat->heights.assign(Flat->heights.size(), 0.0f);
        Flat->heightSamples.assign(Flat->heightSamples.size(), 0);
        Mode->Map->InitializeQueryFixture(MoveTemp(Flat), {}, {});
        Leader->SetActorLocation(FVector(1000.0, -1000.0, 90.0), false, nullptr, ETeleportType::TeleportPhysics);
        Grid->FinishBuild();
        Grid->SyncPlacedUnit(Leader);
        ON_SCOPE_EXIT { Mode->Map->Destroy(); };

        const FString Prototype = TEXT("Human Mercenary Shaivar");
        FEISavedUnit Fresh, Wounded, Fallen;
        if (!TestTrue(TEXT("checkpoint fixture uses stock body and training"),
            EICoopSessionCharacter::BuildNew(*Data, Prototype, TEXT("checkpoint fixture"), Fresh, Error))) return false;
        // A carried hero uses the destination's campaign posture at deployment.
        auto* Day = UEIDaylightSubsystem::Get(World);
        if (!TestNotNull(TEXT("destination supplies its campaign zone type"), Day)) return false;
        for (bool Village : {false, true})
        {
            TGuardValue<std::string> Zone(Day->Zone.type, Village ? "brief" : "game");
            for (int32 Gait : {0, 1, 2, 3})
            {
                FEISavedUnit Carried = Fresh, Deployed;
                Carried.Gait = Gait;
                Carried.bAggressive = Gait % 2 == 1;  // CL-161: the Aggressive / Defensive mode travels with the hero
                AEIUnit* GuestBody = EICoopSessionCharacter::DeployRecord(*Mode, 1, Carried, Deployed, Error);
                if (!TestNotNull(TEXT("carried guest deploys in destination"), GuestBody)) return false;
                const FString Label = FString::Printf(TEXT("%s arrival, saved gait %d"), Village ? TEXT("village") : TEXT("field"), Gait);
                TestEqual(Label + TEXT(" restores the guest posture"), GuestBody->Gait(), Village ? 2 : Gait);
                TestEqual(Label + TEXT(" publishes the restored gait"), Deployed.Gait, GuestBody->Gait());
                TestEqual(Label + TEXT(" does not issue a player gait order"), GuestBody->GaitAcks, 0);
                TestEqual(Label + TEXT(" keeps the hero's attack mode"), GuestBody->bAggressive, Carried.bAggressive);
                TestEqual(Label + TEXT(" publishes the attack mode"), Deployed.bAggressive, Carried.bAggressive);
                GuestBody->Destroy();
            }
        }
        auto* Original = EICoopSessionCharacter::DeployRecord(*Mode, 1, Fresh, Wounded, Error);
        if (!TestNotNull(FString(TEXT("actual pre-save guest figure: ")) + Error, Original)) return false;
        Original->SetStance(ei::play::StanceKneel, false, false);
        Original->Mana = Original->Stats.MaxMana * 0.25f;
        Original->ExperienceDebt = 7.0f;
        ei::play::bodyDamage(Original->Body, Original->HP * 0.3f);
        Original->HP = ei::play::bodyHp(Original->Body);
        EICoopSessionCharacter::Snapshot(*Original, Wounded);
        Original->Mana = 0.0f;
        Original->Kill();
        EICoopSessionCharacter::Snapshot(*Original, Fallen);
        Original->Destroy();
        if (!TestTrue(TEXT("saved body fixture discriminates injury, spent mana and death"),
            Wounded.HP > 0.0f && Wounded.HP < Fresh.MaxHP && Wounded.Mana > 0.0f && Wounded.Mana < Fresh.MaxMana
            && Wounded.PartFractions != Fresh.PartFractions && Fallen.bDead && Fallen.HP == 0.0f)) return false;

        enum class ECheckpointCase { Connected, FreshHost, PendingAttach, PendingDisconnect, PendingTimeout, Rebased };
        for (const auto Case : {ECheckpointCase::Connected, ECheckpointCase::FreshHost,
                               ECheckpointCase::PendingAttach, ECheckpointCase::PendingDisconnect,
                               ECheckpointCase::PendingTimeout, ECheckpointCase::Rebased})
        {
            const bool bPendingFails = Case == ECheckpointCase::PendingDisconnect || Case == ECheckpointCase::PendingTimeout;
            const bool bPending = Case == ECheckpointCase::PendingAttach || bPendingFails;
            const bool bRebased = Case == ECheckpointCase::Rebased;
            const bool bConnectedAtLoad = Case != ECheckpointCase::FreshHost && !bRebased;
            const FString Tag = Case == ECheckpointCase::Connected ? TEXT("in-session load")
                : Case == ECheckpointCase::FreshHost ? TEXT("fresh host late join")
                : Case == ECheckpointCase::PendingAttach ? TEXT("checkpoint survivor deploys second")
                : Case == ECheckpointCase::PendingTimeout ? TEXT("pending checkpoint survivor times out")
                : bRebased ? TEXT("acknowledged personal source rebase") : TEXT("pending checkpoint survivor disconnects");
            const int32 Revive = Case == ECheckpointCase::Connected || bRebased ? 1 : 0;
            constexpr float BroughtExperience = 19.0f;
            constexpr float BroughtDebt = 13.0f;
            TGuardValue<bool> GameOver(Mode->bGameOver, false);
            TGuardValue<bool> ScriptedGameOver(Mode->bGameOverScripted, false);
            TGuardValue<int32> GameOvers(Mode->GameOvers, 0);
            AEIUnit* HostBody = Leader;
            if (bPending)
            {
                HostBody = SpawnHero(FVector(2400.0, -2400.0, 90.0));
                auto* HostAI = World->SpawnActor<AEIUnitAI>();
                if (!TestTrue(Tag + TEXT(" has a separate native host body and controller"), HostBody && HostAI)) return false;
                HostAI->Possess(HostBody);
                HostBody->Kill(); // Before adding it to Party, as during save restoration.
                Grid->SyncPlacedUnit(HostBody);
                TestFalse(Tag + TEXT(" starts with no living host protagonist"), HostBody->IsAlive());
            }
            ON_SCOPE_EXIT { if (bPending) HostBody->Destroy(); };
            TGuardValue<TArray<TObjectPtr<AEIUnit>>> CheckpointParty(Mode->Party, {});
            Mode->Party.Add(HostBody);
            const FString TestLine = FString::Printf(TEXT("-EIRevive=%d %s"), Revive, *CommandLine);
            if (!TestTrue(Tag + TEXT(" uses intended revival setting"), FCommandLine::Set(*TestLine)
                && UEIGameplaySettings::ReviveNow() == Revive && StartSession())) return false;
            auto& A = *Session->Authority;
            auto& Game = *A.Gameplay;
            A.ZoneNow = Mode->CurrentZone;
            A.RolesParty = Mode->CurrentParty;
            A.bRolesRead = true;
            A.NextGuestTick = FPlatformTime::Seconds() + 60.0;
            GS->Money = 5000;
            Game.Host = 1;
            Game.NextEntity = 2;
            Game.OwnerEntity.Add(0, 1);
            Game.Entities.Add(1, HostBody);
            Game.EntityForUnit.Add(HostBody, 1);
            Game.EntityIds = {1};
            Game.Core->grant(1, 0);
            Game.Core->allow_world_commands();
            ON_SCOPE_EXIT { Session->Disconnect(Host); };
            auto* Save = NewObject<UEISaveGame>();
            for (int64 Owner = 1; Owner <= 2; ++Owner)
            {
                auto& Row = Save->CoopGuests.AddDefaulted_GetRef();
                Row.Key = Row.Name = FString::Printf(TEXT("trader%lld"), Owner);
                Row.Tally = FString::Printf(TEXT("checkpoint%lld"), Owner);
                Row.Sequence = 4;
                Row.bHero = true;
                Row.Hero = Owner == 1 ? Wounded : Fallen;
                Row.Money = 1000 + int32(Owner);
                Row.Bag.Add(TEXT("stone dagger.flint"), int32(Owner));
                if (bConnectedAtLoad)
                {
                    auto& Current = A.Guests.Add(Owner);
                    Current.bOwnPurse = true;
                    Current.Name = Row.Name;
                    Current.Money = 49;
                }
            }
            TArray<uint8> Bytes;
            if (!TestTrue(Tag + TEXT(" serializes the native checkpoint"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
            auto* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
            if (!TestTrue(Tag + TEXT(" round-trips two guest rows"), Loaded && Loaded->CoopGuests.Num() == 2)) return false;
            Session->RestoreGuestCheckpoints(*Loaded);
            TestEqual(Tag + TEXT(" selects the intended adoption path"), A.GuestsRestored, bConnectedAtLoad ? 2 : 0);
            TestEqual(Tag + TEXT(" leaves absent records for authenticated admission"), A.SavedGuests.Num(), bConnectedAtLoad ? 0 : 2);
            TMap<int64, AEICoopSessionPlayerController*> Endpoints;
            TMap<int64, UChildConnection*> Transports;
            ON_SCOPE_EXIT
            {
                for (const auto& Pair : Endpoints) Pair.Value->Player = nullptr;
                for (const auto& Pair : Transports)
                {
                    Pair.Value->PlayerController = nullptr;
                    Pair.Value->OwningActor = nullptr;
                }
            };
            for (int32 Index = 0; Index < Loaded->CoopGuests.Num(); ++Index)
            {
                const int64 Owner = Index + 1;
                const auto& Row = Loaded->CoopGuests[Index];
                const uint64 Handle = 100 + uint64(Owner);
                auto* Endpoint = World->SpawnActor<AEICoopSessionPlayerController>();
                if (!TestNotNull(Tag + TEXT(" has a new endpoint"), Endpoint)) return false;
                Endpoint->AcceptServerIdentity(Row.Name, Prototype);
                auto* Transport = NewObject<UChildConnection>();
                Endpoint->SetPlayer(Transport);
                Endpoints.Add(Owner, Endpoint);
                Transports.Add(Owner, Transport);
                if (!TestTrue(Tag + TEXT(" opens a reserved owner slot"), Admit(A, Owner, Handle, Endpoint))) return false;
                auto& Peer = *A.Peers.Last();
                Peer.Transport = Transport;
                Peer.CharacterPrototype = Prototype;
                if (!bConnectedAtLoad)
                {
                    Peer.Brought = MakeShared<FEICoopGuestBring>();
                    Peer.Brought->Hero = Fresh;
                    if (bRebased)
                    {
                        // The newer personal save is healthy and includes the host's last package.
                        // Its progress and purse win, while the checkpoint supplies the world body.
                        Peer.Brought->Hero.Experience = BroughtExperience;
                        Peer.Brought->Hero.ExperienceDebt = BroughtDebt;
                        Peer.Brought->Money = Row.Money + 600;
                        Peer.Brought->Bag.Add(TEXT("stone dagger.flint"), int32(Owner) + 6);
                        Peer.Brought->Applied.Add(Row.Tally, Row.Sequence + 1);
                    }
                }
                if (!TestTrue(Tag + TEXT(" acknowledges the roster"),
                    Peer.Delivery->target(A.Epoch, A.Revision) && Session->Acknowledge(Endpoint, A.Epoch, A.Revision))) return false;
            }
            TMap<int64, AEIUnit*> Deployed;
            ON_SCOPE_EXIT
            {
                // This fixture never ticks the grid between worlds. Give the next deployment its cells back.
                for (const auto& Pair : Deployed)
                {
                    Grid->SetAbsent(Pair.Value, true);
                    Pair.Value->Destroy();
                }
            };
            const TArray<int64> Order = bPending ? TArray<int64>{2, 1} : TArray<int64>{1, 2};
            for (const int64 Owner : Order)
            {
                const auto& Row = Loaded->CoopGuests[int32(Owner - 1)];
                FString AttachError;
                // GH-316: a player joining a loaded game says which of the save's heroes it is (here its own row).
                if (!bConnectedAtLoad)
                {
                    TestFalse(Tag + TEXT(" waits for the joiner's hero choice"), Session->PrepareGameplayPeer(Endpoints.FindChecked(Owner), AttachError));
                    Session->ClaimHero(Endpoints.FindChecked(Owner), uint8(ei::coopguest::HeroClaim::Continue), Row.Key);
                }
                const bool bDeployed = Session->PrepareGameplayPeer(Endpoints.FindChecked(Owner), AttachError);
                if (!TestTrue(Tag + TEXT(" deploys from the carried checkpoint: ") + AttachError, bDeployed)) return false;
                auto* Unit = Game.Entities.FindRef(Game.OwnerEntity.FindRef(Owner)).Get();
                if (!TestNotNull(Tag + TEXT(" publishes the actual new body"), Unit)) return false;
                Deployed.Add(Owner, Unit);
                const FEISavedUnit& Expected = Row.Hero;
                TestEqual(Tag + TEXT(" preserves saved death"), !Unit->IsAlive(), Expected.bDead);
                if (!Expected.bDead) TestEqual(Tag + TEXT(" preserves the checkpoint body's posture"), Unit->Gait(), Expected.Gait);
                TestTrue(Tag + TEXT(" preserves saved HP and mana"),
                    FMath::IsNearlyEqual(Unit->HP, Expected.HP) && FMath::IsNearlyEqual(Unit->Mana, Expected.Mana));
                FEISavedUnit SavedAgain;
                EICoopSessionCharacter::Snapshot(*Unit, SavedAgain);
                TestTrue(Tag + TEXT(" preserves body part health and state"),
                    SavedAgain.PartStates == Expected.PartStates && SavedAgain.PartFractions.Num() == Expected.PartFractions.Num());
                for (int32 I = 0; I < FMath::Min(SavedAgain.PartFractions.Num(), Expected.PartFractions.Num()); ++I)
                    TestTrue(Tag + TEXT(" preserves each part's saved fraction"),
                        FMath::IsNearlyEqual(SavedAgain.PartFractions[I], Expected.PartFractions[I], 0.0001f));
                const auto& GuestState = A.Guests.FindChecked(Owner);
                TestEqual(Tag + TEXT(" keeps the private gold source on adoption"), GuestState.Money, Row.Money + (bRebased ? 600 : 0));
                TestEqual(Tag + TEXT(" keeps the private bag source on adoption"), GuestState.Bag.FindRef(TEXT("stone dagger.flint")), int32(Owner) + (bRebased ? 6 : 0));
                TestEqual(Tag + TEXT(" keeps the experience debt source on adoption"), Unit->ExperienceDebt, bRebased ? BroughtDebt : Expected.ExperienceDebt);
                TestEqual(Tag + TEXT(" keeps the unspent experience source on adoption"), Unit->Experience, bRebased ? BroughtExperience : Expected.Experience);
                if (bRebased)
                    TestTrue(Tag + TEXT(" preserves the adopted tally and newer package sequence"),
                        GuestState.Tally == Row.Tally && GuestState.Sequence == Row.Sequence + 1);
                if (bPending && Owner == 2)
                {
                    TestTrue(Tag + TEXT(" still has only a pending living guest"),
                        !Game.OwnerEntity.Contains(1) && !Game.Peers.Contains(101) && Session->IsRosterAcknowledged(Endpoints[1]));
                    Session->TickGuests(*Mode);
                    TestTrue(Tag + TEXT(" neither defeats nor arms a timer while its only survivor is pending"),
                        !Mode->IsGameOver() && A.Respawns.IsEmpty() && A.Respawned == 0 && !Unit->IsAlive());
                    if (bPendingFails)
                    {
                        const bool bDisconnect = Case == ECheckpointCase::PendingDisconnect;
                        if (bDisconnect) Session->Disconnect(Endpoints[1]);
                        else A.CheckpointDeathDeadline = FPlatformTime::Seconds() - 1.0;
                        Session->TickGuests(*Mode);
                        Session->TickGuests(*Mode);
                        TestTrue(Tag + TEXT(" loss of the last pending survivor defeats the campaign once"),
                            A.Peers.Num() == (bDisconnect ? 1 : 2) && Mode->IsGameOver()
                            && Mode->GameOvers == 1 && A.Respawns.IsEmpty());
                        TestTrue(Tag + TEXT(" never revives or pays after defeat"), !Unit->IsAlive() && A.Respawned == 0
                            && A.Guests[2].Money == Row.Money && Unit->ExperienceDebt == Expected.ExperienceDebt);
                        break;
                    }
                }
            }
            if (bPendingFails)
            {
                TestEqual(Tag + TEXT(" does not charge the host purse"), GS->Money, 5000);
                continue;
            }
            if (Case == ECheckpointCase::PendingAttach)
            {
                TestTrue(Tag + TEXT(" a registered living survivor is enough before its gameplay baseline is ready"),
                    Deployed[1]->IsAlive() && Game.Core->currentPeer(101, 1) && Game.Peers.Contains(101) && !Game.Peers[101].Ready);
                Session->TickGuests(*Mode);
                TestFalse(Tag + TEXT(" never enters defeat"), Mode->IsGameOver());
            }
            TestEqual(Tag + TEXT(" selects stored rows on late join"), A.GuestsResumed, bConnectedAtLoad || bRebased ? 0 : 2);
            TestEqual(Tag + TEXT(" selects the acknowledged-source rebase"), A.GuestsRebased, bRebased ? 2 : 0);
            if (bRebased)
                TestTrue(Tag + TEXT(" consumes both host rows without requiring a shared story receipt"),
                    A.SavedGuests.IsEmpty() && A.GuestsSharedResumes == 0);
            TestEqual(Tag + TEXT(" schedules death policy for the restored actor only"), A.Respawns.Num(), Revive == 0 ? 1 : 0);
            if (Revive == 0 && A.Respawns.Num() == 1)
            {
                TestTrue(Tag + TEXT(" timer points to the new fallen actor"), A.Respawns[0].Key.Get() == Deployed[2]);
                Session->TickGuests(*Mode);
                if (!TestTrue(Tag + TEXT(" remains fallen and pays nothing before the deadline"),
                    A.Respawns.Num() == 1 && A.Respawned == 0 && !Deployed[2]->IsAlive()
                    && A.Guests[2].Money == 1002 && Deployed[2]->ExperienceDebt == Fallen.ExperienceDebt)) return false;
                A.Respawns[0].Value = FPlatformTime::Seconds() - 1.0;
                Session->TickGuests(*Mode);
                Session->TickGuests(*Mode);
                const auto Toll = ei::coopguest::respawnToll(1002, Fallen.TotalExperience,
                    Data->Game().aiValue("LMP", "Lost Money", 0.05f), Data->Game().aiValue("LMP", "Lost XP", 0.05f));
                TestTrue(Tag + TEXT(" timer revives exactly once"), Deployed[2]->IsAlive() && A.Respawns.IsEmpty() && A.Respawned == 1);
                TestEqual(Tag + TEXT(" automatic recovery fills the health pool"), Deployed[2]->HP, Deployed[2]->Stats.MaxHP);
                TestEqual(Tag + TEXT(" automatic recovery fills the mana pool"), Deployed[2]->Mana, Deployed[2]->Stats.MaxMana);
                TestEqual(Tag + TEXT(" one private purse pays the scheduled toll"), A.Guests[2].Money, 1002 - Toll.money);
                TestEqual(Tag + TEXT(" the due timer applies only the ordinary debt"), Deployed[2]->ExperienceDebt, Fallen.ExperienceDebt + Toll.debt);
            }
            if (Case == ECheckpointCase::Connected)
            {
                // In camp CharacterForOrder sends zero for the player's own hero. A second press is in
                // flight when the story changes the party, before this client can acknowledge its new body.
                TGuardValue<std::string> InVillage(Day->Zone.type, "brief");
                auto* Player = Endpoints.FindChecked(1);
                auto& Delivery = Game.Peers.FindChecked(101);
                const FString Potion = TEXT("tiny potion 1");
                auto& Personal = A.Guests.FindChecked(1);
                if (!TestTrue(TEXT("the guest is active at camp with its own purse"),
                    Personal.bOwnPurse && Personal.RoleParty.IsEmpty() && EICoopTestSeat::ActivateGuest(*Session, A, Player))) return false;
                const int64 OldEntity = Delivery.Header.Owned;
                const int32 HostCount = GS->Bag.FindRef(Potion);
                const int32 OldCount = Personal.Bag.FindRef(Potion);
                Deployed[1]->QuickItems = {Potion, Potion};
                FEICoopGuestOrder Press;
                Press.Kind = uint8(ei::coopguest::Order::Press);
                Press.Character = 0;
                Press.A = Potion;
                Press.B = TEXT("belt");
                Press.Sequence = Personal.LastOrder + 1;
                Session->GuestOrder(Player, Press);
                if (!TestTrue(TEXT("the active camp press moves exactly one potion to the guest bag"),
                    Deployed[1]->QuickItems.Num() == 1 && Deployed[1]->QuickItems[0] == Potion
                    && Personal.Bag.FindRef(Potion) == OldCount + 1)) return false;

                ++Press.Sequence;
                const FString RoleName = Data->CampaignId() == TEXT("lost_in_astral") ? TEXT("Shaina") : TEXT("HeroAlone");
                TGuardValue<FString> NewParty(Mode->CurrentParty, RoleName);
                // The returning role has the same item. Its own bag is distinct from the original hero's.
                Personal.RoleRecords.Add(RoleName, Fresh).QuickItems = {Potion, Potion};
                Personal.RoleBags.FindOrAdd(RoleName).Add(Potion, 3);
                TGuardValue<FString> OtherAlreadyHere(A.Guests.FindChecked(2).RoleParty, RoleName);
                Session->SyncGuestRoles(*Mode);
                const int64 NewEntity = Game.OwnerEntity.FindRef(1);
                auto* Replacement = Game.Entities.FindRef(NewEntity).Get();
                if (Replacement) Deployed[1] = Replacement; // the fixture destroys the current body on exit
                if (!TestTrue(TEXT("the role replaced the hero before its next baseline was acknowledged"),
                    Session->GameplayReady() && !Delivery.Ready && NewEntity != OldEntity && Replacement
                    && Personal.RoleParty == RoleName && Personal.NormalBag.FindRef(Potion) == OldCount + 1
                    && Replacement->QuickItems.Num() == 2 && Replacement->FindQuick(Potion) == 0
                    && Personal.Bag.FindRef(Potion) == 3)) return false;
                const auto Refused = A.OrdersRefused;
                Session->GuestOrder(Player, Press);
                TestEqual(TEXT("the old role press is refused"), A.OrdersRefused, Refused + 1);
                TestEqual(TEXT("the refused press still advances the inventory acknowledgement"), Personal.LastOrder, Press.Sequence);
                TestEqual(TEXT("the old press leaves the new belt alone"), Replacement->QuickItems.Num(), 2);
                TestEqual(TEXT("the old press leaves the new bag alone"), Personal.Bag.FindRef(Potion), 3);

                // The player can finish a movie or dialogue and close a shop without an active character.
                const auto BeforeClose = A.OrdersRefused;
                const auto Seen = A.OrdersSeen;
                FEICoopGuestOrder Close;
                Close.Sequence = Press.Sequence + 1;
                {
                    TGuardValue<int64> Movie(Session->MovieActive, 4321);
                    TGuardValue<TSet<int64>> Waiting(Session->MovieWait, {0, 1});
                    TGuardValue<int32> Acks(EICoopBroadcast::Counts().Acks, 0);
                    Close.Kind = uint8(ei::coopguest::Order::MovieDone);
                    Close.Entity = Session->MovieActive;
                    Session->GuestOrder(Player, Close);
                    TestTrue(TEXT("the guest's movie ends while the host's continues"),
                        Session->MovieWait.Num() == 1 && Session->MovieWait.Contains(0) && EICoopBroadcast::Counts().Acks == 1);
                }
                ++Close.Sequence;
                Close.Entity = 0;
                Close.Kind = uint8(ei::coopguest::Order::DialogDone);
                Close.A = TEXT("b.role.closed");
                Session->GuestOrder(Player, Close);
                ++Close.Sequence;
                Personal.OpenShop = 88;
                Close.Kind = uint8(ei::coopguest::Order::Trading);
                Session->GuestOrder(Player, Close);
                TestTrue(TEXT("the pending role can send a dialogue close and leave the old shop"),
                    !Personal.OpenShop && Personal.LastOrder == Close.Sequence
                    && A.OrdersSeen == Seen + 3 && A.OrdersRefused == BeforeClose);

                if (!TestTrue(TEXT("the replacement can acknowledge and activate its own field"), EICoopTestSeat::ActivateGuest(*Session, A, Player))) return false;
                Session->GuestOrder(Player, Press);
                TestEqual(TEXT("a duplicate stays consumed after activation"), Personal.LastOrder, Close.Sequence);
                Press.Sequence = Close.Sequence + 1;
                Session->GuestOrder(Player, Press);
                TestTrue(TEXT("a fresh press on the active role moves exactly one potion"),
                    Replacement->QuickItems.Num() == 1 && Replacement->QuickItems[0] == Potion
                    && Personal.Bag.FindRef(Potion) == 4 && Personal.LastOrder == Press.Sequence);
                TestEqual(TEXT("the parked hero keeps its own bag"), Personal.NormalBag.FindRef(Potion), OldCount + 1);
                TestEqual(TEXT("the host's potions never move"), GS->Bag.FindRef(Potion), HostCount);
            }
            TestEqual(Tag + TEXT(" does not charge the host purse"), GS->Money, 5000);
        }

        {
            // PAR-f187efa: a guest's hero carried through a trip arrives by the host party's one rule
            // (ArrivalPartyRecord): whole, with full mana (PAR-ea95b6a, game.exe SetStats 0x552f40), and fallen if it
            // travelled fallen. Before, the fresh deployment kept a fallen orphan alive.
            FEISavedUnit HostRow = Wounded, Arrived;
            // Placed at a given spot (a held zone's entrance form): this fixture checks the arrival, not the route.
            const FVector Entrance = Leader->FeetLocation() + FVector(800.0, -800.0, 0.0);  // clear of the leader's routes
            AEIPlayGameMode::ArrivalPartyRecord(HostRow);
            AEIUnit* Traveller = EICoopSessionCharacter::DeployArrival(*Mode, 1, Wounded, Arrived, Error, &Entrance);
            if (!TestNotNull(FString(TEXT("a carried hero arrives: ")) + Error, Traveller)) return false;
            TestTrue(TEXT("an arriving guest hero has full mana, as the host's party does"), FMath::IsNearlyEqual(Traveller->Mana, Traveller->Stats.MaxMana, 0.5f));
            TestTrue(TEXT("the published arrival record has that mana"), FMath::IsNearlyEqual(Arrived.Mana, Traveller->Stats.MaxMana, 0.5f));
            TestTrue(TEXT("an arriving guest hero comes whole, as the host's party does"),
                Traveller->IsAlive() && FMath::IsNearlyEqual(Traveller->HP, Traveller->Stats.MaxHP, 0.5f)
                && Arrived.PartFractions == HostRow.PartFractions);
            Traveller->Destroy();
            // A crouched hero carried into a village stands there and walks; into a field it stays crouched. Before,
            // the record's posture was put back after the village's rule, and a village refuses the crouch commands.
            for (bool Village : {false, true})
            {
                TGuardValue<std::string> ArrivalZone(Day->Zone.type, Village ? "brief" : "game");
                FEISavedUnit Crouched = Wounded, Entered;
                Crouched.Gait = 1;
                AEIUnit* Entering = EICoopSessionCharacter::DeployArrival(*Mode, 1, Crouched, Entered, Error, &Entrance);
                if (!TestNotNull(FString(TEXT("a crouched hero arrives: ")) + Error, Entering)) return false;
                const FString Label = Village ? TEXT("village") : TEXT("field");
                TestEqual(Label + TEXT(" arrival of a carried crouched hero"), Entering->Gait(), Village ? 2 : 1);
                TestEqual(Label + TEXT(" arrival publishes that posture"), Entered.Gait, Village ? 2 : 1);
                Entering->Destroy();
            }
            FEISavedUnit FallenArrived;
            AEIUnit* Orphan = EICoopSessionCharacter::DeployArrival(*Mode, 1, Fallen, FallenArrived, Error, &Entrance);
            if (!TestNotNull(FString(TEXT("a fallen carried hero arrives: ")) + Error, Orphan)) return false;
            TestTrue(TEXT("a hero that travelled fallen arrives fallen"), !Orphan->IsAlive() && FallenArrived.bDead);
            Orphan->Destroy();
        }

        // CL-36: an LMP return. The host keeps no copy of a guest's hero beside its actor. A player who returns in
        // LMP brings the character its own game sent (session.gd erases state.heroes; TakeGuestRecord), and the
        // fallen orphan is never replaced by the record it was deployed from, which lacks its death and progress.
        {
            auto* Lmp = Instance->GetSubsystem<UEILmpSubsystem>();
            if (!TestNotNull(TEXT("LMP subsystem"), Lmp)) return false;
            TGuardValue<bool> LmpOn(Lmp->bActive, true);
            // The same multiplayer character as the host and arriving at a held zone's entrance.
            // Campaign heroes keep their prototype's face. A network character has its chosen build.
            {
                ei::lmp::Character Choice;
                if (!TestTrue(TEXT("the LMP editor builds a character"), Lmp->NewCharacter(TEXT("Human Hero"), Choice))) return false;
                Choice.name = "Dara";
                Choice.str = 15;
                Choice.dex = 35;
                Choice.intel = 25;
                Choice.height = .9f;
                ei::lmp::reshape(Choice);
                FEISavedUnit Chosen, Arrived;
                if (!TestTrue(TEXT("the chosen build reaches the LMP record"), Lmp->MakeRecord(Choice, Chosen, Error))) return false;
                const auto* ChosenModel = Data->Model(Chosen.LookTemplate);
                if (!TestNotNull(TEXT("the chosen model"), ChosenModel)) return false;
                for (const auto& Part : ChosenModel->parts)
                    if (ei::unitBodyPart(Part.name, Part.hasFig)) Chosen.LookParts.Add(UTF8_TO_TCHAR(Part.name.c_str()));
                if (!TestFalse(TEXT("authored body parts"), Chosen.LookParts.IsEmpty())) return false;
                Chosen.LookTexture = TEXT("default0");
                FEIUnitSpawn HostSpawn;
                if (!TestTrue(TEXT("the host shapes its saved character"), Lmp->ShapeHero(HostSpawn, &Chosen))) return false;
                HostSpawn.Location = Leader->FeetLocation() + FVector(-500, -500, 0);
                auto* Native = AEIPlayGameMode::SpawnUnitIn(World, HostSpawn, true);
                if (!TestNotNull(TEXT("host's multiplayer figure"), Native)) return false;
                ON_SCOPE_EXIT { Native->Destroy(); };
                Mode->ApplyRecord(Native, Chosen);
                const FVector Entrance = Leader->FeetLocation() + FVector(800, -800, 0);
                auto* Traveller = EICoopSessionCharacter::DeployArrival(*Mode, 1, Chosen, Arrived, Error, &Entrance);
                if (!TestNotNull(FString(TEXT("arriving multiplayer figure: ")) + Error, Traveller)) return false;
                ON_SCOPE_EXIT { Traveller->Destroy(); };
                const auto Local = EICoopViewWire::Capture(*Native, 1, 0).Look;
                const auto Published = EICoopViewWire::Capture(*Traveller, 2, 1);
                const auto& Remote = Published.Look;
                const auto ReplicaLook = EICoopViewWire::FromAppearance(EICoopViewWire::Decode(Published, 1).appearance);
                TestTrue(TEXT("the replica receives the complete arriving look"), EICoopViewWire::SameLook(ReplicaLook, Remote));
                TestTrue(TEXT("the custom build differs from the campaign face"),
                    !Chosen.LookComplexion.Equals(Native->Stats.Complexion, 1.e-4));
                TestTrue(TEXT("the host publishes its chosen face"),
                    !Local.PortraitTemplate.IsEmpty() && Local.PortraitComplexion.Equals(Chosen.LookComplexion, 1.e-4));
                TestTrue(TEXT("the travelling body and the next save keep the build"),
                    Remote.Complexion.Equals(Chosen.LookComplexion, 1.e-4) && Arrived.LookComplexion.Equals(Chosen.LookComplexion, 1.e-4));
                TestTrue(TEXT("host restores the chosen texture and parts"),
                    Local.Texture == Chosen.LookTexture && Local.Parts == Chosen.LookParts);
                TestTrue(TEXT("guest restores the chosen texture and parts"),
                    Remote.Texture == Chosen.LookTexture && Remote.Parts == Chosen.LookParts);
                TestTrue(TEXT("the next deployment keeps the saved texture and parts"),
                    Arrived.LookTexture == Chosen.LookTexture && Arrived.LookParts == Chosen.LookParts);
                TestTrue(TEXT("the arriving character carries the same outfit"),
                    Remote.Weapons == Local.Weapons && Remote.Armors == Local.Armors && Remote.Voice == Local.Voice);
                TestEqual(TEXT("the guest publishes the same portrait model"), Remote.PortraitTemplate, Local.PortraitTemplate);
                TestTrue(TEXT("the guest publishes the same face shape"), Remote.PortraitComplexion.Equals(Local.PortraitComplexion, 1.e-4));
            }
            TGuardValue<TArray<TObjectPtr<AEIUnit>>> LmpParty(Mode->Party, {});
            Mode->Party.Add(Leader);
            if (!TestTrue(TEXT("LMP return fixture starts a session"), StartSession())) return false;
            auto& A = *Session->Authority;
            auto& Game = *A.Gameplay;
            A.ZoneNow = Mode->CurrentZone;
            A.NextGuestTick = FPlatformTime::Seconds() + 60.0;
            Game.Host = 1;
            Game.NextEntity = 2;
            Game.OwnerEntity.Add(0, 1);
            Game.Entities.Add(1, Leader);
            Game.EntityForUnit.Add(Leader, 1);
            Game.EntityIds = {1};
            Game.Core->grant(1, 0);
            Game.Core->allow_world_commands();
            ON_SCOPE_EXIT { Session->Disconnect(Host); };
            // The character the first login sent, taken in as its carried record.
            A.CarriedHeroes.Add(1, Fresh);
            TArray<AEICoopSessionPlayerController*> Ends;
            TArray<UChildConnection*> Wires;
            ON_SCOPE_EXIT
            {
                for (auto* End : Ends) End->Player = nullptr;
                for (auto* Wire : Wires) {Wire->PlayerController = nullptr;Wire->OwningActor = nullptr;}
            };
            const auto Join = [&](uint64 Handle) -> AEICoopSessionPlayerController*
            {
                auto* Endpoint = World->SpawnActor<AEICoopSessionPlayerController>();
                if (!Endpoint) return nullptr;
                Endpoint->AcceptServerIdentity(TEXT("trader1"), Prototype);
                auto* Transport = NewObject<UChildConnection>();
                Endpoint->SetPlayer(Transport);
                Ends.Add(Endpoint);
                Wires.Add(Transport);
                if (!Admit(A, 1, Handle, Endpoint)) return nullptr;
                auto& Peer = *A.Peers.Last();
                Peer.Transport = Transport;
                Peer.CharacterPrototype = Prototype;
                if (!Peer.Delivery->target(A.Epoch, A.Revision) || !Session->Acknowledge(Endpoint, A.Epoch, A.Revision)) return nullptr;
                return Endpoint;
            };
            auto* First = Join(201);
            FString LmpError;
            if (!TestTrue(TEXT("an LMP guest deploys the character it sent: ") + LmpError,
                First && Session->PrepareGameplayPeer(First, LmpError))) return false;
            AEIUnit* Orphan = Game.Entities.FindRef(Game.OwnerEntity.FindRef(1)).Get();
            if (!TestNotNull(TEXT("the LMP guest's hero is in the world"), Orphan)) return false;
            ON_SCOPE_EXIT { if (IsValid(Orphan)) Orphan->Destroy(); };
            TestFalse(TEXT("the deployed actor spends the record it came from"), A.CarriedHeroes.Contains(1));
            const float Gained = Fresh.TotalExperience + 300.0f;
            Orphan->TotalExperience = Gained;
            Orphan->Kill();
            // It falls away from the leader, leaving the deployment spots beside the leader free.
            Orphan->SetActorLocation(Leader->GetActorLocation() + FVector(0.0, 600.0, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
            Grid->SyncPlacedUnit(Orphan);
            Session->Disconnect(First);
            TestTrue(TEXT("an LMP departure leaves the fallen orphan as the only record"),
                !A.CarriedHeroes.Contains(1) && Game.Entities.FindRef(Game.OwnerEntity.FindRef(1)).Get() == Orphan);
            auto* Second = Join(202);
            if (!TestNotNull(TEXT("the LMP player returns on a new handle"), Second)) return false;
            LmpError.Reset();
            const bool bReturned = Session->PrepareGameplayPeer(Second, LmpError);
            TestFalse(TEXT("an LMP return waits for the character its login sends ") + LmpError, bReturned);
            AEIUnit* Now = Game.Entities.FindRef(Game.OwnerEntity.FindRef(1)).Get();
            TestTrue(TEXT("no record the host kept raises the fallen hero or drops its progress"),
                Now == Orphan && !Orphan->IsAlive() && Orphan->TotalExperience == Gained);
            if (Now && Now != Orphan) Now->Destroy();
        }

        // CL-234: a guest playing a class hero on the campaign purse (no save of its own) is in the host's save, and
        // after a fresh host loads it, the returning player gets that hero back, not a new one of its class
        // (CampaignState.heroes; session.gd _spawn_late_joiner deploys state.party_records(idx)).
        {
            TGuardValue<TArray<TObjectPtr<AEIUnit>>> ClassParty(Mode->Party, {});
            Mode->Party.Add(Leader);
            TArray<AEICoopSessionPlayerController*> Ends;
            TArray<UChildConnection*> Wires;
            ON_SCOPE_EXIT
            {
                for (auto* End : Ends) End->Player = nullptr;
                for (auto* Wire : Wires) {Wire->PlayerController = nullptr;Wire->OwningActor = nullptr;}
            };
            const auto Start = [&]() -> FEICoopSessionGameplayState*
            {
                if (!StartSession()) return nullptr;
                auto& A = *Session->Authority;
                auto& Game = *A.Gameplay;
                A.ZoneNow = Mode->CurrentZone;
                A.NextGuestTick = FPlatformTime::Seconds() + 60.0;
                Game.Host = 1;
                Game.NextEntity = 2;
                Game.OwnerEntity.Add(0, 1);
                Game.Entities.Add(1, Leader);
                Game.EntityForUnit.Add(Leader, 1);
                Game.EntityIds = {1};
                Game.Core->grant(1, 0);
                Game.Core->allow_world_commands();
                return &Game;
            };
            const auto Join = [&](uint64 Handle, int64 Owner = 1, const TCHAR* Name = TEXT("trader1")) -> AEICoopSessionPlayerController*
            {
                auto& A = *Session->Authority;
                auto* Endpoint = World->SpawnActor<AEICoopSessionPlayerController>();
                if (!Endpoint) return nullptr;
                Endpoint->AcceptServerIdentity(Name, Prototype);
                auto* Transport = NewObject<UChildConnection>();
                Endpoint->SetPlayer(Transport);
                Ends.Add(Endpoint);
                Wires.Add(Transport);
                if (!Admit(A, Owner, Handle, Endpoint)) return nullptr;
                auto& Peer = *A.Peers.Last();
                Peer.Transport = Transport;
                Peer.CharacterPrototype = Prototype;
                if (!Peer.Delivery->target(A.Epoch, A.Revision) || !Session->Acknowledge(Endpoint, A.Epoch, A.Revision)) return nullptr;
                return Endpoint;
            };
            auto* Game = Start();
            if (!TestNotNull(TEXT("class hero session starts"), Game)) return false;
            auto* First = Join(301);
            FString ClassError;
            if (!TestTrue(TEXT("a guest deploys a new class hero: ") + ClassError,
                First && Session->PrepareGameplayPeer(First, ClassError))) return false;
            AEIUnit* ClassHero = Game->Entities.FindRef(Game->OwnerEntity.FindRef(1)).Get();
            if (!TestNotNull(TEXT("the class hero is in the world"), ClassHero)) return false;
            TestFalse(TEXT("a class hero plays on the campaign purse"), Session->Authority->Guests.FindRef(1).bOwnPurse);
            const float StartExperience = ClassHero->TotalExperience;
            ClassHero->TotalExperience = StartExperience + 700.0f;
            ClassHero->Experience += 700.0f;
            auto* Save = NewObject<UEISaveGame>();
            Session->SaveGuestCheckpoints(*Save);
            const auto* Row = Save->CoopGuests.FindByPredicate([](const FEISavedCoopGuest& R) {return R.Key == TEXT("trader1");});
            TestTrue(TEXT("the host's save keeps the class hero with its progress"),
                Row && Row->bHero && Row->bCampaignPurse && Row->Hero.TotalExperience == StartExperience + 700.0f);
            TestTrue(TEXT("the class hero's row holds no purse of its own"), Row && Row->Money == 0 && Row->Bag.IsEmpty());
            Grid->SetAbsent(ClassHero, true);  // its spot beside the leader is free for the next world's deployment
            ClassHero->Destroy();
            Session->Disconnect(Host);

            // A fresh host loads that save; the player comes back under its name.
            TArray<uint8> Bytes;
            if (!TestTrue(TEXT("the save serializes"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
            auto* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
            if (!TestNotNull(TEXT("the save loads"), Loaded)) return false;
            Game = Start();
            if (!TestNotNull(TEXT("a fresh host starts"), Game)) return false;
            ON_SCOPE_EXIT { Session->Disconnect(Host); };
            Session->RestoreGuestCheckpoints(*Loaded);
            auto& A = *Session->Authority;
            TestTrue(TEXT("GH-316: the save's class hero is offered to joining players"),
                A.SavedHeroRows.size() == 1 && A.SavedHeroRows[0].key == "trader1" && A.SavedHeroRows[0].classHero
                && A.SavedHeroRows[0].experience == StartExperience + 700.0f);
            // GH-316: the player returns under another name and brings a save whose hero is that save's Zak (the
            // report: "Hero from save" restored Zak, not its own hero).
            auto* Second = Join(302, 1, TEXT("Naya"));
            if (!TestNotNull(TEXT("the returning player connects"), Second)) return false;
            {
                auto Bring = MakeShared<FEICoopGuestBring>();
                Bring->Hero.Prototype = TEXT("Human Hero");
                Bring->Hero.TotalExperience = 5.0f;
                A.Peers.Last()->Brought = Bring;
            }
            TestFalse(TEXT("GH-316: its first deployment waits for its answer"), Session->PrepareGameplayPeer(Second, ClassError));
            TestTrue(TEXT("GH-316: and the offers went out"), A.Peers.Last()->bHeroOffered);
            // Another player cannot continue a hero that is taken.
            auto* Other = Join(303, 2, TEXT("Rint"));
            if (!TestNotNull(TEXT("a second player connects"), Other)) return false;
            Session->ClaimHero(Second, uint8(ei::coopguest::HeroClaim::Continue), TEXT("trader1"));
            Session->ClaimHero(Other, uint8(ei::coopguest::HeroClaim::Continue), TEXT("trader1"));
            TestTrue(TEXT("GH-316: the first claim is taken, the second refused"), A.HeroClaims == 1 && A.HeroClaimsRefused == 1
                && A.HeroHolders.FindRef(TEXT("trader1")) == 1 && A.Peers.Last()->HeroClaim == 0);
            TestFalse(TEXT("GH-316: continuing the class hero drops the brought save's Zak"), A.Peers[A.Peers.Num() - 2]->Brought.IsValid());
            if (!TestTrue(TEXT("the class hero's player returns: ") + ClassError,
                Session->PrepareGameplayPeer(Second, ClassError))) return false;
            AEIUnit* Back = Game->Entities.FindRef(Game->OwnerEntity.FindRef(1)).Get();
            if (!TestNotNull(TEXT("the returning player's hero is in the world"), Back)) return false;
            ON_SCOPE_EXIT { Back->Destroy(); };
            TestEqual(TEXT("the returning player gets its saved class hero back, not a new one"), Back->TotalExperience, StartExperience + 700.0f);
            TestEqual(TEXT("GH-316: its own class, not the brought save's Zak"), Back->Prototype, Prototype);
            TestFalse(TEXT("the saved row is taken up once"), Session->Authority->SavedGuests.Contains(TEXT("trader1")));
        }
    }
    else AddWarning(TEXT("Stock game data is needed for the actual checkpoint body deployment (-EIRoot)."));

    enum class EDefeatCase { Orphan, Attached, Reclaimed, DueWithSurvivor, DueAfterWeaknessExpired, DueAfterWipe, DueAfterScript };
    const auto CheckDefeat = [&](EDefeatCase Case, int32 Revive)
    {
        const FString CommandLine = FCommandLine::Get();
        ON_SCOPE_EXIT { FCommandLine::Set(*CommandLine); };
        const FString TestLine = FString::Printf(TEXT("-EIRevive=%d %s"), Revive, *CommandLine);
        if (!TestTrue(TEXT("the campaign death fixture selects its revival setting"),
            FCommandLine::Set(*TestLine) && UEIGameplaySettings::ReviveNow() == Revive)) return false;
        TGuardValue<bool> GameOver(Mode->bGameOver, false);
        TGuardValue<bool> ScriptedGameOver(Mode->bGameOverScripted, false);
        TGuardValue<int32> GameOvers(Mode->GameOvers, 0);
        TGuardValue<int32> PlayFrames(Mode->PlayFrames, 1);
        TGuardValue<int32> CampaignMoney(GS->Money, 5000);
        TGuardValue<TArray<TObjectPtr<AEIUnit>>> Party(Mode->Party, {});
        AEIUnit* Main = SpawnHero(FVector(0.0, 0.0, 200.0));
        AEIUnit* Guest = SpawnHero(FVector(1200.0, 0.0, 200.0));
        auto* Endpoint = World->SpawnActor<AEICoopSessionPlayerController>();
        if (!TestTrue(TEXT("native death fixture has two protagonists and a guest endpoint"),
            Main && Guest && Endpoint && StartSession())) return false;
        auto* Transport = NewObject<UChildConnection>();
        Endpoint->SetPlayer(Transport);
        ON_SCOPE_EXIT
        {
            Endpoint->Player = nullptr;
            Transport->PlayerController = nullptr;
            Transport->OwningActor = nullptr;
            Session->Disconnect(Host);
        };
        Mode->Party.Add(Main);
        Guest->TotalExperience = 200.0f;
        Guest->ExperienceDebt = 11.0f;
        auto& A = *Session->Authority;
        auto& Game = *A.Gameplay;
        A.ZoneNow = Mode->CurrentZone;
        A.RolesParty = Mode->CurrentParty;
        A.bRolesRead = true;
        // Tick the real respawn queue without running periodic publication on this synthetic connection.
        A.NextGuestTick = FPlatformTime::Seconds() + 60.0;
        A.Guests.Add(1).bOwnPurse = true;
        A.Guests[1].Money = 1000;
        const auto CoreManifest = EICoopBridge::Portable(Manifest);
        if (!TestTrue(TEXT("guest starts attached to the native gameplay authority"),
            Endpoint->GetNetConnection() == Transport && Admit(A, 1, 10, Endpoint)
            && Game.Core->admit(10, 1, CoreManifest))) return false;
        A.Peers.Last()->Transport = Transport;
        Game.CoreAdmitted.Add(10);
        Game.Peers.Add(10);
        Game.Host = 1;
        Game.NextEntity = 3;
        Game.OwnerEntity = {{0, 1}, {1, 2}};
        Game.Entities.Add(1, Main);
        Game.Entities.Add(2, Guest);
        Game.EntityForUnit.Add(Main, 1);
        Game.EntityForUnit.Add(Guest, 2);
        Game.EntityIds = {1, 2};
        Game.Core->grant(1, 0);
        Game.Core->grant(2, 1);
        Game.CreatedOwners.Add(1);

        if (Case == EDefeatCase::Orphan || Case == EDefeatCase::Reclaimed)
        {
            Session->Disconnect(Endpoint);
            if (!TestTrue(TEXT("real disconnect retains a living orphan and releases the old handle"),
                Game.Entities.FindRef(2).Get() == Guest && Guest->IsAlive()
                && A.Peers.IsEmpty() && !Game.Peers.Contains(10))) return false;
        }
        if (Case == EDefeatCase::Reclaimed)
        {
            auto* Returning = World->SpawnActor<AEICoopSessionPlayerController>();
            if (!TestNotNull(TEXT("new guest controller for same-world reclaim"), Returning)) return false;
            Returning->SetPlayer(Transport);
            Endpoint = Returning;
            if (!TestTrue(TEXT("returning owner is admitted on a new roster handle"), Admit(A, 1, 11, Returning))) return false;
            auto& Peer = *A.Peers.Last();
            Peer.Transport = Transport;
            Peer.CharacterPrototype = TEXT("Human Hero");
            FString AttachError;
            if (!TestTrue(TEXT("authenticated same-world reclaim reattaches the living protagonist"),
                Peer.Delivery->target(A.Epoch, A.Revision) && Session->Acknowledge(Returning, A.Epoch, A.Revision)
                && Session->PrepareGameplayPeer(Returning, AttachError) && Game.Entities.FindRef(2).Get() == Guest
                && Game.Peers.Contains(11))) return false;
        }

        if (Case == EDefeatCase::DueWithSurvivor || Case == EDefeatCase::DueAfterWeaknessExpired || Case == EDefeatCase::DueAfterWipe
            || Case == EDefeatCase::DueAfterScript)
        {
            const bool bDefeated = Case == EDefeatCase::DueAfterWipe || Case == EDefeatCase::DueAfterScript;
            if (!bDefeated)
            {
                const auto Weakness = ei::spells::parse(*Db, "weak");
                ei::spells::Buff Buff;
                std::string Name;
                if (!TestTrue(TEXT("stock Weakness supplies an active health penalty"),
                    Weakness.proto && ei::spells::buffOf(Weakness.code, float(Weakness.effect), int32(Weakness.duration),
                        false, Name, Buff) && Buff.ticks > 0 && Buff.hpMul < 1.0f)) return false;
                Guest->Stats.MaxMana = 40.0f;
                Guest->Mana = 0.0f;
                Guest->Buffs[Name] = Buff;
                Guest->RefreshBuffs();
                if (!TestTrue(TEXT("guest has reduced maximum health before death"), Guest->Stats.MaxHP < 100.0f)) return false;
            }
            Guest->Kill();
            if (!TestTrue(TEXT("first actual death arms one timed respawn while the host lives"),
                !Guest->IsAlive() && !Mode->IsGameOver() && A.Respawns.Num() == 1
                && A.Respawns[0].Key.Get() == Guest)) return false;
            A.Respawns[0].Value = FPlatformTime::Seconds() - 1.0;
            if (Case == EDefeatCase::DueAfterWeaknessExpired)
            {
                Guest->Buffs.clear();
                Guest->RefreshBuffs();
                TestEqual(TEXT("expired Weakness restores the dead guest's unbuffed maximum"), Guest->Stats.MaxHP, 100.0f);
            }
            if (Case == EDefeatCase::DueAfterWipe) Main->Kill();
            if (Case == EDefeatCase::DueAfterScript)
                Mode->GameOver(TEXT("game_over"), TEXT("game_over_msg"), true);
            TestEqual(TEXT("last death or authored failure enters campaign defeat"), Mode->IsGameOver(), bDefeated);
            TestEqual(TEXT("campaign defeat clears the pending respawn at once"), A.Respawns.IsEmpty(), bDefeated);
            Session->TickGuests(*Mode);
            Session->TickGuests(*Mode);
            TestTrue(TEXT("the due respawn is consumed at most once"), A.Respawns.IsEmpty());
            TestEqual(TEXT("only a surviving campaign allows a due respawn"), Guest->IsAlive(), !bDefeated);
            if (!bDefeated)
            {
                TestTrue(TEXT("timed respawn clears the guest's effects"), Guest->Buffs.empty());
                TestEqual(TEXT("timed respawn restores health to the unbuffed maximum"), Guest->HP, 100.0f);
                TestEqual(TEXT("timed respawn restores mana to maximum"), Guest->Mana, 40.0f);
            }
            TestEqual(TEXT("the host purse is untouched by the guest's timer"), GS->Money, 5000);
            const auto Toll = ei::coopguest::respawnToll(1000, 200.0f,
                Data->Game().aiValue("LMP", "Lost Money", 0.05f), Data->Game().aiValue("LMP", "Lost XP", 0.05f));
            TestTrue(TEXT("the stock respawn has a positive gold and experience toll"), Toll.money > 0 && Toll.debt > 0.0f);
            TestEqual(TEXT("a guest's private purse pays only for a valid respawn"),
                A.Guests[1].Money, bDefeated ? 1000 : 1000 - Toll.money);
            TestEqual(TEXT("experience debt changes only for a valid respawn"),
                Guest->ExperienceDebt, bDefeated ? 11.0f : 11.0f + Toll.debt);
            TestEqual(TEXT("a due timer cannot clear defeat"), Mode->IsGameOver(), bDefeated);
            return true;
        }

        Main->Kill();
        const bool bOrphan = Case == EDefeatCase::Orphan;
        TestTrue(TEXT("the protagonist died while the guest body stayed alive"), !Main->IsAlive() && Guest->IsAlive());
        TestEqual(TEXT("only an attached surviving protagonist prevents campaign defeat"), Mode->IsGameOver(), bOrphan);
        TestEqual(TEXT("defeat does not schedule a timed resurrection"), A.Respawns.Num(), !bOrphan && Revive == 0 ? 1 : 0);
        return true;
    };
    for (const int32 Revive : {0, 1})
        for (const auto Case : {EDefeatCase::Orphan, EDefeatCase::Attached, EDefeatCase::Reclaimed})
            if (!CheckDefeat(Case, Revive)) return false;
    if (Db && Data)
    {
        for (const auto Case : {EDefeatCase::DueWithSurvivor, EDefeatCase::DueAfterWeaknessExpired, EDefeatCase::DueAfterWipe, EDefeatCase::DueAfterScript})
            if (!CheckDefeat(Case, 0)) return false;
    }
    else AddWarning(TEXT("Stock game data is needed to exercise the automatic respawn toll (-EIRoot)."));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopNetworkXpTest, "CursedLands.Coop.Session.NetworkExperience",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopNetworkXpTest::RunTest(const FString& Parameters)
{
    UGameInstance* Instance = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            Instance = Existing->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("native game instance"), Instance)) return false;
    auto* Session = Instance->GetSubsystem<UEICoopSessionSubsystem>();
    auto* Lmp = Instance->GetSubsystem<UEILmpSubsystem>();
    if (!TestTrue(TEXT("isolated XP authority starts outside an existing session"), Session && Lmp && !Session->Authority && !Lmp->Active())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated co-op XP world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Instance);
    const bool WasMenuSession = EICoopSessionIdentity::MenuSession();
    const int32 WasXp = EIOptions::Preference("coop_full_xp");
    const FString CommandLine = FCommandLine::Get();
    TGuardValue<bool> LmpMode(Lmp->bActive, false);
    ON_SCOPE_EXIT
    {
        Session->Authority.Reset();
        EICoopSessionIdentity::SetMenuSession(WasMenuSession);
        EIOptions::Set("coop_full_xp", WasXp);
        FCommandLine::Set(*CommandLine);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FString TestLine = TEXT("-EIRevive=0 ") + CommandLine;
    if (!TestTrue(TEXT("dead protagonist test disables field revival"),
        FCommandLine::Set(*TestLine) && UEIGameplaySettings::ReviveNow() == 0)) return false;
    EICoopSessionIdentity::SetMenuSession(true);
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EICoopSessionPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("installs the actual network game mode"), World->SetGameMode(URL))) return false;
    auto* Mode = World->GetAuthGameMode<AEICoopSessionPlayGameMode>();
    auto* Script = UEIScriptSubsystem::Get(World);
    if (!TestTrue(TEXT("network mode and real script reward subsystem"), Mode && Script)) return false;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->PlayFrames = 0;

    FEICoopManifest Manifest;
    Manifest.Protocol = 4;
    Manifest.Campaign = TEXT("cursed_lands");
    Manifest.Content = Manifest.Rules = TEXT("network-xp-fixture");
    ei::cooprost::Document Roster;
    Roster.characters.push_back({ei::cooprost::Host, {"Host", "host", "host"}, "Hero", true});
    Roster.characters.push_back({ei::cooprost::Owner{1}, {"Guest", "guest", "guest"}, "Hero", true});
    Roster.characters.push_back({ei::cooprost::Owner{2}, {"Absent", "absent", "absent"}, "Hero", true});
    FString Error;
    if (!TestTrue(TEXT("real network XP roster configures"), Session->ConfigureServer(World, Manifest, Roster, 6, Error))) return false;
    auto& A = *Session->Authority;
    const uint64 Key = EICoopWorldKey(World);
    if (!TestTrue(TEXT("network XP fixture is an active campaign world"),
        A.WorldLease.begin(Key + 1, 1) && A.WorldLease.adopt(1, Key + 1, Key) && A.WorldLease.complete(Key))) return false;
    A.Started = true;
    A.ZoneNow = Mode->CurrentZone;
    A.Gameplay = MakeShared<FEICoopSessionGameplayState>();
    auto& Game = *A.Gameplay;
    Game.Mode = Mode;
    Game.Ready = true;
    const auto CoreManifest = EICoopBridge::Portable(Manifest);
    Game.Core = MakeUnique<ei::coop::Authority>(CoreManifest);
    if (!TestTrue(TEXT("gameplay owner grants use a live portable authority"),
        Game.Core->begin_world(A.Epoch, "gz1g", {0, 0, 100, 100}))) return false;
    Game.Core->allow_world_commands();
    A.Host = World->SpawnActor<APlayerController>();

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Unit = [&](bool bParty)
    {
        auto* Result = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
        if (Result)
        {
            Result->bPlayerUnit = bParty;
            Result->Stats.Intel = 25.0f;
            Result->Stats.Str = Result->Stats.Dex = 25.0f;
            Result->HP = Result->Stats.MaxHP = 100.0f;
        }
        return Result;
    };
    auto* Main = Unit(true);
    auto* Guest = Unit(true);
    auto* Absent = Unit(true);
    auto* Merc = Unit(true);
    auto* Pet = Unit(false);
    if (!TestTrue(TEXT("real heroes, hired companion and pet fixture"), Main && Guest && Absent && Merc && Pet && A.Host.IsValid())) return false;
    Merc->MercNumber = 1;
    Pet->TameStage = 3;
    Pet->TameSide = 0;
    Pet->BecomePet();
    Mode->Party = {Main, Merc};
    Script->AddPartyMember(Main);
    Script->AddPartyMember(Merc);
    Mode->Units = {Main, Merc, Pet};
    const auto Register = [&](AEIUnit* Actor)
    {
        const int64 Entity = Game.NextEntity++;
        Game.Entities.Add(Entity, Actor);
        Game.EntityForUnit.Add(Actor, Entity);
        Game.EntityIds.Add(uint64(Entity));
        return Entity;
    };
    const auto Own = [&](int64 Owner, AEIUnit* Actor)
    {
        const int64 Entity = Register(Actor);
        Game.OwnerEntity.Add(Owner, Entity);
        Game.Core->grant(uint64(Entity), Owner);
        return Entity;
    };
    Game.Host = Own(0, Main);
    Own(1, Guest);
    Own(2, Absent);
    Register(Merc);
    Register(Pet);
    const auto Admit = [&](AEICoopSessionPlayerController* Endpoint, const TCHAR* Name, uint64 Handle, int64 Owner)
    {
        const std::string Text = TCHAR_TO_UTF8(Name);
        const auto Seat = A.Roster->admit(ei::cooprost::Connection{Handle}, A.Roster->plan({Text, Text, Text}));
        if (Seat.status != ei::cooprost::Admission::Accepted || Seat.owner.value != Owner
            || !Game.Core->admit(Handle, Owner, CoreManifest)) return false;
        auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
        Peer->Handle = ei::cooprost::Connection{Handle};
        Peer->Owner = Seat.owner;
        Peer->Admitted = true;
        Peer->Controller = Endpoint;
        Peer->Delivery = MakeUnique<ei::coopv4::PeerFence>(Peer->Handle);
        A.Peers.Add(MoveTemp(Peer));
        Game.CoreAdmitted.Add(Handle);
        Game.Peers.Add(Handle);
        return true;
    };
    auto* GuestEndpoint = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* AbsentEndpoint = World->SpawnActor<AEICoopSessionPlayerController>();
    if (!TestTrue(TEXT("both guest owners start attached to the real roster"),
        GuestEndpoint && AbsentEndpoint && Admit(GuestEndpoint, TEXT("guest"), 10, 1)
        && Admit(AbsentEndpoint, TEXT("absent"), 20, 2))) return false;
    Session->Disconnect(AbsentEndpoint);
    auto* Transport = NewObject<UChildConnection>();
    GuestEndpoint->SetPlayer(Transport);
    ON_SCOPE_EXIT
    {
        GuestEndpoint->Player = nullptr;
        Transport->PlayerController = nullptr;
        Transport->OwningActor = nullptr;
    };
    auto& Attached = *A.Peers[0];
    Attached.Transport = Transport;
    if (!TestTrue(TEXT("connected guest is authenticated and orphan remains in the field"),
        Attached.Delivery->target(A.Epoch, A.Revision) && Session->Acknowledge(GuestEndpoint, A.Epoch, A.Revision)
        && Game.Core->currentPeer(10, 1) && !Game.Core->currentPeer(20, 2)
        && Absent->IsAlive() && Game.Entities.FindRef(Game.OwnerEntity.FindRef(2)).Get() == Absent)) return false;

    struct FRecipient { const TCHAR* Name; AEIUnit* Actor; float Total; float Debt; };
    TArray<FRecipient> Recipients = {
        {TEXT("host"), Main, 100.0f, 0.0f}, {TEXT("guest"), Guest, 1000.0f, 100.0f},
        {TEXT("orphan"), Absent, 400.0f, 0.0f}, {TEXT("mercenary"), Merc, 225.0f, 0.0f},
        {TEXT("pet"), Pet, 25.0f, 0.0f}
    };
    const auto Award = [&](const FString& Label, const char* Source, const TArray<float>& Shares, int64 Owner = 0)
    {
        TArray<int32> BeforeGains;
        for (const auto& Recipient : Recipients)
        {
            Recipient.Actor->Experience = 0.0f;
            Recipient.Actor->TotalExperience = Recipient.Total;
            Recipient.Actor->ExperienceDebt = Recipient.Debt;
            BeforeGains.Add(Recipient.Actor->ExperienceGains);
        }
        if (Source)
        {
            Script->GivePartyExperience(120.0f, Source, Owner);
        }
        else
        {
            auto* Victim = Unit(false);
            if (!TestNotNull(TEXT("real defeated unit awarding experience"), Victim)) return false;
            Victim->Stats.KillExperience = 120.0f;
            Victim->KillBy(Main);
            Victim->Destroy();
        }
        for (int32 I = 0; I < Recipients.Num(); ++I)
        {
            const auto& R = Recipients[I];
            const float DebtPaid = FMath::Min(Shares[I], R.Debt);
            const FString Tag = Label + TEXT(" ") + R.Name;
            TestEqual(Tag + TEXT(" total XP"), R.Actor->TotalExperience, R.Total + Shares[I] - DebtPaid, 0.001f);
            TestEqual(Tag + TEXT(" XP debt"), R.Actor->ExperienceDebt, R.Debt - DebtPaid, 0.001f);
            TestEqual(Tag + TEXT(" award count"), R.Actor->ExperienceGains - BeforeGains[I], Shares[I] > 0.0f ? 1 : 0);
        }
        return true;
    };
    const auto CheckBoth = [&](const FString& Label, const TArray<float>& Shares)
    {
        return Award(Label + TEXT(" kill"), nullptr, Shares) && Award(Label + TEXT(" quest"), "quest", Shares);
    };
    const auto SetRule = [&](int32 Value)
    {
        return TestTrue(TEXT("selects the actual co-op XP rule"),
            EIOptions::Set("coop_full_xp", Value) && EIOptions::Get("coop_full_xp") == Value);
    };
    if (!SetRule(0) || !CheckBoth(TEXT("original debt-weighted"), {30, 90, 0, 0, 0})
        || !Award(TEXT("original explicit host side reward"), "side", {40, 0, 0, 40, 40})
        || !Award(TEXT("original explicit guest conversation"), "talk", {0, 120, 0, 0, 0}, 1)
        || !Award(TEXT("explicit conversation follows retained speaker"), "talk", {0, 0, 120, 0, 0}, 2)) return false;

    // The older gameplay backend also adds guests to the general Party array.
    // An authoritative owner must still receive only one share.
    Mode->Party.Add(Guest);
    Mode->Party.Add(Absent);
    if (!CheckBoth(TEXT("shared party array respects network ownership"), {30, 90, 0, 0, 0})) return false;
    if (!SetRule(1)) return false;
    Lmp->bActive = true;
    if (!TestTrue(TEXT("original multiplayer mode is active"), EILmp::Active(Mode))
        || !CheckBoth(TEXT("LMP ignores campaign Full for everyone"), {30, 90, 0, 0, 0})) return false;
    Lmp->bActive = false;

    Guest->Kill();
    if (!TestFalse(TEXT("connected protagonist is down with revival disabled"), Guest->IsAlive())
        || !CheckBoth(TEXT("Full for everyone"), {120, 120, 0, 120, 0})) return false;
    Guest->Rise(1.0f);
    auto* Second = Unit(true);
    if (!TestNotNull(TEXT("second host protagonist"), Second)) return false;
    Mode->Party.Insert(Second, 1);
    Mode->Units.Add(Second);
    Script->AddPartyMember(Second);
    Register(Second);
    Recipients.Add({TEXT("second host hero"), Second, 1600.0f, 0.0f});
    if (!SetRule(0) || !CheckBoth(TEXT("original skips a player with multiple heroes"), {0, 120, 0, 0, 0, 0})) return false;
    if (!SetRule(2) || !CheckBoth(TEXT("Full for each player's main hero"), {120, 120, 0, 30, 30, 30})) return false;

    // CL-511: a guest's explicit reward is split over that guest's party as the host's is (XpRules._party_split): its
    // hero and the companion it hired. Before, the hero took the whole 120 and the companion nothing, and the guest's
    // companion shared the host's side reward instead.
    A.MercOwners.Add(Merc->MercNumber, 1);
    if (!TestEqual(TEXT("the companion is the guest's"), Session->FollowerOwnerOf(Merc), int64(1))
        || !SetRule(0)
        || !Award(TEXT("CL-511 guest conversation shares with its companion"), "talk", {0, 60, 0, 60, 0, 0}, 1)
        || !Award(TEXT("CL-511 host side reward leaves the guest's companion"), "side", {40, 0, 0, 0, 40, 40})
        || !SetRule(2)
        || !Award(TEXT("CL-511 main hero full in the guest's party too"), "talk", {120, 120, 0, 60, 40, 40}, 1)) return false;

    // CL-508: Session.open_shop's best knowledge counts every player's heroes and the active mercenaries, no pets; the
    // guest's hired companion too (before: the host's roster missed it, the host's controller does not command it).
    auto* Camp = UEICampSubsystem::Get(World);
    if (!TestNotNull(TEXT("the camp's roster"), Camp)) return false;
    const TArray<AEIUnit*> ShopRoster = Camp->Roster();
    TestTrue(TEXT("the guest's hero counts for the shop"), ShopRoster.Contains(Guest));
    TestTrue(TEXT("the guest's companion counts for the shop (before: missing)"), ShopRoster.Contains(Merc));
    TestFalse(TEXT("a pet does not count for the shop"), ShopRoster.Contains(Pet));

    // LMP uses a separate roster per player. Script escorts are controlled
    // but do not consume GetUnitOfPlayer slots or raise GetMercsNumber.
    Lmp->bActive = true;
    auto* QueryMap = World->SpawnActor<AEIMapActor>();
    auto* Escort = Unit(false);
    if (!TestTrue(TEXT("LMP mission fixture"), QueryMap && Escort)) return false;
    ei::Bytes Shape(38, 0);
    const auto Put = [&Shape](int32 At, uint32 Value)
    {
        for (int32 I = 0; I < 4; ++I) Shape[At + I] = uint8(Value >> (I * 8));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2);
    Put(12, 2);
    Put(16, 2);
    Put(20, 256);
    Put(28, 64);
    ei::Mob Mission;
    Mission.scriptText = "WorldScript()";
    QueryMap->InitializeQueryFixture(ei::arena::courtyardHeader(MoveTemp(Shape), false), Mission, {});
    Escort->ScriptId = 77777;
    if (!TestTrue(TEXT("LMP mission starts"), Script->Start(QueryMap, {Escort}, {Main, Merc, Guest}))) return false;
    using V = ei::script::Value;
    const auto Member = [Script](int32 Seat, int32 Slot)
    {
        return Script->CallLuaWorld("GetUnitOfPlayer", {V::number(Seat), V::number(Slot)}).obj;
    };
    const auto Mercs = [Script](int32 Seat)
    {
        return Script->CallLuaWorld("GetMercsNumber", {V::number(Seat)}).num;
    };
    Script->CallLuaWorld("AddUnitUnderControl", {V::number(1.75f), V::object(Escort->ScriptId)});
    TestTrue(TEXT("guest temporarily controls the escort"), Session->FollowerOwnerOf(Escort) == 1);
    TestTrue(TEXT("guest roster is its hero and hired member"), Member(1,0) == Guest->ScriptId
        && Member(1,1) == Merc->ScriptId && !Member(1,2) && Mercs(1) == 1);
    TestTrue(TEXT("host roster is separate"), Member(0,0) == Main->ScriptId && !Member(0,1) && Mercs(0) == 0);
    TestTrue(TEXT("absent player has no roster"), !Member(7,0) && Mercs(7) == 0);
    return !HasAnyErrors();
}


// GitHub #281: the network game (LMP) lost the shared pause and speed GitHub #126 had given it (AUD-93ee3bd kept
// LMP at normal speed). The owner chose (Q-15) that LMP follows the coop_clock option like co-op: the host's keys and
// dial, a guest's dial (ClockAllowed) and the pause admission all ask ClockOn.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpSharedClockTest, "CursedLands.Coop.Session.LmpSharedClock",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpSharedClockTest::RunTest(const FString& Parameters)
{
    UGameInstance* Instance = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
        {
            Instance = Existing->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("native game instance"), Instance)) return false;
    auto* Lmp = Instance->GetSubsystem<UEILmpSubsystem>();
    if (!TestTrue(TEXT("the test starts outside a network game"), Lmp && !Lmp->Active())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated network world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Instance);
    const bool WasMenuSession = EICoopSessionIdentity::MenuSession();
    const int32 WasClock = EIOptions::Preference("coop_clock");
    TGuardValue<bool> LmpMode(Lmp->bActive, true);
    ON_SCOPE_EXIT
    {
        EICoopSessionIdentity::SetMenuSession(WasMenuSession);
        EIOptions::Set("coop_clock", WasClock);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    EICoopSessionIdentity::SetMenuSession(true);
    if (!TestTrue(TEXT("the world is in a network game"), EILmp::Active(World))) return false;
    EIOptions::Set("coop_clock", 1);
    TestTrue(TEXT("with the shared clock on, the network game's pause and speed work"), AEICoopSessionPlayGameMode::ClockOn(World));
    EIOptions::Set("coop_clock", 0);
    TestFalse(TEXT("with it off, the network game runs at normal speed as co-op does"), AEICoopSessionPlayGameMode::ClockOn(World));
    return !HasAnyErrors();
}

#endif
