#if WITH_DEV_AUTOMATION_TESTS
// Follower ownership for co-op guests (AUD-d208692, AUD-dc474e0, AUD-696bbe2): a companion or pet is the player's
// who hired or tamed it; its entity is granted to that player while it is connected and lent to the host otherwise.
#include "EICampaignSubsystem.h"
#include "EICoopInternal.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EIGameData.h"
#include "EILoadingScreen.h"
#include "EIMapActor.h"
#include "EILever.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EISaveGame.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIBriefings.h"
#include "EIUnitAI.h"
#include "EIHostilitySubsystem.h"
#include "EIFormats_coopguest.h"
#include "Engine/ChildConnection.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopGuestFollowersTest, "CursedLands.Coop.Guest.Followers",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopGuestFollowersTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (UWorld* Open = Context.World(); Open && UEIGameDataSubsystem::Get(Open))
        {
            Game = Open->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("game instance with reference data"), Game)) return false;
    UEICampaignSubsystem* Campaign = Game->GetSubsystem<UEICampaignSubsystem>();
    auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
    if (!TestTrue(TEXT("no other live session"), Campaign && Session && !Session->Authority)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    const bool WasMenuSession = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT
    {
        Session->Authority.Reset();
        EICoopSessionIdentity::SetMenuSession(WasMenuSession);
        if (auto* Loading = Game->GetSubsystem<UEILoadingScreen>()) Loading->End();
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    AEIPlayGameState* State = World->SpawnActor<AEIPlayGameState>();
    if (!Mode || !State) return false;
    World->SetGameState(State);
    Mode->Map = World->SpawnActor<AEIMapActor>();
    Mode->CurrentZone = TEXT("bz1g");
    // The host's own controller first (the world's first player controller, as in a menu session's campaign).
    auto* HostPC = World->SpawnActor<AEIPlayerController>();
    auto* GuestController = World->SpawnActor<AEICoopSessionPlayerController>();
    AEIUnit* Hero = World->SpawnActor<AEIUnit>();
    AEIUnit* Guest = World->SpawnActor<AEIUnit>();
    AEIUnit* Merc = World->SpawnActor<AEIUnit>();
    AEIUnit* Animal = World->SpawnActor<AEIUnit>();
    AEIUnit* HostAnimal = World->SpawnActor<AEIUnit>();
    if (!TestTrue(TEXT("controllers and units"), HostPC && GuestController && Hero && Guest && Merc && Animal && HostAnimal)) return false;
    if (World->GetFirstPlayerController() != HostPC)
    {
        // A bare world lists its controllers only once they are registered; the host's goes first, as in a campaign.
        APlayerController* First = World->GetFirstPlayerController();
        AddInfo(FString::Printf(TEXT("first controller before registration: %s"), First ? *First->GetClass()->GetName() : TEXT("none")));
        if (First) World->RemoveController(First);
        World->AddController(HostPC);
        if (First && First != HostPC) World->AddController(First);
    }
    if (!TestTrue(TEXT("the host's controller is the world's first"), World->GetFirstPlayerController() == HostPC)) return false;
    Hero->bPlayerUnit = Guest->bPlayerUnit = true;
    Hero->HP = Guest->HP = Merc->HP = Animal->HP = HostAnimal->HP = 50.0f;
    Hero->Stats.MaxHP = Guest->Stats.MaxHP = Merc->Stats.MaxHP = Animal->Stats.MaxHP = HostAnimal->Stats.MaxHP = 50.0f;
    Merc->MobName = TEXT("merc3");
    Mode->Party.Add(Hero);
    for (AEIUnit* U : {Hero, Guest, Merc, Animal, HostAnimal}) Mode->Units.Add(U);
    HostPC->SetParty({Hero});

    FEICoopManifest Manifest;
    Manifest.Protocol = 4;
    Manifest.Campaign = Campaign->CampaignId();
    Manifest.Content = TEXT("guest-followers-fixture");
    Manifest.Rules = TEXT("guest-followers-fixture");
    ei::cooprost::Document Roster;
    Roster.characters.push_back({ei::cooprost::Host, {"Host", "host", "host"}, "Hero", true});
    Roster.characters.push_back({ei::cooprost::Owner{1}, {"Guest", "guest", "guest"}, "Hero", true});
    FString Error;
    if (!TestTrue(TEXT("co-op world authority configures"), Session->ConfigureServer(World, Manifest, Roster, 6, Error))) return false;
    auto& A = *Session->Authority;
    const uint64 WorldKey = EICoopWorldKey(World);
    if (!TestTrue(TEXT("co-op world lease is loaded"),
        A.WorldLease.begin(WorldKey + 1, 1) && A.WorldLease.adopt(1, WorldKey + 1, WorldKey) && A.WorldLease.complete(WorldKey))) return false;
    A.Started = true;
    A.Host = HostPC;
    A.Gameplay = MakeShared<FEICoopSessionGameplayState>();
    auto& Gameplay = *A.Gameplay;
    Gameplay.Mode = Mode;
    Gameplay.Ready = true;
    const auto CoreManifest = EICoopBridge::Portable(Manifest);
    Gameplay.Core = MakeUnique<ei::coop::Authority>(CoreManifest);
    if (!TestTrue(TEXT("native gameplay authority starts"), Gameplay.Core->begin_world(A.Epoch, "bz1g", {0, 0, 100, 100}))) return false;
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
    if (!TestTrue(TEXT("the guest is admitted"), Joined.status == ei::cooprost::Admission::Accepted && Joined.owner.value == 1
        && Gameplay.Core->admit(Handle, 1, CoreManifest))) return false;
    auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
    Peer->Handle = ei::cooprost::Connection{Handle};
    Peer->Owner = Joined.owner;
    Peer->Controller = GuestController;
    Peer->Transport = Transport;
    Peer->Admitted = true;
    Peer->Delivery = MakeUnique<ei::coopv4::PeerFence>(Peer->Handle);
    auto* GuestPeer = Peer.Get();
    A.Peers.Add(MoveTemp(Peer));
    Gameplay.CoreAdmitted.Add(Handle);
    Gameplay.Peers.Add(Handle);
    Gameplay.Host = 1;
    Gameplay.NextEntity = 6;
    Gameplay.OwnerEntity = {{0, 1}, {1, 2}};
    int64 Next = 1;
    for (AEIUnit* U : {Hero, Guest, Merc, Animal, HostAnimal})
    {
        Gameplay.Entities.Add(Next, U);
        Gameplay.EntityForUnit.Add(U, Next);
        Gameplay.EntityIds.Add(uint64(Next));
        ++Next;
    }
    Gameplay.Core->grant(1, 0);
    Gameplay.Core->grant(2, 1);
    A.Guests.Add(1).bOwnPurse = true;
    const auto OwnerOf = [&](int64 Entity)
    {
        ei::coop::Player P = -1;
        return Gameplay.Core->owner(uint64(Entity), P) ? int64(P) : int64(-1);
    };
    const auto HostHas = [&](AEIUnit* U)
    {
        return HostPC->PartyUnits().ContainsByPredicate([U](const TWeakObjectPtr<AEIUnit>& P) { return P.Get() == U; });
    };

    // A guest's hire: session.gd merc_changed(i, true, player).
    TestTrue(TEXT("the guest hires merc3"), Mode->HireUnit(Merc, 3, 1));
    TestEqual(TEXT("the companion is the guest's"), Session->FollowerOwnerOf(Merc), int64(1));
    TestFalse(TEXT("the host's controller does not take the guest's companion"), HostHas(Merc));
    Session->SyncGameplayEntities(*Mode);
    TestEqual(TEXT("the guest commands its companion"), OwnerOf(3), int64(1));
    TestFalse(TEXT("the host does not command it"), HostPC->CommandsUnit(Merc));
    TestTrue(TEXT("Mode->Party still carries it for travel and saves"), Mode->Party.Contains(Merc));
    // AUD-3842ebd: script GodMode is player 0's (the original's per-player byte); the guest's hero and companion
    // are another player's and keep taking damage and the stamina gate.
    Mode->GodMode = 1;
    // This bare world has no authority game mode, so the flag half (GodModeOn) reads off; the owner half decides here.
    TestTrue(TEXT("the host's hero is player 0's"), Session->GuestOwnerOf(Hero) <= 0 && Session->FollowerOwnerOf(Hero) <= 0);
    TestEqual(TEXT("the guest hero is the guest's"), Session->GuestOwnerOf(Guest), int64(1));
    TestFalse(TEXT("GodMode leaves the guest's hero mortal"), AEIPlayGameMode::GodModeFor(*Guest));
    Merc->bPlayerUnit = true;
    TestFalse(TEXT("GodMode leaves the guest's companion mortal"), AEIPlayGameMode::GodModeFor(*Merc));
    TestTrue(TEXT("only the addressed guest and hire are protected"), Session->SetGuestGodMode(1, 1)
        && AEIPlayGameMode::GodModeFor(*Guest) && AEIPlayGameMode::GodModeFor(*Merc)
        && !AEIPlayGameMode::GodModeFor(*Hero));
    TestFalse(TEXT("an absent guest cannot set a byte"), Session->SetGuestGodMode(2, 1));
    Session->SetGuestGodMode(1, 0);
    Mode->GodMode = 0;
    // WorldLabels._eyes uses Game.my_units(): a distant hire only reveals labels for its commander.
    if (AEIUnit* Stranger = World->SpawnActor<AEIUnit>())
    {
        Stranger->HP = Stranger->Stats.MaxHP = 50.f;
        Stranger->DisplayName = TEXT("Sight range fixture");
        const FVector OldMerc = Merc->GetActorLocation();
        const FVector Far = Hero->GetActorLocation() + FVector(6500, 0, 0);
        Merc->SetActorLocation(Far);
        const auto HostSeesLabel = [&](const FVector& At)
        {
            Stranger->SetActorLocation(At);
            TArray<AEIPlayerController::FPadWorldLabel> Labels;
            AEIPlayerController::PadWorldLabels(*HostPC, Labels);
            return Labels.ContainsByPredicate([&](const auto& Label) { return Label.Text == Stranger->DisplayName; });
        };
        TestFalse(TEXT("a guest hire beyond 30 m cannot reveal a world label to the host"), HostSeesLabel(Far));
        TestTrue(TEXT("the same world label is visible beside the host hero"), HostSeesLabel(Hero->GetActorLocation()));
        Merc->SetActorLocation(OldMerc);
        Stranger->Destroy();
    }
    else AddError(TEXT("could not spawn the world-label fixture"));
    // The host cannot dismiss the guest's companion (vm.gd _merc_of).
    const int32 Dismissals = Mode->MercBriefingDismissals;
    Mode->MercBriefingDone(TEXT("b.merc3.n2_3"), 0);
    TestEqual(TEXT("the host's dismissal of the guest's companion is refused"), Mode->MercBriefingDismissals, Dismissals);
    TestTrue(TEXT("the companion stays"), Mode->Party.Contains(Merc) && Session->FollowerOwnerOf(Merc) == 1);

    // A field order names the steered companion, not implicitly the primary hero.
    auto* MercAI=Cast<AEIUnitAI>(Merc->GetController());
    if(!MercAI){MercAI=World->SpawnActor<AEIUnitAI>();MercAI->Possess(Merc);}
    auto* GuestAI=Cast<AEIUnitAI>(Guest->GetController());
    if(!GuestAI){GuestAI=World->SpawnActor<AEIUnitAI>();GuestAI->Possess(Guest);}
    auto* Corpse=World->SpawnActor<AEIUnit>();Corpse->Stats.MaxHP=50;Corpse->HP=50;Corpse->Kill();
    Gameplay.Entities.Add(987,Corpse);
    const int32 MercLoot=MercAI->LootOrders,HeroLoot=GuestAI->LootOrders;
    FEICoopGuestOrder Click;Click.Kind=uint8(ei::coopguest::Order::Click);Click.Entity=987;Click.Character=3;Click.Sequence=1;
    Session->GuestOrder(GuestController,Click);
    TestEqual(TEXT("explicit owned companion receives field interaction"),MercAI->LootOrders,MercLoot+1);
    TestEqual(TEXT("companion interaction leaves primary hero alone"),GuestAI->LootOrders,HeroLoot);
    const int32 Refused=A.OrdersRefused;
    Click.Character=1;Click.Sequence=2;Session->GuestOrder(GuestController,Click);
    TestEqual(TEXT("foreign acting entity is refused before interaction"),A.OrdersRefused,Refused+1);
    TestEqual(TEXT("foreign actor refusal does not fall back to primary hero"),GuestAI->LootOrders,HeroLoot);
    MercAI->ScriptStop();
    Guest->bScriptBlocked=true;
    const int32 BeforeLoot=MercAI->LootOrders;
    Session->GuestClick(*Mode,1,*Guest,Corpse,false,{Guest,Merc});
    TestEqual(TEXT("first eligible party member loots when the selected leader is blocked"), MercAI->LootOrders, BeforeLoot+1);
    TestEqual(TEXT("blocked leader receives no loot order"), GuestAI->LootOrders, HeroLoot);
    Guest->bScriptBlocked=false;
    MercAI->ScriptStop();Gameplay.Entities.Remove(987);Corpse->Destroy();

    // Game.order_on falls through to a move to a friendly foreign unit in the field.
    // The same interaction on one's own companion is handled as local selection.
    const uint32 BeforeForeign = GuestAI->MoveOrderSerial();
    Session->GuestClick(*Mode, 1, *Guest, Hero, false, {Guest});
    TestEqual(TEXT("a field interaction with the host's hero moves the guest to it"), GuestAI->MoveOrderSerial(), BeforeForeign + 1);
    const uint32 BeforeGroup = MercAI->MoveOrderSerial();
    // PAR-db92669: the campaign formation is game.exe's FormationOffsets (1 m out from the movers' centre, or the click
    // when no route reaches that point), no longer Godot's 1.6 m ring slot.
    const FVector MoversCentre = (EILogicAt(Guest) + EILogicAt(Merc)) * 0.5;
    const FVector Away = (EILogicAt(Merc) - MoversCentre).GetSafeNormal2D();
    Session->GuestClick(*Mode, 1, *Guest, Hero, false, {Guest, Merc});
    TestEqual(TEXT("friendly unit click orders the whole guest selection"), MercAI->MoveOrderSerial(), BeforeGroup + 1);
    const FVector MercGoal = MercAI->ScriptMoveGoal();
    TestTrue(TEXT("friendly unit click uses the campaign formation (PAR-db92669: 1 m on its side, or the click)"),
        FVector::Dist2D(MercGoal, Hero->GetActorLocation() + Away * 100.0) < 1.0 || FVector::Dist2D(MercGoal, Hero->GetActorLocation()) < 1.0);
    TestFalse(TEXT("PAR-db92669: not Godot's ring slot"), FVector::Dist2D(MercGoal, Hero->GetActorLocation() + FVector(160,0,0)) < 1.0);
    MercAI->ScriptStop();
    const uint32 BeforeOwn = GuestAI->MoveOrderSerial();
    Session->GuestClick(*Mode, 1, *Guest, Merc, false, {Guest});
    TestEqual(TEXT("an owned companion is selected without a move"), GuestAI->MoveOrderSerial(), BeforeOwn);
    GuestAI->ScriptStop();

    // Spawned campaign parties have a faction before the allegiance and click checks.
    for (AEIUnit* Member : {Hero, Guest, Merc}) Member->SetSide(0);
    Animal->SetSide(7);
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestNotNull(TEXT("world hostility service"), Hostility)) return false;
    Hostility->Register(Guest,0.f);
    Hostility->RestoreMask(Guest,{Animal->Side});
    TestTrue(TEXT("selected hero considers the target hostile"), GuestAI->IsHostile(Animal));
    Session->GuestClick(*Mode,1,*Guest,Animal,true,{Guest,Merc});
    TestTrue(TEXT("guest hero receives the enemy click"), GuestAI->CurrentTarget()==Animal);
    TestTrue(TEXT("guest companion receives the same enemy click"), MercAI->CurrentTarget()==Animal);
    GuestAI->ScriptStop();
    MercAI->ScriptStop();
    // CL-428: Game.order_on judges world.is_enemy(selected[0], u) (game.gd:1158) for the selection it orders, as the
    // host's OrderOn judges against FirstSelected. The companion at peace with the animal (a tamed side) and first:
    // the click is no attack for either member. Before, the authority judged against the unit the order named.
    Merc->PeaceSides.Add(Animal->Side);
    if (TestFalse(TEXT("the companion is at peace with the animal"), MercAI->IsHostile(Animal)))
    {
        Session->GuestClick(*Mode,1,*Guest,Animal,false,{Merc,Guest});
        TestFalse(TEXT("companion first: the guest hero takes no attack (before: judged against the named hero)"), GuestAI->CurrentTarget()==Animal);
        TestFalse(TEXT("companion first: the companion takes no attack"), MercAI->CurrentTarget()==Animal);
        GuestAI->ScriptStop();
        MercAI->ScriptStop();
        Session->GuestClick(*Mode,1,*Merc,Animal,false,{Guest,Merc});
        TestTrue(TEXT("hero first: the hero attacks, whichever unit the order names"), GuestAI->CurrentTarget()==Animal);
        TestTrue(TEXT("hero first: the whole selection attacks"), MercAI->CurrentTarget()==Animal);
        GuestAI->ScriptStop();
        MercAI->ScriptStop();
    }
    Merc->PeaceSides.Remove(Animal->Side);

    // Both parties consider the same calm NPC hostile. Only the caller's party should answer.
    auto* HeroAI = Cast<AEIUnitAI>(Hero->GetController());
    if (!HeroAI)
    {
        HeroAI = World->SpawnActor<AEIUnitAI>();
        if (!TestNotNull(TEXT("host AI controller"), HeroAI)) return false;
        HeroAI->Possess(Hero);
    }
    for (AEIUnit* Observer : {Hero, Merc})
    {
        Hostility->Register(Observer, 0.f);
        Hostility->RestoreMask(Observer, {Animal->Side});
    }
    GuestAI->OrderAttack(Animal);
    TestEqual(TEXT("guest hire answers its own hero's call"), MercAI->PartyCallTarget(), Animal);
    TestNull(TEXT("host ignores the other owner's call"), HeroAI->PartyCallTarget());
    GuestAI->ScriptStop();
    HeroAI->OrderAttack(Animal);
    TestNull(TEXT("guest hire ignores the host's call"), MercAI->PartyCallTarget());
    TestNull(TEXT("guest hero ignores the host's call"), GuestAI->PartyCallTarget());
    HeroAI->ScriptStop();

    const FVector HireSpot = Merc->GetActorLocation();
    Merc->SetActorLocation(Hero->GetActorLocation() + FVector(1500, 0, 0));
    Merc->SetLogicSpot(Merc->GetActorLocation());
    MercAI->OrderFollow(Hero);
    TestFalse(TEXT("another player's distant follower cannot hold the host's attack-move"), HeroAI->FollowersFar(2.f));
    Merc->SetActorLocation(Guest->GetActorLocation() + FVector(1500, 0, 0));
    Merc->SetLogicSpot(Merc->GetActorLocation());
    MercAI->OrderFollow(Guest);
    TestTrue(TEXT("a guest waits for its own distant follower"), GuestAI->FollowersFar(2.f));
    Merc->SetActorLocation(Guest->GetActorLocation() + FVector(700, 0, 0));
    Merc->SetLogicSpot(Merc->GetActorLocation());
    TestFalse(TEXT("a follower seven metres away permits a new attack-move"), GuestAI->FollowersFar(2.f));
    TestTrue(TEXT("a waiting leader needs that follower to close further before resuming"), GuestAI->FollowersFar(1.4f));
    MercAI->ScriptResetTarget();
    Merc->SetActorLocation(HireSpot);
    Merc->SetLogicSpot(HireSpot);

    // Reliable, ordered movement renewals can arrive together after a hitch.
    Gameplay.Core->allow_world_commands();
    TestTrue(TEXT("remote gameplay command baseline"), Gameplay.Core->baseline_ready(Handle, A.Epoch));
    ei::coop::Command Stop;
    Stop.actor = 2;
    Stop.action = ei::coop::Action::Stop;
    const int32 BeforeBatch = Gameplay.Applied[uint8(Stop.action)];
    for (int64 Sequence = 1; Sequence <= 258; ++Sequence)
        Session->QueueGameplay(GuestController, Sequence, A.Epoch, Mode->CurrentZone, Stop);
    Session->ApplyQueuedGameplay(Mode);
    TestEqual(TEXT("orders following a full receive batch still apply in sequence"),
        Gameplay.Applied[uint8(Stop.action)] - BeforeBatch, 258);

    // Hold the walks at their first action clip so path completion cannot race the click checks.
    for (AEIUnit* Member : {Hero, Guest, Merc}) Member->HoldActionAtLeast(1.f);
    const FVector Start = Hero->GetActorLocation();
    const FVector GuestStart = Guest->GetActorLocation();
    const FVector MercStart = Merc->GetActorLocation();
    auto PlaceForWalk = [](AEIUnit* Member, const FVector& At)
    {
        Member->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
        Member->SetLogicSpot(At);
    };
    PlaceForWalk(Guest, Start + FVector(100, 0, 0));
    PlaceForWalk(Merc, Start + FVector(200, 0, 0));
    ei::coop::Command Walk;
    Walk.action = ei::coop::Action::Move;
    Walk.actor = 2;
    Walk.x = Walk.y = 20;
    Walk.additionalActors = {3};
    Session->QueueGameplay(GuestController, 259, A.Epoch, Mode->CurrentZone, Walk);
    Session->ApplyQueuedGameplay(Mode);
    TestTrue(TEXT("both admitted guest units received the ground click"), GuestAI->IsOrdered() && MercAI->IsOrdered());
    TestTrue(TEXT("the moving hire can keep its own group retrying"), GuestAI->GroupMemberNear());
    HostPC->ApplyGroundSelection({Hero}, FVector(2000,-2000,0), false, false, {}, 0);
    TestFalse(TEXT("a nearby guest group cannot extend a host solo move"), HeroAI->GroupMemberNear());
    Merc->bScriptBlocked = true;
    TestFalse(TEXT("a blocked member cannot keep the group's path retry alive"), GuestAI->GroupMemberNear());
    Merc->bScriptBlocked = false;
    Walk.actor = 3;
    Walk.additionalActors.clear();
    Session->QueueGameplay(GuestController, 260, A.Epoch, Mode->CurrentZone, Walk);
    Session->ApplyQueuedGameplay(Mode);
    TestFalse(TEXT("replacing the hire's order ends its participation in the original click"), GuestAI->GroupMemberNear());
    TestFalse(TEXT("a separate solo click cannot join the hero's earlier move"), MercAI->GroupMemberNear());
    for (AEIUnit* Member : {Hero, Guest, Merc})
    {
        CastChecked<AEIUnitAI>(Member->GetController())->ScriptStop();
        Member->HoldActionAtMost(0);
    }
    PlaceForWalk(Guest, GuestStart);
    PlaceForWalk(Merc, MercStart);

    // A group posture request is atomic, including when a peer names a foreign unit.
    const int32 InitialHeroGait = Guest->Gait();
    const int32 Gait = Merc->Gait() == 2 ? 3 : 2;
    FEICoopGuestOrder Posture;
    Posture.Kind = uint8(ei::coopguest::Order::Gait);
    Posture.Sequence = 3;
    Posture.Selection = {3};
    Posture.Number = Gait;
    Session->GuestOrder(GuestController, Posture);
    TestEqual(TEXT("companion-only posture reaches the selected unit"), Merc->Gait(), Gait);
    TestEqual(TEXT("unselected primary keeps its gait"), Guest->Gait(), InitialHeroGait);
    Posture.Sequence++;
    Posture.Selection = {3, 1};
    Posture.Number = Gait == 2 ? 3 : 2;
    Session->GuestOrder(GuestController, Posture);
    TestEqual(TEXT("foreign selection rejects the whole group"), Merc->Gait(), Gait);
    Posture.Sequence++;
    Posture.Selection = {2, 3};
    Session->GuestOrder(GuestController, Posture);
    TestEqual(TEXT("party gait reaches the hero"), Guest->Gait(), Posture.Number);
    TestEqual(TEXT("party gait reaches the companion"), Merc->Gait(), Posture.Number);

    Posture.Kind = uint8(ei::coopguest::Order::Aggression);
    Posture.Sequence++;
    Posture.Selection = {3};
    Posture.bFlag = !Merc->bAggressive;
    const bool HeroAggression = Guest->bAggressive;
    // Aggression is allowed only outside village peace.
    Session->GuestOrder(GuestController, Posture);
    if (!UEIBriefingSubsystem::IsVillage(Mode))
        TestEqual(TEXT("companion aggression follows the field selection"), Merc->bAggressive, Posture.bFlag);
    TestEqual(TEXT("unselected hero keeps aggression"), Guest->bAggressive, HeroAggression);

    // The guest away: its companion is lent to the host; back: it is the guest's again.
    GuestPeer->Admitted = false;
    Session->SyncGameplayEntities(*Mode);
    TestTrue(TEXT("an absent player's companion is lent to the host"), HostHas(Merc) && HostPC->CommandsUnit(Merc));
    HeroAI->OrderAttack(Animal);
    TestEqual(TEXT("the lent hire answers the host's combat call"), MercAI->PartyCallTarget(), Animal);
    GuestPeer->Admitted = true;
    Session->SyncGameplayEntities(*Mode);
    TestTrue(TEXT("the returning player commands it again"), !HostHas(Merc) && !HostPC->CommandsUnit(Merc) && OwnerOf(3) == 1);
    TestNull(TEXT("the same call stops applying when the guest regains its hire"), MercAI->PartyCallTarget());
    HeroAI->ScriptStop();

    // Taming: spells.gd tame, u.controller = tamer.controller.
    Animal->BecomePet(Guest);
    TestEqual(TEXT("the guest's pet is the guest's"), Session->FollowerOwnerOf(Animal), int64(1));
    TestFalse(TEXT("the host's controller does not take the guest's pet"), HostHas(Animal));
    Session->SyncGameplayEntities(*Mode);
    TestEqual(TEXT("the guest commands its pet"), OwnerOf(4), int64(1));
    HostAnimal->BecomePet(Hero);
    TestEqual(TEXT("the host's pet has no guest owner"), Session->FollowerOwnerOf(HostAnimal), int64(-1));
    TestTrue(TEXT("the host commands its own pet"), HostHas(HostAnimal) && HostPC->CommandsUnit(HostAnimal));
    TestEqual(TEXT("its entity is not granted to the guest"), OwnerOf(5), int64(-1));

    // Field revival uses the actual selected party, including a guest's hired mercenary.
    Merc->Kill();
    HostPC->SelectOnly(Hero);
    TestTrue(TEXT("host may target another player's fallen hired companion"), HostPC->ReviveTarget(Merc) == Merc);
    auto* PetAI = Cast<AEIUnitAI>(Animal->GetController());
    if (!PetAI) { PetAI = World->SpawnActor<AEIUnitAI>(); PetAI->Possess(Animal); }
    Click.Sequence = Posture.Sequence + 1;
    Click.Character = 4;
    Click.Entity = 3;
    Click.Selection = {4};
    const int32 PetOrders = PetAI->ReviveOrders;
    Session->GuestOrder(GuestController, Click);
    TestEqual(TEXT("guest selecting only a pet cannot order revival"), PetAI->ReviveOrders, PetOrders);
    const int32 GuestOrders = GuestAI->ReviveOrders;
    Click.Selection = {4, 2};
    ++Click.Sequence;
    Session->GuestOrder(GuestController, Click);
    TestEqual(TEXT("guest hero helps the fallen merc even when the pet leads"), GuestAI->ReviveOrders, GuestOrders + 1);
    Merc->Rise(1);
    Hero->Kill();
    Merc->SetActorLocation(Hero->GetActorLocation() + FVector(20, 0, 0));
    Guest->SetActorLocation(Hero->GetActorLocation() + FVector(700, 0, 0));
    Click.Entity = 1;
    Click.Character = 2;
    Click.Selection = {2, 3};
    ++Click.Sequence;
    const int32 MercOrders = MercAI->ReviveOrders;
    Session->GuestOrder(GuestController, Click);
    TestEqual(TEXT("authority picks the nearer hired helper from the guest's selection"), MercAI->ReviveOrders, MercOrders + 1);
    Hero->Rise(1);

    // A normal party click can use the second member's skill. A direct interaction
    // sends only the leader. The fallback still lets that actor try a locked chest.
    auto* Chest = World->SpawnActor<AEILever>();
    if (!TestNotNull(TEXT("locked chest fixture"), Chest)) return false;
    Chest->Nid = 3340943;
    Chest->Rules.science = {5, 0, 30};
    Chest->SetActorLocation(Merc->GetActorLocation());
    Guest->SetActorLocation(Chest->GetActorLocation() + FVector(10, 0, 0));
    Mode->Map->Levers.Add(Chest->Nid, Chest);
    Guest->Stats.StealValue = 29;
    Merc->Stats.StealValue = 30;
    auto* Data = UEIGameDataSubsystem::Get(World);
    if (!TestTrue(TEXT("reference data for the skill hint"), Data && Data->IsOpen())) return false;
    TArray<FString> Tip;
    TestTrue(TEXT("skill 29 alone shows the requirement"), EIFormatLeverSkillTip(Data->Game(), *Chest, {29}, {}, Tip));
    TestFalse(TEXT("skill 30 on the second actor clears the requirement"), EIFormatLeverSkillTip(Data->Game(), *Chest, {29, 30}, {}, Tip));
    FEICoopGuestOrder Use;
    Use.Kind = uint8(ei::coopguest::Order::Lever);
    Use.Entity = Chest->Nid;
    Use.Character = 2;
    Use.Sequence = Click.Sequence;
    const auto UseChest = [&](TArray<int64> Actors)
    {
        GuestAI->ScriptStop();
        MercAI->ScriptStop();
        Use.Selection = MoveTemp(Actors);
        ++Use.Sequence;
        Session->GuestOrder(GuestController, Use);
    };
    UseChest({2, 3});
    TestEqual(TEXT("the qualified second member gets the guest's chest order"), MercAI->StateName(), FString(TEXT("loot")));
    TestFalse(TEXT("the unqualified leader keeps its previous order"), GuestAI->StateName() == TEXT("loot"));
    UseChest({});
    TestEqual(TEXT("single-actor chest order keeps the named operator"), GuestAI->StateName(), FString(TEXT("loot")));
    const int32 BeforeForeignLever = A.OrdersRefused;
    UseChest({2, 1});
    TestEqual(TEXT("foreign chest operator invalidates the group order"), A.OrdersRefused, BeforeForeignLever + 1);
    TestFalse(TEXT("rejected chest order leaves the leader idle"), GuestAI->StateName() == TEXT("loot"));

    // CL-338/346: Game.order_on's orders are one application on the authority (ApplyClickOrder) for the host's own click
    // and a guest's. The guest's click on a living friendly unit went to the unit's feet and never used a lever beside
    // it, where the host's went to the ground under its pointer and used the lever (game.gd order_on: g, use_lever).
    GuestAI->ScriptStop();
    MercAI->ScriptStop();
    const FVector Beside = Hero->GetActorLocation() + FVector(420.0, 260.0, 0.0);
    Session->GuestClick(*Mode, 1, *Guest, Hero, false, {Guest}, false, &Beside);
    TestTrue(TEXT("a guest's click on a friendly unit moves to its pointer's ground"), GuestAI->ScriptMoveGoal().Equals(Beside, 1.0));
    GuestAI->ScriptStop();
    Session->GuestClick(*Mode, 1, *Guest, Hero, false, {Guest}, false, nullptr, Chest);
    TestEqual(TEXT("a guest's click on a friendly unit with a lever under the pointer uses the lever"), GuestAI->StateName(), FString(TEXT("loot")));
    GuestAI->ScriptStop();
    HeroAI->ScriptStop();
    const FVector HostBeside = Guest->GetActorLocation() + FVector(-380.0, 240.0, 0.0);
    TestEqual(TEXT("the host's own click on a friendly unit is the same application"),
        HostPC->ApplyClickOrder(0, nullptr, {Hero}, Guest, false, false, &HostBeside, nullptr), ei::controls::Order::Move);
    TestTrue(TEXT("the host's click moves to its pointer's ground"), HeroAI->ScriptMoveGoal().Equals(HostBeside, 1.0));
    HeroAI->ScriptStop();
    TestEqual(TEXT("the host's own click with the lever under its pointer uses it"),
        HostPC->ApplyClickOrder(0, nullptr, {Hero}, Guest, false, false, nullptr, Chest), ei::controls::Order::Lever);
    HeroAI->ScriptStop();

    // Game.order_on: "not add and revive_target(u)". A guest's Shift-click on a fallen hero is no revive (the
    // host's OrderOn passes its Shift); before, the guest's click order carried no Shift and always revived.
    Hero->Kill();
    if (TestTrue(TEXT("the guest hero may help the fallen host hero up"), Guest->CanHelpUp(Hero)))
    {
        const int32 Revives = A.RevivesOrdered;
        FEICoopGuestOrder Shift;
        Shift.Kind = uint8(ei::coopguest::Order::Click);
        Shift.Entity = 1;
        Shift.Character = 2;
        Shift.Number = 1;
        Shift.Sequence = Use.Sequence + 1;
        Session->GuestOrder(GuestController, Shift);
        TestEqual(TEXT("a guest's Shift-click on a fallen hero orders no revive"), A.RevivesOrdered, Revives);
        // The same order without Shift, the same way in: so the first was not refused before the click.
        Shift.Number = 0;
        ++Shift.Sequence;
        Session->GuestOrder(GuestController, Shift);
        TestEqual(TEXT("its plain click orders the revive"), A.RevivesOrdered, Revives + 1);
        // PAR-c5d33d8: an order the host refuses (here a text over its bounds) is still read: its sequence is
        // acknowledged, so the guest's next views are not dropped as older than its last order.
        FEICoopGuestOrder Dropped = Shift;
        Dropped.A = FString::ChrN(300, TEXT('x'));
        ++Dropped.Sequence;
        Session->GuestOrder(GuestController, Dropped);
        const auto* Record = A.Guests.Find(1);
        TestTrue(TEXT("a refused order is acknowledged (before: the guest's views stayed stale)"), Record && Record->LastOrder == Dropped.Sequence);
        TestEqual(TEXT("and orders nothing"), A.RevivesOrdered, Revives + 1);
        GuestAI->ScriptStop();
    }
    Hero->Rise(Hero->Stats.MaxHP);

    // The guest's own merc variables over the shared ones (vm.gd set_pvar).
    Session->SetMercVar(1, "b.merc5.n1_5", 1.0f);
    std::vector<std::pair<std::string, float>> Vars = {{"b.merc5.n1_5", 0.0f}, {"b.merc6.n1_6", 1.0f}};
    Session->OverlayMercVars(1, Vars);
    TestTrue(TEXT("the guest's own topic value replaces the shared one"), Vars[0].second == 1.0f && Vars[1].second == 1.0f);
    std::vector<std::pair<std::string, float>> HostVars = {{"b.merc5.n1_5", 0.0f}};
    Session->OverlayMercVars(0, HostVars);
    TestTrue(TEXT("the host's view keeps the shared value"), HostVars[0].second == 0.0f);
    // A mission escort is a zone unit. Its command grant follows the
    // saved guest, not a transient seat or the unit's spawn slot.
    AEIUnit* Escort = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("script escort"), Escort)) return false;
    Escort->HP = Escort->Stats.MaxHP = 50;
    Mode->Units.Add(Escort);
    A.Guests.FindChecked(1).Name = TEXT("Guest");
    TestTrue(TEXT("escort accepted"), Mode->TakeUnderControl(Escort, 1));
    Session->SyncGameplayEntities(*Mode);
    const int64 EscortEntity = Gameplay.EntityForUnit.FindRef(Escort);
    TestTrue(TEXT("only the guest commands the escort"), EscortEntity > 0 && OwnerOf(EscortEntity) == 1
        && !HostHas(Escort) && !HostPC->CommandsUnit(Escort) && !Mode->Party.Contains(Escort));
    GuestPeer->Admitted = false;
    Session->SyncGameplayEntities(*Mode);
    TestTrue(TEXT("escort is lent on disconnect"), HostHas(Escort) && HostPC->CommandsUnit(Escort));
    GuestPeer->Admitted = true;
    Session->SyncGameplayEntities(*Mode);
    TestFalse(TEXT("guest takes the escort back"), HostHas(Escort) || HostPC->CommandsUnit(Escort));
    UEISaveGame* Checkpoint = NewObject<UEISaveGame>();
    TestTrue(TEXT("guest byte reaches the escort"), Session->SetGuestGodMode(1, 2)
        && AEIPlayGameMode::GodModeLevelFor(*Escort) == 2);
    Session->SaveGuestCheckpoints(*Checkpoint);
    TestTrue(TEXT("protection can be cleared"), Session->SetGuestGodMode(1, 0) && !AEIPlayGameMode::GodModeFor(*Escort));
    FEISavedUnit Record;
    Escort->SaveState(Record);
    TestTrue(TEXT("retaking an escort keeps its zone identity"), Mode->TakeUnderControl(Escort, 0)
        && HostPC->CommandsUnit(Escort) && OwnerOf(EscortEntity) == -1);
    TestTrue(TEXT("give up host control"), Mode->ReleaseFromControl(Escort));
    Session->RestoreGuestCheckpoints(*Checkpoint);
    Escort->RestoreState(Record);
    TestTrue(TEXT("reload the same controlled unit"), Record.bControlled && Mode->TakeUnderControl(Escort));
    Session->SyncGameplayEntities(*Mode);
    TestTrue(TEXT("saved escort grant restored"), OwnerOf(EscortEntity) == 1 && !HostHas(Escort));
    TestTrue(TEXT("saved player protection restored"), AEIPlayGameMode::GodModeLevelFor(*Escort) == 2
        && AEIPlayGameMode::GodModeLevelFor(*Guest) == 2 && !AEIPlayGameMode::GodModeFor(*Hero));
    TestTrue(TEXT("give up guest control"), Mode->ReleaseFromControl(Escort));
    TestTrue(TEXT("revoked before another command"), !Escort->bPlayerUnit && OwnerOf(EscortEntity) == -1
        && Session->FollowerOwnerOf(Escort) == -1 && !HostHas(Escort));
    return true;
}
#endif
